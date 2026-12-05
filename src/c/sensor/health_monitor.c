#include "health_monitor.h"
#include "../app_state.h"
#include <stdlib.h>

static bool s_has_hr_sensor = false;
static int32_t s_hr_interval_setting = 1;

#if defined(PBL_HEALTH)
static int s_current_hr = 0;
static int s_seconds_counter = 0;
static int s_last_sent_hr = 0;
static int s_hr_no_change_counter = 0;
static uint32_t s_current_sampling_period = 9999;
static bool s_was_active = false;
static int32_t s_prev_total_steps = -1;
#endif

void health_monitor_init(void) {
#if defined(PBL_HEALTH)
    time_t now = time(NULL);
    s_has_hr_sensor = (health_service_metric_accessible(HealthMetricHeartRateBPM, now, now)
                       & HealthServiceAccessibilityMaskAvailable) != 0;
    if (s_has_hr_sensor) {
        if (persist_exists(PK_HR_INTERVAL)) {
            s_hr_interval_setting = persist_read_int(PK_HR_INTERVAL);
        } else {
            s_hr_interval_setting = 1;
        }
    } else {
        s_hr_interval_setting = 0;
    }
    s_current_hr = 0;
    s_seconds_counter = 0;
    s_last_sent_hr = 0;
    s_hr_no_change_counter = 0;
    s_current_sampling_period = 9999;
    s_was_active = false;
    s_prev_total_steps = -1;
#else
    s_has_hr_sensor = false;
#endif
}

void health_monitor_deinit(void) {
#if defined(PBL_HEALTH)
    if (s_has_hr_sensor) {
        health_service_set_heart_rate_sample_period(0);
    }
    s_current_sampling_period = 0;
    s_was_active = false;
#endif
}

bool health_monitor_has_hr_sensor(void) {
    return s_has_hr_sensor;
}

void health_monitor_set_hr_interval(int32_t interval) {
#if defined(PBL_HEALTH)
    if (s_has_hr_sensor) {
        s_hr_interval_setting = interval;
        persist_write_int(PK_HR_INTERVAL, interval);
    }
#else
    (void)interval;
#endif
}

int32_t health_monitor_get_hr_interval(void) {
    return s_hr_interval_setting;
}

int health_monitor_poll_current_hr(void) {
#if defined(PBL_HEALTH)
    if (!s_has_hr_sensor) {
        s_current_hr = 0;
        return 0;
    }
    HealthMetric metric_to_peek = (s_hr_interval_setting > 0)
        ? HealthMetricHeartRateRawBPM
        : HealthMetricHeartRateBPM;
    s_current_hr = (int)health_service_peek_current_value(metric_to_peek);
    return s_current_hr;
#else
    return 0;
#endif
}

bool health_monitor_on_tick(bool is_active, HealthMonitorSample *out_sample) {
#if defined(PBL_HEALTH)
    if (!is_active) {
        if (s_was_active) {
            if (s_has_hr_sensor && s_current_sampling_period != 0) {
                health_service_set_heart_rate_sample_period(0);
                s_current_sampling_period = 0;
            }
            s_was_active = false;
            s_prev_total_steps = -1;
        }
        return false;
    }

    if (!s_was_active) {
        s_seconds_counter = 0;
        s_last_sent_hr = 0;
        s_hr_no_change_counter = 0;
        s_current_sampling_period = 9999;
        s_prev_total_steps = (int32_t)health_service_sum_today(HealthMetricStepCount);
        s_was_active = true;
    }

    s_seconds_counter++;

    bool should_emit_steps = (s_seconds_counter % 5 == 0);
    bool should_emit_hr = false;

    if (s_has_hr_sensor) {
        uint32_t target_sample_period = 0;
        int32_t interval = s_hr_interval_setting;
        const int BURST_APPLIES_ABOVE_INTERVAL = 10;
        bool burst_mode_applies = (interval > BURST_APPLIES_ABOVE_INTERVAL);

        if (burst_mode_applies) {
            const int BURST_TOTAL_DURATION = 10;
            const int BURST_WARMUP_DURATION = 5;
            int seconds_into_cycle = (s_seconds_counter - 1) % interval;
            bool is_in_burst_window = (seconds_into_cycle < BURST_TOTAL_DURATION);

            if (is_in_burst_window) {
                target_sample_period = 1;
                if (seconds_into_cycle >= BURST_WARMUP_DURATION) {
                    should_emit_hr = true;
                }
            } else {
                target_sample_period = 0;
            }
        } else {
            if (interval < 0) {
                target_sample_period = (uint32_t)abs(interval);
            } else if (interval > 0) {
                target_sample_period = 1;
            } else {
                target_sample_period = 0;
            }

            bool hr_value_changed = (s_current_hr != s_last_sent_hr);
            if (!hr_value_changed) {
                s_hr_no_change_counter++;
            }
            should_emit_hr = hr_value_changed || (s_hr_no_change_counter >= 5);
        }

        if (target_sample_period != s_current_sampling_period) {
            health_service_set_heart_rate_sample_period(target_sample_period);
            s_current_sampling_period = target_sample_period;
        }

        if (should_emit_hr) {
            s_last_sent_hr = s_current_hr;
            s_hr_no_change_counter = 0;
        }
    }

    int32_t total_steps = (int32_t)health_service_sum_today(HealthMetricStepCount);
    int32_t raw_delta = 0;
    if (s_prev_total_steps >= 0 && total_steps >= s_prev_total_steps) {
        raw_delta = total_steps - s_prev_total_steps;
    }
    s_prev_total_steps = total_steps;
    if (raw_delta > 255) {
        raw_delta = 255;
    }

    if (out_sample) {
        out_sample->timestamp = (uint32_t)time(NULL);
        out_sample->hr = (s_has_hr_sensor && s_current_hr >= 30 && s_current_hr <= 250)
            ? (uint8_t)s_current_hr
            : 0;
        out_sample->total_steps = total_steps;
        out_sample->step_delta = (uint8_t)raw_delta;
        out_sample->has_hr_sensor = s_has_hr_sensor;
        out_sample->should_emit_hr = should_emit_hr;
        out_sample->should_emit_steps = should_emit_steps;
    }

    return true;
#else
    (void)is_active;
    (void)out_sample;
    return false;
#endif
}
