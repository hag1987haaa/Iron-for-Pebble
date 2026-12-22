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
#include "ui/ui_mid_layer.h"
#include "ui/ui_upper_layer.h"
#include "ui/ui_mic_visualizer.h"
#include "sensor/health_monitor.h"

/* ==========================================================
   グローバル変数
   ========================================================== */
static Window *s_main_window;
static Layer *s_time_layer;
static Layer *s_graph_layer, *s_mid_bg_layer;
#if IRON_OFFLINE_BUFFER_ENABLED
static Layer *s_bt_hazard_layer = NULL;
#endif
static ActionBarLayer *s_action_bar = NULL;

static GColor s_current_main_bg, s_current_main_fg;


static char s_time_hour_buf[8] = "0", s_time_min_buf[8] = "00", s_time_sec_buf[8] = "00";
static char s_clock_buf[16] = "--:--", s_dist_buf[16] = "--", s_hr_buf[16] = "--", s_step_buf[16] = "--";

static uint8_t s_app_state = 0;
static bool s_show_activity_name_in_header = true;
static uint8_t s_header_toggle_sec = 0; 
static bool s_is_long_workout = false;

#define IDLE_AUTO_EXIT_SEC 600 // 10分間無操作（IDLE / RESULT）でバッテリー保護のため自動終了
static uint16_t s_idle_timeout_sec = 0;
static uint8_t s_last_tick_app_state = 0;

static void reset_idle_timeout(void) {
    s_idle_timeout_sec = 0;
}

static ActivityType s_current_activity = ACTIVITY_RUNNING;
static int s_selected_color_idx = 63; // GColorWhiteARGB8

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
static bool is_watch_offline(void) {
    bool is_offline = !connection_service_peek_pebble_app_connection();
#if IRON_OFFLINE_BUFFER_ENABLED
    if (comm_service_is_offline() || comm_service_is_local_offline_session()) {
        is_offline = true;
    }
#endif
    return is_offline;
}

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_CHALK) || defined(PBL_PLATFORM_GABBRO)
static void touch_event_handler(const TouchEvent *event, void *context) {
    if (is_watch_offline()) return;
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
    reset_idle_timeout();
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
            update_ui_state();
            vibes_short_pulse();
            return;
        }
#endif
    } else if (s_app_state == 2) {
        // READY時にUPを押したら即座に状態3(ACTIVE)へ楽観的UI更新
        s_app_state = 3;
        update_ui_state();
    }
#if IRON_OFFLINE_BUFFER_ENABLED
    else if (s_app_state == 3 && (comm_service_is_local_offline_session() || comm_service_is_offline())) {
        // オフライン計測中: UPで一時停止
        s_app_state = 4;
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
        update_ui_state();
        vibes_short_pulse();
        return;
    }
#endif

    // RESULT画面(6)はUPに機能が割り当てられていないため無視
    if (s_app_state == 6) return;

    comm_service_send_button_event(EVENT_BUTTON_UP_CLICK);
    vibes_short_pulse();
}

static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
    reset_idle_timeout();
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
    reset_idle_timeout();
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
    reset_idle_timeout();
    if (should_ignore_long_click()) return;
    trigger_ignore_single_click();
    s_long_click_start_time = app_get_current_time_ms();
    vibes_short_pulse();
}

static void handle_long_click_release(uint8_t event_id) {
    if (ui_map_is_active() || should_ignore_long_click()) return;
    trigger_ignore_single_click();
    if (app_get_current_time_ms() - s_long_click_start_time >= 1200) return;

    if (is_watch_offline()) {
        vibes_double_pulse();
        ui_marquee_trigger_custom("OFFLINE", s_current_main_fg, s_current_main_bg, s_app_state);
        return;
    }

    comm_service_send_button_event(event_id);
    vibes_short_pulse();
}

static void up_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_UP_LONG);
}

static void select_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_SELECT_LONG);
}

static void down_long_click_release_handler(ClickRecognizerRef recognizer, void *context) {
    handle_long_click_release(EVENT_BUTTON_DOWN_LONG);
}

static void back_click_handler(ClickRecognizerRef recognizer, void *context) {
    reset_idle_timeout();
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
    bool is_active_offline_recording = (s_app_state == 3 && (is_offline || is_local_offline));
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
    UpperDisplayState state = {
        .hour = s_time_hour_buf,
        .min = s_time_min_buf,
        .sec = s_time_sec_buf,
        .is_long_workout = s_is_long_workout,
        .show_activity_name = s_show_activity_name_in_header,
        .activity = s_current_activity,
    };
    ui_upper_layer_update_proc(layer, ctx, s_app_state, s_current_main_bg, s_current_main_fg, &state);
}

static void mid_bg_layer_update_callback(Layer *layer, GContext *ctx) {
    MidCockpitBuffers cockpit = {
        .dist = s_dist_buf,
        .steps = s_step_buf,
        .hr = s_hr_buf,
        .clock = s_clock_buf,
        .slots = comm_service_get_cockpit_slots(),
    };
    ui_mid_bg_layer_update_proc(layer, ctx, s_app_state, s_current_main_bg, s_current_main_fg, s_is_discard_confirm, &cockpit);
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

    // スマホ側等から計測開始・遷移(ACTIVE以降)になった場合、開いたままの設定ピッカーを自動クローズ
    if (s_app_state >= 3) {
        bool closed_picker = false;
        if (ui_intermediate_menu_is_active()) { ui_intermediate_menu_destroy(); closed_picker = true; }
        if (ui_activity_picker_is_active()) { ui_activity_picker_destroy(); closed_picker = true; }
        if (ui_course_picker_is_active()) { ui_course_picker_destroy(); closed_picker = true; }
#if defined(PBL_COLOR)
        if (ui_color_picker_is_active()) { ui_color_picker_destroy(); closed_picker = true; }
#endif
        if (closed_picker && s_action_bar && s_main_window) {
            action_bar_layer_remove_from_window(s_action_bar);
            action_bar_layer_add_to_window(s_action_bar, s_main_window);
        }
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
        ui_map_create(s_main_window);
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

    // 中段コックピット・グラフ・ActionBarの完全非表示制御
    if (s_mid_bg_layer) layer_set_hidden(s_mid_bg_layer, hide_pickers);
    if (s_graph_layer) layer_set_hidden(s_graph_layer, hide_pickers || s_is_discard_confirm);
    // ActionBar is always kept visible with transparent background in map mode

    // 上段時間レイヤーの表示制御（マップ表示中、およびAplite以外の全画面アクティビティ選択中は完全に隠す）
    bool hide_time = ui_map_is_active();
#if !defined(PBL_PLATFORM_APLITE)
    hide_time = hide_time || ui_activity_picker_is_active();
#endif
    if (s_time_layer) {
        layer_set_hidden(s_time_layer, hide_time);
        layer_mark_dirty(s_time_layer);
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

    // ピッカー／マップ／破棄確認中はマーキーを強制非表示。
    // それ以外は ui_marquee_trigger に委譲し、カスタム通知中も内部の s_current_app_state を最新に同期する。
    if (hide_pickers || s_is_discard_confirm) {
        ui_marquee_destroy_force();
    } else {
        ui_marquee_trigger(s_app_state, s_current_main_fg, s_current_main_bg);
    }
    
    if (s_mid_bg_layer && s_action_bar) {
        if (is_active) {
            layer_insert_above_sibling(s_mid_bg_layer, action_bar_layer_get_layer(s_action_bar));
        } else {
            layer_insert_below_sibling(s_mid_bg_layer, action_bar_layer_get_layer(s_action_bar));
        }
        
        if (s_graph_layer) {
            layer_insert_above_sibling(s_graph_layer, is_active ? s_mid_bg_layer : action_bar_layer_get_layer(s_action_bar));
        }
        if (s_time_layer) layer_insert_above_sibling(s_time_layer, s_mid_bg_layer);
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
        if (s_mid_bg_layer) layer_mark_dirty(s_mid_bg_layer);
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
            if (s_mid_bg_layer) layer_mark_dirty(s_mid_bg_layer);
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

    if (s_app_state == 3) {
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
    if (tick_time != NULL) {
        if (s_app_state != s_last_tick_app_state) {
            s_last_tick_app_state = s_app_state;
            s_idle_timeout_sec = 0;
        }
        bool can_auto_exit = (s_app_state == 0 || s_app_state == 6);
#if IRON_OFFLINE_BUFFER_ENABLED
        if (can_auto_exit && comm_service_is_bt_connected() &&
            (comm_service_has_pending_telemetry() || comm_service_has_completed_offline_session())) {
            // BT接続中でオフライン記録の同期進行中は自動終了しない
            can_auto_exit = false;
        }
#endif
        if (can_auto_exit) {
            s_idle_timeout_sec++;
            if (s_idle_timeout_sec >= IDLE_AUTO_EXIT_SEC) {
                APP_LOG(APP_LOG_LEVEL_INFO, "Idle auto-exit after %us (state=%u)", (unsigned)s_idle_timeout_sec, (unsigned)s_app_state);
                window_stack_pop_all(true);
                return;
            }
        } else {
            s_idle_timeout_sec = 0;
        }
    }
}

/* ==========================================================
   ウィンドウロード・メイン関数
   ========================================================== */
static void main_window_load(Window *window) {
    Layer *wl = window_get_root_layer(window);
    GRect b = layer_get_bounds(wl);
    int wt = b.size.w;
    int h = b.size.h;

    s_action_bar = action_bar_layer_create();
    action_bar_layer_set_click_config_provider(s_action_bar, click_config_provider);
    action_bar_layer_add_to_window(s_action_bar, window);

    s_mid_bg_layer = layer_create(GRect(0, 0, wt, h));
    layer_set_update_proc(s_mid_bg_layer, mid_bg_layer_update_callback);
    layer_add_child(wl, s_mid_bg_layer);

#if defined(PBL_PLATFORM_CHALK)
    int mid_h = 48;
    int upper_h = (h - mid_h) / 2;
#elif defined(PBL_PLATFORM_GABBRO)
    int mid_h = 70;
    int upper_h = (h - mid_h) / 2;
#else
    int mid_h = h / 3;
    int upper_h = h / 3;
#endif
    int lower_h = h - mid_h - upper_h;

    s_graph_layer = layer_create(GRect(0, upper_h + mid_h, wt, lower_h));
    layer_set_update_proc(s_graph_layer, graph_layer_update_callback);
    layer_add_child(wl, s_graph_layer);

    ui_marquee_init(window, s_action_bar, s_graph_layer);

    s_time_layer = layer_create(GRect(0, 0, wt, upper_h));
    layer_set_update_proc(s_time_layer, time_layer_update_callback);
    layer_add_child(wl, s_time_layer);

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
        &s_app_state, &s_is_long_workout,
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
