#include "settingssearch.h"

#include <QHash>

#include "i18n.h"

namespace settingssearch {
QString plain(const QString& s, QVector<int>* at) {
    QString out;
    out.reserve(s.size());
    QVector<int> from;
    from.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (c.unicode() == 0x2019) {  // as typed
            out += '\'';
            from << i;
            continue;
        }
        if (c.unicode() == 0xdf) {
            out += "ss";
            from << i << i;
            continue;
        }
        if (c.unicode() < 128) {
            out += c.toLower();
            from << i;
            continue;
        }
        for (QChar d : QString(c).normalized(QString::NormalizationForm_D).toCaseFolded()) {
            if (d.category() == QChar::Mark_NonSpacing) continue;
            out += d;
            from << i;
        }
    }
    // colour or color, grey or gray
    for (int i = int(out.indexOf("colour")); i >= 0; i = int(out.indexOf("colour", i))) {
        out.remove(i + 4, 1);
        from.removeAt(i + 4);
    }
    for (int i = int(out.indexOf("grey")); i >= 0; i = int(out.indexOf("grey", i))) out[i + 2] = 'a';
    if (at) *at = from;
    return out;
}

QStringList words(const QString& query) {
    QStringList out;
    QString now;
    const QString q = plain(query);
    for (QChar c : q + ' ') {
        // the + of Ctrl+F belongs to the word
        if (c.isLetterOrNumber() || c == '+' || c == '#' || c == '\'') now += c;
        else if (!now.isEmpty()) {
            if (!out.contains(now)) out << now;
            now.clear();
        }
    }
    return out;
}

namespace {
// where a word begins somewhere in the text, or is inside of another
int fit(const QString& hay, const QString& word, int start, int inside) {
    bool in = false;
    for (int i = int(hay.indexOf(word)); i >= 0; i = int(hay.indexOf(word, i + 1))) {
        if (i == 0 || !hay[i - 1].isLetterOrNumber()) return start;
        in = true;
    }
    return in && word.size() >= 3 ? inside : 0;
}

// how many letters are missing, added, wrong or swapped
int distance(QStringView a, QStringView b) {
    const int n = int(a.size()), m = int(b.size());
    QVector<int> before(m + 1), last(m + 1), row(m + 1);
    for (int j = 0; j <= m; ++j) last[j] = j;
    for (int i = 1; i <= n; ++i) {
        row[0] = i;
        for (int j = 1; j <= m; ++j) {
            row[j] = qMin(qMin(last[j] + 1, row[j - 1] + 1), last[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1));
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) row[j] = qMin(row[j], before[j - 2] + 1);
        }
        before = last;
        last = row;
    }
    return last[m];
}

int nearly(const QString& hay, const QString& word, int points) {
    if (word.size() < 4) return 0;
    const int allowed = word.size() >= 8 ? 2 : 1;
    for (const QString& h : words(hay)) {
        if (h.size() + allowed < word.size()) continue;
        // the beginning counts as well: people are still typing
        for (int len = qMax(1, int(word.size()) - allowed); len <= qMin(int(h.size()), int(word.size()) + allowed); ++len)
            if (distance(word, QStringView(h).left(len)) <= allowed) return points;
    }
    return 0;
}
}  // namespace

int score(const Words& w, const QStringList& query, Mode mode) {
    if (query.isEmpty()) return 0;
    int sum = 0;
    for (const QString& q : query) {
        int s = qMax(fit(w.title, q, 100, 60), fit(w.also, q, 70, 30));
        s = qMax(s, fit(w.group, q, 45, 20));
        if (q.size() > 1) s = qMax(s, qMax(fit(w.text, q, 40, q.size() > 3 ? 12 : 0), fit(w.options, q, 35, q.size() > 3 ? 10 : 0)));
        if (q.size() > 1) s = qMax(s, fit(w.page, q, 30, 0));
        if (mode == Typos && !s) s = qMax(nearly(w.title, q, 50), qMax(nearly(w.also, q, 40), nearly(w.group, q, 30)));
        if (mode == Any) {
            if (q.size() < 4 || s < 40) s = 0;
        } else if (!s) {
            return 0;
        }
        sum += s;
    }
    if (!sum) return 0;
    const QString all = query.join(' ');
    if (w.title == all) sum += 120 * int(query.size());
    else if (w.title.startsWith(all)) sum += 60 * int(query.size());
    else if (query.size() > 1 && (w.title.contains(all) || w.also.contains(all))) sum += 30 * int(query.size());
    return qMax(1, sum / int(query.size()));
}

QString marked(const QString& text, const QStringList& query, const QString& style) {
    QVector<int> at;
    const QString p = plain(text, &at);
    QVector<bool> on(text.size(), false);
    bool any = false;
    auto mark = [&](const QString& q, bool insideToo) {
        bool hit = false;
        for (int i = int(p.indexOf(q)); i >= 0; i = int(p.indexOf(q, i + 1))) {
            const bool start = i == 0 || !p[i - 1].isLetterOrNumber();
            if (!start && !insideToo) continue;
            for (int k = at[i]; k <= at[i + q.size() - 1]; ++k) on[k] = true;
            hit = any = true;
        }
        return hit;
    };
    for (const QString& q : query)
        if (!mark(q, false) && q.size() >= 3) mark(q, true);
    if (!any) return {};
    QString out;
    for (int i = 0; i < text.size();) {
        int j = i;
        while (j < text.size() && on[j] == on[i]) ++j;
        QString part = text.mid(i, j - i).toHtmlEscaped();
        part.replace('\n', "<br>");
        out += on[i] ? "<span style=\"" + style + "\">" + part + "</span>" : part;
        i = j;
    }
    return out;
}

QString synonyms(const QString& title) {
    static const QHash<QString, const char*> table = {
        // general
        {"Start with Windows", "autostart, startup, boot, sign in, launch"},
        {"Icon on the desktop", "desktop shortcut, desktop icon, shortcut, link"},
        {"Keys", "shortcuts, hotkeys, key bindings"},
        {"Paste after choosing", "auto paste, automatic paste, Enter"},
        {"Paste plain text into these apps", "unformatted, formatting, rich text, Word, Outlook"},
        {"Show “Copied” when you copy", "notification, popup, confirmation, toast"},
        {"Languages it reads", "OCR, text recognition, screen text"},
        {"Keep recording when the window is closed", "tray, notification area, system tray, background, minimise, quit"},
        {"Open .keepsake files with Keepsake", "file association, file type, double-click, import"},
        // keys
        {"Open Keepsake", "global hotkey, shortcut"},
        {"Quick list at the text cursor", "global hotkey, number menu, popup"},
        {"Copy text from the screen", "OCR, screenshot, capture, text recognition, global hotkey"},
        {"Paste the next one", "queue, one after another, sequence"},
        {"Open with Win+V", "Windows clipboard history, replace, take over"},
        {"Reset all keys", "defaults, shortcuts, hotkeys"},
        // what is kept
        {"Keep at most", "limit, number of items, how many, size"},
        {"Forget items older than", "age, days, expire, delete old, automatic"},
        {"Pictures", "images, screenshots, photos, PNG"},
        {"Text in pictures", "OCR, text recognition, screenshots, search"},
        {"Files and folders", "paths, documents, copied files"},
        {"Formatting", "rich text, HTML, RTF, fonts, colours"},
        {"Clean links", "tracking, utm, URL, privacy"},
        {"Largest picture", "image size, screenshot, megabytes, limit"},
        {"Longest text", "characters, size, limit"},
        {"Rules", "tag, hide, pin, automatic, filter, pattern, regex"},
        {"Clear the history", "delete all, wipe, empty, remove everything"},
        // privacy and security
        {"Password", "lock, encryption, PIN, protect"},
        {"Lock when you're away for", "timeout, auto lock, idle"},
        {"Lock when Windows locks", "Win+L, sleep, screen saver"},
        {"Unlock with Windows Hello", "face, fingerprint, PIN, biometrics"},
        {"Erase the history after 10 wrong passwords", "wipe, guesses, self-destruct"},
        {"Leave out what password managers mark as private", "1Password, Bitwarden, KeePass, LastPass, secrets"},
        {"Copies from private browser windows", "incognito, InPrivate, private browsing"},
        {"Apps to leave out", "ignore, exclude, apps"},
        {"When something looks like a password, key or card number", "sensitive, secrets, credit card, API key, hide"},
        {"Erase hidden items after", "sensitive, secrets, expire"},
        {"Clear the clipboard after pasting a hidden item", "sensitive, secrets, password"},
        {"Hide the window from screenshots and screen sharing", "privacy, meeting, Teams, Zoom, capture"},
        {"Erase deleted items from the disk at once", "secure delete, shred, wipe"},
        {"Clear the history when Keepsake quits", "wipe, exit, close, temporary"},
        {"Erase everything", "wipe, reset, delete all, factory reset"},
        // backups
        {"Back up automatically", "backup, OneDrive, USB, copy, sync"},
        {"Folder", "backup location, OneDrive, USB drive"},
        {"How often", "backup schedule, daily, weekly"},
        {"Backups kept", "old backups, how many"},
        {"Backup password", "backup encryption"},
        {"Restore", "import backup, recover, bring back"},
        // appearance
        {"Language", "translation, Spanish, French, German, Japanese, Chinese, Portuguese"},
        {"Theme", "dark mode, light mode, night, colours, look"},
        {"Accent colour", "highlight, orange, colours"},
        {"Keep on top", "always on top, pin window, float"},
        {"High contrast", "visibility, low vision, accessibility"},
        {"Less motion", "animations, reduce motion, effects"},
        {"Strong keyboard focus", "focus ring, outline, keyboard navigation, accessibility"},
        {"Messages stay longer", "notifications, duration, timeout"},
        // about
        {"Look for new versions", "updates, check for updates, upgrade, automatic"},
        {"Updates", "new version, upgrade, check for updates"},
        {"What's new", "release notes, changelog, new features"},
        {"Where your history is", "data folder, location, files, path"},
        {"Something wrong?", "report a problem, bug, feedback, support, help"},
        {"Crash reports", "bug, error, diagnostics"},
        {"Keepsake's licence", "license, licence, GPL, open source, free software, warranty"},
        {"Made with", "credits, Qt, third party, licences, open source"},
        // doors to parts of pages
        {"Keys for pinned items", "pinned, hotkey, shortcut, paste"},
    };
    const char* s = table.value(title);
    if (!s) return {};
    const QString english = QString::fromUtf8(s), own = tx(english);
    return own == english ? english : own + ", " + english;
}
}  // namespace settingssearch
