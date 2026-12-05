// One thing that was copied.
#pragma once
#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>
#include <memory>

enum class Kind : quint8 { Text = 1, Link = 2, Picture = 3, Files = 4, Color = 5 };

namespace flag {
inline constexpr quint32 Pinned = 1, Sensitive = 2, Imported = 4, Formatted = 8;
// saved on purpose, with a name, to be used again (snippets.h): not part of the history, never expires
inline constexpr quint32 Snippet = 16;
// copied in a browser's private window (Incognito, InPrivate): kept only for a while, then erased like hidden items
inline constexpr quint32 PrivateWindow = 32;
// a picture whose text was read (into Entry::seen, which stays empty when there was none): not read again
inline constexpr quint32 Read = 64;
// "Erase it later › After it's used once": erased once it's pasted or copied from Keepsake (History::used)
inline constexpr quint32 ForgetOnce = 128;
}

namespace search {
struct Query;
}

struct Entry {
    quint64 id = 0;
    qint64 time = 0;   // when it was last copied: ms since 1970, UTC
    qint64 first = 0;  // when it was first copied
    Kind kind = Kind::Text;
    quint32 flags = 0;
    qint32 uses = 1;   // how often it was copied
    QString source;    // the app it came from, as people know it ("Google Chrome")
    QString sourceExe; // and its program file ("chrome.exe")
    QString text;      // text, link and colour; for files, their paths, one per line
    QString html;      // the formatting that came with text, if any
    QSize pictureSize; // pictures
    qint64 pictureBytes = 0;
    QByteArray thumb;  // a small PNG of the picture
    quint64 hash = 0;  // to know the same thing when it is copied again
    QString why;       // what made it look secret ("a card number")
    QStringList tags;  // the person's own words for it ("work", "code")
    QString title;     // its name: a snippet's, or one the person gave any item (search finds it by it)
    QString seen;      // the text in a picture, as Windows read it, for search to find
    qint64 forgetAt = 0;  // "Erase it later": erased then (ms since 1970), pinned or not; 0: as the settings say

    // in memory only
    mutable QImage thumbImage;  // the thumbnail, once it was needed
    mutable QString oneLine;  // the first line, made plain, for the list

    bool pinned() const { return flags & flag::Pinned; }
    bool sensitive() const { return flags & flag::Sensitive; }
    bool snippet() const { return flags & flag::Snippet; }
    bool kept() const { return flags & (flag::Pinned | flag::Snippet); }  // stays until it's deleted
    bool privateWindow() const { return flags & flag::PrivateWindow; }
    bool forgetOnce() const { return flags & flag::ForgetOnce; }
    // erased after a while (settings: forgetSecretsMin), unless it's pinned
    bool passing() const { return (sensitive() || privateWindow()) && !(flags & flag::Imported); }
    bool editable() const { return kind == Kind::Text || kind == Kind::Link || kind == Kind::Color; }
    QStringList files() const { return text.split('\n', Qt::SkipEmptyParts); }
    const QString& line() const;  // what the list shows
    QString kindName() const;     // "Text", "Link", …
    QString sizeText() const;     // "128 characters", "1920 × 1080", "3 files"
    bool matches(const QString& words) const;
    bool matches(const search::Query& q) const;  // every word somewhere in it (search.h)
    bool nearly(const search::Query& q) const;
    enum class Found { No, Yes, Close };
    Found find(const search::Query& q) const;  // both at once: each word looked for once   // every word in it, or something close to it

    QByteArray save() const;
    static std::shared_ptr<Entry> load(const QByteArray& b);
    void forget();  // what it holds, overwritten in memory (as far as it isn't shared) and emptied
};
using EntryPtr = std::shared_ptr<Entry>;

namespace entry {
Kind kindOfText(const QString& text);   // a link? a colour? or just text
QColor color(const QString& text);      // for Kind::Color
quint64 hashText(const QString& text);
quint64 hashBytes(const QByteArray& b);
QString when(qint64 ms, bool full = false);  // "Just now", "5 min ago", "Today 14:02"…
QString forgetText(const Entry& e);  // "Erased at 10:41", "Erased after it's used"; empty: it isn't
QString fileName(const QString& words);  // made fit to name a file: nothing Windows refuses, no device names; may be empty
}  // namespace entry
