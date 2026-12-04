#include <QCoreApplication>
#include "TrayManager.h"
#include "MainWindow.h"
#include "NewDownloadDialog.h"
#include "../core/DownloadManager.h"
#include "../utils/MacPlatform.h"
#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSettings>
#include <QTimer>

#ifdef Q_OS_MACOS
namespace {
QIcon createMacMenuBarTemplateIcon() {
    QIcon icon;
    const int scales[] = { 1, 2 };
    for (int i = 0; i < 2; ++i) {
        const int dpr = scales[i];
        const int px = 18 * dpr;
        QPixmap pm(px, px);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        QPen ringPen(Qt::black, 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(ringPen);
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(1.6, 1.6, 14.8, 14.8));

        // Segmented top dots + download arrow matching HB Download Manager's brand mark
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::black);
        p.drawEllipse(QPointF(9.0, 5.0), 0.85, 0.85);
        p.drawEllipse(QPointF(9.0, 7.2), 0.95, 0.95);

        QPen arrowPen(Qt::black, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(arrowPen);
        p.drawLine(QPointF(9.0, 9.2), QPointF(9.0, 13.0));
        QPainterPath chevron;
        chevron.moveTo(6.3, 10.6);
        chevron.lineTo(9.0, 13.3);
        chevron.lineTo(11.7, 10.6);
        p.drawPath(chevron);
        p.end();

        icon.addPixmap(pm);
    }
    icon.setIsMask(true);
    return icon;
}
}
#endif

TrayManager::TrayManager(MainWindow *mainWindow, QObject *parent)
    : QObject(parent),
      m_mainWindow(mainWindow),
      m_trayIcon(new QSystemTrayIcon(this)),
      m_menu(new QMenu()),
      m_actShowHide(NULL),
      m_actNew(NULL),
      m_actPauseAll(NULL),
      m_actResumeAll(NULL),
      m_actQuit(NULL),
      m_showRetryTimer(new QTimer(this)),
      m_showRetryCount(0) {
#ifdef Q_OS_MACOS
    QIcon icon = createMacMenuBarTemplateIcon();
#else
    QIcon icon(":/icons/app_icon.png");
    if (icon.isNull()) {
        icon = QApplication::style()->standardIcon(QStyle::SP_ArrowDown);
    }
#endif
    m_trayIcon->setIcon(icon);
#ifdef Q_OS_LINUX
    m_trayIcon->setToolTip(tr("HB Download Manager (Linux)"));
#else
    m_trayIcon->setToolTip(tr("HB Download Manager"));
#endif

    m_showRetryTimer->setInterval(500);
    connect(m_showRetryTimer, SIGNAL(timeout()), this, SLOT(onShowRetryTimeout()));

    setupMenu();

    connect(m_trayIcon, SIGNAL(activated(QSystemTrayIcon::ActivationReason)),
            this, SLOT(onTrayIconActivated(QSystemTrayIcon::ActivationReason)));

    connect(m_mainWindow, SIGNAL(atHiddenToTray()), this, SLOT(onHiddenToTray()));

    connect(&DownloadManager::instance(), SIGNAL(atItemCompleted(DownloadItem)),
            this, SLOT(onItemCompleted(DownloadItem)));
    connect(&DownloadManager::instance(), SIGNAL(atItemFailed(DownloadItem,QString)),
            this, SLOT(onItemFailed(DownloadItem,QString)));
}

TrayManager::~TrayManager() {
    // The tray icon still points to the menu: detach it before deleting
    m_trayIcon->hide();
    m_trayIcon->setContextMenu(NULL);
    delete m_menu;
    m_menu = NULL;
}

void TrayManager::setupMenu() {
    m_actShowHide = m_menu->addAction(tr("Göster / Gizle"), this, SLOT(onShowHideClicked()));
    m_actNew = m_menu->addAction(tr("Yeni İndirme [+]"), this, SLOT(onNewDownloadClicked()));
    m_menu->addSeparator();
    m_actPauseAll = m_menu->addAction(tr("Tümünü Duraklat"), this, SLOT(onPauseAllClicked()));
    m_actResumeAll = m_menu->addAction(tr("Tümünü Başlat"), this, SLOT(onResumeAllClicked()));
    m_menu->addSeparator();
    m_actQuit = m_menu->addAction(tr("Çıkış"), this, SLOT(onQuitClicked()));

    m_trayIcon->setContextMenu(m_menu);
}

void TrayManager::show() {
    m_showRetryCount = 0;
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayIcon->show();
    }
    if (!m_trayIcon->isVisible()) {
        m_showRetryTimer->start();
    }
}

void TrayManager::onShowRetryTimeout() {
    m_showRetryCount++;
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayIcon->show();
    }
    if (m_trayIcon->isVisible() || m_showRetryCount >= 20) {
        m_showRetryTimer->stop();
    }
}

void TrayManager::onTrayIconActivated(QSystemTrayIcon::ActivationReason reason) {
#ifdef Q_OS_MACOS
    // On macOS, a single click on the menu-bar icon already opens contextMenu();
    // toggling the window on Trigger as well would fight with "Göster / Gizle".
    if (reason == QSystemTrayIcon::DoubleClick) {
        onShowHideClicked();
    }
#else
    if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
        onShowHideClicked();
    }
#endif
}

void TrayManager::onShowHideClicked() {
    if (m_mainWindow == NULL) return;

    if (m_mainWindow->isVisible() && !m_mainWindow->isMinimized()) {
        m_mainWindow->hide();
        QTimer::singleShot(0, m_mainWindow, SLOT(syncDockIconVisibility()));
    } else {
        m_mainWindow->restoreAndActivate();
    }
}

void TrayManager::onNewDownloadClicked() {
    if (m_mainWindow != NULL) {
        m_mainWindow->requestNewDownload();
    }
}

void TrayManager::onPauseAllClicked() {
    DownloadManager::instance().pauseAll();
}

void TrayManager::onResumeAllClicked() {
    const QList<DownloadItem> &list = DownloadManager::instance().items();
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).m_state == DownloadStatePaused || list.at(i).m_state == DownloadStateError) {
            DownloadManager::instance().resumeDownload(list.at(i).m_id);
        }
    }
}

void TrayManager::onQuitClicked() {
    if (DownloadManager::instance().activeCount() > 0) {
        MacPlatform::activateApplication();
        int ret = QMessageBox::question(
            m_mainWindow, tr("Çıkış Onayı"),
            tr("Aktif indirmeler devam ediyor. Uygulamadan çıkmak istediğinizden emin misiniz?"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No
        );
        if (ret != QMessageBox::Yes) {
            return;
        }
    }
    DownloadManager::instance().pauseAll();
    QCoreApplication::instance()->setProperty("hbdmQuitting", true);
    QCoreApplication::exit(0);  // quit() may be refused by closeEvent in Qt 6
}

void TrayManager::onHiddenToTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable() || !m_trayIcon->isVisible()) return;
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("HasanBucak"), QStringLiteral("hb-download-manager"));
    if (settings.value("ui/trayHintShown", false).toBool()) return;
    m_trayIcon->showMessage(
        tr("HB Download Manager çalışmaya devam ediyor"),
        tr("Pencereyi kapatmak uygulamayı kapatmaz; indirmeler arka planda sürer. Tamamen çıkmak için tepsi simgesinden \"Çıkış\" seçin."),
        QSystemTrayIcon::Information,
        6000
    );
    settings.setValue("ui/trayHintShown", true);
}

void TrayManager::onItemCompleted(const DownloadItem &item) {
    if (QSystemTrayIcon::isSystemTrayAvailable() && m_trayIcon->isVisible()) {
        m_trayIcon->showMessage(
            tr("İndirme Tamamlandı"),
            item.m_fileName,
            QSystemTrayIcon::Information,
            4000
        );
    }
}

void TrayManager::onItemFailed(const DownloadItem &item, const QString &error) {
    if (QSystemTrayIcon::isSystemTrayAvailable() && m_trayIcon->isVisible()) {
        m_trayIcon->showMessage(
            tr("İndirme Hatası"),
            QString("%1: %2").arg(item.m_fileName, error),
            QSystemTrayIcon::Warning,
            5000
        );
    }
}
