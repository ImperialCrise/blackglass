#include "macfunctionkeys.h"

#include "SDL_compat.h"

#include <initializer_list>

#import <Cocoa/Cocoa.h>

// What the F4 key sends depending on the Mac: Spotlight or Launchpad
static bool isF4(unsigned short keyCode)
{
    return keyCode == 129 || keyCode == 131 || keyCode == 177;
}

MacFunctionKeys::MacFunctionKeys()
{ @autoreleasepool {
    m_Monitor = [[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent*(NSEvent* event) {
        if (!isF4(event.keyCode) || !(event.modifierFlags & NSEventModifierFlagCommand)) {
            return event;
        }
        if (!event.isARepeat) {
            // Pressed and released at once: macOS may keep the release for itself
            for (const Uint32 type : {SDL_KEYDOWN, SDL_KEYUP}) {
                SDL_Event key = {};
                key.type = type;
                key.key.timestamp = SDL_GetTicks();
                key.key.windowID = SDL_GetWindowID(SDL_GetKeyboardFocus());
                key.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
                key.key.keysym.scancode = SDL_SCANCODE_F4;
                key.key.keysym.sym = SDLK_F4;
                key.key.keysym.mod = SDL_GetModState() | KMOD_LGUI;
                SDL_PushEvent(&key);
            }
        }
        return nil;
    }] retain];
}}

MacFunctionKeys::~MacFunctionKeys()
{ @autoreleasepool {
    [NSEvent removeMonitor:(id)m_Monitor];
    [(id)m_Monitor release];
}}

void MacFunctionKeys::pressSpotlightKey(int keyCode, bool likeKeyboard)
{ @autoreleasepool {
    if (likeKeyboard) {
        CGEventRef event = CGEventCreateKeyboardEvent(nullptr, (CGKeyCode)keyCode, true);
        CGEventSetFlags(event, kCGEventFlagMaskCommand);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
        return;
    }
    [NSApp postEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
                                     timestamp:0 windowNumber:NSApp.keyWindow.windowNumber context:nil characters:@"" charactersIgnoringModifiers:@""
                                     isARepeat:NO keyCode:(unsigned short)keyCode]
             atStart:NO];
}}
