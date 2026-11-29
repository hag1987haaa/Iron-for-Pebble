#pragma once

#include <pebble.h>

typedef struct {
    uint32_t timestamp;
    uint8_t hr;           // 0 if unavailable / invalid (< 30)
    int32_t total_steps;  // Today's cumulative steps from Pebble Health
    uint8_t step_delta;   // Steps delta since previous workout tick (clamped 0..255)
    bool has_hr_sensor;
    bool should_emit_hr;
    bool should_emit_steps;
} HealthMonitorSample;

void health_monitor_init(void);
void health_monitor_deinit(void);

bool health_monitor_has_hr_sensor(void);
void health_monitor_set_hr_interval(int32_t interval);
int32_t health_monitor_get_hr_interval(void);

// Poll current HR value for UI display (called once per second)
int health_monitor_poll_current_hr(void);

// Called once per second from tick_handler.
// Manages HR sampling period (including burst mode) and produces a 1Hz sample while active.
// Returns true if a workout sample was produced (i.e. is_active == true and PBL_HEALTH is available).
bool health_monitor_on_tick(bool is_active, HealthMonitorSample *out_sample);
