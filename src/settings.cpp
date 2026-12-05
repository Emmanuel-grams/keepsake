#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include "access.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

Settings& settings() {
    static Settings s;
    return s;
}

// the program's own folder, from Windows: it's asked before Qt's application exists
static QString programDir() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return n && n < MAX_PATH ? QFileInfo(QString::fromWCharArray(path, int(n))).absolutePath() : QString();
}

bool portable() {
    // a file of that name, not a folder (build.ps1 puts the portable zip together in one)
    static const bool p = !programDir().isEmpty() && QFileInfo(programDir() + QStringLiteral("/portable")).isFile();
    return p;
}

QString dataDir() {
    static const QString d = [] {
        QString p = qEnvironmentVariable("EGCLIP_DATA");
        if (p.isEmpty() && portable()) p = programDir() + QStringLiteral("/Data");
        if (p.isEmpty()) p = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Keepsake");
        QDir().mkpath(p);
        return QDir(p).absolutePath();
    }();
    return d;
}

static QSettings* store() {
    static QSettings s(dataDir() + QStringLiteral("/settings.ini"), QSettings::IniFormat);
    return &s;
}

QStringList Settings::defaultIgnored() {
    // password managers: most say so themselves as well, but not all of them, and not every version
    return {"KeePass.exe", "KeePassXC.exe", "1Password.exe", "Bitwarden.exe", "Dashlane.exe", "Enpass.exe", "NordPass.exe",
            "RoboForm.exe", "Keeper Password Manager.exe", "Proton Pass.exe", "LastPass.exe", "PasswordSafe.exe"};
}

bool Settings::ignores(const QString& exe) const {
    if (exe.isEmpty()) return false;
    for (const QString& s : ignoredApps)
        if (s.compare(exe, Qt::CaseInsensitive) == 0) return true;
    return false;
}

bool Settings::pastesPlain(const QString& exe) const {
    if (exe.isEmpty()) return false;
    for (const QString& s : plainApps)
        if (s.compare(exe, Qt::CaseInsensitive) == 0) return true;
    return false;
}

void Settings::load() {
    QSettings* q = store();
    const Settings d;
    auto flag = [q](const char* k, bool& v) { v = q->value(QLatin1String(k), v).toBool(); };
    auto num = [q](const char* k, int& v, int lo, int hi) { v = qBound(lo, q->value(QLatin1String(k), v).toInt(), hi); };
    auto word = [q](const char* k, QString& v, std::initializer_list<const char*> allowed) {
        const QString s = q->value(QLatin1String(k), v).toString();
        for (auto a : allowed)
            if (s == QLatin1String(a)) v = s;
    };
    flag("general/startWithWindows", startWithWindows);
    hotkey = q->value("general/hotkey", hotkey).toString();
    flag("general/pasteAfterPick", pasteAfterPick);
    flag("general/copyNote", copyNote);
    flag("general/quickPreview", quickPreview);
    plainApps = q->value("general/plainApps").toStringList();
    flag("general/closeToTray", closeToTray);
    flag("general/associate", associate);
    nextHotkey = q->value("general/nextHotkey", nextHotkey).toString();
    textHotkey = q->value("general/textHotkey", textHotkey).toString();
    quickHotkey = q->value("general/quickHotkey", quickHotkey).toString();
    keys.clear();
    q->beginGroup("keys");
    for (const QString& k : q->childKeys()) keys.insert(k, q->value(k).toString());
    q->endGroup();
    pinKeys.clear();
    q->beginGroup("pinKeys");
    for (const QString& k : q->childKeys())
        if (const quint64 id = k.toULongLong(); id && !q->value(k).toString().isEmpty()) pinKeys.insert(id, q->value(k).toString());
    q->endGroup();
    word("general/exportFormat", exportFormat, {"keepsake", "json", "csv"});
    word("general/exportLock", exportLock, {"password", "account", "both", "open"});
    // a new person's first start; an older Keepsake's settings had no word for it, and its people were welcome already
    welcomed = q->value("general/welcomed", !q->childGroups().isEmpty()).toBool();
    seenVersion = q->value("general/seenVersion").toString();
    flag("general/winV", winV);
    flag("backup/on", backup);
    backupFolder = q->value("backup/folder").toString();
    num("backup/days", backupDays, 1, 30);
    num("backup/keep", backupKeep, 1, 1000);
    lastBackup = q->value("backup/last", qlonglong(0)).toLongLong();
    backupKey = QByteArray::fromBase64(q->value("backup/key").toByteArray());
    num("keep/maxItems", maxItems, 0, 1000000);
    num("keep/keepDays", keepDays, 0, 36500);
    flag("keep/pictures", recordPictures);
    flag("keep/readPictures", readPictures);
    flag("keep/files", recordFiles);
    flag("keep/formatting", recordFormatting);
    num("keep/maxPictureMB", maxPictureMB, 1, 500);
    num("keep/maxTextKB", maxTextKB, 16, 65536);
    flag("keep/cleanLinks", cleanLinks);
    copyRules = rules::load(q->value("keep/rules").toStringList());
    flag("privacy/respectApps", respectApps);
    if (q->contains("privacy/ignoredApps")) ignoredApps = q->value("privacy/ignoredApps").toStringList();
    word("privacy/secrets", secrets, {"hide", "skip", "keep"});
    word("privacy/privateCopies", privateCopies, {"forget", "skip", "keep"});
    num("privacy/forgetSecretsMin", forgetSecretsMin, 0, 100000);
    num("privacy/clearClipboardSec", clearClipboardSec, 0, 3600);
    flag("privacy/hideFromCapture", hideFromCapture);
    num("privacy/autoLockMin", autoLockMin, 0, 1440);
    flag("privacy/lockWithWindows", lockWithWindows);
    flag("privacy/eraseAtOnce", eraseAtOnce);
    flag("privacy/clearOnExit", clearOnExit);
    flag("privacy/eraseAfterTries", eraseAfterTries);
    num("privacy/wrongTries", wrongTries, 0, 1000);
    triesAgainAt = q->value("privacy/triesAgainAt", qlonglong(0)).toLongLong();
    helloKey = QByteArray::fromBase64(q->value("privacy/helloKey").toByteArray());
    helloChallenge = QByteArray::fromBase64(q->value("privacy/helloChallenge").toByteArray());
    flag("updates/check", checkUpdates);
    lastUpdateCheck = q->value("updates/lastCheck", qlonglong(0)).toLongLong();
    word("look/theme", theme, {"dark", "graphite", "midnight", "light"});
    accent = q->value("look/accent", accent).toString();
    language = q->value("look/language").toString();
    flag("look/onTop", onTop);
    flag("look/details", details);
    geometry = q->value("look/geometry").toByteArray();
    access::load(q);
    (void)d;
}

void Settings::save() const {
    QSettings* q = store();
    q->setValue("general/startWithWindows", startWithWindows);
    q->setValue("general/hotkey", hotkey);
    q->setValue("general/pasteAfterPick", pasteAfterPick);
    q->setValue("general/copyNote", copyNote);
    q->setValue("general/quickPreview", quickPreview);
    q->setValue("general/plainApps", plainApps);
    q->setValue("general/closeToTray", closeToTray);
    q->setValue("general/associate", associate);
    q->setValue("general/nextHotkey", nextHotkey);
    q->setValue("general/textHotkey", textHotkey);
    q->setValue("general/quickHotkey", quickHotkey);
    q->remove("general/numberHotkey");  // 1.2's first builds had a key of its own for the number menu
    q->remove("keys");
    for (auto it = keys.constBegin(); it != keys.constEnd(); ++it) q->setValue("keys/" + it.key(), it.value());
    q->remove("pinKeys");
    for (auto it = pinKeys.constBegin(); it != pinKeys.constEnd(); ++it) q->setValue("pinKeys/" + QString::number(it.key()), it.value());
    q->setValue("general/exportFormat", exportFormat);
    q->setValue("general/exportLock", exportLock);
    q->setValue("general/welcomed", welcomed);
    q->setValue("general/seenVersion", seenVersion);
    q->setValue("general/winV", winV);
    q->setValue("backup/on", backup);
    q->setValue("backup/folder", backupFolder);
    q->setValue("backup/days", backupDays);
    q->setValue("backup/keep", backupKeep);
    q->setValue("backup/last", qlonglong(lastBackup));
    q->setValue("backup/key", backupKey.toBase64());
    q->setValue("keep/maxItems", maxItems);
    q->setValue("keep/keepDays", keepDays);
    q->setValue("keep/pictures", recordPictures);
    q->setValue("keep/readPictures", readPictures);
    q->setValue("keep/files", recordFiles);
    q->setValue("keep/formatting", recordFormatting);
    q->setValue("keep/maxPictureMB", maxPictureMB);
    q->setValue("keep/maxTextKB", maxTextKB);
    q->setValue("keep/cleanLinks", cleanLinks);
    if (copyRules.isEmpty()) q->remove("keep/rules");
    else q->setValue("keep/rules", rules::store(copyRules));
    q->setValue("privacy/respectApps", respectApps);
    q->setValue("privacy/ignoredApps", ignoredApps);
    q->setValue("privacy/secrets", secrets);
    q->setValue("privacy/privateCopies", privateCopies);
    q->setValue("privacy/forgetSecretsMin", forgetSecretsMin);
    q->setValue("privacy/clearClipboardSec", clearClipboardSec);
    q->setValue("privacy/hideFromCapture", hideFromCapture);
    q->setValue("privacy/autoLockMin", autoLockMin);
    q->setValue("privacy/lockWithWindows", lockWithWindows);
    q->setValue("privacy/eraseAtOnce", eraseAtOnce);
    q->setValue("privacy/clearOnExit", clearOnExit);
    q->setValue("privacy/eraseAfterTries", eraseAfterTries);
    q->setValue("privacy/wrongTries", wrongTries);
    q->setValue("privacy/triesAgainAt", qlonglong(triesAgainAt));
    q->setValue("privacy/helloKey", helloKey.toBase64());
    q->setValue("privacy/helloChallenge", helloChallenge.toBase64());
    q->setValue("updates/check", checkUpdates);
    q->setValue("updates/lastCheck", qlonglong(lastUpdateCheck));
    q->setValue("look/theme", theme);
    q->setValue("look/accent", accent);
    q->setValue("look/language", language);
    q->setValue("look/onTop", onTop);
    q->setValue("look/details", details);
    q->setValue("look/geometry", geometry);
    access::save(q);
    q->sync();
}
