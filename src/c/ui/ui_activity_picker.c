#include "../app_state.h"
#include "ui_activity_picker.h"

static Layer *s_activity_picker_layer = NULL;
static bool s_is_activity_picking = false;
static int s_preview_activity_idx = 0;
static GColor s_current_bg, s_current_fg;

static ActivityItem s_activities[MAX_ACTIVITIES];
static int s_activity_count = 0;
static int s_activities_version = 0;

static const char* const DEFAULT_NAMES[] = {
    "RUNNING", "WALKING", "CYCLING", "HIKING", 
    "KAYAKING", "ROWING", "OTHER"
};
#define DEFAULT_COUNT 7

static void set_default_activities(void) {
    s_activity_count = DEFAULT_COUNT;
    s_activities_version = 0;
    for (int i = 0; i < DEFAULT_COUNT && i < MAX_ACTIVITIES; i++) {
        s_activities[i].id = (uint8_t)i;
        strncpy(s_activities[i].name, DEFAULT_NAMES[i], ACTIVITY_NAME_LEN - 1);
        s_activities[i].name[ACTIVITY_NAME_LEN - 1] = '\0';
    }
}

void ui_activity_picker_init(void) {
    if (persist_exists(PK_ACTIVITIES_COUNT) && persist_exists(PK_ACTIVITIES_DATA)) {
        s_activity_count = persist_read_int(PK_ACTIVITIES_COUNT);
        if (s_activity_count <= 0 || s_activity_count > MAX_ACTIVITIES) {
            set_default_activities();
            ui_activity_picker_save();
        } else {
            int first_count = (s_activity_count > ACTIVITIES_PERSIST_CHUNK) ? ACTIVITIES_PERSIST_CHUNK : s_activity_count;
            persist_read_data(PK_ACTIVITIES_DATA, &s_activities[0], sizeof(ActivityItem) * first_count);

            if (s_activity_count > ACTIVITIES_PERSIST_CHUNK) {
                if (persist_exists(PK_ACTIVITIES_DATA_2)) {
                    int second_count = s_activity_count - ACTIVITIES_PERSIST_CHUNK;
                    persist_read_data(PK_ACTIVITIES_DATA_2, &s_activities[ACTIVITIES_PERSIST_CHUNK], sizeof(ActivityItem) * second_count);
                } else {
                    set_default_activities();
                    ui_activity_picker_save();
                    return;
                }
            }
            s_activities_version = persist_exists(PK_ACTIVITIES_VERSION) ? persist_read_int(PK_ACTIVITIES_VERSION) : 0;
        }
    } else {
        set_default_activities();
        ui_activity_picker_save();
    }
}

void ui_activity_picker_save(void) {
    persist_write_int(PK_ACTIVITIES_COUNT, s_activity_count);
    int first_count = (s_activity_count > ACTIVITIES_PERSIST_CHUNK) ? ACTIVITIES_PERSIST_CHUNK : s_activity_count;
    if (first_count > 0) {
        persist_write_data(PK_ACTIVITIES_DATA, &s_activities[0], sizeof(ActivityItem) * first_count);
    }
    if (s_activity_count > ACTIVITIES_PERSIST_CHUNK) {
        int second_count = s_activity_count - ACTIVITIES_PERSIST_CHUNK;
        persist_write_data(PK_ACTIVITIES_DATA_2, &s_activities[ACTIVITIES_PERSIST_CHUNK], sizeof(ActivityItem) * second_count);
    } else if (persist_exists(PK_ACTIVITIES_DATA_2)) {
        persist_delete(PK_ACTIVITIES_DATA_2);
    }
    persist_write_int(PK_ACTIVITIES_VERSION, s_activities_version);
}

bool ui_activity_picker_is_valid_id(uint8_t id) {
    if (s_activity_count == 0) ui_activity_picker_init();
    for (int i = 0; i < s_activity_count; i++) {
        if (s_activities[i].id == id) return true;
    }
    return false;
}

const char* ui_activity_picker_get_name_by_id(uint8_t id) {
    if (s_activity_count == 0) ui_activity_picker_init();
    for (int i = 0; i < s_activity_count; i++) {
        if (s_activities[i].id == id) return s_activities[i].name;
    }
    return "UNKNOWN";
}

void ui_activity_picker_parse_and_set(const char *data_str) {
    if (!data_str || *data_str == '\0') return;

    const char *ptr = data_str;
    char token[32];
    int version = 0;

    // バージョンヘッダーチェック ("v:1|" または "v1|")
    if (*ptr == 'v' || *ptr == 'V') {
        app_extract_token(&ptr, token, sizeof(token));
        const char *v_num = token + 1;
        if (*v_num == ':') v_num++;
        version = atoi(v_num);
    }

    ActivityItem temp_items[MAX_ACTIVITIES];
    int count = 0;

    while (*ptr && count < MAX_ACTIVITIES) {
        // 1. ID
        app_extract_token(&ptr, token, sizeof(token));
        if (token[0] == '\0') break;
        int id_val = atoi(token);

        // 2. NAME
        app_extract_token(&ptr, token, sizeof(token));
        if (token[0] == '\0') break;

        temp_items[count].id = (uint8_t)id_val;
        strncpy(temp_items[count].name, token, ACTIVITY_NAME_LEN - 1);
        temp_items[count].name[ACTIVITY_NAME_LEN - 1] = '\0';
        count++;
    }

    if (count > 0) {
        s_activity_count = count;
        s_activities_version = version;
        memcpy(s_activities, temp_items, sizeof(ActivityItem) * count);
        ui_activity_picker_save();

        if (s_preview_activity_idx >= s_activity_count) {
            s_preview_activity_idx = 0;
        }

        if (s_is_activity_picking && s_activity_picker_layer) {
            layer_mark_dirty(s_activity_picker_layer);
        }
    }
}

#if defined(PBL_PLATFORM_APLITE)
static void activity_picker_update_proc(Layer *layer, GContext *ctx) {
    if (!s_is_activity_picking || s_activity_count <= 0) return;
    GRect b = layer_get_bounds(layer);
    graphics_context_set_fill_color(ctx, s_current_bg);
    graphics_fill_rect(ctx, b, 0, GCornerNone);

    int text_h = 14;
    graphics_context_set_text_color(ctx, s_current_fg);
    graphics_draw_text(ctx, "ACTIVITY TYPE", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD), GRect(0, 1, b.size.w, text_h), 0, GTextAlignmentCenter, NULL);

    int prev_idx = (s_preview_activity_idx - 1 + s_activity_count) % s_activity_count;
    int next_idx = (s_preview_activity_idx + 1) % s_activity_count;

    // 1. 前の項目（フォントサイズ GOTHIC_18）
    int prev_y = text_h + 3;
    graphics_context_set_text_color(ctx, s_current_fg);
    graphics_draw_text(ctx, s_activities[prev_idx].name, fonts_get_system_font(FONT_KEY_GOTHIC_18), GRect(0, prev_y, b.size.w, 20), 0, GTextAlignmentCenter, NULL);

    // 2. 選択中の項目（最大級フォント GOTHIC_28_BOLD でド迫力表示）
    int sel_box_y = prev_y + 21;
    int sel_box_h = 38;
    graphics_context_set_fill_color(ctx, s_current_fg);
    graphics_fill_rect(ctx, GRect(2, sel_box_y, b.size.w - 4, sel_box_h), 5, GCornersAll);

    graphics_context_set_text_color(ctx, s_current_bg);
    graphics_draw_text(ctx, s_activities[s_preview_activity_idx].name, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD), GRect(0, sel_box_y + 2, b.size.w, 34), GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

    // 3. 次の項目（フォントサイズ GOTHIC_18）
    int next_y = sel_box_y + sel_box_h + 3;
    graphics_context_set_text_color(ctx, s_current_fg);
    graphics_draw_text(ctx, s_activities[next_idx].name, fonts_get_system_font(FONT_KEY_GOTHIC_18), GRect(0, next_y, b.size.w, 20), 0, GTextAlignmentCenter, NULL);
}
#else
static int round_isqrt(int n) {
    if (n <= 0) return 0;
    int x = n;
    int y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

static GFont pick_fitting_bold_font(const char *text, int max_w, bool is_large, int *out_y_pad) {
    static const char *const k_large_keys[] = {
        FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_18_BOLD
    };
    static const int8_t k_large_pads[] = { 1, 4, 8 };
    static const char *const k_small_keys[] = {
        FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_14_BOLD
    };
    static const int8_t k_small_pads[] = { 2, 6, 9 };

    const char *const *keys = is_large ? k_large_keys : k_small_keys;
    const int8_t *pads = is_large ? k_large_pads : k_small_pads;
    for (int i = 0; i < 3; i++) {
        GFont f = fonts_get_system_font(keys[i]);
        GSize sz = graphics_text_layout_get_content_size(
            text, f, GRect(0, 0, 300, 40), GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft);
        if (sz.w <= max_w) {
            if (out_y_pad) *out_y_pad = pads[i];
            return f;
        }
    }
    if (out_y_pad) *out_y_pad = pads[2];
    return fonts_get_system_font(keys[2]);
}

static void activity_picker_update_proc(Layer *layer, GContext *ctx) {
    if (!s_is_activity_picking || s_activity_count <= 0) return;
    GRect b = layer_get_bounds(layer);
    int w = b.size.w;
    int h = b.size.h;
    int cy = h / 2;

#if defined(PBL_ROUND)
    bool is_large = (w >= 240); // Gabbro (260) vs Chalk (180)
    int arc_inset = is_large ? 10 : 8;
    int arc_r = (w / 2) - arc_inset;
    int arc_cx = w / 2;
    int deg_start = 225;
    int deg_end = 315;
    int header_w = w;
    int right_limit = w - ACTION_BAR_WIDTH - (is_large ? 10 : 6);
    int base_left = is_large ? 24 : 18;
    int max_offset = is_large ? 2 : 1;
    int step1_y = is_large ? 46 : 36;
    int step2_y = is_large ? 80 : 0;
    int title_y = is_large ? 10 : 6;
    int count_y = h - (is_large ? 28 : 22);
    int curve_r = w / 2;
#else
    bool is_large = (h >= 200); // Emery (200x228) vs Basalt/Diorite/Flint/Aplite (144x168)
    int usable_w = w - ACTION_BAR_WIDTH;
    int arc_inset = is_large ? 8 : 6;
    int arc_r = is_large ? 125 : 95;
    int arc_cx = arc_inset + arc_r;
    int deg_start = is_large ? 234 : 235;
    int deg_end = is_large ? 306 : 305;
    int header_w = usable_w;
    int right_limit = usable_w - (is_large ? 6 : 4);
    int base_left = is_large ? 18 : 14;
    int max_offset = is_large ? 2 : 1;
    int step1_y = is_large ? 42 : 35;
    int step2_y = is_large ? 74 : 0;
    int title_y = is_large ? 2 : 3;
    int count_y = h - (is_large ? 22 : 19);
    int curve_r = arc_r;
#endif

    graphics_context_set_fill_color(ctx, s_current_bg);
    graphics_fill_rect(ctx, b, 0, GCornerNone);

    // 1. 左側の円弧レール + 現在位置ドット
    GRect arc_rect = GRect(arc_cx - arc_r, cy - arc_r, arc_r * 2, arc_r * 2);
    graphics_context_set_stroke_color(ctx, s_current_fg);
    graphics_context_set_stroke_width(ctx, 2);
    graphics_draw_arc(ctx, arc_rect, GOvalScaleModeFitCircle,
                      DEG_TO_TRIGANGLE(deg_start), DEG_TO_TRIGANGLE(deg_end));
    graphics_context_set_stroke_width(ctx, 1);

    int denom = (s_activity_count > 1) ? (s_activity_count - 1) : 1;
    int deg_span = deg_end - deg_start;
    int deg = deg_end - (deg_span * s_preview_activity_idx) / denom;
    int32_t ang = DEG_TO_TRIGANGLE(deg);
    int dot_x = arc_cx + (sin_lookup(ang) * arc_r) / TRIG_MAX_RATIO;
    int dot_y = cy - (cos_lookup(ang) * arc_r) / TRIG_MAX_RATIO;
    graphics_context_set_fill_color(ctx, s_current_fg);
    graphics_fill_circle(ctx, GPoint(dot_x, dot_y), is_large ? 5 : 4);

    // 2. 上部タイトル & 下部カウンタ
    graphics_context_set_text_color(ctx, s_current_fg);
    GFont title_font = fonts_get_system_font(is_large ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD);
    graphics_draw_text(ctx, "ACTIVITY",
        title_font,
        GRect(0, title_y, header_w, is_large ? 26 : 20),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

    char count_buf[16];
    snprintf(count_buf, sizeof(count_buf), "%d / %d", s_preview_activity_idx + 1, s_activity_count);
    graphics_draw_text(ctx, count_buf,
        fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
        GRect(0, count_y, header_w, 16),
        GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

    // 3. 円弧に沿ってカーブ配置する項目リスト
    for (int off = -max_offset; off <= max_offset; off++) {
        if (off != 0 && s_activity_count <= 1) continue;
        if ((off == -2 || off == 2) && s_activity_count <= 3) continue;

        int idx = (s_preview_activity_idx + off + s_activity_count * 2) % s_activity_count;
        const char *name = s_activities[idx].name;

        if (off == 0) {
            int pill_h = is_large ? 40 : 34;
            int pill_y = cy - pill_h / 2;
            int pill_x = base_left;
            int pill_w = right_limit - pill_x;
            graphics_context_set_fill_color(ctx, s_current_fg);
            graphics_fill_rect(ctx, GRect(pill_x, pill_y, pill_w, pill_h), pill_h / 2, GCornersAll);

            int text_pad = 0;
            int h_pad = is_large ? 16 : 12;
            GFont sel_font = pick_fitting_bold_font(name, pill_w - h_pad, is_large, &text_pad);
            graphics_context_set_text_color(ctx, s_current_bg);
            graphics_draw_text(ctx, name, sel_font,
                GRect(pill_x + (is_large ? 10 : 8), pill_y + text_pad, pill_w - h_pad, pill_h - text_pad),
                GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
        } else {
            int abs_off = (off < 0) ? -off : off;
            int dy = (abs_off == 1) ? (off * step1_y) : ((off < 0 ? -1 : 1) * step2_y);
            int chord_half = round_isqrt(curve_r * curve_r - dy * dy);
            int curve_x = (curve_r - chord_half) + base_left;
            int item_h = (abs_off == 1) ? (is_large ? 26 : 22) : 18;
            int item_y = cy + dy - item_h / 2;
            int item_w = right_limit - curve_x;
            if (item_w < 30) item_w = 30;

            GFont item_font;
            if (abs_off == 1) {
                item_font = fonts_get_system_font(is_large ? FONT_KEY_GOTHIC_24 : FONT_KEY_GOTHIC_18);
            } else {
                item_font = fonts_get_system_font(FONT_KEY_GOTHIC_14);
            }

            graphics_context_set_text_color(ctx, s_current_fg);
            graphics_draw_text(ctx, name, item_font,
                GRect(curve_x + 6, item_y, item_w - 6, item_h),
                GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
        }
    }
}
#endif

void ui_activity_picker_create(Window *window, ActionBarLayer *action_bar, ActivityType initial_type, GColor main_bg, GColor main_fg) {
    if (s_activity_picker_layer != NULL) return;
    if (s_activity_count == 0) {
        ui_activity_picker_init();
    }
    s_current_bg = main_bg;
    s_current_fg = main_fg;
    s_is_activity_picking = true;
    ui_activity_picker_set_selected_id((uint8_t)initial_type);
    
    Layer *wl = window_get_root_layer(window);
    GRect b = layer_get_bounds(wl);
#if defined(PBL_PLATFORM_APLITE)
    int h3 = b.size.h / 3;
    int w = b.size.w - ACTION_BAR_WIDTH;
    s_activity_picker_layer = layer_create(GRect(0, h3, w, b.size.h - h3));
#else
    s_activity_picker_layer = layer_create(GRect(0, 0, b.size.w, b.size.h));
#endif
    layer_set_update_proc(s_activity_picker_layer, activity_picker_update_proc);
    if (action_bar) layer_insert_below_sibling(s_activity_picker_layer, action_bar_layer_get_layer(action_bar));
    else layer_add_child(wl, s_activity_picker_layer);
}

void ui_activity_picker_destroy(void) {
    s_is_activity_picking = false;
    if (s_activity_picker_layer) {
        layer_destroy(s_activity_picker_layer);
        s_activity_picker_layer = NULL;
    }
}

bool ui_activity_picker_is_active(void) { return s_is_activity_picking; }

void ui_activity_picker_handle_up(void) {
    if (s_activity_count <= 0) return;
    s_preview_activity_idx = (s_preview_activity_idx - 1 + s_activity_count) % s_activity_count;
    if (s_activity_picker_layer) layer_mark_dirty(s_activity_picker_layer);
}

void ui_activity_picker_handle_down(void) {
    if (s_activity_count <= 0) return;
    s_preview_activity_idx = (s_preview_activity_idx + 1) % s_activity_count;
    if (s_activity_picker_layer) layer_mark_dirty(s_activity_picker_layer);
}

uint8_t ui_activity_picker_get_selected_id(void) {
    if (s_preview_activity_idx >= 0 && s_preview_activity_idx < s_activity_count) {
        return s_activities[s_preview_activity_idx].id;
    }
    return 0;
}

void ui_activity_picker_set_selected_id(uint8_t id) {
    if (s_activity_count == 0) ui_activity_picker_init();
    for (int i = 0; i < s_activity_count; i++) {
        if (s_activities[i].id == id) {
            s_preview_activity_idx = i;
            if (s_activity_picker_layer) layer_mark_dirty(s_activity_picker_layer);
            return;
        }
    }
    s_preview_activity_idx = 0;
    if (s_activity_picker_layer) layer_mark_dirty(s_activity_picker_layer);
}

ActivityType ui_activity_picker_get_preview_activity(void) {
    return (ActivityType)ui_activity_picker_get_selected_id();
}

void ui_activity_picker_set_preview_activity(ActivityType type) {
    ui_activity_picker_set_selected_id((uint8_t)type);
}

void ui_activity_picker_update_colors(GColor main_bg, GColor main_fg) {
    s_current_bg = main_bg;
    s_current_fg = main_fg;
    if (s_activity_picker_layer) layer_mark_dirty(s_activity_picker_layer);
}
