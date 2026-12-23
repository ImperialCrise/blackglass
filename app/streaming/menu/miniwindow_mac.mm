#include "miniwindow.h"

#include <SDL_syswm.h>

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

// Round corners, a shadow, and on every space of the Mac, even beside a full screen app
void MiniWindow::dress(SDL_Window* sdlWindow, bool mini)
{ @autoreleasepool {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(sdlWindow, &info)) {
        return;
    }
    NSWindow* window = info.info.cocoa.window;
    const NSWindowCollectionBehavior everywhere = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    if (mini) {
        window.collectionBehavior = (window.collectionBehavior & ~NSWindowCollectionBehaviorFullScreenPrimary) | everywhere;
    }
    else {
        window.collectionBehavior = (window.collectionBehavior & ~everywhere) | NSWindowCollectionBehaviorFullScreenPrimary;
    }
    window.opaque = !mini;
    window.backgroundColor = mini ? NSColor.clearColor : NSColor.blackColor;
    window.hasShadow = YES;
    NSView* content = window.contentView;
    content.wantsLayer = YES;
    content.layer.cornerRadius = mini ? 14 : 0;
    content.layer.cornerCurve = kCACornerCurveContinuous;
    content.layer.masksToBounds = mini;
    [window invalidateShadow];
}}
