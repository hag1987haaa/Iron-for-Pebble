#include "ui_mid_layer.h"
#include "ui_color_picker.h"
#include "../comm/graph_data.h"
#include "../comm/comm_service.h"
#include "../sensor/health_monitor.h"

#if IRON_OFFLINE_BUFFER_ENABLED
typedef enum {
    OFFLINE_MID_HR = 0,
    OFFLINE_MID_STEPS = 1,
    OFFLINE_MID_CLOCK = 2
} OfflineMidPageType;

static int s_offline_mid_idx = 0;

static int get_offline_mid_page_list(OfflineMidPageType *out_list) {
    int count = 0;
#if defined(PBL_HEALTH)
    if (health_monitor_has_hr_sensor()) {
        out_list[count++] = OFFLINE_MID_HR;
    }
    out_list[count++] = OFFLINE_MID_STEPS;
#endif
    out_list[count++] = OFFLINE_MID_CLOCK;
    return count;
}

void ui_offline_cycle_mid_page(void) {
    OfflineMidPageType list[3];
    int count = get_offline_mid_page_list(list);
    if (count > 0) {
        s_offline_mid_idx = (s_offline_mid_idx + 1) % count;
    }
}

int ui_offline_get_mid_page_idx(void) {
    return s_offline_mid_idx;
}

void ui_offline_set_mid_page_idx(int idx) {
    OfflineMidPageType list[3];
    int count = get_offline_mid_page_list(list);
    if (count > 0 && idx >= 0 && idx < count) {
        s_offline_mid_idx = idx;
    } else {
        s_offline_mid_idx = 0;
    }
}

static void build_offline_mid_page(MetricPageData *out_page) {
    memset(out_page, 0, sizeof(MetricPageData));
    OfflineMidPageType list[3];
    int count = get_offline_mid_page_list(list);
    if (count <= 0) return;
    if (s_offline_mid_idx >= count) s_offline_mid_idx = 0;

    switch (list[s_offline_mid_idx]) {
        case OFFLINE_MID_HR: {
            snprintf(out_page->name, sizeof(out_page->name), "HEART");
            int hr = health_monitor_poll_current_hr();
            if (hr >= 30 && hr <= 250) {
                snprintf(out_page->value, sizeof(out_page->value), "%d", hr);
            } else {
                snprintf(out_page->value, sizeof(out_page->value), "--");
            }
            snprintf(out_page->unit, sizeof(out_page->unit), "bpm");
            break;
        }
        case OFFLINE_MID_STEPS: {
            snprintf(out_page->name, sizeof(out_page->name), "STEPS");
            int32_t steps = comm_service_get_local_workout_steps();
            if (steps < 0) steps = 0;
            snprintf(out_page->value, sizeof(out_page->value), "%ld", (long)steps);
            snprintf(out_page->unit, sizeof(out_page->unit), "steps");
            break;
        }
        case OFFLINE_MID_CLOCK:
        default: {
            snprintf(out_page->name, sizeof(out_page->name), "CLOCK");
            clock_copy_time_string(out_page->value, sizeof(out_page->value));
            out_page->unit[0] = '\0';
            break;
        }
    }
}
#else
void ui_offline_cycle_mid_page(void) {}
int ui_offline_get_mid_page_idx(void) { return 0; }
void ui_offline_set_mid_page_idx(int idx) { (void)idx; }
#endif

// 汎用メトリック描画部品（中段・下段共通）
void ui_metric_render_page(GContext *ctx, GRect bounds, const MetricPageData *page, bool is_inverted, GColor main_bg, GColor main_fg, int screen_width) {
    if (!page || page->name[0] == 0) return;

    int active_w = bounds.size.w;
    int h = bounds.size.h;
    int y0 = bounds.origin.y;
    int wt = (screen_width > 0) ? screen_width : (active_w + ACTION_BAR_WIDTH);

    GColor title_color;
    GColor val_color;
    GColor unit_color;

    if (is_inverted) {
        // 中段反転ブロック描画（背景を main_fg で全幅塗りつぶし、文字を main_bg で描画）
        graphics_context_set_fill_color(ctx, main_fg);
        graphics_fill_rect(ctx, GRect(0, y0, wt, h), 0, GCornerNone);
        title_color = main_bg;
        val_color = main_bg;
        unit_color = main_bg;
    } else {
        // 下段（タイトルと数値は main_fg、単位はアクションバーのアイコンと同色）
        title_color = main_fg;
        val_color = main_fg;
#if defined(PBL_COLOR)
        GColor pc = (GColor){.argb = ui_color_picker_get_personal_color_argb()};
        bool use_black = gcolor_equal(gcolor_legible_over(pc), GColorBlack);
        unit_color = use_black ? GColorBlack : GColorWhite;
#else
        unit_color = GColorWhite;
#endif
    }

    int margin_x = 4;
    int title_y = y0 + 2;
    int unit_y = y0 + h - 18;

    // タイトル（左上：有効幅の左端）
    graphics_context_set_text_color(ctx, title_color);
    graphics_draw_text(ctx, page->name, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
        GRect(margin_x, title_y, (active_w / 2) - margin_x, 16),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

    // 単位（右下：中段・下段ともに画面の一番右端揃え！）
    if (page->unit[0] != 0) {
        graphics_context_set_text_color(ctx, unit_color);
        graphics_draw_text(ctx, page->unit, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
            GRect(0, unit_y, wt - margin_x, 16),
            GTextOverflowModeTrailingEllipsis, GTextAlignmentRight, NULL);
    }

    // 数値（アクションバーを除いた有効横幅の中央に配置）
    // 5桁歩数 (10315) や 100.25km 等で折り返し・下段へのはみ出しが起きないよう、
    // 1行に収まる最大フォントを自動選択し、折り返し禁止 (TrailingEllipsis) で描画する。
    typedef struct {
        const char *key;
        int8_t y_offset;
        int8_t box_h;
    } MetricFontCandidate;

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
    static const MetricFontCandidate candidates[] = {
        { FONT_KEY_LECO_60_NUMBERS_AM_PM,      -34, 70 },
        { FONT_KEY_LECO_42_NUMBERS,            -24, 50 },
        { FONT_KEY_LECO_32_BOLD_NUMBERS,       -18, 38 },
        { FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM, -15, 32 },
    };
#elif defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT) || defined(PBL_PLATFORM_CHALK)
    static const MetricFontCandidate candidates[] = {
        { FONT_KEY_LECO_42_NUMBERS,            -22, 48 },
        { FONT_KEY_LECO_32_BOLD_NUMBERS,       -17, 38 },
        { FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM, -14, 32 },
        { FONT_KEY_LECO_20_BOLD_NUMBERS,       -11, 26 },
    };
#else // Aplite
    static const MetricFontCandidate candidates[] = {
        { FONT_KEY_LECO_32_BOLD_NUMBERS,       -16, 36 },
        { FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM, -14, 32 },
        { FONT_KEY_LECO_20_BOLD_NUMBERS,       -11, 26 },
    };
#endif

    int base_max_w = active_w - 4;
#if defined(PBL_PLATFORM_CHALK)
    if (!is_inverted) base_max_w = active_w - 28;
#elif defined(PBL_PLATFORM_GABBRO)
    if (!is_inverted) base_max_w = active_w - 36;
#endif

    // 中段反転ブロック (is_inverted) は画面全幅(wt)が塗りつぶされておりアクションバーアイコンも無いため、
    // 08:35 のような幅広文字列は単位と干渉しない範囲まで右へ拡張して最大フォントを維持する。
    int expanded_w = active_w;
#if !defined(PBL_ROUND)
    if (is_inverted && wt > active_w) {
        if (page->unit[0] == '\0') {
            expanded_w = wt;
        } else {
            GSize unit_sz = graphics_text_layout_get_content_size(
                page->unit, fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                GRect(0, 0, wt, 20), GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
            int cand_w = wt - unit_sz.w - 6;
            if (cand_w > expanded_w) expanded_w = cand_w;
        }
    }
#endif
    int expanded_max_w = expanded_w - 4;

    int chosen = (int)ARRAY_LENGTH(candidates) - 1;
    int draw_w = active_w;
    GFont num_font = fonts_get_system_font(candidates[chosen].key);
    for (int i = 0; i < (int)ARRAY_LENGTH(candidates); i++) {
        GFont f = fonts_get_system_font(candidates[i].key);
        GSize sz = graphics_text_layout_get_content_size(
            page->value, f, GRect(0, 0, 400, 100),
            GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
        if (sz.w <= base_max_w) {
            chosen = i;
            num_font = f;
            draw_w = active_w;
            break;
        }
        if (expanded_max_w > base_max_w && sz.w <= expanded_max_w) {
            chosen = i;
            num_font = f;
            draw_w = expanded_w;
            break;
        }
    }

    int val_y = y0 + (h / 2) + candidates[chosen].y_offset;
    int val_h = candidates[chosen].box_h;

    graphics_context_set_text_color(ctx, val_color);
    graphics_draw_text(ctx, page->value, num_font,
        GRect(0, val_y, draw_w, val_h),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

static void draw_cockpit_cell(
    GContext *ctx,
    const char *text,
    GFont primary_font,
    GFont small_font,
    int small_y_offset,
    GFont tiny_font,
    int tiny_y_offset,
    GRect rect
) {
    if (!text || !primary_font) return;
    GFont font = primary_font;
    GRect draw_rect = rect;
    GSize sz = graphics_text_layout_get_content_size(
        text, primary_font, GRect(0, 0, 200, rect.size.h),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
    if (sz.w > rect.size.w && small_font) {
        font = small_font;
        draw_rect.origin.y = rect.origin.y + small_y_offset;
        GSize small_sz = graphics_text_layout_get_content_size(
            text, small_font, GRect(0, 0, 200, rect.size.h),
            GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
        if (small_sz.w > rect.size.w && tiny_font) {
            font = tiny_font;
            draw_rect.origin.y = rect.origin.y + tiny_y_offset;
        }
    }
    graphics_draw_text(ctx, text, font, draw_rect,
        GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

static void draw_cockpit_icon(GContext *ctx, uint8_t type, int x, int y, GColor fg) {
    graphics_context_set_fill_color(ctx, fg);
    graphics_context_set_stroke_color(ctx, fg);
    graphics_context_set_stroke_width(ctx, 1);

    switch (type) {
        case COCKPIT_SLOT_DISTANCE:
            // Pin
            graphics_fill_circle(ctx, GPoint(x, y), 3);
            graphics_draw_line(ctx, GPoint(x - 2, y + 2), GPoint(x, y + 6));
            graphics_draw_line(ctx, GPoint(x + 2, y + 2), GPoint(x, y + 6));
            break;

        case COCKPIT_SLOT_STEPS:
            // Footprint
            graphics_fill_rect(ctx, GRect(x - 1, y, 3, 5), 1, GCornerNone);
            graphics_fill_circle(ctx, GPoint(x + 2, y - 2), 1);
            graphics_fill_circle(ctx, GPoint(x, y - 3), 1);
            break;

        case COCKPIT_SLOT_HR:
            // Heart
            graphics_fill_circle(ctx, GPoint(x - 2, y), 2);
            graphics_fill_circle(ctx, GPoint(x + 2, y), 2);
            graphics_draw_line(ctx, GPoint(x - 4, y + 1), GPoint(x, y + 5));
            graphics_draw_line(ctx, GPoint(x + 4, y + 1), GPoint(x, y + 5));
            break;

        case COCKPIT_SLOT_CLOCK:
            // Clock
            graphics_draw_circle(ctx, GPoint(x, y), 4);
            graphics_draw_line(ctx, GPoint(x, y), GPoint(x, y - 2));
            graphics_draw_line(ctx, GPoint(x, y), GPoint(x + 2, y));
            break;

        case COCKPIT_SLOT_AVG_HR:
            // Heart + horizontal average bar underneath
            graphics_fill_circle(ctx, GPoint(x - 2, y - 1), 2);
            graphics_fill_circle(ctx, GPoint(x + 2, y - 1), 2);
            graphics_draw_line(ctx, GPoint(x - 4, y), GPoint(x, y + 3));
            graphics_draw_line(ctx, GPoint(x + 4, y), GPoint(x, y + 3));
            graphics_draw_line(ctx, GPoint(x - 4, y + 5), GPoint(x + 4, y + 5));
            break;

        case COCKPIT_SLOT_MAX_HR:
            // Heart + peak chevron above
            graphics_draw_line(ctx, GPoint(x - 3, y - 3), GPoint(x, y - 5));
            graphics_draw_line(ctx, GPoint(x + 3, y - 3), GPoint(x, y - 5));
            graphics_fill_circle(ctx, GPoint(x - 2, y), 2);
            graphics_fill_circle(ctx, GPoint(x + 2, y), 2);
            graphics_draw_line(ctx, GPoint(x - 4, y + 1), GPoint(x, y + 5));
            graphics_draw_line(ctx, GPoint(x + 4, y + 1), GPoint(x, y + 5));
            break;

        case COCKPIT_SLOT_CALORIES:
            // Flame
            graphics_fill_circle(ctx, GPoint(x, y + 2), 3);
            graphics_draw_line(ctx, GPoint(x - 2, y + 1), GPoint(x, y - 4));
            graphics_draw_line(ctx, GPoint(x + 2, y + 1), GPoint(x, y - 4));
            graphics_draw_line(ctx, GPoint(x, y - 4), GPoint(x, y + 2));
            break;

        case COCKPIT_SLOT_ELEV_GAIN:
            // Mountain + up arrow (strictly within x-4..x+4, y-4..y+4)
            graphics_draw_line(ctx, GPoint(x - 4, y + 4), GPoint(x - 1, y - 2));
            graphics_draw_line(ctx, GPoint(x - 1, y - 2), GPoint(x + 1, y + 4));
            graphics_draw_line(ctx, GPoint(x - 4, y + 4), GPoint(x + 1, y + 4));
            graphics_draw_line(ctx, GPoint(x + 3, y + 3), GPoint(x + 3, y - 4));
            graphics_draw_line(ctx, GPoint(x + 2, y - 3), GPoint(x + 3, y - 4));
            graphics_draw_line(ctx, GPoint(x + 4, y - 3), GPoint(x + 3, y - 4));
            break;

        case COCKPIT_SLOT_ALTITUDE:
            // Twin mountain peaks (strictly within x-4..x+4, y-3..y+4)
            graphics_draw_line(ctx, GPoint(x - 4, y + 4), GPoint(x - 1, y - 3));
            graphics_draw_line(ctx, GPoint(x - 1, y - 3), GPoint(x + 1, y + 4));
            graphics_draw_line(ctx, GPoint(x + 1, y + 4), GPoint(x + 2, y));
            graphics_draw_line(ctx, GPoint(x + 2, y), GPoint(x + 4, y + 4));
            graphics_draw_line(ctx, GPoint(x - 4, y + 4), GPoint(x + 4, y + 4));
            break;

        case COCKPIT_SLOT_AVG_PACE:
            // Stopwatch
            graphics_draw_line(ctx, GPoint(x - 1, y - 5), GPoint(x + 1, y - 5));
            graphics_draw_circle(ctx, GPoint(x, y + 1), 4);
            graphics_draw_line(ctx, GPoint(x, y + 1), GPoint(x + 2, y - 1));
            break;

        case COCKPIT_SLOT_AVG_SPEED:
            // Double forward chevron (>>)
            graphics_draw_line(ctx, GPoint(x - 4, y - 3), GPoint(x - 1, y));
            graphics_draw_line(ctx, GPoint(x - 4, y + 3), GPoint(x - 1, y));
            graphics_draw_line(ctx, GPoint(x, y - 3), GPoint(x + 3, y));
            graphics_draw_line(ctx, GPoint(x, y + 3), GPoint(x + 3, y));
            break;

        case COCKPIT_SLOT_AVG_POWER:
            // Lightning bolt
            graphics_draw_line(ctx, GPoint(x + 1, y - 4), GPoint(x - 2, y));
            graphics_draw_line(ctx, GPoint(x - 2, y), GPoint(x + 2, y));
            graphics_draw_line(ctx, GPoint(x + 2, y), GPoint(x - 1, y + 5));
            break;

        case COCKPIT_SLOT_AVG_CADENCE:
            // Circular pedal/rotation arrow
            graphics_draw_circle(ctx, GPoint(x, y), 3);
            graphics_draw_line(ctx, GPoint(x + 2, y - 4), GPoint(x + 4, y - 1));
            graphics_draw_line(ctx, GPoint(x + 1, y - 1), GPoint(x + 4, y - 1));
            break;

        case COCKPIT_SLOT_SKI_DESCENT:
            // Slope with a down arrow (strictly within x-4..x+4, y-4..y+4)
            graphics_draw_line(ctx, GPoint(x - 4, y - 1), GPoint(x + 4, y + 4));
            graphics_draw_line(ctx, GPoint(x + 1, y - 4), GPoint(x + 1, y + 1));
            graphics_draw_line(ctx, GPoint(x - 1, y - 1), GPoint(x + 1, y + 1));
            graphics_draw_line(ctx, GPoint(x + 3, y - 1), GPoint(x + 1, y + 1));
            break;

        case COCKPIT_SLOT_SKI_RUNS:
            // Zig-zag ski track down a slope
            graphics_draw_line(ctx, GPoint(x - 4, y - 4), GPoint(x + 3, y - 2));
            graphics_draw_line(ctx, GPoint(x + 3, y - 2), GPoint(x - 3, y + 1));
            graphics_draw_line(ctx, GPoint(x - 3, y + 1), GPoint(x + 4, y + 4));
            break;

        case COCKPIT_SLOT_SKI_MAX_SPEED:
            // Speed lines + chevron, with a peak bar above
            graphics_draw_line(ctx, GPoint(x - 4, y - 5), GPoint(x + 4, y - 5));
            graphics_draw_line(ctx, GPoint(x - 4, y - 1), GPoint(x - 1, y - 1));
            graphics_draw_line(ctx, GPoint(x - 4, y + 3), GPoint(x - 1, y + 3));
            graphics_draw_line(ctx, GPoint(x + 1, y - 2), GPoint(x + 4, y + 1));
            graphics_draw_line(ctx, GPoint(x + 1, y + 4), GPoint(x + 4, y + 1));
            break;

        case COCKPIT_SLOT_NONE:
        default:
            break;
    }
}

static const char* resolve_cockpit_slot_text(
    const CockpitSlot *slot,
    const MidCockpitBuffers *cockpit,
    bool is_bt_disconnected,
    char *scratch_buf,
    size_t scratch_size
) {
    if (!slot || slot->type == COCKPIT_SLOT_NONE) return NULL;

    // CLOCK は常に Watch 側のローカル時計を優先（BT切断中も正確）
    if (slot->type == COCKPIT_SLOT_CLOCK) {
        if (!is_bt_disconnected && slot->value[0] != '\0') return slot->value;
        return cockpit ? cockpit->clock : "--:--";
    }

    // BT切断中・オフライン単独計測中は、ローカルで正確に計算できる項目のみ表示し、
    // スマホ依存項目は古い値を残さず "--" にする。
    if (is_bt_disconnected) {
        switch (slot->type) {
            case COCKPIT_SLOT_HR:
                return (health_monitor_has_hr_sensor() && cockpit) ? cockpit->hr : "--";
            case COCKPIT_SLOT_STEPS:
#if IRON_OFFLINE_BUFFER_ENABLED
                if (scratch_buf && scratch_size > 0) {
                    int32_t local_steps = comm_service_get_local_workout_steps();
                    if (local_steps < 0) local_steps = 0;
                    snprintf(scratch_buf, scratch_size, "%ld", (long)local_steps);
                    return scratch_buf;
                }
#endif
                return "--";
            default:
                return "--";
        }
    }

    // オンライン時：Android から届いたフォーマット済み値を最優先（BLE HR 等の非搭載モデルでも表示可）
    if (slot->value[0] != '\0') return slot->value;

    // Android 未受信（旧コンパニオン接続時や起動直後）のフォールバック
    if (!cockpit) return "--";
    switch (slot->type) {
        case COCKPIT_SLOT_DISTANCE:
            return cockpit->dist;
        case COCKPIT_SLOT_STEPS:
            return cockpit->steps;
        case COCKPIT_SLOT_HR:
            return health_monitor_has_hr_sensor() ? cockpit->hr : "--";
        default:
            return "--";
    }
}

void ui_mid_bg_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor main_bg, GColor main_fg, bool is_discard_confirm, const MidCockpitBuffers *cockpit) {
    GRect b = layer_get_bounds(layer);
    graphics_context_set_stroke_color(ctx, main_fg);
    graphics_context_set_fill_color(ctx, main_fg);
    graphics_context_set_text_color(ctx, main_fg);

    int wt = b.size.w;
    int h = b.size.h;
    int content_w = wt - ACTION_BAR_WIDTH;

    int mx = 0, upper_h = 0, mid_h = 0, r1y = 0, r2y = 0, lx = 0, rx = 0;
    int text_lx = 0, text_rx = 0, row1_y = 0, row2_y = 0, row_h = 0;
    GFont mid_font = NULL;
    GFont mid_font_small = NULL;
    GFont mid_font_tiny = NULL;
    int small_y_offset = 0;
    int tiny_y_offset = 0;

#if defined(PBL_PLATFORM_APLITE) || defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT)
    mx = (wt <= 144) ? 5 : 10;
    upper_h = h / 3;
    mid_h = h / 3;
    r1y = upper_h + 17;
    r2y = upper_h + 45;
    lx = mx + 5;
    rx = (content_w / 2) + 6;
    mid_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    mid_font_small = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    mid_font_tiny = fonts_get_system_font(FONT_KEY_GOTHIC_14);
    small_y_offset = 2;
    tiny_y_offset = 2;
    row_h = 28;
    text_lx = 17;
    text_rx = rx + 8;
    row1_y = upper_h + 5;
    row2_y = upper_h + 33;
#elif defined(PBL_PLATFORM_CHALK)
    mid_h = 48;
    upper_h = (h - mid_h) / 2;
    mx = 26;
    int base_y = upper_h + (mid_h - 22 * 2) / 2 + 11;
    r1y = base_y;
    r2y = base_y + 22;
    lx = 18;
    rx = 83;
    mid_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    mid_font_small = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    mid_font_tiny = fonts_get_system_font(FONT_KEY_GOTHIC_14);
    small_y_offset = 2;
    tiny_y_offset = 2;
    row_h = 22;
    text_lx = 26;
    text_rx = 91;
    row1_y = upper_h + (mid_h - row_h * 2) / 2 - 2;
    row2_y = row1_y + row_h;
#elif defined(PBL_PLATFORM_EMERY)
    mx = 10;
    upper_h = h / 3;
    mid_h = h / 3;
    r1y = upper_h + 22;
    r2y = upper_h + 50;
    lx = mx + 6;
    rx = (content_w / 2) + 14;
    mid_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
    mid_font_small = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    mid_font_tiny = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    small_y_offset = 3;
    tiny_y_offset = 5;
    row_h = 28;
    text_lx = 26;
    text_rx = rx + 10;
    row1_y = upper_h + 5;
    row2_y = upper_h + 33;
#else // PR2 / GABBRO
    mid_h = 70;
    upper_h = (h - mid_h) / 2;
    mx = 30;
    int base_y = upper_h + (mid_h - 32 * 2) / 2 + 15;
    r1y = base_y;
    r2y = base_y + 32;
    lx = 36;
    rx = 126;
    mid_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
    mid_font_small = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
    mid_font_tiny = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    small_y_offset = 2;
    tiny_y_offset = 5;
    row_h = 32;
    text_lx = 44;
    text_rx = 134;
    row1_y = upper_h + (mid_h - row_h * 2) / 2 - 4;
    row2_y = row1_y + row_h;
#endif

#if defined(PBL_ROUND)
    int active_w = wt;
#else
    int active_w = wt - ACTION_BAR_WIDTH;
#endif

    if (is_discard_confirm) {
        graphics_draw_line(ctx, GPoint(mx, upper_h), GPoint(wt - ACTION_BAR_WIDTH - mx, upper_h));
        GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
        graphics_draw_text(ctx, "DISCARD DATA?", font, GRect(0, upper_h + 4, active_w, 24), 0, GTextAlignmentCenter, NULL);
        graphics_draw_text(ctx, "[SELECT] Discard", font, GRect(0, upper_h + (mid_h * 2) / 3, active_w, 24), 0, GTextAlignmentCenter, NULL);
        graphics_draw_text(ctx, "[BACK] Cancel", font, GRect(0, upper_h + mid_h + 6, active_w, 24), 0, GTextAlignmentCenter, NULL);
        return;
    }

    int fill_w = wt;
    bool is_active = (app_state == 3);

    if (is_active) {
        graphics_context_set_fill_color(ctx, main_fg);
        graphics_fill_rect(ctx, GRect(0, upper_h, fill_w, mid_h), 0, GCornerNone);
        graphics_context_set_text_color(ctx, main_bg);
        graphics_context_set_stroke_color(ctx, main_bg);
    } else {
        graphics_context_set_text_color(ctx, main_fg);
        graphics_context_set_stroke_color(ctx, main_fg);
    }

#if IRON_OFFLINE_BUFFER_ENABLED
    // BT切断中・ローカルオフライン計測時は中段をPebbleローカル計測値（HEART / STEPS / CLOCK）に切り替え
    if (is_active && (comm_service_is_offline() || comm_service_is_local_offline_session())) {
        MetricPageData offline_page;
        build_offline_mid_page(&offline_page);
        ui_metric_render_page(ctx, GRect(0, upper_h, active_w, mid_h), &offline_page, true, main_bg, main_fg, wt);
        return;
    }
#endif

    if (!graph_data_is_detail_mode(app_state)) {
        const MidPageData *page = graph_data_get_current_mid_page();
        if (page) {
            ui_metric_render_page(ctx, GRect(0, upper_h, active_w, mid_h), page, true, main_bg, main_fg, wt);
        }
        return;
    }

    if (!is_active) {
#if defined(PBL_PLATFORM_GABBRO)
        int line_end_w = 206;
#elif defined(PBL_PLATFORM_CHALK)
        int line_end_w = 134;
#else
        int line_end_w = wt - ACTION_BAR_WIDTH - mx;
#endif
        graphics_draw_line(ctx, GPoint(mx, upper_h), GPoint(line_end_w, upper_h));
        graphics_draw_line(ctx, GPoint(mx, upper_h + mid_h), GPoint(line_end_w, upper_h + mid_h));
    }

    static const CockpitSlot default_slots[COCKPIT_SLOT_COUNT] = {
        { COCKPIT_SLOT_DISTANCE, "" },
        { COCKPIT_SLOT_STEPS, "" },
        { COCKPIT_SLOT_HR, "" },
        { COCKPIT_SLOT_CLOCK, "" },
    };
    const CockpitSlot *slots = (cockpit && cockpit->slots) ? cockpit->slots : default_slots;

    int tw_left = rx - text_lx - 6;
    if (tw_left < 20) tw_left = text_rx - text_lx - 2;
    int tw_right = content_w - text_rx - 2;
    if (tw_right < 20) tw_right = content_w - text_rx;

    const int icon_xs[COCKPIT_SLOT_COUNT] = { lx, rx, lx, rx };
    const int icon_ys[COCKPIT_SLOT_COUNT] = { r1y, r1y, r2y, r2y };
    const GRect text_rects[COCKPIT_SLOT_COUNT] = {
        GRect(text_lx, row1_y, tw_left, row_h),
        GRect(text_rx, row1_y, tw_right, row_h),
        GRect(text_lx, row2_y, tw_left, row_h),
        GRect(text_rx, row2_y, tw_right, row_h),
    };

    bool is_bt_disconnected = !comm_service_is_bt_connected()
        || comm_service_is_offline()
        || comm_service_is_local_offline_session();
    // RESULT(6) / FINISHED(5) でオンライン終了済みのスナップショットがある場合はそのまま表示し、
    // 計測中・一時停止中・オフライン単独計測中の切断時はスマホ依存項目を "--" にする。
    bool mask_remote_metrics = is_bt_disconnected && (app_state == 3 || app_state == 4 || comm_service_is_local_offline_session());

    GColor fg = is_active ? main_bg : main_fg;
    for (int i = 0; i < COCKPIT_SLOT_COUNT; i++) {
        uint8_t type = slots[i].type;
        if (type == COCKPIT_SLOT_NONE) continue;
        draw_cockpit_icon(ctx, type, icon_xs[i], icon_ys[i], fg);
        if (mid_font) {
            char scratch[12];
            const char *val = resolve_cockpit_slot_text(&slots[i], cockpit, mask_remote_metrics, scratch, sizeof(scratch));
            if (val) {
                graphics_context_set_text_color(ctx, fg);
                draw_cockpit_cell(
                    ctx, val,
                    mid_font,
                    mid_font_small, small_y_offset,
                    mid_font_tiny, tiny_y_offset,
                    text_rects[i]
                );
            }
        }
    }
}
