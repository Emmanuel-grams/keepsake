// Keepsake: keeps everything you copy, encrypted, on this PC.
//
//   Keepsake.exe                 opens the window (or brings the running one forward)
//   Keepsake.exe --hidden        starts in the notification area: how Windows starts it at sign-in
//   Keepsake.exe file.keepsake     imports the file (also .json, .csv, .txt), into the running one if there is one
//   Keepsake.exe --paste N [--plain]   item N (1 the newest) pasted into the app in front; --copy N only copies it
//   Keepsake.exe --pause [minutes]     recording paused, for a while or until --resume
//   Keepsake.exe --resume | --screen-text | --quick | --show   recording again; text from the screen; the quick list
//   Keepsake.exe --help | --version    said in the terminal it was started from
// In a terminal these are typed as "keepsake --paste 3": that's bin\keepsake.exe (src/cli.cpp), on the PATH, which
// waits for this program's answer and exit code, as a terminal doesn't for a windowed program.
//   Keepsake.exe --shots folder  pictures of every screen, for checking the look; then it quits
//   Keepsake.exe --quit          the running one quits (the installer asks this before it replaces the program)
//   Keepsake.exe --start-with-windows on|off      as in Settings; for the installer
//   Keepsake.exe --uninstall [--erase-data]       for the uninstaller: Keepsake leaves the registry, and with
//                                                    --erase-data its history and settings are erased for good
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QProcess>
#include <QSystemTrayIcon>
#include <QTimer>

#include "access.h"
#include "crashreport.h"
#include "history.h"
#include "i18n.h"
#include "mainwindow.h"
#include "settings.h"
#include "theme.h"
#include "vault.h"
#include "version.h"
#include "watcher.h"
#include "winsys.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace {
// straight from the program's resources: Qt's .ico reader would load every image plugin first
QIcon appIcon() {
    QIcon icon;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 96, 128, 256}) {
        auto h = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, 0));
        if (!h) continue;
        icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(h)));
        DestroyIcon(h);
    }
    return icon;
}

QStringList commandLine() {
    QStringList r;
    int n = 0;
    if (LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 1; i < n; ++i) r << QString::fromWCharArray(w[i]);
        LocalFree(w);
    }
    return r;
}

// what's asked of the running Keepsake from a terminal or a script, rather than opening it
const QStringList COMMANDS = {"--paste", "--copy", "--pause", "--resume", "--screen-text", "--quick", "--plain"};
bool takesNumber(const QString& a) { return a == u"--paste" || a == u"--copy" || a == u"--pause"; }

QString usage() {
    return QStringLiteral(
               "Keepsake %1: keeps everything you copy, encrypted, on this PC.\n"
               "\n"
               "  Keepsake --paste N [--plain]  pastes item N into the app in front (1 is the newest)\n"
               "  Keepsake --copy N [--plain]   copies item N\n"
               "  Keepsake --pause [minutes]    pauses recording, for a while or until --resume\n"
               "  Keepsake --resume             records again\n"
               "  Keepsake --screen-text        copies text from the screen\n"
               "  Keepsake --quick              shows the quick list at the text cursor\n"
               "  Keepsake --show               opens the window\n"
               "  Keepsake --hidden             starts in the notification area\n"
               "  Keepsake --quit               quits Keepsake\n"
               "  Keepsake FILE                 imports a .keepsake, .json, .csv or .txt file\n"
               "\n"
               "Items are counted as the list shows them with nothing chosen: the newest first, snippets left out.")
        .arg(QStringLiteral(EGCLIP_VERSION));
}

// the running one quits, and is gone before this goes on
void quitRunning() {
    if (winsys::isRunning() && winsys::handOver({"--quit"})) winsys::waitTillGone(10000);
}

// what the installer and the uninstaller ask; -1 if it's none of that
int setupTask(QStringList args, int argc, char** argv) {
    if (args.contains("--quit")) {
        quitRunning();
        return 0;
    }
    if (const int i = int(args.indexOf("--start-with-windows")); i >= 0) {
        QCoreApplication app(argc, argv);
        settings().load();
        settings().startWithWindows = i + 1 < args.size() && args[i + 1] != "off";
        settings().save();
        winsys::setStartWithWindows(settings().startWithWindows);
        return 0;
    }
    if (args.contains("--uninstall")) {
        quitRunning();
        QCoreApplication app(argc, argv);
        settings().load();
        if (settings().winV) winsys::takeWinV(false);  // Win+V back to Windows' own clipboard history
        winsys::setStartWithWindows(false);
        winsys::associate(false);
        if (args.contains("--erase-data")) {
            // the history, any old locked ones, and the settings: overwritten, then gone
            QDir d(dataDir());
            for (const QFileInfo& f : d.entryInfoList(QDir::Files | QDir::Hidden)) {
                if (f.suffix() == "egvault") vault::erase(f.absoluteFilePath());
                else QFile::remove(f.absoluteFilePath());
            }
            d.removeRecursively();
        }
        return 0;
    }
    return -1;
}
}  // namespace

int main(int argc, char** argv) {
    winsys::hardenProcess();
    SetCurrentProcessExplicitAppUserModelID(L"EG.Keepsake");
    QStringList args = commandLine();
    if (const int r = setupTask(args, argc, argv); r >= 0) return r;
    if (args.contains("--help") || args.contains("-h") || args.contains("/?") || args.contains("-?")) {
        winsys::tellTerminal(usage());
        return 0;
    }
    if (args.contains("--version")) {
        winsys::tellTerminal(QStringLiteral("Keepsake %1").arg(QStringLiteral(EGCLIP_VERSION)));
        return 0;
    }
    for (const char* flag : {"--paste", "--copy"}) {
        const qsizetype i = args.indexOf(QLatin1String(flag));
        if (i < 0) continue;
        bool ok = false;
        const int n = i + 1 < args.size() ? args[i + 1].toInt(&ok) : 0;
        if (!ok || n < 1) {
            winsys::tellTerminal(QStringLiteral("%1 needs the number of an item, 1 for the newest: Keepsake %1 3").arg(QLatin1String(flag)));
            return 2;
        }
    }
    // an option it doesn't know is said, not taken for a file or ignored
    for (const QString& a : std::as_const(args)) {
        if (!a.startsWith(QStringLiteral("--")) || COMMANDS.contains(a)) continue;
        if (a == u"--hidden" || a == u"--show" || a == u"--shots") continue;
        winsys::tellTerminal(QStringLiteral("Keepsake doesn't know %1. Keepsake --help lists what it does.").arg(a));
        return 2;
    }
    QString shots;
    if (const int i = int(args.indexOf("--shots")); i >= 0 && i + 1 < args.size()) {
        shots = args[i + 1];
        args.remove(i, 2);
    }
    bool hidden = false;
    QStringList files, commands;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString& a = args[i];
        if (a == "--hidden") {
            hidden = true;
        } else if (COMMANDS.contains(a) || a == "--show") {
            commands << a;
            if (takesNumber(a) && i + 1 < args.size() && !args[i + 1].startsWith("--")) commands << args[++i];
        } else if (!a.startsWith("--")) {
            files << QFileInfo(a).absoluteFilePath();
        }
    }
    bool command = false;  // something to do, not the window to open
    for (const QString& c : std::as_const(commands)) command = command || COMMANDS.contains(c);

    // one Keepsake per Windows account: a second start gives its files and commands to the first and brings it forward
    if (shots.isEmpty() && winsys::runningAlready()) {
        QStringList give = commands + files;
        if (!hidden && !command && !give.contains("--show")) give << "--show";
        switch (winsys::handOverAnswer(give)) {
        case 1: return 0;
        case 2: winsys::tellTerminal(QStringLiteral("Keepsake is locked. Unlock it, then try again.")); return 3;
        case 3: winsys::tellTerminal(QStringLiteral("There's no such item. Keepsake --help says how they're counted.")); return 4;
        default: break;  // not reached: this one starts instead
        }
    }
    if (command) hidden = !commands.contains("--show") && files.isEmpty();
    // this one goes on running: it lets go of the terminal's output that bin\keepsake.exe gave it, so a pipe it was
    // sent to can end
    for (const DWORD which : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        const HANDLE h = GetStdHandle(which);
        if (!h || h == INVALID_HANDLE_VALUE) continue;
        SetStdHandle(which, nullptr);
        CloseHandle(h);
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName("Keepsake");
    QApplication::setOrganizationName("EG");
    QApplication::setApplicationVersion(EGCLIP_VERSION);
    QApplication::setQuitOnLastWindowClosed(false);  // it keeps recording from the notification area

    crash::install(dataDir() + QStringLiteral("/crashes"));
    settings().load();
    winsys::protectFolder(dataDir());
    i18n::setFolder(dataDir() + QStringLiteral("/translations"));  // someone's own translation, or a better one
    i18n::set(settings().language);
    theme::apply(app);
    theme::set(settings().theme, settings().accent);
    access::installInterfaces();
    app.setWindowIcon(appIcon());

    Host host;
    // On a first start, a usual key that another app has is swapped for the first free one of a few others, so the
    // shortcut works from the start. After that, the keys stay as they are, even when an app has one for a while:
    // Keepsake asks for it again now and then (MainWindow), and the window says it's taken meanwhile
    const bool firstStart = !settings().welcomed;
    if (!host.setHotkey(QKeySequence(settings().hotkey)) && firstStart && settings().hotkey == Settings().hotkey) {
        for (const char* k : {"Ctrl+Alt+V", "Alt+Shift+V", "Ctrl+Shift+Space"})
            if (host.setHotkey(QKeySequence(QString::fromLatin1(k)))) {
                settings().hotkey = QString::fromLatin1(k);
                settings().save();
                break;
            }
        if (!host.hotkeyWorks()) host.setHotkey(QKeySequence(settings().hotkey));  // the window says it's taken
    }
    // the same for copying text from the screen
    if (!host.setTextHotkey(QKeySequence(settings().textHotkey)) && firstStart && settings().textHotkey == Settings().textHotkey) {
        for (const char* k : {"Meta+Alt+X", "Ctrl+Alt+T"})
            if (host.setTextHotkey(QKeySequence(QString::fromLatin1(k)))) {
                settings().textHotkey = QString::fromLatin1(k);
                settings().save();
                break;
            }
        if (!host.textHotkeyWorks()) host.setTextHotkey(QKeySequence(settings().textHotkey));
    }
    // and for the small list at the text cursor
    if (!host.setQuickHotkey(QKeySequence(settings().quickHotkey)) && firstStart && settings().quickHotkey == Settings().quickHotkey) {
        for (const char* k : {"Meta+Alt+Q", "Meta+Shift+V"})
            if (host.setQuickHotkey(QKeySequence(QString::fromLatin1(k)))) {
                settings().quickHotkey = QString::fromLatin1(k);
                settings().save();
                break;
            }
        if (!host.quickHotkeyWorks()) host.setQuickHotkey(QKeySequence(settings().quickHotkey));
    }
    if (settings().winV) host.setWinV(true);
    History history(dataDir() + "/history.egvault");
    Watcher watcher(&host, &history);
    watcher.setHandsOff(!shots.isEmpty());  // pictures only: nothing copied meanwhile is kept, and nothing is put on the clipboard
    MainWindow w(&history, &watcher, &host);

    if (shots.isEmpty() && !portable()) {
        if (settings().associate) winsys::associate(true);  // the registry is only written when it isn't as it should be
        if (settings().startWithWindows) winsys::setStartWithWindows(true);  // where the program is now
    }
    if (qEnvironmentVariableIsSet("EGCLIP_CRASH_TEST")) QTimer::singleShot(1500, [] { crash::crashForTesting(); });
    history.open();
    // once the history is open; asked about first, as it came from outside (pictures of the screens bring in their samples)
    if (!files.isEmpty()) w.importFiles(files, shots.isEmpty());
    if (command) w.runCommands(commands);
    if (!hidden || !files.isEmpty() || !QSystemTrayIcon::isSystemTrayAvailable() || !shots.isEmpty()) w.showFromTray();
    if (!shots.isEmpty()) {
        const int wait = qEnvironmentVariableIsSet("EGCLIP_SHOTS_DELAY") ? qEnvironmentVariableIntValue("EGCLIP_SHOTS_DELAY") : 2500;
        QTimer::singleShot(wait, &w, [&w, shots] { w.takeShots(shots, [&w] { w.quit(); }); });
    }
    const int r = app.exec();
    if (MainWindow::restarting()) {
        // the language changed: the same Keepsake again, once this one has let go of being the one that runs
        winsys::letGoOfRunning();
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--show")});
    }
    return r;
}
