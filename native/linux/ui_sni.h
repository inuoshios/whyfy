/* StatusNotifierItem tray backend (GLib/GIO D-Bus, no extra libraries). */
#ifndef WF_LINUX_UI_SNI_H
#define WF_LINUX_UI_SNI_H

#include <gio/gio.h>

typedef struct WfSni WfSni;

typedef void (*WfSniTrayFn)(void *user, gboolean available);
typedef void (*WfSniActivateFn)(void *user, int x, int y);

WfSni *wf_sni_new(GDBusConnection *conn, WfSniTrayFn on_tray,
                  WfSniActivateFn on_activate, void *user);
void wf_sni_set_title(WfSni *sni, const char *title);
void wf_sni_set_dark(WfSni *sni, gboolean dark);
gboolean wf_sni_available(const WfSni *sni);

#endif
