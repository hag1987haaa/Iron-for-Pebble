#include "ui_color_picker.h"
#include "ui_graph_layer.h"
#include "ui_marquee.h"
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

static void build_offline_lower_buffer_page(MetricPageData *out_page) {
    memset(out_page, 0, sizeof(MetricPageData));
    snprintf(out_page->name, sizeof(out_page->name), "BUFFER");
    uint32_t sec = comm_service_get_buffered_seconds();
    uint8_t interval = comm_service_get_buffer_interval_sec();
    if (sec >= 3600) {
        uint32_t h = sec / 3600;
        uint32_t m = (sec % 3600) / 60;
        snprintf(out_page->value, sizeof(out_page->value), "%lu:%02lu", (unsigned long)h, (unsigned long)m);
        snprintf(out_page->unit, sizeof(out_page->unit), "h %us", (unsigned)interval);
    } else {
        uint32_t m = sec / 60;
        uint32_t s = sec % 60;
        snprintf(out_page->value, sizeof(out_page->value), "%02lu:%02lu", (unsigned long)m, (unsigned long)s);
        snprintf(out_page->unit, sizeof(out_page->unit), "%us", (unsigned)interval);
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
    GFont num_font;
    int val_y;
    int val_h;

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
    num_font = fonts_get_system_font(FONT_KEY_LECO_60_NUMBERS_AM_PM);
    val_y = y0 + (h / 2) - 34;
    val_h = 70;
#elif defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT)
    num_font = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    val_y = y0 + (h / 2) - 22;
    val_h = 48;
#elif defined(PBL_PLATFORM_CHALK)
    num_font = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    val_y = y0 + (h / 2) - 22;
    val_h = 48;
#else // Aplite
    num_font = fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
    val_y = y0 + (h / 2) - 16;
    val_h = 36;
#endif

    graphics_context_set_text_color(ctx, val_color);
    graphics_draw_text(ctx, page->value, num_font, 
        GRect(0, val_y, active_w, val_h), 
        GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
}

static void draw_line_plot(GContext *ctx, int pl, int bw, int base_y, int mah, 
                           int count, int plot_min, int plot_max, bool invert_y, bool zero_is_bottom) {
    int plot_range = plot_max - plot_min;
    if (plot_range <= 0) plot_range = 1;
    int prev_x = -1, prev_y = -1;

    for (int i = 0; i < count; i++) {
        int x = pl + i * bw + (bw / 2);
        int pt = graph_data_get_point(i);
        int y;
        if (zero_is_bottom && pt <= 0) {
            y = base_y;
        } else {
            int val = pt;
            if (val > plot_max) val = plot_max;
            if (val < plot_min) val = plot_min;
            int bh = ((val - plot_min) * mah) / plot_range;
            y = invert_y ? (base_y - mah + bh) : (base_y - bh);
        }
        if (prev_x != -1) {
            graphics_context_set_stroke_width(ctx, 2);
            graphics_draw_line(ctx, GPoint(prev_x, prev_y), GPoint(x, y));
            graphics_context_set_stroke_width(ctx, 1);
        } else {
            graphics_fill_circle(ctx, GPoint(x, y), 2);
        }
        prev_x = x;
        prev_y = y;
    }
}

static void draw_bar_plot(GContext *ctx, int pl, int bw, int base_y, int mah, 
                          int count, int plot_min, int plot_max, bool min_bar_height) {
    int plot_range = plot_max - plot_min;
    if (plot_range <= 0) plot_range = 1;
    int bar_w = bw - 1;
    if (bar_w < 1) bar_w = 1;

    for (int i = 0; i < count; i++) {
        int val = graph_data_get_point(i);
        if (val <= 0) continue;
        if (val > plot_max) val = plot_max;
        if (val < plot_min) val = plot_min;
        int bh = ((val - plot_min) * mah) / plot_range;
        if (min_bar_height && bh < 2) bh = 2;
        if (bh <= 0) continue;
        graphics_fill_rect(ctx, GRect(pl + i * bw, base_y - bh, bar_w, bh), 0, GCornerNone);
    }
}

static void draw_side_labels(GContext *ctx, int active_w, int lbl_margin_r, int base_y, 
                             const char *top_str, const char *bot_str, int lbl_w) {
    int lbl_x = active_w - lbl_w - (lbl_margin_r - 4);
    GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
    if (top_str) {
        graphics_draw_text(ctx, top_str, font, GRect(lbl_x, 18, lbl_w, 16), 0, GTextAlignmentRight, NULL);
    }
    if (bot_str) {
        graphics_draw_text(ctx, bot_str, font, GRect(lbl_x, base_y - 16, lbl_w, 16), 0, GTextAlignmentRight, NULL);
    }
}

void ui_graph_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor fg_color) {
    if (app_state < 3 && app_state != 6) return;
    // ワークアウト終了画面(5)またはマーキー表示中は下段項目を非表示
    if (ui_marquee_is_active()) return;
    
    GRect b = layer_get_bounds(layer);
    int wt = b.size.w;
#if defined(PBL_ROUND)
    int active_w = wt;
#else
    int active_w = wt - ACTION_BAR_WIDTH;
#endif

    graphics_context_set_fill_color(ctx, fg_color);
    graphics_context_set_stroke_color(ctx, fg_color);
    graphics_context_set_text_color(ctx, fg_color);

#if IRON_OFFLINE_BUFFER_ENABLED
    // BT切断中・ローカルオフライン計測時は下段をバッファ蓄積時間の固定数値表示に切り替え
    if (app_state == 3 && (comm_service_is_offline() || comm_service_is_local_offline_session())) {
        MetricPageData buf_page;
        build_offline_lower_buffer_page(&buf_page);
        ui_metric_render_page(ctx, GRect(0, 0, active_w, b.size.h), &buf_page, false, GColorBlack, fg_color, wt);
        return;
    }
#endif

    // 下段がテキスト項目モードの場合
    if (!graph_data_is_lower_graph_mode()) {
        const LowerPageData *page = graph_data_get_current_lower_page();
        if (page && page->name[0] != 0) {
            ui_metric_render_page(ctx, GRect(0, 0, active_w, b.size.h), page, false, GColorBlack, fg_color, wt);
        }
        return;
    }

    // グラフ描画（アクションバー手前までの有効幅にプロット）
#if defined(PBL_PLATFORM_CHALK)
    int graph_margin_l = 28;
    int graph_margin_r = 28;
    int bottom_margin = 12;
    int lbl_margin_l = 18;
    int lbl_margin_r = 54;
#elif defined(PBL_PLATFORM_GABBRO)
    int graph_margin_l = 38;
    int graph_margin_r = 38;
    int bottom_margin = 16;
    int lbl_margin_l = 24;
    int lbl_margin_r = 70;
#else
    int graph_margin_l = 4;
    int graph_margin_r = 0;
    int bottom_margin = 0;
    int lbl_margin_l = 4;
    int lbl_margin_r = 4;
#endif

    int pl = graph_margin_l;
    int tm = 16;
    int ah = b.size.h - tm - bottom_margin;
    int dw = active_w - graph_margin_l - graph_margin_r;
    int base_y = b.size.h - bottom_margin;

    int graph_id = graph_data_get_id();
    int graph_count = graph_data_get_count();

    int bw = dw / (graph_count > 0 ? graph_count : 1);
    if (bw < 2) bw = 2; 

    bool show_labels = !ui_marquee_is_active();
    if (show_labels) {
        graphics_draw_text(ctx, graph_data_get_y_label(), fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD), 
            GRect(lbl_margin_l, 4, active_w - lbl_margin_l - lbl_margin_r, 16), 0, GTextAlignmentLeft, NULL);
        graphics_draw_text(ctx, graph_data_get_x_label(), fonts_get_system_font(FONT_KEY_GOTHIC_14), 
            GRect(lbl_margin_l, 4, active_w - lbl_margin_l - lbl_margin_r, 16), 0, GTextAlignmentRight, NULL);
    }
    if (graph_count <= 0) return;

    int mah = (ah * 70) / 100;

    // データ全体の min / max 探索
    int p_min = 999999, p_max = -999999;
    for (int i = 0; i < graph_count; i++) {
        int pt = graph_data_get_point(i);
        if (graph_id == 3 || pt > 0) {
            if (pt > p_max) p_max = pt;
            if (pt < p_min) p_min = pt;
        }
    }

    int plot_min = 0, plot_max = 1;

    if (graph_id == 0) { // PACE (折れ線・Y軸反転)
        if (p_min == 999999) { p_min = 0; p_max = 1; }
        if (p_max == p_min) p_max = p_min + 1;
        int margin = (p_max - p_min) / 4;
        if (margin < 10) margin = 10;
        plot_min = (p_min > margin) ? p_min - margin : 0;
        plot_max = p_max + margin;
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, true, true);
    } else if (graph_id == 1) { // SPEED (棒グラフ・0基準)
        if (p_max < 1) p_max = 1;
        draw_bar_plot(ctx, pl, bw, base_y, mah, graph_count, 0, p_max, false);
    } else if (graph_id == 2) { // HR (棒グラフ・オートスケール)
        if (p_min == 999999) { p_min = 60; p_max = 120; }
        if (p_max == p_min) p_max = p_min + 10;
        plot_min = (p_min > 20) ? p_min - 20 : 0;
        plot_max = p_max + 10;
        draw_bar_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, true);
    } else if (graph_id == 3) { // ELEVATION (折れ線・mラベル)
        if (p_min == 999999) { p_min = 0; p_max = 100; }
        if (p_max == p_min) { p_max += 10; p_min -= 10; }
        int margin = (p_max - p_min) / 4;
        if (margin < 5) margin = 5;
        plot_min = p_min - margin;
        plot_max = p_max + margin;
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, false, false);
        if (show_labels) {
            char max_str[16], min_str[16];
            snprintf(max_str, 16, "%dm", p_max);
            snprintf(min_str, 16, "%dm", p_min);
            draw_side_labels(ctx, active_w, lbl_margin_r, base_y, max_str, min_str, 42);
        }
    } else if (graph_id == 4 || graph_id == 6) { // HR (4) / CADENCE (6) (折れ線・数値ラベル)
        if (p_min == 999999) { p_min = (graph_id == 6) ? 0 : 60; p_max = (graph_id == 6) ? 100 : 180; }
        if (p_max == p_min) p_max = p_min + 1;
        int margin = (p_max - p_min) / 4;
        if (margin < 5) margin = 5;
        plot_min = (p_min > margin) ? p_min - margin : 0;
        plot_max = p_max + margin;
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, false, true);
        if (show_labels) {
            char max_str[16], min_str[16];
            snprintf(max_str, 16, "%d", p_max);
            snprintf(min_str, 16, "%d", p_min);
            draw_side_labels(ctx, active_w, lbl_margin_r, base_y, max_str, min_str, 28);
        }
    } else if (graph_id == 5) { // CALORIES (棒グラフ・MAXラベル)
        if (p_max < 1) p_max = 1;
        draw_bar_plot(ctx, pl, bw, base_y, mah, graph_count, 0, p_max, false);
        if (show_labels) {
            draw_side_labels(ctx, active_w, lbl_margin_r, base_y, graph_data_get_max_label(), NULL, 48);
        }
    } else if (graph_id == 7) { // POWER (折れ線・Wラベル)
        if (p_min == 999999) { p_min = 0; p_max = 200; }
        if (p_max == p_min) p_max = p_min + 10;
        int margin = (p_max - p_min) / 4;
        if (margin < 10) margin = 10;
        plot_min = (p_min > margin) ? p_min - margin : 0;
        plot_max = p_max + margin;
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, false, true);
        if (show_labels) {
            char max_str[16], min_str[16];
            snprintf(max_str, 16, "%dW", p_max);
            snprintf(min_str, 16, "%dW", p_min);
            draw_side_labels(ctx, active_w, lbl_margin_r, base_y, max_str, min_str, 36);
        }
    } else { // 汎用折れ線フォールバック
        if (p_min == 999999) { p_min = 0; p_max = 100; }
        if (p_max == p_min) p_max = p_min + 1;
        plot_min = (p_min > 5) ? p_min - 5 : 0;
        plot_max = p_max + 5;
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, false, true);
        if (show_labels) {
            char max_str[16], min_str[16];
            snprintf(max_str, 16, "%d", p_max);
            snprintf(min_str, 16, "%d", p_min);
            draw_side_labels(ctx, active_w, lbl_margin_r, base_y, max_str, min_str, 28);
        }
    }
}

void ui_mid_bg_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor main_bg, GColor main_fg, bool is_discard_confirm) {
    GRect b = layer_get_bounds(layer);
    graphics_context_set_stroke_color(ctx, main_fg);
    graphics_context_set_fill_color(ctx, main_fg);
    graphics_context_set_text_color(ctx, main_fg);

    int wt = b.size.w;
    int h = b.size.h;

    int mx = 0, upper_h = 0, mid_h = 0, r1y = 0, r2y = 0, lx = 0, rx = 0;

#if defined(PBL_PLATFORM_APLITE) || defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT)
    mx = (wt <= 144) ? 5 : 10;
    upper_h = h / 3;
    mid_h = h / 3;
    r1y = upper_h + 17;
    r2y = upper_h + 45;
    lx = mx + 6;
    rx = ((wt - ACTION_BAR_WIDTH) / 2) + 10;
#elif defined(PBL_PLATFORM_CHALK)
    mid_h = 48;
    upper_h = (h - mid_h) / 2;
    mx = 26;
    int base_y = upper_h + (mid_h - 22 * 2) / 2 + 11;
    r1y = base_y;
    r2y = base_y + 22;
    lx = 22;
    rx = 84;
#elif defined(PBL_PLATFORM_EMERY)
    mx = 10;
    upper_h = h / 3;
    mid_h = h / 3;
    r1y = upper_h + 22;
    r2y = upper_h + 50;
    lx = mx + 6;
    rx = ((wt - ACTION_BAR_WIDTH) / 2) + 16;
#else // PR2 / GABBRO
    mid_h = 70;
    upper_h = (h - mid_h) / 2;
    mx = 30;
    int base_y = upper_h + (mid_h - 32 * 2) / 2 + 15;
    r1y = base_y;
    r2y = base_y + 32;
    lx = 36;
    rx = 126;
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

    graphics_context_set_fill_color(ctx, is_active ? main_bg : main_fg);
    graphics_fill_circle(ctx, GPoint(lx, r1y), 3);
    graphics_draw_line(ctx, GPoint(lx - 2, r1y + 2), GPoint(lx, r1y + 6));
    graphics_draw_line(ctx, GPoint(lx + 2, r1y + 2), GPoint(lx, r1y + 6));
    
    graphics_fill_rect(ctx, GRect(rx - 1, r1y, 3, 5), 1, GCornerNone);
    graphics_fill_circle(ctx, GPoint(rx + 2, r1y - 2), 1);
    graphics_fill_circle(ctx, GPoint(rx, r1y - 3), 1);

#if defined(PBL_HEALTH)
    graphics_fill_circle(ctx, GPoint(lx - 2, r2y), 2);
    graphics_fill_circle(ctx, GPoint(lx + 2, r2y), 2);
    graphics_draw_line(ctx, GPoint(lx - 4, r2y + 1), GPoint(lx, r2y + 5));
    graphics_draw_line(ctx, GPoint(lx + 4, r2y + 1), GPoint(lx, r2y + 5));
#endif

    graphics_draw_circle(ctx, GPoint(rx, r2y), 4);
    graphics_draw_line(ctx, GPoint(rx, r2y), GPoint(rx, r2y - 2));
    graphics_draw_line(ctx, GPoint(rx, r2y), GPoint(rx + 2, r2y));
}
