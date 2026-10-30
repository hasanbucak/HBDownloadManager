#pragma once

#include <QString>

namespace AutoStart {

// Platform login-item file path:
//   macOS: ~/Library/LaunchAgents/com.hasanbucak.hbdownloadmanager.plist
//   Linux: $XDG_CONFIG_HOME/autostart/hb-download-manager.desktop
QString autoStartFilePath(const QString &homeOverride = QString());

bool isEnabled(const QString &homeOverride = QString());

// Creates or removes the login-item entry so the app starts silently with --background
bool setEnabled(bool enabled, const QString &executablePath, const QString &homeOverride = QString());

} // namespace AutoStart
