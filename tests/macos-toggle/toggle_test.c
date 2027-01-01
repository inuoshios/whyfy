// macOS menu-bar panel toggle policy regression check.
//
// Simulates the event orders the controller can see without creating windows,
// using the screen geometry of a 3440x1440 bar (30 pt menu bar), a notched
// screen, an auto-hidden bar, full screen and a negative-origin second display.

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "whyfy_panel_toggle.h"

typedef struct {
    int visible;
} PanelSim;

static int gChecks;
static int gFailures;

static void expect_int(const char *scenario, const char *step, long actual, long expected) {
    gChecks++;
    if (actual != expected) {
        gFailures++;
        printf("FAIL %s [%s]: got %ld expected %ld\n", scenario, step, actual, expected);
    }
}

static void expect_near(const char *scenario, const char *step, double actual, double expected) {
    gChecks++;
    if (fabs(actual - expected) > 1e-6) {
        gFailures++;
        printf("FAIL %s [%s]: got %.3f expected %.3f\n", scenario, step, actual, expected);
    }
}

static void expect_visible(const char *scenario, const char *step, const PanelSim *sim, int expected) {
    gChecks++;
    if (sim->visible != expected) {
        gFailures++;
        printf("FAIL %s [%s]: visible=%d expected=%d\n", scenario, step, sim->visible, expected);
    }
}

static WFScreenMetrics metrics(double fx, double fy, double fw, double fh,
                               double vx, double vy, double vw, double vh,
                               double safe_top, double aux_top,
                               double last_height, double standard_height) {
    WFScreenMetrics m;
    memset(&m, 0, sizeof(m));
    m.frameX = fx;
    m.frameY = fy;
    m.frameWidth = fw;
    m.frameHeight = fh;
    m.visibleX = vx;
    m.visibleY = vy;
    m.visibleWidth = vw;
    m.visibleHeight = vh;
    m.safeAreaTop = safe_top;
    m.auxiliaryTopHeight = aux_top;
    m.lastMenuBarHeight = last_height;
    m.standardMenuBarHeight = standard_height;
    return m;
}

static WFMonitorPress press_at(int left, double x, double y, WFStatusRect hit, int visible) {
    WFStatusPoint p = { x, y };
    return wf_monitor_press_decision(left, p, hit, visible);
}

static WFMonitorPress sim_monitor(PanelSim *sim, int left, WFStatusPoint p, WFStatusRect hit) {
    WFMonitorPress decision = wf_monitor_press_decision(left, p, hit, sim->visible);
    if (decision == WF_MONITOR_PRESS_HIDE) {
        sim->visible = 0;
    }
    return decision;
}

static void sim_action(PanelSim *sim) {
    WFStatusAction action = wf_status_action_decision(sim->visible);
    sim->visible = action == WF_STATUS_ACTION_SHOW ? 1 : 0;
}

static void sim_deactivate(PanelSim *sim) {
    // matches hidesOnDeactivate
    sim->visible = 0;
}

static void sim_icon_click(PanelSim *sim, WFStatusRect hit, WFStatusPoint icon_point, int action_first) {
    if (action_first) {
        sim_action(sim);
        sim_monitor(sim, 1, icon_point, hit);
    } else {
        sim_monitor(sim, 1, icon_point, hit);
        sim_action(sim);
    }
}

int main(void) {
    // Main test display: 3440x1440 with the menu bar 30 pt high (frame maxY 1440,
    // visibleFrame maxY 1410). The 60x24 button is vertically centred (y 1413..1437).
    WFScreenMetrics main_screen = metrics(0, 0, 3440, 1440, 0, 86, 3440, 1324, 0, 0, 0, 30);
    WFStatusRect icon_button = { 3200, 1413, 60, 24 };
    WFStatusRect hit = wf_status_hit_rect(icon_button, main_screen);
    WFStatusPoint icon_center = { 3230, 1425 };

    // Menu-bar height and hit strip cover the whole bar, not just the button.
    expect_near("main screen", "menu bar height", wf_menu_bar_height(main_screen, icon_button), 30.0);
    expect_near("main screen", "hit x", hit.x, 3196.0);
    expect_near("main screen", "hit width", hit.width, 68.0);
    expect_near("main screen", "hit bottom", hit.y, 1410.0);
    expect_near("main screen", "hit height", hit.height, 30.0);
    expect_int("main screen", "hit bottom edge included",
               press_at(1, 3230, 1410.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "hit top edge included",
               press_at(1, 3230, 1440.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "top pixel row y=0",
               press_at(1, 3230, 1439.5, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "y=1",
               press_at(1, 3230, 1439.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "y=28",
               press_at(1, 3230, 1412.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "just below bar",
               press_at(1, 3230, 1409.5, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    expect_int("main screen", "just beyond left edge accepted",
               press_at(1, 3197.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "just beyond right edge accepted",
               press_at(1, 3263.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
    expect_int("main screen", "outside side margin left",
               press_at(1, 3195.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    expect_int("main screen", "outside side margin right",
               press_at(1, 3265.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);

    // Adjacent icons sit 16 pt clear of the button (default menu-bar spacing).
    WFStatusRect left_neighbor = { 3140, 1413, 44, 24 };
    WFStatusRect right_neighbor = { 3276, 1413, 44, 24 };
    expect_int("neighbor left icon center", "decision",
               press_at(1, left_neighbor.x + left_neighbor.width * 0.5, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    expect_int("neighbor left icon inner edge", "decision",
               press_at(1, left_neighbor.x + left_neighbor.width - 1.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    expect_int("neighbor right icon center", "decision",
               press_at(1, right_neighbor.x + right_neighbor.width * 0.5, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    expect_int("neighbor right icon inner edge", "decision",
               press_at(1, right_neighbor.x + 1.0, 1425.0, hit, 1) == WF_MONITOR_PRESS_HIDE, 1);

    // A smaller button inside a taller bar still gets the full bar hit strip.
    {
        WFStatusRect small_button = { 3200, 1415, 60, 20 };
        WFStatusRect small_hit = wf_status_hit_rect(small_button, main_screen);
        expect_near("smaller button in 30 pt bar", "hit height", small_hit.height, 30.0);
        expect_int("smaller button in 30 pt bar", "above button inside bar",
                   press_at(1, 3230, 1411.0, small_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("smaller button in 30 pt bar", "below button inside bar",
                   press_at(1, 3230, 1439.0, small_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("smaller button in 30 pt bar", "just below bar",
                   press_at(1, 3230, 1409.0, small_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
        WFScreenMetrics taller = metrics(0, 0, 3440, 1440, 0, 0, 3440, 1400, 0, 0, 0, 30);
        WFStatusRect tiny_button = { 3200, 1409, 60, 22 }; // centred at 1420 in a 40 pt bar
        WFStatusRect taller_hit = wf_status_hit_rect(tiny_button, taller);
        expect_near("smaller button in 40 pt bar", "hit height", taller_hit.height, 40.0);
        expect_near("smaller button in 40 pt bar", "hit bottom", taller_hit.y, 1400.0);
        expect_int("smaller button in 40 pt bar", "far below button inside bar",
                   press_at(1, 3230, 1402.0, taller_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("smaller button in 40 pt bar", "far above button inside bar",
                   press_at(1, 3230, 1438.0, taller_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("smaller button in 40 pt bar", "just below bar",
                   press_at(1, 3230, 1399.0, taller_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    }

    // Notched screen: visibleFrame stops 39 pt below the top while the notch is 38 pt,
    // so the full 39 pt strip (including the 1 pt separator/border) is used.
    {
        WFScreenMetrics notch = metrics(0, 0, 2056, 1329, 0, 0, 2056, 1290, 38, 38, 0, 30);
        WFStatusRect notch_button = { 1800, 1297.5, 60, 24 }; // centred at 1309.5 in the 39 pt bar
        WFStatusRect notch_hit = wf_status_hit_rect(notch_button, notch);
        expect_near("notched screen", "menu bar height", wf_menu_bar_height(notch, notch_button), 39.0);
        expect_near("notched screen", "hit bottom", notch_hit.y, 1290.0);
        expect_near("notched screen", "hit height", notch_hit.height, 39.0);
        expect_int("notched screen", "bottom separator included",
                   press_at(1, 1830, 1290.25, notch_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("notched screen", "top row",
                   press_at(1, 1830, 1328.5, notch_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("notched screen", "just below bar",
                   press_at(1, 1830, 1289.5, notch_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
        WFScreenMetrics notch_hidden = metrics(0, 0, 2056, 1329, 0, 0, 2056, 1329, 38, 38, 0, 30);
        expect_near("hidden notched screen with button", "inferred height",
                    wf_menu_bar_height(notch_hidden, notch_button), 39.0);
        expect_near("hidden notched screen without button", "notch fallback",
                    wf_menu_bar_height(notch_hidden, (WFStatusRect){ 0, 0, 0, 0 }), 39.0);
    }

    // Auto-hidden menu bar: the screen reserves 0 or 1 pt, not the revealed 30 pt bar.
    {
        WFScreenMetrics hidden = metrics(0, 0, 3440, 1440, 0, 0, 3440, 1440, 0, 0, 0, 30);
        expect_near("auto-hidden bar", "inferred from centred button",
                    wf_menu_bar_height(hidden, icon_button), 30.0);
        WFStatusRect hidden_hit = wf_status_hit_rect(icon_button, hidden);
        expect_near("auto-hidden bar", "hit bottom", hidden_hit.y, 1410.0);
        expect_near("auto-hidden bar", "hit height", hidden_hit.height, 30.0);
        expect_int("auto-hidden bar", "top row", press_at(1, 3230, 1439.5, hidden_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("auto-hidden bar", "just below bar", press_at(1, 3230, 1409.5, hidden_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
        WFScreenMetrics one_px = metrics(0, 0, 3440, 1440, 0, 0, 3440, 1439, 0, 0, 0, 30);
        expect_near("auto-hidden bar 1 pt border", "inferred height",
                    wf_menu_bar_height(one_px, icon_button), 30.0);
        expect_near("auto-hidden bar standard fallback", "standard height",
                    wf_menu_bar_height(hidden, (WFStatusRect){ 0, 0, 0, 0 }), 30.0); // standard fallback 30
        WFScreenMetrics old_os = metrics(0, 0, 1440, 900, 0, 0, 1440, 900, 0, 0, 0, 24);
        expect_near("auto-hidden old standard", "standard fallback",
                    wf_menu_bar_height(old_os, (WFStatusRect){ 0, 0, 0, 0 }), 24.0);
        WFScreenMetrics cached = metrics(0, 0, 3440, 1440, 0, 0, 3440, 1440, 0, 0, 32, 24);
        expect_near("auto-hidden cached", "last known height",
                    wf_menu_bar_height(cached, (WFStatusRect){ 0, 0, 0, 0 }), 32.0);
    }

    // Full screen: the reserved height is gone just like an auto-hidden bar.
    {
        WFScreenMetrics full = metrics(0, 0, 3440, 1440, 0, 0, 3440, 1440, 0, 0, 30, 30);
        expect_near("full screen with cached height", "height",
                    wf_menu_bar_height(full, (WFStatusRect){ 0, 0, 0, 0 }), 30.0);
        expect_near("full screen with button", "inferred height",
                    wf_menu_bar_height(full, icon_button), 30.0);
        WFStatusRect full_hit = wf_status_hit_rect(icon_button, full);
        expect_near("full screen", "hit bottom", full_hit.y, 1410.0);
        expect_int("full screen", "top row", press_at(1, 3230, 1439.5, full_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("full screen", "below bar", press_at(1, 3230, 1409.5, full_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    }

    // Multiple screens: each screen uses its own frame origin, not the main screen.
    {
        WFScreenMetrics left = metrics(-2560, 0, 2560, 1440, -2560, 86, 2560, 1324, 0, 0, 0, 30);
        WFStatusRect left_button = { -200, 1413, 60, 24 };
        WFStatusRect left_hit = wf_status_hit_rect(left_button, left);
        expect_near("left screen", "hit x", left_hit.x, -204.0);
        expect_near("left screen", "hit bottom", left_hit.y, 1410.0);
        expect_int("left screen", "top row",
                   press_at(1, -170, 1439.5, left_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("left screen", "just below bar",
                   press_at(1, -170, 1409.5, left_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
        WFScreenMetrics upper = metrics(0, 1440, 1920, 1080, 0, 1526, 1920, 964, 0, 0, 0, 30);
        WFStatusRect upper_button = { 1000, 2493, 60, 24 };
        WFStatusRect upper_hit = wf_status_hit_rect(upper_button, upper);
        expect_near("upper screen", "hit bottom", upper_hit.y, 2490.0);
        expect_near("upper screen", "hit top", upper_hit.y + upper_hit.height, 2520.0);
        expect_int("upper screen", "top row",
                   press_at(1, 1030, 2519.5, upper_hit, 1) == WF_MONITOR_PRESS_IGNORE, 1);
        expect_int("upper screen", "just below bar",
                   press_at(1, 1030, 2489.5, upper_hit, 1) == WF_MONITOR_PRESS_HIDE, 1);
    }

    // Toggle/action event ordering.
    // Open panel, click icon: monitor before action.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, icon_center, hit);
        expect_visible("open icon click monitor-first", "after monitor", &sim, 1);
        sim_action(&sim);
        expect_visible("open icon click monitor-first", "after action", &sim, 0);
    }
    // Same click, action before monitor.
    {
        PanelSim sim = { 1 };
        sim_action(&sim);
        expect_visible("open icon click action-first", "after action", &sim, 0);
        sim_monitor(&sim, 1, icon_center, hit);
        expect_visible("open icon click action-first", "after monitor", &sim, 0);
    }
    // Closed panel, click icon, monitor before action and action before monitor.
    {
        PanelSim sim = { 0 };
        sim_monitor(&sim, 1, icon_center, hit);
        expect_visible("closed icon click monitor-first", "after monitor", &sim, 0);
        sim_action(&sim);
        expect_visible("closed icon click monitor-first", "after action", &sim, 1);
    }
    {
        PanelSim sim = { 0 };
        sim_action(&sim);
        expect_visible("closed icon click action-first", "after action", &sim, 1);
        sim_monitor(&sim, 1, icon_center, hit);
        expect_visible("closed icon click action-first", "after monitor", &sim, 1);
    }
    // Two quick icon clicks, including the top pixel row and y=28.
    {
        WFStatusPoint top_row = { 3230, 1439.5 };
        WFStatusPoint near_bottom = { 3230, 1412.0 };
        PanelSim sim = { 1 };
        sim_icon_click(&sim, hit, top_row, 0);
        expect_visible("two quick top-row clicks", "after first click", &sim, 0);
        sim_icon_click(&sim, hit, near_bottom, 1);
        expect_visible("two quick top-row clicks", "after second click", &sim, 1);
    }
    // Duplicate monitor notifications and both event orders on a top-row click.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 3230, 1439.5 }, hit);
        sim_monitor(&sim, 1, (WFStatusPoint){ 3230, 1439.5 }, hit);
        expect_visible("duplicate monitor for top-row icon press", "after monitors", &sim, 1);
        sim_action(&sim);
        expect_visible("duplicate monitor for top-row icon press", "after action", &sim, 0);
    }
    // Click elsewhere closes; next icon click opens in both orders.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 600, 500 }, hit);
        expect_visible("outside click then icon click", "after outside", &sim, 0);
        sim_icon_click(&sim, hit, icon_center, action_first);
        expect_visible("outside click then icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // Clicking just below the bar while open closes it, and the next icon click opens.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 3230, 1409.5 }, hit);
        expect_visible("click just below bar then icon click", "after below-bar click", &sim, 0);
        sim_icon_click(&sim, hit, (WFStatusPoint){ 3230, 1439.5 }, action_first);
        expect_visible("click just below bar then icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // Clicking a neighboring icon while open closes our panel.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ left_neighbor.x + left_neighbor.width * 0.5, 1425.0 }, hit);
        expect_visible("left neighbor icon click", "after monitor", &sim, 0);
        PanelSim right_sim = { 1 };
        sim_monitor(&right_sim, 1, (WFStatusPoint){ right_neighbor.x + right_neighbor.width * 0.5, 1425.0 }, hit);
        expect_visible("right neighbor icon click", "after monitor", &right_sim, 0);
        sim_icon_click(&sim, hit, (WFStatusPoint){ 3230, 1439.5 }, action_first);
        expect_visible("after neighbor closes", action_first ? "icon action-first" : "icon monitor-first", &sim, 1);
    }
    // Outside click while already closed stays closed; first icon click opens.
    {
        PanelSim sim = { 0 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 600, 500 }, hit);
        expect_visible("outside click while closed", "after outside", &sim, 0);
        sim_icon_click(&sim, hit, icon_center, 0);
        expect_visible("outside click while closed", "after icon click", &sim, 1);
    }
    // Deactivate hides via hidesOnDeactivate; first icon click after opens in both orders.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_deactivate(&sim);
        expect_visible("deactivate then icon click", "after deactivate", &sim, 0);
        sim_icon_click(&sim, hit, (WFStatusPoint){ 3230, 1439.5 }, action_first);
        expect_visible("deactivate then icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // Right clicks dismiss an open panel and never trigger a status action.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 0, icon_center, hit);
        expect_visible("right click on icon", "after monitor", &sim, 0);
        PanelSim top_sim = { 1 };
        sim_monitor(&top_sim, 0, (WFStatusPoint){ 3230, 1439.5 }, hit);
        expect_visible("right click top row", "after monitor", &top_sim, 0);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 0, icon_center, hit);
        expect_visible("right click on icon while closed", "after monitor", &closed, 0);
        PanelSim elsewhere = { 1 };
        sim_monitor(&elsewhere, 0, (WFStatusPoint){ 600, 500 }, hit);
        expect_visible("right click elsewhere", "after monitor", &elsewhere, 0);
    }
    // Slow press: no time exists in the policy. The monitor does not classify
    // the status press as an outside click; the completed click toggles once.
    // On a real long hold the window may close when the status item takes focus
    // before release; that system-driven timing is fine, so no assertion is made
    // about visibility during the hold, only about the monitor decision and the
    // final state after the single action.
    {
        PanelSim sim = { 1 };
        expect_int("slow press while open", "monitor ignores press",
                   sim_monitor(&sim, 1, icon_center, hit) == WF_MONITOR_PRESS_IGNORE, 1);
        sim_action(&sim); // single action for the completed click
        expect_visible("slow press while open", "after click completes", &sim, 0);
        PanelSim action_first = { 1 };
        sim_action(&action_first);
        expect_visible("slow press while open action-first", "after action", &action_first, 0);
        sim_monitor(&action_first, 1, icon_center, hit);
        expect_visible("slow press while open action-first", "after monitor", &action_first, 0);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 1, icon_center, hit);
        sim_action(&closed);
        expect_visible("slow press while closed", "after click completes", &closed, 1);
    }
    // Press on the icon and release elsewhere.
    {
        PanelSim open = { 1 };
        sim_monitor(&open, 1, icon_center, hit);
        expect_visible("icon press released elsewhere (cancelled)", "open stays open", &open, 1);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 1, icon_center, hit);
        expect_visible("icon press released elsewhere (cancelled)", "closed stays closed", &closed, 0);
        PanelSim delivered = { 1 };
        sim_monitor(&delivered, 1, icon_center, hit);
        sim_action(&delivered);
        expect_visible("icon press released elsewhere (action delivered)", "after action", &delivered, 0);
    }
    // Keyboard / VoiceOver action toggles without any monitor mouse-down.
    {
        PanelSim sim = { 0 };
        sim_action(&sim);
        expect_visible("keyboard or VoiceOver action", "first action", &sim, 1);
        sim_action(&sim);
        expect_visible("keyboard or VoiceOver action", "second action", &sim, 0);
    }
    // Another screen's status button uses its own geometry.
    for (int action_first = 0; action_first <= 1; action_first++) {
        WFScreenMetrics left = metrics(-2560, 0, 2560, 1440, -2560, 86, 2560, 1324, 0, 0, 0, 30);
        WFStatusRect left_button = { -200, 1413, 60, 24 };
        WFStatusRect left_hit = wf_status_hit_rect(left_button, left);
        PanelSim sim = { 1 };
        WFStatusPoint left_icon = { -170, 1425 };
        sim_icon_click(&sim, left_hit, left_icon, action_first);
        expect_visible("left screen icon click", action_first ? "action-first" : "monitor-first", &sim, 0);
        sim_icon_click(&sim, left_hit, left_icon, action_first);
        expect_visible("left screen icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // Points just outside the status strip dismiss the panel.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 3195.0, 1425.0 }, hit);
        expect_visible("press just left of hit strip", "after monitor", &sim, 0);
        PanelSim below = { 1 };
        sim_monitor(&below, 1, (WFStatusPoint){ 3230, 1409.5 }, hit);
        expect_visible("press just below bar", "after monitor", &below, 0);
    }

    if (gFailures != 0) {
        printf("FAIL macos-toggle: %d of %d checks failed\n", gFailures, gChecks);
        return 1;
    }
    printf("PASS macos-toggle: %d checks\n", gChecks);
    return 0;
}
