#include "rules.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QUrl>

#include "entry.h"
#include "i18n.h"

namespace rules {
namespace {
const QStringList WHEN = {QStringLiteral("app"), QStringLiteral("site"), QStringLiteral("words"), QStringLiteral("pattern")};
const QStringList THEN = {QStringLiteral("tag"), QStringLiteral("plain"), QStringLiteral("hide"), QStringLiteral("pin"), QStringLiteral("skip")};

// "https://www.Docs.Google.com/x" or "docs.google.com/" → "docs.google.com"
QString hostOf(QString s) {
    s = s.trimmed().toLower();
    if (s.isEmpty()) return {};
    if (!s.contains(QLatin1String("://"))) s.prepend(QLatin1String("https://"));
    QString h = QUrl(s).host();
    if (h.startsWith(QLatin1String("www."))) h = h.mid(4);
    return h;
}
}  // namespace

bool slowPattern(const QString& p) {
    // A repeat inside a repeat, (a+)+ or (\w+\s?)*, can try more ways to match than there are atoms in the world:
    // on a long copy, Keepsake would stop for minutes at every start. Each group says whether something in it repeats
    // without end (* + {n,}); a group that does, repeated without end itself, is slow.
    QList<bool> repeats{false};  // per open group, the outermost first
    bool group = false, groupRepeats = false;  // what came last was a group, and whether something in it repeats
    for (qsizetype i = 0; i < p.size(); ++i) {
        const QChar c = p[i];
        bool unbounded = false;
        if (c == u'\\') {
            if (i + 1 < p.size() && p[i + 1] == u'Q') {  // \Q...\E: as it's written
                const qsizetype end = p.indexOf(QLatin1String("\\E"), i + 2);
                i = end < 0 ? p.size() : end + 1;
            } else {
                ++i;
            }
            group = false;
            continue;
        }
        if (c == u'[') {  // a class: one character, whatever is in it
            qsizetype j = i + 1;
            if (j < p.size() && p[j] == u'^') ++j;
            if (j < p.size() && p[j] == u']') ++j;
            for (; j < p.size() && p[j] != u']'; ++j)
                if (p[j] == u'\\') ++j;
            i = j;
            group = false;
            continue;
        }
        if (c == u'(') {
            repeats << false;
            group = false;
            continue;
        }
        if (c == u')') {
            groupRepeats = repeats.size() > 1 ? repeats.takeLast() : false;
            if (groupRepeats) repeats.last() = true;  // ((a+)b)+ is as slow
            group = true;
            continue;
        }
        if (c == u'*' || c == u'+') {
            unbounded = true;
        } else if (c == u'{') {
            static const QRegularExpression count(QStringLiteral("\\{\\d+(,(\\d*))?\\}"));
            const auto m = count.match(p, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (!m.hasMatch()) {
                group = false;
                continue;
            }
            unbounded = m.hasCaptured(1) && m.captured(2).isEmpty();
            i += m.capturedLength() - 1;
        } else if (c != u'?') {
            group = false;
            continue;
        }
        // a quantifier; one with + after it (possessive) never goes back, and ? after it (lazy) doesn't change this
        const bool possessive = i + 1 < p.size() && p[i + 1] == u'+';
        if (i + 1 < p.size() && (p[i + 1] == u'+' || p[i + 1] == u'?')) ++i;
        if (unbounded && !possessive) {
            if (group && groupRepeats) return true;
            repeats.last() = true;
        }
        group = false;
    }
    return false;
}

bool valid(const Rule& r) {
    if (!WHEN.contains(r.when) || !THEN.contains(r.then)) return false;
    if (r.match.trimmed().isEmpty()) return false;
    if (r.then == u"tag" && r.tag.trimmed().isEmpty()) return false;
    if (r.when == u"pattern" && (!QRegularExpression(r.match).isValid() || slowPattern(r.match))) return false;
    if (r.when == u"site" && hostOf(r.match).isEmpty()) return false;
    return true;
}

bool sameSite(const QString& host, const QString& want) {
    const QString h = hostOf(host), w = hostOf(want);
    if (h.isEmpty() || w.isEmpty()) return false;
    return h == w || h.endsWith(QLatin1Char('.') + w);
}

bool matches(const Rule& r, const Copy& c) {
    if (!valid(r)) return false;
    if (r.when == u"app") {
        if (c.exe.isEmpty()) return false;
        const QString m = r.match.trimmed();
        return c.exe.compare(m, Qt::CaseInsensitive) == 0 || QFileInfo(c.exe).completeBaseName().compare(QFileInfo(m).completeBaseName(), Qt::CaseInsensitive) == 0;
    }
    if (r.when == u"site") return sameSite(c.site, r.match);
    if (c.text.isEmpty()) return false;  // a picture: no words in it to look for
    if (r.when == u"words") return c.text.contains(r.match.trimmed(), Qt::CaseInsensitive);
    const QRegularExpression re(r.match, QRegularExpression::UseUnicodePropertiesOption);
    return re.match(c.text).hasMatch();
}

Outcome apply(const QList<Rule>& list, const Copy& c) {
    Outcome o;
    for (int i = 0; i < list.size(); ++i) {
        const Rule& r = list[i];
        if (!matches(r, c)) continue;
        if (r.then == u"skip") {
            o.skip = true;
            o.skippedBy = i;
            return o;  // nothing else matters
        }
        if (r.then == u"plain") o.plain = true;
        else if (r.then == u"hide") o.hide = true;
        else if (r.then == u"pin") o.pin = true;
        else if (r.then == u"tag") {
            const QString t = r.tag.simplified().remove(QLatin1Char('#')).left(40);
            if (!t.isEmpty() && !o.tags.contains(t, Qt::CaseInsensitive)) o.tags << t;
        }
    }
    return o;
}

QString siteOf(const QByteArray& cfHtml, const QString& text) {
    // the header comes first, a line for each value, before the HTML itself
    const qsizetype at = cfHtml.indexOf("SourceURL:");
    const qsizetype tag = cfHtml.indexOf('<');
    if (at >= 0 && (tag < 0 || at < tag)) {
        qsizetype end = at + 10;
        while (end < cfHtml.size() && cfHtml[end] != '\r' && cfHtml[end] != '\n') ++end;
        if (const QString h = hostOf(QString::fromUtf8(cfHtml.mid(at + 10, end - at - 10))); !h.isEmpty()) return h;
    }
    if (entry::kindOfText(text) == Kind::Link) {
        const QString t = text.trimmed();
        if (t.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive)) return {};
        return hostOf(t);
    }
    return {};
}

QString whenText(const Rule& r, const QString& appName) {
    const QString m = r.match.trimmed();
    if (r.when == u"app") return tx("Copied in %1").arg(appName.isEmpty() ? m : appName);
    if (r.when == u"site") return tx("Copied from %1").arg(hostOf(m).isEmpty() ? m : hostOf(m));
    if (r.when == u"words") return tx("The text has “%1”").arg(m);
    return tx("The text matches %1").arg(m);
}

QString thenText(const Rule& r) {
    if (r.then == u"tag") return tx("Add the tag #%1").arg(r.tag.simplified().remove(QLatin1Char('#')));
    if (r.then == u"plain") return tx("Keep it as plain text, without its formatting");
    if (r.then == u"hide") return tx("Hide it, like a password");
    if (r.then == u"pin") return tx("Pin it");
    return tx("Don't keep it");
}

const char* icon(const Rule& r) {
    if (r.when == u"app") return "monitor";
    if (r.when == u"site") return "globe";
    if (r.when == u"words") return "font";
    return "code";
}

// "when|then|tag|match": the match last, as it may have anything in it
QList<Rule> load(const QStringList& stored) {
    QList<Rule> list;
    for (const QString& line : stored) {
        const qsizetype a = line.indexOf(u'|'), b = a < 0 ? -1 : line.indexOf(u'|', a + 1), c = b < 0 ? -1 : line.indexOf(u'|', b + 1);
        if (c < 0) continue;
        Rule r;
        r.when = line.left(a);
        r.then = line.mid(a + 1, b - a - 1);
        r.tag = line.mid(b + 1, c - b - 1);
        r.match = line.mid(c + 1);
        if (valid(r)) list << r;
    }
    return list;
}

QStringList store(const QList<Rule>& list) {
    QStringList out;
    for (const Rule& r : list) {
        QString tag = r.tag;
        tag.remove(u'|');
        out << r.when + u'|' + r.then + u'|' + tag + u'|' + r.match;
    }
    return out;
}
}  // namespace rules
