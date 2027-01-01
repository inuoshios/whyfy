// macOS popover contrast regression check.
//
// Computes WCAG contrast from the real theme palette in native/whyfy_mac_theme.h
// and the same layer stack native/whyfy_ui.m draws. The behind-window glass is
// not trusted: every surface is evaluated over all black/white glass corners
// (plus mid-grey), so a thinner base or a weaker colour immediately drops a
// case below its target.
//
// Targets: 4.5:1 for text, 3.0:1 for icons and state marks.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "whyfy_mac_theme.h"

typedef struct {
    WFColorSpec fg;
    WFColorSpec bg;
    const char *label;
    double target;
} WFCheck;

static WFColorSpec wf_opaque(double r, double g, double b) {
    return wf_rgba(r, g, b, 1.0);
}

// Source-over onto an opaque surface.
static WFColorSpec wf_over(WFColorSpec top, WFColorSpec bottom) {
    double a = top.a;
    double keep = 1.0 - a;
    return wf_opaque(top.r * a + bottom.r * keep,
                     top.g * a + bottom.g * keep,
                     top.b * a + bottom.b * keep);
}

static double wf_linear(double channel) {
    double c = channel / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double wf_luminance(WFColorSpec c) {
    return 0.2126 * wf_linear(c.r) + 0.7152 * wf_linear(c.g) + 0.0722 * wf_linear(c.b);
}

static double wf_contrast(WFColorSpec a, WFColorSpec b) {
    double la = wf_luminance(a);
    double lb = wf_luminance(b);
    double hi = la > lb ? la : lb;
    double lo = la > lb ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

typedef struct {
    WFColorSpec panel;
    WFColorSpec hero_top;
    WFColorSpec hero_bot;
    WFColorSpec chip_accent;
    WFColorSpec chip_warn;
    WFColorSpec chip_muted;
    WFColorSpec scan_tile;
    WFColorSpec scan_tile_hover;
    WFColorSpec reconnect_tile;
    WFColorSpec reconnect_tile_hover;
    WFColorSpec reconnect_orb;
    WFColorSpec reconnect_orb_hover;
    WFColorSpec auto_card;
    WFColorSpec auto_card_hover;
    WFColorSpec auto_perm_card;
    WFColorSpec auto_perm_card_hover;
    WFColorSpec auto_orb_on;
    WFColorSpec auto_orb_on_hover;
    WFColorSpec auto_orb_off;
    WFColorSpec auto_orb_off_hover;
    WFColorSpec auto_track_off;
    WFColorSpec auto_track_off_hover;
    WFColorSpec login_mini_off;
    WFColorSpec login_mini_off_hover;
    WFColorSpec list;
    WFColorSpec row_plain;
    WFColorSpec row_current;
    WFColorSpec row_best;
    WFColorSpec orb_normal_plain;
    WFColorSpec orb_normal_current;
    WFColorSpec orb_normal_best;
    WFColorSpec badge_other_plain;
    WFColorSpec badge_other_current;
    WFColorSpec badge_other_best;
    WFColorSpec badge_best;
    WFColorSpec perm_card;
    WFColorSpec login_pill;
    WFColorSpec login_pill_hover;
    WFColorSpec login_orb;
    WFColorSpec login_orb_hover;
    WFColorSpec logs_btn;
    WFColorSpec logs_btn_hover;
    WFColorSpec quit_pill;
    WFColorSpec quit_pill_hover;
    WFColorSpec notice;
} WFSurfaces;

static WFSurfaces wf_build_surfaces(int dark, WFColorSpec base) {
    WFSurfaces s;
    memset(&s, 0, sizeof(s));
    WFColorSpec card = wf_over(wf_card(dark), base);
    WFColorSpec strong = wf_over(wf_card_strong(dark), base);
    s.panel = base;
    s.hero_top = wf_over(wf_hero_top(dark), base);
    s.hero_bot = wf_over(wf_hero_bottom(dark), base);
    s.chip_accent = wf_over(wf_accent_soft(dark), base);
    s.chip_warn = wf_over(wf_warm_soft(dark), base);
    s.chip_muted = card;
    s.scan_tile = wf_over(wf_glass_strong(dark), base);
    s.scan_tile_hover = wf_over(wf_scan_hover(dark), base);
    s.reconnect_tile = card;
    s.reconnect_tile_hover = strong;
    s.reconnect_orb = wf_over(wf_card_strong(dark), card);
    s.reconnect_orb_hover = wf_over(wf_card_strong(dark), strong);
    s.auto_card = card;
    s.auto_card_hover = strong;
    s.auto_perm_card = card;
    s.auto_perm_card_hover = strong;
    s.auto_orb_on = wf_over(wf_accent_soft(dark), card);
    s.auto_orb_on_hover = wf_over(wf_accent_soft(dark), strong);
    s.auto_orb_off = wf_over(wf_card(dark), card);
    s.auto_orb_off_hover = wf_over(wf_card(dark), strong);
    s.auto_track_off = wf_over(wf_track(dark), card);
    s.auto_track_off_hover = wf_over(wf_track(dark), strong);
    s.login_mini_off = wf_over(wf_track(dark), card);
    s.login_mini_off_hover = wf_over(wf_track(dark), strong);
    s.list = card;
    s.row_plain = card;
    s.row_current = wf_over(wf_card_strong(dark), card);
    s.row_best = wf_over(wf_accent_soft(dark), card);
    s.orb_normal_plain = wf_over(wf_card_strong(dark), s.row_plain);
    s.orb_normal_current = wf_over(wf_card_strong(dark), s.row_current);
    s.orb_normal_best = wf_over(wf_card_strong(dark), s.row_best);
    s.badge_other_plain = wf_over(wf_card_strong(dark), s.row_plain);
    s.badge_other_current = wf_over(wf_card_strong(dark), s.row_current);
    s.badge_other_best = wf_over(wf_card_strong(dark), s.row_best);
    s.badge_best = wf_accent(dark);
    s.perm_card = card;
    s.login_pill = card;
    s.login_pill_hover = strong;
    s.login_orb = wf_over(wf_card_strong(dark), card);
    s.login_orb_hover = wf_over(wf_card_strong(dark), strong);
    s.logs_btn = card;
    s.logs_btn_hover = strong;
    s.quit_pill = card;
    s.quit_pill_hover = strong;
    s.notice = wf_over(wf_notice_bg(dark), base);
    return s;
}

typedef struct {
    WFCheck items[160];
    int count;
    int failures;
    double min_text;
    double min_mark;
    const char *theme_name;
    const char *mode_name;
    int glass_r;
    int glass_g;
    int glass_b;
} WFRun;

static void wf_expect(WFRun *run, const char *label, double target, WFColorSpec fg, WFColorSpec bg) {
    double ratio = wf_contrast(fg, bg);
    if (target >= 4.5) {
        if (ratio < run->min_text) {
            run->min_text = ratio;
        }
    } else if (ratio < run->min_mark) {
        run->min_mark = ratio;
    }
    if (ratio + 1e-9 < target) {
        run->failures++;
        printf("FAIL [%s/%s glass=%d,%d,%d] %s: %.2f:1 < %.1f:1 (fg #%02X%02X%02X on #%02X%02X%02X)\n",
               run->theme_name, run->mode_name, run->glass_r, run->glass_g, run->glass_b,
               label, ratio, target,
               (int)lround(fg.r), (int)lround(fg.g), (int)lround(fg.b),
               (int)lround(bg.r), (int)lround(bg.g), (int)lround(bg.b));
    }
    if (run->count < (int)(sizeof(run->items) / sizeof(run->items[0]))) {
        WFCheck *c = &run->items[run->count++];
        c->fg = fg;
        c->bg = bg;
        c->label = label;
        c->target = target;
    }
}

static void wf_check_surfaces(WFRun *run, int dark, int reduce_transparency, int increase_contrast) {
    WFThemeOpts opts;
    opts.dark = dark;
    opts.reduce_transparency = reduce_transparency;
    opts.increase_contrast = increase_contrast;
    WFColorSpec base_spec = wf_panel_base_for(&opts);
    WFColorSpec base = wf_over(base_spec, wf_opaque(run->glass_r, run->glass_g, run->glass_b));
    WFSurfaces s = wf_build_surfaces(dark, base);

    WFColorSpec ink = wf_ink(dark);
    WFColorSpec muted = wf_muted(dark);
    WFColorSpec faint = wf_faint(dark);
    WFColorSpec accent = wf_accent(dark);
    WFColorSpec accent_ink = wf_accent_ink(dark);
    WFColorSpec warm = wf_warm(dark);
    WFColorSpec orb_a = wf_orb_a(dark);
    WFColorSpec orb_b = wf_orb_b(dark);
    WFColorSpec orb_fg = wf_orb_fg(dark);
    WFColorSpec dot_ring = wf_dot_ring(dark);
    WFColorSpec spark_weak = wf_spark_weak(dark);
    WFColorSpec knob = wf_knob();

    // Topline and chips.
    wf_expect(run, "Whyfy title / panel", 4.5, ink, s.panel);
    wf_expect(run, "Top orb infinity icon / orbA", 3.0, orb_fg, orb_a);
    wf_expect(run, "Top orb infinity icon / orbB", 3.0, orb_fg, orb_b);
    wf_expect(run, "Top chip accent text / accent soft", 4.5, accent, s.chip_accent);
    wf_expect(run, "Top chip accent dot / accent soft", 3.0, accent, s.chip_accent);
    wf_expect(run, "Top chip warn text / warm soft", 4.5, warm, s.chip_warn);
    wf_expect(run, "Top chip warn dot / warm soft", 3.0, warm, s.chip_warn);
    wf_expect(run, "Top chip muted text / card", 4.5, muted, s.chip_muted);
    wf_expect(run, "Top chip muted dot / card", 3.0, muted, s.chip_muted);

    // Hero card.
    wf_expect(run, "CURRENT NETWORK eyebrow / hero top", 4.5, faint, s.hero_top);
    wf_expect(run, "CURRENT NETWORK eyebrow / hero bottom", 4.5, faint, s.hero_bot);
    wf_expect(run, "SSID / hero top", 4.5, ink, s.hero_top);
    wf_expect(run, "SSID / hero bottom", 4.5, ink, s.hero_bot);
    wf_expect(run, "Security meta / hero top", 4.5, muted, s.hero_top);
    wf_expect(run, "Security meta / hero bottom", 4.5, muted, s.hero_bot);
    wf_expect(run, "RSSI / hero top", 4.5, ink, s.hero_top);
    wf_expect(run, "RSSI / hero bottom", 4.5, ink, s.hero_bot);
    wf_expect(run, "dBm unit / hero top", 4.5, muted, s.hero_top);
    wf_expect(run, "dBm unit / hero bottom", 4.5, muted, s.hero_bot);
    wf_expect(run, "Good sparkline / hero top", 3.0, accent, s.hero_top);
    wf_expect(run, "Good sparkline / hero bottom", 3.0, accent, s.hero_bot);
    wf_expect(run, "Weak sparkline / hero top", 3.0, spark_weak, s.hero_top);
    wf_expect(run, "Weak sparkline / hero bottom", 3.0, spark_weak, s.hero_bot);
    wf_expect(run, "Wi-Fi orb icon / orbA", 3.0, orb_fg, orb_a);
    wf_expect(run, "Wi-Fi orb icon / orbB", 3.0, orb_fg, orb_b);
    wf_expect(run, "Mood dot good / ring", 3.0, accent, dot_ring);
    wf_expect(run, "Mood dot weak / ring", 3.0, spark_weak, dot_ring);

    // Scan and reconnect tiles.
    wf_expect(run, "Scan now title / scan tile", 4.5, ink, s.scan_tile);
    wf_expect(run, "Scan now title / scan tile hover", 4.5, ink, s.scan_tile_hover);
    wf_expect(run, "Refresh nearby caption / scan tile", 4.5, muted, s.scan_tile);
    wf_expect(run, "Refresh nearby caption / scan tile hover", 4.5, muted, s.scan_tile_hover);
    wf_expect(run, "Scan orb icon / orbA", 3.0, orb_fg, orb_a);
    wf_expect(run, "Reconnect title / reconnect tile", 4.5, ink, s.reconnect_tile);
    wf_expect(run, "Reconnect title / reconnect tile hover", 4.5, ink, s.reconnect_tile_hover);
    wf_expect(run, "Join strongest caption / reconnect tile", 4.5, muted, s.reconnect_tile);
    wf_expect(run, "Join strongest caption / reconnect tile hover", 4.5, muted, s.reconnect_tile_hover);
    wf_expect(run, "Reconnect icon / reconnect orb", 3.0, accent, s.reconnect_orb);
    wf_expect(run, "Reconnect icon / reconnect orb hover", 3.0, accent, s.reconnect_orb_hover);

    // Auto switch cards and toggles.
    wf_expect(run, "Auto switch title / auto card", 4.5, ink, s.auto_card);
    wf_expect(run, "Auto switch title / auto card hover", 4.5, ink, s.auto_card_hover);
    wf_expect(run, "Auto switch caption / auto card", 4.5, muted, s.auto_card);
    wf_expect(run, "Auto switch caption / auto card hover", 4.5, muted, s.auto_card_hover);
    wf_expect(run, "Auto switch title / permission auto card", 4.5, ink, s.auto_perm_card);
    wf_expect(run, "Auto switch title / permission auto hover", 4.5, ink, s.auto_perm_card_hover);
    wf_expect(run, "Auto switch caption / permission auto card", 4.5, muted, s.auto_perm_card);
    wf_expect(run, "Auto switch caption / permission auto hover", 4.5, muted, s.auto_perm_card_hover);
    wf_expect(run, "Auto on icon / auto orb on", 3.0, accent, s.auto_orb_on);
    wf_expect(run, "Auto on icon / auto orb on hover", 3.0, accent, s.auto_orb_on_hover);
    wf_expect(run, "Auto off icon / auto orb off", 3.0, muted, s.auto_orb_off);
    wf_expect(run, "Auto off icon / auto orb off hover", 3.0, muted, s.auto_orb_off_hover);
    wf_expect(run, "Auto off track vs card", 3.0, s.auto_track_off, s.auto_card);
    wf_expect(run, "Auto off track vs card hover", 3.0, s.auto_track_off_hover, s.auto_card_hover);
    wf_expect(run, "Auto knob vs off track", 3.0, knob, s.auto_track_off);
    wf_expect(run, "Auto knob vs off track hover", 3.0, knob, s.auto_track_off_hover);
    wf_expect(run, "Auto on track vs card", 3.0, accent, s.auto_card);
    wf_expect(run, "Auto on track vs card hover", 3.0, accent, s.auto_card_hover);
    wf_expect(run, "Auto on track vs permission card", 3.0, accent, s.auto_perm_card);
    wf_expect(run, "Auto on track vs permission card hover", 3.0, accent, s.auto_perm_card_hover);

    // Saved nearby section and list.
    wf_expect(run, "SAVED NEARBY eyebrow / panel", 4.5, faint, s.panel);
    wf_expect(run, "Nearby chip text / card", 4.5, muted, s.chip_muted);
    wf_expect(run, "Empty list text / list card", 4.5, muted, s.list);
    wf_expect(run, "Row SSID / saved row", 4.5, ink, s.row_plain);
    wf_expect(run, "Row SSID / selected current row", 4.5, ink, s.row_current);
    wf_expect(run, "Row SSID / selected best row", 4.5, ink, s.row_best);
    wf_expect(run, "Row RSSI / saved row", 4.5, ink, s.row_plain);
    wf_expect(run, "Row RSSI / selected current row", 4.5, ink, s.row_current);
    wf_expect(run, "Row RSSI / selected best row", 4.5, ink, s.row_best);
    wf_expect(run, "Row dBm unit / saved row", 4.5, faint, s.row_plain);
    wf_expect(run, "Row dBm unit / selected current row", 4.5, faint, s.row_current);
    wf_expect(run, "Row dBm unit / selected best row", 4.5, faint, s.row_best);
    wf_expect(run, "Row caption / saved row", 4.5, muted, s.row_plain);
    wf_expect(run, "Row caption / selected current row", 4.5, muted, s.row_current);
    wf_expect(run, "Row caption / selected best row", 4.5, muted, s.row_best);
    wf_expect(run, "Signal bars normal / saved row", 3.0, muted, s.orb_normal_plain);
    wf_expect(run, "Signal bars normal / selected current row", 3.0, muted, s.orb_normal_current);
    wf_expect(run, "Signal bars normal / selected best row", 3.0, muted, s.orb_normal_best);
    wf_expect(run, "Signal bars weak / saved row", 3.0, warm, s.orb_normal_plain);
    wf_expect(run, "Signal bars weak / selected current row", 3.0, warm, s.orb_normal_current);
    wf_expect(run, "Signal bars weak / selected best row", 3.0, warm, s.orb_normal_best);
    wf_expect(run, "Best badge text / accent pill", 4.5, accent_ink, s.badge_best);
    wf_expect(run, "Best badge pill vs best row", 3.0, accent, s.row_best);
    wf_expect(run, "Connected badge text / plain row pill", 4.5, ink, s.badge_other_plain);
    wf_expect(run, "Connected badge text / current row pill", 4.5, ink, s.badge_other_current);
    wf_expect(run, "Connected badge text / best row pill", 4.5, ink, s.badge_other_best);

    // Permission card.
    wf_expect(run, "PERMISSION NEEDED eyebrow / card", 4.5, warm, s.perm_card);
    wf_expect(run, "Permission title / card", 4.5, ink, s.perm_card);
    wf_expect(run, "Permission body / card", 4.5, muted, s.perm_card);
    wf_expect(run, "Permission orb icon / orb light", 3.0, wf_permission_orb_fg(), wf_permission_orb_a());
    wf_expect(run, "Permission orb icon / orb dark", 3.0, wf_permission_orb_fg(), wf_permission_orb_b());
    wf_expect(run, "Permission button text / orbA", 4.5, orb_fg, orb_a);
    wf_expect(run, "Permission button text / orbB", 4.5, orb_fg, orb_b);
    wf_expect(run, "Permission button text / hover A", 4.5, orb_fg, wf_permission_button_hover_a());
    wf_expect(run, "Permission button text / hover B", 4.5, orb_fg, wf_permission_button_hover_b());

    // Notice pill.
    wf_expect(run, "Notice text / notice pill", 4.5, wf_notice_fg(dark), s.notice);

    // Footer.
    wf_expect(run, "Login pill text / pill", 4.5, ink, s.login_pill);
    wf_expect(run, "Login pill text / pill hover", 4.5, ink, s.login_pill_hover);
    wf_expect(run, "Quit pill text / pill", 4.5, ink, s.quit_pill);
    wf_expect(run, "Quit pill text / pill hover", 4.5, ink, s.quit_pill_hover);
    wf_expect(run, "Login power icon / login orb", 3.0, accent, s.login_orb);
    wf_expect(run, "Login power icon / login orb hover", 3.0, accent, s.login_orb_hover);
    wf_expect(run, "Logs icon / logs button", 3.0, ink, s.logs_btn);
    wf_expect(run, "Logs icon / logs button hover", 3.0, ink, s.logs_btn_hover);
    wf_expect(run, "Login off track vs pill", 3.0, s.login_mini_off, s.login_pill);
    wf_expect(run, "Login off track vs pill hover", 3.0, s.login_mini_off_hover, s.login_pill_hover);
    wf_expect(run, "Login knob vs off track", 3.0, knob, s.login_mini_off);
    wf_expect(run, "Login knob vs off track hover", 3.0, knob, s.login_mini_off_hover);
    wf_expect(run, "Login on track vs pill", 3.0, accent, s.login_pill);
    wf_expect(run, "Login on track vs pill hover", 3.0, accent, s.login_pill_hover);
}

static int wf_run(int dark, int reduce_transparency, int increase_contrast) {
    WFThemeOpts opts;
    opts.dark = dark;
    opts.reduce_transparency = reduce_transparency;
    opts.increase_contrast = increase_contrast;
    WFColorSpec base_spec = wf_panel_base_for(&opts);
    int failed = 0;
    if ((reduce_transparency || increase_contrast) && fabs(base_spec.a - 1.0) > 1e-9) {
        printf("FAIL [%s/%s] base alpha must be 1.0 with Reduce Transparency or Increase Contrast\n",
               dark ? "dark" : "light",
               reduce_transparency ? "reduce-transparency" : (increase_contrast ? "increase-contrast" : "normal"));
        failed++;
    }
    static const int corners[9][3] = {
        {0, 0, 0}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255},
        {255, 255, 0}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
        {128, 128, 128}
    };
    int count = 0;
    int failures = 0;
    double min_text = 100.0;
    double min_mark = 100.0;
    for (int i = 0; i < 9; i++) {
        WFRun run;
        memset(&run, 0, sizeof(run));
        run.min_text = 100.0;
        run.min_mark = 100.0;
        run.theme_name = dark ? "dark" : "light";
        run.mode_name = reduce_transparency ? "reduce-transparency"
                      : (increase_contrast ? "increase-contrast" : "normal");
        run.glass_r = corners[i][0];
        run.glass_g = corners[i][1];
        run.glass_b = corners[i][2];
        wf_check_surfaces(&run, dark, reduce_transparency, increase_contrast);
        const char *mode = reduce_transparency ? "reduce-transparency"
                         : (increase_contrast ? "increase-contrast" : "normal");
        if (i == 0) {
            printf("%-5s %-20s checks=%d\n", dark ? "dark" : "light", mode, run.count);
        }
        count += run.count;
        failures += run.failures;
        if (run.min_text < min_text) min_text = run.min_text;
        if (run.min_mark < min_mark) min_mark = run.min_mark;
    }
    if (failures == 0) {
        printf("PASS  %-8s %-20s %d checks over 9 backdrops: min text %.2f:1, min icon/state %.2f:1\n",
               dark ? "dark" : "light",
               reduce_transparency ? "reduce-transparency"
               : (increase_contrast ? "increase-contrast" : "normal"),
               count, min_text, min_mark);
    } else {
        printf("FAIL  %-8s %-20s %d failed checks over 9 backdrops (min text %.2f:1, min icon/state %.2f:1)\n",
               dark ? "dark" : "light",
               reduce_transparency ? "reduce-transparency"
               : (increase_contrast ? "increase-contrast" : "normal"),
               failures, min_text, min_mark);
    }
    return failures + failed;
}

int main(void) {
    int failed = 0;
    for (int dark = 0; dark <= 1; dark++) {
        failed += wf_run(dark, 0, 0);
        failed += wf_run(dark, 1, 0);
        failed += wf_run(dark, 0, 1);
    }
    if (failed != 0) {
        printf("FAIL macos-contrast: %d failing checks\n", failed);
        return 1;
    }
    printf("PASS macos-contrast\n");
    return 0;
}
