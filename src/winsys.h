// What Keepsake asks of Windows itself.
#pragma once
#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>

class QMimeData;
class QWidget;

namespace winsys {
struct App {
    QString name, exe;  // "Google Chrome", "chrome.exe"
};
App clipboardOwner();               // the app that put what is on the clipboard there
App appOf(quintptr window);         // the app a window belongs to
bool ownsClipboard();               // it was us
// what the app that copied asks of clipboard managers. Password managers: "don't look at this" (Secret). Browsers'
// private windows only: "don't keep it in the clipboard history" (NoHistory)
enum class Mark { None, NoHistory, Secret };
Mark clipboardMark();
bool isBrowser(const QString& exe);  // "chrome.exe", "comet.exe"…
void markPrivate(QMimeData* m);     // the same marks, for what we put there
quint32 clipboardNumber();          // changes with every change of the clipboard

quintptr foreground();
void pasteInto(quintptr window);    // brings it forward and presses Ctrl+V there
void pressTab(quintptr window);     // Tab, to the next field, if it's still in front
void giveFocusBack(quintptr window);  // in front again, as it was before Keepsake came up
// where the text cursor is in that window's app, in Qt's screen coordinates; empty if it can't be told (then the
// mouse pointer is the best guess). Asks the app, so it can take a moment: at most about a quarter of a second. quick:
// only the classic text cursor some apps have, which costs nothing (asking a browser turns on its accessibility, which
// slows it down)
QRect caretRect(quintptr window, bool quick = false);
// what's in front: an ordinary window; an app as big as the screen (a game, a film, a browser after F11, and to Windows
// a maximised window when the taskbar hides itself); or a game in exclusive full screen, or presentation mode
enum class Front { Normal, FullScreen, DoNotDisturb };
Front front();
void bringToFront(QWidget* w);
void hideFromCapture(QWidget* w, bool on);  // screenshots and screen sharing see nothing of it
void frame(QWidget* w, bool dark);  // Windows' frame and shadow in the theme's colours

bool startsWithWindows();
void setStartWithWindows(bool on);
void associate(bool on);            // .keepsake files open with Keepsake
// Keepsake's icon on the desktop: on this account's desktop, or on everyone's (an installer for everyone puts it there).
// false: it couldn't be made, or it's on everyone's desktop and only an administrator may take it away. folder: another
// one, for the tests
bool hasDesktopIcon(const QString& folder = {});
bool setDesktopIcon(bool on, const QString& folder = {});
QString keysText(const QKeySequence& k);  // "Win+Alt+V"
// Win+V: Windows' own clipboard history gives it up (Explorer's DisabledHotkeys gets a V), or has it back. Explorer
// reads that when it starts: after signing in again. false: the setting couldn't be changed
bool takeWinV(bool take);
bool winVTaken();                         // Windows gave it up, or will when Explorer starts again
QString withLetter(const QString& letters, QChar c, bool on);  // DisabledHotkeys with or without a letter (for the tests)
void showInFolder(const QString& path);   // File Explorer, with the file chosen

bool runningAlready();              // another Keepsake of this account is running…
void letGoOfRunning();  // before another Keepsake starts in this one's place (a restart)
bool handOver(const QStringList& args);  // …and gets these (files to import, "--show", "--quit")
// the same, with the running one's answer (Host::setCheck): 1 all is well, others as the check says; 0 not reached
int handOverAnswer(const QStringList& args);
// text for whoever started Keepsake from a terminal (it's a windowed program, so it borrows that terminal)
void tellTerminal(const QString& text);
bool isRunning();                   // without counting as one itself
bool waitTillGone(int ms);          // until the running one has quit; false if it is still there

// Hardening, first thing at start: DLLs only from the program's folder and System32 (never the current folder, a
// network share or a place any program may write to), and the heap ends the program if it is ever corrupted.
void hardenProcess();
// Keepsake's folder: only this Windows account (and the system itself) may go in, whatever its parents allow
void protectFolder(const QString& dir);
}  // namespace winsys

// A window nobody sees, which hears from Windows: the clipboard changed, the shortcut was pressed, the session was
// locked or the PC goes to sleep, another start of Keepsake has something for this one, the installer asks it to
// quit.
class Host : public QObject {
    Q_OBJECT
public:
    explicit Host(QObject* parent = nullptr);
    ~Host() override;
    bool setHotkey(const QKeySequence& keys);  // false: another app has it
    QKeySequence hotkey() const { return keys_; }
    bool hotkeyWorks() const { return registered_ || keys_.isEmpty(); }
    // a second one, only while items are pasted one after another; empty lets go of it. false: another app has it
    bool setNextHotkey(const QKeySequence& keys);
    // the one that copies text from the screen. false: another app has it
    bool setTextHotkey(const QKeySequence& keys);
    QKeySequence textHotkey() const { return textKeys_; }
    bool textHotkeyWorks() const { return textRegistered_ || textKeys_.isEmpty(); }
    // the one for the quick list at the text cursor (quicklist.h). false: another app has it
    bool setQuickHotkey(const QKeySequence& keys);
    QKeySequence quickHotkey() const { return quickKeys_; }
    bool quickHotkeyWorks() const { return quickRegistered_ || quickKeys_.isEmpty(); }
    // a pinned item's own key (pinkeys.h); empty lets go of it. false: another app has it
    bool setPinHotkey(quint64 item, const QKeySequence& keys);
    bool pinHotkeyWorks(quint64 item) const { return pins_.value(item).registered; }
    QList<quint64> pinHotkeys() const { return pins_.keys(); }
    // Win+V as well, for opening Keepsake, once Windows gave it up (takeWinV). false: Windows still has it, and it's
    // tried again every 20 seconds, as Explorer gives it up when it starts again
    bool setWinV(bool on);
    bool winVWorks() const { return winVRegistered_; }
    // while a new shortcut is being pressed in Settings: Windows hands its keys to nobody, so they can be chosen again
    void pauseHotkeys(bool on);
    // what another start of Keepsake hands over is looked at first, while it waits: 1 goes on (handed()), any other
    // number is its answer and nothing happens
    void setCheck(std::function<int(const QStringList&)> f) { check_ = std::move(f); }

signals:
    void clipboardChanged();
    void hotkeyPressed();
    void nextPressed();
    void textPressed();
    void quickPressed();
    void pinPressed(quint64 item);
    void sessionLocked();  // Win+L, the screen saver, or sleep and hibernation (before the memory is kept on the disk)
    void handed(const QStringList& args);
    void quitRequested();

private:
    static qintptr __stdcall proc(void* hwnd, unsigned msg, quintptr wp, qintptr lp);
    void* hwnd_ = nullptr;
    void* power_ = nullptr;  // HPOWERNOTIFY
    std::function<int(const QStringList&)> check_;
    QKeySequence keys_, textKeys_, nextKeys_, quickKeys_;
    bool registered_ = false, nextRegistered_ = false, textRegistered_ = false, quickRegistered_ = false, paused_ = false;
    bool winV_ = false, winVRegistered_ = false;
    struct Pin {
        int id = 0;  // Windows' number for it
        QKeySequence keys;
        bool registered = false;
    };
    QHash<quint64, Pin> pins_;
    int nextPinId_ = 100;
    QTimer winVRetry_;
};
