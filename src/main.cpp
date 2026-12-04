#include <QApplication>

#ifndef HBDM_VERSION
#define HBDM_VERSION "0.0.0-dev"
#endif
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSystemTrayIcon>
#include <QThread>
#include "core/DownloadManager.h"
#include "server/LocalServer.h"
#include "utils/AutoStart.h"
#include "utils/ClipboardWatcher.h"
#include "utils/MacPlatform.h"
#include "utils/PathUtils.h"
#include "ui/MainWindow.h"
#include "ui/TrayManager.h"
#include "ui/NewDownloadDialog.h"
#include "ui/Theme.h"

#include <QLockFile>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QSocketNotifier>
#include <QTranslator>
#include <QLocale>
#include <csignal>
#include <cerrno>
#include <cstring>
#ifndef Q_OS_WIN
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#endif

#ifdef Q_OS_MACOS
#include <QEvent>
#include <QTimer>
namespace {
class MacDockReopenFilter : public QObject {
public:
    explicit MacDockReopenFilter(MainWindow *window, QObject *parent = NULL)
        : QObject(parent), m_window(window), m_armed(false) {
        QTimer::singleShot(600, this, [this]() { m_armed = true; });
    }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (m_armed && watched == qApp && event->type() == QEvent::ApplicationActivate && m_window != NULL) {
            if (!m_window->isVisible()
                && MacPlatform::isDockIconVisible()
                && QApplication::activeModalWidget() == NULL
                && QApplication::activePopupWidget() == NULL
                && !QCoreApplication::instance()->property("hbdmQuitting").toBool()) {
                m_window->restoreAndActivate();
            }
        }
        return QObject::eventFilter(watched, event);
    }
private:
    MainWindow *m_window;
    bool m_armed;
};
}
#endif

static bool s_quitRequested = false;

#ifndef Q_OS_WIN
static int s_sigFd[2] = {-1, -1};

static void onUnixSignal(int) {
    const int savedErrno = errno;  // async-signal-safe: only write(), and errno is restored
    const char c = 1;
    ssize_t r = ::write(s_sigFd[0], &c, 1);
    (void)r;
    errno = savedErrno;
}
#endif

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationName("hb-download-manager");
#ifdef Q_OS_LINUX
    app.setApplicationDisplayName("HB Download Manager (Linux)");
#else
    app.setApplicationDisplayName("HB Download Manager");
#endif
    app.setApplicationVersion(QStringLiteral(HBDM_VERSION));
    app.setOrganizationName("HasanBucak");
    app.setOrganizationDomain("hasanbucak.com");
    const QString sandboxSettingsDir = qEnvironmentVariable("HBDM_SANDBOX_SETTINGS_DIR");
    if (!sandboxSettingsDir.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, sandboxSettingsDir);
    }
    app.setWindowIcon(QIcon(":/icons/app_icon.png"));
    // One typeface, palette and style sheet for every window (before any widget exists)
    Theme::apply(app);

    // U11: Turkish is the source language. Load a catalog only when the user's FIRST UI language
    // is not Turkish (Turkish with English as a secondary language must stay Turkish).
    QTranslator translator;
    const QStringList uiLanguages = QLocale::system().uiLanguages();
    if (!uiLanguages.isEmpty() && !uiLanguages.first().startsWith("tr", Qt::CaseInsensitive)) {
        for (int li = 0; li < uiLanguages.size(); ++li) {
            const QLocale loc(uiLanguages.at(li));
            if (loc.language() == QLocale::Turkish) {
                break;
            }
            QStringList names;
            names << QStringLiteral("hbdm_") + loc.name()
                  << QStringLiteral("hbdm_") + loc.name().section('_', 0, 0);
            bool loaded = false;
            for (int ni = 0; ni < names.size() && !loaded; ++ni) {
                const QString &baseName = names.at(ni);
                loaded = translator.load(":/i18n/" + baseName) ||
                         translator.load(baseName, QCoreApplication::applicationDirPath() + "/translations") ||
#ifdef Q_OS_MACOS
                         translator.load(baseName, QCoreApplication::applicationDirPath() + "/../Resources/translations") ||
#endif
                         translator.load(baseName, "/usr/share/hb-download-manager/translations");
            }
            if (loaded) {
                app.installTranslator(&translator);
                break;
            }
        }
    }

#ifndef Q_OS_WIN
    // D6: Self-pipe pattern for clean termination on SIGTERM, SIGHUP, SIGINT
#ifdef SOCK_CLOEXEC
    const int spRc = ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s_sigFd);
#else
    const int spRc = ::socketpair(AF_UNIX, SOCK_STREAM, 0, s_sigFd);
    if (spRc == 0) {
        ::fcntl(s_sigFd[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(s_sigFd[1], F_SETFD, FD_CLOEXEC);
    }
#endif
    if (spRc == 0) {
        QSocketNotifier *sigNotifier = new QSocketNotifier(s_sigFd[1], QSocketNotifier::Read, &app);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, &app, []() {
            char c;
            ssize_t r = ::read(s_sigFd[1], &c, 1);
            (void)r;
            s_quitRequested = true;
            QCoreApplication::instance()->setProperty("hbdmQuitting", true);
            // exit() leaves every running event loop (also a modal dialog's) without asking the
            // windows to close; quit() could be refused by MainWindow::closeEvent in Qt 6.
            // aboutToQuit -> DownloadManager::shutdown() then pauses and saves everything.
            QCoreApplication::exit(0);
        });

        struct sigaction sa;
        ::memset(&sa, 0, sizeof(sa));
        sa.sa_handler = onUnixSignal;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        ::sigaction(SIGTERM, &sa, NULL);
        ::sigaction(SIGHUP, &sa, NULL);
        ::sigaction(SIGINT, &sa, NULL);
    }
#endif

    // Per-user runtime dir (Qt checks owner and 0700). The fallback keeps the uid in the names so
    // another user cannot pre-create them in a shared /tmp.
#ifdef Q_OS_WIN
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (runtimeDir.isEmpty()) {
        runtimeDir = QDir::tempPath();
    }
    const QString winUser = PathUtils::sanitizeFileName(qEnvironmentVariable("USERNAME", QStringLiteral("user")));
    const QString lockPath = runtimeDir + "/hb-download-manager-" + winUser + ".lock";
    const QString sockPath = QStringLiteral("hb-download-manager-") + winUser;
#else
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QString nameSuffix;
    if (runtimeDir.isEmpty() || !QDir(runtimeDir).exists()) {
        runtimeDir = QDir::tempPath();
        nameSuffix = "-" + QString::number(::getuid());
    }
    const QString lockPath = runtimeDir + "/hb-download-manager" + nameSuffix + ".lock";
    QString sockPath = runtimeDir + "/hb-download-manager" + nameSuffix + ".sock";
    // macOS sockaddr_un::sun_path is 104 bytes (108 on Linux): keep the socket path under 96 bytes
    if (sockPath.toUtf8().size() > 96) {
        sockPath = runtimeDir + "/hbdm" + nameSuffix + ".sock";
    }
    if (sockPath.toUtf8().size() > 96) {
        const QString shortDir = QStringLiteral("/tmp/hbdm-%1").arg(::getuid());
        const QByteArray shortDirLocal = shortDir.toLocal8Bit();
        (void)::mkdir(shortDirLocal.constData(), 0700);
        struct stat st;
        if (::lstat(shortDirLocal.constData(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::getuid()) {
            (void)::chmod(shortDirLocal.constData(), 0700);
            sockPath = shortDir + "/s.sock";
        }
    }
#endif

    QLockFile lockFile(lockPath);
    // 0 = never stale by age; a lock is only taken over when its owner process is gone.
    // (A non-zero value lets a second launch steal the live lock once that much time has passed.)
    lockFile.setStaleLockTime(0);
    bool isFirstInstance = lockFile.tryLock(500);

    if (!isFirstInstance) {
        // Zaten çalışan bir kopya var! Komut satırı argümanlarını mevcut örneğe ilet
        const QStringList earlyArgs = app.arguments();
        const bool silentLaunch = earlyArgs.contains("--background") ||
                                  earlyArgs.contains("--minimized") ||
                                  earlyArgs.contains("--tray");
        QByteArray payload;
        for (int i = 1; i < earlyArgs.size(); ++i) {
            const QString arg = earlyArgs.at(i);
            if (arg == "--url" && i + 1 < earlyArgs.size()) {
                payload.append(earlyArgs.at(++i).toUtf8()).append('\n');
            } else if (arg.startsWith("http://") || arg.startsWith("https://")) {
                payload.append(arg.toUtf8()).append('\n');
            }
        }
        if (payload.isEmpty() && silentLaunch) {
            return 0;
        }

        // The first instance may hold the lock but not listen yet: retry for about 3 s
        QLocalSocket socket;
        bool connected = false;
        for (int attempt = 0; attempt < 6 && !connected; ++attempt) {
            socket.connectToServer(sockPath);
            connected = socket.waitForConnected(500);
            if (!connected) {
                socket.abort();
                QThread::msleep(250);
            }
        }
        if (connected) {
            if (payload.isEmpty()) {
                payload.append("SHOW\n");
            }
            socket.write(payload);
            socket.flush();
            socket.waitForBytesWritten(1000);
            socket.disconnectFromServer();
        }
        return 0;
    }

    // İlk çalışan kopya: bayat soketi temizle ve dinlemeye başla
    QLocalServer::removeServer(sockPath);
    QLocalServer localServer(&app);
    localServer.setSocketOptions(QLocalServer::UserAccessOption);
    if (!localServer.listen(sockPath)) {
        qWarning("Yerel tekil soket sunucusu başlatılamadı '%s': %s",
                 qPrintable(sockPath), qPrintable(localServer.errorString()));
    }

    // yt-dlp sürümünü arka planda öğren: /ping hiçbir zaman GUI thread'ini bekletmez
    VideoDownloader::prefetchYtDlpVersion();

    // Çekirdek indirme yöneticisi
    DownloadManager &dm = DownloadManager::instance();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &dm, &DownloadManager::shutdown);

    // 127.0.0.1:48213 yerel HTTP köprüsü (Chrome/Firefox eklentisi için)
    LocalServer server(dm.serverPort(), &app);
    bool serverStarted = server.start();
    if (!serverStarted) {
        qWarning("Yerel HTTP köprüsü başlatılamadı: %s", qPrintable(server.errorString()));
    }

    // Pano izleyici (URL kopyalandığında yakalama)
    ClipboardWatcher clipboardWatcher(&app);

    // Ana Arayüz ve Sistem Tepsisi
    MainWindow mainWindow;
    mainWindow.setServerStatus(serverStarted, dm.serverPort(), server.errorString());
    TrayManager trayManager(&mainWindow, &app);
    trayManager.show();

    QObject::connect(&clipboardWatcher, SIGNAL(atUrlDetected(QUrl)),
                     &mainWindow, SLOT(onUrlDetected(QUrl)));

    // İkinci bir kopya açıldığında gelen URL'leri karşıla ve pencereyi öne getir
    QObject::connect(&localServer, &QLocalServer::newConnection, [&localServer, &mainWindow]() {
        while (localServer.hasPendingConnections()) {
            QLocalSocket *clientSocket = localServer.nextPendingConnection();
            if (!clientSocket) continue;

            QByteArray *buffer = new QByteArray();
            QObject::connect(clientSocket, &QLocalSocket::readyRead, [clientSocket, buffer]() {
                buffer->append(clientSocket->readAll());
            });
            QObject::connect(clientSocket, &QLocalSocket::disconnected, [&mainWindow, clientSocket, buffer]() {
                buffer->append(clientSocket->readAll());
                QString content = QString::fromUtf8(*buffer);
                delete buffer;
                clientSocket->deleteLater();

                QStringList lines = content.split('\n', Qt::SkipEmptyParts);
                bool shouldShow = lines.isEmpty();
                for (int i = 0; i < lines.size(); ++i) {
                    QString trimmed = lines.at(i).trimmed();
                    if (trimmed == "SHOW") {
                        shouldShow = true;
                    } else if (trimmed.startsWith("http://") || trimmed.startsWith("https://")) {
                        QUrl url(trimmed);
                        if (url.isValid()) {
                            mainWindow.onUrlDetected(url);
                        }
                    }
                }
                if (shouldShow) {
                    mainWindow.restoreAndActivate();
                }
            });
        }
    });

    // Komut satırı argümanları kontrolü
    QStringList args = app.arguments();
    bool startMinimized = args.contains("--background") || args.contains("--minimized") || args.contains("--tray");
#ifndef Q_OS_MACOS
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        startMinimized = false;
    }
#endif

#ifdef Q_OS_MACOS
    if (sandboxSettingsDir.isEmpty()) {
        QSettings initSettings(QSettings::defaultFormat(), QSettings::UserScope,
                               QStringLiteral("HasanBucak"), QStringLiteral("hb-download-manager"));
        if (!initSettings.value(QStringLiteral("system/autoStartInitialized"), false).toBool()) {
            AutoStart::setEnabled(true, QCoreApplication::applicationFilePath());
            initSettings.setValue(QStringLiteral("system/autoStartInitialized"), true);
        }
    }
#endif

    // Eğer doğrudan link verilmişse: hb-download-manager <url> veya --url <url>
    for (int i = 1; i < args.size() && !s_quitRequested; ++i) {
        QString arg = args.at(i);
        QString urlCandidate;
        if (arg == "--url" && i + 1 < args.size()) {
            urlCandidate = args.at(++i);
        } else if (arg.startsWith("http://") || arg.startsWith("https://")) {
            urlCandidate = arg;
        }
        if (!urlCandidate.isEmpty()) {
            NewDownloadDialog dlg(QUrl(urlCandidate), &mainWindow);
            if (dlg.exec() == QDialog::Accepted) {
                mainWindow.submitDownload(dlg.downloadItem(), dlg.shouldStartImmediately());
            }
        }
    }

    if (s_quitRequested) {
        // A signal arrived while a start-up dialog was open: exec() would start a fresh loop
        dm.shutdown();
        return 0;
    }

    if (!startMinimized) {
        mainWindow.restoreAndActivate();
    } else {
        mainWindow.syncDockIconVisibility();
#ifdef Q_OS_MACOS
        QTimer::singleShot(0, &mainWindow, &MainWindow::syncDockIconVisibility);
        QTimer::singleShot(200, &mainWindow, &MainWindow::syncDockIconVisibility);
#endif
    }

#ifdef Q_OS_MACOS
    MacDockReopenFilter dockFilter(&mainWindow, &app);
    app.installEventFilter(&dockFilter);
    // Fires when the user launches the app from /Applications, Apps (Launchpad), Spotlight, or Dock
    // even while running in menu-bar-only (Accessory) background mode
    MacPlatform::installReopenHandler([&mainWindow]() {
        if (!QCoreApplication::instance()->property("hbdmQuitting").toBool()) {
            mainWindow.restoreAndActivate();
        }
    });
#endif

    return app.exec();
}
