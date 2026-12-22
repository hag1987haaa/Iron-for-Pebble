#include "../ui/ui_map.h"
#include "../ui/ui_course_picker.h"
#include "../ui/ui_activity_picker.h"
#include "../ui/ui_marquee.h"
#include "../ui/ui_color_picker.h"
#include "../ui/ui_mic_visualizer.h"
#include "../ui/ui_mid_layer.h"
#include "../sensor/health_monitor.h"
#include "telemetry_buffer.h"
#include "comm_service.h"

// ============================================================================
// バイブレーション パターン定義 (テーマ曲再現: 帝国のマーチ & Walking on Sunshine)
// ============================================================================

// 1. IN ZONE: ト・ト・トン♪ (軽快な3連タップ)
static const uint32_t s_vibe_in_zone_durations[] = { 100, 80, 100, 80, 100 };
static const VibePattern s_vibe_in_zone = {
    .durations = s_vibe_in_zone_durations,
    .num_segments = ARRAY_LENGTH(s_vibe_in_zone_durations),
};

// 2. TOO HIGH: 帝国のマーチ（ダース・ベイダー: 心拍上がりすぎ・ダークサイド警報）
// 全パートを1つの統合パターンに集約し、OSハードウェアで一発再生（全17セグメント、合計3,900ms）
// パート1: 400(ON), 200(OFF), 400(ON), 200(OFF), 400(ON), 200(OFF)
// パート2: 220(ON), 120(OFF), 150(ON),  60(OFF), 420(ON), 160(OFF)
// パート3: 220(ON), 120(OFF), 150(ON),  60(OFF), 420(ON)
static const uint32_t s_vader_durations[] = {
    400, 200, 400, 200, 400, 200,
    220, 120, 150,  60, 420, 160,
    220, 120, 150,  60, 420
};
static const VibePattern s_vader_pattern = {
    .durations = s_vader_durations,
    .num_segments = ARRAY_LENGTH(s_vader_durations),
};

// 3. TOO LOW: Walking on Sunshine (ベースライン: 心拍不足・ペースアップ促進)
// 全4小節を一発再生（全27セグメント、合計3,480ms / 軽快なアップテンポシャッフル）
// 1小節目 (3音): 80(ON), 160(OFF), 80(ON), 160(OFF), 240(ON), 80(OFF) = 800ms
// 2小節目 (4音): 80(ON), 160(OFF), 80(ON), 160(OFF),  80(ON), 80(OFF), 240(ON), 80(OFF) = 960ms
// 3小節目 (3音): 80(ON), 160(OFF), 80(ON), 160(OFF), 240(ON), 80(OFF) = 800ms
// 4小節目 (4音): 80(ON), 160(OFF), 80(ON), 160(OFF),  80(ON), 80(OFF), 280(ON: フィニッシュ長音) = 920ms
static const uint32_t s_sunshine_durations[] = {
    80, 160, 80, 160, 240, 80,
    80, 160, 80, 160,  80, 80, 240, 80,
    80, 160, 80, 160, 240, 80,
    80, 160, 80, 160,  80, 80, 280
};
static const VibePattern s_sunshine_pattern = {
    .durations = s_sunshine_durations,
    .num_segments = ARRAY_LENGTH(s_sunshine_durations),
};

static AppTimer *s_vibe_busy_timer = NULL;
static int s_current_vibe_cmd = 0;

static void vibe_busy_timer_callback(void *context) {
    s_vibe_busy_timer = NULL;
    s_current_vibe_cmd = 0;
}

static void cancel_vibe_chain(void) {
    if (s_vibe_busy_timer) {
        app_timer_cancel(s_vibe_busy_timer);
        s_vibe_busy_timer = NULL;
    }
    s_current_vibe_cmd = 0;
    vibes_cancel();
}

static void trigger_vader_theme(void) {
    if (s_current_vibe_cmd == 21) {
        return; // すでに帝国のマーチ演奏中なら多重起動・リセットを完全遮断
    }
    cancel_vibe_chain();
    s_current_vibe_cmd = 21;
    vibes_enqueue_custom_pattern(s_vader_pattern);
    // 全体演奏時間(3,900ms)の間ロックを維持
    s_vibe_busy_timer = app_timer_register(3900, vibe_busy_timer_callback, NULL);
}

static void trigger_sunshine_theme(void) {
    if (s_current_vibe_cmd == 22) {
        return; // すでにWalking on Sunshine演奏中なら多重起動・リセットを完全遮断
    }
    cancel_vibe_chain();
    s_current_vibe_cmd = 22;
    vibes_enqueue_custom_pattern(s_sunshine_pattern);
    // 全体演奏時間(3,480ms)の間ロックを維持
    s_vibe_busy_timer = app_timer_register(3480, vibe_busy_timer_callback, NULL);
}

static CompanionType s_companion_type = COMPANION_TYPE_UNKNOWN;

CompanionType comm_service_get_companion_type(void) {
    return s_companion_type;
}

static CommServiceUIUpdateCallback s_ui_update_cb = NULL;
static CommServiceGraphDirtyCallback s_graph_dirty_cb = NULL;

static char *s_time_hour_buf = NULL;
static char *s_time_min_buf = NULL;
static char *s_time_sec_buf = NULL;
static char *s_dist_buf = NULL;
static char *s_hr_buf = NULL;
static char *s_step_buf = NULL;
static uint8_t *s_app_state_ptr = NULL;
static bool s_is_auto_paused = false;

bool comm_service_is_auto_paused(void) {
    return s_is_auto_paused;
}

#define COCKPIT_SLOTS_PERSIST_MAGIC 0x49524350u // "IRCP"

typedef struct __attribute__((__packed__)) {
    uint32_t magic;
    uint8_t types[COCKPIT_SLOT_COUNT];
} PersistedCockpitSlots;

static CockpitSlot s_cockpit_slots[COCKPIT_SLOT_COUNT] = {
    { COCKPIT_SLOT_DISTANCE, "" },
    { COCKPIT_SLOT_STEPS, "" },
    { COCKPIT_SLOT_HR, "" },
    { COCKPIT_SLOT_CLOCK, "" },
};
static uint8_t s_persisted_cockpit_types[COCKPIT_SLOT_COUNT] = {
    COCKPIT_SLOT_DISTANCE,
    COCKPIT_SLOT_STEPS,
    COCKPIT_SLOT_HR,
    COCKPIT_SLOT_CLOCK,
};
static bool s_cockpit_types_persisted = false;

static void load_cockpit_slots_from_persist(void) {
    if (!persist_exists(PK_COCKPIT_SLOTS)) return;
    PersistedCockpitSlots loaded;
    if (persist_read_data(PK_COCKPIT_SLOTS, &loaded, sizeof(loaded)) == (int)sizeof(loaded) &&
        loaded.magic == COCKPIT_SLOTS_PERSIST_MAGIC) {
        for (int i = 0; i < COCKPIT_SLOT_COUNT; i++) {
            uint8_t type = loaded.types[i];
            if (type > COCKPIT_SLOT_TYPE_MAX) type = COCKPIT_SLOT_NONE;
            s_cockpit_slots[i].type = type;
            s_cockpit_slots[i].value[0] = '\0';
            s_persisted_cockpit_types[i] = type;
        }
        s_cockpit_types_persisted = true;
    }
}

static void parse_cockpit_data(const char *raw) {
    if (!raw || raw[0] == '\0') return;
    const char *p = raw;
    uint8_t new_types[COCKPIT_SLOT_COUNT];
    for (int i = 0; i < COCKPIT_SLOT_COUNT; i++) {
        new_types[i] = s_cockpit_slots[i].type;
    }

    int slot_idx = 0;
    while (*p && slot_idx < COCKPIT_SLOT_COUNT) {
        // Parse integer type before ','
        int parsed_type = 0;
        bool has_digit = false;
        while (*p && *p != ',' && *p != '|') {
            if (*p >= '0' && *p <= '9') {
                parsed_type = parsed_type * 10 + (*p - '0');
                has_digit = true;
            }
            p++;
        }
        uint8_t type = (has_digit && parsed_type >= 0 && parsed_type <= COCKPIT_SLOT_TYPE_MAX)
            ? (uint8_t)parsed_type
            : COCKPIT_SLOT_NONE;

        if (*p == ',') p++;

        // Copy value until '|' or end
        size_t len = 0;
        while (*p && *p != '|') {
            if (len + 1 < sizeof(s_cockpit_slots[slot_idx].value)) {
                s_cockpit_slots[slot_idx].value[len++] = *p;
            }
            p++;
        }
        s_cockpit_slots[slot_idx].value[len] = '\0';
        s_cockpit_slots[slot_idx].type = type;
        new_types[slot_idx] = type;

        if (*p == '|') p++;
        slot_idx++;
    }

    if (slot_idx > 0) {
        bool changed = !s_cockpit_types_persisted;
        for (int i = 0; i < COCKPIT_SLOT_COUNT; i++) {
            if (new_types[i] != s_persisted_cockpit_types[i]) {
                changed = true;
                break;
            }
        }
        if (changed) {
            PersistedCockpitSlots to_save;
            to_save.magic = COCKPIT_SLOTS_PERSIST_MAGIC;
            for (int i = 0; i < COCKPIT_SLOT_COUNT; i++) {
                to_save.types[i] = new_types[i];
                s_persisted_cockpit_types[i] = new_types[i];
            }
            persist_write_data(PK_COCKPIT_SLOTS, &to_save, sizeof(to_save));
            s_cockpit_types_persisted = true;
        }
    }
}

const CockpitSlot* comm_service_get_cockpit_slots(void) {
    return s_cockpit_slots;
}
static bool *s_is_long_workout_ptr = NULL;
static ActivityType *s_current_activity_ptr = NULL;
static bool s_map_open_requested = false;


static uint32_t s_current_elapsed_seconds = 0;
static bool s_map_transfer_in_progress = false;

#if IRON_OFFLINE_BUFFER_ENABLED
static bool s_bt_connected = true;
static bool s_link_lost = false;
static time_t s_last_rx_time = 0;
static int32_t s_local_workout_steps = 0;
static uint8_t s_latest_live_hr = 0;
static uint16_t s_telemetry_in_flight_count = 0;
static bool s_offline_session_in_flight = false;
static bool s_telemetry_syncing_backlog = false;
static bool s_peer_supports_telemetry_batch = false;
static uint8_t s_flush_fail_streak = 0;
static time_t s_last_attach_probe_ts = 0;
static bool s_waking_phone = false;
static bool s_wake_up_acked = false;
static uint8_t s_wake_attempts = 0;
static AppTimer *s_wake_timer = NULL;
static AppTimer *s_wake_nudge_timer = NULL;
static AppTimer *s_telemetry_flush_timer = NULL;
static uint8_t s_telemetry_tx_buf[TELEMETRY_BATCH_HEADER_SIZE + TELEMETRY_MAX_SAMPLES_PER_PACKET * sizeof(TelemetrySlot)];

#define OFFLINE_SESSION_PERSIST_MAGIC 0x49524F53u // "IROS"
#define OFFLINE_SESSION_PACKET_SIZE 22
#define OFFLINE_SESSION_VERSION 1
#define OFFLINE_SESSION_STATE_ACTIVE   1
#define OFFLINE_SESSION_STATE_PAUSED   2
#define OFFLINE_SESSION_STATE_FINISHED 3

typedef struct __attribute__((__packed__)) {
    uint32_t magic;
    uint8_t active;                 // 1 while local offline workout is in progress (ACTIVE/PAUSED/FINISHED)
    uint8_t completed_pending_sync; // 1 after user saved offline workout and waiting for phone ACK
    uint8_t activity_type;
    uint8_t max_hr;
    uint32_t start_epoch;
    uint32_t end_epoch;
    uint32_t active_duration_sec;
    int32_t total_steps;
    uint32_t hr_sum;
    uint32_t hr_count;
} OfflineSessionMeta;

static OfflineSessionMeta s_offline_meta = {0};

static void persist_offline_session_meta(void) {
    if (s_offline_meta.active || s_offline_meta.completed_pending_sync) {
        s_offline_meta.magic = OFFLINE_SESSION_PERSIST_MAGIC;
        persist_write_data(PK_OFFLINE_SESSION, &s_offline_meta, sizeof(s_offline_meta));
    } else if (persist_exists(PK_OFFLINE_SESSION)) {
        persist_delete(PK_OFFLINE_SESSION);
    }
}

static void load_offline_session_meta(void) {
    memset(&s_offline_meta, 0, sizeof(s_offline_meta));
    if (!persist_exists(PK_OFFLINE_SESSION)) return;
    OfflineSessionMeta loaded;
    if (persist_read_data(PK_OFFLINE_SESSION, &loaded, sizeof(loaded)) == (int)sizeof(loaded) &&
        loaded.magic == OFFLINE_SESSION_PERSIST_MAGIC) {
        s_offline_meta = loaded;
    } else {
        persist_delete(PK_OFFLINE_SESSION);
    }
}

static void encode_offline_session_packet(uint8_t out_buf[OFFLINE_SESSION_PACKET_SIZE]) {
    uint8_t state_code = OFFLINE_SESSION_STATE_FINISHED;
    if (s_offline_meta.active && !s_offline_meta.completed_pending_sync) {
        state_code = (s_app_state_ptr && *s_app_state_ptr == 4)
            ? OFFLINE_SESSION_STATE_PAUSED
            : OFFLINE_SESSION_STATE_ACTIVE;
    }
    uint8_t flags = 0;
    if (telemetry_buffer_count() > 0) flags |= (1 << 0);
    uint8_t avg_hr = (s_offline_meta.hr_count > 0)
        ? (uint8_t)(s_offline_meta.hr_sum / s_offline_meta.hr_count)
        : 0;
    uint32_t start_ts = s_offline_meta.start_epoch;
    uint32_t end_ts = s_offline_meta.end_epoch;
    uint32_t dur = s_offline_meta.active_duration_sec;
    uint32_t steps = (s_offline_meta.total_steps > 0) ? (uint32_t)s_offline_meta.total_steps : 0;

    out_buf[0] = OFFLINE_SESSION_VERSION;
    out_buf[1] = state_code;
    out_buf[2] = s_offline_meta.activity_type;
    out_buf[3] = flags;
    out_buf[4] = (uint8_t)(start_ts & 0xFF);
    out_buf[5] = (uint8_t)((start_ts >> 8) & 0xFF);
    out_buf[6] = (uint8_t)((start_ts >> 16) & 0xFF);
    out_buf[7] = (uint8_t)((start_ts >> 24) & 0xFF);
    out_buf[8] = (uint8_t)(end_ts & 0xFF);
    out_buf[9] = (uint8_t)((end_ts >> 8) & 0xFF);
    out_buf[10] = (uint8_t)((end_ts >> 16) & 0xFF);
    out_buf[11] = (uint8_t)((end_ts >> 24) & 0xFF);
    out_buf[12] = (uint8_t)(dur & 0xFF);
    out_buf[13] = (uint8_t)((dur >> 8) & 0xFF);
    out_buf[14] = (uint8_t)((dur >> 16) & 0xFF);
    out_buf[15] = (uint8_t)((dur >> 24) & 0xFF);
    out_buf[16] = (uint8_t)(steps & 0xFF);
    out_buf[17] = (uint8_t)((steps >> 8) & 0xFF);
    out_buf[18] = (uint8_t)((steps >> 16) & 0xFF);
    out_buf[19] = (uint8_t)((steps >> 24) & 0xFF);
    out_buf[20] = avg_hr;
    out_buf[21] = s_offline_meta.max_hr;
}

static uint32_t next_flush_retry_delay_ms(void) {
    if (s_flush_fail_streak <= 1) return 3000;
    if (s_flush_fail_streak == 2) return 5000;
    if (s_flush_fail_streak == 3) return 10000;
    if (s_flush_fail_streak == 4) return 20000;
    return 30000;
}

static void schedule_telemetry_flush(uint32_t delay_ms);
static void try_flush_telemetry_internal(void);
#endif

static inline void format_2digits(char *buf, uint32_t val) {
    buf[0] = '0' + (char)((val / 10) % 10);
    buf[1] = '0' + (char)(val % 10);
    buf[2] = '\0';
}

static uint32_t parse_formatted_time(const char *raw) {
    if (!raw) return 0;
    uint32_t v1 = 0, v2 = 0, v3 = 0;
    int colons = 0;
    const char *p = raw;
    while (*p) {
        if (*p == ':') {
            colons++;
        } else if (*p >= '0' && *p <= '9') {
            if (colons == 0) v1 = v1 * 10 + (uint32_t)(*p - '0');
            else if (colons == 1) v2 = v2 * 10 + (uint32_t)(*p - '0');
            else if (colons == 2) v3 = v3 * 10 + (uint32_t)(*p - '0');
        }
        p++;
    }
    if (colons >= 2) {
        return v1 * 3600 + v2 * 60 + v3;
    } else if (colons == 1) {
        return v1 * 60 + v2;
    }
    return 0;
}

void comm_service_format_time_to_buffers(uint32_t total_sec) {
    uint32_t h = total_sec / 3600;
    uint32_t m = (total_sec % 3600) / 60;
    uint32_t s = total_sec % 60;

    if (h > 0) {
        if (s_is_long_workout_ptr) *s_is_long_workout_ptr = true;
        if (s_time_hour_buf) {
            if (h >= 10) {
                format_2digits(s_time_hour_buf, h);
            } else {
                s_time_hour_buf[0] = '0' + (char)h;
                s_time_hour_buf[1] = '\0';
            }
        }
        if (s_time_min_buf) format_2digits(s_time_min_buf, m);
        if (s_time_sec_buf) format_2digits(s_time_sec_buf, s);
    } else {
        if (s_is_long_workout_ptr) *s_is_long_workout_ptr = false;
        if (s_time_hour_buf) s_time_hour_buf[0] = '\0';
        if (s_time_min_buf) format_2digits(s_time_min_buf, m);
        if (s_time_sec_buf) format_2digits(s_time_sec_buf, s);
    }
}

bool comm_service_is_map_transfer_in_progress(void) {
    return s_map_transfer_in_progress;
}

void comm_service_increment_elapsed_seconds(void) {
    s_current_elapsed_seconds++;
    comm_service_format_time_to_buffers(s_current_elapsed_seconds);
}

uint32_t comm_service_get_elapsed_seconds(void) {
    return s_current_elapsed_seconds;
}

void comm_service_reset_elapsed_seconds(void) {
    s_current_elapsed_seconds = 0;
    comm_service_format_time_to_buffers(0);
}

bool comm_service_is_map_open_requested(void) { return s_map_open_requested; }
void comm_service_clear_map_open_request(void) { s_map_open_requested = false; }

void comm_service_set_ui_buffers(
    char *time_hour_buf, char *time_min_buf, char *time_sec_buf,
    char *dist_buf, char *hr_buf, char *step_buf,
    uint8_t *app_state_ptr, bool *is_long_workout_ptr,
    ActivityType *current_activity_ptr
) {
    s_time_hour_buf = time_hour_buf;
    s_time_min_buf = time_min_buf;
    s_time_sec_buf = time_sec_buf;
    s_dist_buf = dist_buf;
    s_hr_buf = hr_buf;
    s_step_buf = step_buf;
    s_app_state_ptr = app_state_ptr;
    s_is_long_workout_ptr = is_long_workout_ptr;
    s_current_activity_ptr = current_activity_ptr;
}

static AppEventID s_pending_button_event = EVENT_NONE;
static int s_pending_button_retry_count = 0;
static AppTimer *s_button_retry_timer = NULL;

static bool s_activity_dirty = false;
static ActivityType s_dirty_activity = ACTIVITY_RUNNING;
#if !defined(PBL_PLATFORM_APLITE)
static uint32_t s_courses_in_flight_mask = 0;
#endif
#if defined(PBL_MICROPHONE)
static DictationSession *s_dictation_session = NULL;
static char s_pending_voice_note[160] = "";
static bool s_voice_note_in_flight = false;
static AppTimer *s_voice_note_retry_timer = NULL;
static uint8_t s_voice_note_retry_count = 0;

static void show_voice_memo_banner(const char *msg) {
    if (!msg || msg[0] == '\0') return;
#if defined(PBL_COLOR)
    GColor pc = (GColor){.argb = ui_color_picker_get_personal_color_argb()};
    bool use_black = gcolor_equal(gcolor_legible_over(pc), GColorBlack);
    GColor fg = use_black ? GColorBlack : GColorWhite;
    GColor bg = pc;
#else
    GColor fg = GColorWhite;
    GColor bg = GColorBlack;
#endif
    uint8_t app_state = s_app_state_ptr ? *s_app_state_ptr : 0;
    ui_marquee_trigger_custom(msg, fg, bg, app_state);
}

static void voice_note_retry_timer_callback(void *context);

static void send_pending_voice_note_internal(void) {
    if (s_pending_voice_note[0] == '\0' || s_voice_note_in_flight) return;

    DictionaryIterator *iter;
    AppMessageResult res = app_message_outbox_begin(&iter);
    if (res == APP_MSG_OK) {
        dict_write_cstring(iter, MESSAGE_KEY_KEY_VOICE_NOTE, s_pending_voice_note);
        res = app_message_outbox_send();
        if (res == APP_MSG_OK) {
            s_voice_note_in_flight = true;
            if (s_voice_note_retry_timer) {
                app_timer_cancel(s_voice_note_retry_timer);
                s_voice_note_retry_timer = NULL;
            }
            return;
        }
    }

    if (s_voice_note_retry_count < 25) {
        s_voice_note_retry_count++;
        if (s_voice_note_retry_timer) {
            app_timer_cancel(s_voice_note_retry_timer);
            s_voice_note_retry_timer = NULL;
        }
        s_voice_note_retry_timer = app_timer_register(250, voice_note_retry_timer_callback, NULL);
    } else {
        s_pending_voice_note[0] = '\0';
        s_voice_note_in_flight = false;
        s_voice_note_retry_count = 0;
        s_voice_note_retry_timer = NULL;
        vibes_double_pulse();
        show_voice_memo_banner("NOTE SEND FAILED");
    }
}

static void voice_note_retry_timer_callback(void *context) {
    s_voice_note_retry_timer = NULL;
    send_pending_voice_note_internal();
}

static void dictation_status_callback(DictationSession *session, DictationSessionStatus status, char *transcription, void *context) {
    // transcription は s_dictation_session 内部バッファを指すため、必ず destroy より先にコピーする
    bool has_text = (status == DictationSessionStatusSuccess && transcription && transcription[0] != '\0');
    if (has_text) {
        snprintf(s_pending_voice_note, sizeof(s_pending_voice_note), "%s", transcription);
    }

    if (s_dictation_session) {
        dictation_session_destroy(s_dictation_session);
        s_dictation_session = NULL;
    }

    if (has_text) {
        s_voice_note_in_flight = false;
        s_voice_note_retry_count = 0;
        send_pending_voice_note_internal();
    } else if (status != DictationSessionStatusFailureSystemAborted) {
        vibes_double_pulse();
        show_voice_memo_banner("VOICE FAILED");
    }
}

static void start_voice_memo_dictation(void) {
    if (s_dictation_session) {
        dictation_session_stop(s_dictation_session);
        dictation_session_destroy(s_dictation_session);
        s_dictation_session = NULL;
    }
    s_dictation_session = dictation_session_create(sizeof(s_pending_voice_note), dictation_status_callback, NULL);
    if (!s_dictation_session) {
        vibes_double_pulse();
        show_voice_memo_banner("VOICE FAILED");
        return;
    }
    dictation_session_enable_confirmation(s_dictation_session, false);
    dictation_session_enable_error_dialogs(s_dictation_session, false);
    DictationSessionStatus st = dictation_session_start(s_dictation_session);
    if (st != DictationSessionStatusSuccess) {
        dictation_session_destroy(s_dictation_session);
        s_dictation_session = NULL;
        vibes_double_pulse();
        show_voice_memo_banner("VOICE FAILED");
    }
}
#endif

static void button_retry_timer_callback(void *context);

static void send_pending_button_event_internal(void) {
    if (s_pending_button_event == EVENT_NONE) return;

    DictionaryIterator *iter;
    AppMessageResult res = app_message_outbox_begin(&iter);
    if (res == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_KEY_EVENT, (int32_t)s_pending_button_event);
        if (s_pending_button_event == EVENT_BUTTON_UP_CLICK) {
            if (s_activity_dirty) {
                dict_write_int32(iter, MESSAGE_KEY_ACTIVITY_TYPE, (int32_t)s_dirty_activity);
            }
#if !defined(PBL_PLATFORM_APLITE)
            if (ui_course_picker_has_dirty()) {
                char courses_buf[180];
                uint32_t mask = 0;
                if (ui_course_picker_format_dirty(courses_buf, sizeof(courses_buf), &mask) > 0) {
                    dict_write_cstring(iter, MESSAGE_KEY_KEY_COURSES_DATA, courses_buf);
                    s_courses_in_flight_mask = mask;
                }
            }
#endif
        }
        res = app_message_outbox_send();
        if (res == APP_MSG_OK) {
            s_pending_button_event = EVENT_NONE;
            s_pending_button_retry_count = 0;
            if (s_button_retry_timer) {
                app_timer_cancel(s_button_retry_timer);
                s_button_retry_timer = NULL;
            }
            return;
        }
#if !defined(PBL_PLATFORM_APLITE)
        s_courses_in_flight_mask = 0;
#endif
    }

    if (s_pending_button_retry_count < 40) {
        s_pending_button_retry_count++;
        if (s_button_retry_timer) {
            app_timer_cancel(s_button_retry_timer);
            s_button_retry_timer = NULL;
        }
        s_button_retry_timer = app_timer_register(200, button_retry_timer_callback, NULL);
    } else {
        s_pending_button_event = EVENT_NONE;
        s_pending_button_retry_count = 0;
        s_button_retry_timer = NULL;
    }
}

static void button_retry_timer_callback(void *context) {
    s_button_retry_timer = NULL;
    send_pending_button_event_internal();
}

void comm_service_send_button_event(AppEventID event_id) {
    s_pending_button_event = event_id;
    s_pending_button_retry_count = 0;
    send_pending_button_event_internal();
}

void comm_service_send_map_state(int state) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_MAP_STATE, state);
        app_message_outbox_send();
    }
}

void comm_service_send_activity_type(ActivityType type) {
    s_activity_dirty = true;
    s_dirty_activity = type;
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_ACTIVITY_TYPE, (int32_t)type);
        app_message_outbox_send();
    }
}

void comm_service_send_mid_id(int mid_id) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_MID_ID, mid_id);
        app_message_outbox_send();
    }
}

void comm_service_send_lower_id(int lower_id) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_LOWER_ID, lower_id);
        app_message_outbox_send();
    }
}

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
void comm_service_send_media_event(AppEventID event_id) {
    comm_service_send_button_event(event_id);
}

void comm_service_send_touch_pan(int16_t dx, int16_t dy) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_KEY_PAN_DX, (int32_t)dx);
        dict_write_int32(iter, MESSAGE_KEY_KEY_PAN_DY, (int32_t)dy);
        app_message_outbox_send();
    }
}
#endif

void comm_service_send_health_data(bool send_steps, bool send_hr, int steps, int hr) {
    DictionaryIterator *it;
    if ((send_steps || send_hr) && app_message_outbox_begin(&it) == APP_MSG_OK) {
        if (send_steps) dict_write_int32(it, KEY_STEPS, steps);
        if (send_hr) dict_write_int32(it, KEY_HR, hr);
        app_message_outbox_send();
    }
}

#if IRON_OFFLINE_BUFFER_ENABLED
static void telemetry_flush_timer_callback(void *context) {
    s_telemetry_flush_timer = NULL;
    try_flush_telemetry_internal();
}

static void schedule_telemetry_flush(uint32_t delay_ms) {
    if (s_telemetry_flush_timer) {
        app_timer_cancel(s_telemetry_flush_timer);
        s_telemetry_flush_timer = NULL;
    }
    s_telemetry_flush_timer = app_timer_register(delay_ms, telemetry_flush_timer_callback, NULL);
}

static void try_send_offline_attach_probe(void) {
    if (!s_offline_meta.active || s_offline_meta.completed_pending_sync) return;
    if (!s_bt_connected) return;
    if (s_telemetry_in_flight_count > 0 || s_offline_session_in_flight) return;
    if (s_pending_button_event != EVENT_NONE || s_map_transfer_in_progress) return;

    s_offline_meta.active_duration_sec = s_current_elapsed_seconds;
    s_offline_meta.total_steps = s_local_workout_steps;

    DictionaryIterator *iter;
    AppMessageResult res = app_message_outbox_begin(&iter);
    if (res != APP_MSG_OK) return;

    uint8_t session_buf[OFFLINE_SESSION_PACKET_SIZE];
    encode_offline_session_packet(session_buf);
    dict_write_data(iter, MESSAGE_KEY_KEY_OFFLINE_SESSION, session_buf, sizeof(session_buf));

    s_offline_session_in_flight = true;
    s_last_attach_probe_ts = time(NULL);
    res = app_message_outbox_send();
    if (res != APP_MSG_OK) {
        s_offline_session_in_flight = false;
    }
}

static void try_flush_telemetry_internal(void) {
    bool has_completed_offline = (s_offline_meta.completed_pending_sync != 0);
    if (!s_bt_connected) return;
    if (s_telemetry_in_flight_count > 0 || s_offline_session_in_flight) return;
    // While a local offline workout is still active, send a lightweight attach probe
    // (KEY_OFFLINE_SESSION with ACTIVE/PAUSED) so Android can wake up and attach mid-workout
    // instead of flushing raw telemetry chunks prematurely.
    if (s_offline_meta.active && !has_completed_offline) {
        try_send_offline_attach_probe();
        return;
    }
    if (!s_peer_supports_telemetry_batch && !has_completed_offline) return;

    uint16_t buf_count = telemetry_buffer_count();
    if (buf_count == 0 && !has_completed_offline) return;

    // Priority guard: yield to user button events and active map transfer/display
    if (s_pending_button_event != EVENT_NONE || s_map_transfer_in_progress) {
        schedule_telemetry_flush(300);
        return;
    }
    if (ui_map_is_active()) {
        schedule_telemetry_flush(500);
        return;
    }

    uint16_t slot_count = 0;
    size_t packet_len = 0;
    if (buf_count > 0) {
        packet_len = telemetry_buffer_peek_packet(
            s_telemetry_tx_buf,
            sizeof(s_telemetry_tx_buf),
            s_latest_live_hr,
            &slot_count
        );
    }

    DictionaryIterator *iter;
    AppMessageResult res = app_message_outbox_begin(&iter);
    if (res != APP_MSG_OK) {
        schedule_telemetry_flush(250);
        return;
    }

    bool sending_telemetry = (packet_len > 0 && slot_count > 0);
    if (sending_telemetry) {
        dict_write_data(iter, MESSAGE_KEY_KEY_TELEMETRY_BATCH, s_telemetry_tx_buf, packet_len);
    }

    // Attach KEY_OFFLINE_SESSION metadata on the final chunk (or standalone if 0 samples)
    bool sending_session_meta = has_completed_offline && (!sending_telemetry || slot_count >= buf_count);
    uint8_t session_buf[OFFLINE_SESSION_PACKET_SIZE];
    if (sending_session_meta) {
        encode_offline_session_packet(session_buf);
        dict_write_data(iter, MESSAGE_KEY_KEY_OFFLINE_SESSION, session_buf, sizeof(session_buf));
    }

    if (!sending_telemetry && !sending_session_meta) {
        return;
    }

    s_telemetry_in_flight_count = sending_telemetry ? slot_count : 0;
    s_offline_session_in_flight = sending_session_meta;
    res = app_message_outbox_send();
    if (res != APP_MSG_OK) {
        s_telemetry_in_flight_count = 0;
        s_offline_session_in_flight = false;
        schedule_telemetry_flush(500);
    }
}

void comm_service_record_health_sample(const HealthMonitorSample *sample) {
    if (!sample) return;

    bool is_local_offline = (s_offline_meta.active != 0);

    // Backwards compatibility: if paired with an older companion app that has not
    // advertised KEY_COMPANION_TYPE, fall back to legacy KEY_HR / KEY_STEPS messages
    // unless we are running a local offline workout session.
    if (!s_peer_supports_telemetry_batch && !is_local_offline) {
        comm_service_send_health_data(
            sample->should_emit_steps,
            sample->should_emit_hr,
            (int)sample->total_steps,
            (int)sample->hr
        );
        return;
    }

    s_latest_live_hr = sample->hr;
    telemetry_buffer_push(sample->timestamp, sample->hr, sample->step_delta);

    if (is_local_offline) {
        s_local_workout_steps += sample->step_delta;
        s_offline_meta.total_steps = s_local_workout_steps;
        s_offline_meta.active_duration_sec = s_current_elapsed_seconds;
        if (sample->hr > 0) {
            s_offline_meta.hr_sum += sample->hr;
            s_offline_meta.hr_count++;
            if (sample->hr > s_offline_meta.max_hr) {
                s_offline_meta.max_hr = sample->hr;
            }
        }
        s_telemetry_syncing_backlog = true;
        // If BT is connected while running a local offline workout, periodically probe Android
        // (every 15s) to wake it up and attach mid-workout.
        if (s_bt_connected && s_telemetry_in_flight_count == 0 && !s_offline_session_in_flight &&
            (time(NULL) - s_last_attach_probe_ts) >= 15) {
            try_send_offline_attach_probe();
        }
        return;
    }

    // If active workout has received no phone packet for >= 8s, mark link lost
    if (!s_link_lost && s_last_rx_time > 0 && (time(NULL) - s_last_rx_time) >= 8) {
        s_link_lost = true;
        if (s_ui_update_cb) s_ui_update_cb();
    }

    uint16_t pending = telemetry_buffer_count();
    if (comm_service_is_offline()) {
        s_local_workout_steps += sample->step_delta;
        if (pending > 0) s_telemetry_syncing_backlog = true;
        // Periodically probe if OS still reports BT connected so we recover quickly
        if (s_bt_connected && s_telemetry_in_flight_count == 0 && s_telemetry_flush_timer == NULL) {
            schedule_telemetry_flush(next_flush_retry_delay_ms());
        }
        return;
    }

    if (pending == 0) return;
    if (pending >= 15) {
        s_telemetry_syncing_backlog = true;
    }

    // Flush immediately on HR change, every 5s step cadence, or when backlog exists
    if (sample->should_emit_hr || sample->should_emit_steps || pending >= 5) {
        if (s_telemetry_in_flight_count == 0 && s_telemetry_flush_timer == NULL) {
            try_flush_telemetry_internal();
        }
    }
}

void comm_service_record_pause_tick(void) {
    if (!s_offline_meta.active) return;
    // Pad 1 empty slot per second while paused in an offline workout so post-resume
    // sample timestamps remain aligned with wall-clock time.
    telemetry_buffer_push((uint32_t)time(NULL), 0, 0);
}

static void bt_connection_handler(bool connected) {
    s_bt_connected = connected;
    if (!connected) {
        comm_service_cancel_phone_wakeup();
        s_link_lost = true;
    } else {
        s_link_lost = false;
        s_flush_fail_streak = 0;
        s_last_attach_probe_ts = 0;
        s_last_rx_time = time(NULL);
        comm_service_request_sync();
        if (s_offline_meta.active && !s_offline_meta.completed_pending_sync) {
            schedule_telemetry_flush(600);
        } else if (telemetry_buffer_count() > 0 || s_offline_meta.completed_pending_sync) {
            s_telemetry_syncing_backlog = true;
            schedule_telemetry_flush(500);
        }
    }
    if (s_ui_update_cb) {
        s_ui_update_cb();
    }
}

bool comm_service_is_bt_connected(void) {
    return s_bt_connected;
}

bool comm_service_is_offline(void) {
    return (!s_bt_connected) || s_link_lost;
}

bool comm_service_has_pending_telemetry(void) {
    if (s_offline_meta.completed_pending_sync) return true;
    return s_telemetry_syncing_backlog &&
           ((telemetry_buffer_count() > 0) || (s_telemetry_in_flight_count > 0));
}

bool comm_service_is_local_offline_session(void) {
    return s_offline_meta.active != 0;
}

bool comm_service_has_completed_offline_session(void) {
    return s_offline_meta.completed_pending_sync != 0;
}

void comm_service_start_local_offline_session(ActivityType activity_type) {
    if (s_telemetry_flush_timer) {
        app_timer_cancel(s_telemetry_flush_timer);
        s_telemetry_flush_timer = NULL;
    }
    s_telemetry_in_flight_count = 0;
    s_offline_session_in_flight = false;
    s_telemetry_syncing_backlog = true;
    telemetry_buffer_clear();
    comm_service_reset_elapsed_seconds();
    s_local_workout_steps = 0;
    s_latest_live_hr = 0;

    memset(&s_offline_meta, 0, sizeof(s_offline_meta));
    s_offline_meta.active = 1;
    s_offline_meta.completed_pending_sync = 0;
    s_offline_meta.activity_type = (uint8_t)activity_type;
    s_offline_meta.start_epoch = (uint32_t)time(NULL);
    s_offline_meta.end_epoch = 0;
    s_offline_meta.active_duration_sec = 0;
    persist_offline_session_meta();
    comm_service_save_session_state();
}

void comm_service_pause_local_offline_session(void) {
    if (!s_offline_meta.active) return;
    s_offline_meta.active_duration_sec = s_current_elapsed_seconds;
    persist_offline_session_meta();
}

void comm_service_resume_local_offline_session(void) {
    if (!s_offline_meta.active) return;
    persist_offline_session_meta();
}

void comm_service_finish_local_offline_session(void) {
    if (!s_offline_meta.active) return;
    s_offline_meta.active_duration_sec = s_current_elapsed_seconds;
    s_offline_meta.end_epoch = (uint32_t)time(NULL);
    persist_offline_session_meta();
}

void comm_service_save_local_offline_session(void) {
    if (s_offline_meta.end_epoch == 0) {
        s_offline_meta.end_epoch = (uint32_t)time(NULL);
    }
    if (s_offline_meta.start_epoch == 0) {
        uint32_t dur = s_current_elapsed_seconds;
        s_offline_meta.start_epoch = (s_offline_meta.end_epoch > dur) ? (s_offline_meta.end_epoch - dur) : s_offline_meta.end_epoch;
    }
    if (s_offline_meta.active_duration_sec == 0) {
        s_offline_meta.active_duration_sec = s_current_elapsed_seconds;
    }
    s_offline_meta.total_steps = s_local_workout_steps;
    s_offline_meta.active = 0;
    s_offline_meta.completed_pending_sync = 1;
    s_telemetry_syncing_backlog = true;
    s_flush_fail_streak = 0;

    // Populate UI summary buffers for RESULT(6) screen
    comm_service_format_time_to_buffers(s_offline_meta.active_duration_sec);
    if (s_dist_buf) {
        snprintf(s_dist_buf, 16, "OFFLINE");
    }
    if (s_hr_buf) {
        uint8_t avg_hr = (s_offline_meta.hr_count > 0)
            ? (uint8_t)(s_offline_meta.hr_sum / s_offline_meta.hr_count)
            : 0;
        if (avg_hr > 0) {
            snprintf(s_hr_buf, 16, "%u bpm", (unsigned)avg_hr);
        } else {
            snprintf(s_hr_buf, 16, "-- bpm");
        }
    }
    if (s_step_buf) {
        snprintf(s_step_buf, 16, "%d stp", (int)s_offline_meta.total_steps);
    }

    // Persist immediately so closing the app never loses the finished workout
    telemetry_buffer_save_to_persist();
    persist_offline_session_meta();
    if (persist_exists(PK_SESSION_STATE)) {
        persist_delete(PK_SESSION_STATE);
    }

    // Wake Android companion immediately if BT is connected
    if (s_bt_connected) {
        schedule_telemetry_flush(300);
    }
}

void comm_service_discard_local_offline_session(void) {
    if (s_telemetry_flush_timer) {
        app_timer_cancel(s_telemetry_flush_timer);
        s_telemetry_flush_timer = NULL;
    }
    s_telemetry_in_flight_count = 0;
    s_offline_session_in_flight = false;
    s_telemetry_syncing_backlog = false;
    s_flush_fail_streak = 0;
    telemetry_buffer_clear();
    comm_service_reset_elapsed_seconds();
    s_local_workout_steps = 0;
    s_latest_live_hr = 0;
    memset(&s_offline_meta, 0, sizeof(s_offline_meta));
    persist_offline_session_meta();
    if (persist_exists(PK_SESSION_STATE)) {
        persist_delete(PK_SESSION_STATE);
    }
}

static void wake_nudge_timer_callback(void *context) {
    s_wake_nudge_timer = NULL;
    if (!s_waking_phone || !s_bt_connected) return;
    if (!s_app_state_ptr || *s_app_state_ptr != 1) return;
    // Transport ACK arrived for UP, but Android hasn't replied with state yet -> send harmless sync nudge
    comm_service_request_sync();
}

static void phone_wake_timer_callback(void *context) {
    s_wake_timer = NULL;
    if (s_wake_nudge_timer) {
        app_timer_cancel(s_wake_nudge_timer);
        s_wake_nudge_timer = NULL;
    }
    if (!s_waking_phone) return;
    // Overall wakeup deadline (~8s) reached without Android state reply -> unlock offline start
    s_waking_phone = false;
    s_wake_up_acked = false;
    s_wake_attempts = 0;
    if (s_app_state_ptr && *s_app_state_ptr == 1) {
        s_link_lost = true;
    }
    if (s_ui_update_cb) s_ui_update_cb();
}

void comm_service_begin_phone_wakeup(void) {
    comm_service_cancel_phone_wakeup();
    if (!s_bt_connected) {
        // BT physically disconnected -> no phone nearby, allow immediate offline start
        s_link_lost = true;
        return;
    }
    // BT is connected: prioritize waking Android with progressive backoff retries
    // (400/800/1200/1500ms) plus a harmless CMD=5 nudge if transport ACK arrives without state reply.
    s_waking_phone = true;
    s_wake_up_acked = false;
    s_wake_attempts = 1;
    s_wake_timer = app_timer_register(8000, phone_wake_timer_callback, NULL);
}

void comm_service_cancel_phone_wakeup(void) {
    if (s_wake_timer) {
        app_timer_cancel(s_wake_timer);
        s_wake_timer = NULL;
    }
    if (s_wake_nudge_timer) {
        app_timer_cancel(s_wake_nudge_timer);
        s_wake_nudge_timer = NULL;
    }
    s_waking_phone = false;
    s_wake_up_acked = false;
    s_wake_attempts = 0;
}

bool comm_service_is_waking_phone(void) {
    return s_waking_phone;
}

int32_t comm_service_get_local_workout_steps(void) {
    return s_local_workout_steps;
}

uint32_t comm_service_get_buffered_seconds(void) {
    return (uint32_t)telemetry_buffer_count() * (uint32_t)telemetry_buffer_get_interval();
}

uint8_t comm_service_get_buffer_interval_sec(void) {
    return telemetry_buffer_get_interval();
}

#define SESSION_PERSIST_MAGIC 0x49525353u // "IRSS"

typedef struct __attribute__((__packed__)) {
    uint32_t magic;
    uint8_t app_state;
    uint8_t peer_supports_batch;
    uint8_t offline_mid_idx;
    uint8_t reserved;
    uint32_t elapsed_seconds;
    uint32_t saved_wall_ts;
    int32_t local_workout_steps;
    int32_t saved_today_steps;
} SessionPersistState;

void comm_service_save_session_state(void) {
    if (!s_app_state_ptr || *s_app_state_ptr != 3) {
        if (persist_exists(PK_SESSION_STATE)) {
            persist_delete(PK_SESSION_STATE);
        }
        return;
    }

    int32_t today_steps = -1;
#if defined(PBL_HEALTH)
    today_steps = (int32_t)health_service_sum_today(HealthMetricStepCount);
#endif

    SessionPersistState st = {
        .magic = SESSION_PERSIST_MAGIC,
        .app_state = *s_app_state_ptr,
        .peer_supports_batch = s_peer_supports_telemetry_batch ? 1 : 0,
        .offline_mid_idx = (uint8_t)ui_offline_get_mid_page_idx(),
        .reserved = 0,
        .elapsed_seconds = s_current_elapsed_seconds,
        .saved_wall_ts = (uint32_t)time(NULL),
        .local_workout_steps = s_local_workout_steps,
        .saved_today_steps = today_steps
    };
    persist_write_data(PK_SESSION_STATE, &st, sizeof(st));
}

void comm_service_restore_session_state(void) {
    if (!persist_exists(PK_SESSION_STATE)) return;

    SessionPersistState st;
    if (persist_read_data(PK_SESSION_STATE, &st, sizeof(st)) != (int)sizeof(st) ||
        st.magic != SESSION_PERSIST_MAGIC ||
        st.app_state != 3) {
        persist_delete(PK_SESSION_STATE);
        return;
    }

    uint32_t now_ts = (uint32_t)time(NULL);
    uint32_t closed_gap_sec = (now_ts >= st.saved_wall_ts) ? (now_ts - st.saved_wall_ts) : 0;
    s_current_elapsed_seconds = st.elapsed_seconds + closed_gap_sec;
    comm_service_format_time_to_buffers(s_current_elapsed_seconds);

    int32_t restored_steps = st.local_workout_steps;
#if defined(PBL_HEALTH)
    int32_t gap_steps = 0;
    // Only recover closed-app gap steps for short same-day interruptions (<= 2h).
    // If re-opened days/weeks later, keep the historical telemetry buffer pure so
    // today's steps are never mixed into an old workout.
    bool same_local_day = false;
    if (closed_gap_sec <= 7200) {
        time_t saved_t = (time_t)st.saved_wall_ts;
        time_t now_t = (time_t)now_ts;
        struct tm saved_tm = *localtime(&saved_t);
        struct tm now_tm = *localtime(&now_t);
        same_local_day = (saved_tm.tm_year == now_tm.tm_year && saved_tm.tm_yday == now_tm.tm_yday);
    }
    if (same_local_day && st.saved_today_steps >= 0) {
        int32_t cur_today_steps = (int32_t)health_service_sum_today(HealthMetricStepCount);
        if (cur_today_steps >= st.saved_today_steps) {
            gap_steps = cur_today_steps - st.saved_today_steps;
            restored_steps += gap_steps;
        }
    }
#endif
    s_local_workout_steps = restored_steps;
    s_peer_supports_telemetry_batch = (st.peer_supports_batch != 0);
    ui_offline_set_mid_page_idx((int)st.offline_mid_idx);

#if defined(PBL_HEALTH)
    if (gap_steps > 0 && s_peer_supports_telemetry_batch) {
        int32_t rem = gap_steps;
        while (rem > 0) {
            uint8_t chunk = (rem > 255) ? 255 : (uint8_t)rem;
            telemetry_buffer_push(now_ts, 0, chunk);
            rem -= chunk;
        }
        s_telemetry_syncing_backlog = true;
    }
#endif

    if (s_app_state_ptr) *s_app_state_ptr = 3;
}
#else
void comm_service_record_health_sample(const HealthMonitorSample *sample) {
    if (!sample) return;
    comm_service_send_health_data(
        sample->should_emit_steps,
        sample->should_emit_hr,
        (int)sample->total_steps,
        (int)sample->hr
    );
}

bool comm_service_is_bt_connected(void) { return true; }
bool comm_service_is_offline(void) { return false; }
bool comm_service_has_pending_telemetry(void) { return false; }
int32_t comm_service_get_local_workout_steps(void) { return 0; }
uint32_t comm_service_get_buffered_seconds(void) { return 0; }
uint8_t comm_service_get_buffer_interval_sec(void) { return 1; }
void comm_service_save_session_state(void) {}
void comm_service_restore_session_state(void) {}
bool comm_service_is_local_offline_session(void) { return false; }
bool comm_service_has_completed_offline_session(void) { return false; }
void comm_service_start_local_offline_session(ActivityType activity_type) { (void)activity_type; }
void comm_service_pause_local_offline_session(void) {}
void comm_service_resume_local_offline_session(void) {}
void comm_service_finish_local_offline_session(void) {}
void comm_service_save_local_offline_session(void) {}
void comm_service_discard_local_offline_session(void) {}
void comm_service_record_pause_tick(void) {}
void comm_service_begin_phone_wakeup(void) {}
void comm_service_cancel_phone_wakeup(void) {}
bool comm_service_is_waking_phone(void) { return false; }
#endif

static AppTimer *s_sync_retry_timer = NULL;
static int s_sync_retry_count = 0;

static void sync_retry_timer_callback(void *context) {
    s_sync_retry_timer = NULL;
    comm_service_request_sync();
}

// ---- Watch battery report -------------------------------------------------
// The phone can't read the watch battery through PebbleKit2, so the watch reports it: at
// startup (with the sync request), whenever it changes, and when a workout is being prepared.
// Value: charge percent (0-100) in the low byte, bit 8 set while charging or plugged in.
#define BATTERY_REPORT_MAX_RETRIES 10
static AppTimer *s_battery_retry_timer = NULL;
static uint8_t s_battery_retry_count = 0;

static int32_t battery_report_value(void) {
    BatteryChargeState s = battery_state_service_peek();
    return (int32_t)s.charge_percent | ((s.is_charging || s.is_plugged) ? 0x100 : 0);
}

static void battery_retry_timer_callback(void *context) {
    s_battery_retry_timer = NULL;
    comm_service_send_battery();
}

void comm_service_send_battery(void) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_KEY_WATCH_BATTERY, battery_report_value());
        if (app_message_outbox_send() == APP_MSG_OK) {
            s_battery_retry_count = 0;
            return;
        }
    }
    // Outbox busy (e.g. map transfer): try again shortly, a limited number of times.
    if (s_battery_retry_count < BATTERY_REPORT_MAX_RETRIES && !s_battery_retry_timer) {
        s_battery_retry_count++;
        s_battery_retry_timer = app_timer_register(1000, battery_retry_timer_callback, NULL);
    }
}

static void battery_state_handler(BatteryChargeState charge) {
    s_battery_retry_count = 0;
    comm_service_send_battery();
}

void comm_service_request_sync(void) {
    DictionaryIterator *iter;
    AppMessageResult res = app_message_outbox_begin(&iter);
    if (res == APP_MSG_OK) {
        dict_write_int32(iter, MESSAGE_KEY_CMD, 5);
        dict_write_int32(iter, MESSAGE_KEY_KEY_WATCH_BATTERY, battery_report_value());
        res = app_message_outbox_send();
        if (res == APP_MSG_OK) {
            s_sync_retry_count = 0;
            if (s_sync_retry_timer) {
                app_timer_cancel(s_sync_retry_timer);
                s_sync_retry_timer = NULL;
            }
            return;
        }
    }

    if (s_sync_retry_count < 5) {
        s_sync_retry_count++;
        if (s_sync_retry_timer) {
            app_timer_cancel(s_sync_retry_timer);
            s_sync_retry_timer = NULL;
        }
        s_sync_retry_timer = app_timer_register(500, sync_retry_timer_callback, NULL);
    } else {
        s_sync_retry_count = 0;
        s_sync_retry_timer = NULL;
    }
}

void comm_service_send_course_toggle(int course_idx, bool is_enabled, const char *course_name) {
    DictionaryIterator *iter;
    if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d,%s", is_enabled ? 1 : 0, course_name ? course_name : "");
        dict_write_cstring(iter, MESSAGE_KEY_KEY_COURSES_DATA, buf);
#if !defined(PBL_PLATFORM_APLITE)
        uint32_t bit = (course_idx >= 0 && course_idx < 32) ? (1UL << course_idx) : 0;
        s_courses_in_flight_mask = bit;
        if (app_message_outbox_send() != APP_MSG_OK) {
            s_courses_in_flight_mask = 0;
        }
#else
        (void)course_idx;
        app_message_outbox_send();
#endif
    }
}

static void inbox_received_callback(DictionaryIterator *iterator, void *context) {
    bool should_update_ui = false;
    int received_cmd = 0;
    const char *received_alert_msg = NULL;

#if IRON_OFFLINE_BUFFER_ENABLED
    bool was_offline = comm_service_is_offline();
    bool was_waking = s_waking_phone;
    comm_service_cancel_phone_wakeup();
    s_bt_connected = true;
    s_link_lost = false;
    s_flush_fail_streak = 0;
    s_last_rx_time = time(NULL);
    if (was_offline || was_waking) {
        should_update_ui = true;
        if ((telemetry_buffer_count() > 0 || s_offline_meta.completed_pending_sync) &&
            s_telemetry_in_flight_count == 0 && !s_offline_session_in_flight) {
            s_telemetry_syncing_backlog = true;
            schedule_telemetry_flush(300);
        }
    }
#endif

    // 状態遷移(MESSAGE_KEY_STATE)が含まれている場合は最優先で適用し、
    // 同一パケット内のMESSAGE_KEY_TIME等が新しい状態に基づいて処理されるようにする
    Tuple *t_state = dict_find(iterator, MESSAGE_KEY_STATE);
#if IRON_OFFLINE_BUFFER_ENABLED
    if (t_state && s_app_state_ptr) {
        uint8_t prev_state = *s_app_state_ptr;
        uint8_t new_state = (uint8_t)app_get_int_from_tuple(t_state);
        // ローカルオフラインセッション進行中、または完了直後のRESULT画面表示中に
        // Androidが後から起きて IDLE(0) を送ってきた場合は強制リセットしないようガードする
        bool guard_android_idle = (new_state == 0) &&
            (s_offline_meta.active || (s_offline_meta.completed_pending_sync && prev_state == 6));
        if (guard_android_idle) {
            t_state = NULL;
        } else if (s_offline_meta.active && !s_offline_meta.completed_pending_sync &&
                   (new_state == 3 || new_state == 4)) {
            // Android側が途中合流(Attach)に成功して ACTIVE(3) / PAUSED(4) を返してきた!
            // ローカル単独モードを解除し、前半の心拍・歩数バッファをオンライン同期で流し込む
            s_offline_meta.active = 0;
            persist_offline_session_meta();
            s_peer_supports_telemetry_batch = true;
            if (telemetry_buffer_count() > 0 && s_telemetry_in_flight_count == 0) {
                s_telemetry_syncing_backlog = true;
                schedule_telemetry_flush(300);
            }
            should_update_ui = true;
        }
    }
#endif
    if (t_state && s_app_state_ptr) {
        uint8_t prev_state = *s_app_state_ptr;
        uint8_t new_state = (uint8_t)app_get_int_from_tuple(t_state);
        if (new_state != 4) {
            s_is_auto_paused = false;
        }
        if (prev_state != new_state) {
            *s_app_state_ptr = new_state;
            if (new_state == 1 || new_state == 2) {
                s_battery_retry_count = 0;
                comm_service_send_battery();
            }
            if (new_state == 0 || new_state == 1 || new_state == 2) {
                comm_service_reset_elapsed_seconds();
#if IRON_OFFLINE_BUFFER_ENABLED
                s_local_workout_steps = 0;
                s_latest_live_hr = 0;
                if (persist_exists(PK_SESSION_STATE)) {
                    persist_delete(PK_SESSION_STATE);
                }
#endif
                s_map_transfer_in_progress = false;
                graph_data_clear();
            }
#if IRON_OFFLINE_BUFFER_ENABLED
            else if (new_state == 3) {
                s_last_rx_time = time(NULL);
                if (prev_state == 0 || prev_state == 1 || prev_state == 2) {
                    uint32_t end_ts = telemetry_buffer_get_end_ts();
                    uint32_t now_ts = (uint32_t)time(NULL);
                    if (end_ts > 0 && now_ts > end_ts + 30) {
                        if (s_telemetry_flush_timer) {
                            app_timer_cancel(s_telemetry_flush_timer);
                            s_telemetry_flush_timer = NULL;
                        }
                        s_telemetry_in_flight_count = 0;
                        s_telemetry_syncing_backlog = false;
                        telemetry_buffer_clear();
                    }
                }
                comm_service_save_session_state();
            } else {
                if (persist_exists(PK_SESSION_STATE)) {
                    persist_delete(PK_SESSION_STATE);
                }
                // オンライン一時停止・終了時に残っている数秒分の通常バッファは、
                // ハザード帯を出さずにバックグラウンドで静かに送信する
                if ((new_state == 4 || new_state == 5) &&
                    s_bt_connected && !s_link_lost &&
                    telemetry_buffer_count() > 0 &&
                    s_telemetry_in_flight_count == 0 && s_telemetry_flush_timer == NULL) {
                    schedule_telemetry_flush(300);
                }
            }
#endif
            should_update_ui = true;
        }
    }

    Tuple *t = dict_read_first(iterator);
    while (t != NULL) {
        if (t->key == MESSAGE_KEY_CMD) {
            received_cmd = (int)app_get_int_from_tuple(t);
        }
        else if (t->key == MESSAGE_KEY_KEY_ALERT_MSG) {
            if (t->type == TUPLE_CSTRING && t->length > 0) {
                received_alert_msg = t->value->cstring;
            }
        }
        else if (t->key == MESSAGE_KEY_KEY_COMPANION_TYPE) {
            s_companion_type = (CompanionType)app_get_int_from_tuple(t);
#if IRON_OFFLINE_BUFFER_ENABLED
            if (s_companion_type != COMPANION_TYPE_UNKNOWN) {
                s_peer_supports_telemetry_batch = true;
                if (telemetry_buffer_count() > 0 && s_telemetry_in_flight_count == 0 && s_telemetry_flush_timer == NULL) {
                    s_telemetry_syncing_backlog = true;
                    schedule_telemetry_flush(300);
                }
            }
#endif
        }
        else if (t->key == MESSAGE_KEY_STATE) {
            // 先行処理済み
        }
        else if (t->key == MESSAGE_KEY_TIME) {
            const char *raw = (t->type == TUPLE_CSTRING && t->length > 0) ? t->value->cstring : NULL;
            if (raw && strlen(raw) >= 5 && s_time_min_buf && s_time_sec_buf) {
                uint32_t rx_sec = parse_formatted_time(raw);
                uint8_t state = s_app_state_ptr ? *s_app_state_ptr : 0;
                
                if (state == 3) {
                    // 計測中：ウォッチ側RTCで毎秒ジャストに自律カウントアップするため、
                    // スマホからのパケットによるジッター（ゆらぎ）を遮断する。
                    // 誤差が2秒以上ある場合（リセット、スキップ、長時間のドリフト）のみ同期補正
                    int diff = (int)rx_sec - (int)s_current_elapsed_seconds;
                    if (diff > 1 || diff < -1) {
                        s_current_elapsed_seconds = rx_sec;
                        comm_service_format_time_to_buffers(s_current_elapsed_seconds);
                        should_update_ui = true;
                    }
                } else {
                    // 停止中・準備中・一時停止中などはスマホに100%即時追従
                    s_current_elapsed_seconds = rx_sec;
                    comm_service_format_time_to_buffers(s_current_elapsed_seconds);
                    should_update_ui = true;
                }
            }
        }
        else if (t->key == MESSAGE_KEY_DISTANCE) {
            if (s_dist_buf && t->type == TUPLE_CSTRING && t->length > 0) {
                snprintf(s_dist_buf, 16, "%s", t->value->cstring);
                should_update_ui = true;
            }
        }
        else if (t->key == KEY_STEPS) {
            if (s_step_buf) {
                if (t->type == TUPLE_CSTRING && t->length > 0) {
                    snprintf(s_step_buf, 16, "%s", t->value->cstring);
                } else {
                    int ds = app_get_int_from_tuple(t);
#if IRON_OFFLINE_BUFFER_ENABLED
                    s_local_workout_steps = ds;
#endif
                    if (ds >= 10000) snprintf(s_step_buf, 16, "%d.%dK", ds / 1000, (ds % 1000) / 100);
                    else snprintf(s_step_buf, 16, "%d", ds);
                }
                should_update_ui = true;
            }
        }
        else if (t->key == KEY_HR && health_monitor_has_hr_sensor()) {
            if (s_hr_buf && t->type == TUPLE_CSTRING && t->length > 0) {
                snprintf(s_hr_buf, 16, "%s", t->value->cstring);
                should_update_ui = true;
            }
        }
        else if (t->key == MESSAGE_KEY_GRAPH_DATA) {
            if (t->type == TUPLE_CSTRING) {
                graph_data_parse_hybrid(t->value->cstring);
                if (s_graph_dirty_cb) s_graph_dirty_cb();
            }
        }
        else if (t->key == MESSAGE_KEY_MID_DATA) {
            if (t->type == TUPLE_CSTRING) {
                graph_data_parse_mid(t->value->cstring);
                should_update_ui = true;
            }
        }
        else if (t->key == MESSAGE_KEY_LOWER_DATA) {
            if (t->type == TUPLE_CSTRING) {
                graph_data_parse_lower(t->value->cstring);
                should_update_ui = true;
            }
        }
        else if (t->key == MESSAGE_KEY_KEY_COCKPIT_DATA) {
            if (t->type == TUPLE_CSTRING) {
                parse_cockpit_data(t->value->cstring);
                should_update_ui = true;
            }
        }
        else if (t->key == MESSAGE_KEY_MID_ID) {
            int target_id = (int)app_get_int_from_tuple(t);
            graph_data_select_mid_by_id(target_id);
            should_update_ui = true;
        }
        else if (t->key == MESSAGE_KEY_LOWER_ID) {
            int target_id = (int)app_get_int_from_tuple(t);
            graph_data_select_lower_by_id(target_id);
            should_update_ui = true;
        }
        else if (t->key == MESSAGE_KEY_ACTIVITY_TYPE && s_current_activity_ptr) {
            int received_type = app_get_int_from_tuple(t);
            if (ui_activity_picker_is_valid_id((uint8_t)received_type)) {
                s_activity_dirty = false;
                if (*s_current_activity_ptr != (ActivityType)received_type) {
                    *s_current_activity_ptr = (ActivityType)received_type;
                    persist_write_int(PK_ACTIVITY_TYPE, *s_current_activity_ptr);
                }
                should_update_ui = true;
            }
        }
#if !defined(PBL_PLATFORM_APLITE)
        else if (t->key == MESSAGE_KEY_MAP_DATA) {
            Tuple *t_idx = dict_find(iterator, MESSAGE_KEY_MAP_CHUNK_IDX);
            Tuple *t_total = dict_find(iterator, MESSAGE_KEY_MAP_TOTAL_CHUNKS);
            int c_idx = t_idx ? (int)app_get_int_from_tuple(t_idx) : 0;
            int c_total = t_total ? (int)app_get_int_from_tuple(t_total) : 1;
            ui_map_update_data(t->value->data, t->length, c_idx, c_total);
            if (c_idx == 0) {
                s_map_transfer_in_progress = true;
            }
            if (c_idx == c_total - 1) {
                s_map_transfer_in_progress = false;
                should_update_ui = true;
            }
        }
#endif
        else if (t->key == MESSAGE_KEY_KEY_COURSES_DATA) {
            const char *raw_courses = (t->type == TUPLE_CSTRING) ? t->value->cstring : NULL;
            if (raw_courses) {
#if !defined(PBL_PLATFORM_APLITE)
                s_courses_in_flight_mask = 0;
#endif
                ui_course_picker_parse_and_set(raw_courses);
                should_update_ui = true;
            }
        }
        else if (t->key == MESSAGE_KEY_KEY_ACTIVITIES_DATA) {
            const char *raw_activities = (t->type == TUPLE_CSTRING) ? t->value->cstring : NULL;
            if (raw_activities) {
                ui_activity_picker_parse_and_set(raw_activities);
                should_update_ui = true;
            }
        }
#if !defined(PBL_PLATFORM_APLITE)
        else if (t->key == MESSAGE_KEY_MAP_STATE) {
            int map_state = (int)app_get_int_from_tuple(t);
            if (map_state == 1 && !ui_map_is_active()) {
                s_map_open_requested = true;
                should_update_ui = true;
            } else if (map_state == 0 && ui_map_is_active()) {
                s_map_open_requested = false;
                ui_map_destroy();
                should_update_ui = true;
            }
        }
#endif
        else if (t->key == KEY_HR_INTERVAL) {
            health_monitor_set_hr_interval(app_get_int_from_tuple(t));
        }
        t = dict_read_next(iterator);
    }

    if (received_cmd != 0 || received_alert_msg != NULL) {
        const char *display_msg = received_alert_msg;
        if (received_cmd == 10) {
            cancel_vibe_chain();
            vibes_long_pulse();
        } else if (received_cmd == 11) {
            cancel_vibe_chain();
            vibes_double_pulse();
        } else if (received_cmd == 20) {
            // テーマ曲（21/22）演奏中は、軽微なIN ZONE通知でブツ切りにせず最後まで鳴らし切る
            if (s_current_vibe_cmd != 21 && s_current_vibe_cmd != 22) {
                cancel_vibe_chain();
                vibes_enqueue_custom_pattern(s_vibe_in_zone);
            }
            if (!display_msg) display_msg = "HR IN ZONE";
        } else if (received_cmd == 21) {
            trigger_vader_theme();
            if (!display_msg) display_msg = "HR TOO HIGH!";
        } else if (received_cmd == 22) {
            trigger_sunshine_theme();
            if (!display_msg) display_msg = "HR TOO LOW!";
        } else if (received_cmd == 23) {
            s_is_auto_paused = true;
            cancel_vibe_chain();
            vibes_short_pulse();
            if (!display_msg) display_msg = "AUTO PAUSED";
        } else if (received_cmd == 24) {
            s_is_auto_paused = false;
            cancel_vibe_chain();
            vibes_double_pulse();
            if (!display_msg) display_msg = "AUTO RESUMED";
        } else if (received_cmd == 25) {
            cancel_vibe_chain();
            vibes_double_pulse();
            if (!display_msg) display_msg = "Still paused? :)";
        } else if (received_cmd == 30) {
            ui_mic_visualizer_start(NULL);
        } else if (received_cmd == 31) {
            ui_mic_visualizer_stop();
        } else if (received_cmd == 32) {
#if defined(PBL_MICROPHONE)
            start_voice_memo_dictation();
#else
            cancel_vibe_chain();
            vibes_double_pulse();
            if (!display_msg) display_msg = "NO MICROPHONE";
#endif
        } else if (display_msg) {
            if (s_current_vibe_cmd != 21 && s_current_vibe_cmd != 22) {
                cancel_vibe_chain();
                vibes_short_pulse();
            }
        }

        if (display_msg && display_msg[0] != '\0') {
#if defined(PBL_COLOR)
            GColor pc = (GColor){.argb = ui_color_picker_get_personal_color_argb()};
            bool use_black = gcolor_equal(gcolor_legible_over(pc), GColorBlack);
            GColor fg = use_black ? GColorBlack : GColorWhite;
            GColor bg = pc;
#else
            GColor fg = GColorWhite;
            GColor bg = GColorBlack;
#endif
            uint8_t app_state = s_app_state_ptr ? *s_app_state_ptr : 0;
            ui_marquee_trigger_custom(display_msg, fg, bg, app_state);
        }
    }

    if (should_update_ui && s_ui_update_cb) {
        s_ui_update_cb();
    }
}

static void outbox_sent_callback(DictionaryIterator *iterator, void *context) {
    if (s_activity_dirty && iterator) {
        Tuple *t_act = dict_find(iterator, MESSAGE_KEY_ACTIVITY_TYPE);
        if (t_act && (ActivityType)app_get_int_from_tuple(t_act) == s_dirty_activity) {
            s_activity_dirty = false;
        }
    }
#if !defined(PBL_PLATFORM_APLITE)
    if (s_courses_in_flight_mask != 0 && iterator && dict_find(iterator, MESSAGE_KEY_KEY_COURSES_DATA)) {
        ui_course_picker_ack_dirty_mask(s_courses_in_flight_mask);
        s_courses_in_flight_mask = 0;
    }
#endif
#if defined(PBL_MICROPHONE)
    if (s_voice_note_in_flight && iterator && dict_find(iterator, MESSAGE_KEY_KEY_VOICE_NOTE)) {
        s_voice_note_in_flight = false;
        s_pending_voice_note[0] = '\0';
        s_voice_note_retry_count = 0;
        vibes_short_pulse();
        show_voice_memo_banner("NOTE SAVED");
    }
#endif
#if IRON_OFFLINE_BUFFER_ENABLED
    bool was_offline = comm_service_is_offline();
    s_bt_connected = true;
    s_link_lost = false;
    s_flush_fail_streak = 0;
    s_last_rx_time = time(NULL);
    bool handled_batch = false;
    if (s_telemetry_in_flight_count > 0 && iterator && dict_find(iterator, MESSAGE_KEY_KEY_TELEMETRY_BATCH)) {
        telemetry_buffer_consume(s_telemetry_in_flight_count);
        s_telemetry_in_flight_count = 0;
        handled_batch = true;
    }
    if (s_offline_session_in_flight && iterator && dict_find(iterator, MESSAGE_KEY_KEY_OFFLINE_SESSION)) {
        s_offline_session_in_flight = false;
        handled_batch = true;
        if (telemetry_buffer_count() == 0 && s_offline_meta.completed_pending_sync) {
            s_offline_meta.completed_pending_sync = 0;
            s_offline_meta.active = 0;
            persist_offline_session_meta();
        }
    }
    if (handled_batch) {
        if ((telemetry_buffer_count() > 0 || s_offline_meta.completed_pending_sync) && s_bt_connected) {
            // Pace consecutive backfill chunks (200ms) so UI/button/stats traffic stays responsive
            schedule_telemetry_flush(200);
        } else {
            bool was_syncing = s_telemetry_syncing_backlog;
            s_telemetry_syncing_backlog = false;
            if (persist_exists(PK_SESSION_STATE)) {
                persist_delete(PK_SESSION_STATE);
            }
            if ((was_syncing || was_offline) && s_ui_update_cb) {
                // Buffer completely flushed -> refresh UI to clear the sync stripe
                s_ui_update_cb();
            }
            was_offline = false;
        }
    }
    if (was_offline && s_ui_update_cb) {
        s_ui_update_cb();
    }
    if (s_waking_phone && iterator && dict_find(iterator, MESSAGE_KEY_KEY_EVENT)) {
        // Initial UP button event reached the phone transport; do not send duplicate UP events,
        // but schedule a harmless CMD=5 nudge in 2.5s in case Android cold-start drops/delays reply.
        s_wake_up_acked = true;
        if (!s_wake_nudge_timer) {
            s_wake_nudge_timer = app_timer_register(2500, wake_nudge_timer_callback, NULL);
        }
    }
#endif
    if (s_pending_button_event != EVENT_NONE) {
        send_pending_button_event_internal();
    }
#if defined(PBL_MICROPHONE)
    else if (s_pending_voice_note[0] != '\0') {
        send_pending_voice_note_internal();
    }
#endif
}

static void outbox_failed_callback(DictionaryIterator *iterator, AppMessageResult reason, void *context) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "Outbox send failed: %d", (int)reason);
#if !defined(PBL_PLATFORM_APLITE)
    if (s_courses_in_flight_mask != 0 && iterator && dict_find(iterator, MESSAGE_KEY_KEY_COURSES_DATA)) {
        s_courses_in_flight_mask = 0;
    }
#endif
#if defined(PBL_MICROPHONE)
    if (s_voice_note_in_flight && iterator && dict_find(iterator, MESSAGE_KEY_KEY_VOICE_NOTE)) {
        s_voice_note_in_flight = false;
        if (s_pending_voice_note[0] != '\0') {
            if (s_voice_note_retry_count < 8) {
                s_voice_note_retry_count++;
                if (s_voice_note_retry_timer) {
                    app_timer_cancel(s_voice_note_retry_timer);
                    s_voice_note_retry_timer = NULL;
                }
                s_voice_note_retry_timer = app_timer_register(400, voice_note_retry_timer_callback, NULL);
            } else {
                s_pending_voice_note[0] = '\0';
                s_voice_note_retry_count = 0;
                vibes_double_pulse();
                show_voice_memo_banner("NOTE SEND FAILED");
            }
        }
    }
#endif
#if IRON_OFFLINE_BUFFER_ENABLED
    if (reason == APP_MSG_NOT_CONNECTED || reason == APP_MSG_SEND_TIMEOUT || reason == APP_MSG_SEND_REJECTED) {
        if (s_flush_fail_streak < 10) s_flush_fail_streak++;
        bool in_online_workout = (s_app_state_ptr && *s_app_state_ptr >= 3 && !s_offline_meta.active);
        // オンライン計測中・一時停止中の一瞬の通信衝突(1回のタイムアウト)でハザード帯がチラつくのを防ぐ
        bool should_mark_lost = (reason == APP_MSG_NOT_CONNECTED) || !in_online_workout || (s_flush_fail_streak >= 2);
        if (should_mark_lost) {
            bool was_offline = comm_service_is_offline();
            s_link_lost = true;
            if (!was_offline && s_ui_update_cb) {
                s_ui_update_cb();
            }
        }
    }
    // If UP button failed/NACKed while waking a sleeping or freshly-updated Android app,
    // retry up to 4 times with progressive backoff (400/800/1200/1500ms): fast wakeup on
    // normal sleep while still surviving rapid NACK bursts after app updates.
    bool scheduled_spaced_wake_retry = false;
    if (s_waking_phone && !s_wake_up_acked && s_bt_connected &&
        s_app_state_ptr && *s_app_state_ptr == 1 &&
        iterator && dict_find(iterator, MESSAGE_KEY_KEY_EVENT)) {
        static const uint32_t WAKE_RETRY_DELAYS_MS[4] = { 400, 800, 1200, 1500 };
        if (s_wake_attempts < 5) {
            uint8_t idx = (s_wake_attempts > 0) ? (uint8_t)(s_wake_attempts - 1) : 0;
            if (idx >= 4) idx = 3;
            uint32_t delay_ms = WAKE_RETRY_DELAYS_MS[idx];
            s_wake_attempts++;
            s_pending_button_event = EVENT_BUTTON_UP_CLICK;
            s_pending_button_retry_count = 0;
            if (s_button_retry_timer) {
                app_timer_cancel(s_button_retry_timer);
                s_button_retry_timer = NULL;
            }
            s_button_retry_timer = app_timer_register(delay_ms, button_retry_timer_callback, NULL);
            scheduled_spaced_wake_retry = true;
        }
    }
    bool failed_telemetry = (s_telemetry_in_flight_count > 0 && iterator && dict_find(iterator, MESSAGE_KEY_KEY_TELEMETRY_BATCH));
    bool failed_session = (s_offline_session_in_flight && iterator && dict_find(iterator, MESSAGE_KEY_KEY_OFFLINE_SESSION));
    if (failed_telemetry || failed_session) {
        // Keep buffered data & completed offline meta intact for retry when connection recovers
        s_telemetry_in_flight_count = 0;
        s_offline_session_in_flight = false;
        if (telemetry_buffer_count() > 0 || s_offline_meta.completed_pending_sync) {
            if (telemetry_buffer_count() >= 15 || s_offline_meta.completed_pending_sync || s_link_lost) {
                s_telemetry_syncing_backlog = true;
            }
            if (s_bt_connected) {
                schedule_telemetry_flush(next_flush_retry_delay_ms());
            }
        }
    }
#endif
#if IRON_OFFLINE_BUFFER_ENABLED
    if (!scheduled_spaced_wake_retry && s_pending_button_event != EVENT_NONE && s_pending_button_retry_count < 40) {
#else
    if (s_pending_button_event != EVENT_NONE && s_pending_button_retry_count < 40) {
#endif
        s_pending_button_retry_count++;
        if (s_button_retry_timer) {
            app_timer_cancel(s_button_retry_timer);
            s_button_retry_timer = NULL;
        }
        s_button_retry_timer = app_timer_register(200, button_retry_timer_callback, NULL);
    }
}

void comm_service_init(CommServiceUIUpdateCallback ui_update_cb, CommServiceGraphDirtyCallback graph_dirty_cb) {
    s_ui_update_cb = ui_update_cb;
    s_graph_dirty_cb = graph_dirty_cb;
    load_cockpit_slots_from_persist();
#if IRON_OFFLINE_BUFFER_ENABLED
    telemetry_buffer_init();
    load_offline_session_meta();
    s_bt_connected = connection_service_peek_pebble_app_connection();
    s_link_lost = !s_bt_connected;
    s_flush_fail_streak = 0;
    s_last_rx_time = s_bt_connected ? time(NULL) : 0;
    connection_service_subscribe((ConnectionHandlers) {
        .pebble_app_connection_handler = bt_connection_handler
    });
#endif
    battery_state_service_subscribe(battery_state_handler);
    app_message_register_inbox_received(inbox_received_callback);
    app_message_register_outbox_sent(outbox_sent_callback);
    app_message_register_outbox_failed(outbox_failed_callback);
#if defined(PBL_PLATFORM_APLITE)
    app_message_open(512, 128);
#else
    app_message_open(1024, 256);
#endif
#if IRON_OFFLINE_BUFFER_ENABLED
    if (telemetry_buffer_count() > 0 || s_offline_meta.completed_pending_sync) {
        s_telemetry_syncing_backlog = true;
        if (s_bt_connected) {
            schedule_telemetry_flush(600);
        }
    }
#endif
}

void comm_service_deinit(void) {
    cancel_vibe_chain();
#if IRON_OFFLINE_BUFFER_ENABLED
    comm_service_cancel_phone_wakeup();
    connection_service_unsubscribe();
    if (s_telemetry_flush_timer) {
        app_timer_cancel(s_telemetry_flush_timer);
        s_telemetry_flush_timer = NULL;
    }
    s_telemetry_in_flight_count = 0;
    s_offline_session_in_flight = false;
    persist_offline_session_meta();
    telemetry_buffer_deinit();
#endif
    if (s_button_retry_timer) {
        app_timer_cancel(s_button_retry_timer);
        s_button_retry_timer = NULL;
    }
    if (s_sync_retry_timer) {
        app_timer_cancel(s_sync_retry_timer);
        s_sync_retry_timer = NULL;
    }
    battery_state_service_unsubscribe();
    if (s_battery_retry_timer) {
        app_timer_cancel(s_battery_retry_timer);
        s_battery_retry_timer = NULL;
    }
#if defined(PBL_MICROPHONE)
    if (s_voice_note_retry_timer) {
        app_timer_cancel(s_voice_note_retry_timer);
        s_voice_note_retry_timer = NULL;
    }
    if (s_dictation_session) {
        dictation_session_stop(s_dictation_session);
        dictation_session_destroy(s_dictation_session);
        s_dictation_session = NULL;
    }
    s_pending_voice_note[0] = '\0';
    s_voice_note_in_flight = false;
#endif
    s_pending_button_event = EVENT_NONE;
}
