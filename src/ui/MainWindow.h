#pragma once

#include "../core/DownloadItem.h"
#include <QMainWindow>
#include <QTableWidget>
#include <QListWidget>
#include <QToolBar>
#include <QAction>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QSet>
#include <QQueue>
#include <QUrl>

class DownloadTableDelegate;
class QTimer;
class QToolButton;
class QShowEvent;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = NULL);
    virtual ~MainWindow();

    void setServerStatus(bool listening, quint16 port, const QString &errorMsg = QString());
    // Adds a download; when the same link is already in flight the existing row is selected instead
    void submitDownload(const DownloadItem &item, bool startImmediately);
    void restoreAndActivate();

public slots:
    void onUrlDetected(const QUrl &url);
    // Opens an empty "new download" dialog through the same queue (tray menu, toolbar)
    void requestNewDownload();
    void syncDockIconVisibility();

private slots:
    void onNewDownloadClicked();
    void onPauseClicked();
    void onResumeClicked();
    void onRemoveClicked();
    void onClearCompletedClicked();
    void onSettingsClicked();
    void onQuitTriggered();
    void onCategorySelected(int row);
    void onTableDoubleClicked(int row, int column);
    void onTableContextMenu(const QPoint &pos);
    void onInstallHostBridgeClicked();
    void processUrlQueue();

    void onItemAdded(const DownloadItem &item);
    void onItemUpdated(const DownloadItem &item);
    void onItemRemoved(const QString &id);
    void updateActionStates();
    void onAboutTriggered();
    void onEnterPressed();
    void onSearchChanged(const QString &text);
    void onBusyTick();
    void onSpeedLimitChanged(qint64 kbps);
    void onCustomSpeedLimitTriggered();

signals:
    // The window was hidden to the tray instead of closing (TrayManager shows a one-time hint)
    void atHiddenToTray();

protected:
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setupUi();
    void setupMenuBar();
    void setupToolBar();
    void setupSidebar();
    void setupTable();
    void setupStatusBar();
    void addCategoryHeading(const QString &text, int height);
    void addCategory(int id, const QString &text);
    void selectCategory(int id);
    void updateCategoryCounts();
    void updatePageHeading();
    void setCellData(int row, int column, int role, const QVariant &value);
    void updateBusyTimer();
    // Narrow windows: icon-only tool buttons, a slimmer sidebar and fewer table columns
    void updateCompactMode();
    int measureFullToolBar() const;
    void updateColumnVisibility();

    void refreshTable();
    void updateTableRow(int row, const DownloadItem &item);
    bool matchesFilter(const DownloadItem &item) const;
    QString selectedDownloadId() const;
    int findRowById(const QString &id) const;
    void updateStatusBar();
    void removeWithConfirmation(const QString &id);
    void updateToolWarnings();
    void saveWindowState();
    void restoreWindowState();
    void setCellText(int row, int column, const QString &text, const QString &tooltip = QString());
    void showDetails(const QString &id);
    void openDownloadedFile(const QString &id);
    void showDownloadFolder(const QString &id);
    void selectRowById(const QString &id);

    QToolBar *m_toolBar;
    QAction *m_actNew;
    QAction *m_actPause;
    QAction *m_actResume;
    QAction *m_actRemove;
    QAction *m_actClearCompleted;
    QAction *m_actSettings;
    QAction *m_actQuit;

    QListWidget *m_categoryList;
    QTableWidget *m_downloadTable;
    DownloadTableDelegate *m_tableDelegate;
    QLineEdit *m_searchEdit;
    QWidget *m_searchBox;
    QLabel *m_pageTitle;
    QLabel *m_pageMeta;

    QLabel *m_statusSpeedLabel;
    QToolButton *m_speedLimitBtn;
    QLabel *m_statusActiveLabel;
    QLabel *m_statusServerLabel;
    QLabel *m_statusBridgeDot;
    QLabel *m_statusToolsLabel;

    QTimer *m_busyTimer;          // animates the bars of running downloads whose size is unknown
    QSet<QString> m_busyIds;
    qreal m_busyPhase;

    bool m_compact;
    int m_toolBarFullWidth;       // width the tool bar needs with text labels, measured once
    int m_selectedCategory;       // category id (see matchesFilter), not a sidebar row
    QString m_searchText;
    QQueue<QUrl> m_pendingUrls;   // an empty QUrl means "blank new-download dialog"
    bool m_dialogOpen;
};
