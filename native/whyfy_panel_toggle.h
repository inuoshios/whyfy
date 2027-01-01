// Hit-testing and toggle policy for the macOS menu-bar panel.
//
// Kept in plain C so the controller and the regression test share exactly the
// same geometry and decision without creating a window or posting an event.

#ifndef WHYFY_PANEL_TOGGLE_H
#define WHYFY_PANEL_TOGGLE_H

// macOS accepts a click on a menu-bar extra anywhere over the bar's height,
// and can accept a few points beyond the button horizontally. Keep the side
// margin small enough to stay clear of an adjacent status item.
#define WF_STATUS_SIDE_MARGIN 4.0
#define WF_MENU_BAR_MAX_HEIGHT 64.0
#define WF_MENU_BAR_FALLBACK_HEIGHT 24.0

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

typedef struct {
    double frameX;
    double frameY;
    double frameWidth;
    double frameHeight;
    double visibleX;
    double visibleY;
    double visibleWidth;
    double visibleHeight;
    double safeAreaTop;
    double auxiliaryTopHeight;
    double lastMenuBarHeight;
    double standardMenuBarHeight;
} WFScreenMetrics;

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

// The part of a screen reserved below its top edge by a visible menu bar.
// On a notched Mac visibleFrame already stops below the expanded bar, and on
// regular displays this is the menu-bar height. When the bar auto-hides or is
// off in full screen, macOS leaves only a 1 pt boundary here, so treat <= 1.5
// as "not reserved".
static inline double wf_reserved_menu_bar_height(WFScreenMetrics screen) {
    double top = screen.frameY + screen.frameHeight;
    double visibleTop = screen.visibleY + screen.visibleHeight;
    double reserved = top - visibleTop;
    return reserved > 1.5 ? reserved : 0.0;
}

// Height of the bar on this screen, including the notch/auto-hidden/full-screen
// fallbacks. The status button is vertically centred in the bar, so when the
// bar is hidden (reserved height gone) the button's distance from the top edge
// still gives the revealed bar height. If the button is not laid out yet, use
// the last height seen for the screen, then the notch/safe-area inset, then the
// standard height.
static inline double wf_menu_bar_height(WFScreenMetrics screen, WFStatusRect button) {
    double reserved = wf_reserved_menu_bar_height(screen);
    if (reserved > 0.0) {
        return reserved;
    }
    double top = screen.frameY + screen.frameHeight;
    if (button.width > 0.0 && button.height > 0.0) {
        double inferred = 2.0 * (top - (button.y + button.height * 0.5));
        if (inferred >= button.height && inferred <= WF_MENU_BAR_MAX_HEIGHT) {
            return inferred;
        }
    }
    if (screen.lastMenuBarHeight > 1.5) {
        return screen.lastMenuBarHeight;
    }
    double notch = screen.safeAreaTop > screen.auxiliaryTopHeight
        ? screen.safeAreaTop
        : screen.auxiliaryTopHeight;
    if (notch > 1.5) {
        // The menu bar wraps the camera housing and adds its separator line.
        return notch + 1.0;
    }
    if (screen.standardMenuBarHeight > 1.5) {
        return screen.standardMenuBarHeight;
    }
    return WF_MENU_BAR_FALLBACK_HEIGHT;
}

// The screen-space strip in which a left press belongs to this status item:
// the button's width plus the small side margin, over the full menu-bar height
// of that screen, from the bar's bottom edge up to and including the screen's
// top edge.
static inline WFStatusRect wf_status_hit_rect(WFStatusRect button, WFScreenMetrics screen) {
    WFStatusRect empty = { 0, 0, 0, 0 };
    if (button.width <= 0.0 || button.height <= 0.0 ||
        screen.frameWidth <= 0.0 || screen.frameHeight <= 0.0) {
        return empty;
    }
    double height = wf_menu_bar_height(screen, button);
    if (height <= 0.0) {
        return empty;
    }
    double left = button.x - WF_STATUS_SIDE_MARGIN;
    double right = button.x + button.width + WF_STATUS_SIDE_MARGIN;
    double screenLeft = screen.frameX;
    double screenRight = screen.frameX + screen.frameWidth;
    if (left < screenLeft) {
        left = screenLeft;
    }
    if (right > screenRight) {
        right = screenRight;
    }
    if (right <= left) {
        return empty;
    }
    double top = screen.frameY + screen.frameHeight;
    WFStatusRect hit = { left, top - height, right - left, height };
    return hit;
}

// A left press on the status item belongs to its button action, even when the
// system delivers the mouse-down to the global monitor from another process.
// Any other press (including a right click anywhere, since the button only
// acts on left mouse-up) is an outside press and dismisses an open panel.
static inline WFMonitorPress wf_monitor_press_decision(int left_button, WFStatusPoint press,
                                                       WFStatusRect hit_rect, int panel_visible) {
    if (!panel_visible) {
        return WF_MONITOR_PRESS_IGNORE;
    }
    if (left_button && wf_status_rect_contains_point(hit_rect, press)) {
        return WF_MONITOR_PRESS_IGNORE;
    }
    return WF_MONITOR_PRESS_HIDE;
}

// The status button action toggles the panel from its current visibility.
static inline WFStatusAction wf_status_action_decision(int panel_visible) {
    return panel_visible ? WF_STATUS_ACTION_HIDE : WF_STATUS_ACTION_SHOW;
}

#endif
