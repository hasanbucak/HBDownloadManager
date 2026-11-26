#pragma once

#include "../core/DownloadItem.h"
#include <QObject>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QTimer>

class MainWindow;

class TrayManager : public QObject {
    Q_OBJECT
public:
    explicit TrayManager(MainWindow *mainWindow, QObject *parent = NULL);
    virtual ~TrayManager();

    void show();

signals:
    void atShowRequested();
    void atQuitRequested();

private slots:
    void onTrayIconActivated(QSystemTrayIcon::ActivationReason reason);
    void onShowRetryTimeout();
    void onShowHideClicked();
    void onNewDownloadClicked();
    void onPauseAllClicked();
    void onResumeAllClicked();
    void onQuitClicked();
    // One-time balloon explaining that closing the window keeps the app in the tray
    void onHiddenToTray();

    void onItemCompleted(const DownloadItem &item);
    void onItemFailed(const DownloadItem &item, const QString &error);

private:
    void setupMenu();

    MainWindow *m_mainWindow;
    QSystemTrayIcon *m_trayIcon;
    QMenu *m_menu;
    QAction *m_actShowHide;
    QAction *m_actNew;
    QAction *m_actPauseAll;
    QAction *m_actResumeAll;
    QAction *m_actQuit;
    QTimer *m_showRetryTimer;
    int m_showRetryCount;
};
