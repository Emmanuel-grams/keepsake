#include "search.h"

#include <QChar>
#include <QStringView>
#include <QVarLengthArray>
#include <QtCore/qstringalgorithms.h>
#include <algorithm>
#include <array>

namespace search {
namespace {
// accents come off Latin and Greek letters ("é" is "e"), never off others: Cyrillic "й" isn't "и"
bool stripsAccents(char16_t c) { return (c >= 0x00C0 && c <= 0x02AF) || (c >= 0x0370 && c <= 0x03FF) || (c >= 0x1E00 && c <= 0x1EFF); }

char16_t compute(char16_t c) {
    QChar ch(c);
    if (ch.category() == QChar::Mark_NonSpacing && c >= 0x0300 && c <= 0x036F) return 0;  // an accent on its own: dropped
    if (stripsAccents(c))
        for (int depth = 0; depth < 3 && ch.decompositionTag() == QChar::Canonical; ++depth) {
            const QString d = ch.decomposition();
            if (d.isEmpty()) break;
            ch = d.at(0);
        }
    return ch.toLower().unicode();
}

// one letter folded; 0 when it's dropped
char16_t foldOne(char16_t c) {
    if (c < 0x80) return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c;
    static const std::array<char16_t, 0x2000> table = [] {
        std::array<char16_t, 0x2000> t{};
        for (int i = 0; i < 0x2000; ++i) t[i] = compute(char16_t(i));
        return t;
    }();
    if (c < 0x2000) return table[c];
    if (c >= 0xFF01 && c <= 0xFF5E) return foldOne(char16_t(c - 0xFEE0));  // full-width Latin letters and digits
    if (QChar::isSurrogate(c)) return c;
    return QChar(c).toLower().unicode();
}

bool inWord(QChar c) {
    const char16_t u = c.unicode();
    if (u < 0x80) return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') || (u >= u'0' && u <= u'9');
    return c.isLetterOrNumber() || (u >= 0x0300 && u <= 0x036F);
}

// a quick bound before prefixDistance: a letter of the query that the word's start hasn't got at all is one to change
// (letters share 64 bits, so two may count as one: the bound is never too high, only sometimes too low)
quint64 bit(char16_t c) { return quint64(1) << (c & 63); }
struct Letters {
    QVarLengthArray<quint64, 16> bits;
    explicit Letters(QStringView q) {
        for (const QChar c : q) bits.append(bit(c.unicode()));
    }
    bool tooFar(QStringView word, int limit) const {
        quint64 have = 0;
        const qsizetype n = std::min<qsizetype>(word.size(), bits.size() + limit);  // a close start is at most that long
        for (qsizetype i = 0; i < n; ++i) have |= bit(word[i].unicode());
        int missing = 0;
        for (const quint64 b : bits)
            if (!(have & b) && ++missing > limit) return true;
        return false;
    }
};

constexpr int LONGEST = 64;  // longer "words" (a hash, a long URL part) aren't compared letter by letter
constexpr qsizetype SCANNED = 100000;  // of a very long text, the start is looked through for close matches
}  // namespace

QString fold(QStringView s) {
    QString out;
    out.reserve(s.size());
    for (const QChar c : s)
        if (const char16_t f = foldOne(c.unicode())) out += QChar(f);
    return out;
}

namespace {
QString foldMapped(QStringView s, QList<int>* origin) {
    QString out;
    out.reserve(s.size());
    origin->clear();
    for (qsizetype i = 0; i < s.size(); ++i)
        if (const char16_t f = foldOne(s[i].unicode())) {
            out += QChar(f);
            origin->append(int(i));
        }
    return out;
}
}  // namespace

int slackFor(const QString& w) {
    for (const QChar c : w)
        if (!c.isLetterOrNumber() || c.unicode() >= 0x2E80) return 0;  // "#tag", "e-mail", or Chinese, Japanese, Korean
    return w.size() <= 4 ? 0 : w.size() <= 8 ? 1 : 2;
}

bool Query::forgiving() const { return std::any_of(slack.cbegin(), slack.cend(), [](int s) { return s > 0; }); }

Query parse(const QString& typed) {
    Query q;
    for (const QString& raw : typed.simplified().split(u' ', Qt::SkipEmptyParts)) {
        const QString f = fold(raw);
        if (f.isEmpty()) continue;
        q.words << f;
        q.slack << slackFor(f);
    }
    if (q.forgiving()) q.close = std::make_shared<const Close>(q);
    return q;
}

bool contains(QStringView text, const QString& w) {
    if (w.isEmpty()) return true;
    if (text.size() < w.size()) return false;
    if (text.contains(w, Qt::CaseInsensitive)) return true;
    // the accents and full-width letters, only in text that has any
    if (QtPrivate::isAscii(text)) return false;
    return fold(text).contains(w);
}

int prefixDistance(QStringView q, QStringView w, int limit) {
    const int m = int(q.size()), n = int(w.size());
    if (m > LONGEST || limit < 0) return limit + 1;
    if (m == 0) return 0;
    // rows over the word's letters, columns over the query's: the query read whole against each start of the word
    std::array<int, LONGEST + 1> a{}, b{}, c{};
    int *before = a.data(), *prev = b.data(), *cur = c.data();
    for (int i = 0; i <= m; ++i) prev[i] = i;
    int best = prev[m];
    const int rows = std::min(n, m + limit);
    for (int j = 1; j <= rows; ++j) {
        cur[0] = j;
        int lowest = j;
        for (int i = 1; i <= m; ++i) {
            const int cost = q[i - 1] == w[j - 1] ? 0 : 1;
            int v = std::min({prev[i] + 1, cur[i - 1] + 1, prev[i - 1] + cost});
            if (i > 1 && j > 1 && q[i - 1] == w[j - 2] && q[i - 2] == w[j - 1]) v = std::min(v, before[i - 2] + 1);  // two swapped
            cur[i] = v;
            lowest = std::min(lowest, v);
        }
        best = std::min(best, cur[m]);
        if (lowest > limit) break;  // it only gets further from here
        std::swap(before, prev);
        std::swap(prev, cur);
    }
    return std::min(best, limit + 1);
}

namespace {
// each word of the text, folded, with where it starts and how long it is there; stop by returning true
template <typename F>
bool eachWord(QStringView text, F&& f) {
    std::array<char16_t, LONGEST> buf{};
    int n = 0;
    qsizetype start = -1;
    bool tooLong = false;
    const qsizetype end = std::min(text.size(), SCANNED);
    for (qsizetype i = 0; i <= end; ++i) {
        if (i < end && inWord(text[i])) {
            if (start < 0) start = i;
            if (const char16_t c = foldOne(text[i].unicode())) {
                if (n < LONGEST) buf[n++] = c;
                else tooLong = true;
            }
            continue;
        }
        if (start >= 0 && n > 0 && !tooLong && f(QStringView(buf.data(), n), start, i - start)) return true;
        n = 0;
        start = -1;
        tooLong = false;
    }
    return false;
}
}  // namespace

bool close(QStringView text, const QString& w, int slack) {
    if (slack <= 0 || w.isEmpty() || w.size() > LONGEST) return false;
    const int shortest = int(w.size()) - slack;
    const Letters letters(w);
    return eachWord(text, [&](QStringView word, qsizetype, qsizetype) {
        return word.size() >= shortest && !letters.tooFar(word, slack) && prefixDistance(w, word, slack) <= slack;
    });
}

struct Close::One {
    int index;
    QString word;
    int slack, shortest;
    Letters letters;
};

Close::Close(const Query& q) {
    for (int i = 0; i < std::min<int>(int(q.words.size()), 64); ++i) {
        const QString& w = q.words[i];
        const int slack = q.slack.value(i);
        if (slack <= 0 || w.isEmpty() || w.size() > LONGEST) continue;
        words_.push_back({i, w, slack, int(w.size()) - slack, Letters(w)});
        all_ |= quint64(1) << i;
    }
}

Close::~Close() = default;

quint64 Close::in(QStringView text, quint64 found) const {
    if ((found & all_) == all_) return found;
    eachWord(text, [&](QStringView word, qsizetype, qsizetype) {
        for (const One& o : words_)
            if (!(found >> o.index & 1) && word.size() >= o.shortest && !o.letters.tooFar(word, o.slack) && prefixDistance(o.word, word, o.slack) <= o.slack)
                found |= quint64(1) << o.index;
        return (found & all_) == all_;
    });
    return found;
}

QList<Span> spans(const QString& text, const Query& q) {
    QList<Span> out;
    if (q.empty() || text.isEmpty()) return out;
    QList<int> origin;
    const QString f = foldMapped(text, &origin);
    for (int k = 0; k < q.words.size(); ++k) {
        QString w = q.words[k];
        if (w.startsWith(u'#') && w.size() > 1) w.remove(0, 1);  // a tag, looked for in a text
        if (const qsizetype at = f.indexOf(w); at >= 0) {
            const int from = origin[at];
            int to = origin[at + w.size() - 1] + 1;
            while (to < text.size() && foldOne(text[to].unicode()) == 0) ++to;  // an accent typed after the last letter
            out.append({from, to - from});
            continue;
        }
        const int slack = q.slack.value(k);
        if (slack <= 0) continue;
        const int shortest = int(w.size()) - slack;
        const Letters letters(w);
        eachWord(text, [&](QStringView word, qsizetype start, qsizetype length) {
            if (word.size() < shortest || letters.tooFar(word, slack) || prefixDistance(w, word, slack) > slack) return false;
            out.append({int(start), int(length)});
            return true;
        });
    }
    std::sort(out.begin(), out.end(), [](const Span& a, const Span& b) { return a.start < b.start; });
    return out;
}
}  // namespace search
