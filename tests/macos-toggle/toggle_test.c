// macOS menu-bar panel toggle policy regression check.
//
// Simulates the event orders the controller can see without creating windows:
// the mouse-down monitor can run before or after the status button action.
// The status item lives in another process, so an outside monitor must not
// dismiss the panel for a left press on the status button.

#include <stdio.h>
#include <string.h>

#include "whyfy_panel_toggle.h"

typedef struct {
    int visible;
} PanelSim;

static int gChecks;
static int gFailures;

static void expect_visible(const char *scenario, const char *step, const PanelSim *sim, int expected) {
    gChecks++;
    if (sim->visible != expected) {
        gFailures++;
        printf("FAIL %s [%s]: visible=%d expected=%d\n", scenario, step, sim->visible, expected);
    }
}

static void sim_monitor(PanelSim *sim, int left_button, WFStatusPoint press, WFStatusRect rect) {
    WFMonitorPress decision = wf_monitor_press_decision(left_button, press, rect, sim->visible);
    if (decision == WF_MONITOR_PRESS_HIDE) {
        sim->visible = 0;
    }
}

static void sim_action(PanelSim *sim) {
    WFStatusAction action = wf_status_action_decision(sim->visible);
    sim->visible = action == WF_STATUS_ACTION_SHOW ? 1 : 0;
}

static void sim_deactivate(PanelSim *sim) {
    // matches the window's hidesOnDeactivate behavior
    sim->visible = 0;
}

static void sim_icon_click(PanelSim *sim, WFStatusRect rect, WFStatusPoint icon_point, int action_first) {
    if (action_first) {
        sim_action(sim);
        sim_monitor(sim, 1, icon_point, rect);
    } else {
        sim_monitor(sim, 1, icon_point, rect);
        sim_action(sim);
    }
}

int main(void) {
    const WFStatusRect main_screen_rect = { 1200.0, 880.0, 56.0, 24.0 };
    const WFStatusPoint main_screen_inside = { 1220.0, 892.0 };
    const WFStatusPoint outside = { 600.0, 500.0 };

    // Exact screen-rectangle geometry, including another display's negative origin.
    gChecks++;
    if (!wf_status_rect_contains_point(main_screen_rect, main_screen_inside) ||
        wf_status_rect_contains_point(main_screen_rect, outside) ||
        wf_status_rect_contains_point((WFStatusRect){ 0, 0, 0, 0 }, (WFStatusPoint){ 0, 0 })) {
        gFailures++;
        printf("FAIL geometry main screen/empty rect\n");
    }
    const WFStatusRect left_screen_rect = { -1920.0, 1080.0, 48.0, 24.0 };
    gChecks++;
    if (!wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1920.0, 1080.0 }) ||
        !wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1872.0, 1104.0 }) ||
        !wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1900.0, 1092.0 }) ||
        wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1921.0, 1092.0 }) ||
        wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1871.0, 1092.0 }) ||
        wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1900.0, 1079.0 }) ||
        wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ -1900.0, 1105.0 }) ||
        wf_status_rect_contains_point(left_screen_rect, (WFStatusPoint){ 100.0, 1092.0 })) {
        gFailures++;
        printf("FAIL geometry negative-origin screen\n");
    }

    // 1. Open panel, click the icon: monitor before action.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("open icon click monitor-first", "after monitor", &sim, 1);
        sim_action(&sim);
        expect_visible("open icon click monitor-first", "after action", &sim, 0);
    }
    // 2. Same click, action arriving before the monitor.
    {
        PanelSim sim = { 1 };
        sim_action(&sim);
        expect_visible("open icon click action-first", "after action", &sim, 0);
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("open icon click action-first", "after monitor", &sim, 0);
    }
    // 3. Closed panel, click the icon, monitor before action.
    {
        PanelSim sim = { 0 };
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("closed icon click monitor-first", "after monitor", &sim, 0);
        sim_action(&sim);
        expect_visible("closed icon click monitor-first", "after action", &sim, 1);
    }
    // 4. Closed panel, click the icon, action before monitor.
    {
        PanelSim sim = { 0 };
        sim_action(&sim);
        expect_visible("closed icon click action-first", "after action", &sim, 1);
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("closed icon click action-first", "after monitor", &sim, 1);
    }
    // 5. Two quick icon clicks, mixed event orders, close then open again.
    {
        PanelSim sim = { 1 };
        sim_icon_click(&sim, main_screen_rect, main_screen_inside, 0);
        expect_visible("two quick icon clicks", "after first click", &sim, 0);
        sim_icon_click(&sim, main_screen_rect, main_screen_inside, 1);
        expect_visible("two quick icon clicks", "after second click", &sim, 1);
    }
    // 6. Duplicate monitor notifications for one press must not defeat the action.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("duplicate monitor for icon press", "after monitors", &sim, 1);
        sim_action(&sim);
        expect_visible("duplicate monitor for icon press", "after action", &sim, 0);
    }
    // 7. Click elsewhere closes; the next icon click opens in both orders.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, outside, main_screen_rect);
        expect_visible("outside click then icon click", "after outside", &sim, 0);
        sim_icon_click(&sim, main_screen_rect, main_screen_inside, action_first);
        expect_visible("outside click then icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // 8. Outside click while already closed stays closed; first icon click opens.
    {
        PanelSim sim = { 0 };
        sim_monitor(&sim, 1, outside, main_screen_rect);
        expect_visible("outside click while closed", "after outside", &sim, 0);
        sim_icon_click(&sim, main_screen_rect, main_screen_inside, 0);
        expect_visible("outside click while closed", "after icon click", &sim, 1);
    }
    // 9. Switching apps hides via hidesOnDeactivate; first icon click opens.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_deactivate(&sim);
        expect_visible("deactivate then icon click", "after deactivate", &sim, 0);
        sim_icon_click(&sim, main_screen_rect, main_screen_inside, action_first);
        expect_visible("deactivate then icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // 10. Right clicks dismiss an open panel and never trigger a status action.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 0, main_screen_inside, main_screen_rect);
        expect_visible("right click on icon", "after monitor", &sim, 0);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 0, main_screen_inside, main_screen_rect);
        expect_visible("right click on icon while closed", "after monitor", &closed, 0);
        PanelSim elsewhere = { 1 };
        sim_monitor(&elsewhere, 0, outside, main_screen_rect);
        expect_visible("right click elsewhere", "after monitor", &elsewhere, 0);
    }
    // 11. Slow press (>1 s) uses position only: stays as-is while held, toggles once.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, main_screen_inside, main_screen_rect);
        expect_visible("slow press while open", "during hold", &sim, 1);
        // No elapsed-time input exists in the policy; holding for any duration
        // changes nothing until the button action arrives on release.
        sim_action(&sim);
        expect_visible("slow press while open", "after release action", &sim, 0);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 1, main_screen_inside, main_screen_rect);
        expect_visible("slow press while closed", "during hold", &closed, 0);
        sim_action(&closed);
        expect_visible("slow press while closed", "after release action", &closed, 1);
    }
    // 12. Press on the icon and release elsewhere.
    {
        PanelSim open = { 1 };
        sim_monitor(&open, 1, main_screen_inside, main_screen_rect);
        expect_visible("icon press released elsewhere (cancelled)", "open stays open", &open, 1);
        PanelSim closed = { 0 };
        sim_monitor(&closed, 1, main_screen_inside, main_screen_rect);
        expect_visible("icon press released elsewhere (cancelled)", "closed stays closed", &closed, 0);
        // If the button does deliver its action on a release elsewhere, it still
        // toggles exactly once instead of being hidden by the monitor first.
        PanelSim delivered = { 1 };
        sim_monitor(&delivered, 1, main_screen_inside, main_screen_rect);
        sim_action(&delivered);
        expect_visible("icon press released elsewhere (action delivered)", "after action", &delivered, 0);
    }
    // 13. Keyboard / VoiceOver action toggles without any monitor mouse-down.
    {
        PanelSim sim = { 0 };
        sim_action(&sim);
        expect_visible("keyboard or VoiceOver action", "first action", &sim, 1);
        sim_action(&sim);
        expect_visible("keyboard or VoiceOver action", "second action", &sim, 0);
    }
    // 14. Another screen's status button uses the same rule.
    for (int action_first = 0; action_first <= 1; action_first++) {
        PanelSim sim = { 1 };
        sim_icon_click(&sim, left_screen_rect, (WFStatusPoint){ -1900.0, 1092.0 }, action_first);
        expect_visible("left screen icon click", action_first ? "action-first" : "monitor-first", &sim, 0);
        sim_icon_click(&sim, left_screen_rect, (WFStatusPoint){ -1900.0, 1092.0 }, action_first);
        expect_visible("left screen icon click", action_first ? "action-first reopen" : "monitor-first reopen", &sim, 1);
    }
    // 15. A press just outside the status rectangle dismisses the panel.
    {
        PanelSim sim = { 1 };
        sim_monitor(&sim, 1, (WFStatusPoint){ 1199.0, 892.0 }, main_screen_rect);
        expect_visible("press just left of icon", "after monitor", &sim, 0);
        PanelSim below = { 1 };
        sim_monitor(&below, 1, (WFStatusPoint){ 1220.0, 878.0 }, main_screen_rect);
        expect_visible("press just below icon", "after monitor", &below, 0);
    }
    if (gFailures != 0) {
        printf("FAIL macos-toggle: %d of %d checks failed\n", gFailures, gChecks);
        return 1;
    }
    printf("PASS macos-toggle: %d checks\n", gChecks);
    return 0;
}
