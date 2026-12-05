// The translations are tables, one per language: translations/<id>.tsv, built into the program, and any in the
// translations folder of Keepsake's data (someone's own, or a better one: it wins). A line is the English, a tab, and
// the language's words; \n, \t and \\ stand for a new line, a tab and a backslash. A line "#name<tab>Deutsch" names the
// language; other lines starting with # are notes. What a table lacks stays English.
#include "i18n.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QTextStream>

namespace {
QHash<QString, QString> g_words;
QHash<QString, QString> g_back;  // the other way round, made when first asked
QString g_current = QStringLiteral("en");
QString g_folder;
QFile* g_missing = nullptr;  // EGCLIP_TX_MISSING: what was asked for and isn't there, for the translators
QSet<QString> g_told;

QString unescape(const QString& s) {
    QString r;
    r.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] == u'\\' && i + 1 < s.size()) {
            const QChar c = s[++i];
            r += c == u'n' ? QChar(u'\n') : c == u't' ? QChar(u'\t') : c;
        } else {
            r += s[i];
        }
    }
    return r;
}

// the files that hold a language: the built-in one, then the person's own
QStringList filesFor(const QString& id) {
    QStringList r;
    const QString builtIn = QStringLiteral(":/translations/%1.tsv").arg(id);
    if (QFile::exists(builtIn)) r << builtIn;
    if (!g_folder.isEmpty()) {
        const QString own = QDir(g_folder).filePath(id + QStringLiteral(".tsv"));
        if (QFile::exists(own)) r << own;
    }
    return r;
}

// a table's name line, or its id
QString nameOf(const QString& file, const QString& id) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return id;
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    for (int i = 0; i < 20 && !in.atEnd(); ++i) {
        const QString line = in.readLine();
        if (line.startsWith(QStringLiteral("#name\t"))) return line.mid(6).trimmed();
    }
    return id;
}

void load(const QString& file, QHash<QString, QString>* into) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    while (!in.atEnd()) {
        const QString line = in.readLine();
        if (line.isEmpty() || line.startsWith(u'#')) continue;
        const qsizetype tab = line.indexOf(u'\t');
        if (tab <= 0) continue;
        const QString to = unescape(line.mid(tab + 1));
        if (!to.isEmpty()) into->insert(unescape(line.left(tab)), to);
    }
}
}  // namespace

QString tx(const QString& s) {
    if (g_current == u"en" && !g_missing) return s;
    const auto it = g_words.constFind(s);
    if (it != g_words.constEnd()) return *it;
    if (g_missing && !s.trimmed().isEmpty() && !g_told.contains(s)) {
        g_told.insert(s);
        QString line = s;
        line.replace(u'\\', QStringLiteral("\\\\")).replace(u'\n', QStringLiteral("\\n")).replace(u'\t', QStringLiteral("\\t"));
        g_missing->write(line.toUtf8() + '\n');
        g_missing->flush();
    }
    return s;
}

namespace i18n {
const QVector<Language>& languages() {
    static QVector<Language> v;
    v.clear();
    v.append({QStringLiteral("en"), QStringLiteral("English")});
    QStringList ids;
    for (const QString& f : QDir(QStringLiteral(":/translations")).entryList({QStringLiteral("*.tsv")}, QDir::Files, QDir::Name)) ids << f.chopped(4);
    if (!g_folder.isEmpty())
        for (const QString& f : QDir(g_folder).entryList({QStringLiteral("*.tsv")}, QDir::Files, QDir::Name))
            if (!ids.contains(f.chopped(4))) ids << f.chopped(4);
    for (const QString& id : std::as_const(ids)) {
        if (id == u"en") continue;
        const QStringList files = filesFor(id);
        if (!files.isEmpty()) v.append({id, nameOf(files.first(), id)});
    }
    std::sort(v.begin() + 1, v.end(), [](const Language& a, const Language& b) { return a.name.localeAwareCompare(b.name) < 0; });
    return v;
}

void setFolder(const QString& dir) { g_folder = dir; }

// the table that fits a language Windows names ("pt-BR"): "pt-BR" itself, else "pt"
static QString fitting(const QString& wanted) {
    const QString w = QString(wanted).replace(u'_', u'-');
    for (const Language& l : languages())
        if (l.id.compare(w, Qt::CaseInsensitive) == 0) return l.id;
    const QString lang = w.section(u'-', 0, 0);
    for (const Language& l : languages())
        if (l.id.compare(lang, Qt::CaseInsensitive) == 0 || l.id.section(u'-', 0, 0).compare(lang, Qt::CaseInsensitive) == 0) return l.id;
    return {};
}

void set(const QString& id) {
    QString chosen = id.isEmpty() ? QString() : fitting(id);
    if (id.isEmpty())
        for (const QString& ui : QLocale::system().uiLanguages()) {
            chosen = fitting(ui);
            if (!chosen.isEmpty()) break;
        }
    if (chosen.isEmpty()) chosen = QStringLiteral("en");
    g_words.clear();
    g_back.clear();
    g_current = chosen;
    if (chosen != u"en")
        for (const QString& f : filesFor(chosen)) load(f, &g_words);
    const QString missing = qEnvironmentVariable("EGCLIP_TX_MISSING");
    if (!missing.isEmpty() && !g_missing) {
        g_missing = new QFile(missing);
        if (!g_missing->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            delete g_missing;
            g_missing = nullptr;
        }
    }
}

QString current() { return g_current; }

QString english(const QString& shown) {
    if (g_words.isEmpty()) return shown;
    if (g_back.isEmpty())
        for (auto it = g_words.cbegin(); it != g_words.cend(); ++it) g_back.insert(it.value(), it.key());
    return g_back.value(shown, shown);
}

QLocale locale() {
    // dates and numbers as Windows says, unless Keepsake speaks another language than Windows does
    const QLocale system = QLocale::system();
    if (g_current == u"en" || system.name().startsWith(g_current.section(u'-', 0, 0))) return system;
    return QLocale(g_current);
}
}  // namespace i18n
