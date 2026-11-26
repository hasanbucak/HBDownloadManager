#include "AutoStart.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace AutoStart {

namespace {

QString xmlEscape(const QString &s) {
    QString out = s;
    out.replace(QLatin1String("&"), QLatin1String("&amp;"));
    out.replace(QLatin1String("<"), QLatin1String("&lt;"));
    out.replace(QLatin1String(">"), QLatin1String("&gt;"));
    out.replace(QLatin1String("\""), QLatin1String("&quot;"));
    out.replace(QLatin1String("'"), QLatin1String("&apos;"));
    return out;
}

QString desktopExecEscape(const QString &path) {
    QString out = path;
    out.replace(QLatin1String("\\"), QLatin1String("\\\\"));
    out.replace(QLatin1String("\""), QLatin1String("\\\""));
    out.replace(QLatin1String("$"), QLatin1String("\\$"));
    out.replace(QLatin1String("`"), QLatin1String("\\`"));
    return QStringLiteral("\"%1\" --background").arg(out);
}

} // namespace

QString autoStartFilePath(const QString &homeOverride) {
#ifdef Q_OS_MACOS
    const QString home = homeOverride.isEmpty() ? QDir::homePath() : homeOverride;
    return QDir(home).filePath(QStringLiteral("Library/LaunchAgents/com.hasanbucak.hbdownloadmanager.plist"));
#else
    if (!homeOverride.isEmpty()) {
        return QDir(homeOverride).filePath(QStringLiteral(".config/autostart/hb-download-manager.desktop"));
    }
    QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (cfg.isEmpty()) {
        cfg = QDir(QDir::homePath()).filePath(QStringLiteral(".config"));
    }
    return QDir(cfg).filePath(QStringLiteral("autostart/hb-download-manager.desktop"));
#endif
}

bool isEnabled(const QString &homeOverride) {
    return QFileInfo::exists(autoStartFilePath(homeOverride));
}

bool setEnabled(bool enabled, const QString &executablePath, const QString &homeOverride) {
    const QString filePath = autoStartFilePath(homeOverride);
    if (!enabled) {
        if (!QFileInfo::exists(filePath)) {
            return true;
        }
        return QFile::remove(filePath);
    }

    const QString cleanExe = executablePath.trimmed();
    if (cleanExe.isEmpty()) {
        return false;
    }

    const QString parentDir = QFileInfo(filePath).absolutePath();
    if (!QDir().mkpath(parentDir)) {
        return false;
    }

    QByteArray content;
#ifdef Q_OS_MACOS
    const QString plist = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>Label</key>\n"
        "    <string>com.hasanbucak.hbdownloadmanager</string>\n"
        "    <key>ProgramArguments</key>\n"
        "    <array>\n"
        "        <string>%1</string>\n"
        "        <string>--background</string>\n"
        "    </array>\n"
        "    <key>RunAtLoad</key>\n"
        "    <true/>\n"
        "    <key>KeepAlive</key>\n"
        "    <dict>\n"
        "        <key>SuccessfulExit</key>\n"
        "        <false/>\n"
        "    </dict>\n"
        "    <key>LimitLoadToSessionType</key>\n"
        "    <string>Aqua</string>\n"
        "    <key>ProcessType</key>\n"
        "    <string>Interactive</string>\n"
        "</dict>\n"
        "</plist>\n").arg(xmlEscape(cleanExe));
    content = plist.toUtf8();
#else
    Q_UNUSED(xmlEscape);
    const QString desktop = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=HB Download Manager\n"
        "Comment=Multi-connection download manager\n"
        "Exec=%1\n"
        "Icon=hb-download-manager\n"
        "Terminal=false\n"
        "Categories=Network;FileTransfer;\n"
        "X-GNOME-Autostart-enabled=true\n").arg(desktopExecEscape(cleanExe));
    content = desktop.toUtf8();
#endif
#ifdef Q_OS_MACOS
    Q_UNUSED(desktopExecEscape);
#endif

    QSaveFile save(filePath);
    if (!save.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (save.write(content) != content.size()) {
        return false;
    }
    if (!save.commit()) {
        return false;
    }
    QFile::setPermissions(filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                        | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    return true;
}

} // namespace AutoStart
