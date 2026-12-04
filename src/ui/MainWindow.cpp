#include <QCoreApplication>
#include "MainWindow.h"
#include "NewDownloadDialog.h"
#include "DownloadDetailDialog.h"
#include "../core/DownloadManager.h"
#include "../utils/ClipboardWatcher.h"
#include "../utils/MacPlatform.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QStatusBar>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QDesktopServices>
#include <QFileInfo>
#include <QCloseEvent>
#include <QShowEvent>
#include <QInputDialog>
#include <QProcess>
#include <QApplication>
#include <QSystemTrayIcon>
#include <QClipboard>
#include <QSettings>
#include <QTimer>
#include <QShortcut>
#include <QDir>
#include <QFile>
#include <QResizeEvent>
#include <QFrame>
#include <QToolButton>
#include "SettingsDialog.h"
#include "DownloadDelegates.h"
#include "Theme.h"
#include "../core/VideoDownloader.h"

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      m_toolBar(NULL),
      m_actNew(NULL),
      m_actPause(NULL),
      m_actResume(NULL),
      m_actRemove(NULL),
      m_actClearCompleted(NULL),
      m_actSettings(NULL),
      m_actQuit(NULL),
      m_categoryList(new QListWidget(this)),
      m_downloadTable(new QTableWidget(this)),
      m_tableDelegate(NULL),
      m_searchEdit(NULL),
      m_searchBox(NULL),
      m_pageTitle(new QLabel(this)),
      m_pageMeta(new QLabel(this)),
      m_statusSpeedLabel(new QLabel(this)),
      m_speedLimitBtn(new QToolButton(this)),
      m_statusActiveLabel(new QLabel(this)),
      m_statusServerLabel(new QLabel(this)),
      m_statusBridgeDot(new QLabel(this)),
      m_statusToolsLabel(new QLabel(this)),
      m_busyTimer(new QTimer(this)),
      m_busyPhase(0.0),
      m_compact(false),
      m_toolBarFullWidth(0),
      m_selectedCategory(0),
      m_dialogOpen(false) {
    setupUi();
    refreshTable();
    restoreWindowState();
    updateToolWarnings();
    updateStatusBar();
    updateActionStates();

    connect(&DownloadManager::instance(), SIGNAL(atItemAdded(DownloadItem)),
            this, SLOT(onItemAdded(DownloadItem)));
    connect(&DownloadManager::instance(), SIGNAL(atItemUpdated(DownloadItem)),
            this, SLOT(onItemUpdated(DownloadItem)));
    connect(&DownloadManager::instance(), SIGNAL(atItemRemoved(QString)),
            this, SLOT(onItemRemoved(QString)));
    connect(&DownloadManager::instance(), SIGNAL(atSpeedLimitChanged(qint64)),
            this, SLOT(onSpeedLimitChanged(qint64)));
    connect(&DownloadManager::instance(), SIGNAL(atHideDockIconChanged(bool)),
            this, SLOT(syncDockIconVisibility()));
}

namespace {
// Default widths of the fixed table columns (0 = file name, which stretches)
const int kColumnWidths[7] = { 0, 136, 136, 100, 96, 128, 112 };
// Least important first: these give way to the file name when the table gets narrow
const int kDroppableColumns[3] = { 6, 4, 3 };
const int kNameMinWidth = 180;
const int kSidebarWidth = 220;
const int kSidebarCompactWidth = 184;
const int kSidebarCompactBelow = 1000;  // window width
}

MainWindow::~MainWindow() {
    saveWindowState();
}

void MainWindow::saveWindowState() {
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("HasanBucak"), QStringLiteral("hb-download-manager"));
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", QMainWindow::saveState());
}

void MainWindow::restoreWindowState() {
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, QStringLiteral("HasanBucak"), QStringLiteral("hb-download-manager"));
    const QByteArray geo = settings.value("window/geometry").toByteArray();
    if (!geo.isEmpty()) {
        restoreGeometry(geo);
    }
    const QByteArray st = settings.value("window/state").toByteArray();
    if (!st.isEmpty()) {
        QMainWindow::restoreState(st);
    }
}

void MainWindow::updateToolWarnings() {
    // yt-dlp downloads video; it merges video and audio with ffmpeg. Tell the user when either is missing.
    const bool noYtDlp = !VideoDownloader::isAvailable();
    const bool noFfmpeg = !VideoDownloader::isFfmpegAvailable();
    QStringList tips;
    if (noYtDlp) {
        tips << tr("yt-dlp bulunamadı: video ve medya indirmeleri çalışmaz. yt-dlp paketini kurun.");
    }
    if (noFfmpeg) {
        tips << tr("ffmpeg bulunamadı: video/ses birleştirme gerektiren medya indirmeleri başarısız olabilir. ffmpeg paketini kurun.");
    }

    if (noYtDlp && noFfmpeg) {
        m_statusToolsLabel->setText(tr("Uyarı: yt-dlp ve ffmpeg yok"));
    } else if (noYtDlp) {
        m_statusToolsLabel->setText(tr("Uyarı: yt-dlp yok"));
    } else if (noFfmpeg) {
        m_statusToolsLabel->setText(tr("Uyarı: ffmpeg yok"));
    }

    if (noYtDlp || noFfmpeg) {
        m_statusToolsLabel->setToolTip(tips.join("\n"));
        m_statusToolsLabel->show();
    } else {
        m_statusToolsLabel->clear();
        m_statusToolsLabel->hide();
    }
}

void MainWindow::setServerStatus(bool listening, quint16 port, const QString &errorMsg) {
    if (listening) {
        m_statusServerLabel->setText(tr("Köprü: 127.0.0.1:%1 (Aktif)").arg(port));
    } else {
        m_statusServerLabel->setText(tr("Köprü Hatası: %1").arg(errorMsg.isEmpty() ? tr("Başlatılamadı") : errorMsg));
    }
    // The style sheet colors both by this property; a changed property needs a re-polish
    QWidget *const marked[] = { m_statusServerLabel, m_statusBridgeDot };
    for (int i = 0; i < 2; ++i) {
        marked[i]->setProperty("ok", listening);
        marked[i]->style()->unpolish(marked[i]);
        marked[i]->style()->polish(marked[i]);
    }
}

void MainWindow::setupUi() {
#ifdef Q_OS_LINUX
    setWindowTitle(tr("HB Download Manager (Linux)"));
#else
    setWindowTitle(tr("HB Download Manager"));
#endif
    // Smallest size at which the compact layout still shows name, size, progress and status
    setMinimumSize(800, 500);
    resize(1280, 740);

    setupMenuBar();
    setupToolBar();
    setupSidebar();
    setupTable();
    setupStatusBar();

    // Sidebar | heading + table; colors and fonts come from resources/theme.qss
    QWidget *central = new QWidget(this);
    central->setObjectName("centralArea");
    QHBoxLayout *columns = new QHBoxLayout(central);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    columns->addWidget(m_categoryList);

    QWidget *content = new QWidget(central);
    content->setObjectName("contentArea");
    QVBoxLayout *rows = new QVBoxLayout(content);
    rows->setContentsMargins(20, 18, 20, 12);
    rows->setSpacing(10);
    m_pageTitle->setObjectName("pageTitle");
    m_pageMeta->setObjectName("pageMeta");
    QHBoxLayout *heading = new QHBoxLayout();
    heading->setSpacing(10);
    heading->addWidget(m_pageTitle, 0, Qt::AlignBottom);
    heading->addWidget(m_pageMeta, 0, Qt::AlignBottom);
    heading->addStretch();
    rows->addLayout(heading);
    rows->addWidget(m_downloadTable, 1);
    columns->addWidget(content, 1);

    setCentralWidget(central);

    m_busyTimer->setInterval(40);
    connect(m_busyTimer, SIGNAL(timeout()), this, SLOT(onBusyTick()));
}

void MainWindow::setupMenuBar() {
    QMenu *fileMenu = menuBar()->addMenu(tr("&Dosya"));
    // Explicit QActions: the (text, receiver, member, shortcut) overload is deprecated in Qt 6
    QAction *actNewMenu = fileMenu->addAction(tr("&Yeni İndirme..."));
    actNewMenu->setShortcut(QKeySequence::New);
    connect(actNewMenu, SIGNAL(triggered()), this, SLOT(onNewDownloadClicked()));
#ifdef Q_OS_MACOS
    QAction *actPrefs = fileMenu->addAction(tr("&Ayarlar..."));
    actPrefs->setShortcut(QKeySequence::Preferences);
    actPrefs->setMenuRole(QAction::PreferencesRole);
    connect(actPrefs, SIGNAL(triggered()), this, SLOT(onSettingsClicked()));
#endif
    fileMenu->addSeparator();
    m_actQuit = fileMenu->addAction(tr("&Çıkış"));
    m_actQuit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
#ifdef Q_OS_MACOS
    m_actQuit->setMenuRole(QAction::QuitRole);
#endif
    connect(m_actQuit, SIGNAL(triggered()), this, SLOT(onQuitTriggered()));

    QMenu *helpMenu = menuBar()->addMenu(tr("&Yardım"));
    QAction *actAbout = helpMenu->addAction(tr("&Hakkında"));
#ifdef Q_OS_MACOS
    actAbout->setMenuRole(QAction::AboutRole);
#endif
    connect(actAbout, SIGNAL(triggered()), this, SLOT(onAboutTriggered()));
}

void MainWindow::onAboutTriggered() {
    QMessageBox::about(this, tr("Hakkında"),
                       tr("<b>HB Download Manager</b><br>Sürüm %1<br><br>"
                          "Çok parçalı indirme, yt-dlp ile video indirme ve tarayıcı eklentisi desteği.")
                           .arg(QCoreApplication::applicationVersion().toHtmlEscaped()));
}

void MainWindow::setupToolBar() {
    m_toolBar = addToolBar(tr("Ana Araç Çubuğu"));
    m_toolBar->setObjectName("mainToolBar");
    m_toolBar->setMovable(false);
    m_toolBar->setFloatable(false);
    m_toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_toolBar->setIconSize(QSize(16, 16));
    // The bar is part of the layout, not something the user hides
    m_toolBar->toggleViewAction()->setVisible(false);
    setContextMenuPolicy(Qt::NoContextMenu);

    const QColor ink = Theme::text();
    m_actNew = m_toolBar->addAction(Theme::icon(Theme::IconPlus, QColor("#0b1220")), tr("Yeni İndirme"),
                                    this, SLOT(onNewDownloadClicked()));
    if (QWidget *primary = m_toolBar->widgetForAction(m_actNew)) {
        primary->setObjectName("primaryButton");
    }
    m_toolBar->addSeparator();
    m_actPause = m_toolBar->addAction(Theme::icon(Theme::IconPause, ink), tr("Duraklat"),
                                      this, SLOT(onPauseClicked()));
    m_actResume = m_toolBar->addAction(Theme::icon(Theme::IconPlay, ink), tr("Devam Et"),
                                       this, SLOT(onResumeClicked()));
    m_actRemove = m_toolBar->addAction(Theme::icon(Theme::IconTrash, ink), tr("Sil"),
                                       this, SLOT(onRemoveClicked()));
    m_actClearCompleted = m_toolBar->addAction(Theme::icon(Theme::IconCheck, ink), tr("Tamamlananları Temizle"),
                                               this, SLOT(onClearCompletedClicked()));

    QWidget *spacer = new QWidget(m_toolBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolBar->addWidget(spacer);

    // The box draws the field; a leading QLineEdit action would sit off-center with the padding
    QFrame *searchBox = new QFrame(m_toolBar);
    m_searchBox = searchBox;
    searchBox->setMinimumWidth(220);
    searchBox->setObjectName("searchBox");
    QHBoxLayout *searchLayout = new QHBoxLayout(searchBox);
    searchLayout->setContentsMargins(10, 0, 6, 0);
    searchLayout->setSpacing(6);
    QLabel *searchIcon = new QLabel(searchBox);
    searchIcon->setPixmap(Theme::icon(Theme::IconSearch, Theme::textMuted()).pixmap(16, 16));
    searchLayout->addWidget(searchIcon);
    m_searchEdit = new QLineEdit(searchBox);
    m_searchEdit->setObjectName("searchField");
    m_searchEdit->setPlaceholderText(tr("Listede ara"));
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, SIGNAL(textChanged(QString)), this, SLOT(onSearchChanged(QString)));
    searchLayout->addWidget(m_searchEdit);
    m_toolBar->addWidget(searchBox);

    // Icon only: a QToolButton of our own keeps that style when the bar's style changes
    m_actSettings = new QAction(Theme::icon(Theme::IconSettings, ink), tr("Ayarlar / Eklentiler"), this);
    connect(m_actSettings, SIGNAL(triggered()), this, SLOT(onSettingsClicked()));
    QToolButton *settingsButton = new QToolButton(m_toolBar);
    settingsButton->setObjectName("iconButton");
    settingsButton->setDefaultAction(m_actSettings);
    settingsButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    settingsButton->setIconSize(QSize(18, 18));
    m_toolBar->addWidget(settingsButton);
}

void MainWindow::setupSidebar() {
    m_categoryList->setObjectName("categoryList");
    m_categoryList->setFixedWidth(kSidebarWidth);
    m_categoryList->setItemDelegate(new CategoryDelegate(m_categoryList));
    m_categoryList->setMouseTracking(true);
    m_categoryList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // Ids are the filters of matchesFilter(); the rows only decide the order
    addCategoryHeading(tr("DURUM"), 28);
    addCategory(0, tr("Tümü"));
    addCategory(1, tr("Devam Edenler"));
    addCategory(2, tr("Duraklatılanlar"));
    addCategory(3, tr("Tamamlananlar"));
    addCategoryHeading(tr("TÜRLER"), 48);
    addCategory(6, tr("Videolar"));
    addCategory(5, tr("Müzik"));
    addCategory(7, tr("Programlar"));
    addCategory(8, tr("Belgeler"));
    addCategory(9, tr("Sıkıştırılmış"));
    addCategory(4, tr("Resimler"));

    selectCategory(0);
    connect(m_categoryList, SIGNAL(currentRowChanged(int)), this, SLOT(onCategorySelected(int)));
}

void MainWindow::addCategoryHeading(const QString &text, int height) {
    QListWidgetItem *it = new QListWidgetItem(text, m_categoryList);
    it->setFlags(Qt::NoItemFlags);
    it->setData(CategoryDelegate::CategoryRole, -1);
    it->setSizeHint(QSize(0, height));
}

void MainWindow::addCategory(int id, const QString &text) {
    QListWidgetItem *it = new QListWidgetItem(text, m_categoryList);
    it->setData(CategoryDelegate::CategoryRole, id);
    it->setData(CategoryDelegate::CountRole, 0);
    it->setSizeHint(QSize(0, 36));
}

void MainWindow::selectCategory(int id) {
    for (int r = 0; r < m_categoryList->count(); ++r) {
        if (m_categoryList->item(r)->data(CategoryDelegate::CategoryRole).toInt() == id) {
            m_categoryList->setCurrentRow(r);
            return;
        }
    }
}

void MainWindow::updateCategoryCounts() {
    int counts[10] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    const QList<DownloadItem> &items = DownloadManager::instance().items();
    for (int i = 0; i < items.size(); ++i) {
        const DownloadItem &it = items.at(i);
        ++counts[0];
        if (it.isActive()) ++counts[1];
        if (it.m_state == DownloadStatePaused) ++counts[2];
        if (it.m_state == DownloadStateCompleted) ++counts[3];
        switch (it.category()) {
        case FileCategoryImage: ++counts[4]; break;
        case FileCategoryMusic: ++counts[5]; break;
        case FileCategoryVideo: ++counts[6]; break;
        case FileCategoryPrograms: ++counts[7]; break;
        case FileCategoryDocument: ++counts[8]; break;
        case FileCategoryCompressed: ++counts[9]; break;
        default: break;
        }
    }
    for (int r = 0; r < m_categoryList->count(); ++r) {
        QListWidgetItem *row = m_categoryList->item(r);
        const int id = row->data(CategoryDelegate::CategoryRole).toInt();
        if (id >= 0 && id < 10 && row->data(CategoryDelegate::CountRole).toInt() != counts[id]) {
            row->setData(CategoryDelegate::CountRole, counts[id]);
        }
    }
}

void MainWindow::updatePageHeading() {
    QListWidgetItem *current = m_categoryList->currentItem();
    const QString title = current != NULL ? current->text() : tr("Tümü");
    if (m_pageTitle->text() != title) {
        m_pageTitle->setText(title);
    }
    const QString meta = tr("%n indirme", "", m_downloadTable->rowCount());
    if (m_pageMeta->text() != meta) {
        m_pageMeta->setText(meta);
    }
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    updateCompactMode();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_downloadTable && event->type() == QEvent::Resize) {
        updateColumnVisibility();
    }
    return QMainWindow::eventFilter(watched, event);
}

int MainWindow::measureFullToolBar() const {
    // Sum of what every item asks for with its text label, plus the bar's padding and spacing
    // (theme.qss: padding 20 px each side, spacing 8 px) and room for the extension button
    int total = 2 * 20 + 24;
    const QList<QAction *> actions = m_toolBar->actions();
    for (int i = 0; i < actions.size(); ++i) {
        QWidget *w = m_toolBar->widgetForAction(actions.at(i));
        if (w == NULL) continue;
        w->ensurePolished();
        total += qMax(w->sizeHint().width(), w->minimumWidth()) + 8;
    }
    return total;
}

void MainWindow::updateCompactMode() {
    if (!m_compact && m_toolBarFullWidth <= 0) {
        m_toolBarFullWidth = measureFullToolBar();
    }
    const bool compact = width() < m_toolBarFullWidth;
    if (compact != m_compact) {
        m_compact = compact;
        // Icon only (the label stays as tooltip); the primary action keeps its label
        m_toolBar->setToolButtonStyle(compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        if (QToolButton *primary = qobject_cast<QToolButton *>(m_toolBar->widgetForAction(m_actNew))) {
            primary->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        m_searchBox->setMinimumWidth(compact ? 140 : 220);
    }
    const int sidebar = width() < kSidebarCompactBelow ? kSidebarCompactWidth : kSidebarWidth;
    if (m_categoryList->width() != sidebar) {
        m_categoryList->setFixedWidth(sidebar);
    }
}

void MainWindow::updateColumnVisibility() {
    const int available = m_downloadTable->viewport()->width();
    int needed = kNameMinWidth;
    for (int c = 1; c < 7; ++c) {
        needed += kColumnWidths[c];
    }
    for (int i = 0; i < 3; ++i) {
        const int c = kDroppableColumns[i];
        const bool hide = needed > available;
        if (hide) {
            needed -= kColumnWidths[c];
        }
        if (m_downloadTable->isColumnHidden(c) != hide) {
            m_downloadTable->setColumnHidden(c, hide);
        }
    }
}

void MainWindow::onSearchChanged(const QString &text) {
    m_searchText = text.trimmed();
    refreshTable();
}

void MainWindow::onBusyTick() {
    m_busyPhase += 0.02;
    if (m_busyPhase > 1.0) {
        m_busyPhase = 0.0;
    }
    m_tableDelegate->setBusyPhase(m_busyPhase);
    m_downloadTable->viewport()->update();
}

void MainWindow::setupTable() {
    m_downloadTable->setObjectName("downloadTable");
    m_downloadTable->setColumnCount(7);
    QStringList headers;
    headers << tr("Dosya Adı") << tr("Boyut") << tr("İlerleme")
            << tr("Hız") << tr("Kalan Süre") << tr("Durum") << tr("Eklenme Tarihi");
    m_downloadTable->setHorizontalHeaderLabels(headers);
    m_tableDelegate = new DownloadTableDelegate(m_downloadTable);
    m_downloadTable->setItemDelegate(m_tableDelegate);

    // The file name takes whatever the other, fixed-width columns leave; together they fit the
    // default window, so the name never collapses to the minimum section width.
    // Status can hold a long error text: it is elided, the full text is in the tooltip.
    QHeaderView *header = m_downloadTable->horizontalHeader();
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    header->setHighlightSections(false);
    header->setMinimumSectionSize(60);
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 7; ++c) {
        header->setSectionResizeMode(c, QHeaderView::Interactive);
        m_downloadTable->setColumnWidth(c, kColumnWidths[c]);
    }
    m_downloadTable->installEventFilter(this);  // resize: drop or bring back columns
    m_downloadTable->setWordWrap(false);  // with wrapping on, Qt elides at the end regardless of the mode
    m_downloadTable->setTextElideMode(Qt::ElideMiddle);  // keeps the extension of a long name visible
    m_downloadTable->setShowGrid(false);
    m_downloadTable->setFrameShape(QFrame::NoFrame);
    m_downloadTable->setMouseTracking(true);  // row hover
    m_downloadTable->verticalHeader()->setVisible(false);
    m_downloadTable->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_downloadTable->verticalHeader()->setDefaultSectionSize(52);

    m_downloadTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_downloadTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_downloadTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_downloadTable->setContextMenuPolicy(Qt::CustomContextMenu);

    // Delete removes (plus Backspace on macOS keyboards), Enter opens; the view ignores both
#ifdef Q_OS_MACOS
    const int keys[] = { Qt::Key_Delete, Qt::Key_Backspace, Qt::Key_Return, Qt::Key_Enter };
#else
    const int keys[] = { Qt::Key_Delete, Qt::Key_Return, Qt::Key_Enter };
#endif
    const int keyCount = static_cast<int>(sizeof(keys) / sizeof(keys[0]));
    for (int i = 0; i < keyCount; ++i) {
        QShortcut *sc = new QShortcut(QKeySequence(keys[i]), m_downloadTable);
        sc->setContext(Qt::WidgetShortcut);
        if (keys[i] == Qt::Key_Delete || keys[i] == Qt::Key_Backspace) {
            connect(sc, SIGNAL(activated()), this, SLOT(onRemoveClicked()));
        } else {
            connect(sc, SIGNAL(activated()), this, SLOT(onEnterPressed()));
        }
    }
    connect(m_downloadTable, SIGNAL(itemSelectionChanged()), this, SLOT(updateActionStates()));
    connect(m_downloadTable, SIGNAL(currentCellChanged(int,int,int,int)), this, SLOT(updateActionStates()));

    connect(m_downloadTable, SIGNAL(cellDoubleClicked(int,int)), this, SLOT(onTableDoubleClicked(int,int)));
    connect(m_downloadTable, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(onTableContextMenu(QPoint)));
}

void MainWindow::setupStatusBar() {
    statusBar()->setSizeGripEnabled(false);
    m_statusToolsLabel->setObjectName("toolsWarning");
    m_statusServerLabel->setObjectName("bridgeLabel");
    m_statusBridgeDot->setObjectName("bridgeDot");
    m_statusBridgeDot->setFixedSize(8, 8);
    m_speedLimitBtn->setObjectName("speedLimitButton");
    m_speedLimitBtn->setPopupMode(QToolButton::InstantPopup);
    m_speedLimitBtn->setCursor(Qt::PointingHandCursor);
    m_speedLimitBtn->setToolTip(tr("Küresel indirme hız sınırını değiştir"));

    QMenu *limitMenu = new QMenu(m_speedLimitBtn);
    const struct { const char *label; qint64 kbps; } presets[] = {
        { "", 0 },
        { "10 MB/s", 10240 },
        { "5 MB/s", 5120 },
        { "2 MB/s", 2048 },
        { "1 MB/s", 1024 },
        { "512 KB/s", 512 }
    };
    for (size_t i = 0; i < sizeof(presets) / sizeof(presets[0]); ++i) {
        const qint64 kbps = presets[i].kbps;
        const QString title = (kbps == 0) ? tr("Sınırsız") : QString::fromLatin1(presets[i].label);
        QAction *act = limitMenu->addAction(title);
        connect(act, &QAction::triggered, [kbps]() {
            DownloadManager::instance().setSpeedLimitKbps(kbps);
        });
    }
    limitMenu->addSeparator();
    QAction *customAct = limitMenu->addAction(tr("Özel Hız Sınırı..."));
    connect(customAct, SIGNAL(triggered()), this, SLOT(onCustomSpeedLimitTriggered()));
    m_speedLimitBtn->setMenu(limitMenu);

    statusBar()->addWidget(m_statusActiveLabel);
    statusBar()->addWidget(m_statusSpeedLabel);
    statusBar()->addWidget(m_speedLimitBtn);
    statusBar()->addPermanentWidget(m_statusToolsLabel);
    statusBar()->addPermanentWidget(m_statusBridgeDot);
    statusBar()->addPermanentWidget(m_statusServerLabel);

    m_statusSpeedLabel->setText(tr("Toplam Hız: 0 B/s"));
    onSpeedLimitChanged(DownloadManager::instance().speedLimitKbps());
    m_statusServerLabel->setText(tr("Köprü: 127.0.0.1:48213 (Aktif)"));
}

void MainWindow::onSpeedLimitChanged(qint64 kbps) {
    QString text;
    if (kbps <= 0) {
        text = tr("Hız Sınırı: Yok");
    } else if (kbps >= 1024 && (kbps % 1024 == 0)) {
        text = tr("Hız Sınırı: %1 MB/s").arg(kbps / 1024);
    } else if (kbps >= 1024) {
        text = tr("Hız Sınırı: %1 MB/s").arg(QString::number(kbps / 1024.0, 'f', 1));
    } else {
        text = tr("Hız Sınırı: %1 KB/s").arg(kbps);
    }
    m_speedLimitBtn->setText(text);
    const bool limited = (kbps > 0);
    if (m_speedLimitBtn->property("limited").toBool() != limited) {
        m_speedLimitBtn->setProperty("limited", limited);
        m_speedLimitBtn->style()->unpolish(m_speedLimitBtn);
        m_speedLimitBtn->style()->polish(m_speedLimitBtn);
    }
}

void MainWindow::onCustomSpeedLimitTriggered() {
    const int current = static_cast<int>(qBound(static_cast<qint64>(0), DownloadManager::instance().speedLimitKbps(), static_cast<qint64>(1048576)));
    bool ok = false;
    const int value = QInputDialog::getInt(
        this,
        tr("Özel Hız Sınırı"),
        tr("Maksimum toplam indirme hızı (KB/s, 0 = Sınırsız):"),
        current,
        0,
        1048576,
        256,
        &ok
    );
    if (ok) {
        DownloadManager::instance().setSpeedLimitKbps(static_cast<qint64>(value));
    }
}

bool MainWindow::matchesFilter(const DownloadItem &it) const {
    if (!m_searchText.isEmpty() && !it.m_fileName.contains(m_searchText, Qt::CaseInsensitive)) {
        return false;
    }
    switch (m_selectedCategory) {
    case 0: return true; // Tümü
    case 1: return it.isActive(); // Devam Edenler
    case 2: return (it.m_state == DownloadStatePaused); // Duraklatılanlar
    case 3: return (it.m_state == DownloadStateCompleted); // Tamamlananlar
    case 4: return (it.category() == FileCategoryImage);
    case 5: return (it.category() == FileCategoryMusic);
    case 6: return (it.category() == FileCategoryVideo);
    case 7: return (it.category() == FileCategoryPrograms);
    case 8: return (it.category() == FileCategoryDocument);
    case 9: return (it.category() == FileCategoryCompressed);
    default: return true;
    }
}

void MainWindow::onCategorySelected(int row) {
    QListWidgetItem *it = m_categoryList->item(row);
    const int id = it != NULL ? it->data(CategoryDelegate::CategoryRole).toInt() : -1;
    if (id < 0) {
        return;
    }
    m_selectedCategory = id;
    refreshTable();
}

void MainWindow::refreshTable() {
    QString selId = selectedDownloadId();
    m_downloadTable->setRowCount(0);
    m_busyIds.clear();
    const QList<DownloadItem> &items = DownloadManager::instance().items();

    for (int i = 0; i < items.size(); ++i) {
        const DownloadItem &it = items.at(i);
        if (matchesFilter(it)) {
            int row = m_downloadTable->rowCount();
            m_downloadTable->insertRow(row);
            updateTableRow(row, it);
        }
    }

    if (!selId.isEmpty()) {
        int selRow = findRowById(selId);
        if (selRow >= 0) {
            m_downloadTable->selectRow(selRow);
        }
    }
    updateBusyTimer();
    updateCategoryCounts();
    updatePageHeading();
    updateActionStates();
}

void MainWindow::updateBusyTimer() {
    if (m_busyIds.isEmpty()) {
        m_busyTimer->stop();
    } else if (!m_busyTimer->isActive()) {
        m_busyTimer->start();
    }
}

void MainWindow::setCellData(int row, int column, int role, const QVariant &value) {
    QTableWidgetItem *cell = m_downloadTable->item(row, column);
    if (cell == NULL) {
        cell = new QTableWidgetItem();
        m_downloadTable->setItem(row, column, cell);
    }
    if (cell->data(role) != value) {
        cell->setData(role, value);
    }
}

static Theme::Tone toneOf(const DownloadItem &item) {
    switch (item.m_state) {
    case DownloadStateConnecting:
    case DownloadStateDownloading: return Theme::ToneActive;
    case DownloadStatePaused: return Theme::TonePaused;
    case DownloadStateError: return Theme::ToneError;
    case DownloadStateCompleted: return Theme::ToneDone;
    case DownloadStateQueued:
    case DownloadStateCancelled: break;
    }
    return Theme::ToneQueued;
}

static QString chipText(const QString &fileName) {
    const QString ext = QFileInfo(fileName).suffix().toUpper();
    if (ext.isEmpty()) return QStringLiteral("—");
    return ext.left(4);
}

void MainWindow::setCellText(int row, int column, const QString &text, const QString &tooltip) {
    // Update in place: replacing items every tick resets hover/selection state and churns the allocator
    QTableWidgetItem *cell = m_downloadTable->item(row, column);
    if (cell == NULL) {
        cell = new QTableWidgetItem(text);
        m_downloadTable->setItem(row, column, cell);
    } else if (cell->text() != text) {
        cell->setText(text);
    }
    if (cell->toolTip() != tooltip) {
        cell->setToolTip(tooltip);
    }
}

void MainWindow::updateTableRow(int row, const DownloadItem &item) {
    setCellText(row, 0, item.m_fileName, item.m_fileName);
    setCellData(row, 0, DownloadTableDelegate::IdRole, item.m_id);
    setCellData(row, 0, DownloadTableDelegate::ExtRole, chipText(item.m_fileName));

    setCellText(row, 1, item.formattedSize());

    // Progress: drawn by the delegate. Unknown size while running: a sweeping segment instead of
    // a frozen 0%; nothing to show yet (queued, failed before any data): an empty track.
    const Theme::Tone tone = toneOf(item);
    const bool busy = item.isActive() && item.m_totalBytes <= 0 && item.progress() <= 0.0;
    const int pct = static_cast<int>(item.progress() * 100.0);
    QString pctText;
    if (!busy && (pct > 0 || item.m_state == DownloadStateCompleted || item.isActive())) {
        pctText = QString::number(pct) + "%";
    }
    setCellText(row, 2, pctText);
    setCellData(row, 2, DownloadTableDelegate::ProgressRole, busy ? -1.0 : item.progress());
    setCellData(row, 2, DownloadTableDelegate::ToneRole, static_cast<int>(tone));
    if (busy) {
        m_busyIds.insert(item.m_id);
    } else {
        m_busyIds.remove(item.m_id);
    }
    updateBusyTimer();

    setCellText(row, 3, item.formattedSpeed());
    setCellText(row, 4, item.formattedEta());

    QString statusText = item.stateString();
    QString statusTip;
    if (item.m_state == DownloadStateError && !item.m_errorMessage.isEmpty()) {
        QString shortMsg = item.m_errorMessage.section('\n', 0, 0).trimmed();
        if (shortMsg.size() > 40) {
            shortMsg = shortMsg.left(37) + "...";
        }
        statusText = tr("Hata: %1").arg(shortMsg);
        statusTip = item.m_errorMessage;
    } else if (item.isActive() && !item.m_stage.isEmpty() &&
               (item.m_kind == DownloadKindVideo || item.m_kind == DownloadKindAudio)) {
        statusText = item.m_stage;
    }
    setCellText(row, 5, statusText, statusTip);
    setCellData(row, 5, DownloadTableDelegate::ToneRole, static_cast<int>(tone));

    QString dateStr = item.m_createdAt.isValid()
        ? item.m_createdAt.toString("dd.MM.yy hh:mm")
        : QDateTime::currentDateTime().toString("dd.MM.yy hh:mm");
    setCellText(row, 6, dateStr);
}

int MainWindow::findRowById(const QString &id) const {
    for (int r = 0; r < m_downloadTable->rowCount(); ++r) {
        QTableWidgetItem *it = m_downloadTable->item(r, 0);
        if (it != NULL && it->data(Qt::UserRole).toString() == id) {
            return r;
        }
    }
    return -1;
}

QString MainWindow::selectedDownloadId() const {
    int row = m_downloadTable->currentRow();
    if (row < 0) return QString();
    QTableWidgetItem *it = m_downloadTable->item(row, 0);
    return it != NULL ? it->data(Qt::UserRole).toString() : QString();
}

void MainWindow::onNewDownloadClicked() {
    requestNewDownload();
}

void MainWindow::requestNewDownload() {
    onUrlDetected(QUrl());
}

static bool canPauseItem(const DownloadItem &it) {
    return it.m_state == DownloadStateQueued || it.isActive();
}

static bool canResumeItem(const DownloadItem &it) {
    return it.m_state == DownloadStatePaused || it.m_state == DownloadStateError ||
           it.m_state == DownloadStateCancelled;
}

static QString resumeLabel(const DownloadItem &it) {
    return it.m_state == DownloadStateError ? QObject::tr("Tekrar Dene") : QObject::tr("Devam Et");
}

void MainWindow::updateActionStates() {
    const QString id = selectedDownloadId();
    const DownloadItem *item = id.isEmpty() ? NULL : DownloadManager::instance().findItem(id);
    m_actPause->setEnabled(item != NULL && canPauseItem(*item));
    m_actResume->setEnabled(item != NULL && canResumeItem(*item));
    m_actRemove->setEnabled(item != NULL);
    m_actResume->setText(item != NULL && item->m_state == DownloadStateError ? tr("Tekrar Dene") : tr("Devam Et"));
}

void MainWindow::onPauseClicked() {
    QString id = selectedDownloadId();
    if (!id.isEmpty()) {
        DownloadManager::instance().pauseDownload(id);
    }
}

void MainWindow::onResumeClicked() {
    QString id = selectedDownloadId();
    if (!id.isEmpty()) {
        DownloadManager::instance().resumeDownload(id);
    }
}

void MainWindow::submitDownload(const DownloadItem &item, bool startImmediately) {
    const int before = DownloadManager::instance().items().size();
    const QString id = DownloadManager::instance().addDownload(item, startImmediately);
    if (id.isEmpty()) return;
    if (DownloadManager::instance().items().size() == before) {
        // addDownload returned the id of the copy that is already running
        selectRowById(id);
        statusBar()->showMessage(tr("Bu bağlantı zaten indiriliyor"), 6000);
    }
}

void MainWindow::selectRowById(const QString &id) {
    int row = findRowById(id);
    if (row < 0) {
        // The row may be hidden by the current category or the search text: show everything
        selectCategory(0);
        row = findRowById(id);
    }
    if (row < 0 && !m_searchText.isEmpty()) {
        m_searchEdit->clear();
        row = findRowById(id);
    }
    if (row >= 0) {
        m_downloadTable->selectRow(row);
        m_downloadTable->scrollToItem(m_downloadTable->item(row, 0));
    }
}

void MainWindow::showDetails(const QString &id) {
    DownloadDetailDialog *dlg = new DownloadDetailDialog(id, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void MainWindow::openDownloadedFile(const QString &id) {
    DownloadItem *item = DownloadManager::instance().findItem(id);
    if (item == NULL) return;
    const QString path = item->targetFilePath();
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, tr("Dosya Bulunamadı"),
                             tr("Dosya artık bu konumda değil (taşınmış veya silinmiş olabilir):\n%1").arg(path));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::showDownloadFolder(const QString &id) {
    DownloadItem *item = DownloadManager::instance().findItem(id);
    if (item == NULL) return;
    const QString dir = item->m_directory;
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
        QMessageBox::warning(this, tr("Klasör Bulunamadı"),
                             tr("Klasör artık mevcut değil:\n%1").arg(dir));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void MainWindow::onEnterPressed() {
    onTableDoubleClicked(m_downloadTable->currentRow(), 0);
}

void MainWindow::onRemoveClicked() {
    removeWithConfirmation(selectedDownloadId());
}

void MainWindow::removeWithConfirmation(const QString &id) {
    if (id.isEmpty()) return;

    DownloadItem *item = DownloadManager::instance().findItem(id);
    if (!item) return;

    if (item->m_state == DownloadStateCompleted) {
        QMessageBox msgBox(this);
        msgBox.setWindowTitle(tr("İndirmeyi Kaldır"));
        msgBox.setText(tr("Seçili indirme listeden kaldırılsın mı?"));
        msgBox.setInformativeText(tr("Dosyayı sabit diskinizden de tamamen silmek istiyor musunuz?"));
        msgBox.setIcon(QMessageBox::Question);

        QPushButton *btnRemoveOnly = msgBox.addButton(tr("Listeden Kaldır"), QMessageBox::ActionRole);
        QPushButton *btnDeleteFile = msgBox.addButton(tr("Dosyayı da Sil"), QMessageBox::DestructiveRole);
        QPushButton *btnCancel = msgBox.addButton(tr("İptal"), QMessageBox::RejectRole);
        Q_UNUSED(btnCancel);

        msgBox.setDefaultButton(btnRemoveOnly);
        msgBox.exec();

        // exec() ran an event loop: the item may have changed or vanished meanwhile
        if (DownloadManager::instance().findItem(id) == NULL) return;
        if (msgBox.clickedButton() == btnDeleteFile) {
            DownloadManager::instance().removeDownload(id, true);
        } else if (msgBox.clickedButton() == btnRemoveOnly) {
            DownloadManager::instance().removeDownload(id, false);
        }
    } else if (item->m_state == DownloadStateCancelled) {
        DownloadManager::instance().removeDownload(id, false);
    } else {
        // D1: Explicit confirmation naming the lost partial data (plain wording when nothing was downloaded)
        QMessageBox::StandardButton reply;
        if (item->m_receivedBytes <= 0) {
            reply = QMessageBox::question(
                this, tr("Listeden Kaldır"), tr("Listeden kaldırılsın mı?"),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        } else {
            double mb = item->m_receivedBytes / (1024.0 * 1024.0);
            QString mbStr = QString::number(mb, 'f', 1);
            reply = QMessageBox::warning(
                this, tr("Listeden Kaldır"),
                tr("Kısmen indirilen veri (%1 MB) silinecek. İndirmeyi listeden kaldırmak istediğinizden emin misiniz?").arg(mbStr),
                QMessageBox::Yes | QMessageBox::Cancel,
                QMessageBox::Cancel);
        }
        if (reply != QMessageBox::Yes) return;

        // U4: the download may have completed while the box was open: never delete a finished file
        DownloadItem *again = DownloadManager::instance().findItem(id);
        if (again == NULL) return;
        if (again->m_state == DownloadStateCompleted) {
            statusBar()->showMessage(tr("İndirme onay penceresi açıkken tamamlandı; dosya silinmedi, yalnızca listeden kaldırıldı."), 8000);
            DownloadManager::instance().removeDownload(id, false);
        } else {
            DownloadManager::instance().removeDownload(id, true);
        }
    }
}

void MainWindow::onClearCompletedClicked() {
    const QList<DownloadItem> &list = DownloadManager::instance().items();
    QStringList toRemove;
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).m_state == DownloadStateCompleted) {
            toRemove.append(list.at(i).m_id);
        }
    }

    for (int i = 0; i < toRemove.size(); ++i) {
        DownloadManager::instance().removeDownload(toRemove.at(i), false);
    }
}

void MainWindow::onSettingsClicked() {
    SettingsDialog dlg(this);
    connect(&dlg, SIGNAL(atInstallBridgeRequested()), this, SLOT(onInstallHostBridgeClicked()));
    dlg.exec();
}

void MainWindow::onInstallHostBridgeClicked() {
    const QString appDir = QApplication::applicationDirPath();
#ifdef Q_OS_WIN
    QString hostExe = appDir + "/hbdm-native-host.exe";
#else
    QString hostExe = appDir + "/hbdm-native-host";
#endif
#ifdef Q_OS_MACOS
    if (!QFile::exists(hostExe)) {
        const QStringList bundleCandidates = {
            QDir::cleanPath(appDir + "/../Helpers/hbdm-native-host"),
            QDir::cleanPath(appDir + "/../../../hbdm-native-host")
        };
        for (int i = 0; i < bundleCandidates.size(); ++i) {
            if (QFile::exists(bundleCandidates.at(i))) {
                hostExe = bundleCandidates.at(i);
                break;
            }
        }
    }
#endif
    if (QFile::exists(hostExe)) {
        const int rc = QProcess::execute(hostExe, QStringList() << "--install");
        if (rc == 0) {
            QMessageBox::information(this, tr("Başarılı"), tr("Tarayıcı native host kayıtları başarıyla yüklendi!\nChrome, Opera, Firefox, Brave ve Edge eklentileri artık hazır."));
        } else if (rc == -2) {
            QMessageBox::warning(this, tr("Uyarı"), tr("Native host çalıştırılamadı: %1").arg(hostExe));
        } else if (rc == -1) {
            QMessageBox::warning(this, tr("Uyarı"), tr("Native host kurulum sırasında çöktü."));
        } else {
            QMessageBox::warning(this, tr("Uyarı"), tr("Native host kurulumu başarısız oldu (çıkış kodu %1).").arg(rc));
        }
    } else {
        QMessageBox::warning(this, tr("Uyarı"), tr("Native host ikilisi bulunamadı: %1").arg(hostExe));
    }
}

void MainWindow::onTableDoubleClicked(int row, int column) {
    Q_UNUSED(column);
    if (row < 0) return;
    QTableWidgetItem *it = m_downloadTable->item(row, 0);
    if (it == NULL) return;

    QString id = it->data(Qt::UserRole).toString();
    DownloadItem *item = DownloadManager::instance().findItem(id);
    if (item == NULL) return;

    if (item->m_state == DownloadStateCompleted) {
        // Tamamlanmışsa dosyayı aç
        openDownloadedFile(id);
    } else {
        // İndiriliyorsa veya duraklatılmışsa detay penceresini aç
        showDetails(id);
    }
}

void MainWindow::onTableContextMenu(const QPoint &pos) {
    int row = m_downloadTable->rowAt(pos.y());
    if (row < 0) return;

    QTableWidgetItem *item0 = m_downloadTable->item(row, 0);
    if (item0 == NULL) return;
    QString id = item0->data(Qt::UserRole).toString();
    DownloadItem *item = DownloadManager::instance().findItem(id);
    if (item == NULL) return;

    const QString urlText = item->m_url.toString();
    const DownloadState state = item->m_state;

    QMenu menu(this);
    if (canPauseItem(*item)) {
        QAction *actPause = menu.addAction(tr("Duraklat"));
        connect(actPause, &QAction::triggered, [id]() { DownloadManager::instance().pauseDownload(id); });
    } else if (canResumeItem(*item)) {
        QAction *actResume = menu.addAction(resumeLabel(*item));
        connect(actResume, &QAction::triggered, [id]() { DownloadManager::instance().resumeDownload(id); });
    }

    QAction *actDetail = menu.addAction(tr("İndirme Detaylarını Göster"));
    connect(actDetail, &QAction::triggered, [this, id]() { showDetails(id); });

    menu.addSeparator();

    if (state == DownloadStateCompleted) {
        QAction *actOpen = menu.addAction(tr("Dosyayı Aç"));
        connect(actOpen, &QAction::triggered, [this, id]() { openDownloadedFile(id); });
    }

    QAction *actShowFolder = menu.addAction(tr("Klasörde Göster"));
    connect(actShowFolder, &QAction::triggered, [this, id]() { showDownloadFolder(id); });

    QAction *actCopyUrl = menu.addAction(tr("Bağlantıyı Kopyala"));
    connect(actCopyUrl, &QAction::triggered, [urlText]() {
        ClipboardWatcher::ignoreUrl(urlText);
        QApplication::clipboard()->setText(urlText);
    });

    if (state != DownloadStateCompleted) {
        QAction *actRefreshUrl = menu.addAction(tr("İndirme Adresini Güncelle..."));
        connect(actRefreshUrl, &QAction::triggered, [this, id, urlText]() {
            bool ok = false;
            const QString input = QInputDialog::getText(
                this,
                tr("İndirme Adresini Güncelle"),
                tr("Yeni indirme bağlantısını girin (mevcut ilerleme korunur):"),
                QLineEdit::Normal,
                urlText,
                &ok
            );
            if (!ok || input.trimmed().isEmpty()) {
                return;
            }
            if (DownloadManager::instance().findItem(id) == NULL) {
                return;
            }
            const QUrl newUrl(input.trimmed());
            if (DownloadManager::instance().updateDownloadUrl(id, newUrl, true)) {
                statusBar()->showMessage(tr("İndirme bağlantısı güncellendi, kaldığı yerden devam ediliyor..."), 6000);
            } else {
                QMessageBox::warning(
                    this,
                    tr("Geçersiz Bağlantı"),
                    tr("Bağlantı güncellenemedi. Lütfen geçerli bir http veya https adresi girin.")
                );
            }
        });
    }

    menu.addSeparator();
    QAction *actRemove = menu.addAction(tr("Listeden Kaldır"));
    connect(actRemove, &QAction::triggered, [this, id]() {
        removeWithConfirmation(id);
    });

    QAction *actDelete = menu.addAction(tr("Dosyayı ve Listeden Sil"));
    connect(actDelete, &QAction::triggered, [this, id]() {
        QMessageBox::StandardButton reply = QMessageBox::warning(
            this, tr("Dosyayı Sil"),
            tr("Bu indirmeyi listeden kaldırmak ve indirilen dosyayı sabit diskten tamamen silmek istediğinizden emin misiniz?"),
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel
        );
        if (reply == QMessageBox::Yes && DownloadManager::instance().findItem(id) != NULL) {
            DownloadManager::instance().removeDownload(id, true);
        }
    });

    menu.exec(m_downloadTable->viewport()->mapToGlobal(pos));
}

void MainWindow::onItemAdded(const DownloadItem &item) {
    if (matchesFilter(item)) {
        // Newest first, the same order the list has after a restart
        m_downloadTable->insertRow(0);
        updateTableRow(0, item);
        m_downloadTable->scrollToTop();
    }
    updateCategoryCounts();
    updatePageHeading();
    updateStatusBar();
    updateActionStates();
}

void MainWindow::onItemUpdated(const DownloadItem &item) {
    int row = findRowById(item.m_id);
    bool match = matchesFilter(item);

    if (row >= 0) {
        if (!match) {
            m_downloadTable->removeRow(row);
            m_busyIds.remove(item.m_id);
            updateBusyTimer();
        } else {
            updateTableRow(row, item);
        }
    } else {
        if (match) {
            m_downloadTable->insertRow(0);
            updateTableRow(0, item);
        }
    }

    updateCategoryCounts();
    updatePageHeading();
    updateStatusBar();
    if (item.m_id == selectedDownloadId()) {
        updateActionStates();
    }
}

void MainWindow::updateStatusBar() {
    int active = DownloadManager::instance().activeCount();
    m_statusActiveLabel->setText(tr("%n etkin indirme", "", active));

    double totalSpeed = 0.0;
    const QList<DownloadItem> &list = DownloadManager::instance().items();
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).isActive()) {
            totalSpeed += list.at(i).m_speed;
        }
    }

    QString speedStr;
    if (totalSpeed < 1024) speedStr = QString::number(totalSpeed, 'f', 0) + " B/s";
    else if (totalSpeed < 1024 * 1024) speedStr = QString::number(totalSpeed / 1024.0, 'f', 1) + " KB/s";
    else speedStr = QString::number(totalSpeed / (1024.0 * 1024.0), 'f', 2) + " MB/s";

    m_statusSpeedLabel->setText(tr("Toplam Hız: %1").arg(speedStr));
}

void MainWindow::onItemRemoved(const QString &id) {
    int row = findRowById(id);
    if (row >= 0) {
        m_downloadTable->removeRow(row);
    }
    m_busyIds.remove(id);
    updateBusyTimer();
    updateCategoryCounts();
    updatePageHeading();
    updateStatusBar();
    updateActionStates();
}

void MainWindow::onUrlDetected(const QUrl &url) {
    // Never open a dialog from inside the caller's stack (socket lambda, clipboard signal):
    // queue the URL and let processUrlQueue() run from the event loop.
    // An empty QUrl stands for a blank "new download" dialog; identical entries are not queued twice.
    if (!m_pendingUrls.contains(url)) {
        m_pendingUrls.enqueue(url);
    }
    if (!m_dialogOpen) {
        QTimer::singleShot(0, this, SLOT(processUrlQueue()));
    }
}

void MainWindow::processUrlQueue() {
    if (m_dialogOpen) return;
    m_dialogOpen = true;
    // Stop opening dialogs once the application is quitting (exit() only ends the loops running now)
    while (!m_pendingUrls.isEmpty() && !QCoreApplication::instance()->property("hbdmQuitting").toBool()) {
        const QUrl url = m_pendingUrls.dequeue();
        NewDownloadDialog dlg(url, this);
        if (!isVisible()) {
            MacPlatform::activateApplication();
            QTimer::singleShot(0, &dlg, [&dlg]() {
                dlg.raise();
                dlg.activateWindow();
            });
        }
        if (dlg.exec() == QDialog::Accepted) {
            submitDownload(dlg.downloadItem(), dlg.shouldStartImmediately());
        }
        // U3: a cancelled dialog must not block the same clipboard URL forever
        ClipboardWatcher::resetLastUrl();
    }
    m_dialogOpen = false;
    if (!isVisible()) {
        syncDockIconVisibility();
    }
}

void MainWindow::restoreAndActivate() {
    MacPlatform::setDockIconVisible(true);
    show();
    showNormal();
    MacPlatform::activateApplication();
    activateWindow();
    raise();
}

void MainWindow::syncDockIconVisibility() {
#ifdef Q_OS_MACOS
    if (QCoreApplication::instance()->property("hbdmQuitting").toBool()) {
        return;
    }
    const bool shouldShowDock = isVisible() ||
                                !QSystemTrayIcon::isSystemTrayAvailable() ||
                                !DownloadManager::instance().hideDockIcon();
    MacPlatform::setDockIconVisible(shouldShowDock);
    if (shouldShowDock && isVisible()) {
        MacPlatform::activateApplication();
    }
#endif
}

void MainWindow::showEvent(QShowEvent *event) {
    MacPlatform::setDockIconVisible(true);
    QMainWindow::showEvent(event);
}

void MainWindow::onQuitTriggered() {
    if (DownloadManager::instance().activeCount() > 0) {
        int ret = QMessageBox::question(
            this, tr("Çıkış Onayı"),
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

void MainWindow::closeEvent(QCloseEvent *event) {
    saveWindowState();
    if (QCoreApplication::instance()->property("hbdmQuitting").toBool()) {
        event->accept();
        return;
    }
    if (qApp->isSavingSession()) {
        DownloadManager::instance().pauseAll();
        event->accept();
        QCoreApplication::instance()->setProperty("hbdmQuitting", true);
        QCoreApplication::exit(0);
        return;
    }

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        // Sistem tepsisi varsa pencereyi gizle, arka planda çalışmaya devam et
        hide();
        event->ignore();
        emit atHiddenToTray();
        QTimer::singleShot(0, this, SLOT(syncDockIconVisibility()));
    } else {
        // Sistem tepsisi yoksa kapatma uygulamadan çıkış anlamına gelir
        if (DownloadManager::instance().activeCount() > 0) {
            int ret = QMessageBox::question(
                this, tr("Çıkış Onayı"),
                tr("Aktif indirmeler devam ediyor. Uygulamadan çıkmak istediğinizden emin misiniz?"),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No
            );
            if (ret != QMessageBox::Yes) {
                event->ignore();
                return;
            }
        }
        DownloadManager::instance().pauseAll();
        event->accept();
        QCoreApplication::instance()->setProperty("hbdmQuitting", true);
        QCoreApplication::exit(0);  // quit() may be refused by closeEvent in Qt 6
    }
}
