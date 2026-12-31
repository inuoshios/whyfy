/* Hooks compiled into native/windows/ui.c only when WF_UI_TEST is defined.
 * The CI harness uses them to snapshot fixed models, drive controls and
 * inspect tray registration without changing production behavior. */
#ifndef WF_UI_DEBUG_H
#define WF_UI_DEBUG_H

#include <stdint.h>
#include <windows.h>

typedef struct {
    int added;
    int add_calls;
    int remove_calls;
    int taskbar_readds;
    int last_error;
    int bars;
    int tone;
    int icon_px;
    wchar_t tip[128];
} WfDebugTrayState;

void wf_ui_debug_force_theme(int dark, int high_contrast);
void wf_ui_debug_force_dpi(unsigned dpi);
HWND wf_ui_debug_hwnd(void);
void wf_ui_debug_tray_click(unsigned event);
unsigned wf_ui_debug_taskbar_message(void);
void wf_ui_debug_send_taskbar_created(void);
void wf_ui_debug_tray_state(WfDebugTrayState *st);
int wf_ui_debug_control_rect_px(unsigned ctrl, RECT *out);
int wf_ui_debug_auto_rect_px(RECT *out);
unsigned wf_ui_debug_control_at_px(int x, int y);
unsigned wf_ui_debug_focused(void);
unsigned wf_ui_debug_hover(void);
void wf_ui_debug_open(void);
void wf_ui_debug_close(void);
const char *wf_ui_debug_model_ssid(void);
float wf_ui_debug_body_height(void);
int wf_ui_debug_render_png(const char *path, const uint8_t *json, uint64_t len, unsigned dpi,
                           int dark, int high_contrast, int hover, int pressed, int focused,
                           float max_body_h);
void wf_ui_debug_set_work_area(const RECT *work, unsigned dpi);
float wf_ui_debug_body_height_limit(unsigned work_w_px, unsigned work_h_px, unsigned dpi);
int wf_ui_debug_visible_rows(void);
int wf_ui_debug_show_list(void);
int wf_ui_debug_icon_png(const char *path, int size_px, int bars, int tone, int dark,
                         int high_contrast, int bg_kind);
void wf_ui_debug_position(const RECT *work, const RECT *icon, int has_icon, unsigned dpi,
                          float body_h, int *x, int *y, int *w, int *h);
void wf_ui_debug_destroy_window(void);
void wf_ui_debug_shutdown(void);
void wf_render_debug_reset_clip(void);
int wf_render_debug_clip_violations(void);
const char *wf_render_debug_clip_note(void);
const char *wf_render_debug_list_note(void);
int wf_ui_debug_row_bars(int idx);
int wf_ui_debug_spark_count(void);
double wf_ui_debug_spark_value(int idx);

#endif
