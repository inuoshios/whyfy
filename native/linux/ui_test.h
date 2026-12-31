#ifndef WF_LINUX_UI_TEST_H
#define WF_LINUX_UI_TEST_H

/* Debug/test hooks compiled in only with -DWF_UI_DEBUG_HOOKS. */
#ifdef WF_UI_DEBUG_HOOKS
#include <stdint.h>

int wf_ui_test_render_png(const uint8_t *json, uint64_t len, const char *path,
                          int dark, int scale, int margin);
int wf_ui_test_control_rect(int ctrl, double *x, double *y, double *w, double *h);
int wf_ui_test_theme_dark(void);
void *wf_ui_test_window(void);
void *wf_ui_test_control(int ctrl);
int wf_ui_test_has_model(void);
int wf_ui_test_tray_state(void);
int wf_ui_test_no_tray_mode(void);
void wf_ui_test_set_tray_grace_ms(int ms);
int wf_ui_test_tray_grace_ms(void);
int wf_ui_test_is_wayland(void);
const char *wf_ui_test_last_activation_token(void);
int wf_ui_test_model_rows(void);
int wf_ui_test_model_spark(void);
int wf_ui_test_text_fits(const char *text, double px, int weight, double kern,
                         double width);
#endif

#endif
