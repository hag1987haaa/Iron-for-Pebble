#pragma once
#include "../app_state.h"

typedef struct {
    const char *hour;
    const char *min;
    const char *sec;
    bool is_long_workout;
    bool show_activity_name;
    ActivityType activity;
} UpperDisplayState;

void ui_upper_layer_update_proc(
    Layer *layer,
    GContext *ctx,
    uint8_t app_state,
    GColor main_bg,
    GColor main_fg,
    const UpperDisplayState *state
);
