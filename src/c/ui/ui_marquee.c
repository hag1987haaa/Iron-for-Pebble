#include "ui_marquee.h"
#include "../comm/comm_service.h"

static Window *s_window = NULL;
static ActionBarLayer *s_action_bar = NULL;
static Layer *s_graph_layer = NULL;

static TextLayer *s_msg_layer = NULL;
static Layer *s_msg_container_layer = NULL;
static PropertyAnimation *s_marquee_anim = NULL;
static AppTimer *s_marquee_timer = NULL;
static bool s_is_marquee_visible = false;
static bool s_is_custom_marquee = false;
static GColor s_current_fg, s_current_bg;
static uint8_t s_current_app_state = 0;
static const char *s_current_state_msg = NULL;

static void marquee_timer_callback(void *context);
static void create_marquee_layers(void);
static void show_marquee_layers(void);

static void msg_container_update_proc(Layer *layer, GContext *ctx) {
    graphics_context_set_fill_color(ctx, s_current_bg);
    graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
}

void ui_marquee_init(Window *window, ActionBarLayer *action_bar, Layer *graph_layer) {
    s_window = window;
    s_action_bar = action_bar;
    s_graph_layer = graph_layer;
#if !defined(PBL_PLATFORM_APLITE)
    create_marquee_layers();
    if (s_msg_container_layer) {
        layer_set_hidden(s_msg_container_layer, true);
    }
#endif
    s_is_marquee_visible = false;
}

void ui_marquee_set_action_bar(ActionBarLayer *action_bar) {
    s_action_bar = action_bar;
}

void ui_marquee_set_graph_layer(Layer *graph_layer) {
    s_graph_layer = graph_layer;
}

void ui_marquee_stop(void) {
    if (s_marquee_anim) {
        PropertyAnimation *anim_to_destroy = s_marquee_anim;
        s_marquee_anim = NULL;
        animation_unschedule(property_animation_get_animation(anim_to_destroy));
        property_animation_destroy(anim_to_destroy);
    }
    if (s_marquee_timer) {
        app_timer_cancel(s_marquee_timer);
        s_marquee_timer = NULL;
    }
}

void ui_marquee_destroy_force(void) {
    ui_marquee_stop();
#if defined(PBL_PLATFORM_APLITE)
    if (s_msg_layer) {
        text_layer_destroy(s_msg_layer);
        s_msg_layer = NULL;
    }
    if (s_msg_container_layer) {
        layer_destroy(s_msg_container_layer);
        s_msg_container_layer = NULL;
    }
#else
    if (s_msg_container_layer && s_is_marquee_visible) {
        layer_set_hidden(s_msg_container_layer, true);
    }
#endif
    s_is_marquee_visible = false;
    s_is_custom_marquee = false;
    if (s_graph_layer) layer_mark_dirty(s_graph_layer);
}

void ui_marquee_destroy(void) {
    if (s_is_custom_marquee && s_marquee_timer) {
        return; // カスタムメッセージ（アラート）表示中は破棄をガードして画面維持
    }
    ui_marquee_destroy_force();
}

void ui_marquee_deinit(void) {
    ui_marquee_stop();
    if (s_msg_layer) {
        text_layer_destroy(s_msg_layer);
        s_msg_layer = NULL;
    }
    if (s_msg_container_layer) {
        layer_destroy(s_msg_container_layer);
        s_msg_container_layer = NULL;
    }
    s_is_marquee_visible = false;
    s_is_custom_marquee = false;
}

bool ui_marquee_is_active(void) { return (s_msg_container_layer != NULL && s_is_marquee_visible); }
bool ui_marquee_is_custom(void) { return s_is_custom_marquee; }

static void create_marquee_layers(void) {
    if (s_msg_container_layer != NULL || !s_window) return;
    
    Layer *wl = window_get_root_layer(s_window);
    GRect b = layer_get_bounds(wl);
    
#if defined(PBL_PLATFORM_GABBRO)
    int w = b.size.w;
    int container_y = 180;
    int container_h = 38;
    GFont marquee_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
#elif defined(PBL_PLATFORM_CHALK)
    int w = b.size.w;
    int container_y = 124; // 下段中央(普段の数値位置)に配置
    int container_h = 32;
    GFont marquee_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
#elif defined(PBL_PLATFORM_EMERY)
    int w = b.size.w - ACTION_BAR_WIDTH;
    int container_y = 168;
    int container_h = 36;
    GFont marquee_font = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
#elif defined(PBL_PLATFORM_APLITE)
    int w = b.size.w - ACTION_BAR_WIDTH;
    int container_y = 122;
    int container_h = 24;
    GFont marquee_font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
#else
    int w = b.size.w - ACTION_BAR_WIDTH;
    int container_y = 122; // 下段中央に配置
    int container_h = 30;
    GFont marquee_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
#endif

    s_msg_container_layer = layer_create(GRect(0, container_y, w, container_h));
    layer_set_update_proc(s_msg_container_layer, msg_container_update_proc);
    
    if (s_action_bar) {
        layer_insert_below_sibling(s_msg_container_layer, action_bar_layer_get_layer(s_action_bar));
    } else {
        layer_add_child(wl, s_msg_container_layer);
    }
    
    s_msg_layer = text_layer_create(GRect(w, -2, 450, container_h));
    text_layer_set_font(s_msg_layer, marquee_font);
    text_layer_set_background_color(s_msg_layer, GColorClear);
    layer_add_child(s_msg_container_layer, text_layer_get_layer(s_msg_layer));
}

static void show_marquee_layers(void) {
    create_marquee_layers();
    if (!s_msg_container_layer) return;
    if (s_action_bar) {
        layer_insert_below_sibling(s_msg_container_layer, action_bar_layer_get_layer(s_action_bar));
    }
    if (!s_is_marquee_visible) {
        s_is_marquee_visible = true;
        layer_set_hidden(s_msg_container_layer, false);
        if (s_graph_layer) layer_mark_dirty(s_graph_layer);
    } else {
        layer_mark_dirty(s_msg_container_layer);
    }
}

static void anim_stopped_handler(Animation *animation, bool finished, void *context) {
    if (s_marquee_anim && property_animation_get_animation(s_marquee_anim) == animation) {
        PropertyAnimation *anim_to_destroy = s_marquee_anim;
        s_marquee_anim = NULL;
        property_animation_destroy(anim_to_destroy);
    }
    
    if (finished && (s_current_app_state == 4 || s_current_app_state == 5 || s_current_app_state == 6)) {
        ui_marquee_destroy();
        if (s_marquee_timer) app_timer_cancel(s_marquee_timer);
        s_marquee_timer = app_timer_register(5000, marquee_timer_callback, NULL);
    } else if (finished && (s_current_app_state < 3)) {
        ui_marquee_trigger(s_current_app_state, s_current_fg, s_current_bg);
    } else if (finished) {
        ui_marquee_destroy();
    }
}

static void marquee_timer_callback(void *context) {
    s_marquee_timer = NULL;
    ui_marquee_trigger(s_current_app_state, s_current_fg, s_current_bg);
}

static void custom_msg_timer_callback(void *context) {
    s_marquee_timer = NULL;
    s_is_custom_marquee = false;
    if (s_current_app_state == 4 || s_current_app_state == 5 || s_current_app_state == 6) {
        ui_marquee_destroy_force();
        s_marquee_timer = app_timer_register(5000, marquee_timer_callback, NULL);
    } else if (s_current_app_state < 3) {
        ui_marquee_trigger(s_current_app_state, s_current_fg, s_current_bg);
    } else {
        ui_marquee_destroy_force();
    }
}

static GFont get_default_marquee_font(void) {
#if defined(PBL_PLATFORM_GABBRO) || defined(PBL_PLATFORM_EMERY)
    return fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
#elif defined(PBL_PLATFORM_APLITE)
    return fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
#else
    return fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
#endif
}

void ui_marquee_trigger_custom(const char *msg, GColor fg_color, GColor bg_color, uint8_t app_state) {
    if (!msg) return;
    s_current_fg = fg_color;
    s_current_bg = bg_color;
    s_current_app_state = app_state;
    s_is_custom_marquee = true;
    
    ui_marquee_stop();
    show_marquee_layers();
    if (!s_msg_layer || !s_msg_container_layer || !s_window) return;
    
#if defined(PBL_PLATFORM_APLITE)
    static char custom_msg_buf[24];
#else
    static char custom_msg_buf[64];
#endif
    snprintf(custom_msg_buf, sizeof(custom_msg_buf), "%s", msg);

    Layer *wl = window_get_root_layer(s_window);
#if defined(PBL_PLATFORM_CHALK)
    int w = layer_get_bounds(wl).size.w - 36;
    int x = 18;
#elif defined(PBL_PLATFORM_GABBRO)
    int w = layer_get_bounds(wl).size.w - 40;
    int x = 20;
#else
    int w = layer_get_bounds(wl).size.w - ACTION_BAR_WIDTH;
    int x = 0;
#endif

    // 1行で横幅 w に収まる最大フォントを自動選択（ロングプレス等の見切れ・はみ出し防止）
    static const char * const s_font_keys[] = {
#if defined(PBL_PLATFORM_GABBRO) || defined(PBL_PLATFORM_EMERY)
        FONT_KEY_GOTHIC_28_BOLD,
        FONT_KEY_GOTHIC_24_BOLD,
        FONT_KEY_GOTHIC_18_BOLD,
        FONT_KEY_GOTHIC_14_BOLD
#elif defined(PBL_PLATFORM_APLITE)
        FONT_KEY_GOTHIC_18_BOLD,
        FONT_KEY_GOTHIC_14_BOLD
#else
        FONT_KEY_GOTHIC_24_BOLD,
        FONT_KEY_GOTHIC_18_BOLD,
        FONT_KEY_GOTHIC_14_BOLD
#endif
    };
    GFont chosen_font = fonts_get_system_font(s_font_keys[ARRAY_LENGTH(s_font_keys) - 1]);
    int chosen_h = 18;
    for (uint32_t i = 0; i < ARRAY_LENGTH(s_font_keys); i++) {
        GFont f = fonts_get_system_font(s_font_keys[i]);
        GSize sz = graphics_text_layout_get_content_size(custom_msg_buf, f, GRect(0, 0, 400, 50),
                                                         GTextOverflowModeWordWrap, GTextAlignmentLeft);
        if (sz.w <= w - 4) {
            chosen_font = f;
            chosen_h = sz.h;
            break;
        }
    }

    int container_h = layer_get_bounds(s_msg_container_layer).size.h;
    int y_off = (container_h - chosen_h) / 2 - 2;
    if (y_off < -2) y_off = -2;

    text_layer_set_font(s_msg_layer, chosen_font);
    text_layer_set_text(s_msg_layer, custom_msg_buf);
    text_layer_set_text_color(s_msg_layer, s_current_fg);
    text_layer_set_text_alignment(s_msg_layer, GTextAlignmentCenter);
    text_layer_set_overflow_mode(s_msg_layer, GTextOverflowModeTrailingEllipsis);
    
    layer_set_frame(text_layer_get_layer(s_msg_layer), GRect(x, y_off, w, container_h));
    s_marquee_timer = app_timer_register(5000, custom_msg_timer_callback, NULL);
}

void ui_marquee_trigger(uint8_t app_state, GColor fg_color, GColor bg_color) {
    if (s_is_custom_marquee) {
        s_current_fg = fg_color;
        s_current_bg = bg_color;
        s_current_app_state = app_state;
        return;
    }

    static const char * const s_state_msgs[7] = {
        "PRESS [UP] TO START...",
        "SEARCHING GPS ...",
        "READY TO START !",
        NULL,
        NULL,
        "FINISH? [UP] SAVE [DOWN] DISCARD",
        "SAVED ! PRESS SELECT TO RESET"
    };

    const char *msg = (app_state < 7) ? s_state_msgs[app_state] : NULL;
    if (app_state == 4) {
        msg = comm_service_is_auto_paused() ? "AUTO PAUSED" : "MANUAL PAUSE";
    }
#if IRON_OFFLINE_BUFFER_ENABLED
    if (app_state == 1) {
        if (comm_service_is_waking_phone()) {
            msg = "WAKING PHONE ...";
        } else if (comm_service_is_offline()) {
            if (comm_service_has_completed_offline_session()) {
                msg = "UNSENT DATA ! SYNC FIRST";
            } else {
                msg = "NO PHONE ! [UP] START NO GPS";
            }
        }
    } else if (app_state == 6 && comm_service_has_completed_offline_session()) {
        if (comm_service_is_offline()) {
            msg = "SAVED ! SYNC ON RECONNECT";
        } else {
            msg = "SYNCING TO PHONE ...";
        }
    }
#endif

    // すでに同じ app_state かつ同じ文言のマーキーが再生中（または次周回待ち）なら中断せず流し切る
    if (s_current_app_state == app_state && s_current_state_msg == msg &&
        (s_marquee_anim != NULL || s_marquee_timer != NULL)) {
        s_current_fg = fg_color;
        s_current_bg = bg_color;
        if (s_msg_layer) text_layer_set_text_color(s_msg_layer, s_current_fg);
        if (s_msg_container_layer && s_is_marquee_visible) layer_mark_dirty(s_msg_container_layer);
        return;
    }

    s_current_fg = fg_color;
    s_current_bg = bg_color;
    s_current_app_state = app_state;
    s_current_state_msg = msg;

    if (s_current_app_state == 3) {
        ui_marquee_destroy();
        return;
    }

    if (!msg) return;

    ui_marquee_stop();
    show_marquee_layers();
    if (!s_msg_layer || !s_msg_container_layer || !s_window) return;
    
    GFont marquee_font = get_default_marquee_font();
    text_layer_set_font(s_msg_layer, marquee_font);
    text_layer_set_text(s_msg_layer, msg);
    text_layer_set_text_color(s_msg_layer, s_current_fg);
    text_layer_set_text_alignment(s_msg_layer, GTextAlignmentLeft);
    
    Layer *wl = window_get_root_layer(s_window);
#if defined(PBL_ROUND)
    int w = layer_get_bounds(wl).size.w;
#else
    int w = layer_get_bounds(wl).size.w - ACTION_BAR_WIDTH;
#endif
    int mh = layer_get_bounds(s_msg_container_layer).size.h;
    // 文字の実描画幅を計測し、文字が左端を抜け切った瞬間にアニメーション終了→即座に帯を消す
    GSize text_sz = graphics_text_layout_get_content_size(
        msg, marquee_font, GRect(0, 0, 500, mh + 10),
        GTextOverflowModeWordWrap, GTextAlignmentLeft);
    int text_w = text_sz.w + 8;
    if (text_w < 40) text_w = 40;
    if (text_w > 480) text_w = 480;

    GRect start = GRect(w, -2, text_w, mh);
    GRect finish = GRect(-text_w, -2, text_w, mh);

    // 画面幅＋文字幅に応じた一定速度（約100px/秒）でスクロールし、不要な空白待ちを無くす
    int duration_ms = ((w + text_w) * 1000) / 100;
    if (duration_ms < 2200) duration_ms = 2200;
    if (duration_ms > 5000) duration_ms = 5000;
    
    s_marquee_anim = property_animation_create_layer_frame(text_layer_get_layer(s_msg_layer), &start, &finish);
    if (s_marquee_anim) {
        Animation *anim = property_animation_get_animation(s_marquee_anim);
        animation_set_duration(anim, duration_ms);
        animation_set_curve(anim, AnimationCurveLinear);
        animation_set_handlers(anim, (AnimationHandlers) { .stopped = anim_stopped_handler }, NULL);
        animation_schedule(anim);
    }
}
