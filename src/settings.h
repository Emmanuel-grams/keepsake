// What the person chose. Kept in settings.ini in Keepsake's own folder.
#pragma once
#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QString>
#include <QStringList>

#include "rules.h"

struct Settings {
    // general
    bool startWithWindows = false;
    QString hotkey = QStringLiteral("Meta+Alt+V");
    bool copyNote = true;  // a short note by the pointer says what was just copied
    bool pasteAfterPick = true;  // Enter in the window that the shortcut opened pastes into the app before it
    QStringList plainApps;       // pasted into these apps, everything is plain text ("WINWORD.EXE")
    bool closeToTray = true;
    bool associate = true;       // .keepsake files open with Keepsake
    QString nextHotkey = QStringLiteral("Meta+Alt+N");  // pastes the next one, while items are pasted one after another
    QString textHotkey = QStringLiteral("Meta+Alt+S");  // copies text from the screen (Win+Shift+S is the Snipping Tool's)
    QString quickHotkey = QStringLiteral("Meta+Alt+C");  // the small list at the text cursor
    QHash<QString, QString> keys;  // the window's keys the person changed (keymap.h): id → keys; empty: none
    QMap<quint64, QString> pinKeys;  // pinned items' own keys, anywhere in Windows (pinkeys.h): the item's number → keys
    QString exportFormat = QStringLiteral("keepsake"), exportLock = QStringLiteral("password");  // as the last export
    bool welcomed = false;       // the welcome was shown (a new person's first start)
    QString seenVersion;         // the version whose "What's new" was put away (whatsnew.h); empty: none yet
    bool winV = false;           // Keepsake took Win+V from Windows' own clipboard history, and gives it back when it stops

    // what is kept
    int maxItems = 1000;         // 0: no limit
    int keepDays = 0;            // 0: for ever
    bool recordPictures = true;
    bool readPictures = true;    // the text in them, read by Windows on this PC, for search to find (picturereader.h)
    bool recordFiles = true;
    bool recordFormatting = true;
    int maxPictureMB = 25;
    int maxTextKB = 4096;
    bool cleanLinks = true;      // utm_source, fbclid and the like are taken out of copied links (textops.h)
    QList<Rule> copyRules;       // the person's own rules for what they copy, top first (rules.h)

    // privacy and security
    bool respectApps = true;     // what password managers mark as private isn't kept
    QStringList ignoredApps = defaultIgnored();
    QString secrets = QStringLiteral("hide");  // what looks like a password: "hide", "skip" or "keep"
    // what's copied in a browser's private window: "forget" (kept, erased like hidden items), "skip" or "keep"
    QString privateCopies = QStringLiteral("forget");
    int forgetSecretsMin = 15;   // 0: never
    int clearClipboardSec = 30;  // after a hidden item was copied from the history; 0: never
    bool hideFromCapture = true;
    int autoLockMin = 5;         // with a password; 0: never
    bool lockWithWindows = true;
    bool eraseAtOnce = true;     // deleted items are wiped from the disk soon, not only hidden
    bool clearOnExit = false;
    bool eraseAfterTries = false;  // 10 wrong passwords in a row erase the history
    int wrongTries = 0;            // wrong passwords in a row, so far (kept, so quitting doesn't start the count anew)
    qint64 triesAgainAt = 0;       // no tries before then (ms since 1970): after 5 wrong ones, a wait, longer each time
    // Windows Hello: the password's key, locked with Windows Hello's signature of the challenge (crypto.h). Empty: off
    QByteArray helloKey, helloChallenge;

    // backups (backup.h): off until the person turns them on
    bool backup = false;
    QString backupFolder;
    int backupDays = 1;          // how often: every day, or every 7
    int backupKeep = 10;         // the newest ones kept; older ones go
    qint64 lastBackup = 0;       // ms since 1970
    QByteArray backupKey;        // the backup password's key, protected by the Windows account (backup.h)

    // updates (only in builds that know where to look: update.h)
    bool checkUpdates = true;
    qint64 lastUpdateCheck = 0;

    // appearance
    QString theme = QStringLiteral("dark");
    QString accent = QStringLiteral("orange");
    QString language;            // the app's own words: "" follows Windows, else an i18n id ("de")
    bool onTop = false;
    bool details = true;         // the panel with the chosen item
    bool quickPreview = false;   // the whole of the chosen item, beside the quick list (Space)
    QByteArray geometry;

    void load();
    void save() const;
    static QStringList defaultIgnored();
    bool ignores(const QString& exe) const;
    bool pastesPlain(const QString& exe) const;
};

Settings& settings();
QString dataDir();  // %LOCALAPPDATA%\Keepsake; Data beside the program when it's portable; or EGCLIP_DATA
// portable: a file named "portable" beside Keepsake.exe. Everything is kept in the Data folder there, and nothing is
// left on the PC: no start with Windows, no file types, no installer for updates
bool portable();
