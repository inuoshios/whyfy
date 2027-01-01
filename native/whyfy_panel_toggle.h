// Hit-testing and toggle policy for the macOS menu-bar panel.
//
// Kept in plain C so the controller and the regression test share exactly the
// same decision without creating a window or posting an event.

#ifndef WHYFY_PANEL_TOGGLE_H
#define WHYFY_PANEL_TOGGLE_H

typedef struct {
    double x;
    double y;
    double width;
    double height;
} WFStatusRect;

typedef struct {
    double x;
    double y;
} WFStatusPoint;

typedef enum {
    WF_MONITOR_PRESS_IGNORE = 0,
    WF_MONITOR_PRESS_HIDE = 1,
} WFMonitorPress;

typedef enum {
    WF_STATUS_ACTION_SHOW = 0,
    WF_STATUS_ACTION_HIDE = 1,
} WFStatusAction;

static inline int wf_status_rect_contains_point(WFStatusRect rect, WFStatusPoint point) {
    if (rect.width <= 0.0 || rect.height <= 0.0) {
        return 0;
    }
    return point.x >= rect.x && point.x <= rect.x + rect.width &&
           point.y >= rect.y && point.y <= rect.y + rect.height;
}

// A left press on the status item belongs to its button action, even when the
// system delivers the mouse-down to the global monitor from another process.
// Any other press (including a right click anywhere, since the button only
// acts on left mouse-up) is an outside press and dismisses an open panel.
static inline WFMonitorPress wf_monitor_press_decision(int left_button, WFStatusPoint press,
                                                       WFStatusRect status_rect, int panel_visible) {
    if (!panel_visible) {
        return WF_MONITOR_PRESS_IGNORE;
    }
    if (left_button && wf_status_rect_contains_point(status_rect, press)) {
        return WF_MONITOR_PRESS_IGNORE;
    }
    return WF_MONITOR_PRESS_HIDE;
}

// The status button action toggles the panel from its current visibility.
static inline WFStatusAction wf_status_action_decision(int panel_visible) {
    return panel_visible ? WF_STATUS_ACTION_HIDE : WF_STATUS_ACTION_SHOW;
}

#endif
