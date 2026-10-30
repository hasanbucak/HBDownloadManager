#include "MacPlatform.h"

#ifdef Q_OS_MACOS
#include <QGuiApplication>
#import <AppKit/AppKit.h>

namespace MacPlatform {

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

} // namespace MacPlatform
#endif
