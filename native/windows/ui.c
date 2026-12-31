/* Windows notification-area icon and popover for the wf_* contract in
 * native/whyfy.h. Win32 owns the tray icon, the layered borderless popup,
 * input, per-monitor DPI, theme/high-contrast and accessibility; drawing is
 * delegated to ui_render.c (Direct2D/DirectWrite). */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "../whyfy.h"
#include "ui_d2d.h"
#include "ui_json.h"
#include "ui_render.h"

#include <shellapi.h>
#include <shellscalingapi.h>
#include <oleacc.h>
#include <oleauto.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef WF_UI_TEST
#include "ui_debug.h"
#endif

#ifndef NIN_SELECT
#define NIN_SELECT (WM_USER + 0)
#endif
#ifndef NINF_KEY
#define NINF_KEY 0x1
#endif
#ifndef NIN_KEYSELECT
#define NIN_KEYSELECT (NIN_SELECT | NINF_KEY)
#endif

#define WF_TRAY_UID 1u
#define WM_TRAY_CALLBACK (WM_APP + 1)
#define WF_DEFAULT_TIP L"Whyfy \x2014 \x221E"

/* Tray and popover state. */
static HINSTANCE g_hinst;
static HWND g_hwnd;
static int g_ui_ready;
static int g_visible;
static int g_com_initialized;
static int g_cleaned;
static uint32_t g_clicks;
static WfModel g_model;
static WfLayout g_layout;
static int g_layout_valid;
static WfInteraction g_inter;
static WfTheme g_theme;
static float g_layout_max_body_h = 100000.0f;
static RECT g_force_work;
static int g_force_work_valid;
static UINT g_dpi = 96;
static int g_dark;
static int g_hc;
static int g_force_dark = -1;
static int g_force_hc = -1;
static UINT g_force_dpi;
static WfSurface *g_surface;
static int g_surface_w, g_surface_h;
static UINT g_surface_dpi;
static HDC g_dibdc;
static HBITMAP g_dib;
static HGDIOBJ g_dib_old;
static void *g_dib_bits;
static int g_dib_w, g_dib_h;
static int g_win_x, g_win_y, g_win_w, g_win_h;
static int g_mouse_tracking;
static int g_mouse_down;
static int g_pump_wake;
static int g_opening;
static int g_in_present;
static int g_hidden_by_focus;
static ULONGLONG g_hidden_focus_tick;
static UINT g_taskbar_created_msg;

static NOTIFYICONDATAW g_nid;
static int g_tray_added;
static int g_tray_add_calls;
static int g_tray_remove_calls;
static int g_tray_taskbar_readds;
static DWORD g_tray_last_error;
static HICON g_tray_icon;
static int g_tray_bars;
static int g_tray_tone;
static int g_tray_icon_px;
static int g_tray_icon_dark;
static int g_tray_icon_hc;
static wchar_t g_tray_tip[128];
static int g_class_registered;
static int g_cleanup_destroying;

static const wchar_t *WF_CLASS_NAME = L"WhyfyPopoverWindow";

static int wf_present_popover_internal(int reposition);
static void wf_tray_remove_internal(void);
static int wf_create_popover_window(void);
static int wf_tray_icon_rect(RECT *out);
static UINT wf_dpi_for_monitor(HMONITOR mon);

/* ---- Console attach for CLI modes ------------------------------------ */

/* Whyfy is linked as a Windows GUI-subsystem executable so double-clicking
 * it never opens a console window. CLI invocations started from a terminal
 * attach to that terminal in this startup constructor and fill any missing
 * standard handles with CONOUT$/CONIN$, so --help/--version/--status/--scan
 * still print there; redirected pipes and files are left untouched. */
static int wf_cmdline_is_cli(void) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 0;
    int cli = 0;
    if (argc > 1) {
        const wchar_t *a = argv[1];
        if (!(wcscmp(a, L"--menu") == 0)) cli = 1;
    }
    LocalFree(argv);
    return cli;
}

static void wf_fill_std_handle(DWORD which, const wchar_t *device, DWORD access) {
    HANDLE h = GetStdHandle(which);
    if (h != NULL && h != INVALID_HANDLE_VALUE) return;
    HANDLE n = CreateFileW(device, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (n != INVALID_HANDLE_VALUE) SetStdHandle(which, n);
}

__attribute__((constructor)) static void wf_console_attach_ctor(void) {
    if (!wf_cmdline_is_cli()) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    wf_fill_std_handle(STD_OUTPUT_HANDLE, L"CONOUT$", GENERIC_READ | GENERIC_WRITE);
    wf_fill_std_handle(STD_ERROR_HANDLE, L"CONOUT$", GENERIC_READ | GENERIC_WRITE);
    wf_fill_std_handle(STD_INPUT_HANDLE, L"CONIN$", GENERIC_READ | GENERIC_WRITE);
}

/* ---- Theme ----------------------------------------------------------- */

static WfColor wf_color(int r, int g, int b, float a) {
    WfColor c = {(float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, a};
    return c;
}

static WfColor wf_syscolor(int index) {
    COLORREF v = GetSysColor(index);
    return wf_color(GetRValue(v), GetGValue(v), GetBValue(v), 1.0f);
}

static int wf_system_is_dark(void) {
    DWORD val = 1, size = sizeof(val);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &val, &size) != ERROR_SUCCESS) {
        return 0;
    }
    return val == 0 ? 1 : 0;
}

static int wf_system_is_hc(void) {
    HIGHCONTRASTW hc;
    memset(&hc, 0, sizeof(hc));
    hc.cbSize = sizeof(hc);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) return 0;
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0 ? 1 : 0;
}

static void wf_build_theme(int dark, int hc, WfTheme *t) {
    memset(t, 0, sizeof(*t));
    t->dark = dark;
    t->high_contrast = hc;
    if (hc) {
        t->bg = wf_syscolor(COLOR_WINDOW);
        t->ink = wf_syscolor(COLOR_WINDOWTEXT);
        t->muted = wf_syscolor(COLOR_GRAYTEXT);
        t->faint = t->muted;
        t->accent = wf_syscolor(COLOR_HIGHLIGHT);
        t->accent_ink = wf_syscolor(COLOR_HIGHLIGHTTEXT);
        t->accent_soft = t->bg;
        t->warm = wf_syscolor(COLOR_HOTLIGHT);
        t->warm_soft = t->bg;
        t->card = t->bg;
        t->card_border = t->ink;
        t->card_strong = t->bg;
        t->glass_strong = t->bg;
        t->hairline = t->ink;
        t->orb_a = t->accent;
        t->orb_b = t->accent;
        t->orb_fg = t->accent_ink;
        t->dot_ring = t->bg;
        t->track = t->muted;
        t->shadow = wf_color(0, 0, 0, 0.0f);
    } else if (dark) {
        t->bg = wf_color(26, 37, 39, 1.0f);
        t->ink = wf_color(238, 247, 245, 1.0f);
        t->muted = wf_color(151, 170, 166, 1.0f);
        t->faint = wf_color(113, 132, 129, 1.0f);
        t->accent = wf_color(100, 210, 192, 1.0f);
        t->accent_ink = wf_color(8, 33, 30, 1.0f);
        t->accent_soft = wf_color(100, 210, 192, 0.14f);
        t->warm = wf_color(232, 166, 94, 1.0f);
        t->warm_soft = wf_color(232, 166, 94, 0.14f);
        t->card = wf_color(255, 255, 255, 0.065f);
        t->card_border = wf_color(255, 255, 255, 0.11f);
        t->card_strong = wf_color(255, 255, 255, 0.105f);
        t->glass_strong = wf_color(36, 51, 53, 0.72f);
        t->hairline = wf_color(255, 255, 255, 0.08f);
        t->orb_a = wf_color(63, 137, 128, 1.0f);
        t->orb_b = wf_color(23, 54, 51, 1.0f);
        t->orb_fg = wf_color(244, 255, 252, 1.0f);
        t->dot_ring = wf_color(24, 38, 40, 1.0f);
        t->track = wf_color(127, 140, 137, 0.38f);
        t->shadow = wf_color(0, 0, 0, 0.028f);
    } else {
        t->bg = wf_color(238, 246, 244, 1.0f);
        t->ink = wf_color(17, 34, 32, 1.0f);
        t->muted = wf_color(100, 119, 115, 1.0f);
        t->faint = wf_color(143, 160, 157, 1.0f);
        t->accent = wf_color(31, 147, 132, 1.0f);
        t->accent_ink = wf_color(255, 255, 255, 1.0f);
        t->accent_soft = wf_color(31, 147, 132, 0.13f);
        t->warm = wf_color(201, 123, 51, 1.0f);
        t->warm_soft = wf_color(201, 123, 51, 0.14f);
        t->card = wf_color(255, 255, 255, 0.52f);
        t->card_border = wf_color(255, 255, 255, 0.84f);
        t->card_strong = wf_color(255, 255, 255, 0.70f);
        t->glass_strong = wf_color(255, 255, 255, 0.80f);
        t->hairline = wf_color(18, 40, 38, 0.08f);
        t->orb_a = wf_color(42, 87, 83, 1.0f);
        t->orb_b = wf_color(16, 38, 35, 1.0f);
        t->orb_fg = wf_color(244, 255, 252, 1.0f);
        t->dot_ring = wf_color(243, 250, 248, 1.0f);
        t->track = wf_color(127, 140, 137, 0.32f);
        t->shadow = wf_color(0, 0, 0, 0.012f);
    }
    t->backdrop = dark ? wf_color(0, 0, 0, 1.0f) : wf_color(255, 255, 255, 1.0f);
}

static void wf_refresh_theme(void) {
    g_dark = g_force_dark >= 0 ? g_force_dark : wf_system_is_dark();
    g_hc = g_force_hc >= 0 ? g_force_hc : wf_system_is_hc();
    wf_build_theme(g_dark, g_hc, &g_theme);
}

/* ---- Layout ---------------------------------------------------------- */

static void wf_layout_model(const WfModel *m, WfLayout *l, float max_body_h) {
    memset(l, 0, sizeof(*l));
    if (!(max_body_h > 0.0f)) max_body_h = 1000000.0f;
    const float pad = WF_SHADOW_PAD;
    float y = pad + 15.0f;
    l->body_w = WF_DESIGN_W;
    l->topline.x = pad + 16.0f;
    l->topline.y = y;
    l->topline.w = WF_DESIGN_W - 32.0f;
    l->topline.h = 22.0f;
    y += 22.0f + 11.0f;
    if (m->mode_live) {
        l->hero.x = pad + 16.0f;
        l->hero.y = y;
        l->hero.w = WF_DESIGN_W - 32.0f;
        l->hero.h = 73.0f;
        y += 73.0f + 11.0f;
        l->scan.x = pad + 16.0f;
        l->scan.y = y;
        l->scan.w = 157.0f;
        l->scan.h = 60.0f;
        l->reconnect.x = pad + 16.0f + 167.0f;
        l->reconnect.y = y;
        l->reconnect.w = 157.0f;
        l->reconnect.h = 60.0f;
        y += 60.0f + 10.0f;
        l->auto_card.x = pad + 16.0f;
        l->auto_card.y = y;
        l->auto_card.w = WF_DESIGN_W - 32.0f;
        l->auto_card.h = 54.0f;
        y += 54.0f + 12.0f;
        l->section.x = pad + 16.0f;
        l->section.y = y;
        l->section.w = WF_DESIGN_W - 32.0f;
        l->section.h = 18.0f;
        y += 18.0f + 6.0f;
        /* Fixed chrome after the list (gap, notice, footer). */
        float tail = 12.0f + (m->notice.len > 0 ? 38.0f : 0.0f) + 48.0f;
        float avail_list = max_body_h - (y - pad) - tail;
        size_t n_rows = m->row_count;
        size_t visible = 0;
        int show = 0;
        float listH = 0.0f;
        if (n_rows == 0) {
            if (avail_list >= 56.0f) {
                show = 1;
                listH = 56.0f;
            }
        } else if (avail_list >= 50.0f) {
            long max_n = (long)((avail_list - 6.0f) / 44.0f);
            if (max_n >= 1) {
                visible = (size_t)max_n;
                if (visible > n_rows) visible = n_rows;
                show = 1;
                listH = 6.0f + 44.0f * (float)visible;
            }
        }
        l->show_list = show;
        l->visible_rows = visible;
        if (show) {
            l->list.x = pad + 16.0f;
            l->list.y = y;
            l->list.w = WF_DESIGN_W - 32.0f;
            l->list.h = listH;
        } else if (n_rows > 0 && n_rows > visible) {
            /* No row fits, but rows are in range: keep the section header so
             * the chip can say how many are shown. */
            l->section.h = 18.0f;
        } else {
            l->section.h = 0.0f;
        }
        y += listH + 12.0f;
    } else {
        float bodyH = m->permission_body.data
                          ? wf_paragraph_height(m->permission_body.data, 11.5f, 1, 268.0f)
                          : 0.0f;
        if (bodyH < 18.0f) bodyH = 18.0f;
        int hasButton = m->permission_button.len > 0;
        float fixed_h = 301.0f + (hasButton ? 49.0f : 0.0f) + (m->notice.len > 0 ? 38.0f : 0.0f);
        float cap = max_body_h - fixed_h;
        if (cap < 18.0f) cap = 18.0f;
        if (bodyH > cap) bodyH = cap;
        l->perm_body_h = bodyH;
        float cardH = 129.0f + bodyH + (hasButton ? 49.0f : 0.0f);
        l->perm_card.x = pad + 16.0f;
        l->perm_card.y = y;
        l->perm_card.w = WF_DESIGN_W - 32.0f;
        l->perm_card.h = cardH;
        if (hasButton) {
            l->location.x = pad + 16.0f + 16.0f;
            l->location.y = y + cardH - 16.0f - 40.0f;
            l->location.w = 292.0f;
            l->location.h = 40.0f;
        }
        y += cardH + 10.0f;
        l->auto_card.x = pad + 16.0f;
        l->auto_card.y = y;
        l->auto_card.w = WF_DESIGN_W - 32.0f;
        l->auto_card.h = 54.0f;
        y += 54.0f + 12.0f;
    }
    if (m->notice.len > 0) {
        l->notice.x = pad + 16.0f;
        l->notice.y = y;
        l->notice.w = WF_DESIGN_W - 32.0f;
        l->notice.h = 28.0f;
        y += 28.0f + 10.0f;
    }
    l->footer.x = pad + 16.0f;
    l->footer.y = y;
    l->footer.w = WF_DESIGN_W - 32.0f;
    l->footer.h = 34.0f;
    float loginW = 79.0f + wf_measure_text("Start at login", 11.5f, 2);
    l->login.x = pad + 16.0f;
    l->login.y = y;
    l->login.w = ceilf(loginW);
    l->login.h = 34.0f;
    float quitW = wf_measure_text("Quit", 12.0f, 2) + 28.0f;
    l->quit.x = pad + 340.0f - quitW;
    l->quit.y = y;
    l->quit.w = quitW;
    l->quit.h = 34.0f;
    l->logs.x = pad + 340.0f - quitW - 6.0f - 34.0f;
    l->logs.y = y;
    l->logs.w = 34.0f;
    l->logs.h = 34.0f;
    y += 34.0f + 14.0f;
    l->body_h = y - pad;
}

static float wf_body_height_limit(const RECT *work, UINT dpi) {
    float s = (float)dpi / 96.0f;
    if (s <= 0.0f) s = 1.0f;
    float by_work = (float)(work->bottom - work->top) / s - 16.0f; /* 8 DIP gap top/bottom */
    float by_surface = 8192.0f / s - 2.0f * WF_SHADOW_PAD - 1.0f;
    float lim = by_work < by_surface ? by_work : by_surface;
    if (lim < 0.0f) lim = 0.0f;
    return lim;
}

static void wf_current_work_area(RECT *work, UINT *out_dpi) {
    if (g_force_work_valid) {
        *work = g_force_work;
        *out_dpi = g_force_dpi != 0 ? g_force_dpi : 96;
        return;
    }
    RECT icon;
    int has_icon = wf_tray_icon_rect(&icon);
    HMONITOR mon = NULL;
    if (has_icon) {
        mon = MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT pt;
        if (GetCursorPos(&pt)) mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        *work = mi.rcWork;
    } else {
        work->left = 0;
        work->top = 0;
        work->right = GetSystemMetrics(SM_CXSCREEN);
        work->bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    *out_dpi = g_force_dpi != 0 ? g_force_dpi : wf_dpi_for_monitor(mon);
}

/* ---- Controls and hit testing ---------------------------------------- */

static int rect_has_area(WfRect r) {
    return r.w > 0.5f && r.h > 0.5f;
}

static int rect_contains(WfRect r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static WfRect control_rect(const WfControl c) {
    WfRect empty = {0, 0, 0, 0};
    if (!g_layout_valid) return empty;
    switch (c) {
        case WF_CTRL_SCAN: return g_layout.scan;
        case WF_CTRL_RECONNECT: return g_layout.reconnect;
        case WF_CTRL_AUTO: return g_model.mode_live ? g_layout.auto_card : empty;
        case WF_CTRL_LOGIN: return g_layout.login;
        case WF_CTRL_LOGS: return g_layout.logs;
        case WF_CTRL_QUIT: return g_layout.quit;
        case WF_CTRL_LOCATION: return g_model.mode_live ? empty : g_layout.location;
        default: return empty;
    }
}

static int focusable_controls(WfControl out[6]) {
    int n = 0;
    if (g_model.mode_live) {
        out[n++] = WF_CTRL_SCAN;
        out[n++] = WF_CTRL_RECONNECT;
        out[n++] = WF_CTRL_AUTO;
    } else if (g_layout_valid && rect_has_area(g_layout.location)) {
        out[n++] = WF_CTRL_LOCATION;
    }
    out[n++] = WF_CTRL_LOGIN;
    out[n++] = WF_CTRL_LOGS;
    out[n++] = WF_CTRL_QUIT;
    return n;
}

static WfControl control_at_design(float x, float y) {
    if (!g_layout_valid) return WF_CTRL_NONE;
    WfControl order[7];
    int n = 0;
    if (g_model.mode_live) {
        order[n++] = WF_CTRL_SCAN;
        order[n++] = WF_CTRL_RECONNECT;
        order[n++] = WF_CTRL_AUTO;
    } else {
        order[n++] = WF_CTRL_LOCATION;
    }
    order[n++] = WF_CTRL_LOGIN;
    order[n++] = WF_CTRL_LOGS;
    order[n++] = WF_CTRL_QUIT;
    for (int i = 0; i < n; i++) {
        WfRect r = control_rect(order[i]);
        if (rect_has_area(r) && rect_contains(r, x, y)) return order[i];
    }
    return WF_CTRL_NONE;
}

static WfControl control_at_client_px(int px, int py) {
    if (g_dpi == 0) return WF_CTRL_NONE;
    float scale = (float)g_dpi / 96.0f;
    return control_at_design((float)px / scale, (float)py / scale);
}

static void wf_hide_popover(int from_focus_loss);

static void wf_redraw_if_visible(void) {
    if (!g_visible || !g_ui_ready) return;
    wf_present_popover_internal(0);
}

static void wf_activate_control(WfControl c) {
    uint32_t bit = 0;
    int hide = 0;
    switch (c) {
        case WF_CTRL_SCAN: bit = WF_CLICK_SCAN; break;
        case WF_CTRL_RECONNECT: bit = WF_CLICK_RECONNECT; break;
        case WF_CTRL_AUTO: bit = WF_CLICK_AUTO; break;
        case WF_CTRL_LOGIN: bit = WF_CLICK_LOGIN; break;
        case WF_CTRL_LOGS: bit = WF_CLICK_LOGS; hide = 1; break;
        case WF_CTRL_QUIT: bit = WF_CLICK_QUIT; hide = 1; break;
        case WF_CTRL_LOCATION: bit = WF_CLICK_LOCATION_SETTINGS; hide = 1; break;
        default: return;
    }
    g_clicks |= bit;
    if (c == WF_CTRL_QUIT) {
        wf_hide_popover(0);
        /* Remove the notification icon right away on Quit; atexit does it too
         * if the process exits for another reason. */
        wf_tray_remove_internal();
        return;
    }
    if (hide) {
        wf_hide_popover(0);
    } else {
        wf_redraw_if_visible();
    }
}

/* ---- Position and surface -------------------------------------------- */

static void wf_compute_position(const RECT *work, const RECT *icon, int has_icon,
                                UINT dpi, float body_h_dip,
                                int *out_x, int *out_y, int *out_w, int *out_h) {
    float s = (float)dpi / 96.0f;
    int bodyW = (int)lroundf(WF_DESIGN_W * s);
    int bodyH = (int)lroundf(body_h_dip * s);
    int pad = (int)lroundf(WF_SHADOW_PAD * s);
    int gap = (int)lroundf(8.0f * s);
    int w = (int)lroundf((WF_DESIGN_W + 2.0f * WF_SHADOW_PAD) * s);
    int h = (int)lroundf((body_h_dip + 2.0f * WF_SHADOW_PAD) * s);
    if (w < 2) w = 2;
    if (h < 2) h = 2;
    int left = 0, top = 0;
    if (has_icon && icon) {
        long cx = ((long)icon->left + (long)icon->right) / 2;
        long cy = ((long)icon->top + (long)icon->bottom) / 2;
        int edge;
        if (cy < work->top) edge = 0;
        else if (cy > work->bottom) edge = 1;
        else if (cx < work->left) edge = 2;
        else if (cx > work->right) edge = 3;
        else {
            long dt = cy - work->top;
            long db = work->bottom - cy;
            long dl = cx - work->left;
            long dr = work->right - cx;
            long best = dt;
            edge = 0;
            if (db < best) { best = db; edge = 1; }
            if (dl < best) { best = dl; edge = 2; }
            if (dr < best) { edge = 3; }
        }
        if (edge == 0) {
            left = (int)(cx - bodyW / 2);
            top = work->top + gap;
        } else if (edge == 1) {
            left = (int)(cx - bodyW / 2);
            top = work->bottom - gap - bodyH;
        } else if (edge == 2) {
            left = work->left + gap;
            top = (int)(cy - lroundf((WF_SHADOW_PAD + 30.0f) * s));
        } else {
            left = work->right - gap - bodyW;
            top = (int)(cy - lroundf((WF_SHADOW_PAD + 30.0f) * s));
        }
        long minL = (long)work->left + gap;
        long maxL = (long)work->right - gap - bodyW;
        if (maxL < minL) left = (int)minL;
        else if (left < minL) left = (int)minL;
        else if (left > maxL) left = (int)maxL;
        long minT = (long)work->top + gap;
        long maxT = (long)work->bottom - gap - bodyH;
        if (maxT < minT) top = (int)minT;
        else if (top < minT) top = (int)minT;
        else if (top > maxT) top = (int)maxT;
    } else {
        left = work->right - gap - bodyW;
        top = work->bottom - gap - bodyH;
        if (left < work->left + gap) left = work->left + gap;
        if (top < work->top + gap) top = work->top + gap;
    }
    *out_x = left - pad;
    *out_y = top - pad;
    *out_w = w;
    *out_h = h;
}

static int wf_tray_icon_rect(RECT *out) {
    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof(id));
    id.cbSize = sizeof(id);
    id.hWnd = g_hwnd;
    id.uID = WF_TRAY_UID;
    return SUCCEEDED(Shell_NotifyIconGetRect(&id, out)) ? 1 : 0;
}

static UINT wf_dpi_for_monitor(HMONITOR mon) {
    if (g_force_dpi != 0) return g_force_dpi;
    UINT dx = 96, dy = 96;
    if (mon && SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx >= 48) return dx;
    UINT sys = GetDpiForSystem();
    return sys >= 48 ? sys : 96;
}

static UINT wf_popover_dpi(void) {
    if (g_force_work_valid) return g_force_dpi != 0 ? g_force_dpi : 96;
    if (g_force_dpi != 0) return g_force_dpi;
    RECT icon;
    HMONITOR mon = NULL;
    if (wf_tray_icon_rect(&icon)) {
        mon = MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST);
    } else {
        POINT pt;
        if (GetCursorPos(&pt)) mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    return wf_dpi_for_monitor(mon);
}

static int wf_ensure_surface(int w, int h, UINT dpi) {
    if (g_surface && g_surface_w == w && g_surface_h == h && g_surface_dpi == dpi) return 1;
    if (g_surface) {
        wf_surface_destroy(g_surface);
        g_surface = NULL;
    }
    g_surface = wf_surface_create(w, h, (float)dpi);
    if (!g_surface) return 0;
    g_surface_w = w;
    g_surface_h = h;
    g_surface_dpi = dpi;
    return 1;
}

static int wf_ensure_dib(int w, int h) {
    if (g_dibdc && g_dib && g_dib_w == w && g_dib_h == h) return 1;
    if (g_dibdc) {
        if (g_dib_old) SelectObject(g_dibdc, g_dib_old);
        if (g_dib) DeleteObject(g_dib);
        DeleteDC(g_dibdc);
        g_dibdc = NULL;
        g_dib = NULL;
        g_dib_old = NULL;
        g_dib_bits = NULL;
    }
    g_dibdc = CreateCompatibleDC(NULL);
    if (!g_dibdc) return 0;
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    g_dib = CreateDIBSection(g_dibdc, &bmi, DIB_RGB_COLORS, &g_dib_bits, NULL, 0);
    if (!g_dib) {
        DeleteDC(g_dibdc);
        g_dibdc = NULL;
        return 0;
    }
    g_dib_old = SelectObject(g_dibdc, g_dib);
    g_dib_w = w;
    g_dib_h = h;
    return 1;
}

static int wf_present_popover_internal(int reposition) {
    if (!g_ui_ready || !g_hwnd) return 0;
    if (!g_layout_valid) {
        wf_layout_model(&g_model, &g_layout, g_layout_max_body_h);
        g_layout_valid = 1;
    }
    float s = (float)g_dpi / 96.0f;
    int w = (int)lroundf((WF_DESIGN_W + 2.0f * WF_SHADOW_PAD) * s);
    int h = (int)lroundf((g_layout.body_h + 2.0f * WF_SHADOW_PAD) * s);
    if (w < 2 || h < 2) return 0;
    if (!wf_ensure_surface(w, h, g_dpi)) return 0;
    if (!wf_ensure_dib(w, h)) return 0;
    if (!wf_surface_render_popover(g_surface, &g_model, &g_layout, &g_theme, &g_inter, 0)) return 0;
    int sw = 0, sh = 0;
    const uint32_t *px = wf_surface_pixels(g_surface, &sw, &sh);
    if (!px || sw != w || sh != h) return 0;
    memcpy(g_dib_bits, px, (size_t)w * (size_t)h * 4u);

    g_in_present = 1;
    if (reposition) {
        RECT icon;
        int has_icon = wf_tray_icon_rect(&icon);
        RECT work;
        UINT work_dpi = g_dpi;
        wf_current_work_area(&work, &work_dpi);
        if (g_dpi == 0) g_dpi = work_dpi;
        wf_compute_position(&work, has_icon ? &icon : NULL, has_icon, g_dpi,
                            g_layout.body_h, &g_win_x, &g_win_y, &g_win_w, &g_win_h);
        SetWindowPos(g_hwnd, HWND_TOPMOST, g_win_x, g_win_y, w, h,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        g_win_w = w;
        g_win_h = h;
    } else if (g_win_w != w || g_win_h != h) {
        g_win_w = w;
        g_win_h = h;
    }
    POINT dst = {g_win_x, g_win_y};
    POINT src = {0, 0};
    SIZE size = {w, h};
    BLENDFUNCTION blend;
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    BOOL ok = UpdateLayeredWindow(g_hwnd, NULL, &dst, &size, g_dibdc, &src, 0, &blend, ULW_ALPHA);
    g_in_present = 0;
    return ok ? 1 : 0;
}

/* ---- Tray icon ------------------------------------------------------- */

static void wf_tray_remove_internal(void) {
    if (g_tray_added && g_nid.hWnd) {
        g_tray_added = 0;
        if (Shell_NotifyIconW(NIM_DELETE, &g_nid)) {
            g_tray_remove_calls++;
        }
    }
}

static int parse_rssi_value(const WfStr *s, int *out) {
    if (!s || !s->data || s->len == 0) return 0;
    const unsigned char *p = (const unsigned char *)s->data;
    size_t n = s->len, i = 0;
    int neg = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\t')) i++;
    if (i + 3 <= n && p[i] == 0xE2 && p[i + 1] == 0x88 && p[i + 2] == 0x92) {
        neg = 1;
        i += 3;
    } else if (i < n && p[i] == '-') {
        neg = 1;
        i++;
    } else if (i < n && p[i] == '+') {
        i++;
    }
    if (i >= n) return 0;
    long v = 0;
    int digits = 0;
    while (i < n && p[i] >= '0' && p[i] <= '9') {
        if (v < 100000) v = v * 10 + (p[i] - '0');
        digits++;
        i++;
    }
    if (!digits) return 0;
    while (i < n && (p[i] == ' ' || p[i] == '\t')) i++;
    if (i != n) return 0;
    *out = (int)(neg ? -v : v);
    return 1;
}

static void wf_tray_descriptor(const WfModel *m, int *bars, int *tone, wchar_t *tip,
                               size_t tip_cap) {
    *bars = 0;
    *tone = 2;
    if (m->mode_live) {
        int rssi = 0;
        if (parse_rssi_value(&m->rssi, &rssi) && rssi != 0) {
            if (rssi >= -53) *bars = 4;
            else if (rssi >= -65) *bars = 3;
            else if (rssi >= -76) *bars = 2;
            else *bars = 1;
            *tone = (m->mood_weak || rssi < -65) ? 1 : 0;
        }
    }
    wchar_t title[96];
    size_t tn = 0;
    if (m->menu_title.data && m->menu_title.len > 0) {
        size_t units = 0;
        uint16_t *u = wf_utf8_to_utf16(m->menu_title.data, m->menu_title.len, &units);
        if (u) {
            for (size_t i = 0; i < units && tn < 90; i++) {
                if (u[i] != 0) title[tn++] = (wchar_t)u[i];
            }
            free(u);
        }
    }
    if (tn == 0) {
        title[0] = 0x221E;
        tn = 1;
    }
    title[tn] = 0;
    const wchar_t *prefix = L"Whyfy \x2014 ";
    size_t pn = 0;
    while (prefix[pn] && pn + 1 < tip_cap) {
        tip[pn] = prefix[pn];
        pn++;
    }
    for (size_t i = 0; i < tn && pn + 1 < tip_cap; i++) tip[pn++] = title[i];
    tip[pn] = 0;
}

static HICON wf_make_hicon_from_surface(WfSurface *s) {
    int w = 0, h = 0;
    const uint32_t *px = wf_surface_pixels(s, &w, &h);
    if (!px || w <= 0 || h <= 0) return NULL;
    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return NULL;
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = w;
    bi.bV5Height = -h;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;
    void *bits = NULL;
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HICON icon = NULL;
    if (color && bits) {
        memcpy(bits, px, (size_t)w * (size_t)h * 4u);
        HBITMAP mask = CreateBitmap(w, h, 1, 1, NULL);
        if (mask) {
            ICONINFO ii;
            memset(&ii, 0, sizeof(ii));
            ii.fIcon = TRUE;
            ii.hbmColor = color;
            ii.hbmMask = mask;
            icon = CreateIconIndirect(&ii);
            DeleteObject(mask);
        }
    }
    if (color) DeleteObject(color);
    DeleteDC(dc);
    return icon;
}

static int wf_tray_icon_px_size(void) {
    UINT dpi = g_force_dpi != 0 ? g_force_dpi : GetDpiForSystem();
    if (dpi < 48) dpi = 96;
    int px = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    if (px < 16) px = 16;
    if (px > 64) px = 64;
    return px;
}

static int wf_levels_equal(const wchar_t *a, const wchar_t *b) {
    return wcscmp(a, b) == 0;
}

static void wf_update_tray_visuals(int force) {
    if (!g_ui_ready) return;
    int bars = 0, tone = 2;
    wchar_t tip[128];
    wf_tray_descriptor(&g_model, &bars, &tone, tip, 128);
    int px = wf_tray_icon_px_size();
    int need_icon = force || !g_tray_icon || bars != g_tray_bars || tone != g_tray_tone ||
                    px != g_tray_icon_px || g_tray_icon_dark != g_theme.dark ||
                    g_tray_icon_hc != g_theme.high_contrast;
    if (need_icon) {
        WfSurface *s = wf_surface_create(px, px, 96.0f);
        if (!s) return;
        if (!wf_surface_render_icon(s, bars, tone, &g_theme, NULL)) {
            wf_surface_destroy(s);
            return;
        }
        HICON icon = wf_make_hicon_from_surface(s);
        wf_surface_destroy(s);
        if (!icon) return;
        HICON old = g_tray_icon;
        g_tray_icon = icon;
        g_tray_bars = bars;
        g_tray_tone = tone;
        g_tray_icon_px = px;
        g_tray_icon_dark = g_theme.dark;
        g_tray_icon_hc = g_theme.high_contrast;
        g_nid.hIcon = icon;
        if (old) DestroyIcon(old);
    }
    int tip_changed = !wf_levels_equal(tip, g_tray_tip);
    if (tip_changed) {
        size_t i = 0;
        for (; i < 127 && tip[i]; i++) g_nid.szTip[i] = tip[i];
        g_nid.szTip[i] = 0;
        memcpy(g_tray_tip, g_nid.szTip, sizeof(g_tray_tip));
    }
    if (!g_tray_added) return;
    if (need_icon || tip_changed) {
        g_nid.uFlags = NIF_ICON | NIF_TIP;
        if (!Shell_NotifyIconW(NIM_MODIFY, &g_nid)) {
            g_tray_last_error = GetLastError();
        }
    }
}

static int wf_tray_add(void) {
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = WF_TRAY_UID;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    g_nid.uCallbackMessage = WM_TRAY_CALLBACK;
    g_nid.hIcon = g_tray_icon;
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    if (g_tray_tip[0]) {
        size_t i = 0;
        for (; i < 127 && g_tray_tip[i]; i++) g_nid.szTip[i] = g_tray_tip[i];
        g_nid.szTip[i] = 0;
    } else {
        wcscpy(g_nid.szTip, WF_DEFAULT_TIP);
    }
    g_tray_add_calls++;
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &g_nid);
    if (ok) {
        g_tray_added = 1;
        g_tray_last_error = 0;
        Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
    } else {
        g_tray_added = 0;
        g_tray_last_error = GetLastError();
    }
    return ok ? 1 : 0;
}

static void wf_on_taskbar_created(void) {
    if (!g_ui_ready) return;
    g_tray_taskbar_readds++;
    /* Explorer restarted and cleared its tray; deleting our old registration
     * first also keeps a spurious/repeated TaskbarCreated message harmless. */
    if (g_nid.hWnd) Shell_NotifyIconW(NIM_DELETE, &g_nid);
    g_tray_added = 0;
    wf_update_tray_visuals(1);
    wf_tray_add();
}

static void wf_relayout_visible(void) {
    if (!g_ui_ready || !g_visible) return;
    RECT work;
    UINT dpi = 96;
    wf_current_work_area(&work, &dpi);
    g_dpi = dpi;
    g_layout_max_body_h = wf_body_height_limit(&work, g_dpi);
    wf_layout_model(&g_model, &g_layout, g_layout_max_body_h);
    g_layout_valid = 1;
    WfControl list[6];
    int n = focusable_controls(list);
    int found = 0;
    for (int i = 0; i < n; i++) {
        if (list[i] == g_inter.focused) found = 1;
    }
    if (!found) g_inter.focused = WF_CTRL_NONE;
    wf_present_popover_internal(1);
}

static void wf_on_system_change(int settings, int dpi_changed) {
    if (!g_ui_ready) return;
    int old_dark = g_theme.dark, old_hc = g_theme.high_contrast;
    int old_px = g_tray_icon_px;
    wf_refresh_theme();
    wf_update_tray_visuals(settings || old_dark != g_theme.dark || old_hc != g_theme.high_contrast ||
                           old_px != wf_tray_icon_px_size());
    if (g_visible) wf_relayout_visible();
    (void)dpi_changed;
}

/* ---- Show/hide ------------------------------------------------------- */

static void wf_hide_popover(int from_focus_loss) {
    if (!g_ui_ready) return;
    if (g_visible) {
        g_visible = 0;
        ShowWindow(g_hwnd, SW_HIDE);
    }
    g_inter.hover = WF_CTRL_NONE;
    g_inter.pressed = WF_CTRL_NONE;
    g_inter.focused = WF_CTRL_NONE;
    g_mouse_tracking = 0;
    g_mouse_down = 0;
    if (from_focus_loss) {
        g_hidden_by_focus = 1;
        g_hidden_focus_tick = GetTickCount64();
    } else {
        g_hidden_by_focus = 0;
    }
}

static void wf_force_foreground(HWND hwnd) {
    HWND fg = GetForegroundWindow();
    DWORD fgpid = 0;
    DWORD fgtid = fg ? GetWindowThreadProcessId(fg, &fgpid) : 0;
    DWORD cur = GetCurrentThreadId();
    int attached = 0;
    if (fgtid && fgtid != cur) {
        if (AttachThreadInput(cur, fgtid, TRUE)) attached = 1;
    }
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    SetFocus(hwnd);
    if (attached) AttachThreadInput(cur, fgtid, FALSE);
}

static void wf_show_popover(void) {
    if (!g_ui_ready || g_visible) return;
    wf_refresh_theme();
    RECT work;
    UINT dpi = 96;
    wf_current_work_area(&work, &dpi);
    g_dpi = dpi;
    g_layout_max_body_h = wf_body_height_limit(&work, g_dpi);
    wf_layout_model(&g_model, &g_layout, g_layout_max_body_h);
    g_layout_valid = 1;
    g_inter.hover = WF_CTRL_NONE;
    g_inter.pressed = WF_CTRL_NONE;
    g_inter.focused = WF_CTRL_NONE;
    g_hidden_by_focus = 0;
    g_opening = 1;
    if (!wf_present_popover_internal(1)) {
        g_opening = 0;
        return;
    }
    g_visible = 1;
    wf_force_foreground(g_hwnd);
    g_opening = 0;
}

static void wf_tray_select(void) {
    if (g_visible) {
        wf_hide_popover(0);
        return;
    }
    if (g_hidden_by_focus && (GetTickCount64() - g_hidden_focus_tick) < 400) {
        g_hidden_by_focus = 0;
        return;
    }
    wf_show_popover();
}

/* ---- Accessibility (MSAA IAccessible) -------------------------------- */

static const GUID WF_IID_IUnknown_G =
    {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID WF_IID_IDispatch_G =
    {0x00020400, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID WF_IID_IAccessible_G =
    {0x618736E0, 0x3C3D, 0x11CF, {0x81, 0x0C, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

typedef struct WfAccessible {
    IAccessibleVtbl *lpVtbl;
    LONG ref;
} WfAccessible;

static WfAccessible g_acc;

static int acc_child_control(VARIANT varChild, WfControl *out) {
    if (varChild.vt != VT_I4 || varChild.lVal <= 0) return 0;
    WfControl list[6];
    int n = focusable_controls(list);
    if (varChild.lVal > n) return 0;
    *out = list[varChild.lVal - 1];
    return 1;
}

static BSTR acc_bstr_lit(const wchar_t *s) {
    return SysAllocString(s);
}

static BSTR acc_bstr_wfstr(const WfStr *s) {
    if (!s || !s->data || s->len == 0) return SysAllocString(L"");
    size_t units = 0;
    uint16_t *u = wf_utf8_to_utf16(s->data, s->len, &units);
    if (!u) return SysAllocString(L"");
    BSTR b = SysAllocStringLen((const OLECHAR *)u, (UINT)units);
    free(u);
    return b;
}

static const wchar_t *acc_control_name(WfControl c) {
    switch (c) {
        case WF_CTRL_SCAN: return L"Scan now";
        case WF_CTRL_RECONNECT: return L"Reconnect";
        case WF_CTRL_AUTO: return L"Auto switch";
        case WF_CTRL_LOGIN: return L"Start at login";
        case WF_CTRL_LOGS: return L"Open logs";
        case WF_CTRL_QUIT: return L"Quit";
        case WF_CTRL_LOCATION: return L"Open Location Settings";
        default: return L"";
    }
}

static const wchar_t *acc_control_desc(WfControl c) {
    switch (c) {
        case WF_CTRL_SCAN: return L"Refresh nearby networks";
        case WF_CTRL_RECONNECT: return L"Join strongest saved network";
        case WF_CTRL_AUTO: return L"Automatically switch to a stronger saved network";
        case WF_CTRL_LOGIN: return L"Start Whyfy when you sign in";
        case WF_CTRL_LOGS: return L"Open the Whyfy log file";
        case WF_CTRL_QUIT: return L"Quit Whyfy";
        case WF_CTRL_LOCATION: return L"Change the system setting that allows reading Wi-Fi names";
        default: return L"";
    }
}

static HRESULT STDMETHODCALLTYPE acc_QueryInterface(IAccessible *This, REFIID riid, void **ppv) {
    (void)This;
    if (!ppv) return E_POINTER;
    if (IsEqualGUID(riid, &WF_IID_IUnknown_G) || IsEqualGUID(riid, &WF_IID_IDispatch_G) ||
        IsEqualGUID(riid, &WF_IID_IAccessible_G)) {
        *ppv = &g_acc;
        InterlockedIncrement(&g_acc.ref);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE acc_AddRef(IAccessible *This) {
    (void)This;
    return (ULONG)InterlockedIncrement(&g_acc.ref);
}

static ULONG STDMETHODCALLTYPE acc_Release(IAccessible *This) {
    (void)This;
    LONG v = InterlockedDecrement(&g_acc.ref);
    if (v < 1) {
        g_acc.ref = 1;
        return 1;
    }
    return (ULONG)v;
}

static HRESULT STDMETHODCALLTYPE acc_GetTypeInfoCount(IAccessible *This, UINT *pctinfo) {
    (void)This;
    if (pctinfo) *pctinfo = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE acc_GetTypeInfo(IAccessible *This, UINT iTInfo, LCID lcid,
                                                  ITypeInfo **ppTInfo) {
    (void)This; (void)iTInfo; (void)lcid;
    if (ppTInfo) *ppTInfo = NULL;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE acc_GetIDsOfNames(IAccessible *This, REFIID riid, LPOLESTR *rgszNames,
                                                    UINT cNames, LCID lcid, DISPID *rgDispId) {
    (void)This; (void)riid; (void)rgszNames; (void)cNames; (void)lcid; (void)rgDispId;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE acc_Invoke(IAccessible *This, DISPID dispIdMember, REFIID riid, LCID lcid,
                                             WORD wFlags, DISPPARAMS *pDispParams, VARIANT *pVarResult,
                                             EXCEPINFO *pExcepInfo, UINT *puArgErr) {
    (void)This; (void)dispIdMember; (void)riid; (void)lcid; (void)wFlags; (void)pDispParams;
    (void)pVarResult; (void)pExcepInfo; (void)puArgErr;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE acc_get_accParent(IAccessible *This, IDispatch **ppdispParent) {
    (void)This;
    if (ppdispParent) *ppdispParent = NULL;
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_get_accChildCount(IAccessible *This, long *pcountChildren) {
    (void)This;
    if (!pcountChildren) return E_POINTER;
    WfControl list[6];
    *pcountChildren = (long)focusable_controls(list);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accChild(IAccessible *This, VARIANT varChild, IDispatch **ppdispChild) {
    (void)This; (void)varChild;
    if (ppdispChild) *ppdispChild = NULL;
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_get_accName(IAccessible *This, VARIANT varChild, BSTR *pszName) {
    (void)This;
    if (!pszName) return E_POINTER;
    *pszName = NULL;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) {
        *pszName = acc_bstr_lit(L"Whyfy");
        return S_OK;
    }
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    if (c == WF_CTRL_LOCATION && g_model.permission_button.len > 0) {
        *pszName = acc_bstr_wfstr(&g_model.permission_button);
    } else {
        *pszName = acc_bstr_lit(acc_control_name(c));
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accValue(IAccessible *This, VARIANT varChild, BSTR *pszValue) {
    (void)This;
    if (!pszValue) return E_POINTER;
    *pszValue = NULL;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) {
        *pszValue = acc_bstr_wfstr(&g_model.menu_title);
        return S_OK;
    }
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_get_accDescription(IAccessible *This, VARIANT varChild, BSTR *pszDescription) {
    (void)This;
    if (!pszDescription) return E_POINTER;
    *pszDescription = NULL;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) {
        *pszDescription = acc_bstr_lit(L"Whyfy Wi-Fi switcher");
        return S_OK;
    }
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    if (c == WF_CTRL_AUTO && g_model.auto_caption.len > 0) {
        *pszDescription = acc_bstr_wfstr(&g_model.auto_caption);
    } else {
        *pszDescription = acc_bstr_lit(acc_control_desc(c));
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accRole(IAccessible *This, VARIANT varChild, VARIANT *pvarRole) {
    (void)This;
    if (!pvarRole) return E_POINTER;
    pvarRole->vt = VT_I4;
    pvarRole->lVal = ROLE_SYSTEM_CLIENT;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) return S_OK;
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    if (c == WF_CTRL_AUTO || c == WF_CTRL_LOGIN) pvarRole->lVal = ROLE_SYSTEM_CHECKBUTTON;
    else pvarRole->lVal = ROLE_SYSTEM_PUSHBUTTON;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accState(IAccessible *This, VARIANT varChild, VARIANT *pvarState) {
    (void)This;
    if (!pvarState) return E_POINTER;
    pvarState->vt = VT_I4;
    pvarState->lVal = 0;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) return S_OK;
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    long state = STATE_SYSTEM_FOCUSABLE;
    if (g_inter.focused == c) state |= STATE_SYSTEM_FOCUSED;
    if (c == WF_CTRL_AUTO && g_model.auto_on) state |= STATE_SYSTEM_CHECKED;
    if (c == WF_CTRL_LOGIN && g_model.login_on) state |= STATE_SYSTEM_CHECKED;
    pvarState->lVal = state;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accHelp(IAccessible *This, VARIANT varChild, BSTR *pszHelp) {
    (void)This; (void)varChild;
    if (pszHelp) *pszHelp = NULL;
    return S_FALSE;
}
static HRESULT STDMETHODCALLTYPE acc_get_accHelpTopic(IAccessible *This, BSTR *pszHelpFile,
                                                       VARIANT varChild, long *pidTopic) {
    (void)This; (void)varChild;
    if (pszHelpFile) *pszHelpFile = NULL;
    if (pidTopic) *pidTopic = 0;
    return S_FALSE;
}
static HRESULT STDMETHODCALLTYPE acc_get_accKeyboardShortcut(IAccessible *This, VARIANT varChild,
                                                              BSTR *pszKeyboardShortcut) {
    (void)This; (void)varChild;
    if (pszKeyboardShortcut) *pszKeyboardShortcut = NULL;
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_get_accFocus(IAccessible *This, VARIANT *pvarChild) {
    (void)This;
    if (!pvarChild) return E_POINTER;
    pvarChild->vt = VT_EMPTY;
    if (g_inter.focused == WF_CTRL_NONE) return S_OK;
    WfControl list[6];
    int n = focusable_controls(list);
    for (int i = 0; i < n; i++) {
        if (list[i] == g_inter.focused) {
            pvarChild->vt = VT_I4;
            pvarChild->lVal = i + 1;
            break;
        }
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_get_accSelection(IAccessible *This, VARIANT *pvarChildren) {
    (void)This;
    if (pvarChildren) pvarChildren->vt = VT_EMPTY;
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_get_accDefaultAction(IAccessible *This, VARIANT varChild,
                                                           BSTR *pszDefaultAction) {
    (void)This;
    if (!pszDefaultAction) return E_POINTER;
    *pszDefaultAction = NULL;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) return S_FALSE;
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    *pszDefaultAction = acc_bstr_lit((c == WF_CTRL_AUTO || c == WF_CTRL_LOGIN) ? L"Toggle" : L"Press");
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_accSelect(IAccessible *This, long flagsSelect, VARIANT varChild) {
    (void)This;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) return S_OK;
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    if (flagsSelect & (SELFLAG_TAKEFOCUS | SELFLAG_TAKESELECTION | 4 /* SELFLAG_LOCATIONCHANGE */)) {
        g_inter.focused = c;
        if (g_hwnd) SetFocus(g_hwnd);
        wf_redraw_if_visible();
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_accLocation(IAccessible *This, long *pxLeft, long *pyTop,
                                                  long *pcxWidth, long *pcyHeight, VARIANT varChild) {
    (void)This;
    if (!pxLeft || !pyTop || !pcxWidth || !pcyHeight) return E_POINTER;
    *pxLeft = *pyTop = *pcxWidth = *pcyHeight = 0;
    if (!g_hwnd) return S_OK;
    if (varChild.vt == VT_I4 && varChild.lVal == CHILDID_SELF) {
        RECT wr;
        if (GetWindowRect(g_hwnd, &wr)) {
            *pxLeft = wr.left;
            *pyTop = wr.top;
            *pcxWidth = wr.right - wr.left;
            *pcyHeight = wr.bottom - wr.top;
        }
        return S_OK;
    }
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    WfRect r = control_rect(c);
    float scale = (float)g_dpi / 96.0f;
    POINT pt;
    pt.x = (LONG)lroundf(r.x * scale);
    pt.y = (LONG)lroundf(r.y * scale);
    ClientToScreen(g_hwnd, &pt);
    *pxLeft = pt.x;
    *pyTop = pt.y;
    *pcxWidth = (long)lroundf(r.w * scale);
    *pcyHeight = (long)lroundf(r.h * scale);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_accNavigate(IAccessible *This, long navDir, VARIANT varStart,
                                                  VARIANT *pvarEndUpAt) {
    (void)This;
    if (!pvarEndUpAt) return E_POINTER;
    pvarEndUpAt->vt = VT_EMPTY;
    WfControl list[6];
    int n = focusable_controls(list);
    if (varStart.vt == VT_I4 && varStart.lVal == CHILDID_SELF) {
        if (navDir == NAVDIR_FIRSTCHILD && n > 0) {
            pvarEndUpAt->vt = VT_I4;
            pvarEndUpAt->lVal = 1;
            return S_OK;
        }
        if (navDir == NAVDIR_LASTCHILD && n > 0) {
            pvarEndUpAt->vt = VT_I4;
            pvarEndUpAt->lVal = n;
            return S_OK;
        }
        return S_FALSE;
    }
    if (varStart.vt == VT_I4 && varStart.lVal >= 1 && varStart.lVal <= n) {
        long next = 0;
        if (navDir == NAVDIR_NEXT) next = varStart.lVal + 1;
        else if (navDir == NAVDIR_PREVIOUS) next = varStart.lVal - 1;
        if (next >= 1 && next <= n) {
            pvarEndUpAt->vt = VT_I4;
            pvarEndUpAt->lVal = next;
            return S_OK;
        }
    }
    return S_FALSE;
}

static HRESULT STDMETHODCALLTYPE acc_accHitTest(IAccessible *This, long xLeft, long yTop,
                                                 VARIANT *pvarChild) {
    (void)This;
    if (!pvarChild) return E_POINTER;
    pvarChild->vt = VT_EMPTY;
    if (!g_hwnd || !g_visible) return S_OK;
    POINT pt = {xLeft, yTop};
    ScreenToClient(g_hwnd, &pt);
    float scale = (float)g_dpi / 96.0f;
    float dx = (float)pt.x / scale, dy = (float)pt.y / scale;
    WfControl c = control_at_design(dx, dy);
    if (c != WF_CTRL_NONE) {
        WfControl list[6];
        int n = focusable_controls(list);
        for (int i = 0; i < n; i++) {
            if (list[i] == c) {
                pvarChild->vt = VT_I4;
                pvarChild->lVal = i + 1;
                return S_OK;
            }
        }
    }
    if (g_layout_valid && dx >= WF_SHADOW_PAD && dy >= WF_SHADOW_PAD &&
        dx < WF_SHADOW_PAD + g_layout.body_w && dy < WF_SHADOW_PAD + g_layout.body_h) {
        pvarChild->vt = VT_I4;
        pvarChild->lVal = CHILDID_SELF;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_accDoDefaultAction(IAccessible *This, VARIANT varChild) {
    (void)This;
    WfControl c;
    if (!acc_child_control(varChild, &c)) return E_INVALIDARG;
    wf_activate_control(c);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE acc_put_accName(IAccessible *This, VARIANT varChild, BSTR szName) {
    (void)This; (void)varChild; (void)szName;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE acc_put_accValue(IAccessible *This, VARIANT varChild, BSTR szValue) {
    (void)This; (void)varChild; (void)szValue;
    return E_NOTIMPL;
}

static IAccessibleVtbl g_acc_vtbl = {
    acc_QueryInterface, acc_AddRef, acc_Release,
    acc_GetTypeInfoCount, acc_GetTypeInfo, acc_GetIDsOfNames, acc_Invoke,
    acc_get_accParent, acc_get_accChildCount, acc_get_accChild,
    acc_get_accName, acc_get_accValue, acc_get_accDescription, acc_get_accRole,
    acc_get_accState, acc_get_accHelp, acc_get_accHelpTopic, acc_get_accKeyboardShortcut,
    acc_get_accFocus, acc_get_accSelection, acc_get_accDefaultAction,
    acc_accSelect, acc_accLocation, acc_accNavigate, acc_accHitTest,
    acc_accDoDefaultAction, acc_put_accName, acc_put_accValue,
};

/* ---- Window procedure ------------------------------------------------- */

static void wf_focus_step(int dir) {
    WfControl list[6];
    int n = focusable_controls(list);
    if (n <= 0) {
        g_inter.focused = WF_CTRL_NONE;
        return;
    }
    int idx = -1;
    for (int i = 0; i < n; i++) {
        if (list[i] == g_inter.focused) {
            idx = i;
            break;
        }
    }
    if (idx < 0) idx = dir > 0 ? 0 : n - 1;
    else idx = (idx + dir + n) % n;
    g_inter.focused = list[idx];
    wf_redraw_if_visible();
}

static LRESULT CALLBACK wf_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
            wf_hide_popover(0);
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_CLOSE) {
                wf_hide_popover(0);
                return 0;
            }
            break;
        case WM_QUERYENDSESSION:
            wf_hide_popover(0);
            return TRUE;
        case WM_ENDSESSION:
            if (wParam) {
                wf_hide_popover(0);
                wf_tray_remove_internal();
            }
            return 0;
        case WM_DESTROY:
            if (hwnd == g_hwnd) {
                g_hwnd = NULL;
                g_visible = 0;
                g_inter.hover = WF_CTRL_NONE;
                g_inter.pressed = WF_CTRL_NONE;
                g_inter.focused = WF_CTRL_NONE;
                g_mouse_down = 0;
                g_layout_valid = 0;
                g_hidden_by_focus = 0;
                g_hidden_focus_tick = 0;
                if (!g_cleanup_destroying) {
                    /* Unexpected destruction: remove the tray registration that
                     * pointed at the old window, then recreate the window and
                     * put the icon back on it. */
                    wf_tray_remove_internal();
                    g_nid.hWnd = NULL;
                    if (wf_create_popover_window()) {
                        wf_update_tray_visuals(1);
                        wf_tray_add();
                    } else {
                        g_ui_ready = 0;
                    }
                }
            }
            return 0;
        case WM_NCHITTEST: {
            POINT pt = {((int)(short)LOWORD(lParam)), ((int)(short)HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);
            float scale = g_dpi > 0 ? (float)g_dpi / 96.0f : 1.0f;
            float dx = (float)pt.x / scale, dy = (float)pt.y / scale;
            if (g_layout_valid && dx >= WF_SHADOW_PAD && dy >= WF_SHADOW_PAD &&
                dx < WF_SHADOW_PAD + g_layout.body_w &&
                dy < WF_SHADOW_PAD + g_layout.body_h) {
                return HTCLIENT;
            }
            return HTTRANSPARENT;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_ACTIVATE;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (g_visible && !g_opening) wf_hide_popover(1);
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                if (g_visible) {
                    SetCursor(LoadCursorW(NULL, (LPCWSTR)(g_inter.hover != WF_CTRL_NONE ? IDC_HAND : IDC_ARROW)));
                    return TRUE;
                }
            }
            break;
        case WM_MOUSEMOVE: {
            if (!g_visible) return 0;
            if (!g_mouse_tracking) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
                g_mouse_tracking = 1;
            }
            POINT pt = {((int)(short)LOWORD(lParam)), ((int)(short)HIWORD(lParam))};
            WfControl c = control_at_client_px(pt.x, pt.y);
            if (c != g_inter.hover) {
                g_inter.hover = c;
                wf_redraw_if_visible();
            }
            SetCursor(LoadCursorW(NULL, (LPCWSTR)(c != WF_CTRL_NONE ? IDC_HAND : IDC_ARROW)));
            return 0;
        }
        case WM_MOUSELEAVE:
            g_mouse_tracking = 0;
            if (g_inter.hover != WF_CTRL_NONE) {
                g_inter.hover = WF_CTRL_NONE;
                wf_redraw_if_visible();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            if (!g_visible) return 0;
            g_mouse_down = 1;
            SetCapture(hwnd);
            POINT pt = {((int)(short)LOWORD(lParam)), ((int)(short)HIWORD(lParam))};
            g_inter.pressed = control_at_client_px(pt.x, pt.y);
            if (g_inter.pressed != WF_CTRL_NONE) g_inter.hover = g_inter.pressed;
            SetFocus(hwnd);
            wf_redraw_if_visible();
            g_pump_wake = 1;
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!g_visible) return 0;
            POINT pt = {((int)(short)LOWORD(lParam)), ((int)(short)HIWORD(lParam))};
            WfControl c = control_at_client_px(pt.x, pt.y);
            WfControl pressed = g_inter.pressed;
            g_inter.pressed = WF_CTRL_NONE;
            g_mouse_down = 0;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (c != WF_CTRL_NONE && pressed != WF_CTRL_NONE && c == pressed) {
                wf_activate_control(c);
            } else {
                wf_redraw_if_visible();
            }
            g_pump_wake = 1;
            return 0;
        }
        case WM_CAPTURECHANGED:
            /* The normal mouse-up releases capture before WM_LBUTTONUP, so
             * keep the pressed control until the button-up click resolves it. */
            if (!g_mouse_down && g_inter.pressed != WF_CTRL_NONE) {
                g_inter.pressed = WF_CTRL_NONE;
                wf_redraw_if_visible();
            }
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTTAB | DLGC_WANTCHARS;
        case WM_KEYDOWN: {
            if (!g_visible) return 0;
            int repeat = (lParam & 0x40000000) != 0;
            if (wParam == VK_ESCAPE) {
                wf_hide_popover(0);
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_TAB) {
                int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                wf_focus_step(shift ? -1 : 1);
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_DOWN || wParam == VK_RIGHT) {
                wf_focus_step(1);
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_UP || wParam == VK_LEFT) {
                wf_focus_step(-1);
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_HOME) {
                WfControl list[6];
                int n = focusable_controls(list);
                if (n > 0) {
                    g_inter.focused = list[0];
                    wf_redraw_if_visible();
                }
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_END) {
                WfControl list[6];
                int n = focusable_controls(list);
                if (n > 0) {
                    g_inter.focused = list[n - 1];
                    wf_redraw_if_visible();
                }
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_RETURN || wParam == VK_SPACE) {
                if (!repeat && g_inter.focused != WF_CTRL_NONE) {
                    wf_activate_control(g_inter.focused);
                }
                g_pump_wake = 1;
                return 0;
            }
            if (wParam == VK_F4 && (GetKeyState(VK_MENU) & 0x8000)) {
                wf_hide_popover(0);
                g_pump_wake = 1;
                return 0;
            }
            return 0;
        }
        case WM_CHAR:
            return 0;
        case WM_TRAY_CALLBACK: {
            UINT ev = LOWORD(lParam);
            int is_select = 0, is_context = 0;
            if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK || lParam == WM_LBUTTONDOWN)
                is_select = 1;
            else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU)
                is_context = 1;
            else if (ev == NIN_SELECT || ev == NIN_KEYSELECT)
                is_select = 1;
            else if (ev == WM_CONTEXTMENU)
                is_context = 1;
            if (is_select || is_context) {
                wf_tray_select();
            }
            g_pump_wake = 1;
            return 0;
        }
        case WM_DPICHANGED: {
            UINT dpi = HIWORD(wParam);
            if (dpi >= 48) g_dpi = dpi;
            if (g_in_present) return 0;
            if (g_visible) wf_relayout_visible();
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED: {
            if (msg == WM_DISPLAYCHANGE) {
                if (g_visible) wf_relayout_visible();
                if (g_ui_ready) wf_update_tray_visuals(0);
            } else {
                wf_on_system_change(1, 0);
            }
            return 0;
        }
        case WM_GETOBJECT: {
            if ((LONG)lParam == OBJID_CLIENT) {
                return LresultFromObject(&WF_IID_IAccessible_G, wParam, (LPUNKNOWN)&g_acc);
            }
            break;
        }
        default:
            if (msg != 0 && msg == g_taskbar_created_msg) {
                wf_on_taskbar_created();
                return 0;
            }
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ---- Window creation / cleanup -------------------------------------- */

static int wf_create_popover_window(void) {
    if (g_hwnd) return 1;
    if (!g_class_registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wf_wnd_proc;
        wc.hInstance = g_hinst;
        wc.lpszClassName = WF_CLASS_NAME;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return 0;
        }
        g_class_registered = 1;
    }
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED, WF_CLASS_NAME,
                             L"Whyfy", WS_POPUP, 0, 0, 100, 100, NULL, NULL, g_hinst, NULL);
    return g_hwnd != NULL;
}

static void wf_ui_cleanup(void) {
    if (g_cleaned) return;
    g_cleaned = 1;
    g_ui_ready = 0;
    g_cleanup_destroying = 1;
    if (g_hwnd) {
        wf_hide_popover(0);
        wf_tray_remove_internal();
        DestroyWindow(g_hwnd);
        g_hwnd = NULL;
    } else {
        wf_tray_remove_internal();
    }
    g_cleanup_destroying = 0;
    if (g_tray_icon) {
        DestroyIcon(g_tray_icon);
        g_tray_icon = NULL;
    }
    if (g_surface) {
        wf_surface_destroy(g_surface);
        g_surface = NULL;
    }
    if (g_dibdc) {
        if (g_dib_old) SelectObject(g_dibdc, g_dib_old);
        if (g_dib) DeleteObject(g_dib);
        DeleteDC(g_dibdc);
        g_dibdc = NULL;
        g_dib = NULL;
        g_dib_old = NULL;
        g_dib_bits = NULL;
    }
    wf_model_free(&g_model);
    wf_render_shutdown();
    if (g_com_initialized) {
        CoUninitialize();
        g_com_initialized = 0;
    }
}

/* ---- Public wf_* API ------------------------------------------------- */

void wf_app_init(void) {
    if (!g_hinst) g_hinst = GetModuleHandleW(NULL);
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (SUCCEEDED(hr)) g_com_initialized = 1;
}

void wf_ui_init(void) {
    if (g_ui_ready) return;
    if (!g_hinst) g_hinst = GetModuleHandleW(NULL);
    if (!g_com_initialized) {
        HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(hr)) g_com_initialized = 1;
    }
    if (!wf_render_init()) return;
    g_acc.lpVtbl = &g_acc_vtbl;
    g_acc.ref = 1;
    g_clicks = 0;
    g_visible = 0;
    g_cleaned = 0;
    g_layout_valid = 0;
    g_tray_added = 0;
    g_tray_add_calls = 0;
    g_tray_remove_calls = 0;
    g_tray_taskbar_readds = 0;
    g_tray_last_error = 0;
    g_tray_tip[0] = 0;
    g_nid.hWnd = NULL;
    wf_model_init(&g_model);
    memset(&g_layout, 0, sizeof(g_layout));
    memset(&g_inter, 0, sizeof(g_inter));

    g_taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    if (!wf_create_popover_window()) {
        wf_render_shutdown();
        return;
    }
    wf_refresh_theme();
    g_dpi = wf_popover_dpi();
    g_ui_ready = 1;
    g_tray_bars = -1;
    g_tray_tone = -1;
    g_tray_icon_px = 0;
    g_tray_icon_dark = -1;
    g_tray_icon_hc = -1;
    wf_update_tray_visuals(1);
    wf_tray_add();
    atexit(wf_ui_cleanup);
}

void wf_ui_pump(double seconds) {
    if (!(seconds > 0.0)) return;
    double ms = seconds * 1000.0;
    if (ms < 1.0) ms = 1.0;
    if (ms > 2147483647.0) ms = 2147483647.0;
    if (!g_ui_ready) {
        Sleep((DWORD)ms);
        return;
    }
    uint64_t deadline = GetTickCount64() + (uint64_t)ms;
    g_pump_wake = 0;
    for (;;) {
        int saw_wake = 0;
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                return;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_LBUTTONDOWN || msg.message == WM_LBUTTONUP ||
                msg.message == WM_RBUTTONDOWN || msg.message == WM_RBUTTONUP ||
                msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                msg.message == WM_TRAY_CALLBACK) {
                saw_wake = 1;
            }
            if (g_pump_wake) saw_wake = 1;
        }
        if (g_pump_wake) saw_wake = 1;
        if (saw_wake) {
            g_pump_wake = 0;
            return;
        }
        uint64_t now = GetTickCount64();
        if (now >= deadline) break;
        uint64_t rem = deadline - now;
        DWORD wait_ms = rem > 0x7FFFFFFFULL ? 0x7FFFFFFFUL : (DWORD)rem;
        DWORD r = MsgWaitForMultipleObjectsEx(0, NULL, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r == WAIT_TIMEOUT) {
            while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            g_pump_wake = 0;
            return;
        }
        if (r == WAIT_FAILED) break;
    }
    g_pump_wake = 0;
}

void wf_ui_update(const uint8_t *json, uint64_t len) {
    if (!g_ui_ready || json == NULL || len == 0) return;
    WfModel next;
    wf_model_init(&next);
    if (!wf_model_parse(json, len, &next)) {
        wf_model_free(&next);
        return;
    }
    wf_model_free(&g_model);
    g_model = next;
    wf_update_tray_visuals(0);
    if (g_visible) {
        wf_layout_model(&g_model, &g_layout, g_layout_max_body_h);
        g_layout_valid = 1;
        WfControl list[6];
        int n = focusable_controls(list);
        int found = 0;
        for (int i = 0; i < n; i++) {
            if (list[i] == g_inter.focused) found = 1;
        }
        if (!found) g_inter.focused = WF_CTRL_NONE;
        if (g_inter.hover != WF_CTRL_NONE) {
            WfRect hr = control_rect(g_inter.hover);
            if (!rect_has_area(hr)) g_inter.hover = WF_CTRL_NONE;
        }
        g_inter.pressed = WF_CTRL_NONE;
        wf_present_popover_internal(1);
    }
}

uint32_t wf_ui_take_clicks(void) {
    uint32_t c = g_clicks;
    g_clicks = 0;
    return c;
}

int32_t wf_ui_is_open(void) {
    return (g_ui_ready && g_visible) ? 1 : 0;
}

/* ---- Test hooks (compiled only into the CI test harness) ------------- */

#ifdef WF_UI_TEST
void wf_ui_debug_force_theme(int dark, int high_contrast) {
    g_force_dark = dark;
    g_force_hc = high_contrast;
    if (!g_ui_ready) return;
    wf_refresh_theme();
    wf_update_tray_visuals(1);
    if (g_visible) wf_present_popover_internal(0);
}

void wf_ui_debug_force_dpi(unsigned dpi) {
    g_force_dpi = dpi;
    if (!g_ui_ready) return;
    if (g_visible) wf_relayout_visible();
}

HWND wf_ui_debug_hwnd(void) { return g_hwnd; }

void wf_ui_debug_tray_click(unsigned event) {
    if (!g_hwnd) return;
    SendMessageW(g_hwnd, WM_TRAY_CALLBACK, 0, MAKELPARAM(event, WF_TRAY_UID));
}

unsigned wf_ui_debug_taskbar_message(void) { return g_taskbar_created_msg; }

void wf_ui_debug_send_taskbar_created(void) {
    if (g_hwnd && g_taskbar_created_msg != 0) {
        SendMessageW(g_hwnd, g_taskbar_created_msg, 0, 0);
    }
}

void wf_ui_debug_tray_state(WfDebugTrayState *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->added = g_tray_added;
    st->add_calls = g_tray_add_calls;
    st->remove_calls = g_tray_remove_calls;
    st->taskbar_readds = g_tray_taskbar_readds;
    st->last_error = (int)g_tray_last_error;
    st->bars = g_tray_bars;
    st->tone = g_tray_tone;
    st->icon_px = g_tray_icon_px;
    if (g_tray_icon) {
        const wchar_t *src = g_tray_tip[0] ? g_tray_tip : g_nid.szTip;
        size_t i = 0;
        for (; i < 127 && src[i]; i++) st->tip[i] = src[i];
        st->tip[i] = 0;
    }
}

int wf_ui_debug_control_rect_px(unsigned ctrl, RECT *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!g_layout_valid) return 0;
    WfRect r = control_rect((WfControl)ctrl);
    if (!rect_has_area(r)) return 0;
    float scale = (float)g_dpi / 96.0f;
    out->left = (LONG)lroundf(r.x * scale);
    out->top = (LONG)lroundf(r.y * scale);
    out->right = (LONG)lroundf((r.x + r.w) * scale);
    out->bottom = (LONG)lroundf((r.y + r.h) * scale);
    return 1;
}

int wf_ui_debug_auto_rect_px(RECT *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!g_layout_valid || !rect_has_area(g_layout.auto_card)) return 0;
    float scale = (float)g_dpi / 96.0f;
    WfRect r = g_layout.auto_card;
    out->left = (LONG)lroundf(r.x * scale);
    out->top = (LONG)lroundf(r.y * scale);
    out->right = (LONG)lroundf((r.x + r.w) * scale);
    out->bottom = (LONG)lroundf((r.y + r.h) * scale);
    return 1;
}

unsigned wf_ui_debug_control_at_px(int x, int y) {
    return (unsigned)control_at_client_px(x, y);
}

unsigned wf_ui_debug_focused(void) { return (unsigned)g_inter.focused; }
unsigned wf_ui_debug_hover(void) { return (unsigned)g_inter.hover; }
void wf_ui_debug_open(void) {
    g_hidden_by_focus = 0;
    wf_show_popover();
}
void wf_ui_debug_close(void) { wf_hide_popover(0); }
const char *wf_ui_debug_model_ssid(void) {
    return g_model.ssid.data ? g_model.ssid.data : "";
}
void wf_ui_debug_set_work_area(const RECT *work, unsigned dpi) {
    if (work) {
        g_force_work = *work;
        g_force_work_valid = 1;
        g_force_dpi = dpi;
    } else {
        g_force_work_valid = 0;
        g_force_dpi = 0;
    }
    if (g_ui_ready && g_visible) wf_relayout_visible();
}

float wf_ui_debug_body_height_limit(unsigned work_w_px, unsigned work_h_px, unsigned dpi) {
    RECT work = {0, 0, (LONG)work_w_px, (LONG)work_h_px};
    return wf_body_height_limit(&work, dpi);
}

int wf_ui_debug_visible_rows(void) { return (int)g_layout.visible_rows; }
int wf_ui_debug_show_list(void) { return g_layout.show_list; }

int wf_ui_debug_row_bars(int idx) {
    if (idx < 0 || (size_t)idx >= g_model.row_count) return -1;
    return g_model.rows[idx].bars;
}
int wf_ui_debug_spark_count(void) { return (int)g_model.spark_count; }
double wf_ui_debug_spark_value(int idx) {
    if (idx < 0 || (size_t)idx >= g_model.spark_count) return 0.0;
    return g_model.spark[idx];
}
float wf_ui_debug_body_height(void) {
    return g_layout_valid ? g_layout.body_h : 0.0f;
}

int wf_ui_debug_render_png(const char *path, const uint8_t *json, uint64_t len, unsigned dpi,
                           int dark, int high_contrast, int hover, int pressed, int focused,
                           float max_body_h) {
    if (!path || dpi < 48) return 0;
    WfModel m;
    wf_model_init(&m);
    if (!wf_model_parse(json, len, &m)) {
        wf_model_free(&m);
        return 0;
    }
    if (!wf_render_init()) {
        wf_model_free(&m);
        return 0;
    }
    WfTheme theme;
    wf_build_theme(dark, high_contrast, &theme);
    WfLayout layout;
    wf_layout_model(&m, &layout, max_body_h);
    float s = (float)dpi / 96.0f;
    int w = (int)lroundf((WF_DESIGN_W + 2.0f * WF_SHADOW_PAD) * s);
    int h = (int)lroundf((layout.body_h + 2.0f * WF_SHADOW_PAD) * s);
    WfSurface *surf = wf_surface_create(w, h, (float)dpi);
    if (!surf) {
        wf_model_free(&m);
        return 0;
    }
    WfInteraction in;
    in.hover = (WfControl)hover;
    in.pressed = (WfControl)pressed;
    in.focused = (WfControl)focused;
    wf_render_debug_reset_clip();
    int ok = wf_surface_render_popover(surf, &m, &layout, &theme, &in, 1);
    if (ok && wf_render_debug_clip_violations() > 0) ok = 0;
    if (ok) ok = wf_surface_save_png(surf, path);
    wf_surface_destroy(surf);
    wf_model_free(&m);
    return ok;
}

int wf_ui_debug_icon_png(const char *path, int size_px, int bars, int tone, int dark,
                         int high_contrast, int bg_kind) {
    if (!path || size_px < 8 || size_px > 512) return 0;
    if (!wf_render_init()) return 0;
    WfTheme theme;
    wf_build_theme(dark, high_contrast, &theme);
    WfSurface *surf = wf_surface_create(size_px, size_px, 96.0f);
    if (!surf) return 0;
    WfColor bg;
    bg.a = 1.0f;
    if (bg_kind == 1) {
        bg.r = bg.g = bg.b = 32.0f / 255.0f;
    } else if (bg_kind == 2) {
        bg.r = bg.g = bg.b = 243.0f / 255.0f;
    } else {
        bg.r = bg.g = bg.b = 0.0f;
    }
    int ok = wf_surface_render_icon(surf, bars, tone, &theme, bg_kind ? &bg : NULL);
    if (ok) ok = wf_surface_save_png(surf, path);
    wf_surface_destroy(surf);
    return ok;
}

void wf_ui_debug_position(const RECT *work, const RECT *icon, int has_icon, unsigned dpi,
                          float body_h, int *x, int *y, int *w, int *h) {
    int ox = 0, oy = 0, ow = 0, oh = 0;
    wf_compute_position(work, icon, has_icon, dpi, body_h, &ox, &oy, &ow, &oh);
    if (x) *x = ox;
    if (y) *y = oy;
    if (w) *w = ow;
    if (h) *h = oh;
}

void wf_ui_debug_destroy_window(void) {
    if (g_hwnd) DestroyWindow(g_hwnd);
}

void wf_ui_debug_shutdown(void) { wf_ui_cleanup(); }
#endif
