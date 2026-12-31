/* Direct2D/DirectWrite renderer for the Whyfy popover and tray icon. */
#ifndef WF_UI_RENDER_H
#define WF_UI_RENDER_H

#include <stdint.h>
#include "ui_json.h"

#define WF_DESIGN_W 356.0f
#define WF_SHADOW_PAD 24.0f

typedef struct {
    float x, y, w, h;
} WfRect;

typedef struct {
    WfRect topline;
    WfRect hero;
    WfRect scan;
    WfRect reconnect;
    WfRect auto_card;
    WfRect section;
    WfRect list;
    WfRect perm_card;
    WfRect location;
    WfRect notice;
    WfRect footer;
    WfRect login;
    WfRect logs;
    WfRect quit;
    size_t visible_rows;
    int show_list;
    float perm_body_h;
    float body_w;
    float body_h;
} WfLayout;

typedef enum {
    WF_CTRL_NONE = 0,
    WF_CTRL_SCAN,
    WF_CTRL_RECONNECT,
    WF_CTRL_AUTO,
    WF_CTRL_LOGIN,
    WF_CTRL_LOGS,
    WF_CTRL_QUIT,
    WF_CTRL_LOCATION
} WfControl;

typedef struct {
    WfControl hover;
    WfControl pressed;
    WfControl focused;
} WfInteraction;

typedef struct {
    float r, g, b, a;
} WfColor;

typedef struct {
    int dark;
    int high_contrast;
    WfColor ink;
    WfColor muted;
    WfColor faint;
    WfColor accent;
    WfColor accent_ink;
    WfColor accent_soft;
    WfColor warm;
    WfColor warm_soft;
    WfColor card;
    WfColor card_border;
    WfColor card_strong;
    WfColor glass_strong;
    WfColor hairline;
    WfColor orb_a;
    WfColor orb_b;
    WfColor orb_fg;
    WfColor dot_ring;
    WfColor track;
    WfColor bg;
    WfColor shadow;
    WfColor backdrop;
} WfTheme;

typedef struct WfSurface WfSurface;

int wf_render_init(void);
void wf_render_shutdown(void);

/* Text weights: 0 normal, 1 medium, 2 semibold, 3 bold. */
float wf_measure_text(const char *utf8, float size, int weight);
float wf_paragraph_height(const char *utf8, float size, int weight, float width);

WfSurface *wf_surface_create(int pixel_w, int pixel_h, float dpi);
void wf_surface_destroy(WfSurface *s);
int wf_surface_render_popover(WfSurface *s, const WfModel *m, const WfLayout *l,
                              const WfTheme *t, const WfInteraction *in,
                              int with_backdrop);
int wf_surface_render_icon(WfSurface *s, int signal_bars, int tone, const WfTheme *t,
                           const WfColor *background);
const uint32_t *wf_surface_pixels(const WfSurface *s, int *w, int *h);
int wf_surface_save_png(const WfSurface *s, const char *path_utf8);

#endif
