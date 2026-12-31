/* Linux UI backend for the wf_* contract in native/whyfy.h.
 *
 * GTK 3 + Cairo/Pango draws the same popover as native/whyfy_ui.m, a real
 * GtkButton overlay per control provides keyboard focus and accessible names,
 * and StatusNotifierItem over GLib/GIO D-Bus (ui_sni.c) provides the tray icon.
 * With no StatusNotifier host the popover window is shown directly so the user
 * can always reach the controls and Quit.
 */
#define _POSIX_C_SOURCE 200809L

#include "../whyfy.h"
#include "ui_internal.h"
#include "ui_sni.h"
#include "ui_test.h"

#include <atk/atk.h>
#include <errno.h>
#include <gio/gio.h>
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WF_LIVE_MARGIN 24.0

typedef struct {
    GtkWidget *window;
    GtkWidget *fixed;
    GtkWidget *canvas;
    GtkWidget *buttons[WF_CTRL_COUNT];
    gboolean initialized;
    gboolean has_model;
    WfUiModel model;
    WfLayout layout;
    gboolean dark;
    int hover_ctrl;
    uint32_t clicks;
    double margin;
    gboolean composited;
    GDBusConnection *bus;
    WfSni *sni;
    gboolean tray_known;
    gboolean tray_available;
    gboolean no_tray_mode;
    guint hide_timer;
    int anchor_x;
    int anchor_y;
    gboolean have_anchor;
    gboolean pending_show_from_tray;
    int pending_x;
    int pending_y;
    gboolean settings_connected;
    gboolean syncing;
    gboolean keyboard_nav;
    guint fallback_timer;
    gint64 last_auto_hide_us;
    gboolean fallback_auto_opened;
    gboolean window_user_used;
} WfUi;

#define WF_ACT_NAME "io.github.inuoshios.Whyfy"
#define WF_ACT_PATH "/Activate"
#define WF_ACT_IFACE "io.github.inuoshios.Whyfy.Control"

static WfUi *g_ui = NULL;
static gboolean g_gtk_ready = FALSE;
static gboolean g_display_failed = FALSE;
static gboolean g_pump_wake = FALSE;
static gboolean g_filter_installed = FALSE;
static gboolean g_activation_pending = FALSE;
static GDBusConnection *g_activation_conn = NULL;
static guint g_activation_reg = 0;
static int g_tray_grace_ms = 10000;

static void activation_show(void);

static void sleep_seconds(double seconds) {
    if (!(seconds > 0.0)) {
        return;
    }
    if (seconds > 1.0e9) {
        seconds = 1.0e9;
    }
    long whole = (long)seconds;
    long nsec = (long)((seconds - (double)whole) * 1000000000.0);
    if (nsec < 0) nsec = 0;
    if (nsec >= 1000000000L) {
        whole += 1;
        nsec -= 1000000000L;
    }
    struct timespec req;
    req.tv_sec = (time_t)whole;
    req.tv_nsec = nsec;
    while (nanosleep(&req, &req) != 0 && errno == EINTR) {
    }
}

static void print_no_display(void) {
    const char *d = g_getenv("DISPLAY");
    const char *w = g_getenv("WAYLAND_DISPLAY");
    fprintf(stderr,
            "Whyfy: cannot open a display (DISPLAY=%s WAYLAND_DISPLAY=%s); "
            "run in a graphical session or use --status/--scan in a terminal\n",
            d != NULL ? d : "unset", w != NULL ? w : "unset");
    fflush(stderr);
}

static const char activation_xml[] =
    "<node>"
    " <interface name='io.github.inuoshios.Whyfy.Control'>"
    "  <method name='Show'/>"
    " </interface>"
    "</node>";

static void activation_method_call(GDBusConnection *conn, const char *sender,
                                  const char *object_path, const char *interface_name,
                                  const char *method_name, GVariant *parameters,
                                  GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name;
    (void)parameters; (void)user_data;
    if (strcmp(method_name, "Show") != 0) {
        g_dbus_method_invocation_return_dbus_error(
            invocation, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown method");
        return;
    }
    g_dbus_method_invocation_return_value(invocation, NULL);
    activation_show();
}

static const GDBusInterfaceVTable activation_vtable = {
    activation_method_call, NULL, NULL, { 0 }
};

static guint32 request_activation_name(GDBusConnection *conn) {
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        conn, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "RequestName", g_variant_new("(su)", WF_ACT_NAME, 4u /* DO_NOT_QUEUE */),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &error);
    guint32 code = 0;
    if (reply != NULL) {
        g_variant_get(reply, "(u)", &code);
        g_variant_unref(reply);
    }
    if (error != NULL) {
        g_error_free(error);
    }
    return code;
}

static void activation_setup(void) {
    GError *error = NULL;
    GDBusConnection *conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (conn == NULL) {
        if (error != NULL) g_error_free(error);
        return;
    }
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(activation_xml, NULL);
    if (node == NULL || node->interfaces == NULL || node->interfaces[0] == NULL) {
        if (node != NULL) g_dbus_node_info_unref(node);
        return;
    }
    guint reg = g_dbus_connection_register_object(
        conn, WF_ACT_PATH, node->interfaces[0], &activation_vtable, NULL, NULL, NULL);
    g_dbus_node_info_unref(node);
    guint32 code = request_activation_name(conn);
    if (code == 1u || code == 4u) {
        g_activation_conn = conn;
        g_activation_reg = reg;
        return;
    }
    /* Another Whyfy instance owns the activation name: ask it to show its
     * window/popover, then leave this process (e.g. a second desktop launch). */
    GVariant *show_reply = g_dbus_connection_call_sync(
        conn, WF_ACT_NAME, WF_ACT_PATH, WF_ACT_IFACE, "Show", NULL, NULL,
        G_DBUS_CALL_FLAGS_NONE, 1500, NULL, &error);
    if (show_reply != NULL) {
        g_variant_unref(show_reply);
        fprintf(stderr,
                "Whyfy: another instance is already running; asked it to show the window\n");
        fflush(stderr);
        exit(0);
    }
    if (error != NULL) {
        g_error_free(error);
        error = NULL;
    }
    /* The previous owner may have exited between the two calls. */
    if (reg != 0) {
        g_dbus_connection_unregister_object(conn, reg);
    }
    code = request_activation_name(conn);
    if (code == 1u || code == 4u) {
        node = g_dbus_node_info_new_for_xml(activation_xml, NULL);
        if (node != NULL && node->interfaces != NULL) {
            reg = g_dbus_connection_register_object(conn, WF_ACT_PATH, node->interfaces[0],
                                                    &activation_vtable, NULL, NULL, NULL);
        }
        if (node != NULL) g_dbus_node_info_unref(node);
        g_activation_conn = conn;
        g_activation_reg = reg;
        return;
    }
    /* Another instance still exists but did not answer; never start a duplicate. */
    fprintf(stderr, "Whyfy: another instance is already running\n");
    fflush(stderr);
    exit(0);
}

void wf_app_init(void) {
    static gboolean done = FALSE;
    if (done) {
        return;
    }
    if (!gtk_init_check(NULL, NULL)) {
        print_no_display();
        exit(1);
    }
    g_gtk_ready = TRUE;
    done = TRUE;
    wf_draw_init();
    activation_setup();
}

/* MARK: - Theme */

static gboolean detect_dark(void) {
    GtkSettings *settings = gtk_settings_get_default();
    if (settings == NULL) {
        return FALSE;
    }
    gboolean prefer_dark = FALSE;
    gchar *theme = NULL;
    g_object_get(settings, "gtk-application-prefer-dark-theme", &prefer_dark,
                 "gtk-theme-name", &theme, NULL);
    gboolean dark = prefer_dark;
    if (theme != NULL) {
        if (strstr(theme, "dark") != NULL || strstr(theme, "Dark") != NULL) {
            dark = TRUE;
        }
        g_free(theme);
    }
    return dark;
}

static void on_theme_changed(GObject *object, GParamSpec *pspec, gpointer data) {
    (void)object;
    (void)pspec;
    WfUi *ui = data;
    gboolean dark = detect_dark();
    if (dark != ui->dark) {
        ui->dark = dark;
        wf_sni_set_dark(ui->sni, dark);
        if (ui->canvas != NULL) {
            gtk_widget_queue_draw(ui->canvas);
        }
    }
}

/* MARK: - Window placement */

static void place_window(WfUi *ui, int x, int y, gboolean have_coords) {
    double total_w = ui->layout.width + 2.0 * ui->margin;
    double total_h = ui->layout.height + 2.0 * ui->margin;
    int win_w = (int)ceil(total_w);
    int win_h = (int)ceil(total_h);
    if (win_w < 1) win_w = 1;
    if (win_h < 1) win_h = 1;
    gtk_window_resize(GTK_WINDOW(ui->window), win_w, win_h);

    GdkDisplay *display = gdk_display_get_default();
    if (display == NULL || !GDK_IS_X11_DISPLAY(display)) {
        /* Wayland does not allow clients to place top-level windows; the
         * compositor decides where the popover appears. */
        return;
    }
    GdkMonitor *monitor = NULL;
    gboolean coords_ok = have_coords && (x != 0 || y != 0);
    if (coords_ok) {
        monitor = gdk_display_get_monitor_at_point(display, x, y);
    }
    if (monitor == NULL) {
        monitor = gdk_display_get_primary_monitor(display);
    }
    if (monitor == NULL) {
        monitor = gdk_display_get_monitor(display, 0);
    }
    GdkRectangle workarea = { 0, 0, 1280, 720 };
    if (monitor != NULL) {
        gdk_monitor_get_workarea(monitor, &workarea);
    }
    int left, top;
    if (coords_ok) {
        left = x + 24 - win_w;
        if (y > workarea.y + workarea.height / 2) {
            top = y - win_h - 8;
        } else {
            top = y + 8;
        }
    } else {
        left = workarea.x + workarea.width - win_w - 8;
        top = workarea.y + 8;
    }
    int min_left = workarea.x + 4;
    int max_left = workarea.x + workarea.width - win_w - 4;
    if (max_left < min_left) max_left = min_left;
    if (left < min_left) left = min_left;
    if (left > max_left) left = max_left;
    int min_top = workarea.y + 4;
    int max_top = workarea.y + workarea.height - win_h - 4;
    if (max_top < min_top) max_top = min_top;
    if (top < min_top) top = min_top;
    if (top > max_top) top = max_top;
    gtk_window_move(GTK_WINDOW(ui->window), left, top);
}

static void cancel_hide_timer(WfUi *ui) {
    if (ui->hide_timer != 0) {
        g_source_remove(ui->hide_timer);
        ui->hide_timer = 0;
    }
}

static void hide_popover(WfUi *ui) {
    cancel_hide_timer(ui);
    if (ui->window != NULL && gtk_widget_get_visible(ui->window)) {
        gtk_widget_hide(ui->window);
    }
    ui->keyboard_nav = FALSE;
    if (ui->hover_ctrl != -1) {
        ui->hover_ctrl = -1;
        if (ui->canvas != NULL) {
            gtk_widget_queue_draw(ui->canvas);
        }
    }
}

static void cancel_fallback_timer(WfUi *ui) {
    if (ui->fallback_timer != 0) {
        g_source_remove(ui->fallback_timer);
        ui->fallback_timer = 0;
    }
}

#ifdef WF_UI_DEBUG_HOOKS
static char *g_test_last_token = NULL;
#endif

static void apply_activation_token(const char *token) {
    if (token == NULL || token[0] == '\0') {
        return;
    }
#ifdef WF_UI_DEBUG_HOOKS
    g_free(g_test_last_token);
    g_test_last_token = g_strdup(token);
#endif
    GdkDisplay *display = gdk_display_get_default();
    if (display == NULL) {
        return;
    }
#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(display)) {
        gdk_wayland_display_set_startup_notification_id(display, token);
    }
#else
    (void)display;
#endif
}

static void show_popover(WfUi *ui, int x, int y, gboolean from_tray,
                         const char *activation_token) {
    if (!ui->initialized || !ui->has_model) {
        if (from_tray) {
            ui->pending_show_from_tray = TRUE;
            ui->pending_x = x;
            ui->pending_y = y;
        }
        return;
    }
    cancel_fallback_timer(ui);
    cancel_hide_timer(ui);
    if (!gtk_widget_get_visible(ui->window)) {
        ui->keyboard_nav = FALSE;
    }
    if (from_tray) {
        ui->anchor_x = x;
        ui->anchor_y = y;
        ui->have_anchor = TRUE;
    }
    gboolean have_coords = from_tray || ui->have_anchor;
    int px = from_tray ? x : ui->anchor_x;
    int py = from_tray ? y : ui->anchor_y;
    place_window(ui, px, py, have_coords);
    apply_activation_token(activation_token);
    gtk_widget_show(ui->window);
    gtk_window_present(GTK_WINDOW(ui->window));
    gtk_widget_queue_draw(ui->canvas);
}

static void activation_show(void) {
    if (g_ui == NULL || !g_ui->initialized || !g_ui->has_model) {
        g_activation_pending = TRUE;
        return;
    }
    cancel_hide_timer(g_ui);
    cancel_fallback_timer(g_ui);
    g_ui->fallback_auto_opened = FALSE;
    g_ui->window_user_used = TRUE;
    if (!gtk_widget_get_visible(g_ui->window)) {
        show_popover(g_ui, 0, 0, FALSE, NULL);
    } else {
        gtk_window_present(GTK_WINDOW(g_ui->window));
        gtk_widget_queue_draw(g_ui->canvas);
    }
    g_pump_wake = TRUE;
}

static gboolean hide_timer_cb(gpointer data) {
    WfUi *ui = data;
    ui->hide_timer = 0;
    if (ui->initialized && ui->tray_available && !ui->no_tray_mode) {
        ui->last_auto_hide_us = g_get_monotonic_time();
        hide_popover(ui);
        g_pump_wake = TRUE;
    }
    return G_SOURCE_REMOVE;
}

static gboolean fallback_timer_cb(gpointer data) {
    WfUi *ui = data;
    ui->fallback_timer = 0;
    if (!ui->initialized || !ui->has_model) {
        return G_SOURCE_REMOVE;
    }
    if (ui->tray_known && !ui->tray_available &&
        !gtk_widget_get_visible(ui->window)) {
        ui->fallback_auto_opened = TRUE;
        ui->window_user_used = FALSE;
        show_popover(ui, 0, 0, FALSE, NULL);
    }
    return G_SOURCE_REMOVE;
}

static void schedule_fallback_show(WfUi *ui) {
    if (!ui->initialized || ui->fallback_timer != 0 ||
        gtk_widget_get_visible(ui->window)) {
        return;
    }
    if (!(ui->tray_known && !ui->tray_available)) {
        return;
    }
    int ms = g_tray_grace_ms;
    if (ms < 1) {
        ms = 1;
    }
    ui->fallback_timer = g_timeout_add((guint)ms, fallback_timer_cb, ui);
}

/* MARK: - Tray callbacks */

static void on_tray_available(void *user, gboolean available) {
    WfUi *ui = user;
    if (ui == NULL) {
        return;
    }
    ui->tray_known = TRUE;
    ui->tray_available = available;
    if (available) {
        cancel_fallback_timer(ui);
        ui->no_tray_mode = FALSE;
        if (ui->initialized && ui->fallback_auto_opened &&
            gtk_widget_get_visible(ui->window) && !ui->window_user_used) {
            /* The window opened only because the tray was missing for the
             * whole grace period and the user never touched it. */
            hide_popover(ui);
        }
        ui->fallback_auto_opened = FALSE;
    } else {
        ui->no_tray_mode = TRUE;
        cancel_hide_timer(ui);
        if (ui->initialized) {
            if (gtk_widget_get_visible(ui->window)) {
                ui->fallback_auto_opened = FALSE;
            } else {
                schedule_fallback_show(ui);
            }
        }
    }
    g_pump_wake = TRUE;
}

static void ui_toggle_from_tray(WfUi *ui, int x, int y, gboolean from_tray,
                                const char *activation_token) {
    if (!ui->initialized) {
        return;
    }
    cancel_fallback_timer(ui);
    if (ui->hide_timer != 0) {
        cancel_hide_timer(ui);
        if (gtk_widget_get_visible(ui->window)) {
            hide_popover(ui);
            return;
        }
    }
    if (gtk_widget_get_visible(ui->window)) {
        hide_popover(ui);
    } else {
        gint64 now = g_get_monotonic_time();
        if (from_tray && ui->last_auto_hide_us != 0 &&
            now - ui->last_auto_hide_us < 400000) {
            /* Focus-out auto-hid the popover because this tray/menu click
             * moved focus away; treat the click as closing, not reopening. */
            ui->last_auto_hide_us = 0;
            return;
        }
        ui->last_auto_hide_us = 0;
        ui->fallback_auto_opened = FALSE;
        ui->window_user_used = TRUE;
        show_popover(ui, x, y, from_tray, activation_token);
    }
}

static void ui_present_from_tray(WfUi *ui, int x, int y, gboolean from_tray,
                                 const char *activation_token) {
    if (!ui->initialized) {
        return;
    }
    cancel_fallback_timer(ui);
    cancel_hide_timer(ui);
    if (!gtk_widget_get_visible(ui->window)) {
        ui->last_auto_hide_us = 0;
        ui->fallback_auto_opened = FALSE;
        ui->window_user_used = TRUE;
        show_popover(ui, x, y, from_tray, activation_token);
    } else {
        apply_activation_token(activation_token);
        gtk_window_present(GTK_WINDOW(ui->window));
    }
}

static void on_sni_activate(void *user, WfSniClickKind kind, int x, int y,
                            const char *activation_token) {
    WfUi *ui = user;
    if (ui == NULL) {
        return;
    }
    g_pump_wake = TRUE;
    if (kind == WF_SNI_CLICK_ACTIVATE) {
        ui_toggle_from_tray(ui, x, y, TRUE, activation_token);
    } else {
        ui_present_from_tray(ui, x, y, TRUE, activation_token);
    }
}

static void on_sni_menu(void *user, int menu_id, const char *activation_token) {
    WfUi *ui = user;
    if (ui == NULL || !ui->initialized) {
        return;
    }
    switch (menu_id) {
        case WF_SNI_MENU_OPEN:
            ui_toggle_from_tray(ui, 0, 0, FALSE, activation_token);
            break;
        case WF_SNI_MENU_SCAN:
            ui->clicks |= WF_CLICK_SCAN;
            g_pump_wake = TRUE;
            break;
        case WF_SNI_MENU_AUTO:
            ui->clicks |= WF_CLICK_AUTO;
            g_pump_wake = TRUE;
            break;
        case WF_SNI_MENU_QUIT:
            ui->clicks |= WF_CLICK_QUIT;
            g_pump_wake = TRUE;
            if (gtk_widget_get_visible(ui->window)) {
                hide_popover(ui);
            }
            break;
        default:
            break;
    }
}

/* MARK: - Layout application */

static int focused_control(const WfUi *ui) {
    if (ui->window == NULL) {
        return -1;
    }
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(ui->window));
    if (focus == NULL) {
        return -1;
    }
    for (int i = 0; i < WF_CTRL_COUNT; i++) {
        if (ui->buttons[i] == focus) {
            return i;
        }
    }
    return -1;
}

static void sync_widgets_from_model(WfUi *ui) {
    WfLayout *l = &ui->layout;
    wf_layout_model(&ui->model, l);
    gboolean live = l->live;
    gboolean has_location = !live && ui->model.permission_button[0] != '\0';
    gtk_widget_set_visible(ui->buttons[WF_CTRL_SCAN], live);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_RECONNECT], live);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_AUTO], live);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_LOCATION], has_location);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_LOGIN], TRUE);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_LOGS], TRUE);
    gtk_widget_set_visible(ui->buttons[WF_CTRL_QUIT], TRUE);

    ui->syncing = TRUE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_AUTO]),
                                 live && ui->model.auto_on);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_LOGIN]),
                                 ui->model.login_on);
    ui->syncing = FALSE;

    AtkObject *acc = gtk_widget_get_accessible(ui->buttons[WF_CTRL_AUTO]);
    if (acc != NULL) {
        const char *caption = live ? ui->model.auto_caption
                                   : "Paused until Location access is allowed";
        atk_object_set_description(acc, caption);
    }
    acc = gtk_widget_get_accessible(ui->buttons[WF_CTRL_LOCATION]);
    if (acc != NULL) {
        const char *name = has_location ? ui->model.permission_button
                                        : "Open Location Settings";
        atk_object_set_name(acc, name);
        gtk_widget_set_tooltip_text(ui->buttons[WF_CTRL_LOCATION], name);
    }

    for (int i = 0; i < WF_CTRL_COUNT; i++) {
        WfRect r;
        if (!wf_control_rect(l, i, &r)) {
            continue;
        }
        int x = (int)lround(r.x + ui->margin);
        int y = (int)lround(r.y + ui->margin);
        int w = (int)lround(r.w);
        int h = (int)lround(r.h);
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        gtk_fixed_move(GTK_FIXED(ui->fixed), ui->buttons[i], x, y);
        gtk_widget_set_size_request(ui->buttons[i], w, h);
    }
    double total_w = l->width + 2.0 * ui->margin;
    double total_h = l->height + 2.0 * ui->margin;
    int wi = (int)ceil(total_w);
    int hi = (int)ceil(total_h);
    if (wi < 1) wi = 1;
    if (hi < 1) hi = 1;
    gtk_widget_set_size_request(ui->canvas, wi, hi);
    gtk_widget_set_size_request(ui->fixed, wi, hi);
    gtk_window_resize(GTK_WINDOW(ui->window), wi, hi);
    gtk_widget_queue_draw(ui->canvas);
}

/* The tray menu mirrors what the popover offers and the app acts on, using
 * only fields already in the UI JSON: permission mode hides both actions,
 * starting ignores clicks, and Wi-Fi off/unavailable drops manual scan
 * requests. */
static gboolean model_is_live(const WfUiModel *m) {
    return m != NULL && strcmp(m->mode, "live") == 0;
}

static gboolean model_is_starting(const WfUiModel *m) {
    if (m == NULL) {
        return FALSE;
    }
    const char *chip = m->chip != NULL ? m->chip : "";
    const char *ssid = m->ssid != NULL ? m->ssid : "";
    return strcmp(chip, "Starting") == 0 || strcmp(ssid, "Starting…") == 0;
}

static gboolean model_scan_enabled(const WfUiModel *m) {
    if (!model_is_live(m) || model_is_starting(m)) {
        return FALSE;
    }
    const char *chip = m->chip != NULL ? m->chip : "";
    const char *ssid = m->ssid != NULL ? m->ssid : "";
    if (strcmp(chip, "Wi-Fi off") == 0 || strcmp(chip, "Wi-Fi unavailable") == 0) {
        return FALSE;
    }
    if (strcmp(ssid, "Wi-Fi is off") == 0 || strcmp(ssid, "Wi-Fi unavailable") == 0) {
        return FALSE;
    }
    return TRUE;
}

static gboolean model_auto_enabled(const WfUiModel *m) {
    return model_is_live(m) && !model_is_starting(m);
}

static void apply_model(WfUi *ui, WfUiModel *incoming) {
    WfUiModel old = ui->model;
    ui->model = *incoming;
    memset(incoming, 0, sizeof(*incoming));
    wf_model_clear(&old);
    ui->has_model = TRUE;

    sync_widgets_from_model(ui);

    const char *title = ui->model.menu_title[0] != '\0' ? ui->model.menu_title : "∞";
    wf_sni_set_title(ui->sni, title);
    wf_sni_set_menu_state(ui->sni, ui->model.auto_on,
                          model_scan_enabled(&ui->model),
                          model_auto_enabled(&ui->model));

    if (g_activation_pending) {
        g_activation_pending = FALSE;
        cancel_hide_timer(ui);
        show_popover(ui, 0, 0, FALSE, NULL);
    }
    if (ui->pending_show_from_tray) {
        ui->pending_show_from_tray = FALSE;
        ui->fallback_auto_opened = FALSE;
        ui->window_user_used = TRUE;
        show_popover(ui, ui->pending_x, ui->pending_y, TRUE, NULL);
    } else if (ui->tray_known && !ui->tray_available) {
        ui->no_tray_mode = TRUE;
        if (!gtk_widget_get_visible(ui->window)) {
            if (ui->fallback_timer == 0) {
                schedule_fallback_show(ui);
            }
        } else {
            place_window(ui, ui->anchor_x, ui->anchor_y, ui->have_anchor);
        }
    } else if (gtk_widget_get_visible(ui->window)) {
        place_window(ui, ui->anchor_x, ui->anchor_y, ui->have_anchor);
    }
}

/* MARK: - Input handlers */

static void queue_redraw(WfUi *ui) {
    if (ui->canvas != NULL) {
        gtk_widget_queue_draw(ui->canvas);
    }
}

static void on_button_clicked(GtkButton *button, gpointer data) {
    (void)button;
    WfUi *ui = g_ui;
    if (ui == NULL || !ui->initialized || ui->syncing) {
        return;
    }
    int ctrl = GPOINTER_TO_INT(data);
    uint32_t bit = 0u;
    switch (ctrl) {
        case WF_CTRL_SCAN: bit = WF_CLICK_SCAN; break;
        case WF_CTRL_RECONNECT: bit = WF_CLICK_RECONNECT; break;
        case WF_CTRL_AUTO: bit = WF_CLICK_AUTO; break;
        case WF_CTRL_LOGIN: bit = WF_CLICK_LOGIN; break;
        case WF_CTRL_LOGS: bit = WF_CLICK_LOGS; break;
        case WF_CTRL_QUIT: bit = WF_CLICK_QUIT; break;
        case WF_CTRL_LOCATION: bit = WF_CLICK_LOCATION_SETTINGS; break;
        default: break;
    }
    if (bit != 0u) {
        ui->clicks |= bit;
        ui->window_user_used = TRUE;
    }
    /* Keep the accessible toggle state at the model value until Blood
     * acknowledges the click with a new model. */
    if (ctrl == WF_CTRL_AUTO) {
        gboolean want = ui->layout.live && ui->model.auto_on;
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_AUTO])) != want) {
            ui->syncing = TRUE;
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_AUTO]), want);
            ui->syncing = FALSE;
        }
    } else if (ctrl == WF_CTRL_LOGIN) {
        gboolean want = ui->model.login_on;
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_LOGIN])) != want) {
            ui->syncing = TRUE;
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ui->buttons[WF_CTRL_LOGIN]), want);
            ui->syncing = FALSE;
        }
    }
    if (ctrl == WF_CTRL_LOGS || ctrl == WF_CTRL_LOCATION) {
        if (ui->tray_available && !ui->no_tray_mode) {
            hide_popover(ui);
        }
    } else if (ctrl == WF_CTRL_QUIT) {
        hide_popover(ui);
    }
    g_pump_wake = TRUE;
}

static gboolean on_button_enter(GtkWidget *widget, GdkEventCrossing *event, gpointer data) {
    (void)widget;
    (void)event;
    WfUi *ui = g_ui;
    if (ui == NULL || !ui->initialized) {
        return FALSE;
    }
    int ctrl = GPOINTER_TO_INT(data);
    if (ui->hover_ctrl != ctrl) {
        ui->hover_ctrl = ctrl;
        queue_redraw(ui);
    }
    return FALSE;
}

static gboolean on_button_leave(GtkWidget *widget, GdkEventCrossing *event, gpointer data) {
    (void)widget;
    (void)event;
    WfUi *ui = g_ui;
    if (ui == NULL || !ui->initialized) {
        return FALSE;
    }
    int ctrl = GPOINTER_TO_INT(data);
    if (ui->hover_ctrl == ctrl) {
        ui->hover_ctrl = -1;
        queue_redraw(ui);
    }
    return FALSE;
}

static gboolean on_button_focus(GtkWidget *widget, GdkEventFocus *event, gpointer data) {
    (void)widget;
    (void)event;
    (void)data;
    if (g_ui != NULL && g_ui->initialized) {
        queue_redraw(g_ui);
    }
    return FALSE;
}

static gboolean on_canvas_draw(GtkWidget *widget, cairo_t *cr, gpointer data) {
    WfUi *ui = data;
    int w = gtk_widget_get_allocated_width(widget);
    int h = gtk_widget_get_allocated_height(widget);
    if (!ui->has_model) {
        if (ui->composited) {
            cairo_save(cr);
            cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            cairo_paint(cr);
            cairo_restore(cr);
        } else {
            cairo_set_source_rgb(cr, ui->dark ? 23.0 / 255.0 : 234.0 / 255.0,
                                 ui->dark ? 31.0 / 255.0 : 243.0 / 255.0,
                                 ui->dark ? 32.0 / 255.0 : 242.0 / 255.0);
            cairo_paint(cr);
        }
        return TRUE;
    }
    if (ui->composited) {
        cairo_save(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    (void)w;
    (void)h;
    WfDrawState state;
    state.hover = ui->hover_ctrl;
    state.focus = ui->keyboard_nav ? focused_control(ui) : -1;
    wf_draw_window(cr, &ui->model, &ui->layout, ui->dark, ui->margin,
                   ui->composited, &state);
    return TRUE;
}

static gboolean on_canvas_press(GtkWidget *widget, GdkEventButton *event, gpointer data) {
    (void)widget;
    WfUi *ui = data;
    if (event->type != GDK_BUTTON_PRESS || event->button != 1) {
        return FALSE;
    }
    g_pump_wake = TRUE;
    ui->window_user_used = TRUE;
    if (ui->composited) {
        double px = event->x;
        double py = event->y;
        if (px < ui->margin || py < ui->margin ||
            px > ui->margin + ui->layout.width ||
            py > ui->margin + ui->layout.height) {
            if (ui->tray_available && !ui->no_tray_mode) {
                hide_popover(ui);
            }
        }
    }
    return FALSE;
}

static gboolean on_window_focus_in(GtkWidget *widget, GdkEventFocus *event, gpointer data) {
    (void)widget;
    (void)event;
    WfUi *ui = data;
    cancel_hide_timer(ui);
    return FALSE;
}

static gboolean on_window_focus_out(GtkWidget *widget, GdkEventFocus *event, gpointer data) {
    (void)widget;
    (void)event;
    WfUi *ui = data;
    if (ui->tray_available && !ui->no_tray_mode &&
        gtk_widget_get_visible(ui->window) && ui->hide_timer == 0) {
        ui->hide_timer = g_timeout_add(150, hide_timer_cb, ui);
    }
    return FALSE;
}

static gboolean on_window_key_press(GtkWidget *widget, GdkEventKey *event, gpointer data) {
    (void)widget;
    WfUi *ui = data;
    g_pump_wake = TRUE;
    if (event->keyval == GDK_KEY_Escape) {
        if (ui->tray_available && !ui->no_tray_mode &&
            gtk_widget_get_visible(ui->window)) {
            hide_popover(ui);
            return TRUE;
        }
    }
    return FALSE;
}

static gboolean on_window_delete(GtkWidget *widget, GdkEvent *event, gpointer data) {
    (void)widget;
    (void)event;
    WfUi *ui = data;
    if (ui->tray_available && !ui->no_tray_mode) {
        hide_popover(ui);
    } else {
        ui->clicks |= WF_CLICK_QUIT;
        g_pump_wake = TRUE;
    }
    return TRUE;
}

static gboolean on_window_scroll(GtkWidget *widget, GdkEventScroll *event, gpointer data) {
    (void)widget;
    (void)event;
    (void)data;
    /* The popover is not scrollable; keep the event from doing anything. */
    return FALSE;
}

static GdkFilterReturn ui_event_filter(GdkXEvent *xevent, GdkEvent *event, gpointer data) {
    (void)xevent;
    (void)data;
    if (event != NULL) {
        switch (event->type) {
            case GDK_BUTTON_PRESS:
            case GDK_BUTTON_RELEASE:
                g_pump_wake = TRUE;
                if (g_ui != NULL && g_ui->initialized &&
                    gtk_widget_get_visible(g_ui->window)) {
                    g_ui->window_user_used = TRUE;
                }
                if (event->type == GDK_BUTTON_PRESS && g_ui != NULL &&
                    g_ui->initialized && g_ui->keyboard_nav) {
                    g_ui->keyboard_nav = FALSE;
                    if (g_ui->canvas != NULL) {
                        gtk_widget_queue_draw(g_ui->canvas);
                    }
                }
                break;
            case GDK_KEY_PRESS:
                g_pump_wake = TRUE;
                if (g_ui != NULL && g_ui->initialized &&
                    gtk_widget_get_visible(g_ui->window)) {
                    g_ui->window_user_used = TRUE;
                }
                if (g_ui != NULL && g_ui->initialized && !g_ui->keyboard_nav) {
                    g_ui->keyboard_nav = TRUE;
                    if (g_ui->canvas != NULL) {
                        gtk_widget_queue_draw(g_ui->canvas);
                    }
                }
                break;
            default:
                break;
        }
    }
    return GDK_FILTER_CONTINUE;
}

/* MARK: - Widget construction */

static void install_css(void) {
    GtkCssProvider *provider = gtk_css_provider_new();
    static const char css[] =
        "window.wf-popover { background-color: transparent; }\n"
        "button.wf-control { background: none; background-image: none; border: none;"
        " border-radius: 0; box-shadow: none; padding: 0; margin: 0;"
        " min-width: 0; min-height: 0; outline: none; -gtk-icon-shadow: none;"
        " text-shadow: none; }\n"
        "button.wf-control:hover, button.wf-control:active,"
        " button.wf-control:checked, button.wf-control:focus {"
        " background: none; background-image: none; border: none; box-shadow: none; }\n";
    gtk_css_provider_load_from_data(provider, css, -1, NULL);
    GdkScreen *screen = gdk_screen_get_default();
    if (screen != NULL) {
        gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(provider),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(provider);
}

static void update_visual(WfUi *ui) {
    GdkScreen *screen = gtk_widget_get_screen(ui->window);
    GdkVisual *rgba = screen != NULL ? gdk_screen_get_rgba_visual(screen) : NULL;
    gboolean composited = screen != NULL && gdk_screen_is_composited(screen) && rgba != NULL;
    ui->composited = composited;
    ui->margin = composited ? WF_LIVE_MARGIN : 0.0;
    if (composited && !gtk_widget_get_realized(ui->window)) {
        gtk_widget_set_visual(ui->window, rgba);
    }
    gtk_widget_set_app_paintable(ui->window, TRUE);
}

static void on_screen_changed(GtkWidget *widget, GdkScreen *old_screen, gpointer data) {
    (void)widget;
    (void)old_screen;
    WfUi *ui = data;
    if (!gtk_widget_get_realized(ui->window)) {
        update_visual(ui);
    }
}

static GtkWidget *make_control(WfUi *ui, int ctrl, const char *name,
                               const char *tooltip, gboolean toggle) {
    GtkWidget *button = toggle ? gtk_toggle_button_new() : gtk_button_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(button), "wf-control");
    gtk_widget_set_can_focus(button, TRUE);
    gtk_widget_set_receives_default(button, FALSE);
    gtk_widget_add_events(button, GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK |
                                      GDK_FOCUS_CHANGE_MASK);
    gtk_widget_set_tooltip_text(button, tooltip);
    AtkObject *acc = gtk_widget_get_accessible(button);
    if (acc != NULL) {
        atk_object_set_name(acc, name);
    }
    g_signal_connect(button, "clicked", G_CALLBACK(on_button_clicked),
                     GINT_TO_POINTER(ctrl));
    g_signal_connect(button, "enter-notify-event", G_CALLBACK(on_button_enter),
                     GINT_TO_POINTER(ctrl));
    g_signal_connect(button, "leave-notify-event", G_CALLBACK(on_button_leave),
                     GINT_TO_POINTER(ctrl));
    g_signal_connect(button, "focus-in-event", G_CALLBACK(on_button_focus), NULL);
    g_signal_connect(button, "focus-out-event", G_CALLBACK(on_button_focus), NULL);
    gtk_fixed_put(GTK_FIXED(ui->fixed), button, 0, 0);
    gtk_widget_show(button);
    ui->buttons[ctrl] = button;
    return button;
}

void wf_ui_init(void) {
    if (g_ui != NULL && g_ui->initialized) {
        return;
    }
    if (!g_gtk_ready) {
        if (!gtk_init_check(NULL, NULL)) {
            print_no_display();
            g_display_failed = TRUE;
            return;
        }
        g_gtk_ready = TRUE;
        wf_draw_init();
    }
    WfUi *ui = g_new0(WfUi, 1);
    g_ui = ui;
    wf_model_init(&ui->model);
    ui->hover_ctrl = -1;
    ui->dark = detect_dark();

    GtkSettings *settings = gtk_settings_get_default();
    if (settings != NULL) {
        g_signal_connect(settings, "notify::gtk-theme-name",
                         G_CALLBACK(on_theme_changed), ui);
        g_signal_connect(settings, "notify::gtk-application-prefer-dark-theme",
                         G_CALLBACK(on_theme_changed), ui);
        ui->settings_connected = TRUE;
    }

    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    ui->window = window;
    gtk_style_context_add_class(gtk_widget_get_style_context(window), "wf-popover");
    gtk_window_set_title(GTK_WINDOW(window), "Whyfy");
    gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_skip_taskbar_hint(GTK_WINDOW(window), TRUE);
    gtk_window_set_skip_pager_hint(GTK_WINDOW(window), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(window), GDK_WINDOW_TYPE_HINT_UTILITY);
    gtk_window_set_keep_above(GTK_WINDOW(window), TRUE);
    gtk_window_set_accept_focus(GTK_WINDOW(window), TRUE);
    gtk_window_set_focus_on_map(GTK_WINDOW(window), TRUE);
    gtk_widget_add_events(window, GDK_KEY_PRESS_MASK | GDK_FOCUS_CHANGE_MASK);

    install_css();
    gtk_widget_set_app_paintable(window, TRUE);
    update_visual(ui);

    ui->fixed = gtk_fixed_new();
    gtk_container_add(GTK_CONTAINER(window), ui->fixed);
    ui->canvas = gtk_drawing_area_new();
    gtk_widget_add_events(ui->canvas, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);
    gtk_fixed_put(GTK_FIXED(ui->fixed), ui->canvas, 0, 0);
    gtk_widget_show(ui->canvas);
    gtk_widget_show(ui->fixed);
    g_signal_connect(ui->canvas, "draw", G_CALLBACK(on_canvas_draw), ui);
    g_signal_connect(ui->canvas, "button-press-event", G_CALLBACK(on_canvas_press), ui);

    make_control(ui, WF_CTRL_SCAN, "Scan now", "Scan now: refresh nearby networks", FALSE);
    make_control(ui, WF_CTRL_RECONNECT, "Reconnect", "Reconnect: join strongest saved network", FALSE);
    make_control(ui, WF_CTRL_AUTO, "Auto switch", "Auto switch", TRUE);
    make_control(ui, WF_CTRL_LOCATION, "Open Location Settings", "Open Location Settings", FALSE);
    make_control(ui, WF_CTRL_LOGIN, "Start at login", "Start at login", TRUE);
    make_control(ui, WF_CTRL_LOGS, "Open logs", "Open logs", FALSE);
    make_control(ui, WF_CTRL_QUIT, "Quit Whyfy", "Quit Whyfy", FALSE);

    g_signal_connect(window, "focus-in-event", G_CALLBACK(on_window_focus_in), ui);
    g_signal_connect(window, "focus-out-event", G_CALLBACK(on_window_focus_out), ui);
    g_signal_connect(window, "key-press-event", G_CALLBACK(on_window_key_press), ui);
    g_signal_connect(window, "delete-event", G_CALLBACK(on_window_delete), ui);
    g_signal_connect(window, "scroll-event", G_CALLBACK(on_window_scroll), ui);
    g_signal_connect(window, "screen-changed", G_CALLBACK(on_screen_changed), ui);

    if (!g_filter_installed) {
        gdk_window_add_filter(NULL, ui_event_filter, NULL);
        g_filter_installed = TRUE;
    }

    gtk_widget_realize(window);
    gtk_window_set_title(GTK_WINDOW(window), "Whyfy");

    GError *error = NULL;
    ui->bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (ui->bus != NULL) {
        ui->sni = wf_sni_new(ui->bus, on_tray_available, on_sni_activate, on_sni_menu, ui);
    }
    if (error != NULL) {
        g_error_free(error);
    }
    if (ui->sni != NULL) {
        wf_sni_set_dark(ui->sni, ui->dark);
        wf_sni_set_title(ui->sni, "∞");
    } else {
        on_tray_available(ui, FALSE);
    }
    ui->initialized = TRUE;
}

/* MARK: - Contract entry points */

void wf_ui_update(const uint8_t *json, uint64_t len) {
    if (g_ui == NULL || !g_ui->initialized || json == NULL || len == 0) {
        return;
    }
    if (len > (uint64_t)G_MAXSIZE) {
        return;
    }
    WfUiModel parsed;
    if (!wf_model_parse(json, (size_t)len, &parsed)) {
        return;
    }
    apply_model(g_ui, &parsed);
}

uint32_t wf_ui_take_clicks(void) {
    if (g_ui == NULL || !g_ui->initialized) {
        return 0u;
    }
    uint32_t clicks = g_ui->clicks;
    g_ui->clicks = 0u;
    return clicks;
}

int32_t wf_ui_is_open(void) {
    if (g_ui == NULL || !g_ui->initialized || g_ui->window == NULL) {
        return 0;
    }
    return gtk_widget_get_visible(g_ui->window) ? 1 : 0;
}

/* MARK: - Event-driven pump */

static void drain_context(GMainContext *ctx) {
    GPollFD fds[256];
    for (int i = 0; i < 64; i++) {
        gint priority = 0;
        g_main_context_prepare(ctx, &priority);
        gint timeout_ms = -1;
        gint nfds = g_main_context_query(ctx, priority, &timeout_ms, fds, 256);
        if (nfds > 256) {
            break;
        }
        if (nfds > 0) {
            g_poll(fds, (guint)nfds, 0);
        }
        if (timeout_ms > 0 && nfds == 0) {
            break;
        }
        if (!g_main_context_check(ctx, priority, fds, nfds)) {
            break;
        }
        g_main_context_dispatch(ctx);
        if (g_pump_wake) {
            break;
        }
    }
}

void wf_ui_pump(double seconds) {
    if (!(seconds > 0.0)) {
        return;
    }
    if (seconds > 1.0e9) {
        seconds = 1.0e9;
    }
    if (g_display_failed || g_ui == NULL || !g_ui->initialized) {
        sleep_seconds(seconds);
        return;
    }
    gint64 deadline = g_get_monotonic_time() + (gint64)(seconds * 1.0e6);
    g_pump_wake = FALSE;
    GMainContext *ctx = g_main_context_default();
    if (!g_main_context_acquire(ctx)) {
        sleep_seconds(seconds);
        return;
    }
    GPollFD fds[256];
    while (TRUE) {
        gint64 now = g_get_monotonic_time();
        if (now >= deadline) {
            drain_context(ctx);
            break;
        }
        gint priority = 0;
        g_main_context_prepare(ctx, &priority);
        gint timeout_ms = -1;
        gint nfds = g_main_context_query(ctx, priority, &timeout_ms, fds, 256);
        if (nfds > 256) {
            /* Unusual; fall back to short sleeps while servicing events. */
            g_main_context_release(ctx);
            double remaining = (double)(deadline - now) / 1.0e6;
            while (remaining > 0.0 && !g_pump_wake) {
                double slice = remaining < 0.02 ? remaining : 0.02;
                sleep_seconds(slice);
                remaining -= slice;
                if (!g_main_context_acquire(ctx)) {
                    break;
                }
                while (g_main_context_iteration(ctx, FALSE)) {
                    if (g_pump_wake) break;
                }
                g_main_context_release(ctx);
            }
            GdkDisplay *disp = gdk_display_get_default();
            if (disp != NULL) gdk_display_flush(disp);
            return;
        }
        gint64 remaining_us = deadline - now;
        if (remaining_us < 0) remaining_us = 0;
        gint remaining_ms = (gint)((remaining_us + 999) / 1000);
        gint wait_ms;
        if (timeout_ms < 0 || timeout_ms > remaining_ms) {
            wait_ms = remaining_ms;
        } else {
            wait_ms = timeout_ms;
        }
        if (wait_ms < 0) wait_ms = 0;
        if (nfds > 0) {
            g_poll(fds, (guint)nfds, wait_ms);
        } else if (wait_ms > 0) {
            g_usleep((gulong)wait_ms * 1000ul);
        }
        if (g_main_context_check(ctx, priority, fds, nfds)) {
            g_main_context_dispatch(ctx);
            if (g_pump_wake) {
                break;
            }
        }
    }
    g_main_context_release(ctx);
    GdkDisplay *display = gdk_display_get_default();
    if (display != NULL) {
        gdk_display_flush(display);
    }
}

/* MARK: - Debug/test hooks */

#ifdef WF_UI_DEBUG_HOOKS

static gboolean ensure_gtk_for_tests(void) {
    if (!g_gtk_ready) {
        if (!gtk_init_check(NULL, NULL)) {
            return FALSE;
        }
        g_gtk_ready = TRUE;
        wf_draw_init();
    }
    return TRUE;
}

int wf_ui_test_render_png(const uint8_t *json, uint64_t len, const char *path,
                          int dark, int scale, int margin) {
    if (!ensure_gtk_for_tests() || json == NULL || path == NULL) {
        return 1;
    }
    if (scale < 1) scale = 1;
    if (margin < 0) margin = 0;
    WfUiModel model;
    if (!wf_model_parse(json, (size_t)len, &model)) {
        return 2;
    }
    WfLayout layout;
    wf_layout_model(&model, &layout);
    double total_w = layout.width + 2.0 * (double)margin;
    double total_h = layout.height + 2.0 * (double)margin;
    int pw = (int)ceil(total_w * (double)scale);
    int ph = (int)ceil(total_h * (double)scale);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        wf_model_clear(&model);
        return 3;
    }
    cairo_t *cr = cairo_create(surface);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, (double)scale, (double)scale);
    wf_draw_window(cr, &model, &layout, dark ? 1 : 0, (double)margin, TRUE, NULL);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_status_t st = cairo_surface_write_to_png(surface, path);
    cairo_surface_destroy(surface);
    wf_model_clear(&model);
    return st == CAIRO_STATUS_SUCCESS ? 0 : 4;
}

int wf_ui_test_control_rect(int ctrl, double *x, double *y, double *w, double *h) {
    if (g_ui == NULL || !g_ui->initialized || !g_ui->has_model) {
        return 0;
    }
    WfRect r;
    if (!wf_control_rect(&g_ui->layout, ctrl, &r)) {
        return 0;
    }
    if (x != NULL) *x = r.x + g_ui->margin;
    if (y != NULL) *y = r.y + g_ui->margin;
    if (w != NULL) *w = r.w;
    if (h != NULL) *h = r.h;
    return 1;
}

int wf_ui_test_theme_dark(void) {
    if (g_ui != NULL && g_ui->initialized) {
        return g_ui->dark ? 1 : 0;
    }
    return detect_dark() ? 1 : 0;
}

void *wf_ui_test_window(void) {
    return (g_ui != NULL) ? (void *)g_ui->window : NULL;
}

void *wf_ui_test_control(int ctrl) {
    if (g_ui == NULL || ctrl < 0 || ctrl >= WF_CTRL_COUNT) {
        return NULL;
    }
    return (void *)g_ui->buttons[ctrl];
}

int wf_ui_test_has_model(void) {
    return (g_ui != NULL && g_ui->has_model) ? 1 : 0;
}

int wf_ui_test_tray_state(void) {
    if (g_ui == NULL || !g_ui->tray_known) {
        return 0;
    }
    return g_ui->tray_available ? 2 : 1;
}

int wf_ui_test_no_tray_mode(void) {
    return (g_ui != NULL && g_ui->no_tray_mode) ? 1 : 0;
}

int wf_ui_test_model_rows(void) {
    if (g_ui == NULL || !g_ui->has_model || g_ui->model.rows == NULL) {
        return 0;
    }
    return (int)g_ui->model.rows->len;
}

void wf_ui_test_set_tray_grace_ms(int ms) {
    if (ms < 1) {
        ms = 1;
    }
    g_tray_grace_ms = ms;
}

int wf_ui_test_tray_grace_ms(void) {
    return g_tray_grace_ms;
}

const char *wf_ui_test_last_activation_token(void) {
    return g_test_last_token;
}

int wf_ui_test_is_wayland(void) {
    GdkDisplay *display = gdk_display_get_default();
    if (display == NULL) {
        return 0;
    }
#ifdef GDK_WINDOWING_WAYLAND
    return GDK_IS_WAYLAND_DISPLAY(display) ? 1 : 0;
#else
    return 0;
#endif
}

int wf_ui_test_model_spark(void) {
    if (g_ui == NULL || !g_ui->has_model || g_ui->model.spark == NULL) {
        return 0;
    }
    return (int)g_ui->model.spark->len;
}

#endif
