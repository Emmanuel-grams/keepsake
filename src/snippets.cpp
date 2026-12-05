#include "snippets.h"

#include <QDateTime>
#include <QLocale>

#include "i18n.h"

namespace snippets {
namespace {
bool automatic(const QString& name) {
    const QString n = name.toLower();
    return n == u"date" || n == u"time" || n == u"clipboard";
}

// calls f(name) for every field in text, and out(piece) for the text between them, in order
template <typename Field, typename Text>
void walk(const QString& text, Field field, Text out) {
    qsizetype i = 0, from = 0;
    while (i < text.size()) {
        const QChar c = text[i];
        if ((c == u'{' || c == u'}') && i + 1 < text.size() && text[i + 1] == c) {  // a brace itself
            out(text.mid(from, i - from) + c);
            i += 2;
            from = i;
            continue;
        }
        if (c == u'{') {
            const qsizetype end = text.indexOf(u'}', i + 1);
            const QString name = end > i ? text.mid(i + 1, end - i - 1).trimmed() : QString();
            // a field is a short name of letters, digits, spaces, - and _: anything else is just text in braces
            bool ok = !name.isEmpty() && name.size() <= 40;
            for (const QChar ch : name) ok = ok && (ch.isLetterOrNumber() || ch == u' ' || ch == u'-' || ch == u'_');
            if (ok) {
                out(text.mid(from, i - from));
                field(name);
                i = end + 1;
                from = i;
                continue;
            }
        }
        ++i;
    }
    out(text.mid(from));
}
}  // namespace

QStringList fields(const QString& text) {
    QStringList r;
    walk(
        text,
        [&](const QString& name) {
            if (!automatic(name) && !r.contains(name, Qt::CaseInsensitive)) r << name;
        },
        [](const QString&) {});
    return r;
}

bool isTemplate(const QString& text) {
    bool any = false;
    walk(text, [&](const QString&) { any = true; }, [](const QString&) {});
    return any;
}

QString fill(const QString& text, const QHash<QString, QString>& values, const QString& clipboard) {
    QString r;
    const QLocale l = i18n::locale();
    const QDateTime now = QDateTime::currentDateTime();
    walk(
        text,
        [&](const QString& name) {
            const QString n = name.toLower();
            if (n == u"date") r += l.toString(now.date(), QLocale::ShortFormat);
            else if (n == u"time") r += l.toString(now.time(), QLocale::ShortFormat);
            else if (n == u"clipboard") r += clipboard;
            else {
                for (auto it = values.cbegin(); it != values.cend(); ++it)
                    if (it.key().compare(name, Qt::CaseInsensitive) == 0) {
                        r += it.value();
                        break;
                    }
            }
        },
        [&](const QString& piece) { r += piece; });
    return r;
}
}  // namespace snippets
