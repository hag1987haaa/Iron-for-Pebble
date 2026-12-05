#include <pebble.h>
#include "app_state.h"
#include "comm/graph_data.h"
#include "comm/comm_service.h"
#include "ui/ui_color_picker.h"
#include "ui/ui_intermediate_menu.h"
#include "ui/ui_activity_picker.h"
#include "ui/ui_map.h"
#include "ui/ui_marquee.h"
#include "ui/ui_course_picker.h"
#include "ui/ui_graph_layer.h"
#include "ui/ui_mic_visualizer.h"
#include "sensor/health_monitor.h"

/* ==========================================================
   グローバル変数
   ========================================================== */
static Window *s_main_window;
static Layer *s_time_layer; 
static TextLayer *s_clock_layer, *s_dist_layer, *s_hr_layer, *s_step_layer;
static Layer *s_graph_layer, *s_mid_bg_layer;
#if IRON_OFFLINE_BUFFER_ENABLED
static Layer *s_bt_hazard_layer = NULL;
#endif
static ActionBarLayer *s_action_bar = NULL;

static GFont s_font_huge_time;
static GFont s_font_long_time;
static GFont s_font_mid_data;

static GColor s_current_main_bg, s_current_main_fg;


static char s_time_hour_buf[8] = "0", s_time_min_buf[8] = "00", s_time_sec_buf[8] = "00";
static char s_clock_buf[16] = "--:--", s_dist_buf[16] = "--", s_hr_buf[16] = "--", s_step_buf[16] = "--";

static uint8_t s_app_state = 0;
static bool s_show_activity_name_in_header = true;
static uint8_t s_header_toggle_sec = 0; 
static bool s_is_paused = true;
static bool s_is_small_screen = false;
static bool s_is_round_screen = false;
static bool s_is_long_workout = false;

static ActivityType s_current_activity = ACTIVITY_RUNNING;
static int s_selected_color_idx = 63; // GColorWhiteARGB8

static GRect s_rect_hour_5, s_rect_min_5, s_rect_min_3;

static AppTimer *s_ignore_single_click_timer = NULL;
static bool s_ignore_single_click = false;
static uint64_t s_long_click_start_time = 0;
static bool s_is_discard_confirm = false;

/* ==========================================================
   プロトタイプ宣言
   ========================================================== */
static void update_ui_state(void);
static void click_config_provider(void *context);
static void on_graph_dirty_request(void);

/* ==========================================================
   ユーティリティ・アイコン管理
   ========================================================== */
static void reset_ignore_single_click_callback(void *context) {
    s_ignore_single_click = false;
    s_ignore_single_click_timer = NULL;
}

static void trigger_ignore_single_click(void) {
    s_ignore_single_click = true;
    if (s_ignore_single_click_timer) app_timer_cancel(s_ignore_single_click_timer);
    s_ignore_single_click_timer = app_timer_register(600, reset_ignore_single_click_callback, NULL);
}

typedef enum {
    ACTION_ICON_NONE = 0,
    ACTION_ICON_PLAY,
    ACTION_ICON_PAUSE,
    ACTION_ICON_STOP,
    ACTION_ICON_CHECK,
    ACTION_ICON_TRASH,
    ACTION_ICON_UP,
    ACTION_ICON_DOWN,
    ACTION_ICON_GRAPH,
    ACTION_ICON_SAVE,
    ACTION_ICON_SETTING,
} ActionIconType;

static GBitmap *s_action_bar_bitmaps[NUM_BUTTONS] = { NULL };
static ActionIconType s_action_bar_cur_icons[NUM_BUTTONS] = { ACTION_ICON_NONE };
static bool s_action_bar_cur_is_black = false;

static uint32_t get_icon_resource_id(ActionIconType icon, bool is_black) {
#if defined(PBL_COLOR)
    switch (icon) {
        case ACTION_ICON_PLAY:
            return is_black ? RESOURCE_ID_IMAGE_PLAY_BLACK : RESOURCE_ID_IMAGE_PLAY_WHITE;
        case ACTION_ICON_PAUSE:
            return is_black ? RESOURCE_ID_IMAGE_PAUSE_BLACK : RESOURCE_ID_IMAGE_PAUSE_WHITE;
        case ACTION_ICON_STOP:
            return is_black ? RESOURCE_ID_IMAGE_STOP_BLACK : RESOURCE_ID_IMAGE_STOP_WHITE;
        case ACTION_ICON_CHECK:
            return is_black ? RESOURCE_ID_IMAGE_CHECK_BLACK : RESOURCE_ID_IMAGE_CHECK_WHITE;
        case ACTION_ICON_TRASH:
            return is_black ? RESOURCE_ID_IMAGE_TRASH_BLACK : RESOURCE_ID_IMAGE_TRASH_WHITE;
        case ACTION_ICON_UP:
            return is_black ? RESOURCE_ID_IMAGE_UP_BLACK : RESOURCE_ID_IMAGE_UP_WHITE;
        case ACTION_ICON_DOWN:
            return is_black ? RESOURCE_ID_IMAGE_DOWN_BLACK : RESOURCE_ID_IMAGE_DOWN_WHITE;
        case ACTION_ICON_GRAPH:
            return is_black ? RESOURCE_ID_IMAGE_GRAPH_BLACK : RESOURCE_ID_IMAGE_GRAPH_WHITE;
        case ACTION_ICON_SAVE:
            return is_black ? RESOURCE_ID_IMAGE_SAVE_BLACK : RESOURCE_ID_IMAGE_SAVE_WHITE;
        case ACTION_ICON_SETTING:
            return is_black ? RESOURCE_ID_IMAGE_SETTING_BLACK : RESOURCE_ID_IMAGE_SETTING_WHITE;
        default:
            return 0;
    }
#else
    (void)is_black;
    static const uint8_t s_black_res_ids[] = {
        0,
        RESOURCE_ID_IMAGE_PLAY_BLACK,
        RESOURCE_ID_IMAGE_PAUSE_BLACK,
        RESOURCE_ID_IMAGE_STOP_BLACK,
        RESOURCE_ID_IMAGE_CHECK_BLACK,
        RESOURCE_ID_IMAGE_TRASH_BLACK,
        RESOURCE_ID_IMAGE_UP_BLACK,
        RESOURCE_ID_IMAGE_DOWN_BLACK,
        RESOURCE_ID_IMAGE_GRAPH_BLACK,
        RESOURCE_ID_IMAGE_SAVE_BLACK,
        RESOURCE_ID_IMAGE_SETTING_BLACK
    };
    return (icon > ACTION_ICON_NONE && icon <= ACTION_ICON_SETTING) ? s_black_res_ids[icon] : 0;
#endif
}

static void set_action_bar_icon(ButtonId button_id, ActionIconType icon, bool is_black) {
    if (!s_action_bar || button_id >= NUM_BUTTONS) return;

    if (s_action_bar_cur_icons[button_id] == icon &&
        s_action_bar_cur_is_black == is_black &&
        (icon == ACTION_ICON_NONE || s_action_bar_bitmaps[button_id] != NULL)) {
        return;
    }

    if (s_action_bar_bitmaps[button_id]) {
        action_bar_layer_clear_icon(s_action_bar, button_id);
        gbitmap_destroy(s_action_bar_bitmaps[button_id]);
        s_action_bar_bitmaps[button_id] = NULL;
    }

    s_action_bar_cur_icons[button_id] = icon;

    if (icon == ACTION_ICON_NONE) {
        action_bar_layer_clear_icon(s_action_bar, button_id);
    } else {
        uint32_t res_id = get_icon_resource_id(icon, is_black);
        if (res_id != 0) {
            s_action_bar_bitmaps[button_id] = gbitmap_create_with_resource(res_id);
            if (s_action_bar_bitmaps[button_id]) {
                action_bar_layer_set_icon(s_action_bar, button_id, s_action_bar_bitmaps[button_id]);
            }
        }
    }
}

static void update_action_bar_icons(bool is_black, ActionIconType up, ActionIconType select, ActionIconType down) {
    set_action_bar_icon(BUTTON_ID_UP, up, is_black);
    set_action_bar_icon(BUTTON_ID_SELECT, select, is_black);
    set_action_bar_icon(BUTTON_ID_DOWN, down, is_black);
    s_action_bar_cur_is_black = is_black;
}

static void destroy_action_icons(void) {
    for (int i = 0; i < NUM_BUTTONS; i++) {
        if (s_action_bar_bitmaps[i]) {
            gbitmap_destroy(s_action_bar_bitmaps[i]);
            s_action_bar_bitmaps[i] = NULL;
        }
        s_action_bar_cur_icons[i] = ACTION_ICON_NONE;
    }
}

/* ==========================================================
   イベントハンドラ群 (Touch, Click)
   ========================================================== */
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
static void touch_event_handler(const TouchEvent *event, void *context) {
    uint64_t current_time = app_get_current_time_ms();
    static int s_touch_start_x = 0;
    static int s_touch_start_y = 0;
    static uint64_t s_touch_start_time = 0;
    static uint64_t s_last_tap_time = 0;

    switch (event->type) {
        case TouchEvent_Touchdown:
            s_touch_start_x = event->x;
            s_touch_start_y = event->y;
            s_touch_start_time = current_time;
            break;
        case TouchEvent_PositionUpdate:
            break;
        case TouchEvent_Liftoff:
            if (s_touch_start_time == 0) break;
            uint64_t dt = current_time - s_touch_start_time;
            int dx = event->x - s_touch_start_x;
            int dy = event->y - s_touch_start_y;
            int abs_dx = (dx > 0) ? dx : -dx;
            int abs_dy = (dy > 0) ? dy : -dy;

            if (dt < SWIPE_MAX_TIME_MS && (abs_dx > SWIPE_MIN_DIST_PX || abs_dy > SWIPE_MIN_DIST_PX)) {
                comm_service_send_touch_pan((int16_t)dx, (int16_t)dy);
                vibes_short_pulse();
                s_last_tap_time = 0; 
            } 
            else if (abs_dx <= TAP_MAX_DIST_PX && abs_dy <= TAP_MAX_DIST_PX) {
                if (s_last_tap_time != 0 && (current_time - s_last_tap_time) < DOUBLE_TAP_MAX_DELAY_MS) {
                    comm_service_send_media_event(EVENT_TOUCH_DOUBLE_TAP); // PLAY/PAUSE
                    vibes_short_pulse();
                    s_last_tap_time = 0; 
                } else {
                    s_last_tap_time = current_time;
                }
            }
            s_touch_start_time = 0;
            break;
    }
}
#endif

static void refresh_action_bar_and_ui(void) {
    if (s_action_bar && s_main_window) {
        action_bar_layer_remove_from_window(s_action_bar);
        action_bar_layer_add_to_window(s_action_bar, s_main_window);
    }
    update_ui_state();
    vibes_short_pulse();
}

static void return_to_intermediate_menu(int idx) {
    ui_intermediate_menu_create(s_main_window, s_action_bar, s_current_main_bg, s_current_main_fg);
    ui_intermediate_menu_set_selected_idx(idx);
    refresh_action_bar_and_ui();
}

static void up_click_handler(ClickRecognizerRef recognizer, void *context) {
    if (ui_map_is_active()) {
        comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
        vibes_short_pulse();
        return;
    }
#if defined(PBL_COLOR)
    if (ui_color_picker_is_active() && s_action_bar) {
        int idx = (ui_color_picker_get_selected_idx() - 1 + 64) % 64;
        ui_color_picker_set_selected_idx(idx);
        update_ui_state();
        return;
    }
#endif
    if (ui_intermediate_menu_is_active() && s_action_bar) {
        ui_intermediate_menu_handle_up();
        return;
    }
    if (ui_course_picker_is_active() && s_action_bar) {
        ui_course_picker_handle_up();
        return;
    }
    if (ui_activity_picker_is_active() && s_action_bar) {
        ui_activity_picker_handle_up();
        return;
    }
    if (s_ignore_single_click || s_is_discard_confirm) return;

    if (s_app_state == 0) {
        // IDLE時にUPを押したら即座に状態1(SEARCHING GPS...)へ楽観的UI更新
        // BT接続中ならまずAndroid起動を最優先（最大3回ノック）する
        s_app_state = 1;
        s_is_paused = true;
        comm_service_begin_phone_wakeup();
        update_ui_state();
    } else if (s_app_state == 1) {
#if IRON_OFFLINE_BUFFER_ENABLED
        if (comm_service_is_waking_phone()) {
            // Android起動試行中はオフラインに倒さず、もう一度Androidを叩き起こす
            comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
            vibes_short_pulse();
            return;
        }
        if (comm_service_is_offline()) {
            if (comm_service_has_completed_offline_session()) {
                // 未送信の完了済みオフライン記録が1件残っている間は上書きを防止
                ui_marquee_trigger_custom("SYNC UNSENT DATA FIRST", s_current_main_fg, s_current_main_bg, s_app_state);
                vibes_double_pulse();
                return;
            }
            // オフライン表示(ストライプバー+案内)確認後の2回目UPでウォッチ単独スタート
            comm_service_start_local_offline_session(s_current_activity);
            s_app_state = 3;
            s_is_paused = false;
            update_ui_state();
            vibes_short_pulse();
            return;
        }
#endif
    } else if (s_app_state == 2) {
        // READY時にUPを押したら即座に状態3(ACTIVE)へ楽観的UI更新
        s_app_state = 3;
        s_is_paused = false;
        update_ui_state();
    }
#if IRON_OFFLINE_BUFFER_ENABLED
    else if (s_app_state == 3 && (comm_service_is_local_offline_session() || comm_service_is_offline())) {
        // オフライン計測中: UPで一時停止
        s_app_state = 4;
        s_is_paused = true;
        comm_service_pause_local_offline_session();
        update_ui_state();
        if (!comm_service_is_local_offline_session()) {
            comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
        }
        vibes_short_pulse();
        return;
    } else if (s_app_state == 4 && (comm_service_is_local_offline_session() || comm_service_is_offline())) {
        // オフライン一時停止中: UPで再開
        s_app_state = 3;
        s_is_paused = false;
        comm_service_resume_local_offline_session();
        update_ui_state();
        if (!comm_service_is_local_offline_session()) {
            comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
        }
        vibes_short_pulse();
        return;
    } else if (s_app_state == 5 && (comm_service_is_local_offline_session() || comm_service_is_offline())) {
        // オフライン終了確認中: UPで保存確定 -> RESULT(6)へ遷移してAndroid同期を開始
        comm_service_save_local_offline_session();
        s_app_state = 6;
        s_is_paused = true;
        update_ui_state();
        vibes_short_pulse();
        return;
    }
#endif

    comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
    vibes_short_pulse();
}

static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
    if (ui_map_is_active()) {
        // マップ表示中のSELECT短押し: マップ中心位置化・全体フィット等（Android側で処理）
        comm_service_send_button_event(EVENT_BUTTON_SELECT_CLICK);
        vibes_short_pulse();
        return;
    }
#if defined(PBL_COLOR)
    if (ui_color_picker_is_active() && s_action_bar) {
        s_selected_color_idx = ui_color_picker_get_selected_idx();
        persist_write_int(PK_PERSONAL_COLOR, s_selected_color_idx);
        ui_color_picker_destroy();
        refresh_action_bar_and_ui();
        return;
    }
#endif
    if (ui_activity_picker_is_active() && s_action_bar) {
        s_current_activity = ui_activity_picker_get_preview_activity();
        persist_write_int(PK_ACTIVITY_TYPE, s_current_activity);
        comm_service_send_activity_type(s_current_activity);
        s_show_activity_name_in_header = true;
        s_header_toggle_sec = 0;
        ui_activity_picker_destroy();
        refresh_action_bar_and_ui();
        return;
    }
    if (ui_course_picker_is_active()) {
        ui_course_picker_handle_select();
        vibes_short_pulse();
        return;
    }
    if (ui_intermediate_menu_is_active() && s_action_bar) {
        int chosen = ui_intermediate_menu_get_selected_idx();
        ui_intermediate_menu_destroy();
        if (chosen == 0) {
            ui_activity_picker_create(s_main_window, s_action_bar, s_current_activity, s_current_main_bg, s_current_main_fg);
        } else if (chosen == 1) {
            ui_course_picker_create(s_main_window, s_action_bar, s_current_main_bg, s_current_main_fg);
        }
#if defined(PBL_COLOR)
        else if (chosen == 2) {
            ui_color_picker_create(s_main_window, s_action_bar, s_current_main_bg, s_current_main_fg);
        }
#endif
        refresh_action_bar_and_ui();
        return;
    }
    if (s_ignore_single_click) return;

    if (s_is_discard_confirm) {
#if IRON_OFFLINE_BUFFER_ENABLED
        if (comm_service_is_local_offline_session() || comm_service_is_offline()) {
            // オフライン破棄確定: ローカル一時データとバッファを完全に消去してIDLEへ戻る
            comm_service_discard_local_offline_session();
            s_is_discard_confirm = false;
            s_app_state = 0;
            s_is_paused = true;
            update_ui_state();
            vibes_short_pulse();
            return;
        }
#endif
        comm_service_send_button_event(EVENT_BUTTON_DOWN_CLICK);
        vibes_short_pulse();
        return;
    }

    if (s_app_state == 3) {
        if (comm_service_is_offline() || comm_service_is_local_offline_session()) {
            ui_offline_cycle_mid_page();
            update_ui_state();
            vibes_short_pulse();
            return;
        }
        int mid_count = graph_data_get_mid_page_count();
        if (mid_count > 0) {
            int current_mode = graph_data_get_current_mid_mode();
            current_mode = (current_mode + 1) % mid_count;
            graph_data_set_current_mid_mode(current_mode);
            
            const MidPageData *page = graph_data_get_current_mid_page();
            if (page) {
                comm_service_send_mid_id(page->id);
            }

            update_ui_state();
            vibes_short_pulse();
        }
        return;
    }

#if IRON_OFFLINE_BUFFER_ENABLED
    if (s_app_state == 4 && (comm_service_is_local_offline_session() || comm_service_is_offline())) {
        // オフライン一時停止中: SELECTで終了確認(FINISHED=5)へ
        comm_service_finish_local_offline_session();
        s_app_state = 5;
        s_is_paused = true;
        update_ui_state();
        if (!comm_service_is_local_offline_session()) {
            comm_service_send_button_event(EVENT_BUTTON_SELECT_CLICK);
        }
        vibes_short_pulse();
        return;
    }
    if (s_app_state == 6) {
        // RESULT画面: SELECTで即座にIDLE(0)へ戻る
        // （オフライン保存の同期完了後はAndroid側がすでにIDLEのため、ウォッチ側で確実にリセットする）
        s_app_state = 0;
        s_is_paused = true;
        comm_service_reset_elapsed_seconds();
        update_ui_state();
        if (!comm_service_is_offline() && !comm_service_has_completed_offline_session()) {
            comm_service_send_button_event(EVENT_BUTTON_SELECT_CLICK);
        }
        vibes_short_pulse();
        return;
    }
#endif

    if (s_app_state <= 2) {
        ui_intermediate_menu_create(s_main_window, s_action_bar, s_current_main_bg, s_current_main_fg);
        refresh_action_bar_and_ui();
    } else if (s_app_state != 5) {
        comm_service_send_button_event(EVENT_BUTTON_SELECT_CLICK);
        vibes_short_pulse();
    }
}

static void down_click_handler(ClickRecognizerRef recognizer, void *context) {
    if (ui_map_is_active()) {
        comm_service_send_button_event(EVENT_BUTTON_DOWN_CLICK);
        vibes_short_pulse();
        return;
    }
#if defined(PBL_COLOR)
    if (ui_color_picker_is_active() && s_action_bar) {
        ui_color_picker_handle_down();
        update_ui_state();
        return;
    }
#endif
    if (ui_intermediate_menu_is_active() && s_action_bar) {
        ui_intermediate_menu_handle_down();
        return;
    }
    if (ui_course_picker_is_active() && s_action_bar) {
        ui_course_picker_handle_down();
        return;
    }
    if (ui_activity_picker_is_active() && s_action_bar) {
        ui_activity_picker_handle_down();
        return;
    }
    if (s_ignore_single_click || s_is_discard_confirm) return;

    if (s_app_state == 5) {
        s_is_discard_confirm = true;
        ui_marquee_destroy_force();
        update_ui_state();
        vibes_short_pulse();
        return;
    }

    if (s_app_state == 3) {
        int lower_count = graph_data_get_lower_page_count();
        if (lower_count > 0) {
            // 下段リストが設定されている場合はカルーセル切り替え
            int current_mode = graph_data_get_current_lower_mode();
            current_mode = (current_mode + 1) % lower_count;
            graph_data_set_current_lower_mode(current_mode);
            
            const LowerPageData *page = graph_data_get_current_lower_page();
            if (page) {
                comm_service_send_lower_id(page->id);
            }
            update_ui_state();
            vibes_short_pulse();
        } else {
            comm_service_send_button_event(EVENT_BUTTON_DOWN_CLICK);
            vibes_short_pulse();
        }
        return;
    }

    comm_service_send_button_event(EVENT_BUTTON_DOWN_CLICK);
    vibes_short_pulse();
}

static bool should_ignore_long_click(void) {
    bool ignore = s_is_discard_confirm || ui_activity_picker_is_active() || ui_course_picker_is_active() || ui_intermediate_menu_is_active();
#if defined(PBL_COLOR)
    ignore = ignore || ui_color_picker_is_active();
#endif
    return ignore;
}

static void generic_long_click_down_handler(ClickRecognizerRef recognizer, void *context) {
    if (should_ignore_long_click()) return;
    trigger_ignore_single_click();
    s_long_click_start_time = app_get_current_time_ms();
    vibes_short_pulse();
}

static void handle_long_click_release(uint8_t event_id, const char *msg) {
    if (ui_map_is_active() || should_ignore_long_click()) return;
    trigger_ignore_single_click();
    if (app_get_current_time_ms() - s_long_click_start_time >= 1200) return;

    comm_service_send_button_event(event_id);
    ui_marquee_trigger_custom(msg, s_current_main_fg, s_current_main_bg, s_app_state);
    vibes_short_pulse();
}

static void up_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_UP_LONG, "UP LONG SEND");
}

static void select_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_SELECT_LONG, "SELECT LONG SEND");
}

static void down_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_DOWN_LONG, "DOWN LONG SEND");
}

static void back_click_handler(ClickRecognizerRef recognizer, void *context) {
    if (ui_mic_visualizer_is_active()) {
        ui_mic_visualizer_stop();
        return;
    }
    if (s_is_discard_confirm) {
        s_is_discard_confirm = false;
        update_ui_state();
        vibes_short_pulse();
        return;
    }
    if (ui_map_is_active()) {
        ui_map_destroy();
        comm_service_send_map_state(0);
        refresh_action_bar_and_ui();
        return;
    }
#if defined(PBL_COLOR)
    if (ui_color_picker_is_active() && s_action_bar) {
        ui_color_picker_set_selected_idx(s_selected_color_idx);
        ui_color_picker_destroy();
        return_to_intermediate_menu(2);
        return;
    }
#endif
    if (ui_course_picker_is_active() && s_action_bar) {
        ui_course_picker_destroy();
        return_to_intermediate_menu(1);
        return;
    }
    if (ui_activity_picker_is_active() && s_action_bar) {
        ui_activity_picker_set_preview_activity(s_current_activity);
        ui_activity_picker_destroy();
        return_to_intermediate_menu(0);
        return;
    }
    if (ui_intermediate_menu_is_active() && s_action_bar) {
        ui_intermediate_menu_destroy();
        refresh_action_bar_and_ui();
        return;
    }

    // 最上位層（メイン待機画面）：ウォッチフェイス画面に戻る（アプリ終了）
    window_stack_pop(true);
}

static void click_config_provider(void *context) {
    window_single_click_subscribe(BUTTON_ID_BACK, back_click_handler);

    if (ui_map_is_active()) {
        window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
        window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
        window_long_click_subscribe(BUTTON_ID_SELECT, 800, generic_long_click_down_handler, select_long_click_release_handler);
        window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
        return;
    }

    bool custom_clicks = ui_activity_picker_is_active() || ui_course_picker_is_active() || ui_intermediate_menu_is_active();
#if defined(PBL_COLOR)
    custom_clicks = custom_clicks || ui_color_picker_is_active();
#endif
    if (custom_clicks) {
        window_single_repeating_click_subscribe(BUTTON_ID_UP, 100, up_click_handler);
        window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
        window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 100, down_click_handler);
        return;
    }

    window_single_click_subscribe(BUTTON_ID_UP, up_click_handler);
    window_long_click_subscribe(BUTTON_ID_UP, 800, generic_long_click_down_handler, up_long_click_release_handler);

    window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
    window_long_click_subscribe(BUTTON_ID_SELECT, 800, generic_long_click_down_handler, select_long_click_release_handler);

    window_single_click_subscribe(BUTTON_ID_DOWN, down_click_handler);
    window_long_click_subscribe(BUTTON_ID_DOWN, 800, generic_long_click_down_handler, down_long_click_release_handler);
}

/* ==========================================================
   描画コールバック関数
   ========================================================== */
static void graph_layer_update_callback(Layer *layer, GContext *ctx) {
    ui_graph_layer_update_proc(layer, ctx, s_app_state, s_current_main_fg);
}

#if IRON_OFFLINE_BUFFER_ENABLED
static bool has_unsent_telemetry_for_hazard(void) {
    return comm_service_has_pending_telemetry() ||
           (s_app_state == 0 && comm_service_get_buffered_seconds() >= 15);
}

static bool is_bt_hazard_visible(void) {
    bool is_offline = comm_service_is_offline() || comm_service_is_local_offline_session();
    bool has_pending = has_unsent_telemetry_for_hazard();
    // Android起動試行中(WAKING PHONE)はハザード帯を出さずに起動を優先する
    if (s_app_state == 1 && comm_service_is_waking_phone()) {
        return has_pending;
    }
    // IDLE(0)時は未送信バッファが残っている場合のみ表示し、
    // GPSサーチ開始以降(s_app_state >= 1)はオフライン中または同期中に表示する。
    return has_pending || (s_app_state >= 1 && is_offline);
}

static bool is_bt_hazard_animating(void) {
    bool is_offline = comm_service_is_offline();
    bool is_local_offline = comm_service_is_local_offline_session();
    bool has_pending = has_unsent_telemetry_for_hazard();
    // バッファ同期中、またはワークアウト計測中(非ポーズ)のオフライン記録中はアニメーションする。
    bool is_syncing = (!is_offline && !is_local_offline && has_pending);
    bool is_active_offline_recording = (s_app_state == 3 && !s_is_paused && (is_offline || is_local_offline));
    return is_syncing || is_active_offline_recording;
}

static void bt_hazard_layer_update_callback(Layer *layer, GContext *ctx) {
    if (!is_bt_hazard_visible()) return;

    GRect b = layer_get_bounds(layer);
    int bar_w = b.size.w;
    int bar_h = b.size.h;

#if defined(PBL_PLATFORM_GABBRO) || defined(PBL_PLATFORM_EMERY)
    const int pitch = 20;
    const int stripe_w = 10;
#else
    const int pitch = 16;
    const int stripe_w = 8;
#endif

#if defined(PBL_COLOR)
    GColor bright_col = GColorYellow;
#else
    GColor bright_col = GColorWhite;
#endif

    // Animate stripe horizontally while actively flushing buffered data over BT
    // or actively recording an offline workout; keep static when paused/waiting.
    int phase = is_bt_hazard_animating() ? (int)((time(NULL) * 4) % pitch) : 0;

    graphics_context_set_fill_color(ctx, bright_col);
    graphics_fill_rect(ctx, GRect(0, 0, bar_w, bar_h), 0, GCornerNone);

    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_context_set_stroke_width(ctx, 1);
    for (int y = 0; y < bar_h; y++) {
        for (int x = -pitch; x < bar_w + pitch; x += pitch) {
            int sx = x - y + phase;
            int ex = sx + stripe_w - 1;
            if (ex < 0 || sx >= bar_w) continue;
            if (sx < 0) sx = 0;
            if (ex >= bar_w) ex = bar_w - 1;
            graphics_draw_line(ctx, GPoint(sx, y), GPoint(ex, y));
        }
    }
}

static void bring_bt_hazard_layer_to_front(void) {
    if (s_bt_hazard_layer && s_main_window) {
        Layer *root = window_get_root_layer(s_main_window);
        layer_remove_from_parent(s_bt_hazard_layer);
        layer_add_child(root, s_bt_hazard_layer);
    }
}
#endif

static void time_layer_update_callback(Layer *layer, GContext *ctx) {
    graphics_context_set_text_color(ctx, s_current_main_fg);

    GRect b = layer_get_bounds(layer);
#if defined(PBL_ROUND)
    int active_w = b.size.w;
#else
    int active_w = b.size.w - ACTION_BAR_WIDTH;
#endif

    // 計測開始前 (IDLE / PREPARING / READY) は 2秒周期でワークアウト種別名と 00:00 を交互表示
    if (s_app_state < 3 && s_show_activity_name_in_header) {
        const char *act_name = ui_activity_picker_get_name_by_id((uint8_t)s_current_activity);
        int box_h = 38;
#if defined(PBL_PLATFORM_CHALK)
        int box_y = b.size.h - box_h - 4;
        int box_x = 30;
        int box_w = active_w - 60;
#elif defined(PBL_PLATFORM_GABBRO)
        int box_y = b.size.h - box_h - 6;
        int box_x = 28;
        int box_w = active_w - 56;
#else
        int box_y = (b.size.h - box_h) / 2;
        int box_x = 2;
        int box_w = active_w - 4;
#endif
        if (box_y < 2) box_y = 2;
        graphics_context_set_fill_color(ctx, s_current_main_fg);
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

        graphics_context_set_text_color(ctx, s_current_main_bg);
        graphics_draw_text(ctx, act_name, act_font,
                           GRect(box_x + 2, text_y, box_w - 4, text_h),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
        return;
    }

    if (s_is_long_workout) {
#if defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
        GFont h_font = s_font_long_time;
        GFont ms_font = s_font_huge_time;

        char h_str[16];
        snprintf(h_str, sizeof(h_str), "%s:", s_time_hour_buf);
        char ms_str[16];
        snprintf(ms_str, sizeof(ms_str), "%s:%s", s_time_min_buf, s_time_sec_buf);

        graphics_draw_text(ctx, h_str, h_font, s_rect_hour_5,
                           GTextOverflowModeWordWrap, GTextAlignmentRight, NULL);

        int ms_x = s_rect_min_5.origin.x;
        int ms_w = active_w - ms_x;
        GRect ms_rect = GRect(ms_x, s_rect_min_5.origin.y, ms_w, s_rect_min_5.size.h);
        graphics_draw_text(ctx, ms_str, ms_font, ms_rect,
                           GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
#else
        char hms_str[32];
        snprintf(hms_str, sizeof(hms_str), "%s:%s:%s", s_time_hour_buf, s_time_min_buf, s_time_sec_buf);
        GRect hms_rect = GRect(0, s_rect_hour_5.origin.y, active_w, s_rect_hour_5.size.h);
        graphics_draw_text(ctx, hms_str, s_font_long_time, hms_rect,
                           GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
#endif
    } else {
        char mm_ss_str[16];
        snprintf(mm_ss_str, sizeof(mm_ss_str), "%s:%s", s_time_min_buf, s_time_sec_buf);

        GRect rect3 = GRect(0, s_rect_min_3.origin.y, active_w, s_rect_min_3.size.h);
        graphics_draw_text(ctx, mm_ss_str, s_font_huge_time, rect3,
                           GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    }
}

static void mid_bg_layer_update_callback(Layer *layer, GContext *ctx) {
    ui_mid_bg_layer_update_proc(layer, ctx, s_app_state, s_current_main_bg, s_current_main_fg, s_is_discard_confirm);
}

static void on_graph_dirty_request(void) {
    if (s_graph_layer) layer_mark_dirty(s_graph_layer);
}

/* ==========================================================
   UI状態更新関数
   ========================================================== */
static void update_ui_state(void) {
    if (s_app_state != 5) {
        s_is_discard_confirm = false;
    }

    GColor pc = GColorWhite;
#if defined(PBL_COLOR)
    pc = (GColor){.argb = ui_color_picker_get_personal_color_argb()};
#endif

    bool is_active = (s_app_state == 3);

#if defined(PBL_COLOR)
    bool pc_is_bright = gcolor_equal(gcolor_legible_over(pc), GColorBlack);

    if (ui_color_picker_is_active() && s_action_bar) {
        s_current_main_bg = ui_color_picker_get_preview_is_running() ? pc : gcolor_legible_over(pc);
        s_current_main_fg = ui_color_picker_get_preview_is_running() ? gcolor_legible_over(pc) : pc;
    } else {
        if (is_active) {
            s_current_main_bg = pc_is_bright ? pc : GColorWhite;
            s_current_main_fg = pc_is_bright ? GColorBlack : pc;
        } else {
            s_current_main_bg = pc_is_bright ? GColorBlack : pc;
            s_current_main_fg = pc_is_bright ? pc : GColorWhite;
        }
    }
#else
    if (is_active) {
        s_current_main_bg = GColorWhite;
        s_current_main_fg = GColorBlack;
    } else {
        s_current_main_bg = GColorBlack;
        s_current_main_fg = GColorWhite;
    }
#endif

    if (comm_service_is_map_open_requested() && !ui_map_is_active() && s_main_window) {
        comm_service_clear_map_open_request();
        ui_map_create(s_main_window, s_current_main_bg, s_current_main_fg);
        comm_service_send_map_state(1);
    }

    if (s_main_window) {
        window_set_background_color(s_main_window, s_current_main_bg);
    }
    
    bool hide_pickers = ui_activity_picker_is_active() || 
                        ui_course_picker_is_active() || 
                        ui_intermediate_menu_is_active() || 
                        ui_map_is_active();
#if defined(PBL_COLOR)
    hide_pickers = hide_pickers || ui_color_picker_is_active();
#endif

    // 中段コックピット背景・グラフ・ActionBarの完全非表示制御
    if (s_mid_bg_layer) layer_set_hidden(s_mid_bg_layer, hide_pickers);
    if (s_graph_layer) layer_set_hidden(s_graph_layer, hide_pickers || s_is_discard_confirm);
    // ActionBar is always kept visible with transparent background in map mode

    // 中段テキストレイヤーの表示制御（BT切断中・ローカルオフライン計測時はオフライン専用表示のため非表示）
    bool is_offline_workout = (s_app_state == 3) && (comm_service_is_offline() || comm_service_is_local_offline_session());
    bool hide_mid = hide_pickers || s_is_discard_confirm || is_offline_workout || !graph_data_is_detail_mode(s_app_state);
    if (s_dist_layer) layer_set_hidden(text_layer_get_layer(s_dist_layer), hide_mid);
    if (s_step_layer) layer_set_hidden(text_layer_get_layer(s_step_layer), hide_mid);
    if (!health_monitor_has_hr_sensor()) {
        if (s_hr_layer) layer_set_hidden(text_layer_get_layer(s_hr_layer), true);
    } else {
        if (s_hr_layer) layer_set_hidden(text_layer_get_layer(s_hr_layer), hide_mid);
    }
    if (s_clock_layer) layer_set_hidden(text_layer_get_layer(s_clock_layer), hide_mid);

    // 上段時間レイヤーの表示制御（マップ表示中は完全に隠す）
    bool hide_time = ui_map_is_active();
    if (s_time_layer) {
        layer_set_hidden(s_time_layer, hide_time);
        layer_mark_dirty(s_time_layer);
    }
    
    GColor mid_text_color = is_active ? s_current_main_bg : s_current_main_fg;
    TextLayer *mid_tls[] = { s_clock_layer, s_dist_layer, s_hr_layer, s_step_layer };
    for (uint32_t i = 0; i < ARRAY_LENGTH(mid_tls); i++) {
        if (mid_tls[i]) text_layer_set_text_color(mid_tls[i], mid_text_color);
    }

    if (s_action_bar) {
        if (ui_map_is_active()) {
            // マップ表示中：背景を完全に透明（GColorClear）にし、スッキリした黒アイコンをボタン真正面に表示
            action_bar_layer_set_background_color(s_action_bar, GColorClear);
            update_action_bar_icons(true, ACTION_ICON_UP, ACTION_ICON_GRAPH, ACTION_ICON_DOWN);
        } else {
            action_bar_layer_set_background_color(s_action_bar, pc);
            
            bool use_black_icons = gcolor_equal(gcolor_legible_over(pc), GColorBlack);
            
            bool icon_cond = ui_activity_picker_is_active() || ui_course_picker_is_active() || ui_intermediate_menu_is_active();
#if defined(PBL_COLOR)
            icon_cond = icon_cond || ui_color_picker_is_active();
#endif
            if (icon_cond) {
                ActionIconType select_icon = (ui_intermediate_menu_is_active() || ui_course_picker_is_active()) ? ACTION_ICON_CHECK : ACTION_ICON_SAVE;
                update_action_bar_icons(use_black_icons, ACTION_ICON_UP, select_icon, ACTION_ICON_DOWN);
            } else {
                if (s_app_state < 3) {
                    update_action_bar_icons(use_black_icons, ACTION_ICON_PLAY, ACTION_ICON_SETTING, ACTION_ICON_GRAPH);
                } else if (s_app_state == 3) { 
                    update_action_bar_icons(use_black_icons, ACTION_ICON_PAUSE, ACTION_ICON_NONE, ACTION_ICON_GRAPH);
                } else if (s_app_state == 4) { 
                    update_action_bar_icons(use_black_icons, ACTION_ICON_PLAY, ACTION_ICON_STOP, ACTION_ICON_GRAPH);
                } else if (s_app_state == 5) { 
                    if (s_is_discard_confirm) {
                        update_action_bar_icons(use_black_icons, ACTION_ICON_NONE, ACTION_ICON_TRASH, ACTION_ICON_NONE);
                    } else {
                        update_action_bar_icons(use_black_icons, ACTION_ICON_SAVE, ACTION_ICON_NONE, ACTION_ICON_TRASH);
                    }
                } else if (s_app_state == 6) { 
                    update_action_bar_icons(use_black_icons, ACTION_ICON_NONE, ACTION_ICON_CHECK, ACTION_ICON_GRAPH);
                }
            }
        }
    }

    if (!ui_marquee_is_custom()) {
        if ((s_app_state < 3 || s_app_state >= 5) && !hide_pickers && !s_is_discard_confirm) {
            ui_marquee_trigger(s_app_state, s_current_main_fg, s_current_main_bg);
        } else {
            ui_marquee_destroy();
        }
    }
    
    if (s_mid_bg_layer && s_action_bar) {
        if (is_active) {
            layer_insert_above_sibling(s_mid_bg_layer, action_bar_layer_get_layer(s_action_bar));
        } else {
            layer_insert_below_sibling(s_mid_bg_layer, action_bar_layer_get_layer(s_action_bar));
        }
        
        if (s_graph_layer) layer_insert_above_sibling(s_graph_layer, action_bar_layer_get_layer(s_action_bar));
        if (s_time_layer) layer_insert_above_sibling(s_time_layer, s_mid_bg_layer);
        TextLayer *tls[] = { s_dist_layer, s_step_layer, s_hr_layer, s_clock_layer };
        for (uint32_t i = 0; i < ARRAY_LENGTH(tls); i++) {
            if (tls[i]) layer_insert_above_sibling(text_layer_get_layer(tls[i]), s_mid_bg_layer);
        }
    }

    if (s_mid_bg_layer) layer_mark_dirty(s_mid_bg_layer);
    if (s_graph_layer) layer_mark_dirty(s_graph_layer);
#if IRON_OFFLINE_BUFFER_ENABLED
    bring_bt_hazard_layer_to_front();
    if (s_bt_hazard_layer) layer_mark_dirty(s_bt_hazard_layer);
#endif

#if defined(PBL_COLOR)
    if (ui_color_picker_is_active()) ui_color_picker_update_colors(s_current_main_bg, s_current_main_fg);
#endif
    if (ui_intermediate_menu_is_active()) ui_intermediate_menu_update_colors(s_current_main_bg, s_current_main_fg);
    if (ui_activity_picker_is_active()) ui_activity_picker_update_colors(s_current_main_bg, s_current_main_fg);
    if (ui_course_picker_is_active()) ui_course_picker_update_colors(s_current_main_bg, s_current_main_fg);
}

/* ==========================================================
   タイマーハンドラ
   ========================================================== */
static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
    static char last_clock_buf[16] = "";
    clock_copy_time_string(s_clock_buf, 16);
    if (strcmp(s_clock_buf, last_clock_buf) != 0) {
        strcpy(last_clock_buf, s_clock_buf);
        if (s_clock_layer) {
            text_layer_set_text(s_clock_layer, s_clock_buf);
        }
        if (ui_map_is_active()) {
            ui_map_mark_dirty();
        }
    }

    if (s_app_state < 3 && tick_time != NULL) {
        s_header_toggle_sec++;
        if (s_header_toggle_sec >= 2) {
            s_header_toggle_sec = 0;
            s_show_activity_name_in_header = !s_show_activity_name_in_header;
            if (s_time_layer && !ui_map_is_active()) {
                layer_mark_dirty(s_time_layer);
            }
        }
    }

    static int last_hr_display = -1;
    if (health_monitor_has_hr_sensor()) {
        int current_hr = health_monitor_poll_current_hr();
        if (current_hr != last_hr_display) {
            last_hr_display = current_hr;
            if (current_hr < 30) snprintf(s_hr_buf, 16, "--");
            else snprintf(s_hr_buf, 16, "%d", current_hr);
            if (s_hr_layer) text_layer_set_text(s_hr_layer, s_hr_buf);
        }
    } else {
        if (last_hr_display != -2) {
            snprintf(s_hr_buf, 16, "--");
            last_hr_display = -2;
        }
    }
    
#if defined(PBL_COLOR)
    if (ui_color_picker_is_active() && s_action_bar) {
        ui_color_picker_toggle_preview();
        update_ui_state();
    }
#endif

    if (s_app_state == 3 && !s_is_paused) {
        // 計測中かつ非ポーズ時：ウォッチ側のハードウェアRTC（毎秒ジャスト）で
        // 規則正しく等間隔に +1秒 して描画を更新する。
        // これによりBluetoothパケットの到着揺らぎ（ジッター）に左右されず、滑らかに時計が進む。
        comm_service_increment_elapsed_seconds();
        if (s_time_layer) layer_mark_dirty(s_time_layer);
        if (ui_map_is_active()) ui_map_mark_dirty();
    }
#if IRON_OFFLINE_BUFFER_ENABLED
    if (is_bt_hazard_animating()) {
        // バッファ同期中またはオフライン記録中は上端ハザード帯をアニメーション更新
        if (s_bt_hazard_layer) layer_mark_dirty(s_bt_hazard_layer);
    }
#endif

    HealthMonitorSample sample;
    if (health_monitor_on_tick(s_app_state == 3, &sample)) {
        comm_service_record_health_sample(&sample);
    }

#if IRON_OFFLINE_BUFFER_ENABLED
    if (s_app_state == 4 && comm_service_is_local_offline_session()) {
        comm_service_record_pause_tick();
    }
    if (s_app_state == 3 && (comm_service_is_offline() || comm_service_is_local_offline_session())) {
        if (s_mid_bg_layer) layer_mark_dirty(s_mid_bg_layer);
        if (s_graph_layer) layer_mark_dirty(s_graph_layer);
    }
#endif
}

/* ==========================================================
   ウィンドウロード・メイン関数
   ========================================================== */
static void main_window_load(Window *window) {
    Layer *wl = window_get_root_layer(window);
    GRect b = layer_get_bounds(wl);
    int wt = b.size.w;
    int h = b.size.h;

    s_is_small_screen = (wt <= 144 && h <= 168);
#if defined(PBL_ROUND)
    s_is_round_screen = true;
#else
    s_is_round_screen = (wt == 180 && h == 180) || (wt == 260 && h == 260); 
#endif

    s_action_bar = action_bar_layer_create();
    action_bar_layer_set_click_config_provider(s_action_bar, click_config_provider);
    action_bar_layer_add_to_window(s_action_bar, window);

    s_mid_bg_layer = layer_create(GRect(0, 0, wt, h));
    layer_set_update_proc(s_mid_bg_layer, mid_bg_layer_update_callback);
    layer_add_child(wl, s_mid_bg_layer);

    int active_w = wt - ACTION_BAR_WIDTH;

    int m3w = 0, c3w = 0, s3w = 0;
    int h5w = 0, c1w = 0, m5w = 0, c2w = 0, s5w = 0;
    int r_h3 = 0, r_h5 = 0;
    int y3_base_m = 0;
    int y5_base_h = 0, y5_base_m = 0;
    int offset_x3 = 0, offset_x5 = 0;
    bool use_overlap = false;
    int vm3 = 0, vc3 = 0, vs3 = 0;
    int vh5 = 0, vc1 = 0, vm5 = 0, vc2 = 0, vs5 = 0;
    int upper_h = 0, mid_h = 0, lower_h = 0;
    int row1_y = 0, row2_y = 0;
    int lx = 0, rx = 0, row_h = 0;

#if defined(PBL_PLATFORM_APLITE)
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    
    use_overlap = false;
    m3w = 42; c3w = 10; s3w = 42;
    h5w = 22; c1w = 6; m5w = 42; c2w = 6; s5w = 42;
    r_h3 = 40; r_h5 = 40;
    
    int h3 = h / 3;
    y3_base_m = (h3 / 2) - 18;
    y5_base_h = y3_base_m;
    y5_base_m = y3_base_m;
    
    mid_h = h3; upper_h = h3; lower_h = h - mid_h - upper_h;
    row_h = 28;
    lx = 18; rx = (active_w / 2) + 20;
    row1_y = upper_h + 5; row2_y = upper_h + 33;

#elif defined(PBL_PLATFORM_BASALT) || defined(PBL_PLATFORM_DIORITE) || defined(PBL_PLATFORM_FLINT)
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_38_BOLD_NUMBERS);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_26_BOLD_NUMBERS_AM_PM);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    
    use_overlap = false;
    m3w = 52; c3w = 8; s3w = 52;
    h5w = 22; c1w = 6; m5w = 42; c2w = 6; s5w = 42;
    r_h3 = 50; r_h5 = 50;
    
    int h3 = h / 3;
    y3_base_m = (h3 / 2) - 20;
    y5_base_h = y3_base_m + 4;
    y5_base_m = y3_base_m + 4;
    
    mid_h = h3; upper_h = h3; lower_h = h - mid_h - upper_h;
    row_h = 28;
    lx = 18; rx = (active_w / 2) + 20;
    row1_y = upper_h + 5; row2_y = upper_h + 33;

#elif defined(PBL_PLATFORM_CHALK)
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_20_BOLD_NUMBERS);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
    
    use_overlap = true;
    m3w = 60; c3w = 14; s3w = 60;
    vm3 = 52; vc3 = 6; vs3 = 52;
    
    h5w = 26; c1w = 12; m5w = 60; c2w = 14; s5w = 60;
    vh5 = 28; vc1 = 0; vm5 = 52; vc2 = 6; vs5 = 52;
    
    r_h3 = 50; r_h5 = 50;
    mid_h = 45; upper_h = (h - mid_h) / 2; lower_h = h - mid_h - upper_h;
    
    y3_base_m = upper_h - 48; 
    y5_base_m = upper_h - 48; 
    y5_base_h = upper_h - 26;
    offset_x3 = 20; // 画面中央(x=90)に配置: (active_w - t3)/2 + 20 = (140 - t3)/2 + 20 = (180 - t3)/2
    offset_x5 = 3;  // 1時間超で秒とActionBarが衝突するのを回避(右端x<=138, ActionBarとのマージン14px)
    
    row_h = 18;
    int mx = 20;
    lx = mx - 4 + 8; 
    rx = (active_w / 2) + 16 + 8;
    row1_y = upper_h + (mid_h - row_h * 2) / 2 + 2;
    row2_y = row1_y + row_h;

#elif defined(PBL_PLATFORM_EMERY)
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_60_NUMBERS_AM_PM);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
    
    use_overlap = true;
    m3w = 80; c3w = 16; s3w = 80;
    vm3 = 68; vc3 = 8; vs3 = 68;
    
    h5w = 48; c1w = 14; m5w = 60; c2w = 14; s5w = 60;
    vh5 = 42; vc1 = 6; vm5 = 54; vc2 = 6; vs5 = 54;
    r_h3 = 68; r_h5 = 60;
    
    int h3 = h / 3;
    y3_base_m = (h3 / 2) - 36;
    y5_base_h = (h3 / 2) - 26;
    y5_base_m = (h3 / 2) - 26;
    
    offset_x3 = 0;
    offset_x5 = -6;
    
    mid_h = h3; upper_h = h3; lower_h = h - mid_h - upper_h;
    row_h = 28;
    lx = 32; rx = (active_w / 2) + 26;
    row1_y = upper_h + 5; row2_y = upper_h + 33;

#elif defined(PBL_PLATFORM_GABBRO)
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_60_NUMBERS_AM_PM);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_38_BOLD_NUMBERS);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    
    use_overlap = true;
    m3w = 80; c3w = 16; s3w = 80;
    vm3 = 72; vc3 = 10; vs3 = 72;
    
    h5w = 48; c1w = 16; m5w = 80; c2w = 16; s5w = 80;
    vh5 = 52; vc1 = 2; vm5 = 72; vc2 = 10; vs5 = 72;
    
    r_h3 = 72; r_h5 = 72;
    mid_h = 65; upper_h = (h - mid_h) / 2; lower_h = h - mid_h - upper_h;
    
    y3_base_m = upper_h - 68; 
    y5_base_m = upper_h - 68; 
    y5_base_h = upper_h - 46;
    offset_x3 = 20; // 画面中央(x=130)に配置: (active_w - t3)/2 + 20 = (220 - t3)/2 + 20 = (260 - t3)/2
    offset_x5 = -8; // 1時間超で秒とActionBarが衝突するのを回避(右端x<=202, ActionBarとのマージン28px)
    
    row_h = 28;
    int mx = 30;
    lx = mx + 10 + 8;
    rx = (active_w / 2) + 22 + 8;
    row1_y = upper_h + (mid_h - row_h * 2) / 2 - 2;
    row2_y = row1_y + row_h;
#else
    s_font_huge_time = fonts_get_system_font(FONT_KEY_LECO_42_NUMBERS);
    s_font_long_time = fonts_get_system_font(FONT_KEY_LECO_32_BOLD_NUMBERS);
    s_font_mid_data = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    
    use_overlap = false;
    m3w = 60; c3w = 12; s3w = 60;
    h5w = 30; c1w = 12; m5w = 60; c2w = 12; s5w = 60;
    r_h3 = 50; r_h5 = 50;
    
    int h3 = h / 3;
    y3_base_m = (h3 / 2) - 25;
    y5_base_h = y3_base_m + 4;
    y5_base_m = y3_base_m + 4;
    
    mid_h = h3; upper_h = h3; lower_h = h - mid_h - upper_h;
    row_h = 28;
    lx = 26; rx = (active_w / 2) + 20;
    row1_y = upper_h + 5; row2_y = upper_h + 33;
#endif

    s_graph_layer = layer_create(GRect(0, upper_h + mid_h, wt, lower_h));
    layer_set_update_proc(s_graph_layer, graph_layer_update_callback);
    layer_add_child(wl, s_graph_layer);

    ui_marquee_init(window, s_action_bar, s_graph_layer);

    if (use_overlap) {
        int t3 = vm3 + vc3 + vs3;
        (void)t3;
#if !defined(PBL_PLATFORM_CHALK)
        int sx3 = (active_w - t3) / 2 + offset_x3;
        int cx_m3 = sx3 + vm3 / 2;
#endif
        
        int t5 = vh5 + vc1 + vm5 + vc2 + vs5;
        int sx5 = (active_w - t5) / 2 + offset_x5;
        int cx_h5 = sx5 + vh5 / 2;
        int cx_m5 = sx5 + vh5 + vc1 + vm5 / 2;

        s_rect_hour_5 = GRect(cx_h5 - h5w/2, y5_base_h, h5w, r_h5);
        s_rect_min_5 = GRect(cx_m5 - m5w/2, y5_base_m, m5w, r_h5);
        
#if defined(PBL_PLATFORM_CHALK)
        s_rect_min_3 = s_rect_min_5;
#else
        s_rect_min_3 = GRect(cx_m3 - m3w/2, y3_base_m, m3w, r_h3);
#endif
    } else {
        int t3 = m3w + c3w + s3w;
        int sx3 = (active_w - t3) / 2 + offset_x3;
        s_rect_min_3 = GRect(sx3, y3_base_m, m3w, r_h3);
        
        int t5 = h5w + c1w + m5w + c2w + s5w;
        int sx5 = (active_w - t5) / 2 + offset_x5;
        s_rect_hour_5 = GRect(sx5, y5_base_h, h5w, r_h5);
        s_rect_min_5 = GRect(sx5 + h5w + c1w, y5_base_m, m5w, r_h5);
    }

    int tw_left = rx - lx - 2;
    int tw_right = active_w - rx;

    s_dist_layer = text_layer_create(GRect(lx, row1_y, tw_left, row_h));
    s_step_layer = text_layer_create(GRect(rx, row1_y, tw_right, row_h));
    s_hr_layer = text_layer_create(GRect(lx, row2_y, tw_left, row_h));
    s_clock_layer = text_layer_create(GRect(rx, row2_y, tw_right, row_h));
    
    s_time_layer = layer_create(GRect(0, 0, wt, upper_h));
    layer_set_update_proc(s_time_layer, time_layer_update_callback);
    layer_add_child(wl, s_time_layer);
    
    text_layer_set_font(s_dist_layer, s_font_mid_data);
    text_layer_set_background_color(s_dist_layer, GColorClear);
    text_layer_set_text_alignment(s_dist_layer, GTextAlignmentLeft);
    text_layer_set_text(s_dist_layer, s_dist_buf);
    layer_add_child(wl, text_layer_get_layer(s_dist_layer));
    
    text_layer_set_font(s_step_layer, s_font_mid_data);
    text_layer_set_background_color(s_step_layer, GColorClear);
    text_layer_set_text_alignment(s_step_layer, GTextAlignmentLeft);
    text_layer_set_text(s_step_layer, s_step_buf);
    layer_add_child(wl, text_layer_get_layer(s_step_layer));
    
    text_layer_set_font(s_hr_layer, s_font_mid_data);
    text_layer_set_background_color(s_hr_layer, GColorClear);
    text_layer_set_text_alignment(s_hr_layer, GTextAlignmentLeft);
    text_layer_set_text(s_hr_layer, s_hr_buf);
    layer_add_child(wl, text_layer_get_layer(s_hr_layer));
    
    text_layer_set_font(s_clock_layer, s_font_mid_data);
    text_layer_set_background_color(s_clock_layer, GColorClear);
    text_layer_set_text_alignment(s_clock_layer, GTextAlignmentLeft);
    text_layer_set_text(s_clock_layer, s_clock_buf);
    layer_add_child(wl, text_layer_get_layer(s_clock_layer));

#if IRON_OFFLINE_BUFFER_ENABLED
#if defined(PBL_PLATFORM_GABBRO)
    const int hazard_h = 14;
#elif defined(PBL_PLATFORM_EMERY)
    const int hazard_h = 12;
#else // flint (144x168)
    const int hazard_h = 8;
#endif
    s_bt_hazard_layer = layer_create(GRect(0, 0, wt, hazard_h));
    layer_set_update_proc(s_bt_hazard_layer, bt_hazard_layer_update_callback);
    layer_add_child(wl, s_bt_hazard_layer);
#endif

    graph_data_load_from_persist(&s_current_activity, &s_selected_color_idx);
#if defined(PBL_COLOR)
    ui_color_picker_set_selected_idx(s_selected_color_idx);
#endif

    ui_map_init_buffers(s_clock_buf, s_time_hour_buf, s_time_min_buf, s_time_sec_buf, &s_is_long_workout);

    comm_service_set_ui_buffers(
        s_time_hour_buf, s_time_min_buf, s_time_sec_buf,
        s_dist_buf, s_hr_buf, s_step_buf,
        s_dist_layer, s_hr_layer, s_step_layer,
        &s_app_state, &s_is_paused, &s_is_long_workout,
        &s_current_activity
    );

    comm_service_restore_session_state();

    update_ui_state(); 
    tick_handler(NULL, SECOND_UNIT); 
}

static void main_window_unload(Window *window) {
    ui_mic_visualizer_stop();
    comm_service_save_session_state();
    graph_data_save_to_persist();
    ui_marquee_deinit();
    
    if (s_ignore_single_click_timer) {
        app_timer_cancel(s_ignore_single_click_timer);
        s_ignore_single_click_timer = NULL;
    }

    ui_map_destroy();
    ui_activity_picker_destroy();
    ui_course_picker_destroy();
    ui_intermediate_menu_destroy();
#if defined(PBL_COLOR)
    ui_color_picker_destroy();
#endif

#if IRON_OFFLINE_BUFFER_ENABLED
    if (s_bt_hazard_layer) {
        layer_destroy(s_bt_hazard_layer);
        s_bt_hazard_layer = NULL;
    }
#endif
    if (s_time_layer) layer_destroy(s_time_layer);
    TextLayer *destroy_tls[] = { s_clock_layer, s_dist_layer, s_step_layer, s_hr_layer };
    for (uint32_t i = 0; i < ARRAY_LENGTH(destroy_tls); i++) {
        if (destroy_tls[i]) text_layer_destroy(destroy_tls[i]);
    }
    
    if (s_mid_bg_layer) layer_destroy(s_mid_bg_layer);
    if (s_graph_layer) layer_destroy(s_graph_layer);
    if (s_action_bar) action_bar_layer_destroy(s_action_bar);
    
    destroy_action_icons();
}

static void init(void) {
    health_monitor_init();
    graph_data_init();
    ui_course_picker_init();
    ui_activity_picker_init();
    comm_service_init(update_ui_state, on_graph_dirty_request);
    comm_service_request_sync();
    tick_timer_service_subscribe(SECOND_UNIT, tick_handler);

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
    touch_service_subscribe(touch_event_handler, NULL);
#endif
    
    s_main_window = window_create();
    window_set_window_handlers(s_main_window, (WindowHandlers) {
        .load = main_window_load,
        .unload = main_window_unload
    });
    window_stack_push(s_main_window, true);
}

static void deinit(void) {
    comm_service_deinit();
    health_monitor_deinit();
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
    touch_service_unsubscribe();
#endif
    window_destroy(s_main_window);
    tick_timer_service_unsubscribe();
}

int main(void) {
    init();
    app_event_loop();
    deinit();
}
