/* StatusNotifierItem tray backend (GLib/GIO D-Bus, no extra libraries). */
#ifndef WF_LINUX_UI_SNI_H
#define WF_LINUX_UI_SNI_H

#include <gio/gio.h>

typedef struct WfSni WfSni;

typedef enum {
    WF_SNI_CLICK_ACTIVATE = 0,
    WF_SNI_CLICK_SECONDARY = 1,
    WF_SNI_CLICK_CONTEXT = 2,
} WfSniClickKind;

/* DBusMenu item ids, mapped to UI actions/click bits. */
enum {
    WF_SNI_MENU_OPEN = 1,
    WF_SNI_MENU_SCAN = 2,
    WF_SNI_MENU_AUTO = 3,
    WF_SNI_MENU_QUIT = 4,
};

typedef void (*WfSniTrayFn)(void *user, gboolean available);
typedef void (*WfSniActivateFn)(void *user, WfSniClickKind kind, int x, int y,
                                const char *activation_token);
typedef void (*WfSniMenuFn)(void *user, int menu_id, const char *activation_token);

WfSni *wf_sni_new(GDBusConnection *conn, WfSniTrayFn on_tray,
                  WfSniActivateFn on_activate, WfSniMenuFn on_menu, void *user);
void wf_sni_set_title(WfSni *sni, const char *title);
void wf_sni_set_dark(WfSni *sni, gboolean dark);
void wf_sni_set_menu_state(WfSni *sni, gboolean auto_on, gboolean scan_enabled,
                           gboolean auto_enabled);
gboolean wf_sni_available(const WfSni *sni);

#endif
