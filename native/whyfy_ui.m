// Custom Whyfy popover for the menu bar (AppKit, custom drawing).
//
// Blood owns all state and sends a JSON model with `wf_ui_update`; this file only
// draws that model and reports clicks through `wf_ui_take_clicks`. The drawing is
// a single flipped NSView over an NSVisualEffectView so colors, spacing and
// rounded cards match the approved design without a web view. A themed base
// view sits over the material so text and icons stay readable on any backdrop.

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "whyfy_mac_theme.h"
#include "whyfy_panel_toggle.h"

// Click bits returned by wf_ui_take_clicks(); keep in sync with platform.blood.
enum {
    WF_CLICK_AUTO = 1u << 0,
    WF_CLICK_SCAN = 1u << 1,
    WF_CLICK_RECONNECT = 1u << 2,
    WF_CLICK_LOGS = 1u << 3,
    WF_CLICK_LOCATION_SETTINGS = 1u << 4,
    WF_CLICK_QUIT = 1u << 5,
    WF_CLICK_LOGIN = 1u << 6,
};

static const CGFloat WFWidth = 356.0;
static const CGFloat WFMargin = 40.0;
static const CGFloat WFRadius = 28.0;

// MARK: - Theme

static NSColor *WFColor(CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    return [NSColor colorWithSRGBRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a];
}

static NSColor *WFNS(WFColorSpec c) {
    return WFColor(c.r, c.g, c.b, c.a);
}

#ifdef WF_UI_DEBUG_SNAPSHOT
static int g_wfDebugReduceTransparency = -1;
static int g_wfDebugIncreaseContrast = -1;
#endif

static BOOL WFReduceTransparency(void) {
#ifdef WF_UI_DEBUG_SNAPSHOT
    if (g_wfDebugReduceTransparency >= 0) {
        return g_wfDebugReduceTransparency != 0;
    }
#endif
    return [NSWorkspace sharedWorkspace].accessibilityDisplayShouldReduceTransparency;
}

static BOOL WFIncreaseContrast(void) {
#ifdef WF_UI_DEBUG_SNAPSHOT
    if (g_wfDebugIncreaseContrast >= 0) {
        return g_wfDebugIncreaseContrast != 0;
    }
#endif
    return [NSWorkspace sharedWorkspace].accessibilityDisplayShouldIncreaseContrast;
}

static WFThemeOpts WFCurrentThemeOpts(BOOL dark) {
    WFThemeOpts opts;
    opts.dark = dark ? 1 : 0;
    opts.reduce_transparency = WFReduceTransparency() ? 1 : 0;
    opts.increase_contrast = WFIncreaseContrast() ? 1 : 0;
    return opts;
}

static NSColor *WFInk(BOOL d) { return WFNS(wf_ink(d)); }
static NSColor *WFMuted(BOOL d) { return WFNS(wf_muted(d)); }
static NSColor *WFFaint(BOOL d) { return WFNS(wf_faint(d)); }
static NSColor *WFAccent(BOOL d) { return WFNS(wf_accent(d)); }
static NSColor *WFAccentInk(BOOL d) { return WFNS(wf_accent_ink(d)); }
static NSColor *WFAccentSoft(BOOL d) { return WFNS(wf_accent_soft(d)); }
static NSColor *WFWarm(BOOL d) { return WFNS(wf_warm(d)); }
static NSColor *WFWarmSoft(BOOL d) { return WFNS(wf_warm_soft(d)); }
static NSColor *WFCard(BOOL d) { return WFNS(wf_card(d)); }
static NSColor *WFCardStrong(BOOL d) { return WFNS(wf_card_strong(d)); }
static NSColor *WFGlassStrong(BOOL d) { return WFNS(wf_glass_strong(d)); }
static NSColor *WFOrbA(BOOL d) { return WFNS(wf_orb_a(d)); }
static NSColor *WFOrbB(BOOL d) { return WFNS(wf_orb_b(d)); }
static NSColor *WFOrbFg(BOOL d) { return WFNS(wf_orb_fg(d)); }
static NSColor *WFDotRing(BOOL d) { return WFNS(wf_dot_ring(d)); }
static NSColor *WFTrack(BOOL d) { return WFNS(wf_track(d)); }
static NSColor *WFSpark(BOOL d, NSString *mood) {
    if ([mood isEqualToString:@"weak"]) {
        return WFNS(wf_spark_weak(d));
    }
    return WFAccent(d);
}

static NSColor *WFBaseColor(BOOL d) {
    WFThemeOpts opts = WFCurrentThemeOpts(d);
    return WFNS(wf_panel_base_for(&opts));
}

static NSColor *WFCardBorder(BOOL d) {
    return WFNS(wf_card_border(d, WFIncreaseContrast() ? 1 : 0));
}

static NSColor *WFHairline(BOOL d) {
    return WFNS(wf_hairline(d, WFIncreaseContrast() ? 1 : 0));
}

static BOOL WFIsDarkAppearance(NSAppearance *appearance) {
    NSString *name = [appearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    return [name isEqualToString:NSAppearanceNameDarkAqua];
}

// MARK: - Drawing helpers

static NSFont *WFFont(CGFloat size, NSFontWeight weight) {
    return [NSFont systemFontOfSize:size weight:weight];
}

static NSFont *WFNumberFont(CGFloat size, NSFontWeight weight) {
    return [NSFont monospacedDigitSystemFontOfSize:size weight:weight];
}

static NSString *WFStr(id value) {
    return [value isKindOfClass:[NSString class]] ? (NSString *)value : @"";
}

static BOOL WFBool(id value, BOOL fallback) {
    return [value isKindOfClass:[NSNumber class]] ? [(NSNumber *)value boolValue] : fallback;
}

static NSDictionary *WFTextAttrs(NSFont *font, NSColor *color, NSTextAlignment align, NSLineBreakMode mode, CGFloat kern) {
    NSMutableParagraphStyle *ps = [[NSMutableParagraphStyle alloc] init];
    ps.alignment = align;
    ps.lineBreakMode = mode;
    return @{
        NSFontAttributeName : font,
        NSForegroundColorAttributeName : color,
        NSParagraphStyleAttributeName : ps,
        NSKernAttributeName : @(kern),
    };
}

static void WFDrawText(NSString *text, NSFont *font, NSColor *color, NSRect rect, NSTextAlignment align, NSLineBreakMode mode, CGFloat kern) {
    if (text.length == 0) {
        return;
    }
    NSDictionary *attrs = WFTextAttrs(font, color, align, mode, kern);
    [text drawWithRect:rect
               options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingTruncatesLastVisibleLine
            attributes:attrs];
}

static void WFDrawParagraph(NSString *text, NSFont *font, NSColor *color, NSRect rect, NSTextAlignment align) {
    if (text.length == 0) {
        return;
    }
    NSDictionary *attrs = WFTextAttrs(font, color, align, NSLineBreakByWordWrapping, 0);
    [text drawWithRect:rect options:NSStringDrawingUsesLineFragmentOrigin attributes:attrs];
}

static CGFloat WFMeasure(NSString *text, NSFont *font, CGFloat kern) {
    if (text.length == 0) {
        return 0;
    }
    NSDictionary *attrs = WFTextAttrs(font, [NSColor blackColor], NSTextAlignmentLeft, NSLineBreakByClipping, kern);
    NSRect r = [text boundingRectWithSize:NSMakeSize(2000, 200) options:NSStringDrawingUsesLineFragmentOrigin attributes:attrs];
    return ceil(r.size.width);
}

static CGFloat WFParagraphHeight(NSString *text, CGFloat size, NSFontWeight weight, CGFloat width) {
    if (text.length == 0) {
        return 0;
    }
    NSDictionary *attrs = WFTextAttrs(WFFont(size, weight), [NSColor blackColor], NSTextAlignmentCenter, NSLineBreakByWordWrapping, 0);
    NSRect r = [text boundingRectWithSize:NSMakeSize(width, 400) options:NSStringDrawingUsesLineFragmentOrigin attributes:attrs];
    return ceil(r.size.height);
}

static void WFDrawSymbol(NSString *name, NSRect rect, CGFloat pointSize, NSFontWeight weight, NSColor *color) {
    NSImage *base = [NSImage imageWithSystemSymbolName:name accessibilityDescription:nil];
    if (base == nil) {
        return;
    }
    NSImage *img = [base imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:pointSize weight:weight]];
    if (img == nil) {
        img = base;
    }
    NSImage *tinted = [img imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithHierarchicalColor:color]];
    if (tinted != nil) {
        img = tinted;
    }
    NSSize s = img.size;
    NSRect dst = NSMakeRect(NSMidX(rect) - s.width / 2.0, NSMidY(rect) - s.height / 2.0, s.width, s.height);
    [img drawInRect:dst fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1.0 respectFlipped:YES hints:nil];
}

static void WFFillRounded(NSRect rect, CGFloat radius, NSColor *fill) {
    if (fill == nil) {
        return;
    }
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:rect xRadius:radius yRadius:radius];
    [fill setFill];
    [p fill];
}

static void WFStrokeRounded(NSRect rect, CGFloat radius, NSColor *stroke, CGFloat width) {
    if (stroke == nil) {
        return;
    }
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:rect xRadius:radius yRadius:radius];
    [stroke setStroke];
    p.lineWidth = width;
    [p stroke];
}

static void WFFillStrokeRounded(NSRect rect, CGFloat radius, NSColor *fill, NSColor *stroke, CGFloat width) {
    WFFillRounded(rect, radius, fill);
    WFStrokeRounded(rect, radius, stroke, width);
}

static void WFFillGradientRounded(NSRect rect, CGFloat radius, NSColor *a, NSColor *b) {
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:rect xRadius:radius yRadius:radius];
    NSGradient *g = [[NSGradient alloc] initWithStartingColor:a endingColor:b];
    [g drawInBezierPath:p angle:-45.0];
}

static void WFFillGradientCircle(NSRect rect, NSColor *a, NSColor *b) {
    NSBezierPath *p = [NSBezierPath bezierPathWithOvalInRect:rect];
    NSGradient *g = [[NSGradient alloc] initWithStartingColor:a endingColor:b];
    [g drawInBezierPath:p angle:-45.0];
}

static void WFFillCircle(NSRect rect, NSColor *color) {
    [[NSBezierPath bezierPathWithOvalInRect:rect] fill];
    (void)color;
}

static void WFDrawKnob(NSRect rect) {
    NSShadow *shadow = [[NSShadow alloc] init];
    shadow.shadowBlurRadius = 3.0;
    shadow.shadowOffset = NSMakeSize(0, -1);
    shadow.shadowColor = [NSColor colorWithWhite:0 alpha:0.28];
    [NSGraphicsContext saveGraphicsState];
    [shadow set];
    [WFNS(wf_knob()) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:rect] fill];
    [NSGraphicsContext restoreGraphicsState];
}

static void WFDrawBars(NSRect orb, NSInteger active, NSInteger total, NSColor *onColor, NSColor *offColor) {
    CGFloat heights[4] = {5.0, 8.0, 11.0, 14.0};
    CGFloat barW = 2.5, gap = 2.0;
    if (total > 4) {
        total = 4;
    }
    CGFloat totalW = total * barW + (total - 1) * gap;
    CGFloat startX = NSMidX(orb) - totalW / 2.0;
    CGFloat baseY = NSMaxY(orb) - 8.0;
    for (NSInteger i = 0; i < total; i++) {
        CGFloat h = heights[i];
        NSRect r = NSMakeRect(startX + i * (barW + gap), baseY - h, barW, h);
        NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:1.25 yRadius:1.25];
        [(i < active ? onColor : offColor) setFill];
        [p fill];
    }
}

static NSImage *WFMakeStatusBarsImage(void) {
    NSImage *img = [NSImage imageWithSize:NSMakeSize(13, 13) flipped:YES drawingHandler:^BOOL(NSRect dst) {
        (void)dst;
        CGFloat heights[3] = {4.0, 7.0, 10.0};
        for (int i = 0; i < 3; i++) {
            NSRect r = NSMakeRect(0.7 + i * 3.7, 12.2 - heights[i], 2.2, heights[i]);
            NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:r xRadius:1.1 yRadius:1.1];
            [[NSColor blackColor] setFill];
            [p fill];
        }
        return YES;
    }];
    img.template = YES;
    return img;
}

// MARK: - Base view

// The panel and notch both draw this same opaque-enough base over the material,
// so the backdrop can no longer change the surfaces text sits on.
@interface WFBaseView : NSView
@end

@implementation WFBaseView

- (instancetype)initWithFrame:(NSRect)frameRect {
    self = [super initWithFrame:frameRect];
    if (self) {
        self.wantsLayer = YES;
        self.layer.backgroundColor = [NSColor clearColor].CGColor;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }

- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    BOOL dark = WFIsDarkAppearance(self.effectiveAppearance);
    NSColor *base = WFBaseColor(dark);
    [base setFill];
    NSRectFillUsingOperation(self.bounds, NSCompositingOperationSourceOver);
}

@end

// MARK: - Content view

@class WFContentView;

@protocol WFContentViewDelegate <NSObject>
- (void)contentView:(WFContentView *)view didClickControl:(NSString *)control;
- (void)contentViewDidChangeTheme:(WFContentView *)view;
@end

@interface WFContentView : NSView
@property(nonatomic, weak) id<WFContentViewDelegate> delegate;
@property(nonatomic, strong) NSDictionary *model;
@property(nonatomic, assign) CGFloat computedHeight;
@property(nonatomic, strong) NSMutableDictionary<NSString *, NSValue *> *rects;
@property(nonatomic, copy) NSString *hoverControl;
@property(nonatomic, copy) NSString *pressedControl;
@property(nonatomic, strong) NSTrackingArea *tracking;
- (void)setModelDictionary:(NSDictionary *)model;
- (BOOL)darkMode;
@end

@implementation WFContentView

- (instancetype)initWithFrame:(NSRect)frameRect {
    self = [super initWithFrame:frameRect];
    if (self) {
        self.wantsLayer = YES;
        self.layer.backgroundColor = [NSColor clearColor].CGColor;
        _rects = [NSMutableDictionary dictionary];
    }
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)acceptsFirstResponder { return YES; }

- (BOOL)darkMode {
    return WFIsDarkAppearance(self.effectiveAppearance);
}

- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    [self.delegate contentViewDidChangeTheme:self];
    [self setNeedsDisplay:YES];
}

- (NSRect)rectFor:(NSString *)key {
    NSValue *v = self.rects[key];
    return v != nil ? v.rectValue : NSZeroRect;
}

- (void)setRect:(NSRect)rect forKey:(NSString *)key {
    self.rects[key] = [NSValue valueWithRect:rect];
}

- (void)setModelDictionary:(NSDictionary *)model {
    self.model = [model copy];
    self.hoverControl = nil;
    self.pressedControl = nil;
    [self recalcLayout];
    [self setNeedsDisplay:YES];
}

- (void)recalcLayout {
    [self.rects removeAllObjects];
    NSDictionary *m = self.model ?: @{};
    NSString *mode = WFStr(m[@"mode"]);
    CGFloat y = 15.0;
    [self setRect:NSMakeRect(16.0, y, WFWidth - 32.0, 22.0) forKey:@"topline"];
    y += 22.0 + 11.0;

    if ([mode isEqualToString:@"live"]) {
        [self setRect:NSMakeRect(16.0, y, 324.0, 73.0) forKey:@"hero"];
        y += 73.0 + 11.0;
        [self setRect:NSMakeRect(16.0, y, 157.0, 60.0) forKey:@"scan"];
        [self setRect:NSMakeRect(16.0 + 167.0, y, 157.0, 60.0) forKey:@"reconnect"];
        y += 60.0 + 10.0;
        [self setRect:NSMakeRect(16.0, y, 324.0, 54.0) forKey:@"auto"];
        y += 54.0 + 12.0;
        [self setRect:NSMakeRect(16.0, y, 324.0, 18.0) forKey:@"section"];
        y += 18.0 + 6.0;
        NSArray *rows = [m[@"rows"] isKindOfClass:[NSArray class]] ? (NSArray *)m[@"rows"] : @[];
        CGFloat listH = rows.count > 0 ? (8.0 + rows.count * 42.0 + (rows.count - 1) * 2.0) : 56.0;
        [self setRect:NSMakeRect(16.0, y, 324.0, listH) forKey:@"list"];
        y += listH + 12.0;
    } else {
        NSString *body = WFStr(m[@"permission_body"]);
        NSString *button = WFStr(m[@"permission_button"]);
        CGFloat bodyH = MAX(18.0, WFParagraphHeight(body, 11.5, NSFontWeightMedium, 268.0));
        CGFloat cardH = 18.0 + 52.0 + 5.0 + 12.0 + 2.0 + 21.0 + 3.0 + bodyH + (button.length > 0 ? 9.0 + 40.0 : 0.0) + 16.0;
        NSRect card = NSMakeRect(16.0, y, 324.0, cardH);
        [self setRect:card forKey:@"permCard"];
        if (button.length > 0) {
            [self setRect:NSMakeRect(card.origin.x + 16.0, NSMaxY(card) - 16.0 - 40.0, 292.0, 40.0) forKey:@"location"];
        }
        y += cardH + 10.0;
        [self setRect:NSMakeRect(16.0, y, 324.0, 54.0) forKey:@"auto"];
        y += 54.0 + 12.0;
    }

    NSString *notice = WFStr(m[@"notice"]);
    if (notice.length > 0) {
        [self setRect:NSMakeRect(16.0, y, 324.0, 28.0) forKey:@"notice"];
        y += 28.0 + 10.0;
    }

    [self setRect:NSMakeRect(16.0, y, 324.0, 34.0) forKey:@"footer"];
    CGFloat loginW = 79.0 + WFMeasure(@"Start at login", WFFont(11.5, NSFontWeightSemibold), 0);
    [self setRect:NSMakeRect(16.0, y, ceil(loginW), 34.0) forKey:@"login"];
    CGFloat quitW = WFMeasure(@"Quit", WFFont(12.0, NSFontWeightSemibold), 0) + 28.0;
    [self setRect:NSMakeRect(340.0 - quitW, y, quitW, 34.0) forKey:@"quit"];
    [self setRect:NSMakeRect(340.0 - quitW - 6.0 - 34.0, y, 34.0, 34.0) forKey:@"logs"];
    y += 34.0 + 14.0;
    self.computedHeight = y;
}

- (NSString *)controlAtPoint:(NSPoint)p {
    NSArray<NSString *> *order;
    if ([WFStr(self.model[@"mode"]) isEqualToString:@"live"]) {
        order = @[ @"scan", @"reconnect", @"auto", @"login", @"logs", @"quit", @"location" ];
    } else {
        order = @[ @"location", @"login", @"logs", @"quit" ];
    }
    for (NSString *key in order) {
        NSRect r = [self rectFor:key];
        if (!NSIsEmptyRect(r) && NSPointInRect(p, r)) {
            return key;
        }
    }
    return nil;
}

// MARK: Events

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (self.tracking != nil) {
        [self removeTrackingArea:self.tracking];
    }
    self.tracking = [[NSTrackingArea alloc] initWithRect:self.bounds
                                                 options:(NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect)
                                                   owner:self
                                                userInfo:nil];
    [self addTrackingArea:self.tracking];
}

- (void)mouseMoved:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    NSString *c = [self controlAtPoint:p];
    if (c != self.hoverControl && !(c == nil && self.hoverControl == nil)) {
        self.hoverControl = c;
        [self setNeedsDisplay:YES];
    }
    if (self.hoverControl != nil) {
        [[NSCursor pointingHandCursor] set];
    } else {
        [[NSCursor arrowCursor] set];
    }
}

- (void)mouseExited:(NSEvent *)event {
    (void)event;
    if (self.hoverControl != nil) {
        self.hoverControl = nil;
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseDown:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    self.pressedControl = [self controlAtPoint:p];
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    NSString *c = [self controlAtPoint:p];
    NSString *pressed = self.pressedControl;
    self.pressedControl = nil;
    [self setNeedsDisplay:YES];
    if (c != nil && pressed != nil && [c isEqualToString:pressed]) {
        [self.delegate contentView:self didClickControl:c];
    }
}

// MARK: Drawing

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    NSDictionary *m = self.model;
    if (m == nil) {
        return;
    }
    BOOL dark = [self darkMode];
    [self drawTopline:dark model:m];
    if ([WFStr(m[@"mode"]) isEqualToString:@"live"]) {
        [self drawLive:dark model:m];
    } else {
        [self drawPermission:dark model:m];
    }
    [self drawNotice:dark model:m];
    [self drawFooter:dark model:m];
}

- (void)drawTopline:(BOOL)dark model:(NSDictionary *)m {
    NSRect line = [self rectFor:@"topline"];
    NSRect orb = NSMakeRect(line.origin.x, line.origin.y, 21.0, 21.0);
    WFFillGradientCircle(orb, WFOrbA(dark), WFOrbB(dark));
    WFDrawSymbol(@"infinity", NSInsetRect(orb, 4.5, 4.5), 11.0, NSFontWeightSemibold, WFOrbFg(dark));
    WFDrawText(@"Whyfy", WFFont(13.5, NSFontWeightSemibold), WFInk(dark), NSMakeRect(NSMaxX(orb) + 7.0, line.origin.y + 1.5, 140.0, 18.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.2);

    NSString *chip = WFStr(m[@"chip"]);
    NSString *tone = WFStr(m[@"chip_tone"]);
    NSFont *cf = WFFont(10.0, NSFontWeightSemibold);
    CGFloat tw = WFMeasure(chip, cf, 0.2);
    CGFloat cw = 7.0 + 6.0 + 5.0 + tw + 9.0;
    CGFloat ch = 21.0;
    CGFloat cx = NSMaxX(line) - cw;
    CGFloat cy = line.origin.y + 0.5;
    NSColor *textColor;
    NSColor *bgColor;
    if ([tone isEqualToString:@"warn"]) {
        textColor = WFWarm(dark);
        bgColor = WFWarmSoft(dark);
    } else if ([tone isEqualToString:@"muted"]) {
        textColor = WFMuted(dark);
        bgColor = WFCard(dark);
    } else {
        textColor = WFAccent(dark);
        bgColor = WFAccentSoft(dark);
    }
    WFFillRounded(NSMakeRect(cx, cy, cw, ch), ch / 2.0, bgColor);
    [textColor setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx + 7.0, cy + ch / 2.0 - 3.0, 6.0, 6.0)] fill];
    WFDrawText(chip, cf, textColor, NSMakeRect(cx + 18.0, cy + 4.0, tw + 1.0, 13.0), NSTextAlignmentLeft, NSLineBreakByClipping, 0.2);
}

- (void)drawSparkline:(NSRect)rect samples:(NSArray *)samples color:(NSColor *)color {
    if (![samples isKindOfClass:[NSArray class]] || samples.count == 0) {
        return;
    }
    NSMutableArray<NSNumber *> *vals = [NSMutableArray array];
    double minV = 1e9, maxV = -1e9;
    for (id v in samples) {
        if ([v isKindOfClass:[NSNumber class]]) {
            double d = [(NSNumber *)v doubleValue];
            [vals addObject:@(d)];
            if (d < minV) minV = d;
            if (d > maxV) maxV = d;
        }
    }
    if (vals.count == 0) {
        return;
    }
    if (vals.count == 1) {
        [vals addObject:vals[0]];
    }
    if (maxV - minV < 0.001) {
        maxV = minV + 1.0;
    }
    NSUInteger count = vals.count;
    NSBezierPath *line = [NSBezierPath bezierPath];
    line.lineWidth = 1.8;
    line.lineJoinStyle = NSLineJoinStyleRound;
    line.lineCapStyle = NSLineCapStyleRound;
    for (NSUInteger i = 0; i < count; i++) {
        CGFloat x = rect.origin.x + rect.size.width * (CGFloat)i / (CGFloat)(count - 1);
        CGFloat norm = (CGFloat)((vals[i].doubleValue - minV) / (maxV - minV));
        CGFloat y = NSMaxY(rect) - 3.0 - norm * (rect.size.height - 6.0);
        NSPoint p = NSMakePoint(x, y);
        if (i == 0) {
            [line moveToPoint:p];
        } else {
            [line lineToPoint:p];
        }
    }
    NSBezierPath *area = [line copy];
    [area lineToPoint:NSMakePoint(NSMaxX(rect), NSMaxY(rect))];
    [area lineToPoint:NSMakePoint(NSMinX(rect), NSMaxY(rect))];
    [area closePath];
    [[color colorWithAlphaComponent:0.16] setFill];
    [area fill];
    [color setStroke];
    [line stroke];
}

- (void)drawLive:(BOOL)dark model:(NSDictionary *)m {
    NSString *mood = WFStr(m[@"mood"]);
    NSColor *spark = WFSpark(dark, mood);

    // Hero
    NSRect hero = [self rectFor:@"hero"];
    NSColor *heroTop = WFNS(wf_hero_top(dark));
    NSColor *heroBot = WFNS(wf_hero_bottom(dark));
    WFFillGradientRounded(hero, 24.0, heroTop, heroBot);
    WFStrokeRounded(hero, 24.0, WFCardBorder(dark), 1.0);

    NSRect orb = NSMakeRect(hero.origin.x + 12.0, hero.origin.y + 12.5, 48.0, 48.0);
    WFFillGradientCircle(orb, WFOrbA(dark), WFOrbB(dark));
    WFDrawSymbol(@"wifi", NSInsetRect(orb, 11.5, 11.5), 25.0, NSFontWeightSemibold, WFOrbFg(dark));
    NSRect dotOuter = NSMakeRect(NSMaxX(orb) - 12.5, NSMaxY(orb) - 13.5, 13.0, 13.0);
    [WFDotRing(dark) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:dotOuter] fill];
    [spark setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dotOuter, 2.5, 2.5)] fill];

    CGFloat mainX = hero.origin.x + 71.0;
    CGFloat rightW = 84.0;
    CGFloat mainW = NSMaxX(hero) - 13.0 - rightW - 8.0 - mainX;
    WFDrawText(@"CURRENT NETWORK", WFFont(9.5, NSFontWeightBold), WFFaint(dark), NSMakeRect(mainX, hero.origin.y + 11.5, mainW, 12.0), NSTextAlignmentLeft, NSLineBreakByClipping, 1.2);
    WFDrawText(WFStr(m[@"ssid"]), WFFont(17.0, NSFontWeightSemibold), WFInk(dark), NSMakeRect(mainX, hero.origin.y + 23.0, mainW, 21.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, -0.3);
    WFDrawText(WFStr(m[@"meta"]), WFFont(11.0, NSFontWeightMedium), WFMuted(dark), NSMakeRect(mainX, hero.origin.y + 46.0, mainW, 14.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, 0);

    NSString *rssi = WFStr(m[@"rssi"]);
    NSString *unit = WFStr(m[@"rssi_unit"]);
    NSFont *rf = WFNumberFont(27.0, NSFontWeightSemibold);
    NSFont *uf = WFFont(10.0, NSFontWeightSemibold);
    CGFloat rw = WFMeasure(rssi, rf, -0.8);
    CGFloat uw = unit.length > 0 ? WFMeasure(unit, uf, 0) : 0;
    CGFloat gap = unit.length > 0 ? 3.0 : 0;
    CGFloat totalW = rw + gap + uw;
    CGFloat rightEdge = NSMaxX(hero) - 13.0;
    WFDrawText(rssi, rf, WFInk(dark), NSMakeRect(rightEdge - totalW, hero.origin.y + 9.0, rw + 2.0, 33.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.8);
    if (unit.length > 0) {
        WFDrawText(unit, uf, WFMuted(dark), NSMakeRect(rightEdge - uw, hero.origin.y + 22.0, uw + 1.0, 13.0), NSTextAlignmentLeft, NSLineBreakByClipping, 0);
    }
    NSArray *samples = [m[@"spark"] isKindOfClass:[NSArray class]] ? (NSArray *)m[@"spark"] : @[];
    [self drawSparkline:NSMakeRect(rightEdge - 84.0, hero.origin.y + 43.0, 84.0, 22.0) samples:samples color:spark];

    // Action tiles
    [self drawTile:[self rectFor:@"scan"] key:@"scan" icon:@"magnifyingglass" alt:NO title:@"Scan now" sub:@"Refresh nearby" dark:dark];
    [self drawTile:[self rectFor:@"reconnect"] key:@"reconnect" icon:@"arrow.triangle.2.circlepath" alt:YES title:@"Reconnect" sub:@"Join strongest" dark:dark];

    // Auto card
    [self drawAutoCard:[self rectFor:@"auto"] model:m dark:dark muted:NO];

    // Section head
    NSRect section = [self rectFor:@"section"];
    WFDrawText(@"SAVED NEARBY", WFFont(9.5, NSFontWeightBold), WFFaint(dark), NSMakeRect(section.origin.x + 4.0, section.origin.y + 2.5, 140.0, 13.0), NSTextAlignmentLeft, NSLineBreakByClipping, 1.2);
    NSString *chip = WFStr(m[@"nearby_chip"]);
    if (chip.length > 0) {
        NSFont *chipFont = WFFont(10.0, NSFontWeightSemibold);
        CGFloat cw = MIN(WFMeasure(chip, chipFont, 0) + 16.0, 190.0);
        NSRect chipRect = NSMakeRect(NSMaxX(section) - cw, section.origin.y, cw, 18.0);
        WFFillRounded(chipRect, 9.0, WFCard(dark));
        WFStrokeRounded(chipRect, 9.0, WFCardBorder(dark), 1.0);
        WFDrawText(chip, chipFont, WFMuted(dark), NSMakeRect(chipRect.origin.x + 8.0, chipRect.origin.y + 2.5, cw - 16.0, 13.0), NSTextAlignmentCenter, NSLineBreakByTruncatingTail, 0);
    }

    // Network list
    [self drawNetList:dark model:m];
}

- (void)drawTile:(NSRect)tile key:(NSString *)key icon:(NSString *)icon alt:(BOOL)alt title:(NSString *)title sub:(NSString *)sub dark:(BOOL)dark {
    BOOL hover = [self.hoverControl isEqualToString:key];
    NSColor *fill;
    if (alt) {
        fill = hover ? WFCardStrong(dark) : WFCard(dark);
    } else {
        fill = hover ? WFNS(wf_scan_hover(dark)) : WFGlassStrong(dark);
    }
    if (hover) {
        CGRect shadowPath = tile;
        (void)shadowPath;
    }
    WFFillStrokeRounded(tile, 26.0, fill, WFCardBorder(dark), 1.0);
    NSRect orb = NSMakeRect(tile.origin.x + 8.0, tile.origin.y + 11.0, 38.0, 38.0);
    if (alt) {
        WFFillStrokeRounded(orb, 19.0, WFCardStrong(dark), WFCardBorder(dark), 1.0);
        WFDrawSymbol(icon, NSInsetRect(orb, 9.5, 9.5), 18.0, NSFontWeightSemibold, WFAccent(dark));
    } else {
        WFFillGradientCircle(orb, WFOrbA(dark), WFOrbB(dark));
        WFDrawSymbol(icon, NSInsetRect(orb, 9.5, 9.5), 18.5, NSFontWeightSemibold, WFOrbFg(dark));
    }
    CGFloat tx = tile.origin.x + 8.0 + 38.0 + 9.0;
    CGFloat tw = NSMaxX(tile) - 10.0 - tx;
    WFDrawText(title, WFFont(13.0, NSFontWeightSemibold), WFInk(dark), NSMakeRect(tx, tile.origin.y + 14.0, tw, 17.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.15);
    WFDrawText(sub, WFFont(10.5, NSFontWeightMedium), WFMuted(dark), NSMakeRect(tx, tile.origin.y + 31.0, tw, 14.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, 0);
}

- (void)drawAutoCard:(NSRect)card model:(NSDictionary *)m dark:(BOOL)dark muted:(BOOL)muted {
    BOOL on = muted ? NO : WFBool(m[@"auto_on"], NO);
    BOOL hover = !muted && [self.hoverControl isEqualToString:@"auto"];
    WFFillStrokeRounded(card, 22.0, hover ? WFCardStrong(dark) : WFCard(dark), WFCardBorder(dark), 1.0);
    CGFloat alpha = muted ? 0.76 : 1.0;
    (void)alpha;

    NSRect orb = NSMakeRect(card.origin.x + 9.0, card.origin.y + 9.0, 36.0, 36.0);
    if (on) {
        WFFillRounded(orb, 18.0, WFAccentSoft(dark));
    } else {
        WFFillStrokeRounded(orb, 18.0, WFCard(dark), WFCardBorder(dark), 1.0);
    }
    WFDrawSymbol(@"infinity", NSInsetRect(orb, 8.5, 8.5), 19.0, NSFontWeightSemibold, on ? WFAccent(dark) : WFMuted(dark));

    CGFloat tx = card.origin.x + 9.0 + 36.0 + 10.0;
    CGFloat tw = (NSMaxX(card) - 11.0 - 42.0 - 10.0) - tx;
    WFDrawText(@"Auto switch", WFFont(13.0, NSFontWeightSemibold), WFInk(dark), NSMakeRect(tx, card.origin.y + 9.0, tw, 17.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.15);
    NSString *caption = muted ? @"Paused until Location access is allowed" : WFStr(m[@"auto_caption"]);
    WFDrawText(caption, WFFont(10.5, NSFontWeightMedium), WFMuted(dark), NSMakeRect(tx, card.origin.y + 26.0, tw, 14.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, 0);

    NSRect track = NSMakeRect(NSMaxX(card) - 11.0 - 42.0, card.origin.y + 14.0, 42.0, 26.0);
    WFFillRounded(track, 13.0, on ? WFAccent(dark) : WFTrack(dark));
    NSRect knob = NSMakeRect(track.origin.x + (on ? 18.0 : 2.0), track.origin.y + 2.0, 22.0, 22.0);
    WFDrawKnob(knob);
}

- (void)drawNetList:(BOOL)dark model:(NSDictionary *)m {
    NSRect list = [self rectFor:@"list"];
    WFFillStrokeRounded(list, 22.0, WFCard(dark), WFCardBorder(dark), 1.0);
    NSArray *rows = [m[@"rows"] isKindOfClass:[NSArray class]] ? (NSArray *)m[@"rows"] : @[];
    if (rows.count == 0) {
        WFDrawText(@"No saved networks nearby", WFFont(11.5, NSFontWeightMedium), WFMuted(dark), NSMakeRect(list.origin.x + 12.0, list.origin.y + 20.0, list.size.width - 24.0, 16.0), NSTextAlignmentCenter, NSLineBreakByTruncatingTail, 0);
        return;
    }
    for (NSUInteger i = 0; i < rows.count; i++) {
        if (![rows[i] isKindOfClass:[NSDictionary class]]) {
            continue;
        }
        NSDictionary *row = (NSDictionary *)rows[i];
        NSRect r = NSMakeRect(list.origin.x + 4.0, list.origin.y + 4.0 + i * 44.0, list.size.width - 8.0, 42.0);
        if (i > 0) {
            NSBezierPath *sep = [NSBezierPath bezierPath];
            [sep moveToPoint:NSMakePoint(list.origin.x + 44.0, r.origin.y - 1.5)];
            [sep lineToPoint:NSMakePoint(NSMaxX(list) - 10.0, r.origin.y - 1.5)];
            sep.lineWidth = 1.0;
            [WFHairline(dark) setStroke];
            [sep stroke];
        }
        BOOL best = WFBool(row[@"best"], NO);
        BOOL current = WFBool(row[@"current"], NO);
        if (best) {
            WFFillRounded(r, 18.0, WFAccentSoft(dark));
        } else if (current) {
            WFFillRounded(r, 18.0, WFCardStrong(dark));
        }
        NSString *tone = WFStr(row[@"tone"]);
        NSRect orb = NSMakeRect(r.origin.x + 6.0, r.origin.y + 6.0, 30.0, 30.0);
        NSColor *barOn;
        NSColor *barOff;
        if ([tone isEqualToString:@"accent"]) {
            WFFillGradientCircle(orb, WFOrbA(dark), WFOrbB(dark));
            barOn = WFOrbFg(dark);
            barOff = [WFOrbFg(dark) colorWithAlphaComponent:0.22];
        } else {
            WFFillStrokeRounded(orb, 15.0, WFCardStrong(dark), WFCardBorder(dark), 1.0);
            barOn = [tone isEqualToString:@"weak"] ? WFWarm(dark) : WFMuted(dark);
            barOff = [barOn colorWithAlphaComponent:0.22];
        }
        NSInteger bars = [row[@"bars"] isKindOfClass:[NSNumber class]] ? [(NSNumber *)row[@"bars"] integerValue] : 0;
        WFDrawBars(orb, bars, 4, barOn, barOff);

        CGFloat mainX = r.origin.x + 46.0;
        NSString *rssi = WFStr(row[@"rssi"]);
        NSString *unit = WFStr(row[@"rssi_unit"]);
        NSFont *rf = WFNumberFont(12.0, NSFontWeightSemibold);
        NSFont *uf = WFFont(9.5, NSFontWeightSemibold);
        CGFloat rw = WFMeasure(rssi, rf, -0.1);
        CGFloat uw = unit.length > 0 ? WFMeasure(unit, uf, 0) : 0;
        CGFloat rssiW = rw + (unit.length > 0 ? 2.0 + uw : 0);
        CGFloat rx = NSMaxX(r) - 8.0 - rssiW;
        WFDrawText(rssi, rf, WFInk(dark), NSMakeRect(rx, r.origin.y + 13.0, rw + 1.0, 16.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.1);
        if (unit.length > 0) {
            WFDrawText(unit, uf, WFFaint(dark), NSMakeRect(rx + rw + 2.0, r.origin.y + 16.0, uw + 1.0, 12.0), NSTextAlignmentLeft, NSLineBreakByClipping, 0);
        }

        CGFloat mainW = rx - 6.0 - mainX;
        NSString *name = WFStr(row[@"ssid"]);
        NSString *badge = WFStr(row[@"badge"]);
        NSFont *nameFont = WFFont(12.5, NSFontWeightSemibold);
        NSFont *badgeFont = WFFont(8.5, NSFontWeightBold);
        NSString *badgeText = badge.uppercaseString;
        CGFloat bw = badgeText.length > 0 ? WFMeasure(badgeText, badgeFont, 0.55) + 12.0 : 0;
        CGFloat nameMax = mainW - (bw > 0 ? bw + 6.0 : 0);
        CGFloat actualNameW = MIN(WFMeasure(name, nameFont, -0.1), nameMax);
        WFDrawText(name, nameFont, WFInk(dark), NSMakeRect(mainX, r.origin.y + 6.0, nameMax, 16.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, -0.1);
        if (bw > 0) {
            NSRect br = NSMakeRect(mainX + actualNameW + 6.0, r.origin.y + 7.0, bw, 13.0);
            if ([badge isEqualToString:@"Best"]) {
                WFFillRounded(br, 6.5, WFAccent(dark));
                WFDrawText(badgeText, badgeFont, WFAccentInk(dark), NSMakeRect(br.origin.x + 6.0, br.origin.y + 2.0, bw - 12.0, 10.0), NSTextAlignmentCenter, NSLineBreakByClipping, 0.55);
            } else {
                WFFillStrokeRounded(br, 6.5, WFCardStrong(dark), WFHairline(dark), 1.0);
                WFDrawText(badgeText, badgeFont, WFInk(dark), NSMakeRect(br.origin.x + 6.0, br.origin.y + 2.0, bw - 12.0, 10.0), NSTextAlignmentCenter, NSLineBreakByClipping, 0.55);
            }
        }
        WFDrawText(WFStr(row[@"sub"]), WFFont(10.5, NSFontWeightMedium), WFMuted(dark), NSMakeRect(mainX, r.origin.y + 24.0, mainW, 14.0), NSTextAlignmentLeft, NSLineBreakByTruncatingTail, 0);
    }
}

- (void)drawPermission:(BOOL)dark model:(NSDictionary *)m {
    NSRect card = [self rectFor:@"permCard"];
    WFFillStrokeRounded(card, 24.0, WFCard(dark), WFCardBorder(dark), 1.0);
    CGFloat cx = NSMidX(card);
    NSRect orb = NSMakeRect(cx - 26.0, card.origin.y + 18.0, 52.0, 52.0);
    WFFillGradientCircle(orb, WFNS(wf_permission_orb_a()), WFNS(wf_permission_orb_b()));
    WFDrawSymbol(@"location", NSInsetRect(orb, 14.5, 14.5), 23.0, NSFontWeightSemibold, WFNS(wf_permission_orb_fg()));
    CGFloat y = NSMaxY(orb) + 5.0;
    WFDrawText(@"PERMISSION NEEDED", WFFont(9.5, NSFontWeightBold), WFWarm(dark), NSMakeRect(card.origin.x + 16.0, y, 292.0, 12.0), NSTextAlignmentCenter, NSLineBreakByClipping, 1.2);
    y += 12.0 + 2.0;
    WFDrawText(WFStr(m[@"permission_title"]), WFFont(16.0, NSFontWeightSemibold), WFInk(dark), NSMakeRect(card.origin.x + 16.0, y, 292.0, 21.0), NSTextAlignmentCenter, NSLineBreakByTruncatingTail, -0.25);
    y += 21.0 + 3.0;
    NSString *body = WFStr(m[@"permission_body"]);
    CGFloat bodyH = MAX(18.0, WFParagraphHeight(body, 11.5, NSFontWeightMedium, 268.0));
    WFDrawParagraph(body, WFFont(11.5, NSFontWeightMedium), WFMuted(dark), NSMakeRect(cx - 134.0, y, 268.0, bodyH), NSTextAlignmentCenter);
    y += bodyH + 9.0;
    NSString *button = WFStr(m[@"permission_button"]);
    if (button.length > 0) {
        NSRect br = [self rectFor:@"location"];
        BOOL hover = [self.hoverControl isEqualToString:@"location"];
        WFFillGradientRounded(br, 20.0, hover ? WFNS(wf_permission_button_hover_a()) : WFOrbA(dark), hover ? WFNS(wf_permission_button_hover_b()) : WFOrbB(dark));
        NSFont *bf = WFFont(12.5, NSFontWeightSemibold);
        CGFloat tw = WFMeasure(button, bf, -0.1);
        CGFloat totalW = tw + 6.0 + 12.0;
        CGFloat sx = NSMidX(br) - totalW / 2.0;
        WFDrawText(button, bf, WFOrbFg(dark), NSMakeRect(sx, NSMidY(br) - 8.0, tw + 1.0, 16.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.1);
        WFDrawSymbol(@"arrow.right", NSMakeRect(sx + tw + 6.0, NSMidY(br) - 7.0, 12.0, 14.0), 12.0, NSFontWeightSemibold, WFOrbFg(dark));
    }
    (void)y;
    [self drawAutoCard:[self rectFor:@"auto"] model:m dark:dark muted:YES];
}

- (void)drawNotice:(BOOL)dark model:(NSDictionary *)m {
    NSString *notice = WFStr(m[@"notice"]);
    if (notice.length == 0) {
        return;
    }
    NSRect r = [self rectFor:@"notice"];
    if (NSIsEmptyRect(r)) {
        return;
    }
    NSColor *bg = WFNS(wf_notice_bg(dark));
    NSColor *fg = WFNS(wf_notice_fg(dark));
    WFFillRounded(r, 14.0, bg);
    WFDrawText(notice, WFFont(11.0, NSFontWeightSemibold), fg, NSMakeRect(r.origin.x + 13.0, r.origin.y + 7.0, r.size.width - 26.0, 14.0), NSTextAlignmentCenter, NSLineBreakByTruncatingTail, 0);
}

- (void)drawFooter:(BOOL)dark model:(NSDictionary *)m {
    BOOL loginOn = WFBool(m[@"login_on"], NO);

    // Start at login pill
    NSRect login = [self rectFor:@"login"];
    BOOL loginHover = [self.hoverControl isEqualToString:@"login"];
    WFFillStrokeRounded(login, login.size.height / 2.0, loginHover ? WFCardStrong(dark) : WFCard(dark), WFCardBorder(dark), 1.0);
    NSRect orb = NSMakeRect(login.origin.x + 4.0, login.origin.y + 4.0, 26.0, 26.0);
    WFFillStrokeRounded(orb, 13.0, WFCardStrong(dark), WFCardBorder(dark), 1.0);
    WFDrawSymbol(@"power", NSInsetRect(orb, 6.5, 6.5), 13.0, NSFontWeightSemibold, WFAccent(dark));
    WFDrawText(@"Start at login", WFFont(11.5, NSFontWeightSemibold), WFInk(dark), NSMakeRect(login.origin.x + 37.0, login.origin.y + 10.0, login.size.width - 37.0 - 7.0 - 28.0 - 5.0, 15.0), NSTextAlignmentLeft, NSLineBreakByClipping, -0.1);
    NSRect mini = NSMakeRect(NSMaxX(login) - 7.0 - 28.0, login.origin.y + (login.size.height - 17.0) / 2.0, 28.0, 17.0);
    WFFillRounded(mini, 8.5, loginOn ? WFAccent(dark) : WFTrack(dark));
    NSRect miniKnob = NSMakeRect(mini.origin.x + (loginOn ? 13.0 : 2.0), mini.origin.y + 2.0, 13.0, 13.0);
    WFDrawKnob(miniKnob);

    // Open logs round button
    NSRect logs = [self rectFor:@"logs"];
    BOOL logsHover = [self.hoverControl isEqualToString:@"logs"];
    WFFillStrokeRounded(logs, 17.0, logsHover ? WFCardStrong(dark) : WFCard(dark), WFCardBorder(dark), 1.0);
    WFDrawSymbol(@"doc.text", NSInsetRect(logs, 9.5, 9.5), 15.0, NSFontWeightSemibold, WFInk(dark));

    // Quit pill
    NSRect quit = [self rectFor:@"quit"];
    BOOL quitHover = [self.hoverControl isEqualToString:@"quit"];
    WFFillStrokeRounded(quit, 17.0, quitHover ? WFCardStrong(dark) : WFCard(dark), WFCardBorder(dark), 1.0);
    WFDrawText(@"Quit", WFFont(12.0, NSFontWeightSemibold), WFInk(dark), NSMakeRect(quit.origin.x, quit.origin.y + 9.0, quit.size.width, 16.0), NSTextAlignmentCenter, NSLineBreakByClipping, -0.1);
}

@end

// MARK: - Panel

@interface WFPanel : NSPanel
@end
@implementation WFPanel
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return NO; }
- (NSRect)constrainFrameRect:(NSRect)frameRect toScreen:(NSScreen *)screen {
    // Keep the transparent shadow margin free to extend under the menu bar so the
    // body and notch stay anchored directly beneath the status item.
    (void)screen;
    return frameRect;
}
@end

@interface WFUIController : NSObject <WFContentViewDelegate>
@property(nonatomic, strong) NSStatusItem *statusItem;
@property(nonatomic, strong) WFPanel *panel;
@property(nonatomic, strong) NSView *root;
@property(nonatomic, strong) NSView *shadowWrap;
@property(nonatomic, strong) NSVisualEffectView *glass;
@property(nonatomic, strong) WFBaseView *panelBase;
@property(nonatomic, strong) NSVisualEffectView *notch;
@property(nonatomic, strong) WFBaseView *notchBase;
@property(nonatomic, strong) WFContentView *content;
@property(nonatomic, strong) NSDictionary *model;
@property(nonatomic, strong) id localMonitor;
@property(nonatomic, strong) id globalMonitor;
@property(nonatomic, assign) uint32_t clicks;
@property(nonatomic, assign) BOOL dark;
@property(nonatomic, copy) NSString *lastTitle;
@property(nonatomic, strong) NSMutableDictionary<NSNumber *, NSNumber *> *menuBarHeights;
@end

@implementation WFUIController

- (instancetype)init {
    self = [super init];
    if (self) {
        self.clicks = 0;
        self.menuBarHeights = [NSMutableDictionary dictionary];

        // Status bar item
        self.statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
        NSStatusBarButton *button = self.statusItem.button;
        button.image = WFMakeStatusBarsImage();
        button.imagePosition = NSImageLeft;
        button.imageHugsTitle = YES;
        button.target = self;
        [button sendActionOn:NSEventMaskLeftMouseUp];
        button.action = @selector(onStatusItem:);
        [self setStatusTitle:@"∞ Whyfy"];

        // Borderless transparent panel with room for the layer shadow and notch.
        self.panel = [[WFPanel alloc] initWithContentRect:NSMakeRect(0, 0, WFWidth + 2 * WFMargin, 560)
                                                styleMask:(NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel)
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
        self.panel.opaque = NO;
        self.panel.backgroundColor = [NSColor clearColor];
        self.panel.hasShadow = NO;
        self.panel.level = NSFloatingWindowLevel;
        self.panel.hidesOnDeactivate = YES;
        self.panel.releasedWhenClosed = NO;
        self.panel.movable = NO;
        self.panel.movableByWindowBackground = NO;
        self.panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorIgnoresCycle;
        self.panel.animationBehavior = NSWindowAnimationBehaviorUtilityWindow;

        self.root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth + 2 * WFMargin, 560)];
        self.root.wantsLayer = YES;
        self.root.layer.backgroundColor = [NSColor clearColor].CGColor;

        self.notch = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, 14, 14)];
        self.notch.material = NSVisualEffectMaterialPopover;
        self.notch.blendingMode = NSVisualEffectBlendingModeBehindWindow;
        self.notch.state = NSVisualEffectStateActive;
        self.notch.wantsLayer = YES;
        self.notch.layer.cornerRadius = 4.0;
        self.notch.layer.masksToBounds = YES;
        self.notch.layer.borderWidth = 0.5;
        self.notchBase = [[WFBaseView alloc] initWithFrame:NSMakeRect(0, 0, 14, 14)];
        self.notchBase.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
        [self.notch addSubview:self.notchBase];
        [self.root addSubview:self.notch];

        self.shadowWrap = [[NSView alloc] initWithFrame:NSMakeRect(WFMargin, WFMargin, WFWidth, 480)];
        self.shadowWrap.wantsLayer = YES;
        self.shadowWrap.layer.backgroundColor = [NSColor clearColor].CGColor;
        self.shadowWrap.layer.masksToBounds = NO;
        self.shadowWrap.layer.shadowColor = [NSColor blackColor].CGColor;
        self.shadowWrap.layer.shadowRadius = 14.0;
        self.shadowWrap.layer.shadowOffset = NSMakeSize(0, -5);
        [self.root addSubview:self.shadowWrap];

        self.glass = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, 480)];
        self.glass.material = NSVisualEffectMaterialPopover;
        self.glass.blendingMode = NSVisualEffectBlendingModeBehindWindow;
        self.glass.state = NSVisualEffectStateActive;
        self.glass.wantsLayer = YES;
        self.glass.layer.cornerRadius = WFRadius;
        self.glass.layer.masksToBounds = YES;
        self.glass.layer.borderWidth = 0.5;
        [self.shadowWrap addSubview:self.glass];

        self.panelBase = [[WFBaseView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, 480)];
        [self.glass addSubview:self.panelBase];

        self.content = [[WFContentView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, 480)];
        self.content.delegate = self;
        [self.glass addSubview:self.content];

        self.panel.contentView = self.root;

        __weak typeof(self) weakSelf = self;
        self.localMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown)
                                                                  handler:^NSEvent *(NSEvent *event) {
            __strong typeof(weakSelf) strongSelf = weakSelf;
            if (strongSelf != nil && strongSelf.panel.isVisible && event.window != strongSelf.panel) {
                NSPoint point = event.window != nil
                    ? [event.window convertPointToScreen:[event locationInWindow]]
                    : [NSEvent mouseLocation];
                if ([strongSelf monitorPressAtScreenPointShouldHide:point leftButton:event.type == NSEventTypeLeftMouseDown]) {
                    [strongSelf hidePanel];
                }
            }
            return event;
        }];
        self.globalMonitor = [NSEvent addGlobalMonitorForEventsMatchingMask:(NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown)
                                                                     handler:^(NSEvent *event) {
            __strong typeof(weakSelf) strongSelf = weakSelf;
            if (strongSelf != nil) {
                // The event may belong to another app's window; use the current
                // pointer position in screen coordinates for the hit test.
                NSPoint point = [NSEvent mouseLocation];
                if ([strongSelf monitorPressAtScreenPointShouldHide:point leftButton:event.type == NSEventTypeLeftMouseDown]) {
                    [strongSelf hidePanel];
                }
            }
        }];
        [[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:self
                                                               selector:@selector(onAccessibilityDisplayOptionsChanged:)
                                                                   name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                                                                 object:nil];
        self.dark = [self.content darkMode];
        [self updateThemeChrome];
    }
    return self;
}

- (void)dealloc {
    [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:self];
}

- (void)onAccessibilityDisplayOptionsChanged:(NSNotification *)notification {
    (void)notification;
    [self updateThemeChrome];
    [self.content setNeedsDisplay:YES];
}

- (void)setStatusTitle:(NSString *)title {
    NSString *text = title.length > 0 ? title : @"∞";
    if (self.lastTitle != nil && [self.lastTitle isEqualToString:text]) {
        return;
    }
    self.lastTitle = text;
    NSDictionary *attrs = @{
        NSFontAttributeName : WFNumberFont(12.5, NSFontWeightSemibold),
        NSForegroundColorAttributeName : [NSColor labelColor],
    };
    self.statusItem.button.attributedTitle = [[NSAttributedString alloc] initWithString:text attributes:attrs];
}

- (void)updateThemeChrome {
    BOOL dark = [self.content darkMode];
    self.dark = dark;
    self.glass.layer.borderColor = [WFCardBorder(dark) CGColor];
    self.notch.layer.borderColor = [WFCardBorder(dark) CGColor];
    self.shadowWrap.layer.shadowOpacity = dark ? 0.32 : 0.14;
    [self.panelBase setNeedsDisplay:YES];
    [self.notchBase setNeedsDisplay:YES];
}

- (void)layoutContent {
    CGFloat h = self.content.computedHeight;
    self.shadowWrap.frame = NSMakeRect(WFMargin, WFMargin, WFWidth, h);
    self.glass.frame = NSMakeRect(0, 0, WFWidth, h);
    self.panelBase.frame = NSMakeRect(0, 0, WFWidth, h);
    self.content.frame = NSMakeRect(0, 0, WFWidth, h);
    self.notch.frame = NSMakeRect(WFMargin + WFWidth - 36.0 - 7.0, WFMargin + h - 7.0, 14.0, 14.0);
    self.notch.frameCenterRotation = 45.0;

    CGPathRef path = CGPathCreateWithRoundedRect(CGRectMake(0, 0, WFWidth, h), WFRadius, WFRadius, NULL);
    self.shadowWrap.layer.shadowPath = path;
    CGPathRelease(path);
}

- (NSRect)statusButtonScreenRect {
    NSStatusBarButton *button = self.statusItem.button;
    if (button == nil || button.window == nil) {
        return NSZeroRect;
    }
    NSRect inWindow = [button convertRect:button.bounds toView:nil];
    return [button.window convertRectToScreen:inWindow];
}

- (NSScreen *)screenForStatusButtonRect:(NSRect)rect {
    NSStatusBarButton *button = self.statusItem.button;
    if (button.window.screen != nil) {
        return button.window.screen;
    }
    NSPoint mid = NSMakePoint(NSMidX(rect), NSMidY(rect));
    for (NSScreen *screen in [NSScreen screens]) {
        if (NSPointInRect(mid, screen.frame)) {
            return screen;
        }
    }
    return [NSScreen mainScreen];
}

- (CGFloat)standardMenuBarHeight {
    if (@available(macOS 27.0, *)) {
        return 30.0;
    }
    return 24.0;
}

- (WFScreenMetrics)screenMetricsForScreen:(NSScreen *)screen {
    WFScreenMetrics metrics;
    memset(&metrics, 0, sizeof(metrics));
    NSRect frame = screen.frame;
    NSRect visible = screen.visibleFrame;
    metrics.frameX = frame.origin.x;
    metrics.frameY = frame.origin.y;
    metrics.frameWidth = frame.size.width;
    metrics.frameHeight = frame.size.height;
    metrics.visibleX = visible.origin.x;
    metrics.visibleY = visible.origin.y;
    metrics.visibleWidth = visible.size.width;
    metrics.visibleHeight = visible.size.height;
    if (@available(macOS 12.0, *)) {
        metrics.safeAreaTop = screen.safeAreaInsets.top;
        NSRect left = screen.auxiliaryTopLeftArea;
        NSRect right = screen.auxiliaryTopRightArea;
        metrics.auxiliaryTopHeight = MAX(left.size.height, right.size.height);
    }
    NSNumber *number = screen.deviceDescription[@"NSScreenNumber"];
    if (number != nil) {
        metrics.lastMenuBarHeight = [self.menuBarHeights[number] doubleValue];
    }
    metrics.standardMenuBarHeight = [self standardMenuBarHeight];
    return metrics;
}

- (WFStatusRect)statusButtonHitRect {
    WFStatusRect empty = { 0, 0, 0, 0 };
    NSRect rect = [self statusButtonScreenRect];
    if (NSIsEmptyRect(rect)) {
        return empty;
    }
    NSScreen *screen = [self screenForStatusButtonRect:rect];
    if (screen == nil) {
        return empty;
    }
    WFScreenMetrics metrics = [self screenMetricsForScreen:screen];
    double reserved = wf_reserved_menu_bar_height(metrics);
    if (reserved > 1.5) {
        NSNumber *number = screen.deviceDescription[@"NSScreenNumber"];
        if (number != nil) {
            self.menuBarHeights[number] = @(reserved);
        }
    }
    WFStatusRect button = { rect.origin.x, rect.origin.y, rect.size.width, rect.size.height };
    return wf_status_hit_rect(button, metrics);
}

- (BOOL)monitorPressAtScreenPointShouldHide:(NSPoint)screenPoint leftButton:(BOOL)leftButton {
    WFStatusRect hitRect = [self statusButtonHitRect];
    WFStatusPoint press = { screenPoint.x, screenPoint.y };
    WFMonitorPress decision = wf_monitor_press_decision(leftButton ? 1 : 0, press, hitRect,
                                                        self.panel.isVisible ? 1 : 0);
    return decision == WF_MONITOR_PRESS_HIDE;
}

- (void)positionPanel {
    NSStatusBarButton *button = self.statusItem.button;
    if (button == nil || button.window == nil) {
        return;
    }
    NSRect btnScreen = [self statusButtonScreenRect];
    NSScreen *screen = button.window.screen ?: [NSScreen mainScreen];
    if (screen == nil) {
        return;
    }
    NSRect vf = screen.visibleFrame;
    CGFloat contentH = self.content.computedHeight;
    CGFloat width = WFWidth + 2 * WFMargin;
    CGFloat height = contentH + 2 * WFMargin;
    CGFloat bodyX = NSMidX(btnScreen) - (WFWidth - 36.0);
    bodyX = fmax(vf.origin.x + 8.0, fmin(bodyX, vf.origin.x + vf.size.width - WFWidth - 8.0));
    CGFloat bodyTop = NSMinY(btnScreen) - 8.0;
    NSRect frame = NSMakeRect(round(bodyX - WFMargin), round(bodyTop - contentH - WFMargin), width, height);
    [self.panel setFrame:frame display:YES];
}

- (void)onStatusItem:(id)sender {
    (void)sender;
    WFStatusAction action = wf_status_action_decision(self.panel.isVisible ? 1 : 0);
    if (action == WF_STATUS_ACTION_HIDE) {
        [self hidePanel];
        return;
    }
    // While the popover is hidden, model updates only touch the status-bar title;
    // build the content now from the latest stored model.
    if (self.model != nil) {
        [self.content setModelDictionary:self.model];
    }
    [self layoutContent];
    [self updateThemeChrome];
    [self positionPanel];
    [NSApp activateIgnoringOtherApps:YES];
    [self.panel makeKeyAndOrderFront:nil];
}

- (void)hidePanel {
    if (self.panel.isVisible) {
        [self.panel orderOut:nil];
    }
    self.content.hoverControl = nil;
    self.content.pressedControl = nil;
    [self.content setNeedsDisplay:YES];
}

- (void)applyModel:(NSDictionary *)model {
    if (![model isKindOfClass:[NSDictionary class]]) {
        return;
    }
    self.model = model;
    NSString *title = WFStr(model[@"menu_title"]);
    [self setStatusTitle:title.length > 0 ? title : @"∞"];
    if (self.panel.isVisible) {
        [self.content setModelDictionary:model];
        [self layoutContent];
        [self updateThemeChrome];
        [self positionPanel];
    }
}

- (void)contentView:(WFContentView *)view didClickControl:(NSString *)control {
    (void)view;
    uint32_t bit = 0;
    if ([control isEqualToString:@"scan"]) {
        bit = WF_CLICK_SCAN;
    } else if ([control isEqualToString:@"reconnect"]) {
        bit = WF_CLICK_RECONNECT;
    } else if ([control isEqualToString:@"auto"]) {
        bit = WF_CLICK_AUTO;
    } else if ([control isEqualToString:@"login"]) {
        bit = WF_CLICK_LOGIN;
    } else if ([control isEqualToString:@"logs"]) {
        bit = WF_CLICK_LOGS;
    } else if ([control isEqualToString:@"quit"]) {
        bit = WF_CLICK_QUIT;
    } else if ([control isEqualToString:@"location"]) {
        bit = WF_CLICK_LOCATION_SETTINGS;
    }
    if (bit != 0) {
        self.clicks |= bit;
    }
    if ([control isEqualToString:@"logs"] || [control isEqualToString:@"location"] || [control isEqualToString:@"quit"]) {
        [self hidePanel];
    }
}

- (void)contentViewDidChangeTheme:(WFContentView *)view {
    (void)view;
    [self updateThemeChrome];
}

@end

static WFUIController *g_ui = nil;

void wf_ui_init(void) {
    @autoreleasepool {
        if (g_ui == nil) {
            g_ui = [[WFUIController alloc] init];
        }
    }
}

void wf_ui_pump(double seconds) {
    @autoreleasepool {
        if (seconds <= 0.0) {
            return;
        }
        NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:seconds];
        while (true) {
            // Deliver events through NSApplication: the status item button sends its
            // click action here, and while waiting the run loop services timers and
            // CoreLocation callbacks.
            NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                untilDate:limit
                                                   inMode:NSDefaultRunLoopMode
                                                  dequeue:YES];
            if (event == nil) {
                break;
            }
            [NSApp sendEvent:event];
            // Return promptly after clicks and key presses so Blood can process
            // recorded controls and visibility changes without waiting for the timeout.
            NSEventType type = event.type;
            if (type == NSEventTypeLeftMouseDown || type == NSEventTypeLeftMouseUp ||
                type == NSEventTypeRightMouseDown || type == NSEventTypeRightMouseUp ||
                type == NSEventTypeOtherMouseDown || type == NSEventTypeOtherMouseUp ||
                type == NSEventTypeKeyDown) {
                break;
            }
            if ([limit timeIntervalSinceNow] <= 0.0) {
                NSEvent *extra = nil;
                while ((extra = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                   untilDate:[NSDate distantPast]
                                                      inMode:NSDefaultRunLoopMode
                                                     dequeue:YES]) != nil) {
                    [NSApp sendEvent:extra];
                }
                break;
            }
        }
    }
}

void wf_ui_update(const uint8_t *json, uint64_t len) {
    @autoreleasepool {
        if (g_ui == nil || json == NULL || len == 0) {
            return;
        }
        NSData *data = [NSData dataWithBytes:json length:(NSUInteger)len];
        NSError *error = nil;
        id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:&error];
        if ([obj isKindOfClass:[NSDictionary class]]) {
            [g_ui applyModel:(NSDictionary *)obj];
        }
    }
}

uint32_t wf_ui_take_clicks(void) {
    if (g_ui == nil) {
        return 0u;
    }
    uint32_t clicks = g_ui.clicks;
    g_ui.clicks = 0u;
    return clicks;
}

int32_t wf_ui_is_open(void) {
    return (g_ui != nil && g_ui.panel.isVisible) ? 1 : 0;
}

#ifdef WF_UI_DEBUG_SNAPSHOT
// Open and close the real popover once (used by the development smoke test).
int wf_ui_debug_open(const char *json) {
    @autoreleasepool {
        NSData *data = [NSData dataWithBytes:json length:strlen(json)];
        id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        if (![obj isKindOfClass:[NSDictionary class]]) {
            return 2;
        }
        wf_ui_init();
        [g_ui applyModel:(NSDictionary *)obj];
        [g_ui onStatusItem:nil];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.4]];
        BOOL visible = g_ui.panel.isVisible;
        [g_ui hidePanel];
        return visible ? 0 : 1;
    }
}

// Offscreen render used only by the development preview tool.
int wf_ui_debug_snapshot(const char *json, const char *path, int dark) {
    @autoreleasepool {
        NSData *data = [NSData dataWithBytes:json length:strlen(json)];
        id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
        if (![obj isKindOfClass:[NSDictionary class]]) {
            return 1;
        }
        WFContentView *content = [[WFContentView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, 10)];
        NSAppearance *appearance = [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
        content.appearance = appearance;
        [content setModelDictionary:(NSDictionary *)obj];
        CGFloat h = content.computedHeight;
        NSView *container = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, h)];
        container.wantsLayer = YES;
        container.layer.backgroundColor = (dark ? WFColor(16, 28, 30, 1) : WFColor(235, 244, 242, 1)).CGColor;
        WFBaseView *base = [[WFBaseView alloc] initWithFrame:NSMakeRect(0, 0, WFWidth, h)];
        base.appearance = appearance;
        [container addSubview:base];
        content.frame = NSMakeRect(0, 0, WFWidth, h);
        [container addSubview:content];
        [container layoutSubtreeIfNeeded];
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:NULL
                          pixelsWide:(NSInteger)(WFWidth * 2.0)
                          pixelsHigh:(NSInteger)(h * 2.0)
                       bitsPerSample:8
                     samplesPerPixel:4
                            hasAlpha:YES
                            isPlanar:NO
                      colorSpaceName:NSCalibratedRGBColorSpace
                         bytesPerRow:0
                        bitsPerPixel:0];
        rep.size = NSMakeSize(WFWidth, h);
        [container cacheDisplayInRect:container.bounds toBitmapImageRep:rep];
        NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        return [png writeToFile:[NSString stringWithUTF8String:path] atomically:YES] ? 0 : 2;
    }
}
#endif
