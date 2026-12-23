#include "trackpadgestures.h"

#include "SDL_compat.h"
#include <SDL_syswm.h>

#import <Cocoa/Cocoa.h>

struct TrackpadGestures::Private
{
    Events events;
    SwipeReader swipes;
    PinchReader pinch;
    id monitor = nil;
    NSView* view = nil;
    NSTouchTypeMask touchesBefore = 0;
};

TrackpadGestures::TrackpadGestures(SDL_Window* window, const Events& events)
    : d(new Private)
{ @autoreleasepool {
    d->events = events;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    d->view = SDL_GetWindowWMInfo(window, &info) ? [info.info.cocoa.window.contentView retain] : nil;
    d->touchesBefore = d->view.allowedTouchTypes;
    // Without it, macOS does not say where the fingers are
    d->view.allowedTouchTypes = d->touchesBefore | NSTouchTypeMaskIndirect;

    d->monitor = [[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskGesture | NSEventMaskMagnify handler:^NSEvent*(NSEvent* event) {
        if (!d->events.wanted()) {
            d->swipes.touched({});
            return event;
        }
        if (event.type == NSEventTypeMagnify) {
            if (const int steps = d->pinch.pinched(event.magnification)) {
                d->events.zoom(steps);
            }
            if (event.phase == NSEventPhaseEnded || event.phase == NSEventPhaseCancelled) {
                d->pinch.ended();
            }
            return event;
        }
        QHash<quintptr, QPointF> fingers;
        for (NSTouch* touch in [event touchesMatchingPhase:NSTouchPhaseTouching inView:nil]) {
            if (touch.type == NSTouchTypeIndirect && !touch.resting) {
                fingers.insert(quintptr([(id)touch.identity hash]), QPointF(touch.normalizedPosition.x, touch.normalizedPosition.y));
            }
        }
        const SwipeReader::Swipe swipe = d->swipes.touched(fingers);
        if (swipe != SwipeReader::Swipe::None) {
            d->events.swipe(swipe);
        }
        return event;
    }] retain];
}}

TrackpadGestures::~TrackpadGestures()
{ @autoreleasepool {
    [NSEvent removeMonitor:d->monitor];
    [d->monitor release];
    d->view.allowedTouchTypes = d->touchesBefore;
    [d->view release];
    delete d;
}}

bool TrackpadGestures::areTakenByMac()
{ @autoreleasepool {
    // Absent means never changed: macOS then uses three fingers
    for (NSString* key in @[@"TrackpadThreeFingerHorizSwipeGesture", @"TrackpadThreeFingerVertSwipeGesture"]) {
        CFStringRef domain = CFSTR("com.apple.AppleMultitouchTrackpad");
        CFPreferencesAppSynchronize(domain); // it may have just been changed in System Settings
        id value = [(id)CFPreferencesCopyAppValue((CFStringRef)key, domain) autorelease];
        if (![value respondsToSelector:@selector(integerValue)] || [value integerValue] != 0) {
            return true;
        }
    }
    return false;
}}
