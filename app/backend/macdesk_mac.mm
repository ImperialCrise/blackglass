#include "macdesk.h"

#include "streaming/input/trackpadgestures.h"

#include <QPointer>
#include <QtDebug>

#include <cstring>
#include <sys/time.h>
#include <utmpx.h>

#import <LocalAuthentication/LocalAuthentication.h>
#import <ServiceManagement/ServiceManagement.h>

static const time_t LOGIN_DELAY = 40; // in seconds

bool MacDesk::canAuthenticate() const
{ @autoreleasepool {
    LAContext* context = [[[LAContext alloc] init] autorelease];
    return [context canEvaluatePolicy:LAPolicyDeviceOwnerAuthentication error:nil];
}}

void MacDesk::authenticate(const QString& reason)
{ @autoreleasepool {
    LAContext* context = [[LAContext alloc] init];
    QPointer<MacDesk> self(this);
    [context evaluatePolicy:LAPolicyDeviceOwnerAuthentication localizedReason:reason.toNSString() reply:^(BOOL allowed, NSError*) {
        [context release];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self) {
                emit self->authenticated(allowed);
            }
        });
    }];
}}

bool MacDesk::openAtLogin() const
{ @autoreleasepool {
    return SMAppService.mainAppService.status == SMAppServiceStatusEnabled;
}}

void MacDesk::setOpenAtLogin(bool open)
{ @autoreleasepool {
    NSError* error = nil;
    SMAppService* service = SMAppService.mainAppService;
    if (!(open ? [service registerAndReturnError:&error] : [service unregisterAndReturnError:&error])) {
        qWarning() << "Open at login:" << QString::fromNSString(error.localizedDescription);
    }
    emit openAtLoginChanged(); // tells what macOS really did
}}

bool MacDesk::openedByLogin() const
{
    if (!openAtLogin()) {
        return false;
    }
    time_t login = 0;
    setutxent();
    while (const utmpx* entry = getutxent()) {
        if (entry->ut_type == USER_PROCESS && strcmp(entry->ut_line, "console") == 0) {
            login = entry->ut_tv.tv_sec;
        }
    }
    endutxent();
    return login != 0 && time(nullptr) - login < LOGIN_DELAY;
}

bool MacDesk::threeFingersTaken() const
{
    return TrackpadGestures::areTakenByMac();
}
