#include "MacPlatform.h"

#ifdef Q_OS_MACOS
#include <QGuiApplication>
#import <AppKit/AppKit.h>

@interface HBDMReopenHandler : NSObject
@property (nonatomic, copy) void (^reopenBlock)(void);
- (void)handleReopenEvent:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)replyEvent;
@end

@implementation HBDMReopenHandler
- (void)handleReopenEvent:(NSAppleEventDescriptor *)event withReplyEvent:(NSAppleEventDescriptor *)replyEvent {
    (void)event;
    (void)replyEvent;
    if (self.reopenBlock) {
        self.reopenBlock();
    }
}
@end

namespace MacPlatform {

static HBDMReopenHandler *s_reopenHandler = nil;

static bool isHeadlessPlatform() {
    const QString p = QGuiApplication::platformName();
    return p == QLatin1String("offscreen") || p == QLatin1String("minimal");
}

void setDockIconVisible(bool visible) {
    if (isHeadlessPlatform() || NSApp == nil) {
        return;
    }
    const NSApplicationActivationPolicy target = visible
        ? NSApplicationActivationPolicyRegular
        : NSApplicationActivationPolicyAccessory;
    if ([NSApp activationPolicy] != target) {
        [NSApp setActivationPolicy:target];
    }
}

bool isDockIconVisible() {
    if (isHeadlessPlatform() || NSApp == nil) {
        return true;
    }
    return [NSApp activationPolicy] == NSApplicationActivationPolicyRegular;
}

void activateApplication() {
    if (isHeadlessPlatform() || NSApp == nil) {
        return;
    }
    if (@available(macOS 14.0, *)) {
        [NSApp activate];
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
    }
}

void installReopenHandler(const std::function<void()> &onReopen) {
    if (isHeadlessPlatform()) {
        return;
    }
    if (s_reopenHandler == nil) {
        s_reopenHandler = [[HBDMReopenHandler alloc] init];
    }
    std::function<void()> copy = onReopen;
    s_reopenHandler.reopenBlock = ^{
        if (copy) {
            copy();
        }
    };
    [[NSAppleEventManager sharedAppleEventManager]
        setEventHandler:s_reopenHandler
            andSelector:@selector(handleReopenEvent:withReplyEvent:)
          forEventClass:kCoreEventClass
             andEventID:kAEReopenApplication];
}

} // namespace MacPlatform
#endif
