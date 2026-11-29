#pragma once
#include "../app_state.h"

void ui_metric_render_page(GContext *ctx, GRect bounds, const MetricPageData *page, bool is_inverted, GColor main_bg, GColor main_fg, int screen_width);
void ui_graph_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor fg_color);
void ui_mid_bg_layer_update_proc(Layer *layer, GContext *ctx, uint8_t app_state, GColor main_bg, GColor main_fg, bool is_discard_confirm);
void ui_offline_cycle_mid_page(void);
int ui_offline_get_mid_page_idx(void);
void ui_offline_set_mid_page_idx(int idx);
