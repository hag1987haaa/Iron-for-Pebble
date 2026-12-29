#pragma once

#include <pebble.h>

/* ==========================================================
   定数・マクロ・キー定義
   ========================================================== */

#define KEY_STEPS 10010
#define KEY_HR 10007
#define KEY_HR_INTERVAL 10014
#define MESSAGE_KEY_CMD 10000
#define MESSAGE_KEY_TIME 10001
#define MESSAGE_KEY_DISTANCE 10002
#define MESSAGE_KEY_PACE 10003
#define MESSAGE_KEY_STATE 10004
#define MESSAGE_KEY_MEDIA_CMD 10008  
#define MESSAGE_KEY_GRAPH_DATA 10009
#define MESSAGE_KEY_MID_DATA 10013
#define MESSAGE_KEY_ACTIVITY_TYPE 10012

// 新規拡張メッセージキー (ID指定および下段データ)
#define MESSAGE_KEY_MID_ID 10015
#define MESSAGE_KEY_LOWER_ID 10016
#define MESSAGE_KEY_LOWER_DATA 10017
#define MESSAGE_KEY_KEY_EVENT 10018
#define MESSAGE_KEY_MAP_DATA 10019
#define MESSAGE_KEY_MAP_CHUNK_IDX 10020
#define MESSAGE_KEY_MAP_TOTAL_CHUNKS 10021
#define MESSAGE_KEY_MAP_STATE 10022
#define MESSAGE_KEY_KEY_PAN_DX 10023
#define MESSAGE_KEY_KEY_PAN_DY 10024
#define MESSAGE_KEY_KEY_COURSES_DATA 10025
#define MESSAGE_KEY_KEY_ALERT_MSG 10026
#define MESSAGE_KEY_KEY_COMPANION_TYPE 10027
#define MESSAGE_KEY_KEY_ACTIVITIES_DATA 10028
#define MESSAGE_KEY_KEY_TELEMETRY_BATCH 10029
#define MESSAGE_KEY_KEY_OFFLINE_SESSION 10030
#define MESSAGE_KEY_KEY_WATCH_BATTERY 10031
#define MESSAGE_KEY_KEY_VOICE_NOTE 10032
#define MESSAGE_KEY_KEY_COCKPIT_DATA 10033

typedef enum {
    COMPANION_TYPE_UNKNOWN = 0,
    COMPANION_TYPE_ANDROID_NATIVE = 1,
    COMPANION_TYPE_IOS_PKJS = 2,
    COMPANION_TYPE_ANDROID_PKJS = 3
} CompanionType;

typedef enum {
    EVENT_NONE = 0,
    // ボタン短押し
    EVENT_BUTTON_UP_CLICK = 1,
    EVENT_BUTTON_SELECT_CLICK = 2,
    EVENT_BUTTON_DOWN_CLICK = 3,
    
    // ボタン長押し
    EVENT_BUTTON_UP_LONG = 11,
    EVENT_BUTTON_SELECT_LONG = 12,
    EVENT_BUTTON_DOWN_LONG = 13,
    
    // タッチ操作（Emery/Chalk）
    EVENT_TOUCH_DOUBLE_TAP = 21
} AppEventID;

#define PK_GRAPH_COUNT 53
#define PK_GRAPH_DATA 54
#define PK_GRAPH_ID 55
#define PK_GRAPH_SCALE 56
#define PK_PERSONAL_COLOR 57 
#define PK_ACTIVITY_TYPE 59
#define PK_LAST_MID_ID 60
#define PK_LAST_LOWER_ID 61
#define PK_COURSES_COUNT 62
#define PK_COURSES_DATA 63
#define PK_ACTIVITIES_COUNT 64
#define PK_ACTIVITIES_DATA 65
#define PK_ACTIVITIES_VERSION 66
#define PK_ACTIVITIES_DATA_2 67
#define PK_TELEMETRY_META 70
#define PK_TELEMETRY_DATA_BASE 71 // Uses keys 71..78 (up to 8 x 256B = 2048B)
#define PK_SESSION_STATE 79
#define PK_OFFLINE_SESSION 80
#define PK_HR_INTERVAL 81
#define PK_COCKPIT_SLOTS 82
#define PK_COURSES_DATA_2 83

#define COCKPIT_SLOT_COUNT 4

typedef enum {
    COCKPIT_SLOT_NONE = 0,
    COCKPIT_SLOT_DISTANCE = 1,
    COCKPIT_SLOT_STEPS = 2,
    COCKPIT_SLOT_HR = 3,
    COCKPIT_SLOT_CLOCK = 4,
    COCKPIT_SLOT_AVG_HR = 5,
    COCKPIT_SLOT_MAX_HR = 6,
    COCKPIT_SLOT_CALORIES = 7,
    COCKPIT_SLOT_ELEV_GAIN = 8,
    COCKPIT_SLOT_ALTITUDE = 9,
    COCKPIT_SLOT_AVG_PACE = 10,
    COCKPIT_SLOT_AVG_SPEED = 11,
    COCKPIT_SLOT_AVG_POWER = 12,
    COCKPIT_SLOT_AVG_CADENCE = 13,
    // Skiing / snowboarding (values computed on the phone; lift rides excluded)
    COCKPIT_SLOT_SKI_DESCENT = 14,
    COCKPIT_SLOT_SKI_RUNS = 15,
    COCKPIT_SLOT_SKI_MAX_SPEED = 16,
    COCKPIT_SLOT_TYPE_MAX = 16
} CockpitSlotType;

typedef struct {
    uint8_t type;
    char value[12];
} CockpitSlot;

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO) || defined(PBL_PLATFORM_FLINT)
#define IRON_OFFLINE_BUFFER_ENABLED 1
#else
#define IRON_OFFLINE_BUFFER_ENABLED 0
#endif

#if defined(PBL_PLATFORM_APLITE)
#define MAX_COURSES 1
#else
#define MAX_COURSES 20
#endif
#define MAX_ACTIVITIES 20
#define ACTIVITIES_PERSIST_CHUNK 10
#define COURSES_PERSIST_CHUNK 10
#define COURSE_NAME_LEN 13
#define ACTIVITY_NAME_LEN 16

typedef struct __attribute__((__packed__)) {
    uint8_t id;
    char name[ACTIVITY_NAME_LEN];
} ActivityItem;

typedef struct __attribute__((__packed__)) {
    uint8_t id;
    char name[COURSE_NAME_LEN];
    bool is_enabled;
} CourseItem;

typedef enum {
  ACTIVITY_RUNNING = 0,
  ACTIVITY_WALKING = 1,
  ACTIVITY_CYCLING = 2,
  ACTIVITY_HIKING  = 3,
  ACTIVITY_KAYAKING = 4,
  ACTIVITY_ROWING  = 5,
  ACTIVITY_OTHER   = 6,
  ACTIVITY_COUNT   = 7
} ActivityType;

extern const char* const ACTIVITY_NAMES[ACTIVITY_COUNT];

#if defined(PBL_PLATFORM_APLITE)
#define MAX_MID_PAGES 2
#define MAX_LOWER_PAGES 2
#define MAX_GRAPH_DATA 12
#elif defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
#define MAX_MID_PAGES 15
#define MAX_LOWER_PAGES 15
#define MAX_GRAPH_DATA 40
#else
#define MAX_MID_PAGES 15
#define MAX_LOWER_PAGES 15
#define MAX_GRAPH_DATA 25
#endif

typedef struct {
    int id;            // 固有ID (1〜99: テキスト項目, 100〜: グラフ項目, 0: DETAIL)
    char name[16];
    char value[16];
    char unit[16];
    int icon_id;
} MetricPageData;

typedef MetricPageData MidPageData;
typedef MetricPageData LowerPageData;

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
#define SWIPE_MIN_DIST_PX 30      
#define SWIPE_MAX_TIME_MS 800
#define DOUBLE_TAP_MAX_DELAY_MS 500
#define TAP_MAX_DIST_PX 15
#endif

// ユーティリティ
static inline uint64_t app_get_current_time_ms(void) {
    time_t s;
    uint16_t ms;
    time_ms(&s, &ms);
    return ((uint64_t)s * 1000) + ms;
}

static inline int32_t app_get_int_from_tuple(Tuple *t) {
    if (!t) return 0;
    if (t->type == TUPLE_CSTRING) return atoi(t->value->cstring);
    if (t->length == 1) return (int32_t)t->value->uint8;
    if (t->length == 2) return (int32_t)t->value->uint16;
    if (t->length == 4) return (int32_t)t->value->uint32;
    return 0;
}

static inline void app_extract_token(const char **ptr, char *out, int max_len) {
    int i = 0;
    // 前後の空白をスキップ
    while (**ptr == ' ') (*ptr)++;
    while (**ptr && **ptr != ',' && **ptr != '|') {
        if (i < max_len - 1) out[i++] = **ptr;
        (*ptr)++;
    }
    out[i] = '\0';
    if (**ptr == ',' || **ptr == '|') (*ptr)++;
}

static inline bool app_is_numeric_string(const char *str) {
    if (!str || *str == '\0') return false;
    while (*str) {
        if (*str < '0' || *str > '9') return false;
        str++;
    }
    return true;
}

#define APP_VERSION_STR "v1.10.0"
