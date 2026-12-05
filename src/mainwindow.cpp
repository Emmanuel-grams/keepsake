#include "mainwindow.h"

#include <QtGui/qpa/qplatformwindow_p.h>

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QDesktopServices>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <memory>

#include "access.h"
#include "crypto.h"
#include "detailpanel.h"
#include "dialogs.h"
#include "history.h"
#include "historymodel.h"
#include "i18n.h"
#include "keymap.h"
#include "motion.h"
#include "motionfx.h"
#include "picturereader.h"
#include "pinkeys.h"
#include "quicklist.h"
#include "rowdelegate.h"
#include "screentext.h"
#include "sensitive.h"
#include "settings.h"
#include "settingsdialog.h"
#include "snippets.h"
#include "theme.h"
#include "transfer.h"
#include <QEventLoop>
#include "watcher.h"
#include "widgets.h"
#include "winrt.h"
#include "welcome.h"
#include "whatsnew.h"
#include "winsys.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

using theme::t;

namespace {
QString countText(int n) { return n == 1 ? tx("1 item") : tx("%1 items").arg(QLocale().toString(n)); }

QToolButton* statusButton(const QString& icon, const QString& text, const QString& name, const QString& keys = {}) {
    auto* b = new QToolButton;
    b->setObjectName("statusButton");
    if (!icon.isEmpty()) b->setIcon(theme::icon(icon, theme::Tint::Dim));
    b->setIconSize(QSize(14, 14));
    b->setText(text);
    b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    b->setToolTip(theme::tip(name, keys));
    b->setAccessibleName(name);
    b->setFixedHeight(22);
    if (text.isEmpty()) b->setFixedWidth(28);
    return b;
}

// Windows' close button: red under the pointer, with a white cross
class WindowClose : public QToolButton {
public:
    WindowClose() {
        setToolTip(tx("Close"));
        setAccessibleName(tx("Close"));
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent* e) override {
        QToolButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        theme::paintIcon(&p, QRectF(width() / 2.0 - 5, height() / 2.0 - 5, 10, 10), "x", underMouse() ? QColor(Qt::white) : t().text2);
    }
};

QString documents() { return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation); }
}  // namespace

namespace {
constexpr int FREE_TRIES = 5, ERASE_AFTER = 10;

// after the fifth wrong password in a row: 30 seconds, then twice as long each time, up to 15 minutes
void countWrongTry() {
    Settings& s = settings();
    s.wrongTries += 1;
    if (s.wrongTries >= FREE_TRIES) s.triesAgainAt = QDateTime::currentMSecsSinceEpoch() + qMin<qint64>(30000LL << qMin(s.wrongTries - FREE_TRIES, 5), 15 * 60000);
    s.save();
}

QString waitText() {
    const qint64 left = settings().triesAgainAt - QDateTime::currentMSecsSinceEpoch();
    if (left <= 0) return {};
    const int sec = int((left + 999) / 1000);
    const QString in = sec < 60 ? (sec == 1 ? tx("1 second") : tx("%1 seconds").arg(sec)) : (sec <= 60 ? tx("1 minute") : tx("%1 minutes").arg((sec + 59) / 60));
    return tx("Too many wrong passwords. Try again in %1.").arg(in);
}
}  // namespace

// ---------------------------------------------------------------- building
MainWindow::MainWindow(History* history, Watcher* watcher, Host* host) : history_(history), watcher_(watcher), host_(host) {
    clearCopiedFiles();  // what was copied as files before a crash
    setObjectName("mainWindow");
    setWindowTitle("Keepsake");
    setAcceptDrops(true);
    setMinimumSize(470, 340);
    model_ = new HistoryModel(history_, this);
    delegate_ = new RowDelegate(model_, this);
    reader_ = new PictureReader(history_, this);
    folder_ = documents();

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    topPad_ = new QWidget;  // a maximised window reaches a little beyond the screen
    topPad_->setObjectName("toolbar");
    topPad_->setAttribute(Qt::WA_StyledBackground);
    topPad_->setFixedHeight(0);
    v->addWidget(topPad_);
    v->addWidget(buildTop());

    pages_ = new QStackedWidget;
    pages_->addWidget(buildHistoryPage());
    settings_ = new SettingsPage(history_, host_);
    pages_->addWidget(settings_);
    news_ = new WhatsNewPage;
    pages_->addWidget(news_);
    connect(news_, &WhatsNewPage::tryIt, this, [this](whatsnew::Try what) {
        switch (what) {
        case whatsnew::Try::Rules: openSettings(SettingsPage::Kept); break;
        case whatsnew::Try::FindSetting:
            openSettings(SettingsPage::General);
            settings_->findSetting();
            break;
        case whatsnew::Try::DesktopIcon:
            openSettings(SettingsPage::General);
            settings_->showDesktopIcon();
            break;
        case whatsnew::Try::Colour:
            closeSettings();
            pickColor(From::Window);
            break;
        case whatsnew::Try::Windows:
            closeSettings();
            importWindowsHistory();
            break;
        case whatsnew::Try::Nothing: break;
        }
    });
    pages_->addWidget(buildLockPage());
    openingPage_ = new QWidget;
    openingPage_->setObjectName("content");
    openingPage_->setAttribute(Qt::WA_StyledBackground);
    auto* ov = new QVBoxLayout(openingPage_);
    opening_ = new EmptyState("clipboard", tx("Opening your history…"), {});
    failed_ = new EmptyState("error", tx("Your history can't be opened"), {}, tx("Start a new history…"));
    ov->addWidget(opening_);
    ov->addWidget(failed_);
    failed_->hide();
    pages_->addWidget(openingPage_);
    welcome_ = new Welcome;
    pages_->addWidget(welcome_);
    pages_->setCurrentWidget(openingPage_);
    v->addWidget(pages_, 1);
    v->addWidget(buildStatus());

    busy_ = new motion::BusyLine(this);
    busy_->setFixedHeight(2);
    toast_ = new Toast(pages_);
    drop_ = new motion::DropCover(pages_);

    connect(failed_, &EmptyState::clicked, this, [this] {
        if (confirm(this, tx("Start a new history?"), tx("The file that can't be opened is kept in Keepsake's folder, in case it can be read later. A new, empty history begins."),
                    tx("Start a new history")))
            history_->startOver();
    });
    connect(settings_, &SettingsPage::back, this, &MainWindow::closeSettings);
    connect(settings_, &SettingsPage::changed, this, &MainWindow::applySettings);
    connect(settings_, &SettingsPage::message, this, [this](const QString& text, const QString& icon) { say(text, icon); });
    connect(settings_, &SettingsPage::messageWithAction, this,
            [this](const QString& text, const QString& icon, const QString& action, const std::function<void()>& f) { say(text, icon, action, f); });
    connect(settings_, &SettingsPage::clearRequested, this, [this] { clearHistory(true); });
    connect(settings_, &SettingsPage::eraseAllRequested, this, [this] { clearHistory(false); });
    connect(settings_, &SettingsPage::openSealedRequested, this, &MainWindow::openSealed);
    connect(settings_, &SettingsPage::checkRequested, this, [this] { checkUpdates(true); });
    connect(settings_, &SettingsPage::installRequested, this, &MainWindow::installUpdate);
    connect(settings_, &SettingsPage::backupRequested, this, [this] { backUp(true); });
    connect(settings_, &SettingsPage::restoreRequested, this, &MainWindow::restoreBackup);
    connect(settings_, &SettingsPage::reportRequested, this, [this] { reportProblem(); });
    connect(settings_, &SettingsPage::whatsNewRequested, this, &MainWindow::openWhatsNew);
    connect(settings_, &SettingsPage::restartRequested, this, &MainWindow::restart);
    connect(settings_, &SettingsPage::changed, this, [this] {
        if (welcome_) welcome_->refresh(history_->hasPassword());
    });
    connect(welcome_, &Welcome::passwordRequested, this, [this] { settings_->setPassword(); });
    connect(welcome_, &Welcome::done, this, &MainWindow::welcomeDone);
    connect(welcome_, &Welcome::windowsHistoryRequested, this, &MainWindow::importWindowsHistory);
    connect(welcome_, &Welcome::backupRequested, this, [this] {
        if (portable() && !history_->hasPassword()) return say(tx("Set a password first: a portable Keepsake needs one."), "lock");
        welcomeDone();
        openSettings(SettingsPage::Backups);
        QTimer::singleShot(motion::on() ? 300 : 0, this, [this] { settings_->setUpBackups(); });
    });
    // backups, when they're on: looked at every half hour, and soon after the history opens
    backupTimer_.setInterval(30 * 60 * 1000);
    connect(&backupTimer_, &QTimer::timeout, this, &MainWindow::backupIfDue);
    backupTimer_.start();

    connect(history_, &History::stateChanged, this, &MainWindow::stateChanged);
    connect(history_, &History::unlockFailed, this, &MainWindow::wrongPassword);
    connect(history_, &History::failed, this, [this](const QString& why) { say(why, "error"); });
    connect(history_, &History::inserted, this, [this] {
        statusLater_.start();
        if (!list_->currentIndex().isValid() && model_->rowCount()) select(0);
    });
    connect(history_, &History::removed, this, [this] { statusLater_.start(); });
    connect(history_, &History::reset, this, [this] { statusLater_.start(); });
    connect(history_, &History::changed, this, [this](quint64 id) {
        if (detail_->entry() && detail_->entry()->id == id) detail_->refresh();
        statusLater_.start();
    });
    connect(model_, &QAbstractItemModel::modelReset, this, [this] {
        const int row = model_->rowOf(keep_);
        select(row >= 0 ? row : 0);
        updateEmpty();
    });
    connect(model_, &QAbstractItemModel::rowsInserted, this, &MainWindow::updateEmpty);
    connect(model_, &QAbstractItemModel::rowsRemoved, this, [this] {
        updateEmpty();
        if (!list_->currentIndex().isValid() && model_->rowCount()) select(0);
        if (!model_->rowCount()) detail_->showEntry(nullptr);
    });

    pausedTick_.setInterval(15000);  // the minutes left, while it's paused for a while
    connect(&pausedTick_, &QTimer::timeout, this, &MainWindow::updateStatus);
    connect(watcher_, &Watcher::pausedChanged, this, [this] {
        if (watcher_->pausedUntil()) pausedTick_.start();
        else pausedTick_.stop();
        updateStatus();
        updateEmpty();
    });
    connect(watcher_, &Watcher::left, this, [this](const QString& why) {
        if (isVisible() && isActiveWindow()) say(why, "shield");
    });

    connect(host_, &Host::hotkeyPressed, this, &MainWindow::summon);
    connect(host_, &Host::nextPressed, this, &MainWindow::pasteNext);
    connect(host_, &Host::quickPressed, this, &MainWindow::showQuickList);
    // pinned items' own keys: from the start, and as items are unpinned, deleted or brought back
    connect(host_, &Host::pinPressed, this, &MainWindow::pinKeyPressed);
    for (quint64 id : pinkeys::all()) host_->setPinHotkey(id, pinkeys::of(id));
    connect(history_, &History::stateChanged, this, &MainWindow::syncPinKeys);
    connect(history_, &History::inserted, this, &MainWindow::syncPinKeys);
    connect(history_, &History::removed, this, &MainWindow::syncPinKeys);
    connect(history_, &History::reset, this, &MainWindow::syncPinKeys);
    connect(history_, &History::changed, this, [this](quint64 id) {
        if (settings().pinKeys.contains(id)) syncPinKeys();
    });
    connect(host_, &Host::sessionLocked, this, [this] {
        if (settings().lockWithWindows) lockNow();
    });
    connect(host_, &Host::quitRequested, this, &MainWindow::quit);
    connect(host_, &Host::handed, this, &MainWindow::runCommands);
    host_->setCheck([this](const QStringList& args) { return checkCommands(args); });

    wait_.setInterval(1000);
    connect(&wait_, &QTimer::timeout, this, &MainWindow::showWait);
    autoLock_.setSingleShot(true);
    connect(&autoLock_, &QTimer::timeout, this, [this] {
        if (!isActiveWindow()) lockNow();
    });
    numbersLater_.setSingleShot(true);
    numbersLater_.setInterval(400);  // only when Ctrl is held, not for every Ctrl+C
    connect(&numbersLater_, &QTimer::timeout, this, [this] { showNumbers(true); });
    if (update::enabled()) {  // a look a minute after it starts, and then once a day at most (checkUpdates says when it's time)
        QTimer::singleShot(60000, this, [this] {
            update::clearDownloads();  // the installer that brought this version, and any not used
            checkUpdates(false);
        });
        updateTimer_.setInterval(6 * 3600 * 1000);
        connect(&updateTimer_, &QTimer::timeout, this, [this] { checkUpdates(false); });
        updateTimer_.start();
    }
    keysAgain_.setInterval(30000);
    connect(&keysAgain_, &QTimer::timeout, this, [this] {
        bool all = true;
        if (!host_->hotkeyWorks()) all = host_->setHotkey(host_->hotkey()) && all;
        if (!host_->textHotkeyWorks()) all = host_->setTextHotkey(host_->textHotkey()) && all;
        if (!host_->quickHotkeyWorks()) all = host_->setQuickHotkey(host_->quickHotkey()) && all;
        if (all) keysAgain_.stop();
        updateStatus();
    });
    if (!host_->hotkeyWorks() || !host_->textHotkeyWorks() || !host_->quickHotkeyWorks()) keysAgain_.start();
    statusLater_.setSingleShot(true);
    statusLater_.setInterval(0);
    connect(&statusLater_, &QTimer::timeout, this, &MainWindow::updateStatus);
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] {
        winsys::frame(this, t().dark);
        update();
    });

    buildShortcuts();
    buildTray();
    picker_ = new ScreenPicker(this);
    note_ = new ScreenNote;
    connect(this, &QObject::destroyed, note_.data(), &QObject::deleteLater);
    copyNote_ = new ScreenNote;
    copyNote_->setWindowFlag(Qt::WindowTransparentForInput);  // never in the way of the next click
    connect(this, &QObject::destroyed, copyNote_.data(), &QObject::deleteLater);
    connect(watcher_, &Watcher::kept, this, &MainWindow::noteCopy);
    connect(host_, &Host::textPressed, this, [this] { copyFromScreen(From::Shortcut); });

    if (!settings().geometry.isEmpty() && restoreGeometry(settings().geometry)) {
        // it was where it was
    } else {
        resize(900, 620);
        if (const QScreen* s = QGuiApplication::primaryScreen()) move(s->availableGeometry().center() - rect().center());
    }
    stateChanged();
    updateStatus();
}

QWidget* MainWindow::buildTop() {
    top_ = new QWidget;
    top_->setObjectName("toolbar");
    top_->setAttribute(Qt::WA_StyledBackground);
    top_->setFixedHeight(theme::H_TITLE);
    auto* h = new QHBoxLayout(top_);
    h->setContentsMargins(12, 0, 0, 0);
    h->setSpacing(0);

    searchRow_ = new QWidget;
    auto* sh = new QHBoxLayout(searchRow_);
    sh->setContentsMargins(0, 0, 0, 0);
    sh->setSpacing(theme::S2);
    search_ = new SearchField(tx("Search what you copied"));
    search_->setMinimumWidth(150);
    search_->setMaximumWidth(420);
    search_->setAccessibleName(tx("Search the history"));
    search_->installEventFilter(this);
    sh->addWidget(search_, 1);
    screen_ = new QPushButton(theme::icon("screen_text"), tx("Copy from screen"));
    screen_->setAccessibleName(tx("Copy text from the screen"));
    sh->addWidget(screen_);
    import_ = new QPushButton(theme::icon("import"), tx("Import…"));
    import_->setAccessibleName(tx("Import"));
    export_ = new QPushButton(theme::icon("export"), tx("Export…"));
    export_->setAccessibleName(tx("Export"));
    sh->addWidget(import_);
    sh->addWidget(export_);
    sh->addStretch(1);  // moves the window
    h->addWidget(searchRow_, 1);
    searchLater_.setSingleShot(true);
    searchLater_.setInterval(70);
    connect(&searchLater_, &QTimer::timeout, this, &MainWindow::searchNow);
    connect(search_, &QLineEdit::textChanged, this, [this] {
        // a search takes about 5 ms per thousand items: past a few thousand, typing goes ahead of it
        if (search_->hasFocus() && history_->items().size() > 4000) searchLater_.start();
        else searchNow();
    });
    connect(screen_, &QPushButton::clicked, this, [this] { copyFromScreen(From::Window); });
    connect(import_, &QPushButton::clicked, this, &MainWindow::chooseImport);
    connect(export_, &QPushButton::clicked, this, [this] { exportHistory(); });

    settingsHead_ = new QWidget;
    auto* gh = new QHBoxLayout(settingsHead_);
    gh->setContentsMargins(0, 0, 0, 0);
    gh->setSpacing(theme::S1);
    back_ = theme::iconButton("left", {}, 14);
    back_->setAccessibleName(tx("Back to the history"));
    back_->setFixedSize(32, 30);
    settingsTitle_ = theme::label(tx("Settings"), theme::Type::Subtitle);
    gh->addWidget(back_);
    gh->addWidget(settingsTitle_);
    gh->addStretch(1);
    settingsHead_->hide();
    h->addWidget(settingsHead_, 1);
    connect(back_, &QToolButton::clicked, this, &MainWindow::closeSettings);

    h->addSpacing(theme::S2);
    min_ = theme::iconButton("min", tx("Minimize"), 10);
    max_ = theme::iconButton("max", {}, 10);  // Windows shows its snap layouts instead of a tooltip
    max_->setAccessibleName(tx("Maximize"));
    close_ = new WindowClose;
    for (auto* b : {min_, max_, close_}) {
        b->setObjectName(b == close_ ? "captionClose" : "caption");
        b->setFixedSize(46, theme::H_TITLE);
        b->setFocusPolicy(Qt::NoFocus);
        h->addWidget(b, 0, Qt::AlignTop);
    }
    connect(min_, &QToolButton::clicked, this, &QWidget::showMinimized);
    connect(max_, &QToolButton::clicked, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(close_, &QToolButton::clicked, this, &QWidget::close);
    return top_;
}

QWidget* MainWindow::buildChips() {
    chipsRow_ = new QWidget;
    chipsRow_->setObjectName("toolbar");
    chipsRow_->setAttribute(Qt::WA_StyledBackground);
    chipsRow_->setFixedHeight(38);
    auto* h = new QHBoxLayout(chipsRow_);
    h->setContentsMargins(12, 2, 12, 10);
    h->setSpacing(6);
    struct Chip {
        const char* text;
        HistoryModel::Filter filter;
        const char* tip;
    };
    const Chip list[] = {{"All", HistoryModel::All, "Everything you copied"},
                         {"Text", HistoryModel::Text, "Text, with or without formatting"},
                         {"Links", HistoryModel::Links, "Web addresses and e-mail addresses"},
                         {"Pictures", HistoryModel::Pictures, "Screenshots and copied pictures"},
                         {"Files", HistoryModel::Files, "Files and folders copied in File Explorer"},
                         {"Colours", HistoryModel::Colors, "Colour values such as #ff7a3d"},
                         {"Pinned", HistoryModel::Pinned, "Pinned items stay until you unpin them"},
                         {"Snippets", HistoryModel::Snippets, "Text you saved to use again, with a name. Ctrl+N makes one."}};
    auto* group = new QButtonGroup(this);
    group->setExclusive(true);
    for (const Chip& c : list) {
        auto* b = new QToolButton;
        b->setObjectName("chip");
        b->setCheckable(true);
        b->setText(tx(c.text));
        b->setToolTip(tx(c.tip));
        b->setAccessibleName(tx("Show: %1").arg(tx(c.text)));
        b->setFixedHeight(24);
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);  // whole, or behind "More"
        group->addButton(b, int(c.filter));
        chips_ << b;
        h->addWidget(b);
    }
    chips_.first()->setChecked(true);
    moreChips_ = new QToolButton;
    moreChips_->setObjectName("chip");
    moreChips_->setIcon(theme::icon("more", theme::Tint::Dim));
    moreChips_->setIconSize(QSize(14, 14));
    moreChips_->setFixedSize(32, 24);
    moreChips_->setToolTip(tx("More kinds"));
    moreChips_->setAccessibleName(tx("More kinds"));
    moreChips_->hide();
    h->addWidget(moreChips_);
    connect(moreChips_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        for (QToolButton* b : std::as_const(hiddenChips_)) m.addAction(b->text(), b, &QToolButton::click);
        m.exec(moreChips_->mapToGlobal(QPoint(0, moreChips_->height() + 4)));
    });
    chipsRow_->installEventFilter(this);
    h->addStretch(1);
    filterBtn_ = new QToolButton;
    filterBtn_->setObjectName("chip");
    filterBtn_->setCheckable(true);
    filterBtn_->setIcon(theme::icon("filter", theme::Tint::Dim));
    filterBtn_->setIconSize(QSize(14, 14));
    filterBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    filterBtn_->setFixedHeight(24);
    filterBtn_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    h->addWidget(filterBtn_);
    connect(filterBtn_, &QToolButton::clicked, this, &MainWindow::filterMenu);
    updateFilterButton();
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        model_->setFilter(HistoryModel::Filter(id));
        fitChips();  // the chosen kind shows, even if it was behind "More"
        select(0);
        updateEmpty();
        updateStatus();
    });
    return chipsRow_;
}

QWidget* MainWindow::buildHistoryPage() {
    historyPage_ = new QWidget;
    auto* h = new QHBoxLayout(historyPage_);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* left = new QWidget;
    left->setObjectName("content");
    left->setAttribute(Qt::WA_StyledBackground);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(0);
    lv->addWidget(buildChips());
    whatsNew_ = new WhatsNew;
    whatsNew_->hide();
    connect(whatsNew_, &WhatsNew::done, this, [this] {
        WhatsNew::seen();
        whatsNew_->hide();
        list_->setFocus();
    });
    connect(whatsNew_, &WhatsNew::more, this, [this] {  // read in full: the card has said its part
        WhatsNew::seen();
        whatsNew_->hide();
        openWhatsNew();
    });
    lv->addWidget(whatsNew_);

    list_ = new QListView;
    list_->setObjectName("history");
    list_->setModel(model_);
    list_->setItemDelegate(delegate_);
    list_->setUniformItemSizes(true);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->verticalScrollBar()->setSingleStep(RowDelegate::HEIGHT / 2);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setMouseTracking(true);
    list_->viewport()->setAttribute(Qt::WA_Hover);
    list_->viewport()->installEventFilter(this);
    list_->installEventFilter(this);
    list_->setContextMenuPolicy(Qt::CustomContextMenu);
    list_->setAccessibleName(tx("History"));
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setDragEnabled(true);  // out into other apps, as what they hold
    list_->setDragDropMode(QAbstractItemView::DragOnly);
    list_->setDefaultDropAction(Qt::CopyAction);
    connect(list_, &QListView::doubleClicked, this, [this](const QModelIndex& i) { pick(model_->at(i.row())); });
    connect(list_, &QListView::customContextMenuRequested, this, &MainWindow::listMenu);
    connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& i) {
        const EntryPtr e = model_->at(i.row());
        if (e) keep_ = e->id;
        detail_->showEntry(e);
    });
    connect(delegate_, &RowDelegate::pinClicked, this, [this](quint64 id) {
        if (const EntryPtr e = history_->find(id)) history_->setPinned({id}, !e->pinned());
    });
    connect(delegate_, &RowDelegate::deleteClicked, this, [this](quint64 id) { deleteIds({id}); });

    empty_ = new EmptyState("clipboard", tx("Nothing copied yet"), {}, tx("Import…"));
    connect(empty_, &EmptyState::clicked, this, &MainWindow::chooseImport);
    noResults_ = new EmptyState("search", tx("Nothing found"), {});
    listStack_ = new QStackedWidget;
    listStack_->addWidget(list_);
    listStack_->addWidget(empty_);
    listStack_->addWidget(noResults_);
    lv->addWidget(listStack_, 1);
    h->addWidget(left, 1);

    detail_ = new DetailPanel(history_);
    h->addWidget(detail_);
    connect(detail_, &DetailPanel::copyRequested, this, [this](bool plain) { pick(detail_->entry(), plain); });
    connect(detail_, &DetailPanel::pinRequested, this, [this] {
        if (const EntryPtr e = detail_->entry()) history_->setPinned({e->id}, !e->pinned());
    });
    connect(detail_, &DetailPanel::deleteRequested, this, [this] {
        if (const EntryPtr e = detail_->entry()) deleteIds({e->id});
    });
    connect(detail_, &DetailPanel::hideRequested, this, [this] { showDetails(false); });
    connect(detail_, &DetailPanel::editRequested, this, &MainWindow::editChosen);
    connect(detail_, &DetailPanel::tagsRequested, this, &MainWindow::tagChosen);
    connect(detail_, &DetailPanel::textRequested, this, [this] { readText(detail_->entry()); });
    return historyPage_;
}

QWidget* MainWindow::buildLockPage() {
    lockPage_ = new QWidget;
    lockPage_->setObjectName("lockScreen");
    lockPage_->setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(lockPage_);
    outer->setContentsMargins(theme::S6, theme::S6, theme::S6, theme::S6);
    outer->addStretch(2);
    auto* box = new QWidget;
    box->setFixedWidth(340);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(theme::S2);
    auto* icon = new QToolButton;
    icon->setIcon(theme::icon("lock", theme::Tint::Dim));
    icon->setIconSize(QSize(32, 32));
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    icon->setFocusPolicy(Qt::NoFocus);
    icon->setProperty("picture", true);
    v->addWidget(icon, 0, Qt::AlignHCenter);
    auto* title = theme::label(tx("Keepsake is locked"), theme::Type::Subtitle);
    title->setAlignment(Qt::AlignCenter);
    v->addWidget(title);
    lockText_ = theme::label(tx("Enter your password to see your history. What you copy is still recorded."), theme::Type::Body, "dim");
    lockText_->setAlignment(Qt::AlignCenter);
    lockText_->setWordWrap(true);
    theme::balance(lockText_);
    v->addWidget(lockText_);
    v->addSpacing(theme::S2);
    lockField_ = new QLineEdit;
    lockField_->setEchoMode(QLineEdit::Password);
    lockField_->setPlaceholderText(tx("Password"));
    lockField_->setAccessibleName(tx("Password"));
    lockField_->setFixedHeight(theme::H_CONTROL + 2);
    auto* eye = lockField_->addAction(theme::icon("eye", theme::Tint::Dim), QLineEdit::TrailingPosition);
    eye->setToolTip(tx("Show the password"));
    eye->setText(eye->toolTip());  // its name, for screen readers
    connect(eye, &QAction::triggered, this, [this, eye] {
        const bool show = lockField_->echoMode() == QLineEdit::Password;
        lockField_->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
        eye->setIcon(theme::icon(show ? "eye_off" : "eye", theme::Tint::Dim));
        eye->setToolTip(show ? tx("Hide the password") : tx("Show the password"));
        eye->setText(eye->toolTip());
    });
    v->addWidget(lockField_);
    lockError_ = theme::label({}, theme::Type::Body, nullptr);
    lockError_->setProperty("role", "bad");
    lockError_->setWordWrap(true);
    lockError_->hide();
    v->addWidget(lockError_);
    unlock_ = new QPushButton(tx("Unlock"));
    unlock_->setProperty("accent", true);
    unlock_->setFixedHeight(theme::H_CONTROL + 2);
    v->addWidget(unlock_);
    hello_ = new QPushButton(theme::icon("fingerprint"), tx("Unlock with Windows Hello"));
    hello_->setFixedHeight(theme::H_CONTROL + 2);
    hello_->setToolTip(tx("Your face, fingerprint or PIN"));
    hello_->hide();
    v->addWidget(hello_);
    forgot_ = new QPushButton(tx("Forgot the password?"));
    forgot_->setProperty("kind", "link");
    v->addWidget(forgot_, 0, Qt::AlignHCenter);
    outer->addWidget(box, 0, Qt::AlignHCenter);
    outer->addStretch(3);
    connect(lockField_, &QLineEdit::returnPressed, this, &MainWindow::tryUnlock);
    connect(unlock_, &QPushButton::clicked, this, &MainWindow::tryUnlock);
    connect(forgot_, &QPushButton::clicked, this, &MainWindow::forgotPassword);
    connect(hello_, &QPushButton::clicked, this, &MainWindow::helloUnlock);
    return lockPage_;
}

QWidget* MainWindow::buildStatus() {
    status_ = new QWidget;
    status_->setObjectName("statusBar");
    status_->setAttribute(Qt::WA_StyledBackground);
    status_->setFixedHeight(theme::H_STATUS + 1);
    auto* h = new QHBoxLayout(status_);
    h->setContentsMargins(6, 1, 6, 0);
    h->setSpacing(2);
    recording_ = statusButton("record", tx("Recording"), tx("Pause recording"));
    h->addWidget(recording_);
    hint_ = new QLabel;
    hint_->setObjectName("statusText");
    h->addSpacing(theme::S1);
    h->addWidget(hint_);
    h->addStretch(1);
    count_ = statusButton({}, {}, tx("Show everything"));
    count_->setFixedWidth(QWIDGETSIZE_MAX);
    count_->setMinimumWidth(0);
    count_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    secure_ = statusButton("shield", tx("Encrypted"), tx("Privacy and security"));
    lockBtn_ = statusButton("lock", {}, tx("Lock"));
    detailsBtn_ = statusButton("panel_right", {}, tx("Details"));
    detailsBtn_->setCheckable(true);
    detailsBtn_->setChecked(settings().details);
    settingsBtn_ = statusButton("settings", {}, tx("Settings"));
    more_ = statusButton("more", {}, tx("More"));
    for (auto* b : {count_, secure_, lockBtn_, detailsBtn_, settingsBtn_, more_}) h->addWidget(b);

    connect(recording_, &QToolButton::clicked, this, [this] {
        if (watcher_->paused()) watcher_->setPaused(false);
        else pauseMenuAt(recording_->mapToGlobal(QPoint(0, 0)));
    });
    connect(count_, &QToolButton::clicked, this, [this] {
        search_->clear();
        setNarrow({}, {}, -1);
        chips_.first()->click();
    });
    connect(secure_, &QToolButton::clicked, this, [this] { openSettings(SettingsPage::Privacy); });
    connect(lockBtn_, &QToolButton::clicked, this, &MainWindow::lockNow);
    connect(detailsBtn_, &QToolButton::toggled, this, &MainWindow::showDetails);
    connect(settingsBtn_, &QToolButton::clicked, this, [this] {
        pages_->currentWidget() == settings_ ? closeSettings() : openSettings();
    });
    connect(more_, &QToolButton::clicked, this, [this] {
        QMenu m(this);
        buildMenu(&m, false);
        const QSize s = m.sizeHint();
        const QPoint at = more_->mapToGlobal(QPoint(more_->width() - s.width(), -s.height() - 4));
        m.exec(at);
    });
    return status_;
}

void MainWindow::buildMenu(QMenu* m, bool tray) {
    const bool ok = ready();
    if (tray) {
        m->addAction(theme::icon("clipboard"), tx("Open Keepsake"), this, &MainWindow::showFromTray);
        m->addSeparator();
    }
    if (!form_.isEmpty()) {
        m->addAction(theme::icon("form"), tx("Stop filling in"), this, [this] { stopQueue(tx("Filling in stopped")); });
        m->addSeparator();
    } else if (!queue_.isEmpty()) {
        m->addAction(theme::icon("queue"), tx("Stop pasting one after another"), this, [this] { stopQueue(tx("Pasting one after another stopped")); });
        m->addSeparator();
    }
    QString screenText = tx("Copy text from the screen");
    if (!host_->textHotkey().isEmpty() && host_->textHotkeyWorks()) screenText += QLatin1Char('\t') + winsys::keysText(host_->textHotkey());
    m->addAction(theme::icon("screen_text"), screenText, this, [this, tray] { copyFromScreen(tray ? From::Tray : From::Window); });
    m->addAction(theme::icon("eyedropper"), tx("Pick a colour from the screen"), this, [this, tray] { pickColor(tray ? From::Tray : From::Window); });
    m->addSeparator();
    addPauseMenu(m);
    if (!tray) {
        auto* i = m->addAction(theme::icon("import"), tx("Import…"), this, &MainWindow::chooseImport);
        i->setShortcut(keymap::of("import"));
        i->setEnabled(ok);
        auto* w = m->addAction(theme::icon("history"), tx("Bring in Windows' clipboard history"), this, &MainWindow::importWindowsHistory);
        w->setEnabled(ok && !readingWindows_);
        auto* e = m->addAction(theme::icon("export"), tx("Export…"), this, [this] { exportHistory(); });
        e->setShortcut(keymap::of("export"));
        e->setEnabled(ok && !history_->items().isEmpty());
        m->addSeparator();
        auto* c = m->addAction(theme::icon("clear"), tx("Clear history…"), this, [this] { clearHistory(true); });
        c->setEnabled(ok && !history_->items().isEmpty());
        auto* top = m->addAction(theme::icon("pin"), tx("Keep on top"), this, [this](bool on) {
            settings().onTop = on;
            settings().save();
            setOnTop(on);
        });
        top->setCheckable(true);
        top->setChecked(settings().onTop);
        m->addSeparator();
        auto* s = m->addAction(theme::icon("settings"), tx("Settings"), this, [this] { openSettings(); });
        s->setShortcut(keymap::of("settings"));
    }
    auto* l = m->addAction(theme::icon("lock"), tx("Lock"), this, &MainWindow::lockNow);
    l->setEnabled(ok);
    if (!tray) l->setShortcut(keymap::of("lock"));
    m->addSeparator();
    auto* q = m->addAction(theme::icon("power"), tx("Quit Keepsake"), this, &MainWindow::quit);
    if (!tray) q->setShortcut(keymap::of("quit"));
    for (QAction* a : m->actions()) a->setShortcutContext(Qt::WidgetShortcut);  // the window's own shortcuts do it
}

void MainWindow::buildTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    tray_ = new QSystemTrayIcon(QApplication::windowIcon(), this);
    tray_->setToolTip("Keepsake");
    auto* menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        buildMenu(menu, true);
    });
    tray_->setContextMenu(menu);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r != QSystemTrayIcon::Trigger && r != QSystemTrayIcon::DoubleClick) return;
        if (isVisible() && !isMinimized()) {
            summoned_ = false;
            hide();
        } else {
            showFromTray();
        }
    });
    tray_->show();
}

// The window's keys, as keymap has them (Enter, Shift+Enter and Delete are the search's and the list's: eventFilter)
void MainWindow::buildShortcuts() {
    auto key = [this](const char* id, const std::function<void()>& f) {
        auto* s = new QShortcut(this);
        s->setContext(Qt::WindowShortcut);
        connect(s, &QShortcut::activated, this, f);
        shortcuts_.insert(QString::fromLatin1(id), s);
    };
    key("search", [this] {
        if (pages_->currentWidget() == settings_) return settings_->findSetting();
        if (!ready()) return;
        closeSettings();
        search_->setFocus();
        search_->selectAll();
    });
    key("import", [this] { chooseImport(); });
    key("export", [this] { exportHistory(); });
    key("lock", [this] { lockNow(); });
    key("settings", [this] { pages_->currentWidget() == settings_ ? closeSettings() : openSettings(); });
    key("details", [this] { showDetails(!settings().details); });
    key("pin", [this] { pinChosen(); });
    key("edit", [this] { editChosen(); });
    key("tags", [this] { tagChosen(); });
    key("name", [this] { nameChosen(); });
    key("snippet", [this] { newSnippet(); });
    key("readText", [this] {
        if (ready() && pages_->currentWidget() == historyPage_) readText(current());
    });
    key("quit", [this] { quit(); });
    for (int n = 1; n <= 9; ++n) {
        auto* s = new QShortcut(this);
        s->setContext(Qt::WindowShortcut);
        connect(s, &QShortcut::activated, this, [this, n] {
            if (ready() && pages_->currentWidget() == historyPage_) pick(model_->at(n - 1));
        });
        firstKeys_ << s;
    }
    key("back", [this] {
        if (pages_->currentWidget() == settings_ && settings_->endFinding()) settings_->findSetting();
        else if (pages_->currentWidget() == settings_ || pages_->currentWidget() == news_) closeSettings();
        else if (!search_->text().isEmpty()) search_->clear();
        else if (model_->narrow().any()) setNarrow({}, {}, -1);
        else if (model_->filter() != HistoryModel::All) chips_.first()->click();
        else if (summoned_) hideIfSummoned();
    });
    applyKeys();
}

void MainWindow::applyKeys() {
    for (auto it = shortcuts_.cbegin(); it != shortcuts_.cend(); ++it) it.value()->setKey(keymap::of(it.key()));
    const bool first = !keymap::of(QStringLiteral("first")).isEmpty();
    for (int n = 0; n < firstKeys_.size(); ++n)
        firstKeys_[n]->setKey(first ? QKeySequence(QKeyCombination(keymap::firstMods(), Qt::Key(Qt::Key_1 + n))) : QKeySequence());
    auto k = [](const char* id) { return keymap::text(QString::fromLatin1(id)); };
    search_->setToolTip(theme::tip(tx("Search the history"), k("search")));
    import_->setToolTip(theme::tip(tx("Import entries with their dates and times"), k("import")));
    export_->setToolTip(theme::tip(tx("Export the history"), k("export")));
    back_->setToolTip(theme::tip(tx("Back to the history"), k("back")));
    detailsBtn_->setToolTip(theme::tip(tx("Details"), k("details")));
    settingsBtn_->setToolTip(theme::tip(tx("Settings"), k("settings")));
    if (detail_) detail_->applyKeys();
    if (quick_) quick_->applyKeys();
    updateStatus();
}

// ---------------------------------------------------------------- state
bool MainWindow::ready() const { return history_->state() == History::State::Ready; }

void MainWindow::stateChanged() {
    const History::State s = history_->state();
    if (unlocking_ && s != History::State::Locked) {
        unlocking_ = false;
        byHello_ = false;
        setBusy(false);
        unlock_->setEnabled(true);
        unlock_->setText(tx("Unlock"));
        if (s == History::State::Ready && (settings().wrongTries || settings().triesAgainAt)) {
            settings().wrongTries = 0;
            settings().triesAgainAt = 0;
            settings().save();
        }
    }
    QWidget* want = openingPage_;
    switch (s) {
    case History::State::Closed:
    case History::State::Opening:
        opening_->show();
        failed_->hide();
        break;
    case History::State::Failed:
        opening_->hide();
        failed_->setText(tx("Your history can't be opened"),
                         history_->problem() + "\n" + tx("You can put the file aside and start a new, empty history."));
        failed_->show();
        break;
    case History::State::Locked:
        want = lockPage_;
        lockError_->hide();
        lockField_->clear();
        showWait();
        if (pages_->currentWidget() != lockPage_) helloAsked_ = false;  // newly locked: Windows Hello may ask again
        break;
    case History::State::Ready:
        want = welcoming()                                                                   ? static_cast<QWidget*>(welcome_)
               : pages_->currentWidget() == settings_ || pages_->currentWidget() == news_ ? pages_->currentWidget()
                                                                                     : historyPage_;
        if (want == welcome_) {
            welcome_->refresh(history_->hasPassword());
            if (!std::exchange(askedWindows_, true))
                winclip::count(this, [this](winclip::State s, int n) { welcome_->setWindowsHistory(s == winclip::State::Ok ? n : 0); });
        }
        QTimer::singleShot(8000, this, &MainWindow::backupIfDue);
        lockField_->clear();
        if (!pendingCommands_.isEmpty())
            QTimer::singleShot(0, this, [this] {
                const QStringList c = std::exchange(pendingCommands_, {});
                runCommands(c);
            });
        break;
    }
    if (want != settings_ && want != news_) {
        settingsHead_->hide();
        searchRow_->show();
    }
    for (QWidget* w : {static_cast<QWidget*>(search_), static_cast<QWidget*>(screen_), static_cast<QWidget*>(import_), static_cast<QWidget*>(export_)})
        w->setVisible(s == History::State::Ready && want != welcome_);
    if (pages_->currentWidget() != want) {
        if (isVisible()) motion::switchTo(pages_, want, motion::Way::Fade);
        else pages_->setCurrentWidget(want);
    }
    if (s == History::State::Locked && isVisible()) lockField_->setFocus();
    if (s == History::State::Ready) {
        if (!list_->currentIndex().isValid()) select(0);
        if (isActiveWindow() && pages_->currentWidget() == historyPage_) search_->setFocus();
        if (isVisible()) QTimer::singleShot(400, this, &MainWindow::tellAboutCrash);
        if (!pendingImports_.isEmpty()) importFiles(std::exchange(pendingImports_, {}));
    }
    if (s != History::State::Ready) {
        stopQueue();
        showNumbers(false);
    }
    updateHello();
    updateFilterButton();
    settings_->refresh();
    updateEmpty();
    updateStatus();
    updateWhatsNew();
}

void MainWindow::updateWhatsNew() {
    if (whatsNew_->isHidden() && WhatsNew::due() && ready() && !welcoming()) {
        whatsNew_->refresh();
        whatsNew_->show();
    }
}

void MainWindow::searchNow() {
    searchLater_.stop();
    const QString words = search_->text();
    model_->setSearch(words);
    delegate_->setWords(words.trimmed());
    select(0);
    updateEmpty();
    updateStatus();
}

void MainWindow::updateStatus() {
    const bool ok = ready();
    const bool paused = watcher_->paused();
    const qint64 until = watcher_->pausedUntil();
    const int left = until ? int(std::max<qint64>(1, (until - QDateTime::currentMSecsSinceEpoch() + 59999) / 60000)) : 0;
    const QString back = until ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(until).time(), QLocale::ShortFormat) : QString();
    recording_->setText(!paused ? tx("Recording") : until ? tx("Paused, %1 min left").arg(left) : tx("Paused"));
    recording_->setIcon(theme::icon(paused ? "pause" : "record", paused ? theme::Tint::Warn : theme::Tint::Good));
    recording_->setToolTip(!paused ? tx("Everything you copy is kept. Click to pause it for a while.")
                           : until ? tx("Recording goes on by itself at %1. Click to go on now.").arg(back)
                                   : tx("Recording is paused. Click to go on."));
    recording_->setAccessibleName(paused ? tx("Resume recording") : tx("Pause recording"));
    if (tray_)
        tray_->setToolTip(!queue_.isEmpty() ? tx("Keepsake: %1 of %2 pasted. %3 pastes the next one.")
                                                  .arg(queueAt_)
                                                  .arg(queue_.size())
                                                  .arg(winsys::keysText(QKeySequence(settings().nextHotkey)))
                          : paused && until ? tx("Keepsake: recording is paused until %1").arg(back)
                          : paused          ? tx("Keepsake: recording is paused")
                                            : QStringLiteral("Keepsake"));

    const QKeySequence textKeys = host_->textHotkeyWorks() ? host_->textHotkey() : QKeySequence();
    screen_->setToolTip(theme::tip(tx("Copy the text in any part of the screen, also where it can't be selected"),
                                   textKeys.isEmpty() ? QString() : winsys::keysText(textKeys)));
    const QKeySequence keys = host_->hotkey();
    if (keys.isEmpty()) {
        hint_->clear();
        hint_->setProperty("role", QVariant());
    } else if (!host_->hotkeyWorks()) {
        hint_->setText(tx("%1 is taken by another app. Choose another shortcut in Settings.").arg(winsys::keysText(keys)));
        hint_->setProperty("role", "warn");
    } else {
        hint_->setText(tx("Open it from anywhere with %1").arg(winsys::keysText(keys)));
        hint_->setProperty("role", QVariant());
    }
    hint_->style()->unpolish(hint_);
    hint_->style()->polish(hint_);

    const int total = int(history_->items().size());
    count_->setVisible(ok);
    if (ok) count_->setText(model_->filtering() ? tx("%1 of %2").arg(QLocale().toString(model_->rowCount()), countText(total)) : countText(total));
    count_->setEnabled(model_->filtering());
    const bool pw = history_->hasPassword();
    secure_->setToolTip(pw ? tx("Encrypted twice, with AES-256 and ChaCha20. It opens only with your password, on your Windows account.")
                           : tx("Encrypted twice, with AES-256 and ChaCha20. Only your Windows account can open it."));
    lockBtn_->setEnabled(ok);
    lockBtn_->setToolTip(theme::tip(pw ? tx("Lock") : tx("Lock (set a password first)"), keymap::text(QStringLiteral("lock"))));
    detailsBtn_->setEnabled(ok);
    if (history_->state() == History::State::Locked) {
        const int n = history_->waiting();
        lockText_->setText(n ? (n == 1 ? tx("Enter your password to see your history. 1 new copy is waiting.")
                                       : tx("Enter your password to see your history. %1 new copies are waiting.").arg(n))
                             : tx("Enter your password to see your history. What you copy is still recorded."));
    }
    updateCompact();
}

void MainWindow::updateEmpty() {
    if (!ready()) return;
    QWidget* w = list_;
    if (model_->rowCount() == 0) {
        if (model_->filtering()) {
            const QString sought = model_->search().trimmed();
            const auto notFound = [&] {  // and why, when a filter may be the reason: it could be there in the rest
                if (model_->narrow().any()) return tx("Nothing matches “%1” while the filter is on.").arg(sought);
                switch (model_->filter()) {
                case HistoryModel::All: return tx("Nothing you copied matches “%1”.").arg(sought);
                case HistoryModel::Pinned: return tx("Nothing pinned matches “%1”.").arg(sought);
                case HistoryModel::Snippets: return tx("No snippet matches “%1”.").arg(sought);
                default: return tx("Nothing of this kind matches “%1”.").arg(sought);
                }
            };
            noResults_->setText(tx("Nothing found"), !sought.isEmpty() ? notFound()
                                                     : model_->filter() == HistoryModel::Snippets && !model_->narrow().any()
                                                         ? (keymap::text(QStringLiteral("snippet")).isEmpty()
                                                                ? tx("No snippets yet. “Save as snippet…” in an item's menu makes one: text with a name, to use "
                                                                     "again. Write {name} where something should be filled in each time.")
                                                                : tx("No snippets yet. %1 makes one: text with a name, to use again. Write {name} where something "
                                                                     "should be filled in each time.")
                                                                      .arg(keymap::text(QStringLiteral("snippet"))))
                                                     : model_->narrow().any() ? (keymap::text(QStringLiteral("back")).isEmpty()
                                                                                     ? tx("Nothing here matches the filter.")
                                                                                     : tx("Nothing here matches the filter. %1 clears it.").arg(keymap::text(QStringLiteral("back"))))
                                                                              : tx("Nothing of this kind has been copied yet."));
            w = noResults_;
        } else {
            const QString keys = host_->hotkey().isEmpty() ? QString() : winsys::keysText(host_->hotkey());
            if (watcher_->paused())
                empty_->setText(tx("Recording is paused"), tx("Click “Paused” at the bottom to go on, and what you copy appears here."));
            else
                empty_->setText(tx("Nothing copied yet"), keys.isEmpty() ? tx("Copy something in any app and it appears here.")
                                                                          : tx("Copy something in any app and it appears here. Open Keepsake from anywhere with %1.").arg(keys));
            w = empty_;
        }
        detail_->showEntry(nullptr);
    }
    if (listStack_->currentWidget() != w) listStack_->setCurrentWidget(w);
}

void MainWindow::updateCompact() {
    const int w = width();
    detail_->setVisible(settings().details && w >= 660);
    hint_->setVisible(w >= 760 && !hint_->text().isEmpty());
    const bool small = w < 600;
    screen_->setText(small ? QString() : tx("Copy from screen"));
    import_->setText(small ? QString() : tx("Import…"));
    export_->setText(small ? QString() : tx("Export…"));
    for (auto* b : {screen_, import_, export_}) theme::fitIcon(b);
    secure_->setToolButtonStyle(w < 700 ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    for (auto* b : {min_, max_, close_}) b->setFixedWidth(w < 520 ? 40 : 46);
    if (busy_) busy_->setGeometry(0, top_->geometry().bottom() - 1, width(), 2);
}

void MainWindow::showDetails(bool on) {
    if (settings().details != on) {
        settings().details = on;
        settings().save();
    }
    const QSignalBlocker b(detailsBtn_);
    detailsBtn_->setChecked(on);
    updateCompact();
}

// ---------------------------------------------------------------- the list
void MainWindow::select(int row) {
    if (row < 0 || row >= model_->rowCount()) {
        list_->selectionModel()->clearSelection();
        return;
    }
    const QModelIndex i = model_->index(row);
    list_->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect);
    list_->scrollTo(i);
}

EntryPtr MainWindow::current() const { return model_->at(list_->currentIndex().row()); }

QList<EntryPtr> MainWindow::chosen() const {
    QList<EntryPtr> r;
    QModelIndexList rows = list_->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& i : std::as_const(rows))
        if (EntryPtr e = model_->at(i.row())) r << e;
    if (r.isEmpty())
        if (EntryPtr e = current()) r << e;
    return r;
}

void MainWindow::pick(const EntryPtr& e, bool plain, bool paste) {
    if (!e || !ready()) return;
    if (e->snippet() && snippets::isTemplate(e->text)) {
        useTemplate(e, plain, paste);
        return;
    }
    const bool into = paste && summoned_ && settings().pasteAfterPick && target_;
    const quintptr target = target_;
    if (into && !plain && settings().pastesPlain(winsys::appOf(target).exe)) plain = true;  // that app always gets plain text
    if (into) {
        summoned_ = false;
        hide();  // at once: the app that gets it is in front again while the clipboard is filled
    }
    QPointer<MainWindow> self(this);
    watcher_->put(e, plain, [self, e, into, target, plain](bool ok) {
        if (!self) return;
        if (!ok) {
            self->say(tx("That couldn't be put on the clipboard. Another app may be using it; try again."), "error");
            return;
        }
        e->uses += 1;
        self->history_->used(e);
        if (into) {
            winsys::pasteInto(target);
            return;
        }
        const int clear = settings().clearClipboardSec;
        if (e->forgetAt && !e->forgetOnce() && e->forgetAt - QDateTime::currentMSecsSinceEpoch() < 5000)  // erased once it's used: now
            self->say(clear > 0 ? tx("Copied. It's erased from Keepsake now, and from the clipboard in %1 seconds.").arg(clear) : tx("Copied, and erased from Keepsake"),
                      "timer");
        else
            self->say(e->sensitive() && clear > 0 ? tx("Copied. The clipboard is cleared in %1 seconds.").arg(clear) : (plain ? tx("Copied as plain text") : tx("Copied")),
                      "check");
    });
}

void MainWindow::listMenu(const QPoint& at) {
    const QModelIndex i = list_->indexAt(at);
    if (!i.isValid()) return;
    if (!list_->selectionModel()->isSelected(i)) select(i.row());
    const EntryPtr e = model_->at(i.row());
    const QList<EntryPtr> items = chosen();
    QMenu m(this);
    m.addAction(theme::icon("copy"), tx("Copy"), this, [this, e] { pick(e, false, false); })->setShortcut(QKeySequence::Copy);  // as in the list
    if (e->html.size()) m.addAction(theme::icon("text"), tx("Copy as plain text"), this, [this, e] { pick(e, true, false); });
    if (items.size() == 1 && e->html.size() && !e->sensitive())
        m.addAction(theme::icon("code"), tx("Copy as Markdown"), this, [this, e] { copyAsMarkdown(e); });
    if (summoned_ && target_) m.addAction(theme::icon("paste"), tx("Paste"), this, [this, e] { pick(e); });
    if (items.size() == 1 && e->editable() && !e->sensitive()) {
        QMenu* change = m.addMenu(theme::icon("font"), tx("Change text"));
        // what wouldn't change anything is greyed out; the changes for code and encodings are there only for what they fit
        const bool quick = e->text.size() < 200000;
        int group = -1;
        for (const textops::ChangeInfo& c : textops::changes()) {
            const QString changed = quick ? textops::apply(c.change, e->text) : QString();
            const bool fits = !quick || changed != e->text;
            if (c.onlyFitting && !fits) continue;
            if (group >= 0 && c.group != group) change->addSeparator();
            group = c.group;
            // the numbers' changes say what they come to, when it's short: "Calculate    57"
            QString what = tx(c.what);
            if (c.group == 4 && fits) {
                const QString shown = c.change == textops::Change::AddResult ? QStringLiteral("= ") + changed.section(QStringLiteral(" = "), -1) : changed;
                if (shown.size() <= 28 && !shown.contains(u'\n')) what += QLatin1Char('\t') + shown;
            }
            QAction* a = change->addAction(what, this, [this, e, c] { changeText(e, c.change); });
            a->setEnabled(fits);
        }
    }
    if (items.size() == 1 && e->kind == Kind::Color && !e->sensitive()) {  // the same colour, as CSS and design apps write it
        if (const QColor c = entry::color(e->text); c.isValid()) {
            QMenu* as = m.addMenu(theme::icon("color"), tx("Copy as"));
            const bool alpha = c.alpha() < 255;
            const QString a = QString::number(c.alphaF(), 'g', 2);
            QString hex = c.name(QColor::HexRgb).toUpper();
            if (alpha) hex += QStringLiteral("%1").arg(c.alpha(), 2, 16, QLatin1Char('0')).toUpper();
            const QString rgb = alpha ? QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(a)
                                      : QStringLiteral("rgb(%1, %2, %3)").arg(c.red()).arg(c.green()).arg(c.blue());
            const int h = qMax(0, c.hslHue()), sat = qRound(c.hslSaturationF() * 100), l = qRound(c.lightnessF() * 100);
            const QString hsl = alpha ? QStringLiteral("hsla(%1, %2%, %3%, %4)").arg(h).arg(sat).arg(l).arg(a) : QStringLiteral("hsl(%1, %2%, %3%)").arg(h).arg(sat).arg(l);
            for (const auto& [name, value] : {std::pair{QStringLiteral("HEX"), hex}, std::pair{QStringLiteral("RGB"), rgb}, std::pair{QStringLiteral("HSL"), hsl}})
                as->addAction(name + QLatin1Char('\t') + value, this, [this, value] { pick(textEntry(value), true, false); });
        }
    }
    if (items.size() == 1 && e->kind == Kind::Link && !e->sensitive()) {
        int gone = 0;
        textops::cleanLink(e->text, &gone);
        if (gone) m.addAction(theme::icon("link"), tx("Copy without tracking"), this, [this, e] { cleanLinkOf(e); });
    }
    if (e->sensitive())
        m.addAction(theme::icon("eye"), tx("It isn't secret"), this, [this, e] { history_->reveal(e->id); });
    if (items.size() > 1) {
        m.addSeparator();
        const bool into = summoned_ && settings().pasteAfterPick && target_;
        m.addAction(theme::icon("queue"), tx("Paste one after another"), this, [this, items] { pasteInOrder(items); });
        m.addAction(theme::icon("form"), tx("Fill in a form"), this, [this, items] { fillForm(items); });
        m.addAction(theme::icon("paste"), into ? tx("Paste together") : tx("Copy together"), this, [this, items] { pasteTogether(items, true); });
        int texts = 0;
        bool secret = false;
        for (const EntryPtr& x : items) {
            texts += x->kind != Kind::Picture;
            secret = secret || x->sensitive();
        }
        if (texts >= 2) {
            QMenu* merge = m.addMenu(theme::icon("layers"), tx("Merge into one item"));
            merge->addAction(tx("Each on a line of its own"), this, [this, items] { mergeChosen(items, textops::Join::Lines); });
            merge->addAction(tx("With a blank line between"), this, [this, items] { mergeChosen(items, textops::Join::Paragraphs); });
            merge->addAction(tx("On one line, with spaces"), this, [this, items] { mergeChosen(items, textops::Join::Spaces); });
            merge->addAction(tx("On one line, with commas"), this, [this, items] { mergeChosen(items, textops::Join::Commas); });
        }
        if (items.size() == 2 && texts == 2 && !secret) m.addAction(theme::icon("replace"), tx("Compare"), this, [this, items] { compareChosen(items); });
    }
    m.addSeparator();
    if (items.size() == 1) {
        if (e->snippet())
            m.addAction(theme::icon("edit"), tx("Edit snippet…"), this, &MainWindow::editChosen)->setShortcut(keymap::of("edit"));
        else if (e->editable() && !e->sensitive())
            m.addAction(theme::icon("edit"), tx("Edit…"), this, &MainWindow::editChosen)->setShortcut(keymap::of("edit"));
        if (!e->snippet() && e->editable() && !e->sensitive())
            m.addAction(theme::icon("snippet"), tx("Save as snippet…"), this, [this, e] { newSnippet(e->text); });
        if (e->kind == Kind::Picture)
            m.addAction(theme::icon("scan"), tx("Copy the text in it"), this, [this, e] { readText(e); })->setShortcut(keymap::of("readText"));
        if ((e->kind == Kind::Picture || e->kind == Kind::Text || e->kind == Kind::Link) && !e->sensitive())
            m.addAction(theme::icon("note"), tx("Copy as a file"), this, [this, e] { copyAsFile(e); });
        m.addAction(theme::icon("save"), tx("Save as file…"), this, [this, e] { saveToFile(e); });
        if (e->kind != Kind::Picture) m.addAction(theme::icon("qr"), tx("Send to phone…"), this, [this, e] { showQr(e); });
    }
    m.addAction(theme::icon("tag"), tx("Tags…"), this, &MainWindow::tagChosen)->setShortcut(keymap::of("tags"));
    if (items.size() == 1 && !e->snippet())
        m.addAction(theme::icon("rename"), e->title.isEmpty() ? tx("Name…") : tx("Rename…"), this, &MainWindow::nameChosen)->setShortcut(keymap::of("name"));
    bool allPinned = true, anySnippet = false, allOnce = true, anyLater = false;
    for (const EntryPtr& x : items) {
        allPinned = allPinned && x->pinned();
        anySnippet = anySnippet || x->snippet();
        allOnce = allOnce && x->forgetOnce();
        anyLater = anyLater || x->forgetOnce() || x->forgetAt;
    }
    if (!anySnippet) {  // snippets are there to stay
        QMenu* later = m.addMenu(theme::icon("timer"), items.size() > 1 ? tx("Erase them later") : tx("Erase it later"));
        later->addAction(tx("In 1 hour"), this, [this, items] { eraseLater(items, 3600000, false); });
        later->addAction(tx("Tomorrow, at this time"), this, [this, items] { eraseLater(items, 86400000, false); });
        QAction* once = later->addAction(tx("After it's used once"), this, [this, items] { eraseLater(items, 0, true); });
        once->setCheckable(true);
        once->setChecked(allOnce);
        if (anyLater) {
            later->addSeparator();
            later->addAction(tx("Don't erase it"), this, [this, items] { eraseLater(items, 0, false); });
        }
    }
    if (!anySnippet)  // snippets stay anyway
        m.addAction(theme::icon(allPinned ? "unpin" : "pin"), allPinned ? tx("Unpin") : tx("Pin"), this, &MainWindow::pinChosen)->setShortcut(keymap::of("pin"));
    if (items.size() == 1 && e->kept()) {  // a key of its own, which pastes it in any app
        const QString key = pinkeys::text(e->id);
        m.addAction(theme::icon("keyboard"), key.isEmpty() ? tx("Give it a key…") : tx("Change its key (%1)…").arg(key), this, [this, e] { giveKey(e); });
        if (!key.isEmpty())
            m.addAction(theme::icon("close"), tx("Remove its key"), this, [this, e, key] {
                pinkeys::set(host_, e->id, {});
                say(tx("%1 doesn't paste it any more").arg(key), "keyboard");
            });
    }
    m.addAction(theme::icon("export"), items.size() > 1 ? tx("Export %1 items…").arg(items.size()) : tx("Export…"), this, [this, items] { exportHistory(items); })
        ->setShortcut(keymap::of("export"));
    m.addSeparator();
    m.addAction(theme::icon("delete", theme::Tint::Bad), items.size() > 1 ? tx("Delete %1 items").arg(items.size()) : tx("Delete"), this, &MainWindow::deleteChosen)
        ->setShortcut(keymap::of("delete"));
    for (QAction* a : m.actions()) a->setShortcutContext(Qt::WidgetShortcut);
    m.exec(list_->viewport()->mapToGlobal(at));
}

void MainWindow::deleteChosen() {
    if (!ready()) return;
    QList<quint64> ids;
    for (const EntryPtr& e : chosen()) ids << e->id;
    deleteIds(ids);
}

void MainWindow::deleteIds(const QList<quint64>& ids) {
    if (ids.isEmpty() || !ready()) return;
    const int row = list_->currentIndex().row();
    history_->remove(ids);
    if (model_->rowCount()) select(qBound(0, row, model_->rowCount() - 1));
    say(
        ids.size() == 1 ? tx("Deleted") : tx("%1 items deleted").arg(ids.size()), "delete", tx("Undo"),
        [this] {
            if (history_->undoRemove()) say(tx("Back again"), "undo");
        },
        QKeySequence::Undo);
}

void MainWindow::pinChosen() {
    if (!ready()) return;
    const QList<EntryPtr> items = chosen();
    if (items.isEmpty()) return;
    bool allPinned = true;
    QList<quint64> ids;
    for (const EntryPtr& e : items) {
        allPinned = allPinned && e->pinned();
        ids << e->id;
    }
    history_->setPinned(ids, !allPinned);
    say(allPinned ? tx("Unpinned") : tx("Pinned. Pinned items stay until you unpin them."), allPinned ? "unpin" : "pin");
}

void MainWindow::clearHistory(bool keepPinned) {
    if (!ready()) return;
    const int pinned = history_->pinnedCount();
    const bool ok = keepPinned ? confirm(this, tx("Clear the history?"),
                                         pinned ? tx("Everything except your %1 pinned items and your snippets is erased from this PC. This can't be undone.").arg(pinned)
                                                : tx("Everything you copied is erased from this PC. Snippets stay. This can't be undone."),
                                         tx("Clear"))
                               : confirm(this, tx("Erase everything?"), tx("The whole history, pinned items and snippets too, is erased from this PC. This can't be undone."),
                                         tx("Erase everything"));
    if (!ok) return;
    history_->clear(keepPinned);
    closeSettings();
    say(keepPinned ? tx("The history is cleared") : tx("Everything is erased"), "check");
}

// ---------------------------------------------------------------- import and export
void MainWindow::chooseImport() {
    if (!ready()) return;
    const QStringList files = QFileDialog::getOpenFileNames(this, tx("Import"), folder_, transfer::openFilter());
    if (files.isEmpty()) return;
    folder_ = QFileInfo(files.first()).absolutePath();
    importFiles(files);
}

void MainWindow::importFiles(const QStringList& files, bool askFirst) {
    QStringList real;
    for (const QString& f : files)
        if (QFileInfo(f).isFile()) real << QFileInfo(f).absoluteFilePath();
    if (real.isEmpty()) return;
    if (askFirst)
        for (const QString& f : std::as_const(real)) askFirst_.insert(f);
    if (!ready()) {
        pendingImports_ += real;
        if (history_->state() == History::State::Locked) say(tx("Unlock Keepsake, and “%1” is imported.").arg(QFileInfo(real.first()).fileName()), "lock");
        return;
    }
    for (const QString& f : std::as_const(real)) importOne(f, {});
}

void MainWindow::importOne(const QString& path, const QString& password) {
    setBusy(true);
    QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, path, password] {
        auto l = std::make_shared<transfer::Loaded>(transfer::read(path, password));
        QMetaObject::invokeMethod(qApp, [self, path, password, l] {
            if (!self) return;
            self->setBusy(false);
            self->imported(path, password, *l);
        }, Qt::QueuedConnection);
    });
}

void MainWindow::imported(const QString& path, const QString& password, const transfer::Loaded& l) {
    const QString name = QFileInfo(path).fileName();
    const bool sealed = History::isSealed(path);
    if (l.status == vault::Status::NeedPassword || (l.status == vault::Status::WrongPassword && !password.isEmpty())) {
        if (!isVisible()) showFromTray();
        QString error = l.status == vault::Status::WrongPassword ? vault::describe(l.status) : QString();
        if (sealed && !error.isEmpty()) {
            countWrongTry();  // guessing the old password counts as much as guessing the new one
            if (const QString w = waitText(); !w.isEmpty()) {
                say(w, "lock");
                return;
            }
        }
        const QString pw = sealed ? askPassword(this, tx("Open the old history"),
                                                tx("Enter the password it was locked with. Its items come back into your history, with their dates and times, and "
                                                   "the old file is erased."),
                                                error)
                                  : askPassword(this, tx("Open “%1”").arg(name),
                                                tx("This export is locked with a password. Only Keepsake can open it, and only with that password."), error);
        if (!pw.isEmpty()) importOne(path, pw);
        return;
    }
    if (sealed && l.status == vault::Status::Ok) {
        if (!ready()) {
            pendingImports_ << path;
            return;
        }
        const History::Imported r = history_->importItems(l.items, l.pictures);
        vault::erase(path);  // everything it had is in the history now, under its keys
        settings().wrongTries = 0;
        settings().triesAgainAt = 0;
        settings().save();
        settings_->refresh();
        say(r.added == 1 ? tx("1 item brought back from the old history. Its file was erased.")
                         : tx("%1 items brought back from the old history. Its file was erased.").arg(QLocale().toString(r.added)),
            "unlock");
        return;
    }
    if (!ready()) {
        pendingImports_ << path;
        return;
    }
    const bool ask = askFirst_.remove(path) && password.isEmpty();  // (one locked with a password was asked for it)
    if (l.items.isEmpty()) {
        say(l.error.isEmpty() ? tx("“%1” has nothing to import.").arg(name) : tx("“%1” can't be imported. %2").arg(name, l.error), "warning");
        return;
    }
    // A file opened from outside may not be one the person made: a download, an attachment. Nothing of it comes in,
    // pinned or not, until they say so.
    if (ask) {
        if (!isVisible()) showFromTray();
        const int n = int(l.items.size());
        if (!confirm(this, tx("Import “%1”?").arg(name),
                     n == 1 ? tx("It has 1 item. It's added to your history, marked as imported.")
                            : tx("It has %1 items. They're added to your history, marked as imported.").arg(QLocale().toString(n)),
                     tx("Import")))
            return;
    }
    // what looks like a password in a plain file is hidden, as when it is copied (an export of Keepsake says itself)
    int hidden = 0;
    if (!transfer::isVault(path) && settings().secrets != "keep")
        for (const EntryPtr& e : l.items) {
            if (e->kind == Kind::Picture || e->kind == Kind::Files || e->sensitive()) continue;
            if (const QString why = sensitive::check(e->text); !why.isEmpty()) {
                e->flags |= flag::Sensitive;
                e->why = why;
                ++hidden;
            }
        }
    const History::Imported r = history_->importItems(l.items, l.pictures);
    QString text;
    if (r.added == 0) {
        text = tx("Everything in “%1” is here already.").arg(name);
    } else {
        text = r.added == 1 ? tx("1 item imported with its date and time") : tx("%1 items imported with their dates and times").arg(QLocale().toString(r.added));
        if (r.same) text += " · " + (r.same == 1 ? tx("1 was here already") : tx("%1 were here already").arg(r.same));
        if (hidden) text += " · " + tx("%1 hidden as secret").arg(hidden);
    }
    say(
        text, "import", r.added ? tx("Undo") : QString(),
        [this, ids = r.ids] {
            history_->remove(ids);
            history_->commitRemovals();
        },
        QKeySequence::Undo);
}

void MainWindow::importWindowsHistory() {
    if (!ready() || readingWindows_) return;
    readingWindows_ = true;
    setBusy(true);
    winclip::read(this, [this](winclip::State s, QList<winclip::Item> items) {
        if (s != winclip::State::Ok) {
            readingWindows_ = false;
            setBusy(false);
            welcome_->windowsHistoryDone(false);
            if (s == winclip::State::Off)
                say(tx("Windows' clipboard history is off, so it has nothing to bring in. It's in Windows Settings › System › Clipboard."), "info",
                    tx("Open"), [] { QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:clipboard"))); });
            else if (s == winclip::State::Denied)
                say(tx("Windows didn't let Keepsake read its clipboard history. Try again with Keepsake's window in front."), "warning");
            else
                say(tx("Windows' clipboard history couldn't be read."), "warning");
            return;
        }
        // pictures are made into PNGs meanwhile, away from the window
        QPointer<MainWindow> self(this);
        QThreadPool::globalInstance()->start([self, items, rules = settings()] {
            const transfer::FromWindows l = transfer::fromWindows(items, rules);
            QMetaObject::invokeMethod(qApp, [self, l] {
                if (self) self->windowsImported(l);
            }, Qt::QueuedConnection);
        });
    });
}

void MainWindow::windowsImported(const transfer::FromWindows& l) {
    readingWindows_ = false;
    setBusy(false);
    if (!ready()) {  // locked meanwhile
        welcome_->windowsHistoryDone(false);
        return;
    }
    if (l.items.isEmpty() && l.left == 0) {
        welcome_->windowsHistoryDone(true);
        say(tx("Windows' clipboard history is empty."), "info");
        return;
    }
    const History::Imported r = history_->importItems(l.items, l.pictures);
    QString text;
    if (r.added == 0) {
        text = tx("Everything in Windows' clipboard history is here already.");
    } else {
        text = r.added == 1 ? tx("1 item imported with its date and time") : tx("%1 items imported with their dates and times").arg(QLocale().toString(r.added));
        if (r.same) text += " · " + (r.same == 1 ? tx("1 was here already") : tx("%1 were here already").arg(r.same));
        if (l.hidden) text += " · " + tx("%1 hidden as secret").arg(l.hidden);
    }
    if (l.left) text += " · " + tx("%1 left out").arg(l.left);
    welcome_->windowsHistoryDone(true);
    say(
        text, "import", r.added ? tx("Undo") : QString(),
        [this, ids = r.ids] {
            history_->remove(ids);
            history_->commitRemovals();
        },
        QKeySequence::Undo);
}

void MainWindow::exportHistory(const QList<EntryPtr>& ticked) {
    if (!ready()) return;
    const QList<EntryPtr> all = history_->items();
    if (all.isEmpty()) {
        say(tx("There's nothing to export yet."), "info");
        return;
    }
    // ticked at first: what the menu was opened for, or the items chosen in the list (when there are several)
    QList<EntryPtr> first = ticked;
    if (first.isEmpty() && chosen().size() > 1) first = chosen();
    ExportChoice c;
    if (!askExport(this, all, first, &c)) return;
    const QList<EntryPtr> which = c.items;
    const QString ext = c.format == ExportChoice::EgClip ? "keepsake" : c.format == ExportChoice::Json ? "json" : "csv";
    const QString filter = c.format == ExportChoice::EgClip ? tx("Keepsake export (*.keepsake)") : c.format == ExportChoice::Json ? tx("JSON (*.json)") : tx("CSV (*.csv)");
    const QString suggested = QDir(folder_).filePath(tx("Clipboard history %1").arg(QDate::currentDate().toString("yyyy-MM-dd")) + "." + ext);
    QString file = QFileDialog::getSaveFileName(this, tx("Export history"), suggested, filter);
    if (file.isEmpty()) return;
    if (!file.endsWith("." + ext, Qt::CaseInsensitive)) file += "." + ext;
    folder_ = QFileInfo(file).absolutePath();
    setBusy(true);
    QPointer<MainWindow> self(this);
    auto done = [self, file](const QString& error) {
        if (!self) return;
        self->setBusy(false);
        if (!error.isEmpty()) {
            self->say(tx("The export couldn't be written. %1").arg(error), "error");
            return;
        }
        self->say(tx("Exported to “%1”").arg(QFileInfo(file).fileName()), "check", tx("Show"), [file] { winsys::showInFolder(file); });
    };
    if (c.format == ExportChoice::EgClip) {
        history_->exportTo(file, c.lock, c.password, which, c.pictures, this, [done](vault::Status s) { done(vault::describe(s)); });
    } else {
        const bool json = c.format == ExportChoice::Json;
        QThreadPool::globalInstance()->start([file, which, json, done] {
            const QString error = transfer::writePlain(file, which, json);
            QMetaObject::invokeMethod(qApp, [done, error] { done(error); }, Qt::QueuedConnection);
        });
    }
}

// ---------------------------------------------------------------- locking
void MainWindow::lockNow() {
    if (!ready()) return;
    if (!history_->hasPassword()) {
        if (!isVisible()) return;  // nothing to lock it with: it stays as it is
        openSettings(SettingsPage::Privacy);
        say(tx("Set a password first. Then Keepsake can lock, and nobody can read the history without it."), "lock");
        return;
    }
    autoLock_.stop();
    search_->clear();
    history_->relock();
}

void MainWindow::tryUnlock() {
    if (unlocking_ || history_->state() != History::State::Locked) return;
    if (settings().triesAgainAt > QDateTime::currentMSecsSinceEpoch()) {
        showWait();
        return;
    }
    const QString pw = lockField_->text();
    if (pw.isEmpty()) {
        lockError_->setText(tx("Enter your password."));
        lockError_->show();
        lockField_->setFocus();
        return;
    }
    unlocking_ = true;
    lockError_->hide();
    unlock_->setEnabled(false);
    unlock_->setText(tx("Unlocking…"));
    setBusy(true);
    history_->unlock(pw);
}


void MainWindow::wrongPassword(const QString& why) {
    unlocking_ = false;
    setBusy(false);
    unlock_->setText(tx("Unlock"));
    unlock_->setEnabled(true);
    if (std::exchange(byHello_, false)) {
        // what Windows Hello kept doesn't open this history (it was put back from a backup, say): it goes, and isn't a wrong try
        SettingsPage::forgetHello();
        updateHello();
        settings_->refresh();
        lockError_->setText(tx("Windows Hello no longer opens this history. Enter your password, then turn Windows Hello on again in Settings."));
        lockError_->show();
        lockField_->setFocus();
        return;
    }
    countWrongTry();
    Settings& s = settings();
    if (s.eraseAfterTries && s.wrongTries >= ERASE_AFTER) {
        // as chosen in Settings: whoever is guessing gets an empty history, and nothing else
        s.wrongTries = 0;
        s.triesAgainAt = 0;
        s.save();
        history_->resetPassword({}, true);
        say(tx("After %1 wrong passwords in a row, the history was erased, as set in Settings.").arg(ERASE_AFTER), "delete");
        access::announce(tx("The history was erased after %1 wrong passwords.").arg(ERASE_AFTER), this, true);
        return;
    }
    QString text = why;
    if (s.eraseAfterTries) {
        const int left = ERASE_AFTER - s.wrongTries;
        text += " " + (left == 1 ? tx("One more wrong one erases the history.") : tx("%1 more wrong ones erase the history.").arg(left));
    }
    lockError_->setText(text);
    lockError_->show();
    lockField_->selectAll();
    lockField_->setFocus();
    access::failed();
    access::announce(text, lockField_, true);
    if (s.triesAgainAt) showWait();
}

void MainWindow::showWait() {
    const QString text = waitText();
    if (text.isEmpty() || history_->state() != History::State::Locked) {
        if (wait_.isActive()) {
            wait_.stop();  // idle means idle
            lockError_->hide();
            if (!unlocking_) unlock_->setEnabled(true);
        }
        return;
    }
    lockError_->setText(text);
    lockError_->show();
    unlock_->setEnabled(false);
    if (!wait_.isActive()) wait_.start();
}

void MainWindow::forgotPassword() {
    ResetChoice c;
    if (!askReset(this, &c)) return;
    setBusy(true);
    QPointer<MainWindow> self(this);
    const bool erase = c.erase;
    history_->resetPassword(c.password, erase, [self, erase](bool ok) {
        if (!self) return;
        self->setBusy(false);
        if (!ok) {
            self->say(erase ? tx("The password couldn't be reset. Is the disk full?") : tx("The password couldn't be reset: the old history couldn't be put aside."), "error");
            return;
        }
        SettingsPage::forgetHello();  // it opened the old password's history
        self->updateHello();
        // the count was about the old password
        settings().wrongTries = 0;
        settings().triesAgainAt = 0;
        settings().save();
        self->say(erase ? tx("New password set. The old history was erased for good.")
                        : tx("New password set. The old history is kept, locked with the old password, in Settings › Privacy and security."),
                  "lock");
    });
    crypto::wipe(c.password);
}

void MainWindow::openSealed(const QString& path) {
    if (const QString w = waitText(); !w.isEmpty()) {
        say(w, "lock");
        return;
    }
    importOne(path, {});
}

void MainWindow::startAutoLock() {
    const int min = settings().autoLockMin;
    if (min > 0 && history_->hasPassword() && ready()) autoLock_.start(min * 60000);
}

// ---------------------------------------------------------------- showing and hiding
void MainWindow::summon() {
    if (isVisible() && !isMinimized() && isActiveWindow()) {
        if (summoned_) hideIfSummoned();
        else if (ready()) search_->setFocus();
        return;
    }
    const quintptr fg = winsys::foreground();
    target_ = fg && fg != quintptr(winId()) ? fg : 0;
    summoned_ = true;
    if (ready()) {
        closeSettings();
        search_->clear();
        select(0);
        list_->scrollToTop();
    }
    if (isMinimized()) showNormal();
    show();
    raise();
    activateWindow();
    winsys::bringToFront(this);
    if (ready()) search_->setFocus();
    else if (history_->state() == History::State::Locked) lockField_->setFocus();
    if (history_->state() == History::State::Locked && !helloAsked_ && !settings().helloKey.isEmpty()) QTimer::singleShot(150, this, &MainWindow::helloUnlock);
}

void MainWindow::showFromTray() {
    summoned_ = false;
    target_ = 0;
    if (isMinimized()) showNormal();
    show();
    raise();
    activateWindow();
    winsys::bringToFront(this);
    if (history_->state() == History::State::Locked && !helloAsked_ && !settings().helloKey.isEmpty()) QTimer::singleShot(150, this, &MainWindow::helloUnlock);
}

void MainWindow::hideIfSummoned() {
    if (!summoned_) return;
    summoned_ = false;
    hide();
}

void MainWindow::setOnTop(bool on) {
    if (!windowHandle()) return;
    SetWindowPos(reinterpret_cast<HWND>(winId()), on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void MainWindow::applySettings() {
    setOnTop(settings().onTop);
    winsys::hideFromCapture(this, settings().hideFromCapture);
    if (history_->state() == History::State::Ready) history_->applyLimits();
    reader_->apply();
    if (whatsNew_->isVisible()) whatsNew_->refresh();  // the quick list's key may be another one now
    if (!autoLock_.isActive()) autoLock_.stop();
    updateEmpty();
    applyKeys();
}

void MainWindow::openSettings(int page) {
    if (!ready()) return;
    settings_->showPage(page);
    settingsTitle_->setText(tx("Settings"));
    searchRow_->hide();
    settingsHead_->show();
    if (pages_->currentWidget() != settings_) {
        if (isVisible()) motion::switchTo(pages_, settings_, motion::Way::Left);
        else pages_->setCurrentWidget(settings_);
    }
    settingsBtn_->setDown(false);
    settings_->setFocus();
}

void MainWindow::openWhatsNew() {
    if (!ready()) return;
    newsFromSettings_ = pages_->currentWidget() == settings_;
    news_->refresh();  // the keys as they are now
    settingsTitle_->setText(tx("What's new"));
    searchRow_->hide();
    settingsHead_->show();
    if (pages_->currentWidget() != news_) {
        if (isVisible()) motion::switchTo(pages_, news_, motion::Way::Left);
        else pages_->setCurrentWidget(news_);
    }
    news_->setFocus();
}

void MainWindow::closeSettings() {
    if (pages_->currentWidget() == news_ && std::exchange(newsFromSettings_, false) && ready()) {  // back to Settings › About
        settingsTitle_->setText(tx("Settings"));
        if (isVisible()) motion::switchTo(pages_, settings_, motion::Way::Right);
        else pages_->setCurrentWidget(settings_);
        settings_->setFocus();
        return;
    }
    if (pages_->currentWidget() != settings_ && pages_->currentWidget() != news_) return;
    settingsHead_->hide();
    searchRow_->show();
    QWidget* want = ready() ? historyPage_ : history_->state() == History::State::Locked ? lockPage_ : openingPage_;
    if (isVisible()) motion::switchTo(pages_, want, motion::Way::Right);
    else pages_->setCurrentWidget(want);
    if (want == historyPage_) list_->setFocus();
    settings_->endFinding();  // next time, Settings opens as they are
}

void MainWindow::quit() {
    if (quitting_) return;
    quitting_ = true;
    clearCopiedFiles();
    settings().geometry = saveGeometry();
    settings().save();
    if (settings().clearOnExit && ready()) history_->clear(true);
    history_->flush();
    if (tray_) tray_->hide();
    delete quick_;  // a window of its own: gone before the history it shows
    quick_ = nullptr;
    QCoreApplication::exit(0);
}

void MainWindow::say(const QString& text, const QString& icon, const QString& action, const std::function<void()>& f, const QKeySequence& key) {
    toast_->say(text, icon, action, f, key);
    toast_->raise();
}

void MainWindow::setBusy(bool on) {
    busyCount_ = qMax(0, busyCount_ + (on ? 1 : -1));
    busy_->raise();
    busy_->setBusy(busyCount_ > 0);
}

// ---------------------------------------------------------------- events
void MainWindow::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    autoLock_.stop();
    if (!offer_.version.isEmpty()) QTimer::singleShot(600, this, [this] {
        if (!offer_.version.isEmpty() && isVisible()) offerUpdate(offer_);
    });
    if (history_->state() == History::State::Ready) QTimer::singleShot(400, this, &MainWindow::tellAboutCrash);
    if (!firstShow_) return;
    firstShow_ = false;
    applyFrame();
    winsys::frame(this, t().dark);
    winsys::hideFromCapture(this, settings().hideFromCapture);
    if (settings().onTop) setOnTop(true);
    updateCompact();
}

void MainWindow::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    helloAsked_ = false;
    numbersLater_.stop();
    showNumbers(false);
    if (!e->spontaneous()) {
        settings().geometry = saveGeometry();
        startAutoLock();
    }
}

void MainWindow::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::ActivationChange) {
        QTimer::singleShot(0, this, [this] {
            if (isActiveWindow()) {
                autoLock_.stop();
                return;
            }
            numbersLater_.stop();
            showNumbers(false);
            if (QApplication::activeWindow()) return;  // one of ours, a question for example
            if (summoned_ && isVisible()) hideIfSummoned();
            startAutoLock();
        });
    } else if (e->type() == QEvent::WindowStateChange && !firstShow_) {
        applyFrame();
        QTimer::singleShot(0, this, [this] {
            applyFrame();
            updateCompact();
        });
    }
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    updateCompact();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (quitting_) {  // Qt asks every window when the app quits: yes
        e->accept();
        return;
    }
    e->ignore();
    if (!quitting_ && settings().closeToTray && tray_) {
        summoned_ = false;
        hide();
        return;
    }
    quit();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (!ready() || !e->mimeData()->hasUrls() || e->source()) return;  // an item dragged out of the list isn't an import
    int files = 0;
    for (const QUrl& u : e->mimeData()->urls()) files += u.isLocalFile();
    if (!files) return;
    e->acceptProposedAction();
    drop_->raise();
    drop_->show(true, files);
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* e) {
    QWidget::dragLeaveEvent(e);
    drop_->show(false);
}

void MainWindow::dropEvent(QDropEvent* e) {
    drop_->show(false);
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile()) files << u.toLocalFile();
    if (files.isEmpty()) return;
    e->acceptProposedAction();
    importFiles(files);
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    if (o == chipsRow_ && e->type() == QEvent::Resize) fitChips();
    if (!list_) return QWidget::eventFilter(o, e);  // still being built
    if (o == list_->viewport()) {
        if (e->type() == QEvent::MouseMove) {
            // the row's buttons light up under the pointer: only that row is drawn again
            const QModelIndex i = list_->indexAt(static_cast<QMouseEvent*>(e)->position().toPoint());
            if (i.isValid()) list_->viewport()->update(list_->visualRect(i));
            if (hover_.isValid() && hover_ != i) list_->viewport()->update(list_->visualRect(hover_));
            hover_ = i;
        } else if (e->type() == QEvent::Leave && hover_.isValid()) {
            list_->viewport()->update(list_->visualRect(hover_));
            hover_ = QModelIndex();
        }
        return false;
    }
    if ((o == search_ || o == list_) && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
        // Ctrl held for a moment: the first nine rows show their numbers
        const auto* k = static_cast<QKeyEvent*>(e);
        const Qt::Key hold = keymap::firstHold();
        if (k->key() == hold && e->type() == QEvent::KeyPress) {
            if (!k->isAutoRepeat()) numbersLater_.start();
        } else if (k->key() == hold || e->type() == QEvent::KeyPress) {
            numbersLater_.stop();
            if (k->key() == hold) showNumbers(false);
        }
    }
    if (e->type() != QEvent::KeyPress) return QWidget::eventFilter(o, e);
    auto* k = static_cast<QKeyEvent*>(e);
    // a key that isn't a letter (Enter, an arrow, Esc) acts on everything typed
    if (o == search_ && searchLater_.isActive() && (k->text().isEmpty() || !k->text().at(0).isPrint())) searchNow();
    // the chosen item, pasted or copied (plain: without its formatting), with the keys for it in Settings
    if ((o == search_ || o == list_) && (keymap::matches(QStringLiteral("plain"), k) || keymap::matches(QStringLiteral("paste"), k))) {
        pick(current(), keymap::matches(QStringLiteral("plain"), k));
        return true;
    }
    if (o == list_ && keymap::matches(QStringLiteral("delete"), k)) {
        deleteChosen();
        return true;
    }
    if (o == search_) {
        switch (k->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            if (model_->rowCount()) {
                QKeyEvent copy(k->type(), k->key(), k->modifiers() & ~Qt::ShiftModifier);
                QApplication::sendEvent(list_, &copy);
                return true;
            }
            break;
        default: break;
        }
    } else if (o == list_) {
        switch (k->key()) {
        default:
            if (k->matches(QKeySequence::Copy)) {
                pick(current(), false, false);
                return true;
            }
            if (!k->text().isEmpty() && k->text().at(0).isPrint() && !(k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
                // typing in the list searches
                search_->setFocus();
                QApplication::sendEvent(search_, k);
                return true;
            }
            break;
        }
    }
    return QWidget::eventFilter(o, e);
}

// ---------------------------------------------------------------- the frame without a title bar
// Windows keeps its frame, shadow, snapping and animations, but gives us its caption's space.
void MainWindow::applyFrame() {
    auto* nw = windowHandle() ? windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() : nullptr;
    if (!nw) return;
    const UINT dpi = GetDpiForWindow(reinterpret_cast<HWND>(winId()));
    RECT r{};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    setFrame(isFullScreen() ? QMargins() : QMargins(0, int(r.top), 0, 0));  // r.top is negative
    const int beyond = isMaximized() ? qRound((-r.top - GetSystemMetricsForDpi(SM_CYCAPTION, dpi)) / devicePixelRatioF()) : 0;
    topPad_->setFixedHeight(qMax(0, beyond));
    theme::setButtonIcon(max_, isMaximized() ? "restore" : "max");
    max_->setAccessibleName(isMaximized() ? tx("Restore") : tx("Maximize"));
}

void MainWindow::setFrame(const QMargins& margins) {
    auto* nw = windowHandle() ? windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() : nullptr;
    if (!nw) return;
    if (nw->customMargins() == margins) {
        framed_ = true;
        return;
    }
    // Qt makes the window smaller or bigger by the difference. It is as big as it should be already, except the first
    // time, when what is inside should get the size
    keepRect_ = framed_;
    nw->setCustomMargins(margins);
    keepRect_ = false;
    framed_ = true;
}

bool MainWindow::isCaption(const QPoint& local) const {
    const QWidget* c = childAt(local);
    return c == top_ || c == topPad_ || c == searchRow_ || c == settingsHead_ || c == settingsTitle_ || c == chipsRow_;
}

bool MainWindow::nativeEvent(const QByteArray&, void* message, qintptr* result) {
    const MSG* m = static_cast<MSG*>(message);
    if (m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETCLIENTAREAANIMATION) QTimer::singleShot(0, this, [] { motion::refresh(); });
    if (m->message == WM_SETTINGCHANGE && m->wParam == SPI_SETHIGHCONTRAST) QTimer::singleShot(0, this, [] { access::apply(); });
    auto overMax = [this](const QPoint& local) { return max_->isVisible() && QRect(max_->mapTo(this, QPoint(0, 0)), max_->size()).contains(local); };
    auto hot = [this](bool on) {
        if (max_->property("hot").toBool() == on) return;
        max_->setProperty("hot", on);
        max_->style()->unpolish(max_);
        max_->style()->polish(max_);
        max_->update();
    };
    switch (m->message) {
    case WM_NCHITTEST: {
        if (isFullScreen()) break;
        POINT at{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(m->hwnd, &at);
        const QPoint local = (QPointF(at.x, at.y) / devicePixelRatioF()).toPoint();
        if (!rect().contains(local)) break;  // the resize borders are Windows' business
        if (!isMaximized() && local.y() < 5) {
            *result = local.x() < 10 ? HTTOPLEFT : local.x() > width() - 10 ? HTTOPRIGHT : HTTOP;
            return true;
        }
        if (overMax(local)) {  // Windows 11 shows its snap layouts for this
            *result = HTMAXBUTTON;
            return true;
        }
        if (isCaption(local)) {
            *result = HTCAPTION;
            return true;
        }
        break;
    }
    case WM_NCMOUSEMOVE: hot(m->wParam == HTMAXBUTTON); break;
    case WM_NCMOUSELEAVE:
    case WM_MOUSEMOVE: hot(false); break;
    case WM_NCLBUTTONDOWN:
        if (m->wParam == HTMAXBUTTON) {
            *result = 0;
            return true;
        }
        break;
    case WM_NCLBUTTONUP:
        if (m->wParam == HTMAXBUTTON) {
            hot(false);
            isMaximized() ? showNormal() : showMaximized();
            *result = 0;
            return true;
        }
        break;
    case WM_WINDOWPOSCHANGING:
        if (keepRect_) reinterpret_cast<WINDOWPOS*>(m->lParam)->flags |= SWP_NOSIZE | SWP_NOMOVE;
        break;
    case WM_DPICHANGED: QTimer::singleShot(0, this, &MainWindow::applyFrame); break;
    default: break;
    }
    return false;
}

// ---------------------------------------------------------------- pictures of every screen, for checking the look
void MainWindow::takeShots(const QString& folder, std::function<void()> done) {
    motion::force(0);
    watcher_->setHandsOff(true);  // keys pressed or clicks in the pictures' windows meanwhile don't reach the real clipboard
    QDir().mkpath(folder);
    struct Shot {
        QString name;
        std::function<void()> set;
        bool dialog = false;  // set() opens one and waits for it: the dialog is the picture
    };
    auto shots = std::make_shared<QList<Shot>>();
    const QString themeBefore = theme::themeId(), accentBefore = theme::accentId();
    const bool welcomedBefore = std::exchange(settings().welcomed, true);  // the welcome only in its own pictures
    (void)welcomedBefore;
    // something to show: a few snippets and tags, only in a history made for checking (EGCLIP_DATA)
    if (qEnvironmentVariableIsSet("EGCLIP_DATA") && ready()) {
        for (const EntryPtr& e : history_->items())  // a pinned item with a key of its own
            if (e->pinned()) {
                settings().pinKeys.insert(e->id, QStringLiteral("Ctrl+Shift+F1"));
                break;
            }
        bool any = false;
        for (const EntryPtr& e : history_->items()) any = any || e->snippet();
        if (!any) {
            int n = 0;
            for (const EntryPtr& e : history_->items())
                if (e->kind != Kind::Picture && n < 5) history_->addTag({e->id}, n++ % 2 ? QStringLiteral("code") : QStringLiteral("work"), true);
            history_->addSnippet("Address", "12 Example Street\nSpringfield 12345", {"personal"});
            history_->addSnippet("Bug report", "Steps: {steps}\n\nExpected: {expected}\nActual: {actual}\n\nVersion: {version}, {date}", {"code", "work"});
            history_->addSnippet("Thanks for your message",
                                 "Hi {name},\n\nThanks for your message about {subject}. I'll get back to you by {date}.\n\nKind regards", {"work"});
        }
    }
    auto history = [this] {
        closeSettings();
        whatsNew_->hide();
        for (QWidget* w : {static_cast<QWidget*>(search_), static_cast<QWidget*>(screen_), static_cast<QWidget*>(import_), static_cast<QWidget*>(export_)}) w->show();
        pages_->setCurrentWidget(historyPage_);
        search_->clear();
        chips_.first()->click();
        select(1);
    };
    for (const QString& th : {QString("dark"), QString("light"), QString("contrast")}) {
        *shots << Shot{"history-" + th, [th, history] {
                           theme::set(th, "orange");
                           history();
                       }};
        *shots << Shot{"settings-privacy-" + th, [this] { openSettings(SettingsPage::Privacy); }};
        *shots << Shot{"settings-about-" + th, [this] { openSettings(SettingsPage::About); }};
        *shots << Shot{"settings-general-" + th, [this] { openSettings(SettingsPage::General); }};
        *shots << Shot{"settings-find-" + th, [this] {  // a setting looked for: what fits, from every page
                           openSettings(SettingsPage::General);
                           if (auto* f = settings_->findChild<QLineEdit*>("findSetting")) f->setText("lock");
                       }};
        *shots << Shot{"settings-found-none-" + th, [this] {
                           openSettings(SettingsPage::General);
                           if (auto* f = settings_->findChild<QLineEdit*>("findSetting")) f->setText("qwerty");
                       }};
        *shots << Shot{"settings-left-out-" + th, [this] {  // Privacy, at "What isn't kept"
                           openSettings(SettingsPage::Privacy);
                           QTimer::singleShot(120, this, [this] {
                               for (QScrollArea* a : settings_->findChildren<QScrollArea*>()) {
                                   if (!a->isVisible() || !a->widget()) continue;
                                   for (QLabel* l : a->widget()->findChildren<QLabel*>())
                                       if (l->text() == tx("What isn't kept")) a->verticalScrollBar()->setValue(l->mapTo(a->widget(), QPoint()).y() - 16);
                               }
                           });
                       }};
        *shots << Shot{"languages-" + th, [this] {
                           QTimer::singleShot(150, this, [] {  // two ticked, as when choosing
                               if (auto* d = QApplication::activeModalWidget())
                                   if (auto* l = d->findChild<QListWidget*>())
                                       for (int i : {0, 3}) l->item(i)->setCheckState(Qt::Checked);
                           });
                           settings_->chooseLanguages();
                       }, true};
        *shots << Shot{"close-" + th, [this, history] {  // a search: what's found as typed, then what's close to it
                           auto e = std::make_shared<Entry>();
                           e->kind = Kind::Text;
                           e->text = QStringLiteral("Minutes from the meetnig with the design team: colours agreed, icons next week.");
                           e->hash = entry::hashText(e->text);
                           e->time = e->first = QDateTime::currentMSecsSinceEpoch() - 3600000;
                           e->source = QStringLiteral("OneNote");
                           bool there = false;  // once: added again in the next theme, it would count as copied again
                           for (const EntryPtr& x : history_->items()) there = there || x->text == e->text;
                           if (!there) history_->add(e);
                           history();
                           search_->setText(QStringLiteral("meeting"));
                       }};
        *shots << Shot{"picture-text-" + th, [this, history] {  // a screenshot found by the words in it
                           for (const EntryPtr& e : history_->items())
                               if (e->kind == Kind::Picture) history_->setSeen(e->id, QStringLiteral("Quarterly revenue by region. North 1.2M, South 0.9M, East 1.4M"));
                           history();
                           search_->setText(QStringLiteral("revenue"));
                       }};
        *shots << Shot{"screen-text-" + th, [this, history] {
                           history();
                           const QImage still = grab().toImage();
                           const QPoint at = list_->viewport()->mapTo(this, QPoint());
                           const QRect rows = list_->visualRect(model_->index(0, 0)).united(list_->visualRect(model_->index(1, 0))).translated(at);
                           shotExtra_ = ScreenPicker::preview(still, rows.adjusted(4, 2, -60, -2), {}, this);
                           shotExtra_->setGeometry(rect());
                           shotExtra_->show();
                       }};
        if (th == "dark")
            *shots << Shot{"screen-copied-dark", [this, history] {
                               history();
                               const QImage still = grab().toImage();
                               const QPoint at = list_->viewport()->mapTo(this, QPoint());
                               const QRect row = list_->visualRect(model_->index(0, 0)).translated(at).adjusted(4, 2, -60, -2);
                               const QString first = ScreenNote::shorten(model_->at(0) ? model_->at(0)->line() : QString());
                               shotExtra_ = ScreenPicker::preview(still, row, tx("Copied “%1”").arg(first), this);
                               shotExtra_->setGeometry(rect());
                               shotExtra_->show();
                           }};
        *shots << Shot{"lock-" + th, [this] {
                           closeSettings();
                           searchRow_->show();
                           for (QWidget* w : {static_cast<QWidget*>(search_), static_cast<QWidget*>(screen_), static_cast<QWidget*>(import_), static_cast<QWidget*>(export_)}) w->hide();
                           pages_->setCurrentWidget(lockPage_);
                           hello_->show();
                       }};
        *shots << Shot{"snippets-" + th, [this, history] {
                           history();
                           chips_[HistoryModel::Snippets]->click();
                           select(0);
                       }};
        if (th == "dark") {
            *shots << Shot{"numbers-dark", [this, history] {
                               history();
                               delegate_->setNumbers(true);
                               list_->viewport()->update();
                           }};
            *shots << Shot{"filtered-dark", [this, history] {
                               delegate_->setNumbers(false);
                               history();
                               setNarrow(history_->allApps().value(0), {}, 7);
                           }};
            *shots << Shot{"filter-menu-dark", [this] { filterMenu(); }, true};
            *shots << Shot{"item-menu-dark", [this, history] {
                               history();
                               listMenu(list_->visualRect(model_->index(1, 0)).center());
                           }, true};
            *shots << Shot{"change-text-dark", [this, history] {  // JSON copied from a page: its changes, and Markdown
                               setNarrow({}, {}, -1);
                               history();
                               EntryPtr j = textEntry("{\"name\": \"Keepsake\", \"version\": \"1.2.0\", \"keys\": {\"open\": \"Win+Alt+V\", \"quick\": \"Win+Alt+C\"}}");
                               j->html = QStringLiteral("<pre>") + j->text.toHtmlEscaped() + QStringLiteral("</pre>");
                               j->flags |= flag::Formatted;
                               j->source = QStringLiteral("Microsoft Edge");
                               const EntryPtr added = history_->add(j);
                               const int row = model_->rowOf(added->id);
                               select(row);
                               QTimer::singleShot(200, this, [] {
                                   auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                   if (!m) return;
                                   for (QAction* a : m->actions())
                                       if (a->menu() && a->text() == tx("Change text")) {
                                           m->setActiveAction(a);
                                           QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                                           QApplication::sendEvent(m, &right);
                                       }
                               });
                               listMenu(list_->visualRect(model_->index(row, 0)).center());
                               history_->remove({added->id});  // the menu is closed by now: not in the pictures after this one
                               history_->commitRemovals();
                           }, true};
            *shots << Shot{"export-open-dark", [this] {  // the pinned ones left out, and no password
                               QTimer::singleShot(150, this, [] {
                                   if (QWidget* d = QApplication::activeModalWidget())
                                       for (QToolButton* b : d->findChildren<QToolButton*>())
                                           if (b->accessibleName() == tx("Leave out pinned") || b->property("id").toString() == "open") b->click();
                               });
                               ExportChoice c;
                               askExport(this, history_->items(), {}, &c);
                           }, true};
            *shots << Shot{"edit-dark", [this, history] {
                               setNarrow({}, {}, -1);
                               history();
                               QString text = "Meet at 10:30 in room 4.12, bring the slides.";
                               for (const EntryPtr& e : history_->items())
                                   if (e->kind == Kind::Text && !e->sensitive() && !e->snippet()) {
                                       text = e->text;
                                       break;
                                   }
                               editText(this, &text);
                           }, true};
            *shots << Shot{"snippet-dark", [this] {
                               QString name = "Thanks for your message",
                                       text = "Hi {name},\n\nThanks for your message about {subject}. I'll get back to you by {date}.\n\nKind regards";
                               QStringList tags = {"work"};
                               editSnippet(this, tx("Edit snippet"), &name, &text, &tags);
                           }, true};
            *shots << Shot{"template-dark", [this] {
                               QHash<QString, QString> v;
                               fillTemplate(this, "Thanks for your message", {"name", "subject"}, &v, tx("Paste"));
                           }, true};
            *shots << Shot{"tags-dark", [this] {
                               QStringList out;
                               askTags(this, {"work"}, {"work", "code", "personal", "later"}, &out);
                           }, true};
            *shots << Shot{"settings-kept-dark", [this] { openSettings(SettingsPage::Kept); }};
            *shots << Shot{"settings-appearance-dark", [this] { openSettings(SettingsPage::Appearance); }};
            *shots << Shot{"search-dark", [this, history] {
                               history();
                               search_->setText("http");
                           }};
            *shots << Shot{"pictures-dark", [this, history] {
                               history();
                               chips_[3]->click();
                               select(0);
                           }};
            *shots << Shot{"narrow-dark", [this, history] {
                               history();
                               resize(560, height());
                           }};
            *shots << Shot{"wide-dark", [this] { resize(900, 620); }};
            *shots << Shot{"lock-wait-dark", [this] {
                               closeSettings();
                               for (QWidget* w : {static_cast<QWidget*>(search_), static_cast<QWidget*>(screen_), static_cast<QWidget*>(import_), static_cast<QWidget*>(export_)}) w->hide();
                               pages_->setCurrentWidget(lockPage_);
                               const qint64 was = settings().triesAgainAt;
                               settings().triesAgainAt = QDateTime::currentMSecsSinceEpoch() + 45000;
                               lockError_->setText(waitText());
                               lockError_->show();
                               unlock_->setEnabled(false);
                               settings().triesAgainAt = was;
                           }};
            *shots << Shot{"new-password-dark", [this] {
                               lockError_->hide();
                               unlock_->setEnabled(true);
                               newPassword(this, tx("Set a password"), tx("Keepsake asks for it when it starts and after it locks."), tx("Set password"));
                           }, true};
        }
        *shots << Shot{"export-" + th, [this] {
                           ExportChoice c;
                           askExport(this, history_->items(), {}, &c);
                       }, true};
        *shots << Shot{"keys-" + th, [this] { openSettings(SettingsPage::Keys); }};
        *shots << Shot{"welcome-" + th, [this] {
                           closeSettings();
                           welcome_->refresh(history_->hasPassword());
                           welcome_->setWindowsHistory(18);  // as when Windows' own history is on, with something in it
                           pages_->setCurrentWidget(welcome_);
                           for (QWidget* w : {static_cast<QWidget*>(search_), static_cast<QWidget*>(screen_), static_cast<QWidget*>(import_),
                                              static_cast<QWidget*>(export_)})
                               w->hide();
                       }};
        *shots << Shot{"backups-" + th, [this] {
                           settings().backupFolder = QStringLiteral("C:/Users/You/OneDrive/Keepsake");
                           settings_->refreshBackups();
                           openSettings(SettingsPage::Backups);
                       }};
        // (each opened a moment later: Windows gives the window back its focus after the last picture's pop-up went,
        // and a pop-up that loses it closes; for that, too, never two of them one after another)
        // preview: with the whole of an item beside it, that many rows down; -1: without it
        const auto quickShot = [this, history](const QString& typed, bool pinned, int preview = -1) {
            return [this, history, typed, pinned, preview] {
                history();
                activateWindow();
                QTimer::singleShot(250, this, [this, typed, pinned, preview] {
                    settings().quickPreview = false;
                    quickAt(QRect(mapToGlobal(QPoint(120, 76)), QSize(1, 18)), 0);
                    if (pinned) quick_->showPinned(true);
                    if (!typed.isEmpty()) quick_->startSearch(typed);
                    if (preview < 0) return;
                    quick_->setPreview(true);
                    for (int i = 0; i < preview; ++i) {
                        QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
                        QApplication::sendEvent(quick_->focusWidget(), &down);
                    }
                });
            };
        };
        *shots << Shot{"quick-" + th, quickShot({}, false)};
        *shots << Shot{"whats-new-" + th, [this, history] {
                           history();
                           whatsNew_->refresh();
                           whatsNew_->show();
                       }};
        *shots << Shot{"whats-new-page-" + th, [this] {
                           whatsNew_->hide();
                           openWhatsNew();
                       }};
        if (th == "dark")
            *shots << Shot{"whats-new-page-end-dark", [this] {  // its last group, with the buttons that try things
                               openWhatsNew();
                               if (auto* s = news_->findChild<QScrollArea*>()) {
                                   s->widget()->adjustSize();
                                   QApplication::processEvents();
                                   s->verticalScrollBar()->setValue(s->verticalScrollBar()->maximum());
                               }
                           }};
        *shots << Shot{"quick-search-" + th, quickShot(QStringLiteral("q"), false)};
        *shots << Shot{"give-key-" + th, [this, history] {  // listening for the keys
                           history();
                           for (const EntryPtr& e : history_->items())
                               if (e->pinned()) return giveKey(e);
                       }, true};
        *shots << Shot{"quick-pinned-" + th, quickShot({}, true)};
        if (th == "dark") {
            *shots << Shot{"compare-dark", [this] {
                               const qint64 now = QDateTime::currentMSecsSinceEpoch();
                               EntryPtr a = textEntry("Meet at 10:30 in room 4.12, bring the slides.\nLunch is at the café downstairs.");
                               a->time = now - 3600000;
                               a->source = "Outlook";
                               EntryPtr b = textEntry("Meet at 11:00 in room 4.12, and bring the slides and the notes.\nLunch is at the café downstairs.");
                               b->time = now;
                               b->source = "Microsoft Teams";
                               compareChosen({a, b});
                           }, true};
            *shots << Shot{"quick-preview-picture-dark", quickShot({}, false, 3)};
            *shots << Shot{"qr-dark", [this] { showQr(textEntry("https://example.com/recipes/lemon-cake")); }, true};
            *shots << Shot{"pause-menu-dark", [this, history] {
                               history();
                               pauseMenuAt(recording_->mapToGlobal(QPoint(0, 0)));
                           }, true};
        }
        *shots << Shot{"reset-" + th, [this] {
                           ResetChoice c;
                           askReset(this, &c);
                       }, true};
        *shots << Shot{"quick-preview-" + th, quickShot({}, false, 1)};  // the code
        *shots << Shot{"rules-" + th, [this] {  // Settings › What is kept, at its rules
                           Rule code{QStringLiteral("app"), QStringLiteral("Code.exe"), QStringLiteral("tag"), QStringLiteral("code")};
                           Rule docs{QStringLiteral("site"), QStringLiteral("docs.google.com"), QStringLiteral("plain"), {}};
                           Rule orders{QStringLiteral("words"), QStringLiteral("ORDER-"), QStringLiteral("skip"), {}};
                           settings().copyRules = {code, docs, orders};
                           settings_->refreshRules();
                           openSettings(SettingsPage::Kept);
                           QTimer::singleShot(120, this, [this] {
                               for (QScrollArea* a : settings_->findChildren<QScrollArea*>()) {
                                   if (!a->isVisible() || !a->widget()) continue;
                                   for (QLabel* l : a->widget()->findChildren<QLabel*>())
                                       if (l->text() == tx("Rules")) a->verticalScrollBar()->setValue(l->mapTo(a->widget(), QPoint()).y() - 16);
                               }
                           });
                       }};
        *shots << Shot{"rule-dialog-" + th, [this] { settings_->editRule(0); }, true};
        *shots << Shot{"names-" + th, [this, history] {  // a named item, and two that are erased later
                           history();
                           QList<EntryPtr> texts;
                           for (const EntryPtr& e : history_->items())
                               if (!e->snippet() && !e->sensitive() && e->kind != Kind::Picture && e->kind != Kind::Color) texts << e;
                           if (texts.size() >= 3 && texts[0]->title.isEmpty()) {
                               history_->setTitle(texts[0]->id, QStringLiteral("Server address for the test site"));
                               history_->setForget({texts[1]->id}, 0, true);
                               history_->setForget({texts[2]->id}, QDateTime::currentMSecsSinceEpoch() + 3600000, false);
                           }
                           if (!texts.isEmpty()) select(model_->rowOf(texts[0]->id));
                       }};
        *shots << Shot{"colour-picker-" + th, [this, history] {
                           history();
                           const QImage still = grab().toImage();
                           const double dpr = still.devicePixelRatio();
                           // the magnifier over the colour item's tile, or the chosen row
                           int row = 1;
                           for (int r = 0; r < model_->rowCount(); ++r)
                               if (model_->at(r) && model_->at(r)->kind == Kind::Color) {
                                   row = r;
                                   break;
                               }
                           const QRect v = list_->visualRect(model_->index(row, 0)).translated(list_->viewport()->mapTo(this, QPoint()));
                           const QPoint at(v.left() + 30, v.center().y());
                           shotExtra_ = ScreenPicker::previewColor(still, QPoint(int(at.x() * dpr), int(at.y() * dpr)), this);
                           shotExtra_->setGeometry(rect());
                           shotExtra_->show();
                       }};
        if (th == "dark") {
            *shots << Shot{"item-menu-later-dark", [this, history] {  // a text's menu: its new things, and erasing later
                               history();
                               int row = 1;
                               for (int r = 0; r < model_->rowCount(); ++r)
                                   if (model_->at(r) && model_->at(r)->kind == Kind::Text && !model_->at(r)->snippet() && !model_->at(r)->sensitive()) {
                                       row = r;
                                       break;
                                   }
                               select(row);
                               QTimer::singleShot(200, this, [] {
                                   auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                   if (!m) return;
                                   for (QAction* a : m->actions())
                                       if (a->menu() && (a->text() == tx("Erase it later"))) {
                                           m->setActiveAction(a);
                                           QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                                           QApplication::sendEvent(m, &right);
                                       }
                               });
                               listMenu(list_->visualRect(model_->index(row, 0)).center());
                           }, true};
            *shots << Shot{"fill-form-dark", [this, history] {  // three chosen: their menu, at "Fill in a form"
                               history();
                               QList<int> rows;
                               for (int r = 0; r < model_->rowCount() && rows.size() < 3; ++r)
                                   if (model_->at(r) && model_->at(r)->kind == Kind::Text && !model_->at(r)->snippet()) rows << r;
                               if (rows.isEmpty()) return;
                               select(rows.first());
                               for (int r : rows) list_->selectionModel()->select(model_->index(r, 0), QItemSelectionModel::Select);
                               QTimer::singleShot(200, this, [] {
                                   auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                   if (!m) return;
                                   for (QAction* a : m->actions())
                                       if (a->text() == tx("Fill in a form")) m->setActiveAction(a);
                               });
                               listMenu(list_->visualRect(model_->index(rows.last(), 0)).center());
                           }, true};
            *shots << Shot{"calculate-dark", [this, history] {  // a sum: Change text, with what it comes to
                               setNarrow({}, {}, -1);
                               history();
                               EntryPtr j = textEntry(QStringLiteral("12*4.5+3"));
                               j->source = QStringLiteral("Microsoft Excel");
                               const EntryPtr added = history_->add(j);
                               const int row = model_->rowOf(added->id);
                               select(row);
                               QTimer::singleShot(200, this, [] {
                                   auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                   if (!m) return;
                                   for (QAction* a : m->actions())
                                       if (a->menu() && a->text() == tx("Change text")) {
                                           m->setActiveAction(a);
                                           QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                                           QApplication::sendEvent(m, &right);
                                       }
                               });
                               listMenu(list_->visualRect(model_->index(row, 0)).center());
                               history_->remove({added->id});
                               history_->commitRemovals();
                           }, true};
            *shots << Shot{"units-dark", [this, history] {  // units, metric and US
                               setNarrow({}, {}, -1);
                               history();
                               EntryPtr j = textEntry(QStringLiteral("The trail is 12 km long and climbs 850 m. Bring 2 l of water."));
                               j->source = QStringLiteral("Microsoft Edge");
                               const EntryPtr added = history_->add(j);
                               const int row = model_->rowOf(added->id);
                               select(row);
                               QTimer::singleShot(200, this, [] {
                                   auto* m = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                                   if (!m) return;
                                   for (QAction* a : m->actions())
                                       if (a->menu() && a->text() == tx("Change text")) {
                                           m->setActiveAction(a);
                                           QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                                           QApplication::sendEvent(m, &right);
                                       }
                               });
                               listMenu(list_->visualRect(model_->index(row, 0)).center());
                               history_->remove({added->id});
                               history_->commitRemovals();
                           }, true};
            *shots << Shot{"rule-slow-dark", [this] {  // a pattern that would be too slow: said, and not saved
                               Rule slow{QStringLiteral("pattern"), QStringLiteral("(\\w+\\s?)+$"), QStringLiteral("skip"), {}};
                               settings().copyRules = {slow};
                               settings_->refreshRules();
                               settings_->editRule(0);
                           }, true};
            *shots << Shot{"import-ask-dark", [this] {  // a file opened from outside: asked about first, as it really is
                               const QString file = QDir::temp().filePath(QStringLiteral("Shared notes.json"));
                               QList<EntryPtr> notes;
                               for (const char* n : {"Room 4.12, second floor", "Wi-Fi: Guests", "Lunch at 12:30"}) notes << textEntry(QString::fromUtf8(n));
                               transfer::writePlain(file, notes, true);
                               importFiles({file}, true);
                               QEventLoop wait;  // till it's read and asked about; the picture is taken, and it's turned down
                               QTimer::singleShot(1200, &wait, &QEventLoop::quit);
                               wait.exec();
                               QFile::remove(file);
                           }, true};
            if (update::enabled()) {  // a build that looks for new versions (a test build): a new one, found
                update::Release r;
                r.version = QStringLiteral("1.3.1");
                r.notes = QStringLiteral("The quick list opens on the screen you're working on.");
                *shots << Shot{"update-offer-dark", [this, history, r] {
                    history();
                    offerUpdate(r);
                }};
                *shots << Shot{"update-about-dark", [this] { openSettings(SettingsPage::About); }};
                *shots << Shot{"update-ask-dark", [this] {
                                   installUpdate();  // asked, and turned down: nothing is downloaded
                                   offer_ = {};
                                   settings_->setUpdateOffer({});
                                   settings_->setUpdateText({});
                               }, true};
            }
        }
    }
    // EGCLIP_SHOTS=rules,names: only the pictures whose names start so (and each theme's first, which sets the theme)
    if (const QString only = qEnvironmentVariable("EGCLIP_SHOTS"); !only.isEmpty()) {
        const QStringList starts = only.split(u',', Qt::SkipEmptyParts);
        shots->removeIf([&](const Shot& x) {
            if (x.name.startsWith(QLatin1String("history-"))) return false;
            for (const QString& p : starts)
                if (x.name.startsWith(p.trimmed())) return false;
            return true;
        });
    }
    auto step = std::make_shared<std::function<void(int)>>();
    QPointer<MainWindow> self(this);
    *step = [self, shots, step, folder, done, themeBefore, accentBefore](int i) {
        if (!self) return;
        delete self->shotExtra_;
        if (i >= shots->size()) {
            for (QWidget* w : {static_cast<QWidget*>(self->search_), static_cast<QWidget*>(self->screen_), static_cast<QWidget*>(self->import_), static_cast<QWidget*>(self->export_)}) w->show();
            theme::set(themeBefore, accentBefore);
            motion::force(-1);
            self->stateChanged();
            if (done) done();
            return;
        }
        if ((*shots)[i].dialog) {
            QTimer::singleShot(450, self, [self, shots, folder, i] {
                if (QWidget* pop = QApplication::activePopupWidget(); pop && self) {  // a menu: drawn over the window, where it is
                    QPixmap pm = self->grab();
                    QPainter p(&pm);
                    for (QWidget* w : QApplication::topLevelWidgets())  // a submenu: with the menu it came from
                        if (qobject_cast<QMenu*>(w) && w->isVisible() && w != pop) p.drawPixmap(self->mapFromGlobal(w->pos()), w->grab());
                    p.drawPixmap(self->mapFromGlobal(pop->pos()), pop->grab());
                    p.end();
                    pm.save(QDir(folder).filePath((*shots)[i].name + ".png"));
                    for (int k = 0; k < 4 && QApplication::activePopupWidget(); ++k) QApplication::activePopupWidget()->close();
                } else if (auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                    d->grab().save(QDir(folder).filePath((*shots)[i].name + ".png"));
                    d->reject();
                }
            });
            (*shots)[i].set();  // back when the picture was taken
            QTimer::singleShot(0, self, [step, i] { (*step)(i + 1); });
            return;
        }
        (*shots)[i].set();
        QTimer::singleShot(450, self, [self, shots, step, folder, i] {
            if (!self) return;
            QPixmap pm = self->grab();
            if (QuickList* pop = self->quick_; pop && pop->isVisible()) {  // the quick list: drawn over the window, where it is
                QPainter p(&pm);
                p.drawPixmap(self->mapFromGlobal(pop->pos()), pop->grab());
                if (QWidget* beside = pop->previewWindow(); beside->isVisible()) p.drawPixmap(self->mapFromGlobal(beside->pos()), beside->grab());
                p.end();
                pop->hide();
                settings().quickPreview = false;
            }
            pm.save(QDir(folder).filePath((*shots)[i].name + ".png"));
            (*step)(i + 1);
        });
    };
    (*step)(0);
}
