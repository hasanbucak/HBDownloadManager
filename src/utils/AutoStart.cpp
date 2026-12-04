#include "AutoStart.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace AutoStart {

namespace {

#ifdef Q_OS_WIN
const char kWinRunRegPath[] = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const char kWinRunValueName[] = "HBDownloadManager";

QString windowsRunCommand(const QString &exePath) {
    QString native = QDir::toNativeSeparators(exePath.trimmed());
    native.replace(QLatin1Char('"'), QString());
    return QStringLiteral("\"%1\" --background").arg(native);
}
#endif

#ifdef Q_OS_MACOS
QString xmlEscape(const QString &s) {
    QString out = s;
    out.replace(QLatin1String("&"), QLatin1String("&amp;"));
    out.replace(QLatin1String("<"), QLatin1String("&lt;"));
    out.replace(QLatin1String(">"), QLatin1String("&gt;"));
    out.replace(QLatin1String("\""), QLatin1String("&quot;"));
    out.replace(QLatin1String("'"), QLatin1String("&apos;"));
    return out;
}
#endif

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
QString desktopExecEscape(const QString &path) {
    QString out = path;
    out.replace(QLatin1String("\\"), QLatin1String("\\\\"));
    out.replace(QLatin1String("\""), QLatin1String("\\\""));
    out.replace(QLatin1String("$"), QLatin1String("\\$"));
    out.replace(QLatin1String("`"), QLatin1String("\\`"));
    return QStringLiteral("\"%1\" --background").arg(out);
}
#endif

} // namespace

QString autoStartFilePath(const QString &homeOverride) {
#ifdef Q_OS_WIN
    const QString home = homeOverride.isEmpty() ? QDir::homePath() : homeOverride;
    return QDir(home).filePath(QStringLiteral("AppData/Roaming/Microsoft/Windows/Start Menu/Programs/Startup/HBDownloadManager.cmd"));
#elif defined(Q_OS_MACOS)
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
#ifdef Q_OS_WIN
    if (homeOverride.isEmpty()) {
        QSettings reg(QString::fromLatin1(kWinRunRegPath), QSettings::NativeFormat);
        return !reg.value(QString::fromLatin1(kWinRunValueName)).toString().trimmed().isEmpty();
    }
#endif
    return QFileInfo::exists(autoStartFilePath(homeOverride));
}

bool setEnabled(bool enabled, const QString &executablePath, const QString &homeOverride) {
#ifdef Q_OS_WIN
    if (homeOverride.isEmpty()) {
        QSettings reg(QString::fromLatin1(kWinRunRegPath), QSettings::NativeFormat);
        if (!enabled) {
            reg.remove(QString::fromLatin1(kWinRunValueName));
            reg.sync();
            return reg.status() == QSettings::NoError;
        }
        const QString cleanExe = executablePath.trimmed();
        if (cleanExe.isEmpty()) {
            return false;
        }
        reg.setValue(QString::fromLatin1(kWinRunValueName), windowsRunCommand(cleanExe));
        reg.sync();
        return reg.status() == QSettings::NoError;
    }
#endif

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
#ifdef Q_OS_WIN
    const QString cmdScript = QStringLiteral("@echo off\r\nstart \"\" %1\r\n").arg(windowsRunCommand(cleanExe));
    content = cmdScript.toUtf8();
#elif defined(Q_OS_MACOS)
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
