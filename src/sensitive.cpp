#include "sensitive.h"

#include <QHash>
#include <QRegularExpression>
#include <cmath>

#include "i18n.h"

namespace sensitive {
bool luhn(const QString& digits) {
    int sum = 0;
    bool twice = false;
    for (qsizetype i = digits.size() - 1; i >= 0; --i) {
        const int d = digits[i].digitValue();
        if (d < 0) return false;
        int v = twice ? d * 2 : d;
        if (v > 9) v -= 9;
        sum += v;
        twice = !twice;
    }
    return digits.size() >= 13 && sum % 10 == 0;
}

namespace {
struct Rule {
    QRegularExpression re;
    const char* what;
};

const QList<Rule>& rules() {
    static const QList<Rule> r = [] {
        auto rx = [](const char* p) { return QRegularExpression(QString::fromLatin1(p)); };
        return QList<Rule>{
            {rx(R"(-----BEGIN (?:[A-Z]+ )*PRIVATE KEY(?: BLOCK)?-----)"), "a private key"},
            {rx(R"(\b(?:AKIA|ASIA|ABIA|ACCA)[0-9A-Z]{16}\b)"), "an access key"},
            {rx(R"(\bgh[pousr]_[A-Za-z0-9]{36,}\b|\bgithub_pat_[A-Za-z0-9_]{40,}\b)"), "an access token"},
            {rx(R"(\bglpat-[A-Za-z0-9_\-]{20,}\b)"), "an access token"},
            {rx(R"(\bxox[abposr]-[A-Za-z0-9-]{10,}\b)"), "an access token"},
            {rx(R"(\b(?:sk|rk)_live_[A-Za-z0-9]{16,}\b)"), "a payment key"},
            {rx(R"(\bAIza[0-9A-Za-z_\-]{35}\b)"), "an API key"},
            {rx(R"(\bsk-(?:ant-|proj-)?[A-Za-z0-9_\-]{20,}\b)"), "an API key"},
            {rx(R"(\beyJ[A-Za-z0-9_\-]{8,}\.eyJ[A-Za-z0-9_\-]{8,}\.[A-Za-z0-9_\-]{8,}\b)"), "a sign-in token"},
            {rx(R"((?i)\b(?:password|passwd|pwd|secret|api[_-]?key|token)\s*[:=]\s*\S{6,})"), "a password"},
            {rx(R"(\b\d{3}-\d{2}-\d{4}\b)"), "an identity number"},
        };
    }();
    return r;
}

// one word, as long as passwords are, made of several kinds of character and hard to guess
bool looksLikePassword(const QString& t) {
    if (t.size() < 8 || t.size() > 64) return false;
    bool lower = false, upper = false, digit = false, symbol = false;
    for (const QChar c : t) {
        if (c.isSpace()) return false;
        if (c.isLower()) lower = true;
        else if (c.isUpper()) upper = true;
        else if (c.isDigit()) digit = true;
        else symbol = true;
    }
    if (int(lower) + int(upper) + int(digit) + int(symbol) < 3) return false;
    // things that only look like it: addresses, paths, numbers with separators, file names, code
    static const QRegularExpression ordinary(QStringLiteral(
        R"(^(?:[a-z][a-z0-9+.\-]*://|www\.|[A-Za-z]:\\|\\\\|/|~/)|@[\w\-]+\.\w|^[\w\-]+\.(?:exe|dll|txt|png|jpe?g|pdf|docx?|xlsx?|cpp|h|py|js|ts|json|md)$|^[\d\s.,:/\-+()%]+$|^[A-Za-z_]\w*\(\)?;?$|^[a-z]+(?:[A-Z][a-z]+)+\d*$|^[A-Z][a-z]+(?:[A-Z][a-z]+)+\d*$|^[a-z]+(?:_[a-z0-9]+)+$)"));
    if (ordinary.match(t).hasMatch()) return false;
    // how surprising its characters are, per character
    QHash<QChar, int> seen;
    for (const QChar c : t) ++seen[c];
    double bits = 0;
    for (int n : std::as_const(seen)) {
        const double p = double(n) / double(t.size());
        bits -= p * std::log2(p);
    }
    return bits >= 2.8;
}
}  // namespace

QString check(const QString& text) {
    if (text.size() > 20000) return {};  // long texts are documents, not secrets
    for (const Rule& r : rules())
        if (r.re.match(text).hasMatch()) return tx(r.what);
    // card numbers: 13 to 19 digits, perhaps in groups
    static const QRegularExpression card(QStringLiteral(R"((?<![\d\-])(?:\d[ \-]?){12,18}\d(?![\d\-]))"));
    for (auto it = card.globalMatch(text); it.hasNext();) {
        QString digits = it.next().captured(0);
        digits.remove(QLatin1Char(' ')).remove(QLatin1Char('-'));
        if (digits.size() >= 13 && digits.size() <= 19 && luhn(digits)) return tx("a card number");
    }
    if (looksLikePassword(text.trimmed())) return tx("a password");
    return {};
}
}  // namespace sensitive
