#include "ui_graph_layer.h"
#include "ui_mid_layer.h"
#include "ui_marquee.h"
#include "../comm/graph_data.h"
#include "../comm/comm_service.h"

#if IRON_OFFLINE_BUFFER_ENABLED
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
#endif

typedef enum {
    GRAPH_LABEL_NONE = 0,
    GRAPH_LABEL_NUMERIC_FMT,
    GRAPH_LABEL_MAX_STR,
} GraphLabelMode;

typedef struct {
    bool is_bar;
    bool invert_y;
    bool zero_is_bottom;
    bool zero_based_bar;
    bool min_bar_height;
    bool allow_non_positive;
    bool clamp_min_zero;
    bool flat_expand_both;
    bool use_fixed_margin;
    int16_t default_min;
    int16_t default_max;
    int16_t flat_delta;
    int16_t min_margin;
    int16_t bar_bottom_pad;
    int16_t bar_top_pad;
    GraphLabelMode label_mode;
    const char *label_fmt;
    uint8_t label_width;
} GraphStyleSpec;

static const GraphStyleSpec s_graph_specs[8] = {
    // 0: PACE (折れ線・Y軸反転)
    { .is_bar = false, .invert_y = true, .zero_is_bottom = true, .clamp_min_zero = true,
      .default_min = 0, .default_max = 1, .flat_delta = 1, .min_margin = 10,
      .label_mode = GRAPH_LABEL_NONE },
    // 1: SPEED (棒グラフ・0基準)
    { .is_bar = true, .zero_based_bar = true, .min_bar_height = false,
      .label_mode = GRAPH_LABEL_NONE },
    // 2: HR (棒グラフ・オートスケール・旧互換)
    { .is_bar = true, .zero_based_bar = false, .min_bar_height = true, .clamp_min_zero = true,
      .default_min = 60, .default_max = 120, .flat_delta = 10, .bar_bottom_pad = 20, .bar_top_pad = 10,
      .label_mode = GRAPH_LABEL_NONE },
    // 3: ELEVATION (折れ線・mラベル・負値許容)
    { .is_bar = false, .invert_y = false, .zero_is_bottom = false, .allow_non_positive = true,
      .clamp_min_zero = false, .flat_expand_both = true,
      .default_min = 0, .default_max = 100, .flat_delta = 10, .min_margin = 5,
      .label_mode = GRAPH_LABEL_NUMERIC_FMT, .label_fmt = "%dm", .label_width = 42 },
    // 4: HR (折れ線・数値ラベル)
    { .is_bar = false, .invert_y = false, .zero_is_bottom = true, .clamp_min_zero = true,
      .default_min = 60, .default_max = 180, .flat_delta = 1, .min_margin = 5,
      .label_mode = GRAPH_LABEL_NUMERIC_FMT, .label_fmt = "%d", .label_width = 28 },
    // 5: CALORIES (棒グラフ・MAXラベル)
    { .is_bar = true, .zero_based_bar = true, .min_bar_height = false,
      .label_mode = GRAPH_LABEL_MAX_STR, .label_width = 48 },
    // 6: CADENCE (折れ線・数値ラベル)
    { .is_bar = false, .invert_y = false, .zero_is_bottom = true, .clamp_min_zero = true,
      .default_min = 0, .default_max = 100, .flat_delta = 1, .min_margin = 5,
      .label_mode = GRAPH_LABEL_NUMERIC_FMT, .label_fmt = "%d", .label_width = 28 },
    // 7: POWER (折れ線・Wラベル)
    { .is_bar = false, .invert_y = false, .zero_is_bottom = true, .clamp_min_zero = true,
      .default_min = 0, .default_max = 200, .flat_delta = 10, .min_margin = 10,
      .label_mode = GRAPH_LABEL_NUMERIC_FMT, .label_fmt = "%dW", .label_width = 36 },
};

static const GraphStyleSpec s_graph_fallback_spec = {
    .is_bar = false, .invert_y = false, .zero_is_bottom = true, .clamp_min_zero = true,
    .use_fixed_margin = true,
    .default_min = 0, .default_max = 100, .flat_delta = 1, .min_margin = 5,
    .label_mode = GRAPH_LABEL_NUMERIC_FMT, .label_fmt = "%d", .label_width = 28,
};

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

static void render_lower_graph(GContext *ctx, GRect b, int active_w) {
#if defined(PBL_PLATFORM_CHALK)
    const int graph_margin_l = 28;
    const int graph_margin_r = 28;
    const int bottom_margin = 12;
    const int lbl_margin_l = 18;
    const int lbl_margin_r = 54;
#elif defined(PBL_PLATFORM_GABBRO)
    const int graph_margin_l = 38;
    const int graph_margin_r = 38;
    const int bottom_margin = 16;
    const int lbl_margin_l = 24;
    const int lbl_margin_r = 70;
#else
    const int graph_margin_l = 4;
    const int graph_margin_r = 0;
    const int bottom_margin = 0;
    const int lbl_margin_l = 4;
    const int lbl_margin_r = 4;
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

    graphics_draw_text(ctx, graph_data_get_y_label(), fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
        GRect(lbl_margin_l, 4, active_w - lbl_margin_l - lbl_margin_r, 16), 0, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, graph_data_get_x_label(), fonts_get_system_font(FONT_KEY_GOTHIC_14),
        GRect(lbl_margin_l, 4, active_w - lbl_margin_l - lbl_margin_r, 16), 0, GTextAlignmentRight, NULL);
    if (graph_count <= 0) return;

    const GraphStyleSpec *spec = (graph_id >= 0 && graph_id < (int)ARRAY_LENGTH(s_graph_specs))
        ? &s_graph_specs[graph_id]
        : &s_graph_fallback_spec;

    int mah = (ah * 70) / 100;

    // データ全体の min / max 探索
    int p_min = 999999, p_max = -999999;
    for (int i = 0; i < graph_count; i++) {
        int pt = graph_data_get_point(i);
        if (spec->allow_non_positive || pt > 0) {
            if (pt > p_max) p_max = pt;
            if (pt < p_min) p_min = pt;
        }
    }

    int plot_min = 0, plot_max = 1;
    if (spec->is_bar && spec->zero_based_bar) {
        if (p_max < 1) p_max = 1;
        plot_min = 0;
        plot_max = p_max;
    } else {
        if (p_min == 999999) {
            p_min = spec->default_min;
            p_max = spec->default_max;
        }
        if (p_max == p_min) {
            if (spec->flat_expand_both) {
                p_max += spec->flat_delta;
                p_min -= spec->flat_delta;
            } else {
                p_max = p_min + spec->flat_delta;
            }
        }
        if (spec->is_bar) {
            plot_min = (spec->clamp_min_zero && p_min <= spec->bar_bottom_pad) ? 0 : (p_min - spec->bar_bottom_pad);
            plot_max = p_max + spec->bar_top_pad;
        } else {
            int margin = spec->use_fixed_margin ? spec->min_margin : ((p_max - p_min) / 4);
            if (margin < spec->min_margin) margin = spec->min_margin;
            plot_min = (spec->clamp_min_zero && p_min <= margin) ? 0 : (p_min - margin);
            plot_max = p_max + margin;
        }
    }

    if (spec->is_bar) {
        draw_bar_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, spec->min_bar_height);
    } else {
        draw_line_plot(ctx, pl, bw, base_y, mah, graph_count, plot_min, plot_max, spec->invert_y, spec->zero_is_bottom);
    }

    if (spec->label_mode == GRAPH_LABEL_NUMERIC_FMT && spec->label_fmt) {
        char max_str[16], min_str[16];
        snprintf(max_str, sizeof(max_str), spec->label_fmt, p_max);
        snprintf(min_str, sizeof(min_str), spec->label_fmt, p_min);
        draw_side_labels(ctx, active_w, lbl_margin_r, base_y, max_str, min_str, spec->label_width);
    } else if (spec->label_mode == GRAPH_LABEL_MAX_STR) {
        draw_side_labels(ctx, active_w, lbl_margin_r, base_y, graph_data_get_max_label(), NULL, spec->label_width);
    }
}

// 下段表示のメインディスパッチャ
// 優先順位: 1. マーキー/通知 -> 2. オフラインバッファ -> 3. 下段数値ページ -> 4. 下段グラフ
void ui_graph_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor fg_color) {
    if (app_state < 3 && app_state != 6) return;
    // 1. マーキー・カスタム通知表示中は下段描画を譲る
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
    // 2. BT切断中・ローカルオフライン計測時はバッファ蓄積時間の固定数値表示
    if (app_state == 3 && (comm_service_is_offline() || comm_service_is_local_offline_session())) {
        MetricPageData buf_page;
        build_offline_lower_buffer_page(&buf_page);
        ui_metric_render_page(ctx, GRect(0, 0, active_w, b.size.h), &buf_page, false, GColorBlack, fg_color, wt);
        return;
    }
#endif

    // 3. 下段テキスト数値ページモード
    if (!graph_data_is_lower_graph_mode()) {
        const LowerPageData *page = graph_data_get_current_lower_page();
        if (page && page->name[0] != 0) {
            ui_metric_render_page(ctx, GRect(0, 0, active_w, b.size.h), page, false, GColorBlack, fg_color, wt);
        }
        return;
    }

    // 4. 下段グラフモード
    render_lower_graph(ctx, b, active_w);
}
