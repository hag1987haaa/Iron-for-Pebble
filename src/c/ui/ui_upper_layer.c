#include "ui_upper_layer.h"
#include "ui_activity_picker.h"

static void render_activity_header_box(GContext *ctx, GRect b, int active_w, GColor main_bg, GColor main_fg, ActivityType activity) {
    const char *act_name = ui_activity_picker_get_name_by_id((uint8_t)activity);
    int box_h = 38;
#if defined(PBL_PLATFORM_CHALK)
    box_h = 34;
    int box_y = b.size.h - box_h - 4;
    int box_x = 26;
    int box_w = 108;
#elif defined(PBL_PLATFORM_GABBRO)
    int box_y = b.size.h - box_h - 6;
    int box_x = 30;
    int box_w = 176;
#else
    int box_y = (b.size.h - box_h) / 2;
    int box_x = 2;
    int box_w = active_w - 4;
#endif
    if (box_y < 2) box_y = 2;
    graphics_context_set_fill_color(ctx, main_fg);
    graphics_fill_rect(ctx, GRect(box_x, box_y, box_w, box_h), 5, GCornersAll);

    // ピッカーと同じ GOTHIC_28_BOLD を基本とし、狭い機種で幅を超える長い名前だけ自動縮小
    GFont act_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
    int text_y = box_y + 2;
    int text_h = 34;
    int max_text_w = box_w - 6;
    GSize sz = graphics_text_layout_get_content_size(act_name, act_font, GRect(0, 0, 300, 40),
                                                     GTextOverflowModeWordWrap, GTextAlignmentLeft);
    if (sz.w > max_text_w) {
        act_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
        text_y = box_y + 4;
        text_h = 28;
        sz = graphics_text_layout_get_content_size(act_name, act_font, GRect(0, 0, 300, 40),
                                                   GTextOverflowModeWordWrap, GTextAlignmentLeft);
        if (sz.w > max_text_w) {
            act_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
            text_y = box_y + 7;
            text_h = 22;
        }
    }

    graphics_context_set_text_color(ctx, main_bg);
    graphics_draw_text(ctx, act_name, act_font,
                       GRect(box_x + 2, text_y, box_w - 4, text_h),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

void ui_upper_layer_update_proc(
    Layer *layer,
    GContext *ctx,
    uint8_t app_state,
    GColor main_bg,
    GColor main_fg,
    const UpperDisplayState *state
) {
    if (!state) return;

    graphics_context_set_text_color(ctx, main_fg);

    GRect b = layer_get_bounds(layer);
#if defined(PBL_ROUND)
    int active_w = b.size.w;
#else
    int active_w = b.size.w - ACTION_BAR_WIDTH;
#endif

    // 計測開始前 (IDLE / PREPARING / READY) は 2秒周期でワークアウト種別名と 00:00 を交互表示
    if (app_state < 3 && state->show_activity_name) {
        render_activity_header_box(ctx, b, active_w, main_bg, main_fg, state->activity);
        return;
    }

    int upper_h = b.size.h;

#if defined(PBL_PLATFORM_APLITE)
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM);
    int y_mmss = (upper_h / 2) - 18;
    int h_mmss = 40;
    int y_long = y_mmss;
    int h_long = 40;
#elif defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT)
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_38_BOLD_NUMBERS);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM);
    int y_mmss = (upper_h / 2) - 20;
    int h_mmss = 50;
    int y_long = y_mmss + 4;
    int h_long = 50;
#elif defined(PBL_PLATFORM_CHALK)
    // 丸画面 (180x180, upper_h=66): 1時間超は「H:」(小) と「MM:SS」(大) を分割配置
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_20_BOLD_NUMBERS);
    int y_mmss = upper_h - 48;
    int h_mmss = 50;
    GRect rect_hour_5 = GRect(10, upper_h - 26, 26, 50);
    int ms_x_5 = 33;
    int ms_y_5 = upper_h - 48;
    int ms_h_5 = 50;
#elif defined(PBL_PLATFORM_EMERY)
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_60_NUMBERS_AM_PM);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    int y_mmss = (upper_h / 2) - 36;
    int h_mmss = 68;
    int y_long = (upper_h / 2) - 26;
    int h_long = 60;
#elif defined(PBL_PLATFORM_GABBRO)
    // 丸画面 (260x260, upper_h=95): 1時間超は「H:」(小) と「MM:SS」(大) を分割配置
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_60_NUMBERS_AM_PM);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_38_BOLD_NUMBERS);
    int y_mmss = upper_h - 68;
    int h_mmss = 72;
    GRect rect_hour_5 = GRect(0, upper_h - 46, 48, 72);
    int ms_x_5 = 48;
    int ms_y_5 = upper_h - 68;
    int ms_h_5 = 72;
#else
    GFont font_huge = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    GFont font_long = fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
    int y_mmss = (upper_h / 2) - 25;
    int h_mmss = 50;
    int y_long = y_mmss + 4;
    int h_long = 50;
#endif

    if (state->is_long_workout) {
#if defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
        char h_str[16];
        snprintf(h_str, sizeof(h_str), "%s:", state->hour);
        char ms_str[16];
        snprintf(ms_str, sizeof(ms_str), "%s:%s", state->min, state->sec);

        graphics_draw_text(ctx, h_str, font_long, rect_hour_5,
                           GTextOverflowModeWordWrap, GTextAlignmentRight, NULL);

        GRect ms_rect = GRect(ms_x_5, ms_y_5, active_w - ms_x_5, ms_h_5);
        graphics_draw_text(ctx, ms_str, font_huge, ms_rect,
                           GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
#else
        char hms_str[32];
        snprintf(hms_str, sizeof(hms_str), "%s:%s:%s", state->hour, state->min, state->sec);
        GRect hms_rect = GRect(0, y_long, active_w, h_long);
        graphics_draw_text(ctx, hms_str, font_long, hms_rect,
                           GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
#endif
    } else {
        char mm_ss_str[16];
        snprintf(mm_ss_str, sizeof(mm_ss_str), "%s:%s", state->min, state->sec);

        GRect rect3 = GRect(0, y_mmss, active_w, h_mmss);
        graphics_draw_text(ctx, mm_ss_str, font_huge, rect3,
                           GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    }
}
