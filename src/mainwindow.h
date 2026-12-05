// Keepsake's window. No title bar: search, Import and Export share the top row with the window controls, and
// the empty part of that row (and of the row of kinds below it) moves the window. Windows keeps its frame, shadow,
// snapping and Snap Layouts.
#pragma once
#include <QHash>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QWidget>
#include <functional>

#include "entry.h"
#include "textops.h"
#include "update.h"

class DetailPanel;
class EmptyState;
class History;
class HistoryModel;
class Host;
class QLabel;
class QLineEdit;
class QListView;
class QMenu;
class QPushButton;
class QShortcut;
class QStackedWidget;
class QSystemTrayIcon;
class PictureReader;
class QuickList;
class WhatsNew;
class WhatsNewPage;
class QToolButton;
class RowDelegate;
class ScreenNote;
class ScreenPicker;
class QImage;
class QRect;
class SearchField;
class SettingsPage;
class Toast;
class Watcher;
class Welcome;
namespace motion {
class BusyLine;
class DropCover;
}  // namespace motion
namespace transfer {
struct Loaded;
struct FromWindows;
}

class MainWindow : public QWidget {
    Q_OBJECT
public:
    MainWindow(History* history, Watcher* watcher, Host* host);
    // askFirst: opened from outside (a double-click, a terminal), not chosen here: it asks before it's brought in
    void importFiles(const QStringList& files, bool askFirst = false);
    void summon();        // the shortcut, from anywhere: in front, ready to search, and back where it came from
    void showFromTray();
    void lockNow();
    void applySettings();  // after something in Settings changed
    void quit();
    void openSettings(int page = 0);
    void closeSettings();  // and the page of what's new: back to where it was opened from
    void openWhatsNew();   // everything new in this version, as a page
    // for checking the look: a picture of every screen, in every theme, into the folder
    void takeShots(const QString& folder, std::function<void()> done);
    void restart();           // quits, and starts again (a new language)
    static bool restarting();  // main() starts it again once it's out

protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void changeEvent(QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    QWidget* buildTop();
    QWidget* buildChips();
    QWidget* buildHistoryPage();
    QWidget* buildLockPage();
    QWidget* buildStatus();
    void buildTray();
    void buildShortcuts();
    void applyKeys();  // after they were changed in Settings: the shortcuts, and the tooltips that say them
    void buildMenu(QMenu* m, bool tray);
    void stateChanged();
    void updateStatus();
    void updateEmpty();
    void updateCompact();
    void showDetails(bool on);
    void select(int row);
    EntryPtr current() const;
    QList<EntryPtr> chosen() const;
    bool ready() const;
    void pick(const EntryPtr& e, bool plain = false, bool paste = true);
    void listMenu(const QPoint& at);
    void deleteChosen();
    void deleteIds(const QList<quint64>& ids);
    void pinChosen();
    void clearHistory(bool keepPinned);
    void exportHistory(const QList<EntryPtr>& ticked = {});  // ticked at first in the list of items; none: as chosen
    void importOne(const QString& path, const QString& password);
    void imported(const QString& path, const QString& password, const transfer::Loaded& l);
    void chooseImport();
    void importWindowsHistory();  // what Windows' own clipboard history (Win+V) kept, with the times it was copied
    void windowsImported(const transfer::FromWindows& l);
    void tryUnlock();
    void wrongPassword(const QString& why);
    void showWait();         // after too many wrong passwords: how long until the next try
    void forgotPassword();
    void openSealed(const QString& path);  // a history locked with an old password, opened with that one
    void setBusy(bool on);
    void say(const QString& text, const QString& icon = "info", const QString& action = {}, const std::function<void()>& f = {},
             const QKeySequence& key = {});
    void applyFrame();
    void setFrame(const QMargins& m);
    bool isCaption(const QPoint& local) const;
    void setOnTop(bool on);
    void hideIfSummoned();
    void startAutoLock();

    // features.cpp: the newer things to do with items, and how the window gets to them
    void helloUnlock();         // Windows Hello signs, and its signature opens the password's key
    void updateHello();         // the lock page's Windows Hello button: there when it's on
    void editChosen();          // F2: the text, changed before it's pasted (a snippet: its name and tags too)
    void tagChosen();           // Ctrl+T
    void copyAsFile(const EntryPtr& e);  // a PNG or .txt file on the clipboard, erased when Keepsake quits
    static void clearCopiedFiles();
    void nameChosen();          // Ctrl+R: any item's own name, for search
    void eraseLater(const QList<EntryPtr>& items, qint64 in, bool once);  // in ms from now; once: after it's used
    void newSnippet(const QString& text = {});  // Ctrl+N, or "Save as snippet…"
    void useTemplate(const EntryPtr& snippet, bool plain, bool paste);  // its blanks filled in first
    void filterMenu();
    void updateFilterButton();
    void fitChips();  // the kinds that don't fit go behind "More"; the chosen one always shows
    void setNarrow(const QString& app, const QString& tag, int days);
    void pasteInOrder(QList<EntryPtr> items);  // the first now, each next one with the next-paste shortcut
    void pasteNext();
    void stopQueue(const QString& why = {});
    void fillForm(QList<EntryPtr> items);  // pasted one by one with Tab between them, now or with the next-paste shortcut
    void fillNext(QList<EntryPtr> items, int at, quintptr target);
    void tellAside(const QString& text, const QString& icon, quintptr target);  // a note by the text cursor there
    void pasteTogether(QList<EntryPtr> items, bool paste);  // one text, a line each
    void readText(const EntryPtr& e);  // the text in a picture, as a new item, copied
    enum class From { Shortcut, Tray, Window };
    void copyFromScreen(From from);   // the screens stand still, and the text in what's chosen is copied
    void pickColor(From from);        // the same, and the colour of the pixel clicked is copied
    void colorPicked(const QColor& c, const QRect& where, quintptr window, bool back);
    void noteCopy(const EntryPtr& e);
    void readScreen(QImage part, const QRect& where, quintptr window, bool back);  // back: the window comes back after
    void showNumbers(bool on);  // 1 to 9 on the first rows, while Ctrl is held
    void checkUpdates(bool asked);  // asked: from Settings, so every answer is said
    void offerUpdate(const update::Release& r);
    void installUpdate();  // the one offered: downloaded, checked, and its installer started
    static EntryPtr textEntry(const QString& text);
    static QList<EntryPtr> oldestFirst(QList<EntryPtr> items);

    // itemtools.cpp: what else can be done with items
    void useMade(const EntryPtr& made, const QString& said);  // text made here: kept as a new item, chosen, pasted or copied
    void changeText(const EntryPtr& e, textops::Change c);
    void copyAsMarkdown(const EntryPtr& e);  // formatted text: its bold, links, lists and tables in Markdown, as a new item
    void cleanLinkOf(const EntryPtr& e);
    void mergeChosen(QList<EntryPtr> items, textops::Join how);
    void compareChosen(const QList<EntryPtr>& items);
    void saveToFile(const EntryPtr& e);
    void showQr(const EntryPtr& e);
    void addPauseMenu(QMenu* m);   // "Pause recording ▸" for a while, or "Resume recording"
    void pauseMenuAt(const QPoint& below);  // the recording button's
    void showQuickList();          // its shortcut, from any app: at the text cursor there (quicklist.h)
    void quickAt(const QRect& caret, quintptr target);
    void quickChosen(const EntryPtr& e, bool plain);  // pasted into the app the quick list came up in
    // pinned items' own keys (pinkeys.h)
    void pinKeyPressed(quint64 id);   // in any app: the item is pasted there
    void giveKey(const EntryPtr& e);  // "Give it a key…": one of its own, chosen in a small dialog
    void syncPinKeys();               // after the history changed: unpinned or deleted items lose theirs
    void updateWhatsNew();            // the note about what's new: there after an update, until it's put away
public:
    // what's asked from a terminal or a script (main.cpp lists it): run once the history is open
    void runCommands(const QStringList& args);
    int checkCommands(const QStringList& args);  // before: 1 fine, 2 locked, 3 no such item
private:
    EntryPtr numbered(int n) const;  // the nth item, 1 the newest, as the list shows them all
    void useNumber(int n, bool plain, bool paste);

    // backups.cpp: backups, the welcome, crash reports and "Report a problem"
    void backUp(bool asked);         // the whole history, to the backup folder, now (asked: from Settings, so it says how it went)
    void backupIfDue();              // every half hour, and when the history opens
    void backupFailed(const QString& why, bool asked);
    void restoreBackup();            // a backup chosen, and imported: what's in it comes back beside what's here
    bool welcoming() const;          // the welcome is what the window shows, until the person starts
    void welcomeDone();
    void tellAboutCrash();           // after a start that followed a crash: what happened, and the report
    void reportProblem(const QString& report = {});  // the page where problems are reported, filled in

    History* history_;
    Watcher* watcher_;
    PictureReader* reader_;
    Host* host_;
    HistoryModel* model_;
    RowDelegate* delegate_;

    QWidget *topPad_ = nullptr, *top_ = nullptr, *searchRow_ = nullptr, *settingsHead_ = nullptr, *chipsRow_ = nullptr;
    QWidget *historyPage_ = nullptr, *lockPage_ = nullptr, *openingPage_ = nullptr, *status_ = nullptr;
    QLabel* settingsTitle_ = nullptr;
    SearchField* search_ = nullptr;
    QPushButton *import_ = nullptr, *export_ = nullptr, *screen_ = nullptr;
    ScreenPicker* picker_ = nullptr;
    QPointer<ScreenNote> note_;  // on the screen, next to what was read; a window of its own
    QPointer<ScreenNote> copyNote_;  // by the pointer when something is copied anywhere; clicks go through it
    QPointer<QWidget> shotExtra_;  // drawn over the window for one of the pictures of every screen (--shots)
    QToolButton *back_ = nullptr, *min_ = nullptr, *max_ = nullptr, *close_ = nullptr;
    QList<QToolButton*> chips_;
    QStackedWidget *pages_ = nullptr, *listStack_ = nullptr;
    QListView* list_ = nullptr;
    EmptyState *empty_ = nullptr, *noResults_ = nullptr, *opening_ = nullptr, *failed_ = nullptr;
    DetailPanel* detail_ = nullptr;
    SettingsPage* settings_ = nullptr;
    QLineEdit* lockField_ = nullptr;
    QLabel *lockError_ = nullptr, *lockText_ = nullptr, *hint_ = nullptr;
    QPushButton *unlock_ = nullptr, *forgot_ = nullptr, *hello_ = nullptr;
    QToolButton *filterBtn_ = nullptr, *moreChips_ = nullptr;
    QList<QToolButton*> hiddenChips_;
    QToolButton *recording_ = nullptr, *count_ = nullptr, *secure_ = nullptr, *lockBtn_ = nullptr;
    QToolButton *detailsBtn_ = nullptr, *settingsBtn_ = nullptr, *more_ = nullptr;
    Toast* toast_ = nullptr;
    motion::BusyLine* busy_ = nullptr;
    motion::DropCover* drop_ = nullptr;
    QSystemTrayIcon* tray_ = nullptr;
    QTimer autoLock_, statusLater_, wait_, numbersLater_, updateTimer_, pausedTick_;
    QTimer searchLater_;  // in a very long history, letters typed quickly are searched for together
    void searchNow();
    QPersistentModelIndex hover_;
    QHash<QString, QShortcut*> shortcuts_;  // keymap's ids
    QList<QShortcut*> firstKeys_;           // the first nine

    Welcome* welcome_ = nullptr;
    QTimer backupTimer_;
    QTimer keysAgain_;  // a shortcut another app had when Keepsake started, asked for again now and then
    bool backingUp_ = false;
    bool backupToldOnce_ = false;  // a failed backup in the background is said once while Keepsake runs, not every half hour
    QuickList* quick_ = nullptr;
    WhatsNew* whatsNew_ = nullptr;  // above the history, once after an update
    WhatsNewPage* news_ = nullptr;  // all of it, as a page
    bool newsFromSettings_ = false;  // opened from Settings › About: the back arrow goes there
    quintptr quickTarget_ = 0;  // the window the quick list came up in
    bool pinKeysSynced_ = false;  // once the history opened: keys of items that are gone are forgotten the first time
    quintptr target_ = 0;    // the window that was in front when the shortcut was pressed
    bool summoned_ = false;  // opened by the shortcut: Enter pastes there, leaving hides
    bool unlocking_ = false;
    bool helloAsking_ = false;  // Windows Hello's question is up
    bool byHello_ = false;      // the unlock under way is Windows Hello's: a failure isn't a wrong password
    bool helloAsked_ = false;   // asked by itself already, since it locked
    bool readingWindows_ = false;  // Windows' clipboard history, being brought in
    bool askedWindows_ = false;    // how much it has, for the welcome
    QList<EntryPtr> queue_;     // pasted one after another
    QList<EntryPtr> form_;      // to fill in a form with, once the next-paste shortcut is pressed
    int queueAt_ = 0;
    update::Release offer_;     // a new version, found and not installed yet
    QHash<QString, QString> blanks_;  // what templates' blanks were filled with, while Keepsake runs (never saved)
    int busyCount_ = 0;
    quint64 keep_ = 0;       // the chosen item, across a reset of the list
    QStringList pendingImports_, pendingCommands_;
    QSet<QString> askFirst_;  // files opened from outside: asked about before they're imported
    QString folder_;         // where files were last imported from or exported to
    bool framed_ = false, keepRect_ = false, firstShow_ = true, quitting_ = false;
};
