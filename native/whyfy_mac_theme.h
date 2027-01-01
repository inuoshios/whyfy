// Theme palette for the macOS popover (native/whyfy_ui.m).
//
// Kept in plain C so the drawing code and the contrast regression test in
// tests/macos-contrast/ read exactly the same colours and alphas.
//
// Colours are sRGB components in 0..255 plus an alpha in 0..1, matching the
// NSColor values the popover draws with. Alpha layers composite in sRGB.

#ifndef WHYFY_MAC_THEME_H
#define WHYFY_MAC_THEME_H

typedef struct {
    double r;
    double g;
    double b;
    double a;
} WFColorSpec;

typedef struct {
    int dark;
    int reduce_transparency;
    int increase_contrast;
} WFThemeOpts;

// A small, bounded hint of the behind-window material stays visible through
// the base layer while the contrast numbers allow it. Reduce Transparency and
// Increase Contrast make the base fully opaque.
#define WF_PANEL_BASE_ALPHA 0.98

static inline WFColorSpec wf_rgba(double r, double g, double b, double a) {
    WFColorSpec c;
    c.r = r;
    c.g = g;
    c.b = b;
    c.a = a;
    return c;
}

static inline WFColorSpec wf_white(double a) {
    return wf_rgba(255.0, 255.0, 255.0, a);
}

static inline WFColorSpec wf_ink(int d) {
    return d ? wf_rgba(238, 247, 245, 1) : wf_rgba(17, 34, 32, 1);
}

static inline WFColorSpec wf_muted(int d) {
    return d ? wf_rgba(193, 205, 202, 1) : wf_rgba(82, 97, 94, 1);
}

static inline WFColorSpec wf_faint(int d) {
    return d ? wf_rgba(184, 195, 193, 1) : wf_rgba(89, 105, 103, 1);
}

static inline WFColorSpec wf_accent(int d) {
    return d ? wf_rgba(100, 210, 192, 1) : wf_rgba(23, 109, 98, 1);
}

static inline WFColorSpec wf_accent_ink(int d) {
    return d ? wf_rgba(8, 33, 30, 1) : wf_rgba(255, 255, 255, 1);
}

static inline WFColorSpec wf_accent_soft(int d) {
    return d ? wf_rgba(100, 210, 192, 0.14) : wf_rgba(31, 147, 132, 0.13);
}

static inline WFColorSpec wf_warm(int d) {
    return d ? wf_rgba(233, 171, 102, 1) : wf_rgba(138, 84, 35, 1);
}

static inline WFColorSpec wf_warm_soft(int d) {
    return d ? wf_rgba(232, 166, 94, 0.14) : wf_rgba(201, 123, 51, 0.14);
}

static inline WFColorSpec wf_card(int d) {
    return d ? wf_white(0.065) : wf_white(0.52);
}

static inline WFColorSpec wf_card_strong(int d) {
    return d ? wf_white(0.105) : wf_white(0.70);
}

static inline WFColorSpec wf_glass_strong(int d) {
    return d ? wf_rgba(36, 51, 53, 0.72) : wf_white(0.80);
}

// Increase Contrast strengthens borders and hairlines instead of changing the
// already contrast-checked text and icon colours.
static inline WFColorSpec wf_card_border(int d, int increase_contrast) {
    if (increase_contrast) {
        return d ? wf_white(0.42) : wf_rgba(17, 34, 32, 0.58);
    }
    return d ? wf_white(0.11) : wf_white(0.84);
}

static inline WFColorSpec wf_hairline(int d, int increase_contrast) {
    if (increase_contrast) {
        return d ? wf_white(0.30) : wf_rgba(18, 40, 38, 0.34);
    }
    return d ? wf_white(0.08) : wf_rgba(18, 40, 38, 0.08);
}

static inline WFColorSpec wf_orb_a(int d) {
    return d ? wf_rgba(58, 125, 117, 1) : wf_rgba(42, 87, 83, 1);
}

static inline WFColorSpec wf_orb_b(int d) {
    return d ? wf_rgba(23, 54, 51, 1) : wf_rgba(16, 38, 35, 1);
}

static inline WFColorSpec wf_orb_fg(int d) {
    (void)d;
    return wf_rgba(244, 255, 252, 1);
}

static inline WFColorSpec wf_dot_ring(int d) {
    return d ? wf_rgba(24, 38, 40, 1) : wf_rgba(243, 250, 248, 1);
}

static inline WFColorSpec wf_track(int d) {
    return d ? wf_rgba(134, 147, 144, 1) : wf_rgba(130, 142, 139, 1);
}

static inline WFColorSpec wf_spark_weak(int d) {
    return d ? wf_rgba(240, 171, 99, 1) : wf_rgba(193, 120, 45, 1);
}

static inline WFColorSpec wf_hero_top(int d) {
    return wf_white(d ? 0.105 : 0.74);
}

static inline WFColorSpec wf_hero_bottom(int d) {
    return wf_white(d ? 0.035 : 0.36);
}

static inline WFColorSpec wf_scan_hover(int d) {
    return wf_white(d ? 0.11 : 0.92);
}

static inline WFColorSpec wf_notice_bg(int d) {
    return d ? wf_rgba(240, 250, 248, 0.94) : wf_rgba(17, 34, 32, 0.88);
}

static inline WFColorSpec wf_notice_fg(int d) {
    return d ? wf_rgba(13, 28, 26, 1) : wf_rgba(244, 255, 252, 1);
}

static inline WFColorSpec wf_permission_orb_a(void) {
    return wf_rgba(109, 87, 64, 1);
}

static inline WFColorSpec wf_permission_orb_b(void) {
    return wf_rgba(43, 34, 24, 1);
}

static inline WFColorSpec wf_permission_orb_fg(void) {
    return wf_rgba(255, 230, 196, 1);
}

static inline WFColorSpec wf_permission_button_hover_a(void) {
    return wf_rgba(56, 115, 107, 1);
}

static inline WFColorSpec wf_permission_button_hover_b(void) {
    return wf_rgba(22, 52, 48, 1);
}

static inline WFColorSpec wf_knob(void) {
    return wf_white(1.0);
}

static inline WFColorSpec wf_panel_base(int d) {
    // Solid reference colours for the panel background in each appearance.
    return d ? wf_rgba(30, 41, 43, 1) : wf_rgba(238, 245, 245, 1);
}

static inline WFColorSpec wf_panel_base_for(const WFThemeOpts *opts) {
    WFColorSpec c = wf_panel_base(opts->dark);
    if (opts->reduce_transparency || opts->increase_contrast) {
        c.a = 1.0;
    } else {
        c.a = WF_PANEL_BASE_ALPHA;
    }
    return c;
}

#endif
