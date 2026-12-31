/* StatusNotifierItem implementation over GLib/GIO D-Bus.
 *
 * The item owns org.kde.StatusNotifierItem-<pid>-1, exports
 * /StatusNotifierItem with org.kde.StatusNotifierItem and registers with
 * org.kde.StatusNotifierWatcher when a host is present. No tray host means
 * no availability, and the UI falls back to a visible window.
 */
#include "ui_sni.h"
#include "ui_internal.h"

#include <string.h>
#include <unistd.h>

#define WF_SNI_PATH "/StatusNotifierItem"
#define WF_SNI_IFACE "org.kde.StatusNotifierItem"
#define WF_MENU_PATH "/MenuBar"
#define WF_MENU_IFACE "com.canonical.dbusmenu"
#define WF_WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define WF_WATCHER_PATH "/StatusNotifierWatcher"
#define WF_WATCHER_IFACE "org.kde.StatusNotifierWatcher"

typedef struct WfSni {
    GDBusConnection *conn;
    WfSniTrayFn on_tray;
    WfSniActivateFn on_activate;
    WfSniMenuFn on_menu;
    void *user;
    GDBusNodeInfo *node;
    guint reg_id;
    GDBusNodeInfo *menu_node;
    guint menu_reg_id;
    guint own_id;
    guint watch_id;
    guint prop_sub;
    guint host_sub;
    char *bus_name;
    char *title;
    char *activation_token;
    gboolean dark;
    gboolean name_owned;
    gboolean watcher_present;
    gboolean host_known;
    gboolean host_registered;
    gboolean register_pending;
    gboolean registered;
    gboolean available;
    gboolean available_known;
    gboolean auto_on;
    gboolean scan_enabled;
    gboolean auto_enabled;
    guint32 menu_revision;
    guint register_retry_timer;
    guint register_retry_ms;
    guint host_retry_timer;
    guint host_retry_ms;
} WfSni;

static const char sni_xml[] =
    "<node>"
    " <interface name='org.kde.StatusNotifierItem'>"
    "  <property name='Category' type='s' access='read'/>"
    "  <property name='Id' type='s' access='read'/>"
    "  <property name='Title' type='s' access='read'/>"
    "  <property name='Status' type='s' access='read'/>"
    "  <property name='WindowId' type='i' access='read'/>"
    "  <property name='IconThemePath' type='s' access='read'/>"
    "  <property name='IconName' type='s' access='read'/>"
    "  <property name='IconPixmap' type='a(iiay)' access='read'/>"
    "  <property name='OverlayIconName' type='s' access='read'/>"
    "  <property name='OverlayIconPixmap' type='a(iiay)' access='read'/>"
    "  <property name='AttentionIconName' type='s' access='read'/>"
    "  <property name='AttentionIconPixmap' type='a(iiay)' access='read'/>"
    "  <property name='AttentionMovieName' type='s' access='read'/>"
    "  <property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "  <property name='ItemIsMenu' type='b' access='read'/>"
    "  <property name='Menu' type='o' access='read'/>"
    "  <method name='ContextMenu'>"
    "   <arg name='x' type='i' direction='in'/>"
    "   <arg name='y' type='i' direction='in'/>"
    "  </method>"
    "  <method name='ProvideXdgActivationToken'>"
    "   <arg name='token' type='s' direction='in'/>"
    "  </method>"
    "  <method name='Activate'>"
    "   <arg name='x' type='i' direction='in'/>"
    "   <arg name='y' type='i' direction='in'/>"
    "  </method>"
    "  <method name='SecondaryActivate'>"
    "   <arg name='x' type='i' direction='in'/>"
    "   <arg name='y' type='i' direction='in'/>"
    "  </method>"
    "  <method name='Scroll'>"
    "   <arg name='delta' type='i' direction='in'/>"
    "   <arg name='orientation' type='s' direction='in'/>"
    "  </method>"
    "  <signal name='NewTitle'/>"
    "  <signal name='NewIcon'/>"
    "  <signal name='NewAttentionIcon'/>"
    "  <signal name='NewOverlayIcon'/>"
    "  <signal name='NewToolTip'/>"
    "  <signal name='NewStatus'>"
    "   <arg name='status' type='s'/>"
    "  </signal>"
    " </interface>"
    "</node>";

static GVariant *build_pixmaps(gboolean dark, gboolean empty) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a(iiay)"));
    if (!empty) {
        static const int sizes[] = { 16, 22, 24, 32, 48 };
        for (size_t i = 0; i < G_N_ELEMENTS(sizes); i++) {
            int sz = sizes[i];
            cairo_surface_t *surf = wf_draw_status_icon(sz, dark);
            cairo_surface_flush(surf);
            int sw = cairo_image_surface_get_width(surf);
            int sh = cairo_image_surface_get_height(surf);
            int stride = cairo_image_surface_get_stride(surf);
            const unsigned char *src = cairo_image_surface_get_data(surf);
            guint8 *out = g_malloc((gsize)sw * (gsize)sh * 4u);
            for (int y = 0; y < sh; y++) {
                const guint32 *row = (const guint32 *)(const void *)(src + y * stride);
                for (int x = 0; x < sw; x++) {
                    guint32 px = row[x];
                    guint32 a = (px >> 24) & 0xFFu;
                    guint32 r = (px >> 16) & 0xFFu;
                    guint32 g = (px >> 8) & 0xFFu;
                    guint32 b = px & 0xFFu;
                    if (a > 0u && a < 255u) {
                        r = (r * 255u + a / 2u) / a;
                        g = (g * 255u + a / 2u) / a;
                        b = (b * 255u + a / 2u) / a;
                        if (r > 255u) r = 255u;
                        if (g > 255u) g = 255u;
                        if (b > 255u) b = 255u;
                    }
                    guint8 *dst = out + ((gsize)y * (gsize)sw + (gsize)x) * 4u;
                    /* Network byte order ARGB32. */
                    dst[0] = (guint8)a;
                    dst[1] = (guint8)r;
                    dst[2] = (guint8)g;
                    dst[3] = (guint8)b;
                }
            }
            cairo_surface_destroy(surf);
            GBytes *bytes = g_bytes_new_take(out, (gsize)sw * (gsize)sh * 4u);
            GVariant *ay = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE("ay"), bytes, TRUE));
            g_bytes_unref(bytes);
            g_variant_builder_add(&b, "(ii@ay)", sw, sh, ay);
            g_variant_unref(ay);
        }
    }
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static char *escape_markup(const char *text) {
    GString *out = g_string_new(NULL);
    if (text != NULL) {
        for (const char *p = text; *p != '\0'; p++) {
            switch (*p) {
                case '&': g_string_append(out, "&amp;"); break;
                case '<': g_string_append(out, "&lt;"); break;
                case '>': g_string_append(out, "&gt;"); break;
                case '"': g_string_append(out, "&quot;"); break;
                case '\'': g_string_append(out, "&#39;"); break;
                default: g_string_append_c(out, *p); break;
            }
        }
    }
    return g_string_free(out, FALSE);
}

static GVariant *build_tooltip(WfSni *sni) {
    GVariant *pix = build_pixmaps(sni->dark, FALSE);
    char *desc = escape_markup(sni->title != NULL ? sni->title : "");
    GVariant *v = g_variant_new("(s@a(iiay)ss)", "", pix, "Whyfy", desc);
    g_free(desc);
    g_variant_unref(pix);
    return g_variant_ref_sink(v);
}

static GVariant *get_property_cb(GDBusConnection *conn, const char *sender,
                                 const char *object_path, const char *interface_name,
                                 const char *property_name, GError **error,
                                 gpointer user_data) {
    (void)conn;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    WfSni *sni = user_data;
    if (strcmp(property_name, "Category") == 0) return g_variant_new_string("ApplicationStatus");
    if (strcmp(property_name, "Id") == 0) return g_variant_new_string("whyfy");
    if (strcmp(property_name, "Title") == 0) return g_variant_new_string(sni->title != NULL ? sni->title : "");
    if (strcmp(property_name, "Status") == 0) return g_variant_new_string("Active");
    if (strcmp(property_name, "WindowId") == 0) return g_variant_new_int32(0);
    if (strcmp(property_name, "IconThemePath") == 0) return g_variant_new_string("");
    if (strcmp(property_name, "IconName") == 0) return g_variant_new_string("");
    if (strcmp(property_name, "IconPixmap") == 0) return build_pixmaps(sni->dark, FALSE);
    if (strcmp(property_name, "OverlayIconName") == 0) return g_variant_new_string("");
    if (strcmp(property_name, "OverlayIconPixmap") == 0) return build_pixmaps(sni->dark, TRUE);
    if (strcmp(property_name, "AttentionIconName") == 0) return g_variant_new_string("");
    if (strcmp(property_name, "AttentionIconPixmap") == 0) return build_pixmaps(sni->dark, TRUE);
    if (strcmp(property_name, "AttentionMovieName") == 0) return g_variant_new_string("");
    if (strcmp(property_name, "ToolTip") == 0) return build_tooltip(sni);
    if (strcmp(property_name, "ItemIsMenu") == 0) return g_variant_new_boolean(FALSE);
    if (strcmp(property_name, "Menu") == 0) return g_variant_new_object_path(WF_MENU_PATH);
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
                "Unknown property %s", property_name);
    return NULL;
}

static const char menu_xml[] =
    "<node>"
    " <interface name='com.canonical.dbusmenu'>"
    "  <property name='Version' type='u' access='read'/>"
    "  <property name='TextDirection' type='s' access='read'/>"
    "  <property name='Status' type='s' access='read'/>"
    "  <property name='IconThemePath' type='as' access='read'/>"
    "  <method name='GetLayout'>"
    "   <arg name='parentId' type='i' direction='in'/>"
    "   <arg name='recursionDepth' type='i' direction='in'/>"
    "   <arg name='propertyNames' type='as' direction='in'/>"
    "   <arg name='revision' type='u' direction='out'/>"
    "   <arg name='layout' type='(ia{sv}av)' direction='out'/>"
    "  </method>"
    "  <method name='GetGroupProperties'>"
    "   <arg name='ids' type='ai' direction='in'/>"
    "   <arg name='propertyNames' type='as' direction='in'/>"
    "   <arg name='properties' type='a(ia{sv})' direction='out'/>"
    "  </method>"
    "  <method name='GetProperty'>"
    "   <arg name='id' type='i' direction='in'/>"
    "   <arg name='name' type='s' direction='in'/>"
    "   <arg name='value' type='v' direction='out'/>"
    "  </method>"
    "  <method name='Event'>"
    "   <arg name='id' type='i' direction='in'/>"
    "   <arg name='eventId' type='s' direction='in'/>"
    "   <arg name='data' type='v' direction='in'/>"
    "   <arg name='timestamp' type='u' direction='in'/>"
    "  </method>"
    "  <method name='EventGroup'>"
    "   <arg name='events' type='a(isvu)' direction='in'/>"
    "   <arg name='idErrors' type='ai' direction='out'/>"
    "  </method>"
    "  <method name='AboutToShow'>"
    "   <arg name='id' type='i' direction='in'/>"
    "   <arg name='needUpdate' type='b' direction='out'/>"
    "  </method>"
    "  <method name='AboutToShowGroup'>"
    "   <arg name='ids' type='ai' direction='in'/>"
    "   <arg name='updatesNeeded' type='ai' direction='out'/>"
    "   <arg name='idErrors' type='ai' direction='out'/>"
    "  </method>"
    "  <signal name='ItemsPropertiesUpdated'>"
    "   <arg name='updatedProps' type='a(ia{sv})' direction='out'/>"
    "   <arg name='removedProps' type='a(ias)' direction='out'/>"
    "  </signal>"
    "  <signal name='LayoutUpdated'>"
    "   <arg name='revision' type='u' direction='out'/>"
    "   <arg name='parent' type='i' direction='out'/>"
    "  </signal>"
    "  <signal name='ItemActivationRequested'>"
    "   <arg name='id' type='i' direction='out'/>"
    "   <arg name='timestamp' type='u' direction='out'/>"
    "  </signal>"
    " </interface>"
    "</node>";

static const char *menu_label(int id) {
    switch (id) {
        case WF_SNI_MENU_OPEN: return "Open Whyfy";
        case WF_SNI_MENU_SCAN: return "Scan now";
        case WF_SNI_MENU_AUTO: return "Auto switch";
        case WF_SNI_MENU_QUIT: return "Quit";
        default: return "";
    }
}

static gboolean menu_id_valid(int id) {
    return id >= 0 && id <= WF_SNI_MENU_QUIT;
}

static gboolean menu_item_enabled(const WfSni *sni, int id) {
    if (id == WF_SNI_MENU_SCAN) {
        return sni->scan_enabled;
    }
    if (id == WF_SNI_MENU_AUTO) {
        return sni->auto_enabled;
    }
    return id >= WF_SNI_MENU_OPEN && id <= WF_SNI_MENU_QUIT;
}

/* Returns a floating a{sv} variant with all properties for a menu item. */
static GVariant *menu_props(WfSni *sni, int id) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    if (id == 0) {
        g_variant_builder_add(&b, "{sv}", "children-display", g_variant_new_string("submenu"));
        g_variant_builder_add(&b, "{sv}", "type", g_variant_new_string("standard"));
        g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b, "{sv}", "enabled", g_variant_new_boolean(TRUE));
    } else if (id >= WF_SNI_MENU_OPEN && id <= WF_SNI_MENU_QUIT) {
        g_variant_builder_add(&b, "{sv}", "label", g_variant_new_string(menu_label(id)));
        g_variant_builder_add(&b, "{sv}", "type", g_variant_new_string("standard"));
        g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(TRUE));
        g_variant_builder_add(&b, "{sv}", "enabled",
                              g_variant_new_boolean(menu_item_enabled(sni, id)));
        if (id == WF_SNI_MENU_AUTO) {
            g_variant_builder_add(&b, "{sv}", "toggle-type", g_variant_new_string("checkmark"));
            gboolean checked = sni->auto_enabled && sni->auto_on;
            g_variant_builder_add(&b, "{sv}", "toggle-state",
                                  g_variant_new_int32(checked ? 1 : 0));
        }
    } else {
        g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(FALSE));
        g_variant_builder_add(&b, "{sv}", "enabled", g_variant_new_boolean(FALSE));
    }
    return g_variant_builder_end(&b);
}

/* Returns a floating layout node (ia{sv}av). */
static GVariant *build_menu_node(WfSni *sni, int id, int depth) {
    GVariantBuilder children;
    g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
    if (id == 0 && depth != 0) {
        int child_depth = depth < 0 ? -1 : depth - 1;
        for (int cid = WF_SNI_MENU_OPEN; cid <= WF_SNI_MENU_QUIT; cid++) {
            GVariant *child = build_menu_node(sni, cid, child_depth);
            g_variant_builder_add_value(&children, g_variant_new_variant(child));
        }
    }
    GVariant *children_v = g_variant_builder_end(&children);
    GVariant *props = menu_props(sni, id);
    return g_variant_new("(i@a{sv}@av)", id, props, children_v);
}

static char *take_activation_token(WfSni *sni);

static void menu_dispatch_click(WfSni *sni, int id) {
    if (!menu_item_enabled(sni, id)) {
        return;
    }
    char *token = take_activation_token(sni);
    if (id >= WF_SNI_MENU_OPEN && id <= WF_SNI_MENU_QUIT && sni->on_menu != NULL) {
        sni->on_menu(sni->user, id, token);
    }
    g_free(token);
}

static void menu_handle_event(WfSni *sni, int id, const char *event_id) {
    if (event_id != NULL && strcmp(event_id, "clicked") == 0) {
        menu_dispatch_click(sni, id);
    }
}

static GVariant *menu_get_property_cb(GDBusConnection *conn, const char *sender,
                                      const char *object_path, const char *interface_name,
                                      const char *property_name, GError **error,
                                      gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name; (void)user_data;
    if (strcmp(property_name, "Version") == 0) return g_variant_new_uint32(3);
    if (strcmp(property_name, "TextDirection") == 0) return g_variant_new_string("ltr");
    if (strcmp(property_name, "Status") == 0) return g_variant_new_string("normal");
    if (strcmp(property_name, "IconThemePath") == 0) return g_variant_new_strv(NULL, 0);
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
                "Unknown property %s", property_name);
    return NULL;
}

static void menu_method_call_cb(GDBusConnection *conn, const char *sender,
                                const char *object_path, const char *interface_name,
                                const char *method_name, GVariant *parameters,
                                GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name;
    WfSni *sni = user_data;
    if (strcmp(method_name, "GetLayout") == 0) {
        gint32 parent = 0, depth = -1;
        GVariant *names = NULL;
        g_variant_get(parameters, "(ii@as)", &parent, &depth, &names);
        if (names != NULL) g_variant_unref(names);
        if (!menu_id_valid(parent)) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.InvalidArgs", "Unknown menu id");
            return;
        }
        GVariant *node = build_menu_node(sni, parent, depth);
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(u@(ia{sv}av))", sni->menu_revision, node));
        return;
    }
    if (strcmp(method_name, "GetGroupProperties") == 0) {
        GVariant *ids = NULL, *names = NULL;
        g_variant_get(parameters, "(@ai@as)", &ids, &names);
        if (names != NULL) g_variant_unref(names);
        GVariantBuilder out;
        g_variant_builder_init(&out, G_VARIANT_TYPE("a(ia{sv})"));
        GVariantIter it;
        g_variant_iter_init(&it, ids);
        gint32 id = 0;
        while (g_variant_iter_next(&it, "i", &id)) {
            if (!menu_id_valid(id)) continue;
            GVariant *props = menu_props(sni, id);
            g_variant_builder_add_value(&out, g_variant_new("(i@a{sv})", id, props));
        }
        if (ids != NULL) g_variant_unref(ids);
        GVariant *arr = g_variant_builder_end(&out);
        g_dbus_method_invocation_return_value(invocation,
                                              g_variant_new("(@a(ia{sv}))", arr));
        return;
    }
    if (strcmp(method_name, "GetProperty") == 0) {
        gint32 id = 0;
        const char *prop = NULL;
        g_variant_get(parameters, "(i&s)", &id, &prop);
        if (!menu_id_valid(id)) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.InvalidArgs", "Unknown menu id");
            return;
        }
        GVariant *props = g_variant_ref_sink(menu_props(sni, id));
        GVariant *val = g_variant_lookup_value(props, prop, NULL);
        g_variant_unref(props);
        if (val == NULL) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.UnknownProperty", "Unknown property");
            return;
        }
        GVariant *reply = g_variant_new("(v)", val);
        g_variant_unref(val);
        g_dbus_method_invocation_return_value(invocation, reply);
        return;
    }
    if (strcmp(method_name, "Event") == 0) {
        gint32 id = 0;
        const char *event_id = NULL;
        GVariant *data = NULL;
        guint32 timestamp = 0;
        g_variant_get(parameters, "(i&svu)", &id, &event_id, &data, &timestamp);
        (void)timestamp;
        if (data != NULL) g_variant_unref(data);
        g_dbus_method_invocation_return_value(invocation, NULL);
        menu_handle_event(sni, id, event_id);
        return;
    }
    if (strcmp(method_name, "EventGroup") == 0) {
        GVariant *events = NULL;
        g_variant_get(parameters, "(@a(isvu))", &events);
        GVariantBuilder errors;
        g_variant_builder_init(&errors, G_VARIANT_TYPE("ai"));
        GVariantIter it;
        g_variant_iter_init(&it, events);
        GVariant *entry;
        while ((entry = g_variant_iter_next_value(&it)) != NULL) {
            gint32 id = 0;
            const char *event_id = NULL;
            GVariant *data = NULL;
            guint32 timestamp = 0;
            g_variant_get(entry, "(i&svu)", &id, &event_id, &data, &timestamp);
            (void)timestamp;
            if (data != NULL) g_variant_unref(data);
            if (!menu_id_valid(id)) {
                g_variant_builder_add(&errors, "i", id);
            } else {
                menu_handle_event(sni, id, event_id);
            }
            g_variant_unref(entry);
        }
        if (events != NULL) g_variant_unref(events);
        GVariant *errs = g_variant_builder_end(&errors);
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(@ai)", errs));
        return;
    }
    if (strcmp(method_name, "AboutToShow") == 0) {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", FALSE));
        return;
    }
    if (strcmp(method_name, "AboutToShowGroup") == 0) {
        GVariantBuilder empty1, empty2;
        g_variant_builder_init(&empty1, G_VARIANT_TYPE("ai"));
        g_variant_builder_init(&empty2, G_VARIANT_TYPE("ai"));
        GVariant *a = g_variant_builder_end(&empty1);
        GVariant *b = g_variant_builder_end(&empty2);
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(@ai@ai)", a, b));
        return;
    }
    g_dbus_method_invocation_return_dbus_error(invocation,
                                               "org.freedesktop.DBus.Error.UnknownMethod",
                                               "Unknown method");
}

static const GDBusInterfaceVTable menu_vtable = {
    menu_method_call_cb,
    menu_get_property_cb,
    NULL,
    { 0 }
};

static char *take_activation_token(WfSni *sni) {
    char *token = sni->activation_token;
    sni->activation_token = NULL;
    return token;
}

static void activate_from_tray(WfSni *sni, WfSniClickKind kind, int x, int y) {
    char *token = take_activation_token(sni);
    if (sni->on_activate != NULL) {
        sni->on_activate(sni->user, kind, x, y, token);
    }
    g_free(token);
}

static void method_call_cb(GDBusConnection *conn, const char *sender,
                           const char *object_path, const char *interface_name,
                           const char *method_name, GVariant *parameters,
                           GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)conn;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    WfSni *sni = user_data;
    if (strcmp(method_name, "Activate") == 0 ||
        strcmp(method_name, "SecondaryActivate") == 0 ||
        strcmp(method_name, "ContextMenu") == 0) {
        gint32 x = 0, y = 0;
        g_variant_get(parameters, "(ii)", &x, &y);
        WfSniClickKind kind = WF_SNI_CLICK_ACTIVATE;
        if (strcmp(method_name, "SecondaryActivate") == 0) kind = WF_SNI_CLICK_SECONDARY;
        else if (strcmp(method_name, "ContextMenu") == 0) kind = WF_SNI_CLICK_CONTEXT;
        activate_from_tray(sni, kind, (int)x, (int)y);
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    if (strcmp(method_name, "ProvideXdgActivationToken") == 0) {
        const char *token = NULL;
        g_variant_get(parameters, "(&s)", &token);
        g_free(sni->activation_token);
        sni->activation_token = g_strdup(token != NULL ? token : "");
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    if (strcmp(method_name, "Scroll") == 0) {
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    g_dbus_method_invocation_return_dbus_error(invocation, "org.freedesktop.DBus.Error.UnknownMethod",
                                               "Unknown method");
}

static const GDBusInterfaceVTable sni_vtable = {
    method_call_cb,
    get_property_cb,
    NULL,
    { 0 }
};

static void set_available(WfSni *sni, gboolean available) {
    if (sni->available_known && sni->available == available) {
        return;
    }
    sni->available_known = TRUE;
    sni->available = available;
    if (sni->on_tray != NULL) {
        sni->on_tray(sni->user, available);
    }
}

static void emit_props_changed(WfSni *sni, GVariantBuilder *changed, const char *signal_name) {
    if (sni->conn == NULL) {
        return;
    }
    GVariant *dict = g_variant_ref_sink(g_variant_builder_end(changed));
    GVariant *empty = g_variant_ref_sink(g_variant_new_strv(NULL, 0));
    GVariant *params = g_variant_new("(s@a{sv}@as)", WF_SNI_IFACE, dict, empty);
    g_variant_unref(dict);
    g_variant_unref(empty);
    g_dbus_connection_emit_signal(sni->conn, NULL, WF_SNI_PATH,
                                  "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                  params, NULL);
    if (signal_name != NULL) {
        g_dbus_connection_emit_signal(sni->conn, NULL, WF_SNI_PATH, WF_SNI_IFACE,
                                      signal_name, NULL, NULL);
    }
}

static void query_host_property(WfSni *sni);
static void update_registration(WfSni *sni);

static void cancel_register_retry(WfSni *sni) {
    if (sni->register_retry_timer != 0) {
        g_source_remove(sni->register_retry_timer);
        sni->register_retry_timer = 0;
    }
}

static void cancel_host_retry(WfSni *sni) {
    if (sni->host_retry_timer != 0) {
        g_source_remove(sni->host_retry_timer);
        sni->host_retry_timer = 0;
    }
}

static gboolean register_retry_cb(gpointer data) {
    WfSni *sni = data;
    sni->register_retry_timer = 0;
    update_registration(sni);
    return G_SOURCE_REMOVE;
}

static void schedule_register_retry(WfSni *sni) {
    if (!sni->watcher_present || !sni->host_known || !sni->host_registered ||
        !sni->name_owned || sni->register_retry_timer != 0) {
        return;
    }
    guint delay = sni->register_retry_ms != 0 ? sni->register_retry_ms : 250u;
    sni->register_retry_ms = delay >= 5000u ? 5000u : delay * 2u;
    sni->register_retry_timer = g_timeout_add(delay, register_retry_cb, sni);
}

static gboolean host_retry_cb(gpointer data) {
    WfSni *sni = data;
    sni->host_retry_timer = 0;
    query_host_property(sni);
    return G_SOURCE_REMOVE;
}

static void schedule_host_retry(WfSni *sni) {
    if (!sni->watcher_present || sni->conn == NULL || sni->host_retry_timer != 0) {
        return;
    }
    guint delay = sni->host_retry_ms != 0 ? sni->host_retry_ms : 250u;
    sni->host_retry_ms = delay >= 5000u ? 5000u : delay * 2u;
    sni->host_retry_timer = g_timeout_add(delay, host_retry_cb, sni);
}

static void on_register_reply(GObject *source, GAsyncResult *res, gpointer user_data) {
    WfSni *sni = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
    if (reply != NULL) {
        g_variant_unref(reply);
    }
    sni->register_pending = FALSE;
    gboolean ok = (error == NULL);
    if (error != NULL) {
        g_error_free(error);
    }
    if (ok && sni->watcher_present && sni->host_registered && sni->name_owned) {
        sni->registered = TRUE;
        sni->register_retry_ms = 0;
        cancel_register_retry(sni);
        set_available(sni, TRUE);
        return;
    }
    sni->registered = FALSE;
    set_available(sni, FALSE);
    if (sni->watcher_present && sni->host_known && sni->host_registered &&
        sni->name_owned) {
        schedule_register_retry(sni);
    }
}

static void update_registration(WfSni *sni) {
    if (!sni->watcher_present) {
        cancel_register_retry(sni);
        cancel_host_retry(sni);
        if (sni->registered || sni->available || !sni->available_known) {
            sni->registered = FALSE;
            set_available(sni, FALSE);
        }
        return;
    }
    if (!sni->host_known) {
        /* Wait for the IsStatusNotifierHostRegistered query reply. */
        return;
    }
    if (!sni->host_registered) {
        cancel_register_retry(sni);
        if (sni->registered || sni->available || !sni->available_known) {
            sni->registered = FALSE;
            set_available(sni, FALSE);
        }
        return;
    }
    if (!sni->name_owned) {
        /* Wait for on_name_acquired; on_name_lost reports unavailable. */
        return;
    }
    if (sni->registered) {
        set_available(sni, TRUE);
        return;
    }
    if (sni->register_pending || sni->register_retry_timer != 0) {
        return;
    }
    sni->register_pending = TRUE;
    g_dbus_connection_call(sni->conn, WF_WATCHER_NAME, WF_WATCHER_PATH,
                           WF_WATCHER_IFACE, "RegisterStatusNotifierItem",
                           g_variant_new("(s)", sni->bus_name), NULL,
                           G_DBUS_CALL_FLAGS_NONE, 1500, NULL, on_register_reply, sni);
}

static void on_host_property_reply(GObject *source, GAsyncResult *res, gpointer user_data) {
    WfSni *sni = user_data;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &error);
    if (!sni->watcher_present) {
        if (reply != NULL) g_variant_unref(reply);
        if (error != NULL) g_error_free(error);
        return;
    }
    if (error != NULL || reply == NULL) {
        if (error != NULL) g_error_free(error);
        if (reply != NULL) g_variant_unref(reply);
        /* A failed host query is not proof that a host exists: report
         * unavailable and retry the query with backoff. */
        sni->host_known = TRUE;
        sni->host_registered = FALSE;
        update_registration(sni);
        schedule_host_retry(sni);
        return;
    }
    GVariant *v = NULL;
    g_variant_get(reply, "(v)", &v);
    g_variant_unref(reply);
    gboolean parsed = FALSE;
    gboolean host = FALSE;
    if (v != NULL) {
        if (g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN)) {
            host = g_variant_get_boolean(v);
            parsed = TRUE;
        }
        g_variant_unref(v);
    }
    if (!parsed) {
        sni->host_known = TRUE;
        sni->host_registered = FALSE;
        update_registration(sni);
        schedule_host_retry(sni);
        return;
    }
    cancel_host_retry(sni);
    sni->host_retry_ms = 0;
    sni->host_known = TRUE;
    sni->host_registered = host;
    update_registration(sni);
}

static void query_host_property(WfSni *sni) {
    if (sni->conn == NULL || !sni->watcher_present) {
        return;
    }
    cancel_host_retry(sni);
    g_dbus_connection_call(sni->conn, WF_WATCHER_NAME, WF_WATCHER_PATH,
                           "org.freedesktop.DBus.Properties", "Get",
                           g_variant_new("(ss)", WF_WATCHER_IFACE,
                                         "IsStatusNotifierHostRegistered"),
                           G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 1000,
                           NULL, on_host_property_reply, sni);
}

static void on_watcher_props(GDBusConnection *conn, const char *sender,
                             const char *object_path, const char *interface_name,
                             const char *signal_name, GVariant *parameters,
                             gpointer user_data) {
    (void)conn;
    (void)sender;
    (void)object_path;
    (void)interface_name;
    (void)signal_name;
    WfSni *sni = user_data;
    if (!sni->watcher_present) {
        return;
    }
    const char *iface = NULL;
    GVariant *changed = NULL;
    GVariant *invalidated = NULL;
    g_variant_get(parameters, "(&s@a{sv}@as)", &iface, &changed, &invalidated);
    if (iface != NULL && strcmp(iface, WF_WATCHER_IFACE) == 0) {
        GVariant *v = g_variant_lookup_value(changed, "IsStatusNotifierHostRegistered",
                                             G_VARIANT_TYPE_BOOLEAN);
        if (v != NULL) {
            cancel_host_retry(sni);
            sni->host_retry_ms = 0;
            sni->host_known = TRUE;
            sni->host_registered = g_variant_get_boolean(v);
            g_variant_unref(v);
            update_registration(sni);
        }
    }
    if (changed != NULL) g_variant_unref(changed);
    if (invalidated != NULL) g_variant_unref(invalidated);
}

static void on_host_registered_signal(GDBusConnection *conn, const char *sender,
                                      const char *object_path, const char *interface_name,
                                      const char *signal_name, GVariant *parameters,
                                      gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name;
    (void)signal_name; (void)parameters;
    WfSni *sni = user_data;
    if (sni->watcher_present) {
        query_host_property(sni);
    }
}

static void on_watcher_appeared(GDBusConnection *conn, const char *name,
                                const char *name_owner, gpointer user_data) {
    (void)conn; (void)name; (void)name_owner;
    WfSni *sni = user_data;
    cancel_register_retry(sni);
    cancel_host_retry(sni);
    sni->register_retry_ms = 0;
    sni->host_retry_ms = 0;
    sni->watcher_present = TRUE;
    sni->host_known = FALSE;
    sni->host_registered = FALSE;
    sni->registered = FALSE;
    sni->register_pending = FALSE;
    query_host_property(sni);
}

static void on_watcher_vanished(GDBusConnection *conn, const char *name, gpointer user_data) {
    (void)conn; (void)name;
    WfSni *sni = user_data;
    cancel_register_retry(sni);
    cancel_host_retry(sni);
    sni->register_retry_ms = 0;
    sni->host_retry_ms = 0;
    sni->watcher_present = FALSE;
    sni->host_known = FALSE;
    sni->host_registered = FALSE;
    sni->registered = FALSE;
    sni->register_pending = FALSE;
    set_available(sni, FALSE);
}

static void on_name_acquired(GDBusConnection *conn, const char *name, gpointer user_data) {
    (void)conn; (void)name;
    WfSni *sni = user_data;
    sni->name_owned = TRUE;
    sni->register_retry_ms = 0;
    update_registration(sni);
}

static void on_name_lost(GDBusConnection *conn, const char *name, gpointer user_data) {
    (void)conn; (void)name;
    WfSni *sni = user_data;
    cancel_register_retry(sni);
    sni->name_owned = FALSE;
    sni->registered = FALSE;
    sni->register_pending = FALSE;
    set_available(sni, FALSE);
}

static void on_bus_closed(GDBusConnection *conn, gboolean remote_peer_vanished,
                          GError *error, gpointer user_data) {
    (void)conn; (void)remote_peer_vanished; (void)error;
    WfSni *sni = user_data;
    cancel_register_retry(sni);
    cancel_host_retry(sni);
    sni->watcher_present = FALSE;
    sni->host_known = FALSE;
    sni->host_registered = FALSE;
    sni->registered = FALSE;
    sni->name_owned = FALSE;
    sni->register_pending = FALSE;
    set_available(sni, FALSE);
}

WfSni *wf_sni_new(GDBusConnection *conn, WfSniTrayFn on_tray,
                  WfSniActivateFn on_activate, WfSniMenuFn on_menu, void *user) {
    if (conn == NULL) {
        return NULL;
    }
    WfSni *sni = g_new0(WfSni, 1);
    sni->conn = conn;
    sni->on_tray = on_tray;
    sni->on_activate = on_activate;
    sni->on_menu = on_menu;
    sni->user = user;
    sni->title = g_strdup("∞");
    sni->menu_revision = 1;
    sni->bus_name = g_strdup_printf("org.kde.StatusNotifierItem-%ld-1", (long)getpid());
    sni->node = g_dbus_node_info_new_for_xml(sni_xml, NULL);
    if (sni->node == NULL || sni->node->interfaces == NULL ||
        sni->node->interfaces[0] == NULL) {
        if (sni->node != NULL) g_dbus_node_info_unref(sni->node);
        g_free(sni->title);
        g_free(sni->bus_name);
        g_free(sni);
        return NULL;
    }
    sni->menu_node = g_dbus_node_info_new_for_xml(menu_xml, NULL);
    if (sni->menu_node == NULL || sni->menu_node->interfaces == NULL ||
        sni->menu_node->interfaces[0] == NULL) {
        if (sni->menu_node != NULL) g_dbus_node_info_unref(sni->menu_node);
        g_dbus_node_info_unref(sni->node);
        g_free(sni->title);
        g_free(sni->bus_name);
        g_free(sni);
        return NULL;
    }
    GError *error = NULL;
    sni->reg_id = g_dbus_connection_register_object(
        conn, WF_SNI_PATH, sni->node->interfaces[0], &sni_vtable, sni, NULL, &error);
    if (sni->reg_id == 0) {
        if (error != NULL) g_error_free(error);
        g_dbus_node_info_unref(sni->menu_node);
        g_dbus_node_info_unref(sni->node);
        g_free(sni->title);
        g_free(sni->bus_name);
        g_free(sni);
        return NULL;
    }
    sni->menu_reg_id = g_dbus_connection_register_object(
        conn, WF_MENU_PATH, sni->menu_node->interfaces[0], &menu_vtable, sni, NULL, &error);
    if (sni->menu_reg_id == 0) {
        if (error != NULL) g_error_free(error);
        g_dbus_node_info_unref(sni->menu_node);
        g_dbus_node_info_unref(sni->node);
        g_free(sni->title);
        g_free(sni->bus_name);
        g_free(sni);
        return NULL;
    }
    g_signal_connect(conn, "closed", G_CALLBACK(on_bus_closed), sni);
    sni->own_id = g_bus_own_name_on_connection(conn, sni->bus_name,
                                               G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                                               on_name_acquired, on_name_lost, sni, NULL);
    sni->watch_id = g_bus_watch_name_on_connection(conn, WF_WATCHER_NAME,
                                                   G_BUS_NAME_WATCHER_FLAGS_NONE,
                                                   on_watcher_appeared, on_watcher_vanished,
                                                   sni, NULL);
    sni->prop_sub = g_dbus_connection_signal_subscribe(
        conn, WF_WATCHER_NAME, "org.freedesktop.DBus.Properties", "PropertiesChanged",
        WF_WATCHER_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_watcher_props, sni, NULL);
    sni->host_sub = g_dbus_connection_signal_subscribe(
        conn, WF_WATCHER_NAME, WF_WATCHER_IFACE, "StatusNotifierHostRegistered",
        WF_WATCHER_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_host_registered_signal, sni, NULL);
    /* g_bus_watch_name only reports a vanished name after it has appeared, so
     * probe whether a watcher exists right now; no watcher means fallback UI. */
    GError *probe_error = NULL;
    GVariant *probe = g_dbus_connection_call_sync(
        conn, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameHasOwner", g_variant_new("(s)", WF_WATCHER_NAME), G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &probe_error);
    gboolean has_watcher = FALSE;
    if (probe != NULL) {
        g_variant_get(probe, "(b)", &has_watcher);
        g_variant_unref(probe);
    }
    if (probe_error != NULL) {
        g_error_free(probe_error);
    }
    sni->watcher_present = has_watcher;
    if (!has_watcher) {
        on_watcher_vanished(conn, WF_WATCHER_NAME, sni);
    }
    return sni;
}

void wf_sni_set_title(WfSni *sni, const char *title) {
    if (sni == NULL) {
        return;
    }
    if (title == NULL) title = "";
    if (sni->title != NULL && strcmp(sni->title, title) == 0) {
        return;
    }
    g_free(sni->title);
    sni->title = g_strdup(title);
    if (sni->conn == NULL) {
        return;
    }
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&changed, "{sv}", "Title", g_variant_new_string(sni->title));
    GVariant *tip = build_tooltip(sni);
    g_variant_builder_add(&changed, "{sv}", "ToolTip", tip);
    g_variant_unref(tip);
    emit_props_changed(sni, &changed, "NewTitle");
    if (sni->conn != NULL) {
        g_dbus_connection_emit_signal(sni->conn, NULL, WF_SNI_PATH, WF_SNI_IFACE,
                                      "NewToolTip", NULL, NULL);
    }
}

void wf_sni_set_dark(WfSni *sni, gboolean dark) {
    if (sni == NULL) {
        return;
    }
    /* The pixmaps are contrast-safe on both panel colours, so a GTK theme
     * change never needs to redraw the tray icon. */
    sni->dark = dark;
}

void wf_sni_set_menu_state(WfSni *sni, gboolean auto_on, gboolean scan_enabled,
                           gboolean auto_enabled) {
    if (sni == NULL) {
        return;
    }
    gboolean on = auto_on ? TRUE : FALSE;
    gboolean scan = scan_enabled ? TRUE : FALSE;
    gboolean auto_ok = auto_enabled ? TRUE : FALSE;
    if (sni->auto_on == on && sni->scan_enabled == scan && sni->auto_enabled == auto_ok) {
        return;
    }
    sni->auto_on = on;
    sni->scan_enabled = scan;
    sni->auto_enabled = auto_ok;
    sni->menu_revision++;
    if (sni->conn != NULL) {
        g_dbus_connection_emit_signal(
            sni->conn, NULL, WF_MENU_PATH, WF_MENU_IFACE, "LayoutUpdated",
            g_variant_new("(ui)", sni->menu_revision, 0), NULL);
    }
}

gboolean wf_sni_available(const WfSni *sni) {
    return sni != NULL && sni->available;
}
