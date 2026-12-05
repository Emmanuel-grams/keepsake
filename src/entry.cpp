#include "entry.h"

#include <QUrl>

#include <algorithm>

#include <QColor>
#include <QDataStream>
#include <QDateTime>
#include <QFileInfo>
#include <QRegularExpression>

#include "crypto.h"
#include "i18n.h"
#include "search.h"

namespace {
// 1: until tags and snippets; 2: with them; 3: with the text read in a picture; 4: with the time it's erased. An item
// is written as 2 or 3 when it has nothing of the newer ones, so the versions before can still read it
constexpr quint8 FORMAT = 4;
}

const QString& Entry::line() const {
    if (!oneLine.isEmpty() || text.isEmpty()) return oneLine;
    if (kind == Kind::Files) {
        const QStringList f = files();
        oneLine = f.size() == 1 ? QFileInfo(f[0]).fileName() : QFileInfo(f[0]).fileName() + tx(" and %1 more").arg(f.size() - 1);
        if (oneLine.isEmpty() && !f.isEmpty()) oneLine = f[0];
        return oneLine;
    }
    // the first lines with something in them, made into one, and only as much as a row can show
    QString s = text.left(600);
    s.replace(QLatin1Char('\t'), QLatin1Char(' '));
    QString out;
    out.reserve(200);
    bool space = false;
    for (const QChar c : std::as_const(s)) {
        if (c.isSpace() || c.category() == QChar::Other_Control) {
            space = !out.isEmpty();
            continue;
        }
        if (space) out += QLatin1Char(' ');
        space = false;
        out += c;
        if (out.size() >= 300) break;
    }
    oneLine = out.isEmpty() ? tx("(only spaces)") : out;
    return oneLine;
}

QString Entry::kindName() const {
    switch (kind) {
    case Kind::Text: return flags & flag::Formatted ? tx("Formatted text") : tx("Text");
    case Kind::Link: return tx("Link");
    case Kind::Picture: return tx("Picture");
    case Kind::Files: return files().size() == 1 ? tx("File") : tx("Files");
    case Kind::Color: return tx("Colour");
    }
    return {};
}

QString Entry::sizeText() const {
    const QLocale l = i18n::locale();
    switch (kind) {
    case Kind::Picture: return QStringLiteral("%1 × %2").arg(pictureSize.width()).arg(pictureSize.height());
    case Kind::Files: {
        const int n = int(files().size());
        return n == 1 ? tx("1 file") : tx("%1 files").arg(l.toString(n));
    }
    case Kind::Color: return text.trimmed();
    case Kind::Link: return QUrl(text.trimmed()).host();
    case Kind::Text: {
        const qsizetype n = text.size();
        return n == 1 ? tx("1 character") : tx("%1 characters").arg(l.toString(n));
    }
    }
    return {};
}

bool Entry::matches(const QString& words) const { return matches(search::parse(words)); }

namespace {
// in the item somewhere: its text and the text in its picture (not a hidden item's), the app, the kind, the name, a tag
bool hasWord(const Entry& e, const QString& w) {
    if (!e.sensitive() && (search::contains(e.text, w) || search::contains(e.seen, w))) return true;
    if (search::contains(e.source, w) || search::contains(e.sourceExe, w)) return true;
    if (search::contains(e.kindName(), w) || search::contains(e.title, w)) return true;
    // a tag, or part of one ("#later" finds "read later"), with # or without
    const QString part = w.startsWith(u'#') ? w.mid(1) : w;
    return !part.isEmpty() && std::any_of(e.tags.cbegin(), e.tags.cend(), [&](const QString& t) { return search::contains(t, part); });
}

// the words (bits, as search::Close has them) close to a word of the item, added to found
quint64 near(const Entry& e, const search::Close& c, quint64 found) {
    if (!e.sensitive()) found = c.in(e.seen, c.in(e.text, found));
    found = c.in(e.title, c.in(e.source, found));
    for (const QString& t : e.tags) found = c.in(t, found);
    return found;
}
}  // namespace

bool Entry::matches(const search::Query& q) const {
    for (const QString& w : q.words)
        if (!hasWord(*this, w)) return false;
    return true;
}

bool Entry::nearly(const search::Query& q) const { return find(q) == Found::Close; }

Entry::Found Entry::find(const search::Query& q) const {
    // the words as typed first, all of them: the slower look for close ones only when none is missing for good
    quint64 found = 0;
    bool all = true;
    for (int i = 0; i < q.words.size(); ++i) {
        if (hasWord(*this, q.words[i])) {
            if (i < 64) found |= quint64(1) << i;
            continue;
        }
        if (q.slack.value(i) <= 0 || i >= 64 || !q.close) return Found::No;
        all = false;
    }
    if (all) return Found::Yes;
    const quint64 every = q.words.size() >= 64 ? ~quint64(0) : (quint64(1) << q.words.size()) - 1;
    return near(*this, *q.close, found) == every ? Found::Close : Found::No;
}

void Entry::forget() {
    crypto::wipe(text);
    crypto::wipe(html);
    crypto::wipe(why);
    crypto::wipe(title);
    crypto::wipe(seen);
    for (QString& t : tags) crypto::wipe(t);
    tags.clear();
    crypto::wipe(oneLine);
    crypto::wipe(thumb);
    thumbImage = QImage();
}

QByteArray Entry::save() const {
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d.setVersion(QDataStream::Qt_6_5);
    const quint8 format = forgetAt ? 4 : seen.isEmpty() ? 2 : 3;
    d << format << id << time << first << quint8(kind) << flags << uses << source << sourceExe << text << html << pictureSize << pictureBytes
      << thumb << hash << why << tags << title;
    if (format >= 3) d << seen;
    if (format >= 4) d << forgetAt;
    return b;
}

EntryPtr Entry::load(const QByteArray& b) {
    QDataStream d(b);
    d.setVersion(QDataStream::Qt_6_5);
    quint8 format = 0, kind = 0;
    d >> format;
    if (format < 1 || format > FORMAT) return nullptr;
    auto e = std::make_shared<Entry>();
    d >> e->id >> e->time >> e->first >> kind >> e->flags >> e->uses >> e->source >> e->sourceExe >> e->text >> e->html >> e->pictureSize >>
        e->pictureBytes >> e->thumb >> e->hash >> e->why;
    if (format >= 2) d >> e->tags >> e->title;
    if (format >= 3) d >> e->seen;
    if (format >= 4) d >> e->forgetAt;
    if (d.status() != QDataStream::Ok || kind < 1 || kind > 5) return nullptr;
    e->kind = Kind(kind);
    return e;
}

namespace entry {
Kind kindOfText(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t.size() > 2048) return Kind::Text;
    static const QRegularExpression link(QStringLiteral(R"(^(https?://|ftp://|mailto:|www\.)\S+$)"), QRegularExpression::CaseInsensitiveOption);
    if (link.match(t).hasMatch()) return Kind::Link;
    if (color(t).isValid()) return Kind::Color;
    return Kind::Text;
}

QColor color(const QString& text) {
    const QString t = text.trimmed();
    if (t.size() > 40) return {};
    static const QRegularExpression hex(QStringLiteral(R"(^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$)"));
    if (hex.match(t).hasMatch()) {
        if (t.size() == 9) {  // #rrggbbaa, as CSS writes it
            QColor c(t.left(7));
            c.setAlpha(t.mid(7).toInt(nullptr, 16));
            return c;
        }
        return QColor(t);
    }
    static const QRegularExpression rgb(QStringLiteral(R"(^rgba?\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})\s*(?:,\s*([0-9.]+%?)\s*)?\)$)"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = rgb.match(t); m.hasMatch()) {
        const int r = m.captured(1).toInt(), g = m.captured(2).toInt(), b = m.captured(3).toInt();
        if (r > 255 || g > 255 || b > 255) return {};
        QColor c(r, g, b);
        if (m.capturedLength(4)) {
            QString a = m.captured(4);
            c.setAlphaF(float(qBound(0.0, a.endsWith('%') ? a.chopped(1).toDouble() / 100 : a.toDouble(), 1.0)));
        }
        return c;
    }
    return {};
}

// FNV-1a, 64 bits: quick, and the same in every run (qHash isn't)
quint64 hashBytes(const QByteArray& b) {
    quint64 h = 1469598103934665603ull;
    for (const char c : b) {
        h ^= quint8(c);
        h *= 1099511628211ull;
    }
    return h;
}

quint64 hashText(const QString& text) {
    quint64 h = 1469598103934665603ull;
    for (const QChar c : text) {
        h ^= c.unicode();
        h *= 1099511628211ull;
    }
    return h;
}

QString fileName(const QString& words) {
    static const QString bad = QStringLiteral("<>:\"/\\|?*");
    QString r;
    for (const QChar c : words.simplified())
        if (c.unicode() >= 32 && !bad.contains(c)) r += c;
    r = r.trimmed();
    while (r.endsWith(u'.') || r.endsWith(u' ')) r.chop(1);  // Windows drops them, and "x." would be "x"
    // CON, NUL, COM1 and the like are devices, not files, with an extension too ("nul.txt") on older Windows
    static const QRegularExpression device(QStringLiteral("^(con|prn|aux|nul|conin\\$|conout\\$|(com|lpt)[0-9\\x{b9}\\x{b2}\\x{b3}])$"),
                                           QRegularExpression::CaseInsensitiveOption);
    if (device.match(r.section(u'.', 0, 0).trimmed()).hasMatch()) r.prepend(u'_');
    return r;
}

QString forgetText(const Entry& e) {
    if (e.forgetOnce()) return tx("Erased after it's used");
    if (!e.forgetAt) return {};
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(e.forgetAt).toLocalTime();
    const QLocale l = i18n::locale();
    const qint64 days = QDate::currentDate().daysTo(t.date());
    if (days <= 0) return tx("Erased at %1").arg(l.toString(t.time(), QLocale::ShortFormat));
    if (days == 1) return tx("Erased tomorrow at %1").arg(l.toString(t.time(), QLocale::ShortFormat));
    return tx("Erased on %1").arg(l.toString(t.date(), QLocale::ShortFormat));
}

QString when(qint64 ms, bool full) {
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(ms).toLocalTime(), now = QDateTime::currentDateTime();
    const QLocale l = i18n::locale();
    const QString time = l.toString(t.time(), QLocale::ShortFormat);
    if (full) {
        // the long date and the time to the second, as the language writes them; not the time zone, which some
        // languages spell out in five words
        QString clock = l.timeFormat(QLocale::ShortFormat);
        if (!clock.contains(u's')) clock.replace(QStringLiteral("mm"), QStringLiteral("mm:ss"));
        return l.toString(t.date(), QLocale::LongFormat) + QStringLiteral(", ") + l.toString(t.time(), clock);
    }
    const qint64 ago = t.secsTo(now);
    if (ago < 45) return tx("Just now");
    if (ago < 3600) return tx("%1 min ago").arg(qMax<qint64>(1, (ago + 30) / 60));
    const qint64 days = t.date().daysTo(now.date());
    if (days == 0) return tx("Today %1").arg(time);
    if (days == 1) return tx("Yesterday %1").arg(time);
    if (days < 7) return QStringLiteral("%1 %2").arg(l.dayName(t.date().dayOfWeek(), QLocale::ShortFormat), time);
    return l.toString(t.date(), t.date().year() == now.date().year() ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
}
}  // namespace entry
