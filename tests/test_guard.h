#pragma once

// Shared safety net for every test: nothing may read or write the developer's real configuration
// (downloads.json, bridge-token, QSettings). Call TestGuard::enterSandbox() first thing in
// initTestCase(), BEFORE touching DownloadManager, LocalServer, BridgeToken or QSettings.
//
//   QString why;
//   QVERIFY2(TestGuard::enterSandbox(&why), qPrintable(why));

#include <QString>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QSettings>
#include <QByteArray>

#ifdef Q_OS_MACOS
#include <cstdlib>
#include <limits.h>
#include <string>
#include <unistd.h>
#endif

namespace TestGuard {

#ifdef Q_OS_MACOS
// On macOS, CoreFoundation caches the home directory inside QTEST_MAIN's QApplication startup
// (before initTestCase() runs), and NativeFormat QSettings uses CFPreferences which ignores
// QSettings::setPath(). Redirecting HOME and CFFIXED_USER_HOME before main() isolates both
// QStandardPaths and CFPreferences (.plist) into a temporary directory.
struct MacEarlySandbox {
    std::string m_realHome;
    std::string m_sandboxPath;
    std::string m_sandboxCanonical;

    MacEarlySandbox() {
        const char *origHome = ::getenv("HOME");
        if (origHome != NULL && origHome[0] != '\0') {
            char resolvedOrig[PATH_MAX];
            if (::realpath(origHome, resolvedOrig) != NULL) {
                m_realHome = resolvedOrig;
            } else {
                m_realHome = origHome;
            }
        }

        const char *tmpBase = ::getenv("TMPDIR");
        std::string tmpl = (tmpBase != NULL && tmpBase[0] != '\0') ? tmpBase : "/tmp";
        while (!tmpl.empty() && tmpl.back() == '/') {
            tmpl.pop_back();
        }
        tmpl += "/hbdm-test-XXXXXX";

        if (::mkdtemp(&tmpl[0]) != NULL) {
            m_sandboxPath = tmpl;
            char resolvedSandbox[PATH_MAX];
            if (::realpath(tmpl.c_str(), resolvedSandbox) != NULL) {
                m_sandboxCanonical = resolvedSandbox;
            } else {
                m_sandboxCanonical = tmpl;
            }
            ::setenv("HOME", m_sandboxPath.c_str(), 1);
            ::setenv("CFFIXED_USER_HOME", m_sandboxPath.c_str(), 1);
            // Force IniFormat in tests so QSettings never talks to macOS cfprefsd over XPC
            QSettings::setDefaultFormat(QSettings::IniFormat);
        }
    }

    ~MacEarlySandbox() {
        if (!m_sandboxCanonical.empty()) {
            QDir(QString::fromLocal8Bit(m_sandboxCanonical.c_str())).removeRecursively();
        }
    }
};

inline MacEarlySandbox s_macEarlySandbox;
#endif

inline QTemporaryDir &sandboxDir() {
    static QTemporaryDir dir;   // removed automatically at process exit
    return dir;
}

// The home directory the process was started with (captured before the sandbox replaces HOME)
inline QString &realHomeRef() {
    static QString home;
    return home;
}

inline bool enterSandbox(QString *why = NULL) {
    QString dummy;
    QString &msg = (why != NULL) ? *why : dummy;

#ifdef Q_OS_MACOS
    if (s_macEarlySandbox.m_sandboxCanonical.empty()) {
        msg = QStringLiteral("could not create the early macOS sandbox temp dir");
        return false;
    }
    if (realHomeRef().isEmpty()) {
        realHomeRef() = QString::fromLocal8Bit(s_macEarlySandbox.m_realHome.c_str());
    }
    const QString envHome = QString::fromLocal8Bit(s_macEarlySandbox.m_sandboxPath.c_str());
    const QString root = QString::fromLocal8Bit(s_macEarlySandbox.m_sandboxCanonical.c_str());
    QDir().mkpath(root + QStringLiteral("/Library/Preferences"));
#else
    if (!sandboxDir().isValid()) {
        msg = QStringLiteral("could not create the sandbox temp dir");
        return false;
    }
    if (realHomeRef().isEmpty()) {
        realHomeRef() = QDir::homePath();
    }
    const QString envHome = QDir(sandboxDir().path()).canonicalPath();
    const QString root = envHome;
#endif

    // 1. environment first: QStandardPaths and QSettings read it lazily
    qputenv("HOME", envHome.toLocal8Bit());
#ifdef Q_OS_MACOS
    qputenv("CFFIXED_USER_HOME", envHome.toLocal8Bit());
#endif
#ifdef Q_OS_WIN
    qputenv("USERPROFILE", QDir::toNativeSeparators(root).toLocal8Bit());
    qputenv("LOCALAPPDATA", QDir::toNativeSeparators(root + QStringLiteral("/appdata-local")).toLocal8Bit());
    qputenv("APPDATA", QDir::toNativeSeparators(root + QStringLiteral("/appdata-roaming")).toLocal8Bit());
    qputenv("HBDM_SANDBOX_CONFIG_DIR", (root + QStringLiteral("/xdg-config")).toUtf8());
    QDir().mkpath(root + QStringLiteral("/appdata-local"));
    QDir().mkpath(root + QStringLiteral("/appdata-roaming"));
#endif
    qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/xdg-config")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (root + QStringLiteral("/xdg-data")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/xdg-cache")).toLocal8Bit());
    QDir().mkpath(root + QStringLiteral("/xdg-config"));
    QDir().mkpath(root + QStringLiteral("/xdg-data"));
    QDir().mkpath(root + QStringLiteral("/xdg-cache"));

    // 2. QSettings (ini default + native/ini paths, user and system scope) into the sandbox.
    // On macOS, NativeFormat uses out-of-process cfprefsd which ignores client HOME overrides on writes,
    // so IniFormat guarantees 100% file-level isolation inside settingsRoot.
    const QString settingsRoot = root + QStringLiteral("/qsettings");
    QDir().mkpath(settingsRoot);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsRoot);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsRoot);
    QSettings::setPath(QSettings::NativeFormat, QSettings::SystemScope, settingsRoot);
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settingsRoot);

    // 3. only now switch QStandardPaths to test mode
    QStandardPaths::setTestModeEnabled(true);

    // 4. prove it
    const QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString realCfg = realHomeRef() + QStringLiteral("/.config");
    const QString realMacPrefs = realHomeRef() + QStringLiteral("/Library/Preferences");
    if (cfg.isEmpty()) {
        msg = QStringLiteral("config location is empty");
        return false;
    }
    if (cfg == realCfg || cfg.startsWith(realCfg + QLatin1Char('/')) ||
        cfg == realMacPrefs || cfg.startsWith(realMacPrefs + QLatin1Char('/'))) {
        msg = QStringLiteral("config location %1 is inside the real home %2").arg(cfg, realHomeRef());
        return false;
    }
    QDir().mkpath(cfg);
    const QString canonCfg = QDir(cfg).canonicalPath();
#ifdef Q_OS_WIN
    // On Windows, SHGetKnownFolderPath(FOLDERID_LocalAppData) ignores env overrides and appends "/qttest"
    // in test mode, while HBDM_SANDBOX_CONFIG_DIR keeps BridgeToken and downloads.json inside root.
    if (canonCfg.isEmpty() || !canonCfg.endsWith(QStringLiteral("/qttest"), Qt::CaseInsensitive)) {
        msg = QStringLiteral("Windows QStandardPaths test mode not active: %1").arg(canonCfg);
        return false;
    }
#else
    if (canonCfg.isEmpty() || !canonCfg.startsWith(root)) {
        msg = QStringLiteral("config location %1 (canonical %2) is not inside the sandbox %3")
                  .arg(cfg, canonCfg, root);
        return false;
    }
#endif
    QSettings probe(QSettings::defaultFormat(), QSettings::UserScope,
                    QStringLiteral("HasanBucak"), QStringLiteral("hb-download-manager-test-guard"));
    const QString probeDir = QFileInfo(probe.fileName()).absolutePath();
    QDir().mkpath(probeDir);
    const QString canonProbeDir = QDir(probeDir).canonicalPath();
    const QString canonSettingsRoot = QDir(settingsRoot).canonicalPath();
    if (canonProbeDir.isEmpty() || !canonProbeDir.startsWith(canonSettingsRoot) ||
        canonProbeDir == realMacPrefs || canonProbeDir.startsWith(realMacPrefs + QLatin1Char('/'))) {
        msg = QStringLiteral("QSettings file %1 is not inside the sandbox %2")
                  .arg(probe.fileName(), canonSettingsRoot);
        return false;
    }
    return true;
}

inline QString sandboxPath() {
#ifdef Q_OS_MACOS
    const QString raw = QString::fromLocal8Bit(s_macEarlySandbox.m_sandboxPath.c_str());
    const QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (!raw.isEmpty() && cfg.startsWith(raw)) {
        return raw;
    }
    return QString::fromLocal8Bit(s_macEarlySandbox.m_sandboxCanonical.c_str());
#else
    return QDir(sandboxDir().path()).canonicalPath();
#endif
}

} // namespace TestGuard
