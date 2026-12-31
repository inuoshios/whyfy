#define _POSIX_C_SOURCE 200809L
/* Linux UI behaviour test harness.
 *
 * Runs under Xvfb and a private D-Bus session (dbus-run-session). Uses the real
 * GTK window, real StatusNotifierItem code and an in-process fake watcher (real
 * D-Bus messages on a second connection, not a stubbed transport).
 */
#include <atk/atk.h>
#include <gio/gio.h>
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../../native/linux/ui_internal.h"
#include "../../native/linux/ui_test.h"
#include "../../native/linux/ui_sni.h"
#include "../../native/whyfy.h"

static int g_failures = 0;
static const char *g_fixtures = "tests/linux-ui/fixtures";

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);               \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            g_failures++;                                                      \
        } else {                                                               \
            printf("ok: ");                                                    \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

static uint8_t *read_fixture(const char *name, size_t *len_out) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", g_fixtures, name);
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "cannot open fixture %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    uint8_t *buf = malloc((size_t)n + 1);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) {
        free(buf);
        return NULL;
    }
    buf[n] = 0;
    *len_out = (size_t)n;
    return buf;
}

static void update_fixture(const char *name) {
    size_t len = 0;
    uint8_t *json = read_fixture(name, &len);
    if (json == NULL) {
        g_failures++;
        return;
    }
    wf_ui_update(json, (uint64_t)len);
    free(json);
}

static void update_json(const char *json) {
    wf_ui_update((const uint8_t *)json, (uint64_t)strlen(json));
}

/* MARK: - Fake StatusNotifierWatcher */

typedef struct {
    GDBusConnection *conn;
    gboolean host_registered;
    char *registered_service;
    guint reg_id;
    int fail_host_property_count;
    int host_property_calls;
    int fail_register_count;
    int drop_register_count;
    int register_calls;
} FakeWatcher;

static const char watcher_xml[] =
    "<node>"
    " <interface name='org.kde.StatusNotifierWatcher'>"
    "  <method name='RegisterStatusNotifierItem'>"
    "   <arg name='service' type='s' direction='in'/>"
    "  </method>"
    "  <method name='RegisterStatusNotifierHost'>"
    "   <arg name='service' type='s' direction='in'/>"
    "  </method>"
    "  <property name='RegisteredStatusNotifierItems' type='as' access='read'/>"
    "  <property name='IsStatusNotifierHostRegistered' type='b' access='read'/>"
    "  <property name='ProtocolVersion' type='i' access='read'/>"
    " </interface>"
    "</node>";

static void fake_method_call(GDBusConnection *conn, const char *sender,
                             const char *object_path, const char *interface_name,
                             const char *method_name, GVariant *parameters,
                             GDBusMethodInvocation *invocation, gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name;
    FakeWatcher *fw = user_data;
    if (strcmp(method_name, "RegisterStatusNotifierItem") == 0) {
        fw->register_calls++;
        if (fw->fail_register_count > 0) {
            fw->fail_register_count--;
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.DBus.Error.Failed",
                "simulated registration failure");
            return;
        }
        if (fw->drop_register_count > 0) {
            fw->drop_register_count--;
            /* Deliberately leave the call unanswered to force a timeout. */
            return;
        }
        const char *service = NULL;
        g_variant_get(parameters, "(&s)", &service);
        g_free(fw->registered_service);
        fw->registered_service = g_strdup(service != NULL ? service : "");
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    if (strcmp(method_name, "RegisterStatusNotifierHost") == 0) {
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }
    g_dbus_method_invocation_return_dbus_error(invocation,
                                               "org.freedesktop.DBus.Error.UnknownMethod",
                                               "Unknown method");
}

static GVariant *fake_get_property(GDBusConnection *conn, const char *sender,
                                   const char *object_path, const char *interface_name,
                                   const char *property_name, GError **error,
                                   gpointer user_data) {
    (void)conn; (void)sender; (void)object_path; (void)interface_name; (void)error;
    FakeWatcher *fw = user_data;
    if (strcmp(property_name, "IsStatusNotifierHostRegistered") == 0) {
        fw->host_property_calls++;
        if (fw->fail_host_property_count > 0) {
            fw->fail_host_property_count--;
            g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                        "simulated host query failure");
            return NULL;
        }
        return g_variant_new_boolean(fw->host_registered);
    }
    if (strcmp(property_name, "ProtocolVersion") == 0) {
        return g_variant_new_int32(0);
    }
    if (strcmp(property_name, "RegisteredStatusNotifierItems") == 0) {
        const char *strv[2] = { fw->registered_service != NULL ? fw->registered_service : NULL, NULL };
        if (strv[0] == NULL) {
            return g_variant_new_strv(NULL, 0);
        }
        return g_variant_new_strv(strv, 1);
    }
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "unknown property");
    return NULL;
}

static const GDBusInterfaceVTable fake_vtable = {
    fake_method_call, fake_get_property, NULL, { 0 }
};

static GDBusConnection *private_session_bus(void) {
    GError *error = NULL;
    gchar *addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (addr == NULL) {
        if (error != NULL) g_error_free(error);
        return NULL;
    }
    GDBusConnection *conn = g_dbus_connection_new_for_address_sync(
        addr,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, &error);
    g_free(addr);
    if (conn == NULL) {
        if (error != NULL) g_error_free(error);
        return NULL;
    }
    return conn;
}

typedef struct {
    gboolean done;
    GVariant *reply;
    GError *error;
} AsyncCall;

static void async_call_done(GObject *source, GAsyncResult *res, gpointer user_data) {
    AsyncCall *call = user_data;
    call->reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, &call->error);
    call->done = TRUE;
}

static AsyncCall *start_call(GDBusConnection *conn, const char *dest, const char *path,
                             const char *iface, const char *method, GVariant *params,
                             const GVariantType *reply_type) {
    AsyncCall *call = g_new0(AsyncCall, 1);
    g_dbus_connection_call(conn, dest, path, iface, method, params, reply_type,
                           G_DBUS_CALL_FLAGS_NONE, 4000, NULL, async_call_done, call);
    return call;
}

static void pump_for_ms(int ms) {
    gint64 end = g_get_monotonic_time() + (gint64)ms * 1000;
    while (g_get_monotonic_time() < end) {
        wf_ui_pump(0.02);
    }
}

static gboolean finish_call(AsyncCall *call) {
    gint64 end = g_get_monotonic_time() + 4000000;
    while (!call->done && g_get_monotonic_time() < end) {
        wf_ui_pump(0.02);
    }
    return call->done;
}

static gboolean call_watcher_release(FakeWatcher *fw) {
    AsyncCall *call = start_call(fw->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "ReleaseName",
                                 g_variant_new("(s)", "org.kde.StatusNotifierWatcher"),
                                 G_VARIANT_TYPE("(u)"));
    gboolean ok = finish_call(call);
    if (ok) {
        guint32 code = 0;
        if (call->reply != NULL) {
            g_variant_get(call->reply, "(u)", &code);
            ok = (code == 1 || code == 2);
        }
        if (call->reply != NULL) g_variant_unref(call->reply);
    }
    if (call->error != NULL) g_error_free(call->error);
    g_free(call);
    return ok;
}

static gboolean call_watcher_acquire(FakeWatcher *fw) {
    AsyncCall *call = start_call(fw->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "RequestName",
                                 g_variant_new("(su)", "org.kde.StatusNotifierWatcher", 0u),
                                 G_VARIANT_TYPE("(u)"));
    gboolean ok = finish_call(call);
    if (ok) {
        guint32 code = 0;
        if (call->reply != NULL) {
            g_variant_get(call->reply, "(u)", &code);
            ok = (code == 1 || code == 4);
        }
        if (call->reply != NULL) g_variant_unref(call->reply);
    }
    if (call->error != NULL) g_error_free(call->error);
    g_free(call);
    return ok;
}

static gboolean fake_watcher_start(FakeWatcher *fw, gboolean host_registered) {
    memset(fw, 0, sizeof(*fw));
    fw->host_registered = host_registered;
    fw->conn = private_session_bus();
    if (fw->conn == NULL) {
        fprintf(stderr, "no private session bus connection\n");
        return FALSE;
    }
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(watcher_xml, NULL);
    fw->reg_id = g_dbus_connection_register_object(
        fw->conn, "/StatusNotifierWatcher", node->interfaces[0], &fake_vtable, fw, NULL, NULL);
    g_dbus_node_info_unref(node);
    if (fw->reg_id == 0) {
        return FALSE;
    }
    /* Acquire synchronously on the private connection before the UI starts. */
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        fw->conn, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "RequestName", g_variant_new("(su)", "org.kde.StatusNotifierWatcher", 0u),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
    if (reply == NULL) {
        fprintf(stderr, "RequestName failed: %s\n", error != NULL ? error->message : "?");
        if (error != NULL) g_error_free(error);
        return FALSE;
    }
    guint32 code = 0;
    g_variant_get(reply, "(u)", &code);
    g_variant_unref(reply);
    return code == 1 || code == 4;
}

static void fake_watcher_emit_host_changed(FakeWatcher *fw, gboolean host) {
    fw->host_registered = host;
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&changed, "{sv}", "IsStatusNotifierHostRegistered",
                          g_variant_new_boolean(host));
    GVariant *dict = g_variant_ref_sink(g_variant_builder_end(&changed));
    GVariant *empty = g_variant_ref_sink(g_variant_new_strv(NULL, 0));
    GVariant *params = g_variant_new("(s@a{sv}@as)", "org.kde.StatusNotifierWatcher",
                                     dict, empty);
    g_variant_unref(dict);
    g_variant_unref(empty);
    GError *error = NULL;
    g_dbus_connection_emit_signal(fw->conn, NULL, "/StatusNotifierWatcher",
                                  "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                  params, &error);
    if (error != NULL) {
        fprintf(stderr, "emit PropertiesChanged: %s\n", error->message);
        g_error_free(error);
    }
}

typedef struct {
    gboolean done;
    GVariant *reply;
    GError *error;
} ItemCall;

static GVariant *fake_item_call(FakeWatcher *fw, const char *method, GVariant *params,
                                GError **error_out) {
    if (fw->registered_service == NULL || fw->registered_service[0] == '\0') {
        if (error_out != NULL) *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "no item registered");
        return NULL;
    }
    AsyncCall *call = start_call(fw->conn, fw->registered_service, "/StatusNotifierItem",
                                 "org.kde.StatusNotifierItem", method, params, NULL);
    if (!finish_call(call)) {
        if (error_out != NULL) {
            *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "item call timed out");
        }
        return NULL;
    }
    GVariant *reply = call->reply;
    call->reply = NULL;
    if (call->error != NULL) {
        if (error_out != NULL) *error_out = call->error;
        else g_error_free(call->error);
        call->error = NULL;
    }
    g_free(call);
    return reply;
}

static GVariant *fake_item_get_property(FakeWatcher *fw, const char *iface,
                                        const char *prop, GError **error_out) {
    if (fw->registered_service == NULL || fw->registered_service[0] == '\0') {
        if (error_out != NULL) *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "no item registered");
        return NULL;
    }
    AsyncCall *call = start_call(fw->conn, fw->registered_service, "/StatusNotifierItem",
                                 "org.freedesktop.DBus.Properties", "Get",
                                 g_variant_new("(ss)", iface, prop),
                                 G_VARIANT_TYPE("(v)"));
    if (!finish_call(call)) {
        if (error_out != NULL) *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "get timed out");
        return NULL;
    }
    GVariant *result = NULL;
    if (call->reply != NULL) {
        GVariant *v = NULL;
        g_variant_get(call->reply, "(v)", &v);
        result = v;
        g_variant_unref(call->reply);
    }
    if (call->error != NULL) {
        if (error_out != NULL) *error_out = call->error;
        else g_error_free(call->error);
        call->error = NULL;
    }
    g_free(call);
    return result;
}

static GVariant *fake_menu_call(FakeWatcher *fw, const char *method, GVariant *params,
                                const GVariantType *reply_type, GError **error_out) {
    if (fw->registered_service == NULL || fw->registered_service[0] == '\0') {
        if (error_out != NULL) {
            *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, "no item registered");
        }
        return NULL;
    }
    AsyncCall *call = start_call(fw->conn, fw->registered_service, "/MenuBar",
                                 "com.canonical.dbusmenu", method, params, reply_type);
    if (!finish_call(call)) {
        if (error_out != NULL) {
            *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "menu call timed out");
        }
        return NULL;
    }
    GVariant *reply = call->reply;
    call->reply = NULL;
    if (call->error != NULL) {
        if (error_out != NULL) *error_out = call->error;
        else g_error_free(call->error);
        call->error = NULL;
    }
    g_free(call);
    return reply;
}

static GVariant *fake_menu_get_property(FakeWatcher *fw, const char *prop, GError **error_out) {
    AsyncCall *call = start_call(fw->conn, fw->registered_service, "/MenuBar",
                                 "org.freedesktop.DBus.Properties", "Get",
                                 g_variant_new("(ss)", "com.canonical.dbusmenu", prop),
                                 G_VARIANT_TYPE("(v)"));
    if (!finish_call(call)) {
        if (error_out != NULL) {
            *error_out = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "get timed out");
        }
        return NULL;
    }
    GVariant *result = NULL;
    if (call->reply != NULL) {
        GVariant *v = NULL;
        g_variant_get(call->reply, "(v)", &v);
        result = v;
        g_variant_unref(call->reply);
    }
    if (call->error != NULL) {
        if (error_out != NULL) *error_out = call->error;
        else g_error_free(call->error);
        call->error = NULL;
    }
    g_free(call);
    return result;
}

static gboolean menu_event(FakeWatcher *fw, int id, const char *event) {
    GError *error = NULL;
    GVariant *reply = fake_menu_call(fw, "Event",
                                     g_variant_new("(isvu)", id, event,
                                                   g_variant_new_int32(0), (guint32)0),
                                     NULL, &error);
    if (reply != NULL) g_variant_unref(reply);
    if (error != NULL) {
        fprintf(stderr, "menu event failed: %s\n", error->message);
        g_error_free(error);
        return FALSE;
    }
    return TRUE;
}

static int g_menu_layout_signals = 0;

static void menu_layout_signal_cb(GDBusConnection *conn, const char *sender,
                                  const char *path, const char *iface,
                                  const char *signal, GVariant *params,
                                  gpointer data) {
    (void)conn; (void)sender; (void)path; (void)iface; (void)signal; (void)params;
    int *count = data;
    (*count)++;
}

/* Reads the flat top-level menu layout: labels, toggle state and revision. */
static gboolean read_menu_layout(FakeWatcher *fw, char labels[][64], int max_labels,
                                 int *count_out, int *auto_state, guint32 *rev_out) {
    const char *names[] = { "type", "children-display", NULL };
    GError *error = NULL;
    GVariant *reply = fake_menu_call(fw, "GetLayout",
                                     g_variant_new("(ii@as)", 0, -1,
                                                   g_variant_new_strv(names, -1)),
                                     G_VARIANT_TYPE("(u(ia{sv}av))"), &error);
    if (reply == NULL) {
        if (error != NULL) g_error_free(error);
        return FALSE;
    }
    GVariant *rev_v = g_variant_get_child_value(reply, 0);
    guint32 rev = g_variant_get_uint32(rev_v);
    g_variant_unref(rev_v);
    GVariant *root = g_variant_get_child_value(reply, 1);
    g_variant_unref(reply);
    gint32 root_id = -1;
    GVariant *root_props = NULL, *children = NULL;
    g_variant_get(root, "(i@a{sv}@av)", &root_id, &root_props, &children);
    g_variant_unref(root_props);
    g_variant_unref(root);
    int count = 0;
    int auto_val = -1;
    gboolean ok = (root_id == 0 && children != NULL);
    if (children != NULL) {
        GVariantIter it;
        g_variant_iter_init(&it, children);
        GVariant *v;
        while ((v = g_variant_iter_next_value(&it)) != NULL) {
            GVariant *node = g_variant_get_variant(v);
            g_variant_unref(v);
            gint32 id = -1;
            GVariant *props = NULL, *kids = NULL;
            g_variant_get(node, "(i@a{sv}@av)", &id, &props, &kids);
            g_variant_unref(node);
            g_variant_unref(kids);
            GVariant *label_v = g_variant_lookup_value(props, "label", G_VARIANT_TYPE_STRING);
            if (label_v != NULL) {
                if (count < max_labels) {
                    g_strlcpy(labels[count], g_variant_get_string(label_v, NULL), 64);
                }
                count++;
                g_variant_unref(label_v);
            }
            if (id == WF_SNI_MENU_AUTO) {
                GVariant *ts = g_variant_lookup_value(props, "toggle-state",
                                                      G_VARIANT_TYPE_INT32);
                if (ts != NULL) {
                    auto_val = g_variant_get_int32(ts);
                    g_variant_unref(ts);
                }
            }
            g_variant_unref(props);
            if (count > max_labels) ok = FALSE;
        }
        g_variant_unref(children);
    }
    if (count_out != NULL) *count_out = count;
    if (auto_state != NULL) *auto_state = auto_val;
    if (rev_out != NULL) *rev_out = rev;
    return ok && count > 0;
}

static int menu_prop_int(FakeWatcher *fw, int id, const char *prop) {
    GError *error = NULL;
    GVariant *reply = fake_menu_call(fw, "GetProperty",
                                     g_variant_new("(is)", id, prop),
                                     G_VARIANT_TYPE("(v)"), &error);
    if (reply == NULL) {
        if (error != NULL) g_error_free(error);
        return -1;
    }
    GVariant *v = g_variant_get_child_value(reply, 0);
    GVariant *inner = g_variant_get_variant(v);
    int out = -1;
    if (g_variant_is_of_type(inner, G_VARIANT_TYPE_BOOLEAN)) {
        out = g_variant_get_boolean(inner) ? 1 : 0;
    } else if (g_variant_is_of_type(inner, G_VARIANT_TYPE_INT32)) {
        out = g_variant_get_int32(inner);
    }
    g_variant_unref(inner);
    g_variant_unref(v);
    g_variant_unref(reply);
    return out;
}

static char *item_title(FakeWatcher *fw) {
    GError *error = NULL;
    GVariant *v = fake_item_get_property(fw, "org.kde.StatusNotifierItem", "Title", &error);
    if (v == NULL) {
        if (error != NULL) g_error_free(error);
        return NULL;
    }
    char *out = g_variant_dup_string(v, NULL);
    g_variant_unref(v);
    return out;
}

static gboolean check_iconpixmap(FakeWatcher *fw, int *count_out, int *nonzero_out) {
    GError *error = NULL;
    GVariant *v = fake_item_get_property(fw, "org.kde.StatusNotifierItem", "IconPixmap", &error);
    if (v == NULL) {
        if (error != NULL) g_error_free(error);
        return FALSE;
    }
    if (!g_variant_is_of_type(v, G_VARIANT_TYPE("a(iiay)"))) {
        g_variant_unref(v);
        return FALSE;
    }
    GVariantIter iter;
    g_variant_iter_init(&iter, v);
    GVariant *entry;
    int count = 0;
    int nonzero = 0;
    gboolean ok = TRUE;
    while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
        gint32 w = 0, h = 0;
        GVariant *bytes = NULL;
        g_variant_get(entry, "(ii@ay)", &w, &h, &bytes);
        gsize n = 0;
        const guint8 *data = g_variant_get_fixed_array(bytes, &n, 1);
        if (w <= 0 || h <= 0 || n != (gsize)w * (gsize)h * 4u) {
            ok = FALSE;
        } else {
            for (gsize i = 0; i + 3 < n; i += 4) {
                if (data[i] != 0) {
                    nonzero++;
                    break;
                }
            }
        }
        count++;
        g_variant_unref(bytes);
        g_variant_unref(entry);
    }
    g_variant_unref(v);
    if (count_out != NULL) *count_out = count;
    if (nonzero_out != NULL) *nonzero_out = nonzero;
    return ok && count > 0 && nonzero > 0;
}

static double srgb_lum(double r, double g, double b) {
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

static double lin_channel(guint8 v) {
    double c = (double)v / 255.0;
    return c <= 0.03928 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

/* Checks every pixmap size has >= 3:1 contrast pixels against white and black. */
static gboolean check_icon_contrast(FakeWatcher *fw, int *worst_white_out,
                                    int *worst_black_out) {
    GError *error = NULL;
    GVariant *v = fake_item_get_property(fw, "org.kde.StatusNotifierItem", "IconPixmap", &error);
    if (v == NULL) {
        if (error != NULL) g_error_free(error);
        return FALSE;
    }
    GVariantIter iter;
    g_variant_iter_init(&iter, v);
    GVariant *entry;
    gboolean ok = TRUE;
    int worst_white = 1000000, worst_black = 1000000;
    while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
        gint32 w = 0, h = 0;
        GVariant *bytes = NULL;
        g_variant_get(entry, "(ii@ay)", &w, &h, &bytes);
        gsize n = 0;
        const guint8 *data = g_variant_get_fixed_array(bytes, &n, 1);
        int white_ok = 0, black_ok = 0;
        if (w > 0 && h > 0 && n == (gsize)w * (gsize)h * 4u) {
            for (gsize i = 0; i + 3 < n; i += 4) {
                guint8 a = data[i], r = data[i + 1], g = data[i + 2], b = data[i + 3];
                if (a == 0) continue;
                double af = (double)a / 255.0;
                double lum_fg = srgb_lum(lin_channel(r), lin_channel(g), lin_channel(b));
                double rw = r * af + 255.0 * (1.0 - af);
                double gw = g * af + 255.0 * (1.0 - af);
                double bw = b * af + 255.0 * (1.0 - af);
                double lum_white = srgb_lum(lin_channel((guint8)(rw + 0.5)),
                                            lin_channel((guint8)(gw + 0.5)),
                                            lin_channel((guint8)(bw + 0.5)));
                double contrast_white = (1.0 + 0.05) / (lum_white + 0.05);
                double rb = r * af, gb = g * af, bb = b * af;
                double lum_black = srgb_lum(lin_channel((guint8)(rb + 0.5)),
                                            lin_channel((guint8)(gb + 0.5)),
                                            lin_channel((guint8)(bb + 0.5)));
                double contrast_black = (lum_black + 0.05) / 0.05;
                if (contrast_white >= 3.0) white_ok++;
                if (contrast_black >= 3.0) black_ok++;
                (void)lum_fg;
            }
        } else {
            ok = FALSE;
        }
        if (white_ok < worst_white) worst_white = white_ok;
        if (black_ok < worst_black) worst_black = black_ok;
        /* Require a visible shape on both backgrounds at every supplied size. */
        if (white_ok < 12 || black_ok < 12) ok = FALSE;
        g_variant_unref(bytes);
        g_variant_unref(entry);
    }
    g_variant_unref(v);
    if (worst_white_out != NULL) *worst_white_out = worst_white;
    if (worst_black_out != NULL) *worst_black_out = worst_black;
    return ok;
}

static char *item_tooltip_desc(FakeWatcher *fw) {
    GError *error = NULL;
    GVariant *v = fake_item_get_property(fw, "org.kde.StatusNotifierItem", "ToolTip", &error);
    if (v == NULL) {
        if (error != NULL) g_error_free(error);
        return NULL;
    }
    const char *icon = NULL, *title = NULL, *desc = NULL;
    GVariant *pix = NULL;
    g_variant_get(v, "(&s@a(iiay)&s&s)", &icon, &pix, &title, &desc);
    char *out = g_strdup(desc != NULL ? desc : "");
    g_variant_unref(pix);
    g_variant_unref(v);
    return out;
}

/* MARK: - Real X11 input via xdotool (XTest) */

static void run_xdotool(const char *args) {
    char *cmd = g_strdup_printf("xdotool %s", args);
    int status = 0;
    GError *error = NULL;
    gchar *out = NULL;
    if (!g_spawn_command_line_sync(cmd, &out, NULL, &status, &error)) {
        fprintf(stderr, "xdotool failed to launch: %s\n", error != NULL ? error->message : "?");
        g_failures++;
    } else if (status != 0) {
        fprintf(stderr, "xdotool %s exited %d\n", args, status);
        g_failures++;
    }
    g_free(out);
    if (error != NULL) g_error_free(error);
    g_free(cmd);
}

static unsigned long window_xid(GtkWidget *window) {
    GdkWindow *gw = gtk_widget_get_window(window);
    return gw != NULL ? (unsigned long)GDK_WINDOW_XID(gw) : 0ul;
}

static void window_origin(GtkWidget *window, int *ox, int *oy) {
    *ox = 0;
    *oy = 0;
    GdkWindow *gw = gtk_widget_get_window(window);
    if (gw != NULL) {
        gdk_window_get_origin(gw, ox, oy);
    }
}

static void click_control(int ctrl) {
    double x = 0, y = 0, w = 0, h = 0;
    if (!wf_ui_test_control_rect(ctrl, &x, &y, &w, &h)) {
        fprintf(stderr, "FAIL: control %d has no rect\n", ctrl);
        g_failures++;
        return;
    }
    GtkWidget *window = wf_ui_test_window();
    int ox = 0, oy = 0;
    window_origin(window, &ox, &oy);
    int px = (int)llround(ox + x + w / 2.0);
    int py = (int)llround(oy + y + h / 2.0);
    char args[128];
    snprintf(args, sizeof(args), "mousemove %d %d click 1", px, py);
    run_xdotool(args);
    pump_for_ms(140);
}

static void focus_window(GtkWidget *window) {
    unsigned long xid = window_xid(window);
    if (xid == 0) {
        g_failures++;
        return;
    }
    char args[128];
    snprintf(args, sizeof(args), "windowfocus --sync %lu", xid);
    run_xdotool(args);
    pump_for_ms(30);
}

static void synth_key(GtkWidget *window, guint keyval) {
    focus_window(window);
    const char *name = "space";
    if (keyval == GDK_KEY_Return) name = "Return";
    else if (keyval == GDK_KEY_Tab) name = "Tab";
    else if (keyval == GDK_KEY_Escape) name = "Escape";
    char args[128];
    snprintf(args, sizeof(args), "key --delay 60 %s", name);
    run_xdotool(args);
    pump_for_ms(80);
}

static GtkWidget *g_other_window = NULL;

static void synth_focus_out(GtkWidget *window) {
    (void)window;
    if (g_other_window == NULL) {
        g_other_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(g_other_window), "WhyfyTestPeer");
        gtk_window_set_default_size(GTK_WINDOW(g_other_window), 40, 40);
        gtk_window_move(GTK_WINDOW(g_other_window), 2, 2);
        GtkWidget *area = gtk_drawing_area_new();
        gtk_container_add(GTK_CONTAINER(g_other_window), area);
        gtk_widget_show_all(g_other_window);
        pump_for_ms(60);
    }
    focus_window(g_other_window);
    pump_for_ms(20);
}

static void refocus_popover(void) {
    focus_window(wf_ui_test_window());
}

/* MARK: - Test helpers */

static void tray_activate(FakeWatcher *fw, int x, int y) {
    GError *error = NULL;
    GVariant *reply = fake_item_call(fw, "Activate", g_variant_new("(ii)", x, y), &error);
    if (reply != NULL) g_variant_unref(reply);
    if (error != NULL) {
        fprintf(stderr, "Activate failed: %s\n", error->message);
        g_error_free(error);
        g_failures++;
    }
    pump_for_ms(60);
}

static gboolean wait_tray_state(int want, int timeout_ms) {
    gint64 end = g_get_monotonic_time() + (gint64)timeout_ms * 1000;
    while (g_get_monotonic_time() < end) {
        if (wf_ui_test_tray_state() == want) {
            return TRUE;
        }
        wf_ui_pump(0.02);
    }
    return wf_ui_test_tray_state() == want;
}

typedef struct {
    int ctrl;
    const char *name;
} ControlName;

static const ControlName control_names[] = {
    { WF_CTRL_SCAN, "Scan now" },
    { WF_CTRL_RECONNECT, "Reconnect" },
    { WF_CTRL_AUTO, "Auto switch" },
    { WF_CTRL_LOGIN, "Start at login" },
    { WF_CTRL_LOGS, "Open logs" },
    { WF_CTRL_QUIT, "Quit Whyfy" },
    { WF_CTRL_LOCATION, "Open Location Settings" },
};

static void check_accessible_names(void) {
    for (size_t i = 0; i < G_N_ELEMENTS(control_names); i++) {
        GtkWidget *w = wf_ui_test_control(control_names[i].ctrl);
        CHECK(w != NULL, "control widget %d exists", control_names[i].ctrl);
        if (w == NULL) continue;
        AtkObject *acc = gtk_widget_get_accessible(w);
        const char *name = acc != NULL ? atk_object_get_name(acc) : NULL;
        gboolean match = FALSE;
        if (name != NULL) {
            if (control_names[i].ctrl == WF_CTRL_LOCATION) {
                match = strcmp(name, "Open Location Settings") == 0 ||
                        strcmp(name, "Open Location Settings…") == 0;
            } else {
                match = strcmp(name, control_names[i].name) == 0;
            }
        }
        CHECK(match, "accessible name for control %d is '%s'", control_names[i].ctrl,
              name != NULL ? name : "(null)");
        CHECK(acc != NULL && atk_object_get_role(acc) != ATK_ROLE_UNKNOWN,
              "accessible role for control %d is set", control_names[i].ctrl);
        CHECK(gtk_widget_get_can_focus(w), "control %d is focusable", control_names[i].ctrl);
    }
    GtkWidget *window = wf_ui_test_window();
    const char *title = gtk_window_get_title(GTK_WINDOW(window));
    CHECK(title != NULL && strcmp(title, "Whyfy") == 0, "window title is Whyfy");
}

static void check_clicks_empty(const char *where) {
    uint32_t c = wf_ui_take_clicks();
    CHECK(c == 0u, "no stray clicks after %s (got 0x%x)", where, c);
}

/* MARK: - Test modes */

static void test_behavior(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake StatusNotifierWatcher owns the name");

    CHECK(wf_ui_take_clicks() == 0u, "take_clicks before init returns 0");
    CHECK(wf_ui_is_open() == 0, "is_open before init returns 0");
    wf_ui_pump(0.0);
    wf_ui_pump(-1.0);
    update_json("{\"mode\":\"live\",\"menu_title\":\"before init\"}");
    CHECK(wf_ui_take_clicks() == 0u, "updates before init are ignored");

    CHECK(wf_ui_test_tray_grace_ms() == 10000, "default tray grace is 10 seconds");
    wf_ui_test_set_tray_grace_ms(250);
    wf_app_init();
    wf_ui_init();
    wf_ui_pump(0.0);
    wf_ui_pump(-0.5);
    wf_ui_update(NULL, 10);
    wf_ui_update((const uint8_t *)"{}", 0);
    CHECK(wf_ui_is_open() == 0, "popover starts closed");
    CHECK(wait_tray_state(2, 3000), "tray becomes available (watcher + host + registration)");
    CHECK(fw.registered_service != NULL &&
              strncmp(fw.registered_service, "org.kde.StatusNotifierItem-", 27) == 0,
          "fake watcher saw item registration of '%s'",
          fw.registered_service != NULL ? fw.registered_service : "(null)");

    int pix_count = 0, pix_nonzero = 0;
    CHECK(check_iconpixmap(&fw, &pix_count, &pix_nonzero),
          "fake tray host sees non-empty ARGB icon pixmaps (%d sizes, %d non-empty)",
          pix_count, pix_nonzero);
    int cw = 0, cb = 0;
    CHECK(check_icon_contrast(&fw, &cw, &cb),
          "tray pixmaps have >=3:1 contrast pixels on white and black (worst %d/%d px)",
          cw, cb);

    GError *error = NULL;
    GVariant *v = fake_item_get_property(&fw, "org.kde.StatusNotifierItem", "Id", &error);
    CHECK(v != NULL && g_variant_is_of_type(v, G_VARIANT_TYPE_STRING) &&
              strcmp(g_variant_get_string(v, NULL), "whyfy") == 0,
          "tray Id is whyfy");
    if (v != NULL) g_variant_unref(v);
    if (error != NULL) { g_error_free(error); error = NULL; }
    v = fake_item_get_property(&fw, "org.kde.StatusNotifierItem", "Status", &error);
    CHECK(v != NULL && strcmp(g_variant_get_string(v, NULL), "Active") == 0,
          "tray Status is Active");
    if (v != NULL) g_variant_unref(v);
    if (error != NULL) { g_error_free(error); error = NULL; }
    v = fake_item_get_property(&fw, "org.kde.StatusNotifierItem", "Category", &error);
    CHECK(v != NULL && strcmp(g_variant_get_string(v, NULL), "ApplicationStatus") == 0,
          "tray Category is ApplicationStatus");
    if (v != NULL) g_variant_unref(v);
    if (error != NULL) { g_error_free(error); error = NULL; }

    char *title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞") == 0, "initial tray title is '%s'",
          title != NULL ? title : "(null)");
    g_free(title);
    {
        GError *tok_err = NULL;
        GVariant *tok = fake_item_call(&fw, "ProvideXdgActivationToken",
                                       g_variant_new("(s)", "test-token"), &tok_err);
        CHECK(tok != NULL && tok_err == NULL, "ProvideXdgActivationToken accepted");
        if (tok != NULL) g_variant_unref(tok);
        if (tok_err != NULL) g_error_free(tok_err);
    }

    update_fixture("live.json");
    pump_for_ms(50);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ −46") == 0,
          "tray title updates while closed: '%s'", title != NULL ? title : "(null)");
    g_free(title);
    char *tip = item_tooltip_desc(&fw);
    CHECK(tip != NULL && strcmp(tip, "∞ −46") == 0, "tooltip description updates: '%s'",
          tip != NULL ? tip : "(null)");
    g_free(tip);
    CHECK(wf_ui_is_open() == 0, "popover stays closed while tray handles updates");
    check_iconpixmap(&fw, NULL, NULL);

    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "Activate opens the popover");
    CHECK(wf_ui_test_last_activation_token() != NULL &&
              strcmp(wf_ui_test_last_activation_token(), "test-token") == 0,
          "activation token reaches present path");
    pump_for_ms(80);
    GtkWidget *window = wf_ui_test_window();
    CHECK(gtk_widget_get_visible(window), "GTK window is visible");
    int win_w = gtk_widget_get_allocated_width(window);
    int win_h = gtk_widget_get_allocated_height(window);
    CHECK(win_w >= 356 && win_w <= 360, "window width is 356 (Xvfb non-composited): %d", win_w);
    CHECK(win_h >= 489 && win_h <= 491, "window height is 490 for live model: %d", win_h);
    check_accessible_names();

    /* All live controls. */
    check_clicks_empty("open");
    click_control(WF_CTRL_SCAN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "Scan now emits WF_CLICK_SCAN");
    CHECK(wf_ui_is_open() == 1, "Scan now keeps popover open");
    click_control(WF_CTRL_RECONNECT);
    CHECK(wf_ui_take_clicks() == WF_CLICK_RECONNECT, "Reconnect emits WF_CLICK_RECONNECT");
    click_control(WF_CTRL_AUTO);
    CHECK(wf_ui_take_clicks() == WF_CLICK_AUTO, "Auto switch emits WF_CLICK_AUTO");
    GtkWidget *auto_btn = wf_ui_test_control(WF_CTRL_AUTO);
    CHECK(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_btn)) == TRUE,
          "auto toggle stays at model state until model update");
    click_control(WF_CTRL_LOGIN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGIN, "Start at login emits WF_CLICK_LOGIN");
    GtkWidget *login_btn = wf_ui_test_control(WF_CTRL_LOGIN);
    CHECK(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(login_btn)) == TRUE,
          "login toggle stays at model state until model update");
    click_control(WF_CTRL_LOGS);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGS, "Open logs emits WF_CLICK_LOGS");
    CHECK(wf_ui_is_open() == 0, "Open logs hides the popover in tray mode");

    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "Activate reopens the popover");
    click_control(WF_CTRL_QUIT);
    CHECK(wf_ui_take_clicks() == WF_CLICK_QUIT, "Quit emits WF_CLICK_QUIT");
    CHECK(wf_ui_is_open() == 0, "Quit hides the popover");

    /* Activate toggles closed while open. */
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "Activate opens again");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "Activate closes an open popover");

    /* Model updates while open relayout and sync toggles/accessibility. */
    tray_activate(&fw, 1000, 12);
    update_fixture("live-best-notice.json");
    pump_for_ms(60);
    CHECK(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_btn)) == FALSE,
          "auto toggle mirrors model auto_on=false");
    CHECK(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(login_btn)) == FALSE,
          "login toggle mirrors model login_on=false");
    AtkObject *auto_acc = gtk_widget_get_accessible(auto_btn);
    CHECK(auto_acc != NULL && atk_object_get_description(auto_acc) != NULL &&
              strstr(atk_object_get_description(auto_acc), "monitoring") != NULL,
          "auto accessible description follows auto_caption");
    win_h = gtk_widget_get_allocated_height(window);
    CHECK(win_h == 484, "window height for 2 rows + notice is 484: %d", win_h);

    /* Permission view. */
    update_fixture("permission.json");
    pump_for_ms(60);
    CHECK(!gtk_widget_get_visible(wf_ui_test_control(WF_CTRL_SCAN)),
          "permission view hides Scan now");
    CHECK(!gtk_widget_get_visible(wf_ui_test_control(WF_CTRL_RECONNECT)),
          "permission view hides Reconnect");
    CHECK(!gtk_widget_get_visible(auto_btn), "permission view hides the auto toggle");
    CHECK(gtk_widget_get_visible(wf_ui_test_control(WF_CTRL_LOCATION)),
          "permission view shows the location button");
    CHECK(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_btn)) == FALSE,
          "permission view forces auto toggle off");
    AtkObject *loc_acc = gtk_widget_get_accessible(wf_ui_test_control(WF_CTRL_LOCATION));
    CHECK(loc_acc != NULL && strcmp(atk_object_get_name(loc_acc), "Open Location Settings…") == 0,
          "location accessible name uses permission_button text: '%s'",
          loc_acc != NULL && atk_object_get_name(loc_acc) != NULL
              ? atk_object_get_name(loc_acc) : "(null)");
    check_clicks_empty("permission view open");
    click_control(WF_CTRL_LOCATION);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOCATION_SETTINGS,
          "Open Location Settings emits WF_CLICK_LOCATION_SETTINGS");
    CHECK(wf_ui_is_open() == 0, "location button hides the popover in tray mode");
    tray_activate(&fw, 1000, 12);
    click_control(WF_CTRL_LOGIN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGIN, "permission view login still works");
    click_control(WF_CTRL_LOGS);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGS, "permission view logs still works");
    CHECK(wf_ui_is_open() == 0, "permission logs hides");
    tray_activate(&fw, 1000, 12);
    click_control(WF_CTRL_QUIT);
    CHECK(wf_ui_take_clicks() == WF_CLICK_QUIT, "permission view quit works");
    CHECK(wf_ui_is_open() == 0, "permission quit hides");

    /* Keyboard activation, focus traversal and Escape. */
    update_fixture("live.json");
    tray_activate(&fw, 1000, 12);
    GtkWidget *scan_btn = wf_ui_test_control(WF_CTRL_SCAN);
    GtkWidget *reconnect_btn = wf_ui_test_control(WF_CTRL_RECONNECT);
    gtk_widget_grab_focus(scan_btn);
    pump_for_ms(30);
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(window));
    CHECK(focus == scan_btn, "grab_focus puts focus on Scan now");
    synth_key(window, GDK_KEY_space);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "Space activates the focused control");
    gtk_widget_grab_focus(scan_btn);
    synth_key(window, GDK_KEY_Return);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "Return activates the focused control");
    synth_key(window, GDK_KEY_Tab);
    pump_for_ms(20);
    focus = gtk_window_get_focus(GTK_WINDOW(window));
    CHECK(focus == reconnect_btn, "Tab moves focus from Scan now to Reconnect");
    synth_key(window, GDK_KEY_Escape);
    pump_for_ms(20);
    CHECK(wf_ui_is_open() == 0, "Escape closes the popover");

    /* Focus-out closes after a short grace period; tray click during grace closes. */
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "popover open before focus-out test");
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(50);
    CHECK(wf_ui_is_open() == 1, "focus-out waits briefly before hiding");
    pump_for_ms(200);
    CHECK(wf_ui_is_open() == 0, "focus-out hides the popover");
    /* A tray click right after the focus-out hide is the click that moved
     * focus away, so it must not reopen the popover. */
    tray_activate(&fw, 1000, 12);
    pump_for_ms(40);
    CHECK(wf_ui_is_open() == 0, "tray click right after focus-out hide stays closed");
    pump_for_ms(420);
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "tray click opens again after the suppression window");
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(20);
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "tray Activate during focus-out grace closes (toggle)");

    /* Pump returns early on real input rather than waiting out its timeout. */
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "popover open for pump wake test");
    {
        double rx = 0, ry = 0, rw = 0, rh = 0;
        CHECK(wf_ui_test_control_rect(WF_CTRL_SCAN, &rx, &ry, &rw, &rh),
              "scan rect available for pump latency test");
        int ox = 0, oy = 0;
        window_origin(window, &ox, &oy);
        char cmd[256];
        snprintf(cmd, sizeof(cmd),
                 "sh -c 'sleep 0.25; xdotool mousemove %d %d click 1'",
                 (int)llround(ox + rx + rw / 2.0), (int)llround(oy + ry + rh / 2.0));
        GError *spawn_error = NULL;
        gboolean spawned = g_spawn_command_line_async(cmd, &spawn_error);
        CHECK(spawned, "scheduled delayed click for pump wake test");
        if (spawn_error != NULL) g_error_free(spawn_error);
        gint64 t0 = g_get_monotonic_time();
        wf_ui_pump(2.0);
        double elapsed = (double)(g_get_monotonic_time() - t0) / 1.0e6;
        CHECK(elapsed < 1.2, "pump returned after input in %.3fs (timeout was 2s)", elapsed);
        pump_for_ms(150);
        uint32_t pump_clicks = wf_ui_take_clicks();
        CHECK(pump_clicks == WF_CLICK_SCAN,
              "delayed scan click was recorded (0x%x)", pump_clicks);
    }

    /* Hostile strings and invalid JSON. */
    update_fixture("hostile.json");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "hostile model renders without closing");
    CHECK(gtk_widget_get_allocated_height(window) == 528,
          "hostile model height for 3 rows + notice is 528: %d", gtk_widget_get_allocated_height(window));
    title = item_title(&fw);
    CHECK(title != NULL && strstr(title, "<b>−46</b>") != NULL &&
              strstr(title, "& \"x\"") != NULL,
          "markup characters reach the tray title literally: '%s'",
          title != NULL ? title : "(null)");
    g_free(title);
    tip = item_tooltip_desc(&fw);
    CHECK(tip != NULL && strstr(tip, "&lt;b&gt;−46&lt;/b&gt;") != NULL &&
              strstr(tip, "&amp; &quot;x&quot;") != NULL,
          "tooltip escapes markup characters: '%s'", tip != NULL ? tip : "(null)");
    g_free(tip);
    check_accessible_names();

    update_json("{\"menu_title\":\"∞ Safe\"}");
    pump_for_ms(30);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Safe") == 0, "valid update sets title");
    g_free(title);
    update_json("{\"mode\":\"live\",\"menu_title\":\"\"}");
    pump_for_ms(30);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞") == 0, "empty menu_title falls back to infinity: '%s'",
          title != NULL ? title : "(null)");
    g_free(title);
    update_json("{\"mode\":\"live\",\"menu_title\":\"∞ Safe\"}");
    pump_for_ms(30);

    static const char *bad_updates[] = {
        "{\"menu_title\":\"BROKEN\"",
        "[]",
        "\"just a string\"",
        "42",
        "null",
        "{\"menu_title\":\"bad\",}",
        "{\"menu_title\":\"bad\\uD800\"}",
        "{\"menu_title\":\"trailing\"} garbage",
    };
    for (size_t i = 0; i < G_N_ELEMENTS(bad_updates); i++) {
        update_json(bad_updates[i]);
        title = item_title(&fw);
        CHECK(title != NULL && strcmp(title, "∞ Safe") == 0,
              "invalid JSON #%zu is ignored (%s)", i,
              title != NULL ? title : "(null)");
        g_free(title);
    }
    {
        /* 200 levels of nesting: valid JSON grammar but over our depth cap. */
        GString *deep = g_string_new("{\"menu_title\":\"deep\",\"x\":");
        for (int i = 0; i < 200; i++) g_string_append_c(deep, '[');
        g_string_append(deep, "1");
        for (int i = 0; i < 200; i++) g_string_append_c(deep, ']');
        g_string_append_c(deep, '}');
        wf_ui_update((const uint8_t *)deep->str, deep->len);
        g_string_free(deep, TRUE);
        title = item_title(&fw);
        CHECK(title != NULL && strcmp(title, "∞ Safe") == 0,
              "deeply nested JSON is rejected");
        g_free(title);
    }
    {
        static const uint8_t invalid_utf8[] = {
            '{', '"', 'm', 'e', 'n', 'u', '_', 't', 'i', 't', 'l', 'e', '"', ':', '"', 0xFF, 0xFE, '"', '}'
        };
        wf_ui_update(invalid_utf8, sizeof(invalid_utf8));
        title = item_title(&fw);
        CHECK(title != NULL && strcmp(title, "∞ Safe") == 0,
              "invalid UTF-8 update is ignored");
        g_free(title);
    }
    update_json("{\"mode\":\"live\",\"menu_title\":\"∞ bars\",\"rows\":[{\"ssid\":\"x\",\"sub\":\"s\",\"badge\":\"\",\"rssi\":\"−1\",\"rssi_unit\":\"dBm\",\"bars\":999,\"tone\":\"accent\"},{\"ssid\":\"y\",\"bars\":-5}]}");
    pump_for_ms(60);
    CHECK(wf_ui_is_open() == 1, "clamped bars model renders while open");
    CHECK(wf_ui_take_clicks() == 0u, "no clicks after hostile updates");

    /* Theme changes are followed at runtime. */
    GtkSettings *settings = gtk_settings_get_default();
    g_object_set(settings, "gtk-application-prefer-dark-theme", FALSE, "gtk-theme-name", "Adwaita", NULL);
    pump_for_ms(30);
    int dark0 = wf_ui_test_theme_dark();
    g_object_set(settings, "gtk-application-prefer-dark-theme", TRUE, NULL);
    pump_for_ms(30);
    int dark1 = wf_ui_test_theme_dark();
    g_object_set(settings, "gtk-application-prefer-dark-theme", FALSE, "gtk-theme-name", "Adwaita-dark", NULL);
    pump_for_ms(30);
    int dark2 = wf_ui_test_theme_dark();
    g_object_set(settings, "gtk-theme-name", "Adwaita", NULL);
    pump_for_ms(30);
    int dark3 = wf_ui_test_theme_dark();
    CHECK(dark0 == 0, "light theme detected initially (got %d)", dark0);
    CHECK(dark1 == 1, "prefer-dark-theme is followed (got %d)", dark1);
    CHECK(dark2 == 1, "dark theme name is followed (got %d)", dark2);
    CHECK(dark3 == 0, "light theme is followed back (got %d)", dark3);
    CHECK(check_iconpixmap(&fw, NULL, NULL), "icon pixmaps still valid after theme change");
    check_accessible_names();

    /* Tray host disappears while the popover is closed: fallback window appears. */
    update_fixture("live.json");
    pump_for_ms(40);
    if (wf_ui_is_open()) {
        tray_activate(&fw, 1000, 12);
    }
    CHECK(wf_ui_is_open() == 0, "popover hidden before watcher disappears");
    CHECK(call_watcher_release(&fw), "fake watcher released its bus name");
    CHECK(wait_tray_state(1, 2000), "tray availability drops when watcher vanishes");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0, "fallback waits for grace after a watcher loss");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback window appears after grace when the tray host vanishes");
    CHECK(wf_ui_test_no_tray_mode() == 1, "no-tray mode is active");
    click_control(WF_CTRL_SCAN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "fallback window controls work");
    click_control(WF_CTRL_LOGS);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGS, "fallback logs emits bit");
    CHECK(wf_ui_is_open() == 1, "fallback window stays visible after logs");
    synth_focus_out(window);
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback window ignores focus-out");

    /* Watcher comes back: registration resumes and focus-out works again. */
    CHECK(call_watcher_acquire(&fw), "fake watcher re-acquired its bus name");
    gboolean back = FALSE;
    for (int i = 0; i < 100 && !back; i++) {
        pump_for_ms(20);
        if (wf_ui_test_tray_state() == 2) back = TRUE;
    }
    CHECK(back, "tray registration resumes when the watcher returns");
    CHECK(wf_ui_is_open() == 1, "window stays visible while transitioning back to tray");
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 0, "focus-out hides after returning to tray mode");

    /* Update title while closed still reaches the tray. */
    update_json("{\"mode\":\"live\",\"menu_title\":\"∞ closed\"}");
    pump_for_ms(30);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ closed") == 0,
          "closed popover title update reaches tray: '%s'",
          title != NULL ? title : "(null)");
    g_free(title);

    CHECK(g_failures == 0, "behavior suite has no failures");
}

static void test_no_host(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, FALSE), "fake watcher owns name with no host registered");
    wf_ui_test_set_tray_grace_ms(250);
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(wf_ui_test_tray_state() == 1, "watcher without host means tray unavailable");
    CHECK(wf_ui_is_open() == 0, "no-host fallback waits for the grace period");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback popover window is shown after grace with no host");
    CHECK(wf_ui_test_no_tray_mode() == 1, "no-tray mode active");
    CHECK(fw.registered_service == NULL, "item is not registered while no host exists");
    fake_watcher_emit_host_changed(&fw, TRUE);
    CHECK(wait_tray_state(2, 2000), "host registration property change registers the item");
    CHECK(fw.registered_service != NULL, "fake host now saw the item");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0,
          "auto-opened unused fallback window hides when the host appears");
    CHECK(wf_ui_test_no_tray_mode() == 0, "no-tray mode is cleared");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "tray can reopen the popover after auto-hide");
    GtkWidget *window = wf_ui_test_window();
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 0, "focus-out hides once a host is available");
    CHECK(g_failures == 0, "no-host suite has no failures");
}

static void test_no_tray(void) {
    wf_ui_test_set_tray_grace_ms(250);
    wf_app_init();
    wf_ui_init();
    CHECK(wait_tray_state(1, 1500), "no watcher on the bus means tray unavailable");
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0, "fallback window waits for grace with no tray host");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback window opens automatically after grace with no tray host");
    CHECK(wf_ui_test_no_tray_mode() == 1, "no-tray mode active");
    GtkWidget *window = wf_ui_test_window();
    CHECK(gtk_widget_get_visible(window), "fallback window visible");
    check_accessible_names();
    {
        uint32_t stray = wf_ui_take_clicks();
        CHECK(stray == 0u, "no stray clicks (got 0x%x)", stray);
    }
    click_control(WF_CTRL_SCAN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "fallback Scan now works");
    click_control(WF_CTRL_LOGIN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGIN, "fallback Start at login works");
    click_control(WF_CTRL_LOGS);
    CHECK(wf_ui_take_clicks() == WF_CLICK_LOGS, "fallback Open logs emits bit");
    CHECK(wf_ui_is_open() == 1, "fallback window stays visible after logs");
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback window ignores focus-out");
    synth_key(window, GDK_KEY_Escape);
    pump_for_ms(30);
    CHECK(wf_ui_is_open() == 1, "Escape does not hide the only window");
    /* WM close request quits instead of leaving an invisible process. */
    GdkEvent *del = gdk_event_new(GDK_DELETE);
    del->any.window = g_object_ref(gtk_widget_get_window(window));
    del->any.send_event = TRUE;
    gtk_main_do_event(del);
    gdk_event_free(del);
    CHECK(wf_ui_take_clicks() == WF_CLICK_QUIT, "window close request emits WF_CLICK_QUIT");
    CHECK(wf_ui_is_open() == 1, "window stays until the app stops");
    click_control(WF_CTRL_QUIT);
    CHECK(wf_ui_take_clicks() == WF_CLICK_QUIT, "fallback Quit button emits bit");
    CHECK(g_failures == 0, "no-tray suite has no failures");
}

static void test_no_bus(void) {
    g_unsetenv("DBUS_SESSION_BUS_ADDRESS");
    g_unsetenv("DBUS_STARTER_ADDRESS");
    wf_ui_test_set_tray_grace_ms(250);
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(wf_ui_test_tray_state() == 1, "missing session bus means tray unavailable");
    CHECK(wf_ui_is_open() == 0, "fallback waits for grace without D-Bus");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "fallback window opens automatically after grace without D-Bus");
    click_control(WF_CTRL_SCAN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "controls work without D-Bus");
    CHECK(g_failures == 0, "no-bus suite has no failures");
}

static double cpu_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}

static void test_idle(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for idle test");
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered for idle test");
    CHECK(wf_ui_is_open() == 0, "popover closed for idle test");
    pump_for_ms(100);
    double before = cpu_ms();
    for (int i = 0; i < 10; i++) {
        wf_ui_pump(0.5);
    }
    double closed_ms = cpu_ms() - before;
    printf("MEASURE closed idle 5.0s pump(0.5): cpu_ms=%.3f\n", closed_ms);
    CHECK(closed_ms < 80.0, "closed popover idle CPU is near zero: %.3f ms over 5 s", closed_ms);

    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "open popover for idle measurement");
    pump_for_ms(100);
    before = cpu_ms();
    for (int i = 0; i < 20; i++) {
        wf_ui_pump(0.1);
    }
    double open_ms = cpu_ms() - before;
    printf("MEASURE open idle 2.0s pump(0.1): cpu_ms=%.3f\n", open_ms);
    CHECK(open_ms < 150.0, "open popover idle CPU stays low: %.3f ms over 2 s", open_ms);
    CHECK(g_failures == 0, "idle suite has no failures");
}

static void test_second_instance(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for second-instance test");
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered for second-instance test");
    CHECK(wf_ui_is_open() == 0, "popover closed before second launch");
    char exe[1024];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    CHECK(n > 0, "resolve own executable for second launch");
    if (n <= 0) return;
    exe[n] = '\0';
    char *errfile = g_strdup_printf("%s/whyfy-second-%ld.err", g_get_tmp_dir(), (long)getpid());
    remove(errfile);
    const char *script = "exec \"$1\" second-instance-child \"$2\" 2>\"$3\"";
    char *argv[] = { (char *)"sh", (char *)"-c", (char *)script, (char *)"sh",
                     exe, (char *)g_fixtures, errfile, NULL };
    GPid pid = 0;
    GError *error = NULL;
    gboolean spawned = g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_SEARCH_PATH,
                                     NULL, NULL, &pid, &error);
    CHECK(spawned, "spawn second Whyfy process");
    if (!spawned) {
        if (error != NULL) g_error_free(error);
        g_free(errfile);
        return;
    }
    int status = 0;
    gboolean exited = FALSE;
    gint64 end = g_get_monotonic_time() + 5000 * 1000;
    while (g_get_monotonic_time() < end) {
        wf_ui_pump(0.02);
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            exited = TRUE;
            break;
        }
    }
    if (!exited) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    CHECK(exited && WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "second instance exits cleanly after signaling (exited=%d status=%d)",
          exited, status);
    char *errtext = NULL;
    gsize errlen = 0;
    if (g_file_get_contents(errfile, &errtext, &errlen, NULL)) {
        CHECK(strstr(errtext, "another instance is already running") != NULL,
              "second instance prints one clear handover line to stderr: '%s'",
              errtext);
        g_free(errtext);
    } else {
        CHECK(FALSE, "second instance wrote its stderr handover line");
    }
    remove(errfile);
    g_free(errfile);
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "second launch opens the running popover");
    CHECK(wf_ui_take_clicks() == 0u, "second launch does not synthesize clicks");
    /* Close it again through the tray toggle. */
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "tray toggles the popover closed after second launch");
    CHECK(g_failures == 0, "second-instance suite has no failures");
}

static void test_second_instance_child(void) {
    wf_app_init();
    fprintf(stderr, "FAIL: second instance did not hand off to the running instance\n");
    exit(1);
}

static uint32_t rnd_next(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void test_menu(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for DBusMenu test");
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered for DBusMenu test");

    GError *error = NULL;
    GVariant *v = fake_item_get_property(&fw, "org.kde.StatusNotifierItem", "Menu", &error);
    CHECK(v != NULL && g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH) &&
              strcmp(g_variant_get_string(v, NULL), "/MenuBar") == 0,
          "SNI Menu points to /MenuBar: '%s'",
          v != NULL && g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH)
              ? g_variant_get_string(v, NULL) : "(none)");
    if (v != NULL) g_variant_unref(v);
    if (error != NULL) { g_error_free(error); error = NULL; }
    v = fake_item_get_property(&fw, "org.kde.StatusNotifierItem", "ItemIsMenu", &error);
    CHECK(v != NULL && g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) &&
              g_variant_get_boolean(v) == FALSE,
          "ItemIsMenu is false so KDE/Xfce/Cinnamon keep sending Activate");
    if (v != NULL) g_variant_unref(v);
    if (error != NULL) { g_error_free(error); error = NULL; }

    GVariant *ver = fake_menu_get_property(&fw, "Version", &error);
    CHECK(ver != NULL && g_variant_get_uint32(ver) == 3, "DBusMenu Version is 3");
    if (ver != NULL) g_variant_unref(ver);
    if (error != NULL) { g_error_free(error); error = NULL; }
    GVariant *status = fake_menu_get_property(&fw, "Status", &error);
    CHECK(status != NULL && strcmp(g_variant_get_string(status, NULL), "normal") == 0,
          "DBusMenu Status is normal");
    if (status != NULL) g_variant_unref(status);
    if (error != NULL) { g_error_free(error); error = NULL; }

    char labels[8][64];
    int count = 0, auto_state = -1;
    guint32 rev_before = 0, rev_after = 0;
    CHECK(read_menu_layout(&fw, labels, 8, &count, &auto_state, &rev_before),
          "GetLayout returns a valid root menu");
    CHECK(count == 4 && strcmp(labels[0], "Open Whyfy") == 0 &&
              strcmp(labels[1], "Scan now") == 0 &&
              strcmp(labels[2], "Auto switch") == 0 &&
              strcmp(labels[3], "Quit") == 0,
          "DBusMenu has Open Whyfy, Scan now, Auto switch, Quit");
    CHECK(auto_state == 1, "Auto switch is checked when auto_on is true (got %d)", auto_state);

    g_menu_layout_signals = 0;
    guint sub = g_dbus_connection_signal_subscribe(
        fw.conn, NULL, "com.canonical.dbusmenu", "LayoutUpdated", "/MenuBar", NULL,
        G_DBUS_SIGNAL_FLAGS_NONE, menu_layout_signal_cb, &g_menu_layout_signals, NULL);
    update_fixture("live-best-notice.json");
    pump_for_ms(80);
    CHECK(read_menu_layout(&fw, labels, 8, &count, &auto_state, &rev_after),
          "GetLayout after auto_on change");
    CHECK(auto_state == 0, "Auto switch is unchecked when auto_on is false (got %d)", auto_state);
    CHECK(rev_after > rev_before, "menu revision increases on state change (%u -> %u)",
          rev_before, rev_after);
    pump_for_ms(60);
    CHECK(g_menu_layout_signals >= 1, "LayoutUpdated signal emitted (%d)",
          g_menu_layout_signals);
    g_dbus_connection_signal_unsubscribe(fw.conn, sub);
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(read_menu_layout(&fw, labels, 8, &count, &auto_state, NULL) && auto_state == 1,
          "Auto switch returns to checked with live model");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 1,
          "Scan now is enabled while Wi-Fi is on");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 1,
          "Auto switch is enabled in live mode");

    /* Starting: app.blood ignores clicks until startup finishes. */
    update_json("{\"mode\":\"live\",\"chip\":\"Starting\",\"ssid\":\"Starting…\",\"menu_title\":\"∞ ?\",\"auto_on\":true}");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 0,
          "Scan now is disabled while starting");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 0,
          "Auto switch is disabled while starting");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "toggle-state") == 0,
          "Auto switch is unchecked while starting");
    CHECK(wf_ui_take_clicks() == 0u, "clicks empty before starting menu click");
    CHECK(menu_event(&fw, WF_SNI_MENU_AUTO, "clicked"), "starting Auto switch event accepted");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == 0u, "starting Auto switch emits no click");
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 1 &&
              menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 1 &&
              menu_prop_int(&fw, WF_SNI_MENU_AUTO, "toggle-state") == 1,
          "both menu actions return to normal after starting");

    /* Wi-Fi off: the app skips manual scans, so Scan now is disabled. */
    update_fixture("live-offline.json");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 0,
          "Scan now is disabled while Wi-Fi is off");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 1,
          "Auto switch stays toggleable while Wi-Fi is off");
    CHECK(wf_ui_take_clicks() == 0u, "clicks empty before Wi-Fi-off menu click");
    CHECK(menu_event(&fw, WF_SNI_MENU_SCAN, "clicked"), "disabled Scan now event accepted");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == 0u, "disabled Scan now emits no click");

    /* No adapter/service: the app also drops manual scan requests. */
    update_json("{\"mode\":\"live\",\"chip\":\"Wi-Fi unavailable\",\"ssid\":\"Wi-Fi unavailable\"}");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 0,
          "Scan now is disabled when Wi-Fi is unavailable");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 1,
          "Auto switch stays toggleable when Wi-Fi is unavailable");

    /* Permission mode: both actions are hidden from the popover (and ignored
     * by the app until allowed), so neither may look active in the tray menu. */
    update_fixture("permission.json");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 0,
          "Scan now is disabled in permission mode");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 0,
          "Auto switch is disabled in permission mode");
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_AUTO, "toggle-state") == 0,
          "Auto switch is unchecked in permission mode");
    CHECK(wf_ui_take_clicks() == 0u, "clicks empty before permission menu click");
    CHECK(menu_event(&fw, WF_SNI_MENU_AUTO, "clicked"), "disabled Auto switch event accepted");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == 0u, "disabled Auto switch emits no click");

    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(menu_prop_int(&fw, WF_SNI_MENU_SCAN, "enabled") == 1 &&
              menu_prop_int(&fw, WF_SNI_MENU_AUTO, "enabled") == 1,
          "both menu actions return to enabled with live model");

    /* GetGroupProperties + GetProperty + AboutToShow. */
    GVariantBuilder ids_b;
    g_variant_builder_init(&ids_b, G_VARIANT_TYPE("ai"));
    for (int i = 0; i <= 4; i++) g_variant_builder_add(&ids_b, "i", i);
    GVariant *ids_v = g_variant_builder_end(&ids_b);
    GVariant *group = fake_menu_call(
        &fw, "GetGroupProperties",
        g_variant_new("(@ai@as)", ids_v, g_variant_new_strv(NULL, 0)),
        G_VARIANT_TYPE("(a(ia{sv}))"), &error);
    CHECK(group != NULL, "GetGroupProperties succeeds");
    if (group != NULL) {
        GVariant *arr = g_variant_get_child_value(group, 0);
        CHECK(g_variant_n_children(arr) == 5, "GetGroupProperties returns 5 items");
        g_variant_unref(arr);
        g_variant_unref(group);
    }
    if (error != NULL) { g_error_free(error); error = NULL; }
    GVariant *ts = fake_menu_call(&fw, "GetProperty",
                                  g_variant_new("(is)", WF_SNI_MENU_AUTO, "toggle-state"),
                                  G_VARIANT_TYPE("(v)"), &error);
    CHECK(ts != NULL && g_variant_is_of_type(g_variant_get_child_value(ts, 0),
                                             G_VARIANT_TYPE_VARIANT),
          "GetProperty returns a variant");
    if (ts != NULL) {
        GVariant *iv = g_variant_get_child_value(ts, 0);
        GVariant *inner = g_variant_get_variant(iv);
        CHECK(g_variant_get_int32(inner) == 1, "GetProperty toggle-state is 1");
        g_variant_unref(inner);
        g_variant_unref(iv);
        g_variant_unref(ts);
    }
    if (error != NULL) { g_error_free(error); error = NULL; }
    GVariant *about = fake_menu_call(&fw, "AboutToShow",
                                     g_variant_new("(i)", 0),
                                     G_VARIANT_TYPE("(b)"), &error);
    CHECK(about != NULL && g_variant_get_boolean(g_variant_get_child_value(about, 0)) == FALSE,
          "AboutToShow returns needUpdate=false");
    if (about != NULL) g_variant_unref(about);
    if (error != NULL) { g_error_free(error); error = NULL; }

    /* Menu actions map to the existing click bits and Open toggles the popover. */
    CHECK(wf_ui_is_open() == 0, "popover closed before menu actions");
    CHECK(menu_event(&fw, 0, "opened"), "menu opened event accepted");
    pump_for_ms(30);
    CHECK(wf_ui_is_open() == 0 && wf_ui_take_clicks() == 0u,
          "menu opened event is ignored");
    CHECK(menu_event(&fw, WF_SNI_MENU_SCAN, "clicked"), "Scan now menu clicked");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "Scan now menu emits WF_CLICK_SCAN");
    CHECK(menu_event(&fw, WF_SNI_MENU_AUTO, "clicked"), "Auto switch menu clicked");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == WF_CLICK_AUTO, "Auto switch menu emits WF_CLICK_AUTO");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "Open Whyfy menu clicked");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "Open Whyfy opens the popover");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "Open Whyfy toggled while open");
    pump_for_ms(60);
    CHECK(wf_ui_is_open() == 0, "Open Whyfy closes the visible popover");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "Open Whyfy reopened");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "Open Whyfy opens again");
    CHECK(menu_event(&fw, WF_SNI_MENU_QUIT, "clicked"), "Quit menu clicked");
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == WF_CLICK_QUIT, "Quit menu emits WF_CLICK_QUIT");
    CHECK(wf_ui_is_open() == 0, "Quit menu hides the popover");

    /* EventGroup routes valid ids and reports unknown ones. */
    GVariantBuilder eg;
    g_variant_builder_init(&eg, G_VARIANT_TYPE("a(isvu)"));
    g_variant_builder_add(&eg, "(isvu)", WF_SNI_MENU_SCAN, "clicked",
                          g_variant_new_int32(0), (guint32)0);
    g_variant_builder_add(&eg, "(isvu)", 99, "clicked",
                          g_variant_new_int32(0), (guint32)0);
    GVariant *eg_v = g_variant_builder_end(&eg);
    GVariant *eg_reply = fake_menu_call(&fw, "EventGroup",
                                        g_variant_new("(@a(isvu))", eg_v),
                                        G_VARIANT_TYPE("(ai)"), &error);
    CHECK(eg_reply != NULL, "EventGroup succeeds");
    if (eg_reply != NULL) {
        GVariant *errs = g_variant_get_child_value(eg_reply, 0);
        CHECK(g_variant_n_children(errs) == 1, "EventGroup reports unknown id");
        g_variant_unref(errs);
        g_variant_unref(eg_reply);
    }
    if (error != NULL) { g_error_free(error); error = NULL; }
    pump_for_ms(40);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "EventGroup click emits bit");

    /* SecondaryActivate and ContextMenu present the popover (not toggle). */
    GVariant *ctx = fake_item_call(&fw, "ContextMenu", g_variant_new("(ii)", 10, 20), &error);
    if (ctx != NULL) g_variant_unref(ctx);
    pump_for_ms(80);
    CHECK(error == NULL, "ContextMenu succeeds");
    if (error != NULL) { g_error_free(error); error = NULL; }
    CHECK(wf_ui_is_open() == 1, "ContextMenu opens the popover");
    ctx = fake_item_call(&fw, "ContextMenu", g_variant_new("(ii)", 10, 20), &error);
    if (ctx != NULL) g_variant_unref(ctx);
    pump_for_ms(60);
    CHECK(error == NULL && wf_ui_is_open() == 1, "ContextMenu keeps a visible popover open");
    if (error != NULL) { g_error_free(error); error = NULL; }
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "Activate still closes after menu interactions");
    GVariant *sec = fake_item_call(&fw, "SecondaryActivate", g_variant_new("(ii)", 10, 20), &error);
    if (sec != NULL) g_variant_unref(sec);
    pump_for_ms(80);
    CHECK(error == NULL, "SecondaryActivate succeeds");
    if (error != NULL) { g_error_free(error); error = NULL; }
    CHECK(wf_ui_is_open() == 1, "SecondaryActivate opens the popover");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "Activate toggles it closed again");

    /* Unfocused popover closes from tray icon, menu and focused Escape. */
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "menu opens unfocused popover");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "menu-open popover is visible (unfocused)");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "unfocused popover closes from the tray icon");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "tray opens popover again");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "menu closes unfocused popover");
    pump_for_ms(60);
    CHECK(wf_ui_is_open() == 0, "unfocused popover closes from the menu");
    {
        GError *tok_err = NULL;
        GVariant *tok = fake_item_call(&fw, "ProvideXdgActivationToken",
                                       g_variant_new("(s)", "menu-token"), &tok_err);
        CHECK(tok != NULL && tok_err == NULL, "ProvideXdgActivationToken before menu Open");
        if (tok != NULL) g_variant_unref(tok);
        if (tok_err != NULL) g_error_free(tok_err);
    }
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "menu Open with activation token");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "tokenized menu Open opens the popover");
    CHECK(wf_ui_test_last_activation_token() != NULL &&
              strcmp(wf_ui_test_last_activation_token(), "menu-token") == 0,
          "menu activation token reaches present path");
    /* Escape once focused closes it. */
    focus_window(wf_ui_test_window());
    synth_key(wf_ui_test_window(), GDK_KEY_Escape);
    pump_for_ms(40);
    CHECK(wf_ui_is_open() == 0, "Escape closes the focused popover");
    /* Menu Open still opens after focus-out auto-hid the popover. */
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "open before focus-out");
    pump_for_ms(80);
    refocus_popover();
    synth_focus_out(wf_ui_test_window());
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 0, "focus-out auto-hides before late menu open");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "menu Open after focus-out hide");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "menu Open opens even right after focus-out hide");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 0, "tray closes after late menu open");
    CHECK(g_failures == 0, "menu suite has no failures");
}

static void test_grace(void) {
    wf_ui_test_set_tray_grace_ms(250);
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0, "no-tray startup stays hidden during grace");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "no-tray startup opens fallback after grace");
    CHECK(wf_ui_test_no_tray_mode() == 1, "fallback is in no-tray mode");

    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "watcher appears after fallback startup");
    CHECK(wait_tray_state(2, 3000), "tray registers when watcher appears");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0, "auto-opened unused fallback hides when tray appears");
    CHECK(wf_ui_test_no_tray_mode() == 0, "no-tray mode cleared after tray arrives");

    CHECK(call_watcher_release(&fw), "watcher released for watcher-loss grace test");
    CHECK(wait_tray_state(1, 2000), "tray unavailable after watcher loss");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 0, "watcher loss does not pop a window during grace");
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 1, "watcher loss opens fallback after grace");
    click_control(WF_CTRL_SCAN);
    CHECK(wf_ui_take_clicks() == WF_CLICK_SCAN, "fallback control works after grace");
    CHECK(call_watcher_acquire(&fw), "watcher reacquired after fallback use");
    gboolean back = FALSE;
    for (int i = 0; i < 100 && !back; i++) {
        pump_for_ms(20);
        if (wf_ui_test_tray_state() == 2) back = TRUE;
    }
    CHECK(back, "tray registers again when watcher returns");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "user-used fallback window stays visible when tray returns");
    GtkWidget *window = wf_ui_test_window();
    refocus_popover();
    synth_focus_out(window);
    pump_for_ms(250);
    CHECK(wf_ui_is_open() == 0, "focus-out hides user-used window after tray returns");

    CHECK(call_watcher_release(&fw), "watcher released while popover hidden");
    CHECK(wait_tray_state(1, 2000), "tray unavailable while popover hidden");
    pump_for_ms(60);
    CHECK(wf_ui_is_open() == 0, "hidden popover stays hidden just after watcher loss");
    CHECK(call_watcher_acquire(&fw), "watcher reacquired within grace");
    back = FALSE;
    for (int i = 0; i < 100 && !back; i++) {
        pump_for_ms(20);
        if (wf_ui_test_tray_state() == 2) back = TRUE;
    }
    CHECK(back, "tray registers again within grace");
    pump_for_ms(400);
    CHECK(wf_ui_is_open() == 0, "watcher restart within grace never pops up a window");
    CHECK(g_failures == 0, "grace suite has no failures");
}

static void test_retry(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for retry test");
    fw.fail_host_property_count = 1;
    fw.fail_register_count = 1;
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 5000), "tray registers after host-query and register failures");
    CHECK(fw.host_property_calls >= 2, "host query retried after failure (%d calls)",
          fw.host_property_calls);
    CHECK(fw.register_calls >= 2, "registration retried after failure (%d calls)",
          fw.register_calls);
    CHECK(wf_ui_is_open() == 0, "transient registration failures do not open a fallback window");
    CHECK(g_failures == 0, "retry suite has no failures");
}

static void test_retry_timeout(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for timeout retry test");
    fw.drop_register_count = 1;
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    gint64 t0 = g_get_monotonic_time();
    CHECK(wait_tray_state(2, 6000), "tray registers after a registration timeout retry");
    double elapsed = (double)(g_get_monotonic_time() - t0) / 1.0e6;
    CHECK(fw.register_calls >= 2, "registration retried after timeout (%d calls)",
          fw.register_calls);
    CHECK(elapsed >= 1.4, "timeout retry took at least the D-Bus timeout (%.2fs)", elapsed);
    CHECK(g_failures == 0, "timeout retry suite has no failures");
}

static void test_limits(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for size-limit test");
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered for size-limit test");
    tray_activate(&fw, 1000, 12);
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "popover open for size-limit test");
    update_json("{\"mode\":\"live\",\"menu_title\":\"∞ Base\",\"ssid\":\"Base\",\"rows\":[{\"ssid\":\"Base\",\"rssi\":\"−50\",\"rssi_unit\":\"dBm\",\"tone\":\"normal\"}]}");
    pump_for_ms(50);
    char *title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Base") == 0, "base title set");
    g_free(title);
    GtkWidget *window = wf_ui_test_window();
    int base_h = gtk_widget_get_allocated_height(window);

    GString *big = g_string_new("{\"mode\":\"live\",\"menu_title\":\"∞ Huge\",\"pad\":\"");
    for (int i = 0; i < 70000; i++) g_string_append_c(big, 'a');
    g_string_append(big, "\"}");
    CHECK(big->len > 65536, "oversized JSON fixture is %zu bytes", big->len);
    wf_ui_update((const uint8_t *)big->str, (uint64_t)big->len);
    g_string_free(big, TRUE);
    pump_for_ms(40);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Base") == 0,
          "oversized JSON (>64 KiB) is ignored: '%s'", title != NULL ? title : "(null)");
    g_free(title);

    GString *long_str = g_string_new("{\"mode\":\"live\",\"menu_title\":\"∞ Long\",\"ssid\":\"");
    for (int i = 0; i < 1100; i++) g_string_append_c(long_str, 'x');
    g_string_append(long_str, "\"}");
    wf_ui_update((const uint8_t *)long_str->str, (uint64_t)long_str->len);
    g_string_free(long_str, TRUE);
    pump_for_ms(40);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Base") == 0,
          "string over 1024 bytes is ignored: '%s'", title != NULL ? title : "(null)");
    g_free(title);

    GString *long_body = g_string_new("{\"mode\":\"permission\",\"menu_title\":\"∞ Perm\",\"permission_title\":\"T\",\"permission_body\":\"");
    for (int i = 0; i < 1100; i++) g_string_append_c(long_body, 'w');
    g_string_append(long_body, "\"}");
    wf_ui_update((const uint8_t *)long_body->str, (uint64_t)long_body->len);
    g_string_free(long_body, TRUE);
    pump_for_ms(40);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Base") == 0,
          "oversized permission body cannot grow the window: '%s'",
          title != NULL ? title : "(null)");
    g_free(title);
    CHECK(gtk_widget_get_allocated_height(window) == base_h,
          "window height unchanged after rejected large text (%d)", base_h);

    GString *rows = g_string_new("{\"mode\":\"live\",\"menu_title\":\"∞ Rows\",\"auto_caption\":\"c\",\"rows\":[");
    for (int i = 0; i < 100; i++) {
        if (i > 0) g_string_append_c(rows, ',');
        g_string_append_printf(rows, "{\"ssid\":\"R%d\",\"rssi\":\"−50\",\"rssi_unit\":\"dBm\",\"tone\":\"normal\"}", i);
    }
    g_string_append(rows, "],\"spark\":[");
    for (int i = 0; i < 1000; i++) {
        if (i > 0) g_string_append_c(rows, ',');
        g_string_append_printf(rows, "%d", -50 - (i % 20));
    }
    g_string_append(rows, "]}");
    wf_ui_update((const uint8_t *)rows->str, (uint64_t)rows->len);
    g_string_free(rows, TRUE);
    pump_for_ms(80);
    title = item_title(&fw);
    CHECK(title != NULL && strcmp(title, "∞ Rows") == 0, "bounded rows model applies");
    g_free(title);
    CHECK(wf_ui_test_model_rows() == 8, "rows are capped at 8 (got %d)",
          wf_ui_test_model_rows());
    CHECK(wf_ui_test_model_spark() == 512, "spark samples capped at 512 (got %d)",
          wf_ui_test_model_spark());
    CHECK(gtk_widget_get_allocated_height(window) == 710,
          "8-row window height stays bounded at 710 (got %d)",
          gtk_widget_get_allocated_height(window));
    {
        const char *chip = "Auto switch is off";
        double m = wf_measure_text(chip, 10.0, PANGO_WEIGHT_SEMIBOLD, 0.0, FALSE);
        CHECK(wf_ui_test_text_fits(chip, 10.0, PANGO_WEIGHT_SEMIBOLD, 0.0, m + 2.0) == 1,
              "nearby chip 'Auto switch is off' fits with piggybacked 2px slack");
    }
    CHECK(g_failures == 0, "limits suite has no failures");
}

static void test_fuzz(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for fuzz test");
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered for fuzz test");
    tray_activate(&fw, 1000, 12);
    CHECK(wf_ui_is_open() == 1, "popover open for fuzz test");
    uint32_t seed = 0x5eed1234u;
    for (int i = 0; i < 3000; i++) {
        uint8_t buf[256];
        size_t len = (size_t)(rnd_next(&seed) % sizeof(buf));
        for (size_t j = 0; j < len; j++) {
            buf[j] = (uint8_t)(rnd_next(&seed) & 0xFFu);
        }
        wf_ui_update(buf, (uint64_t)len);
        if ((i % 50) == 0) {
            wf_ui_pump(0.005);
        }
    }
    static const char *pieces[] = {
        "Café", "日本語", "🌐", "<b>", "&", "\"", "'", "\\", "\\u00e9", "\\uD83D\\uDE00",
        "\\uD800", "{{", "}}", "spark", "-999999999999999999999", "0", "1e309", "null",
        "true", "false", "\\u0000", "\\n", "\\t", " very long text   ",
    };
    for (int i = 0; i < 400; i++) {
        GString *json = g_string_new("{\"mode\":\"");
        g_string_append(json, (rnd_next(&seed) & 1u) ? "live" : "permission");
        g_string_append(json, "\",\"menu_title\":\"");
        for (int k = 0; k < 6; k++) {
            g_string_append(json, pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)]);
        }
        g_string_append(json, "\",\"ssid\":\"");
        for (int k = 0; k < 10; k++) {
            g_string_append(json, pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)]);
        }
        g_string_append(json, "\",\"rows\":[{\"ssid\":\"");
        for (int k = 0; k < 8; k++) {
            g_string_append(json, pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)]);
        }
        g_string_append_printf(json,
            "\",\"sub\":\"%s\",\"badge\":\"%s\",\"rssi\":\"−46\",\"rssi_unit\":\"dBm\","
            "\"bars\":%u,\"tone\":\"%s\",\"current\":%s,\"best\":%s}],\"spark\":[%d,%d],"
            "\"auto_on\":%s,\"login_on\":%s,\"notice\":\"%s\",\"permission_button\":\"%s\"}",
            pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)],
            pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)],
            rnd_next(&seed) % 10u,
            (rnd_next(&seed) & 1u) ? "accent" : "weak",
            (rnd_next(&seed) & 1u) ? "true" : "false",
            (rnd_next(&seed) & 1u) ? "true" : "false",
            (int)(rnd_next(&seed) % 200u) - 100, (int)(rnd_next(&seed) % 200u) - 100,
            (rnd_next(&seed) & 1u) ? "true" : "false",
            (rnd_next(&seed) & 1u) ? "true" : "false",
            pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)],
            pieces[rnd_next(&seed) % G_N_ELEMENTS(pieces)]);
        wf_ui_update((const uint8_t *)json->str, (uint64_t)json->len);
        g_string_free(json, TRUE);
        if ((i % 20) == 0) {
            wf_ui_pump(0.005);
        }
    }
    update_fixture("live.json");
    pump_for_ms(80);
    CHECK(wf_ui_is_open() == 1, "popover survives fuzzed JSON updates");
    CHECK(wf_ui_take_clicks() == 0u, "fuzzing does not record clicks");
    CHECK(g_failures == 0, "fuzz suite has no failures");
}

static void test_wayland(void) {
    FakeWatcher fw;
    CHECK(fake_watcher_start(&fw, TRUE), "fake watcher for Wayland test");
    wf_app_init();
    wf_ui_init();
    CHECK(wf_ui_test_is_wayland() == 1, "harness is running on a Wayland display");
    update_fixture("live.json");
    CHECK(wait_tray_state(2, 3000), "tray registered on Wayland");
    GError *error = NULL;
    GVariant *tok = fake_item_call(&fw, "ProvideXdgActivationToken",
                                   g_variant_new("(s)", "wayland-activation-token"),
                                   &error);
    CHECK(tok != NULL && error == NULL, "ProvideXdgActivationToken on Wayland");
    if (tok != NULL) g_variant_unref(tok);
    if (error != NULL) { g_error_free(error); error = NULL; }
    tray_activate(&fw, 0, 0);
    pump_for_ms(200);
    CHECK(wf_ui_is_open() == 1, "Wayland popover opens after token + Activate");
    CHECK(wf_ui_test_last_activation_token() != NULL &&
              strcmp(wf_ui_test_last_activation_token(), "wayland-activation-token") == 0,
          "Wayland activation token reaches present path");
    tray_activate(&fw, 0, 0);
    pump_for_ms(120);
    CHECK(wf_ui_is_open() == 0, "Wayland popover closes from tray icon");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "Wayland menu Open");
    pump_for_ms(200);
    CHECK(wf_ui_is_open() == 1, "Wayland popover opens from menu");
    CHECK(menu_event(&fw, WF_SNI_MENU_OPEN, "clicked"), "Wayland menu close");
    pump_for_ms(120);
    CHECK(wf_ui_is_open() == 0, "Wayland popover closes from menu");
    CHECK(g_failures == 0, "Wayland suite has no failures");
}

static void test_app_init_no_display(void) {
    wf_app_init();
    fprintf(stderr, "FAIL: wf_app_init should not succeed without a display\n");
    exit(1);
}

static int capture_window_png(const char *path) {
    FakeWatcher fw;
    if (!fake_watcher_start(&fw, TRUE)) return 2;
    wf_app_init();
    wf_ui_init();
    update_fixture("live.json");
    if (!wait_tray_state(2, 3000)) return 3;
    tray_activate(&fw, 1000, 12);
    pump_for_ms(250);
    GtkWidget *window = wf_ui_test_window();
    GdkWindow *gw = gtk_widget_get_window(window);
    int w = gdk_window_get_width(gw);
    int h = gdk_window_get_height(gw);
    GdkPixbuf *pix = gdk_pixbuf_get_from_window(gw, 0, 0, w, h);
    if (pix == NULL) return 4;
    GError *error = NULL;
    gboolean ok = gdk_pixbuf_save(pix, path, "png", &error, NULL);
    if (!ok && error != NULL) {
        fprintf(stderr, "save png: %s\n", error->message);
        g_error_free(error);
    }
    g_object_unref(pix);
    return ok ? 0 : 5;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2) {
        fprintf(stderr, "usage: %s <behavior|no-host|no-tray|no-bus|idle|app-init-no-display|window-png> [fixtures]\n", argv[0]);
        return 2;
    }
    const char *mode = argv[1];
    const char *fixtures_env = g_getenv("WF_FIXTURES");
    if (fixtures_env != NULL && fixtures_env[0] != '\0') {
        g_fixtures = fixtures_env;
    } else if (strcmp(mode, "window-png") != 0 && argc >= 3) {
        g_fixtures = argv[2];
    }
    if (strcmp(mode, "behavior") == 0) {
        test_behavior();
    } else if (strcmp(mode, "no-host") == 0) {
        test_no_host();
    } else if (strcmp(mode, "no-tray") == 0) {
        test_no_tray();
    } else if (strcmp(mode, "no-bus") == 0) {
        test_no_bus();
    } else if (strcmp(mode, "idle") == 0) {
        test_idle();
    } else if (strcmp(mode, "menu") == 0) {
        test_menu();
    } else if (strcmp(mode, "wayland") == 0) {
        test_wayland();
    } else if (strcmp(mode, "grace") == 0) {
        test_grace();
    } else if (strcmp(mode, "retry") == 0) {
        test_retry();
    } else if (strcmp(mode, "retry-timeout") == 0) {
        test_retry_timeout();
    } else if (strcmp(mode, "limits") == 0) {
        test_limits();
    } else if (strcmp(mode, "fuzz") == 0) {
        test_fuzz();
    } else if (strcmp(mode, "second-instance") == 0) {
        test_second_instance();
    } else if (strcmp(mode, "second-instance-child") == 0) {
        test_second_instance_child();
    } else if (strcmp(mode, "app-init-no-display") == 0) {
        test_app_init_no_display();
    } else if (strcmp(mode, "window-png") == 0 && argc >= 3) {
        return capture_window_png(argv[2]);
    } else {
        fprintf(stderr, "unknown mode '%s'\n", mode);
        return 2;
    }
    if (g_failures != 0) {
        fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    printf("PASS %s\n", mode);
    return 0;
}
