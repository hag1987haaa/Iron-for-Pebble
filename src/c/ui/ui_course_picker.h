#pragma once
#include <pebble.h>
#include "../app_state.h"

#if defined(PBL_PLATFORM_APLITE)

static inline void ui_course_picker_init(void) {}
static inline void ui_course_picker_save(void) {}
static inline void ui_course_picker_create(Window *window, ActionBarLayer *action_bar, GColor main_bg, GColor main_fg) {
    (void)window; (void)action_bar; (void)main_bg; (void)main_fg;
}
static inline void ui_course_picker_destroy(void) {}
static inline bool ui_course_picker_is_active(void) { return false; }
static inline void ui_course_picker_update_colors(GColor main_bg, GColor main_fg) {
    (void)main_bg; (void)main_fg;
}
static inline void ui_course_picker_handle_up(void) {}
static inline void ui_course_picker_handle_down(void) {}
static inline void ui_course_picker_handle_select(void) {}
static inline void ui_course_picker_parse_and_set(const char *data_str) { (void)data_str; }
static inline bool ui_course_picker_has_dirty(void) { return false; }
static inline int ui_course_picker_format_dirty(char *out_buf, size_t out_size, uint32_t *out_mask) {
    if (out_buf && out_size > 0) out_buf[0] = '\0';
    if (out_mask) *out_mask = 0;
    return 0;
}
static inline void ui_course_picker_ack_dirty_mask(uint32_t mask) { (void)mask; }

#else

// 初期化・ロード
void ui_course_picker_init(void);

// 永続化保存
void ui_course_picker_save(void);

// レイヤー制御
void ui_course_picker_create(Window *window, ActionBarLayer *action_bar, GColor main_bg, GColor main_fg);
void ui_course_picker_destroy(void);
bool ui_course_picker_is_active(void);
void ui_course_picker_update_colors(GColor main_bg, GColor main_fg);

// ナビゲーション・トグル操作
void ui_course_picker_handle_up(void);
void ui_course_picker_handle_down(void);
void ui_course_picker_handle_select(void);

// Androidからの一括受信データパース
void ui_course_picker_parse_and_set(const char *data_str);

// 未同期トグル状態の管理（Androidディープスリープ対策）
bool ui_course_picker_has_dirty(void);
int ui_course_picker_format_dirty(char *out_buf, size_t out_size, uint32_t *out_mask);
void ui_course_picker_ack_dirty_mask(uint32_t mask);

#endif
