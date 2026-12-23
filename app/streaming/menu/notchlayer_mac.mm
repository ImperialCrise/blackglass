#include "notchlayer.h"

#include "SDL_compat.h"
#include <SDL_syswm.h>

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

@interface BlackglassNotchView : NSView
@end

// Missing from the macOS headers. SDL sets it the same way.
@interface NSWindow (CursorZone)
@property (nonatomic) NSRect mouseConfinementRect;
@end

@implementation BlackglassNotchView

// Clicks pass through: SDL receives them and NotchController sorts them
- (NSView *)hitTest:(NSPoint)point {
    (void)point;
    return nil;
}

@end

static NSWindow* nativeWindow(SDL_Window* window)
{
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    return SDL_GetWindowWMInfo(window, &info) ? info.info.cocoa.window : nil;
}

NotchLayer::NotchLayer(SDL_Window* window)
    : m_Window(window),
      m_View(nullptr)
{
}

NotchLayer::~NotchLayer()
{ @autoreleasepool {
    if (m_View != nullptr) {
        [(NSView*)m_View removeFromSuperview];
        [(NSView*)m_View release];
    }
}}

bool NotchLayer::isSupported()
{
    return true;
}

bool NotchLayer::prefersReducedMotion()
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
}

bool NotchLayer::isLowPowerMode()
{
    if (@available(macOS 12.0, *)) {
        return [[NSProcessInfo processInfo] isLowPowerModeEnabled];
    }
    return false;
}

QString NotchLayer::cursorZone(SDL_Window* sdlWindow, bool* limited)
{ @autoreleasepool {
    NSWindow* window = nativeWindow(sdlWindow);
    auto text = [](NSRect r) { return QString::fromNSString(NSStringFromRect(r)); };
    const NSRect zone = window.mouseConfinementRect;
    *limited = !NSIsEmptyRect(zone);
    return QString("cursor %1, layout %2, content %3, window %4, screen %5")
        .arg(text(zone), text(window.contentLayoutRect), text(window.contentView.bounds), text(window.frame), text(window.screen.frame));
}}

double NotchLayer::scale() const
{
    NSWindow* window = nativeWindow(m_Window);
    return window != nil ? window.backingScaleFactor : 2;
}

double NotchLayer::topInset() const
{
    if (@available(macOS 12.0, *)) {
        NSWindow* window = nativeWindow(m_Window);
        NSScreen* screen = window.screen;
        if (screen != nil && NSMaxY(window.frame) >= NSMaxY(screen.frame) - 1) {
            return screen.safeAreaInsets.top;
        }
    }
    return 0;
}

double NotchLayer::notchWidth() const
{
    if (@available(macOS 12.0, *)) {
        NSScreen* screen = nativeWindow(m_Window).screen;
        if (screen != nil && !NSIsEmptyRect(screen.auxiliaryTopLeftArea) && !NSIsEmptyRect(screen.auxiliaryTopRightArea)) {
            return NSMinX(screen.auxiliaryTopRightArea) - NSMaxX(screen.auxiliaryTopLeftArea);
        }
    }
    return 184;
}

void NotchLayer::present(const QImage& image, const QRectF& rect)
{ @autoreleasepool {
    NSView* content = nativeWindow(m_Window).contentView;
    CGImageRef picture = content != nil ? image.toCGImage() : nullptr;
    if (picture == nullptr) {
        return;
    }

    [CATransaction begin];
    [CATransaction setDisableActions:YES];

    if (m_View == nullptr) {
        NSView* created = [[BlackglassNotchView alloc] initWithFrame:NSZeroRect];
        created.wantsLayer = YES;
        created.layer.contentsGravity = kCAGravityResize;
        m_View = created;
    }

    // The video engine may recreate its view: move back in front if needed
    NSView* view = (NSView*)m_View;
    if (view.superview != content || content.subviews.lastObject != view) {
        [content addSubview:view positioned:NSWindowAbove relativeTo:nil];
    }

    CGFloat y = content.isFlipped ? rect.y() : content.bounds.size.height - rect.y() - rect.height();
    view.frame = NSMakeRect(rect.x(), y, rect.width(), rect.height());
    view.layer.contents = (id)picture;
    view.hidden = NO;

    [CATransaction commit];
    [CATransaction flush];
    CGImageRelease(picture);
}}

void NotchLayer::showSparks(const QPolygonF& line, const QColor& color)
{ @autoreleasepool {
    // One at a time: it crosses, then the line rests a moment
    static const double CROSSING = 1.25, PERIOD = 1.8;
    // Pieces of the line itself, laid on top of each other from the faint tail to the white head: they bend with it
    static const int PIECES = 7;
    static const double TAIL = 16, HEAD = 2.5;
    CALayer* sparks = (CALayer*)m_Sparks;
    if (m_View == nullptr || (line.isEmpty() && sparks == nil)) {
        return;
    }

    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    if (sparks == nil) {
        sparks = [CALayer layer];
        sparks.opacity = 0; // out of sight between two crossings
        for (int i = 0; i < PIECES; i++) {
            CAShapeLayer* piece = [CAShapeLayer layer];
            piece.fillColor = nil;
            piece.lineWidth = 2.4;
            piece.lineCap = kCALineCapRound;
            piece.lineJoin = kCALineJoinRound;
            piece.contentsScale = scale();
            [sparks addSublayer:piece];
        }
        [((NSView*)m_View).layer addSublayer:sparks];
        m_Sparks = sparks; // held by the view's layer
    }
    double length = 0;
    for (int i = 1; i < line.size(); i++) {
        length += QLineF(line[i - 1], line[i]).length();
    }
    sparks.hidden = length <= TAIL;
    if (length > TAIL) {
        const double height = ((NSView*)m_View).bounds.size.height;
        CGMutablePathRef path = CGPathCreateMutable();
        for (int i = 0; i < line.size(); i++) {
            const CGPoint point = CGPointMake(line[i].x(), height - line[i].y());
            i == 0 ? CGPathMoveToPoint(path, nullptr, point.x, point.y) : CGPathAddLineToPoint(path, nullptr, point.x, point.y);
        }
        const QColor bright = color.lighter(150);
        NSColor* tone = [NSColor colorWithSRGBRed:bright.redF() green:bright.greenF() blue:bright.blueF() alpha:0.3];

        // Same start on each new measurement: the light keeps going without jumping back
        for (int i = 0; i < PIECES; i++) {
            CAShapeLayer* piece = (CAShapeLayer*)sparks.sublayers[i];
            const double size = (HEAD + (TAIL - HEAD) * (PIECES - 1 - i) / (PIECES - 1)) / length;
            piece.path = path;
            piece.strokeColor = i == PIECES - 1 ? NSColor.whiteColor.CGColor : tone.CGColor;
            CAKeyframeAnimation* front = [CAKeyframeAnimation animationWithKeyPath:@"strokeEnd"];
            front.values = @[@0, @1];
            CAKeyframeAnimation* back = [CAKeyframeAnimation animationWithKeyPath:@"strokeStart"];
            back.values = @[@0, @0, @(1 - size)];
            back.keyTimes = @[@0, @(size), @1];
            front.duration = back.duration = CROSSING;
            CAAnimationGroup* run = [CAAnimationGroup animation];
            run.animations = @[front, back];
            run.duration = PERIOD;
            run.repeatCount = HUGE_VALF;
            run.beginTime = 1;
            [piece addAnimation:run forKey:@"run"];
        }
        CGPathRelease(path);

        CAKeyframeAnimation* glow = [CAKeyframeAnimation animationWithKeyPath:@"opacity"];
        glow.values = @[@0, @1, @1, @0, @0];
        glow.keyTimes = @[@0, @(0.2 * CROSSING / PERIOD), @(0.85 * CROSSING / PERIOD), @(CROSSING / PERIOD), @1];
        glow.duration = PERIOD;
        glow.repeatCount = HUGE_VALF;
        glow.beginTime = 1;
        [sparks addAnimation:glow forKey:@"glow"];
    }
    [CATransaction commit];
    [CATransaction flush];
}}

void NotchLayer::movePicture(double points)
{ @autoreleasepool {
    NSView* content = nativeWindow(m_Window).contentView;
    const CGFloat y = content.isFlipped ? points : -points;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (NSView* view in content.subviews) {
        // The video engine's view. It keeps its size, so the picture stays sharp and nothing is rebuilt.
        if (view != (NSView*)m_View && view.frame.origin.y != y) {
            [view setFrameOrigin:NSMakePoint(view.frame.origin.x, y)];
        }
    }
    [CATransaction commit];
    [CATransaction flush];
}}

void NotchLayer::hide()
{ @autoreleasepool {
    if (m_View != nullptr) {
        ((NSView*)m_View).hidden = YES;
        ((NSView*)m_View).layer.contents = nil;
        [CATransaction flush];
    }
}}
