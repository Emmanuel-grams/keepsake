#include "textops.h"

#include <QCollator>
#include <QJsonDocument>
#include <QStringDecoder>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTextDocument>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <vector>

#include "i18n.h"

namespace textops {
namespace {
bool inWord(QChar c) { return c.isLetterOrNumber() || c.isMark() || c == u'\'' || c == u'’'; }

QStringList lines(const QString& text) {
    QStringList l = text.split(u'\n');
    for (QString& s : l)
        if (s.endsWith(u'\r')) s.chop(1);
    return l;
}

// spaces and tabs inside a line as one space, none at its ends
QString tidyLine(const QString& line) {
    QString r;
    r.reserve(line.size());
    bool space = false;
    for (const QChar c : line) {
        if (c == u' ' || c == u'\t' || c == u' ' || c == u'　' || c == u' ' || c == u' ') {
            space = true;
            continue;
        }
        if (space && !r.isEmpty()) r += u' ';
        space = false;
        r += c;
    }
    return r;
}

QString titleCase(const QString& text) {
    QString r = text.toLower();
    bool start = true;
    for (qsizetype i = 0; i < r.size(); ++i) {
        const QChar c = r[i];
        if (c.isLetter()) {
            if (start) r[i] = c.toTitleCase();
            start = false;
        } else {
            start = !inWord(c);
        }
    }
    return r;
}

QString sentenceCase(const QString& text) {
    QString r = text.toLower();
    bool start = true;  // the next letter begins a sentence
    for (qsizetype i = 0; i < r.size(); ++i) {
        const QChar c = r[i];
        if (c.isLetter()) {
            if (start) r[i] = c.toUpper();
            start = false;
        } else if (c == u'.' || c == u'!' || c == u'?' || c == u'。') {
            start = i + 1 >= r.size() || r[i + 1].isSpace() || r[i + 1] == u'"' || r[i + 1] == u'”' || r[i + 1] == u')';
        } else if (c == u'\n') {
            start = true;
        }
    }
    // "i" on its own is "I"
    static const QRegularExpression lone(QStringLiteral("(?<![\\w'’])i(?=[\\s'’.,;:!?)]|$)"), QRegularExpression::UseUnicodePropertiesOption);
    r.replace(lone, QStringLiteral("I"));
    return r;
}

QString tidy(const QString& text) {
    QStringList out;
    bool blank = false;
    for (const QString& l : lines(text)) {
        const QString t = tidyLine(l);
        if (t.isEmpty()) {
            blank = !out.isEmpty();
            continue;
        }
        if (blank) out << QString();
        blank = false;
        out << t;
    }
    return out.join(u'\n');
}

QString joinLines(const QString& text) {
    QStringList paragraphs, now;
    for (const QString& l : lines(text)) {
        const QString t = tidyLine(l);
        if (t.isEmpty()) {
            if (!now.isEmpty()) paragraphs << now.join(u' ');
            now.clear();
            continue;
        }
        now << t;
    }
    if (!now.isEmpty()) paragraphs << now.join(u' ');
    return paragraphs.join(QStringLiteral("\n\n"));
}

QString sortLines(const QString& text) {
    QStringList l = lines(text);
    l.removeIf([](const QString& s) { return s.trimmed().isEmpty(); });
    QCollator c;
    c.setNumericMode(true);
    c.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(l.begin(), l.end(), [&c](const QString& a, const QString& b) { return c.compare(a, b) < 0; });
    return l.join(u'\n');
}

QString uniqueLines(const QString& text) {
    QStringList out;
    QSet<QString> seen;
    for (const QString& l : lines(text)) {
        if (l.trimmed().isEmpty()) {
            out << l;
            continue;
        }
        const QString key = tidyLine(l);
        if (seen.contains(key)) continue;
        seen.insert(key);
        out << l;
    }
    return out.join(u'\n');
}

// ---- links
bool site(const QString& host, const char* domain) {
    const QLatin1String d(domain);
    return host == d || (host.endsWith(d) && host.size() > d.size() && host[host.size() - d.size() - 1] == u'.');
}

bool anyCountry(const QString& host, const char* name) {  // google.com, google.co.uk, www.amazon.de…
    static QHash<QString, QRegularExpression> cache;
    const QString n = QLatin1String(name);
    auto it = cache.find(n);
    if (it == cache.end()) it = cache.insert(n, QRegularExpression(QStringLiteral("(^|\\.)%1\\.[a-z]{2,3}(\\.[a-z]{2})?$").arg(n)));
    return it->match(host).hasMatch();
}

bool in(const QString& name, std::initializer_list<const char*> list) {
    for (const char* s : list)
        if (name == QLatin1String(s)) return true;
    return false;
}

// a part of the query that only says where the click came from
bool tracking(const QString& name, const QString& host, const QString& path) {
    for (const char* p : {"utm_", "mtm_", "hsa_", "__cft__", "__xts__"})
        if (name.startsWith(QLatin1String(p))) return true;
    if (in(name, {"fbclid", "gclid", "gclsrc", "dclid", "gbraid", "wbraid", "gad_source", "gad_campaignid", "msclkid", "mc_cid", "mc_eid", "yclid",
                  "ysclid", "igshid", "igsh", "_hsenc", "_hsmi", "__hssc", "__hstc", "__hsfp", "mkt_tok", "oly_anon_id", "oly_enc_id", "vero_id",
                  "vero_conv", "rb_clickid", "s_cid", "ttclid", "twclid", "li_fat_id", "epik", "_gl", "srsltid", "wickedid", "irclickid", "_openstat",
                  "ref_src", "ref_url", "_branch_match_id", "_branch_referrer", "mibextid", "__tn__", "spm", "pk_campaign", "pk_kwd", "pk_keyword",
                  "pk_source", "pk_medium", "pk_content", "pk_cid"}))
        return true;
    if (site(host, "youtube.com") || site(host, "youtu.be")) return in(name, {"si", "feature", "pp"});
    if (site(host, "spotify.com")) return in(name, {"si", "nd", "dl_branch"});
    if (site(host, "twitter.com") || site(host, "x.com")) return in(name, {"s", "t"});
    if (site(host, "linkedin.com")) return in(name, {"trk", "trkinfo", "lipi", "trackingid", "refid", "midtoken", "midsig", "trkemail"});
    if (site(host, "tiktok.com"))
        return in(name, {"is_from_webapp", "sender_device", "sender_web_id", "is_copy_url", "share_app_id", "share_link_id", "share_item_id",
                         "social_sharing", "u_code", "_r", "_t", "_d", "refer", "tt_from", "user_id", "timestamp", "checksum", "sec_user_id"});
    if (site(host, "reddit.com")) return in(name, {"share_id", "rdt"});
    if (site(host, "medium.com")) return name == u"source";
    if (anyCountry(host, "google") && path == u"/search")
        return in(name, {"ved", "ei", "sxsrf", "gs_lcrp", "gs_lp", "gs_ssp", "sca_esv", "sca_upv", "uact", "oq", "aqs", "sourceid", "iflsig", "bih", "biw",
                         "dpr", "sclient", "rlz", "sa", "source", "client", "ie", "oe"});
    if (site(host, "bing.com") && path == u"/search")
        return in(name, {"form", "cvid", "pq", "sc", "qs", "sp", "sk", "ghsh", "ghacc", "ghpl", "ghc", "lq"});
    if (anyCountry(host, "amazon"))
        return name.startsWith(QLatin1String("pd_rd_")) || name.startsWith(QLatin1String("pf_rd_")) ||
               in(name, {"content-id", "_encoding", "crid", "sprefix", "qid", "dib", "dib_tag", "ref_"});
    if (anyCountry(host, "ebay")) return in(name, {"_trkparms", "_trksid", "amdata", "mkcid", "mkrid", "mkevt"});
    return false;
}

// ---- comparing
QStringList words(const QString& s) {
    QStringList r;
    auto kind = [](QChar c) { return c.isLetterOrNumber() || c.isMark() || c == u'_' ? 1 : c.isSpace() ? 2 : 3; };
    qsizetype i = 0;
    while (i < s.size()) {
        qsizetype j = i + 1;
        const int k = kind(s[i]);
        if (s[i].isHighSurrogate() && j < s.size()) ++j;
        else if (k != 3)
            while (j < s.size() && kind(s[j]) == k) ++j;
        r << s.mid(i, j - i);
        i = j;
    }
    return r;
}

QStringList withLines(const QString& s) {
    QStringList r;
    qsizetype i = 0;
    while (i < s.size()) {
        qsizetype j = s.indexOf(u'\n', i);
        j = j < 0 ? s.size() : j + 1;
        r << s.mid(i, j - i);
        i = j;
    }
    return r;
}

struct Op {
    Piece::Kind kind;
    QString text;
};

// the longest run both have in common, the classic way; false if it would take too much memory
bool common(const QStringList& a, const QStringList& b, QList<Op>* ops) {
    qsizetype start = 0, endA = a.size(), endB = b.size();
    while (start < endA && start < endB && a[start] == b[start]) ++start;
    while (endA > start && endB > start && a[endA - 1] == b[endB - 1]) --endA, --endB;
    const qsizetype n = endA - start, m = endB - start;
    if (n * m > 6'000'000) return false;
    std::vector<int> len(size_t((n + 1) * (m + 1)), 0);
    auto at = [&](qsizetype i, qsizetype j) -> int& { return len[size_t(i * (m + 1) + j)]; };
    for (qsizetype i = n - 1; i >= 0; --i)
        for (qsizetype j = m - 1; j >= 0; --j)
            at(i, j) = a[start + i] == b[start + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    for (qsizetype i = 0; i < start; ++i) ops->append({Piece::Same, a[i]});
    qsizetype i = 0, j = 0;
    while (i < n && j < m) {
        if (a[start + i] == b[start + j]) {
            ops->append({Piece::Same, a[start + i]});
            ++i, ++j;
        } else if (at(i + 1, j) >= at(i, j + 1)) {
            ops->append({Piece::Removed, a[start + i++]});
        } else {
            ops->append({Piece::Added, b[start + j++]});
        }
    }
    while (i < n) ops->append({Piece::Removed, a[start + i++]});
    while (j < m) ops->append({Piece::Added, b[start + j++]});
    for (qsizetype k = endA; k < a.size(); ++k) ops->append({Piece::Same, a[k]});
    return true;
}

// JSON as it is, without the spaces between its parts: indented, or on one line. Empty: it isn't JSON (an object or a
// list; a number or a word alone isn't worth it). Its keys stay in their order, and its numbers and strings as written.
QString reflowJson(const QString& text, bool indent) {
    const QString t = text.trimmed();
    if (!(t.startsWith('{') && t.endsWith('}')) && !(t.startsWith('[') && t.endsWith(']'))) return {};
    QJsonParseError error;
    QJsonDocument::fromJson(t.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError) return {};
    QString out;
    out.reserve(t.size() * 2);
    int depth = 0;
    const auto newline = [&] {
        if (!indent) return;
        out += '\n';
        out += QString(depth * 2, ' ');
    };
    for (qsizetype i = 0; i < t.size(); ++i) {
        const QChar c = t[i];
        if (c == '"') {  // a string, as it is
            const qsizetype start = i;
            for (++i; i < t.size() && t[i] != '"'; ++i)
                if (t[i] == '\\') ++i;
            out += QStringView(t).mid(start, i - start + 1);
            continue;
        }
        if (c.isSpace()) continue;
        if (c == '{' || c == '[') {
            // an empty one stays as it is: {}
            qsizetype j = i + 1;
            while (j < t.size() && t[j].isSpace()) ++j;
            if (j < t.size() && (t[j] == '}' || t[j] == ']')) {
                out += c;
                out += t[j];
                i = j;
                continue;
            }
            out += c;
            ++depth;
            newline();
        } else if (c == '}' || c == ']') {
            --depth;
            newline();
            out += c;
        } else if (c == ',') {
            out += c;
            newline();
        } else if (c == ':') {
            out += c;
            if (indent) out += ' ';
        } else {
            out += c;
        }
    }
    return out;
}

// what all its lines that aren't blank start with, taken from each of them
QString dedent(const QString& text) {
    QStringList lines = text.split('\n');
    QString common;
    bool first = true;
    for (const QString& l : std::as_const(lines)) {
        if (l.trimmed().isEmpty()) continue;
        qsizetype n = 0;
        while (n < l.size() && (l[n] == ' ' || l[n] == '\t')) ++n;
        if (first) {
            common = l.left(n);
            first = false;
        } else {
            qsizetype k = 0;
            while (k < common.size() && k < n && common[k] == l[k]) ++k;
            common.truncate(k);
        }
        if (common.isEmpty()) return text;
    }
    if (common.isEmpty()) return text;
    for (QString& l : lines) l = l.startsWith(common) ? l.mid(common.size()) : l.trimmed().isEmpty() ? QString() : l;
    return lines.join('\n');
}

QString urlDecode(const QString& text) {
    static const QRegularExpression escaped(QStringLiteral("%[0-9A-Fa-f]{2}"));
    if (!text.contains(escaped)) return text;
    const QByteArray bytes = QByteArray::fromPercentEncoding(text.toUtf8());
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString r = utf8(bytes);
    return utf8.hasError() ? text : r;  // bytes that aren't text: as it was
}

// Base64 (or its URL form, with - and _) that is text when it's decoded: what it is then; else the same
QString base64Decode(const QString& text) {
    QString t = text;
    t.remove(QRegularExpression(QStringLiteral("\\s")));
    static const QRegularExpression form(QStringLiteral("^[A-Za-z0-9+/_-]+={0,2}$"));
    if (t.size() < 4 || !form.match(t).hasMatch()) return text;
    const bool urlForm = t.contains('-') || t.contains('_');
    if (urlForm && (t.contains('+') || t.contains('/'))) return text;
    const auto decoded = QByteArray::fromBase64Encoding(t.toLatin1(), (urlForm ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding) |
                                                                          QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty()) return text;
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString r = utf8(decoded.decoded);
    if (utf8.hasError()) return text;
    for (const QChar c : r)
        if (c.category() == QChar::Other_Control && c != '\n' && c != '\r' && c != '\t') return text;  // not text
    return r;
}
// ---------------------------------------------------------------- numbers
const QLocale* g_numbers = nullptr;
QLocale numbers() { return g_numbers ? *g_numbers : i18n::locale(); }
QChar decimalChar() { return numbers().decimalPoint().startsWith(u',') ? u',' : u'.'; }

// a number as a person writes it: no "e+15", no "57.0", the language's decimal sign; empty if it isn't one
QString written(double v, int decimals = -1) {
    if (!std::isfinite(v)) return {};
    if (std::abs(v) < 1e-12) v = 0;
    QString s;
    if (decimals >= 0) {
        s = QString::number(v, 'f', decimals);
        if (s.contains(u'.')) {
            while (s.endsWith(u'0')) s.chop(1);
            if (s.endsWith(u'.')) s.chop(1);
        }
    } else if (std::abs(v) < 1e15 && std::floor(v) == v) {
        s = QString::number(qint64(v));
    } else {
        s = QString::number(v, 'g', 12);
    }
    if (s == u"-0") s = QStringLiteral("0");
    if (decimalChar() == u',') s.replace(u'.', u',');
    return s;
}

// a sum, read from left to right with the usual order: brackets, powers, × and ÷, + and −. "50 + 10%" is 55, as on a
// calculator; "200 × 15%" is 30
class Calc {
public:
    explicit Calc(const QString& s) : s_(s), dec_(decimalChar()), group_(dec_ == u',' ? u'.' : u',') {}
    bool read(double* v) {
        *v = sum();
        space();
        return ok_ && i_ == s_.size() && std::isfinite(*v);
    }

private:
    void space() {
        while (i_ < s_.size() && s_[i_].isSpace()) ++i_;
    }
    bool eat(QStringView any) {
        space();
        if (i_ < s_.size() && any.contains(s_[i_])) {
            ++i_;
            return true;
        }
        return false;
    }
    bool eatWord(QLatin1StringView w) {
        space();
        if (QStringView(s_).mid(i_, w.size()).compare(w, Qt::CaseInsensitive) != 0) return false;
        i_ += w.size();
        return true;
    }
    double number() {
        space();
        QString d;
        while (i_ < s_.size() && s_[i_].isDigit()) d += s_[i_++];
        // groups of three: 1,200,000
        while (!d.isEmpty() && i_ + 3 < s_.size() && s_[i_] == group_ && s_[i_ + 1].isDigit() && s_[i_ + 2].isDigit() && s_[i_ + 3].isDigit() &&
               (i_ + 4 >= s_.size() || !s_[i_ + 4].isDigit())) {
            d += s_.mid(i_ + 1, 3);
            i_ += 4;
        }
        if (i_ + 1 < s_.size() && s_[i_] == dec_ && s_[i_ + 1].isDigit()) {
            d += u'.';
            ++i_;
            while (i_ < s_.size() && s_[i_].isDigit()) d += s_[i_++];
        }
        if (d.isEmpty() || d.startsWith(u'.')) {
            ok_ = false;
            return 0;
        }
        return d.toDouble();
    }
    double atom() {
        if (eat(u"(")) {
            const double v = sum();
            if (!eat(u")")) ok_ = false;
            return v;
        }
        if (eatWord(QLatin1StringView("sqrt")) || eat(u"\u221a")) {
            const double v = unary();
            if (v < 0) ok_ = false;
            return std::sqrt(v);
        }
        if (eatWord(QLatin1StringView("pi")) || eat(u"\u03c0")) return M_PI;
        return number();
    }
    double power() {
        const double base = atom();
        if (eat(u"^")) return std::pow(base, unary());
        return base;
    }
    double unary() {
        if (eat(u"-\u2212")) return -unary();
        if (eat(u"+")) return unary();
        return power();
    }
    double factor(bool* percent) {
        double v = unary();
        if (eat(u"%")) {
            v /= 100;
            *percent = true;
        }
        return v;
    }
    double product(bool* percent) {
        double v = factor(percent);
        for (;;) {
            bool p = false;
            if (eat(u"*\u00d7\u00b7xX")) {
                v *= factor(&p);
            } else if (eat(u"/\u00f7")) {
                const double r = factor(&p);
                if (r == 0) ok_ = false;
                v /= r;
            } else {
                break;
            }
            *percent = false;
        }
        return v;
    }
    double sum() {
        bool p = false;
        double v = product(&p);
        for (;;) {
            bool rp = false;
            if (eat(u"+")) {
                const double r = product(&rp);
                v += rp ? v * r : r;
            } else if (eat(u"-\u2212\u2013")) {
                const double r = product(&rp);
                v -= rp ? v * r : r;
            } else {
                break;
            }
        }
        return v;
    }

    QString s_;
    qsizetype i_ = 0;
    QChar dec_, group_;
    bool ok_ = true;
};

// the sum in a text, without "=" at its end; empty if the text isn't one. A number alone, a date (2026-12-05) or a
// phone number (+1 555-0100) isn't
QString sumIn(const QString& text, double* v) {
    QString t = text.trimmed();
    if (t.endsWith(u'=')) t = t.chopped(1).trimmed();
    if (t.isEmpty() || t.size() > 300 || t.startsWith(u'+')) return {};
    static const QRegularExpression op(QStringLiteral("[+*/^%\u00d7\u00f7\u00b7\u221a]|sqrt|(?<=[\\d)\\s])[xX](?=[\\s\\d(])"),
                                       QRegularExpression::CaseInsensitiveOption);
    const qsizetype minus = t.mid(1).count(u'-') + t.count(QChar(0x2212)) + t.count(QChar(0x2013));
    const bool other = op.match(t).hasMatch();
    if (!other && minus != 1) return {};  // 2026-12-05, 555-0100-22: not sums
    if (!other && minus == 1 && QRegularExpression(QStringLiteral("^\\d{3,}\\s*-\\s*\\d{3,}$")).match(t).hasMatch()) return {};  // 555-0100
    Calc c(t);
    if (!c.read(v)) return {};
    return t;
}

// metric and US units, both ways, wherever they are in the text: "12 km" → "7.46 mi"
struct Unit {
    const char* names;  // as written after the number, | between them
    const char* to;     // what it becomes
    double factor, offset;
};
const Unit UNITS[] = {
    {"km/h|kph|kmh", "mph", 0.621371192, 0}, {"mph", "km/h", 1.609344, 0},
    {"km|kilometers|kilometres", "mi", 0.621371192, 0}, {"mi|mile|miles", "km", 1.609344, 0},
    {"cm", "in", 0.393700787, 0}, {"mm", "in", 0.0393700787, 0}, {"in|inch|inches", "cm", 2.54, 0},
    {"m|meters|metres", "ft", 3.280839895, 0}, {"ft|feet|foot", "m", 0.3048, 0},
    {"kg|kilograms", "lb", 2.204622622, 0}, {"lb|lbs|pounds", "kg", 0.45359237, 0},
    {"g|grams", "oz", 0.0352739619, 0}, {"oz|ounces", "g", 28.349523125, 0},
    {"ml", "fl oz", 0.0338140227, 0}, {"fl oz", "ml", 29.5735295625, 0},
    {"l|L|liters|litres", "gal", 0.264172052, 0}, {"gal|gallons", "l", 3.785411784, 0},
    {"\u00b0C|\u00baC", "\u00b0F", 1.8, 32}, {"\u00b0F|\u00baF", "\u00b0C", 5.0 / 9, -32.0 * 5 / 9},
};

QString convertUnits(const QString& text) {
    static const QRegularExpression re = [] {
        QStringList names;
        for (const Unit& u : UNITS)
            for (const QString& n : QString::fromUtf8(u.names).split(u'|')) names << QRegularExpression::escape(n);
        std::sort(names.begin(), names.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });  // "km/h" before "km"
        return QRegularExpression(QStringLiteral("(?<![\\w.,])(-?\\d+(?:[.,]\\d+)?)(\\s?)(%1)(?![\\w/])").arg(names.join(u'|')));
    }();
    const QChar dec = decimalChar();
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString unit = m.captured(3);
        const Unit* found = nullptr;
        for (const Unit& u : UNITS)
            if (QString::fromUtf8(u.names).split(u'|').contains(unit)) found = &u;
        if (!found) continue;
        // "1,200 km": a comma before three digits groups them, unless the language's decimal sign is the comma
        QString n = m.captured(1);
        const qsizetype comma = n.indexOf(u',');
        if (comma >= 0) n = dec == u',' || n.size() - comma - 1 != 3 ? n.replace(u',', u'.') : n.remove(u',');
        const double v = n.toDouble() * found->factor + found->offset;
        const QString to = QString::fromUtf8(found->to);
        const QString space = to.startsWith(QChar(0xb0)) ? m.captured(2) : (m.captured(2).isEmpty() && !unit.startsWith(QChar(0xb0)) ? QString() : QStringLiteral(" "));
        out += QStringView(text).mid(last, m.capturedStart() - last);
        out += written(v, std::abs(v) >= 100 ? 1 : 2) + space + to;
        last = m.capturedEnd();
    }
    if (last == 0) return text;
    out += QStringView(text).mid(last);
    return out;
}

// 1234567 → 1,234,567, and back; only numbers of five digits or more are grouped, so years stay as they are
QString groupDigits(const QString& text) {
    static const QRegularExpression re(QStringLiteral("(?<![\\d.,])\\d{5,}(?!\\d)"));
    const QString sep = numbers().groupSeparator();
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        QString n = m.captured(0);
        for (qsizetype i = n.size() - 3; i > 0; i -= 3) n.insert(i, sep);
        out += QStringView(text).mid(last, m.capturedStart() - last) + n;
        last = m.capturedEnd();
    }
    if (last == 0) return text;
    return out + QStringView(text).mid(last);
}

QString ungroupDigits(const QString& text) {
    const QString g = numbers().groupSeparator();
    const QString seps = QRegularExpression::escape(g) + QStringLiteral("\u00a0\u202f'");
    const QRegularExpression re(QStringLiteral("(?<!\\d)\\d{1,3}(?:[%1]\\d{3})+(?!\\d)").arg(seps));
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        QString n = m.captured(0);
        n.removeIf([](QChar c) { return !c.isDigit(); });
        out += QStringView(text).mid(last, m.capturedStart() - last) + n;
        last = m.capturedEnd();
    }
    if (last == 0) return text;
    return out + QStringView(text).mid(last);
}
}  // namespace

void setNumberLocale(const QLocale* l) { g_numbers = l; }

const QList<ChangeInfo>& changes() {
    static const QList<ChangeInfo> list = {
        {Change::Upper, "UPPER CASE", 0, false},
        {Change::Lower, "lower case", 0, false},
        {Change::Title, "Title Case", 0, false},
        {Change::Sentence, "Sentence case", 0, false},
        {Change::Tidy, "Tidy spaces", 1, false},
        {Change::Join, "Join lines", 1, false},
        {Change::Sort, "Sort lines", 1, false},
        {Change::Unique, "Remove repeated lines", 1, false},
        {Change::FormatJson, "Format JSON", 2, true},
        {Change::CompactJson, "Compact JSON", 2, true},
        {Change::Dedent, "Remove extra indentation", 2, true},
        {Change::UrlEncode, "URL encode", 3, false},
        {Change::UrlDecode, "URL decode", 3, true},
        {Change::Base64Encode, "Base64 encode", 3, false},
        {Change::Base64Decode, "Base64 decode", 3, true},
        {Change::Calculate, "Calculate", 4, true},
        {Change::AddResult, "Add the result", 4, true},
        {Change::Units, "Convert units", 4, true},
        {Change::Group, "Group digits", 4, true},
        {Change::Ungroup, "Ungroup digits", 4, true},
    };
    return list;
}

QString apply(Change c, const QString& text) {
    switch (c) {
    case Change::Upper: return text.toUpper();
    case Change::Lower: return text.toLower();
    case Change::Title: return titleCase(text);
    case Change::Sentence: return sentenceCase(text);
    case Change::Tidy: return tidy(text);
    case Change::Join: return joinLines(text);
    case Change::Sort: return sortLines(text);
    case Change::Unique: return uniqueLines(text);
    case Change::FormatJson:
    case Change::CompactJson: {
        const QString r = reflowJson(text, c == Change::FormatJson);
        return r.isEmpty() ? text : r;
    }
    case Change::Dedent: return dedent(text);
    case Change::UrlEncode: return QString::fromLatin1(QUrl::toPercentEncoding(text));
    case Change::UrlDecode: return urlDecode(text);
    case Change::Base64Encode: return QString::fromLatin1(text.toUtf8().toBase64());
    case Change::Base64Decode: return base64Decode(text);
    case Change::Calculate:
    case Change::AddResult: {
        double v = 0;
        const QString sum = sumIn(text, &v);
        if (sum.isEmpty()) return text;
        const QString r = written(v);
        return c == Change::Calculate ? r : sum + QStringLiteral(" = ") + r;
    }
    case Change::Units: return convertUnits(text);
    case Change::Group: return groupDigits(text);
    case Change::Ungroup: return ungroupDigits(text);
    }
    return text;
}

namespace {
// HTML from the clipboard is a web page's: reading it must not fetch what it links to. Qt's document loads style
// sheets (<link>, @import) and background pictures while it reads, from any path, a network one too (where Windows
// would sign in to someone else's server). This one loads nothing.
class NothingLoaded : public QTextDocument {
protected:
    QVariant loadResource(int, const QUrl&) override { return QVariant(); }
};
}  // namespace

QString markdownOf(const QString& html) {
    NothingLoaded d;
    d.setHtml(html);
    QString md = d.toMarkdown(QTextDocument::MarkdownDialectGitHub);
    while (md.endsWith(u'\n') || md.endsWith(u' ')) md.chop(1);
    return md;
}

bool looksLikeCode(const QString& t) {
    int signs = 0, indented = 0;
    for (const QChar c : t.left(2000)) signs += c == '{' || c == '}' || c == ';' || c == '<' || c == '>' || c == '=';
    for (const QString& l : t.left(2000).split('\n')) indented += l.startsWith("    ") || l.startsWith('\t');
    return signs > 6 || indented > 1;
}

QString cleanLink(const QString& text, int* removed) {
    if (removed) *removed = 0;
    const QString t = text.trimmed();
    if (t.size() < 12 || t.size() > 8192) return text;
    for (const QChar c : t)
        if (c.isSpace()) return text;
    if (!t.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) && !t.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) return text;
    const QUrl url(t);
    if (!url.isValid() || url.host().isEmpty()) return text;
    const QString host = url.host().toLower(), path = url.path();
    const qsizetype hash = t.indexOf(u'#');
    const QString fragment = hash >= 0 ? t.mid(hash) : QString();
    const QString rest = hash >= 0 ? t.left(hash) : t;
    const qsizetype q = rest.indexOf(u'?');
    if (q < 0) return text;
    QStringList kept;
    int gone = 0;
    for (const QString& part : rest.mid(q + 1).split(u'&')) {
        if (part.isEmpty()) continue;
        const QString name = QUrl::fromPercentEncoding(part.section(u'=', 0, 0).toUtf8()).toLower();
        if (tracking(name, host, path)) {
            ++gone;
            continue;
        }
        kept << part;
    }
    if (gone == 0) return text;
    if (removed) *removed = gone;
    QString out = rest.left(q);
    if (!kept.isEmpty()) out += u'?' + kept.join(u'&');
    return out + fragment;
}

QList<Piece> compare(const QString& a, const QString& b) {
    QList<Op> ops;
    if (!common(words(a), words(b), &ops)) {
        ops.clear();
        if (!common(withLines(a), withLines(b), &ops)) {
            ops.clear();
            ops.append({Piece::Removed, a});
            ops.append({Piece::Added, b});
        }
    }
    // a space alone between two changes belongs to them, so the change reads as a whole
    for (qsizetype i = 1; i + 1 < ops.size(); ++i)
        if (ops[i].kind == Piece::Same && ops[i - 1].kind != Piece::Same && ops[i + 1].kind != Piece::Same && ops[i].text.trimmed().isEmpty()) {
            const QString s = ops[i].text;
            ops[i].kind = Piece::Removed;
            ops.insert(i + 1, {Piece::Added, s});
            ++i;
        }
    // each run of changes as what went, then what came
    QList<Piece> out;
    QString same, gone, came;
    auto flush = [&] {
        if (!gone.isEmpty()) out.append({Piece::Removed, gone});
        if (!came.isEmpty()) out.append({Piece::Added, came});
        gone.clear();
        came.clear();
    };
    for (const Op& o : std::as_const(ops)) {
        if (o.kind == Piece::Same) {
            flush();
            if (!out.isEmpty() && out.last().kind == Piece::Same) out.last().text += o.text;
            else out.append({Piece::Same, o.text});
        } else {
            (o.kind == Piece::Removed ? gone : came) += o.text;
        }
    }
    flush();
    out.removeIf([](const Piece& p) { return p.text.isEmpty(); });
    return out;
}

QString join(const QStringList& parts, Join how) {
    switch (how) {
    case Join::Lines: return parts.join(u'\n');
    case Join::Paragraphs: return parts.join(QStringLiteral("\n\n"));
    case Join::Spaces:
    case Join::Commas: {
        QStringList t;
        for (const QString& p : parts)
            if (const QString s = tidyLine(QString(p).replace(u'\n', u' ').remove(u'\r')); !s.isEmpty()) t << s;
        return t.join(how == Join::Spaces ? QStringLiteral(" ") : QStringLiteral(", "));
    }
    }
    return parts.join(u'\n');
}
}  // namespace textops
