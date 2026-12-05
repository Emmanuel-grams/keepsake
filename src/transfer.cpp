#include "transfer.h"

#include <cctype>

#include <QBuffer>
#include <QDataStream>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTextStream>

#include <QImageWriter>

#include "i18n.h"
#include "sensitive.h"
#include "textops.h"
#include "version.h"

namespace transfer {
namespace {
constexpr qint64 MAX_PLAIN = 256ll * 1024 * 1024;

EntryPtr textEntry(const QString& text, qint64 time) {
    auto e = std::make_shared<Entry>();
    e->text = text;
    e->kind = entry::kindOfText(text);
    e->time = e->first = time;
    e->hash = entry::hashText(text);
    return e;
}

QString decode(const QByteArray& b) {
    // UTF-8 unless it says otherwise (a byte order mark), or isn't
    QStringDecoder d(QStringDecoder::encodingForData(b).value_or(QStringConverter::Utf8));
    QString s = d(b);
    if (d.hasError()) s = QString::fromLocal8Bit(b);
    if (s.startsWith(QChar(0xfeff))) s.remove(0, 1);
    return s;
}

QString pick(const QJsonObject& o, std::initializer_list<const char*> names) {
    for (auto n : names) {
        const QJsonValue v = o.value(QLatin1String(n));
        if (v.isString()) return v.toString();
        if (v.isDouble()) return QString::number(qint64(v.toDouble()));
    }
    return {};
}

bool pickFlag(const QJsonObject& o, std::initializer_list<const char*> names) {
    for (auto n : names)
        if (o.value(QLatin1String(n)).toBool()) return true;
    return false;
}

Loaded readJson(const QByteArray& data) {
    Loaded r;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError) {
        r.error = tx("The file isn't valid JSON: %1.").arg(err.errorString());
        return r;
    }
    QJsonArray list;
    if (doc.isArray()) list = doc.array();
    else
        for (const char* k : {"items", "entries", "history", "clips", "data"})
            if (doc.object().value(QLatin1String(k)).isArray()) {
                list = doc.object().value(QLatin1String(k)).toArray();
                break;
            }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    quint64 n = 0;
    for (const QJsonValue& v : std::as_const(list)) {
        ++n;
        const qint64 fallback = now - qint64(n);  // keeps the order they were in
        if (v.isString()) {
            if (!v.toString().isEmpty()) r.items << textEntry(v.toString(), fallback);
            continue;
        }
        const QJsonObject o = v.toObject();
        qint64 time = parseTime(pick(o, {"time", "timestamp", "date", "created", "copied", "copiedAt", "datetime", "when"}));
        if (!time) time = fallback;
        EntryPtr e;
        const QString kind = pick(o, {"kind", "type"}).toLower();
        if (o.value("files").isArray()) {
            QStringList files;
            for (const QJsonValue& f : o.value("files").toArray()) files << f.toString();
            files.removeAll(QString());
            if (files.isEmpty()) continue;
            e = std::make_shared<Entry>();
            e->kind = Kind::Files;
            e->text = files.join('\n');
            e->hash = entry::hashText(e->text);
            e->time = e->first = time;
        } else if (o.value("png").isString() || kind == "picture" || kind == "image") {
            const QByteArray png = QByteArray::fromBase64(o.value("png").toString().toLatin1());
            QImage img;
            if (png.isEmpty() || !img.loadFromData(png)) continue;
            e = std::make_shared<Entry>();
            e->kind = Kind::Picture;
            e->id = n;
            e->pictureSize = img.size();
            e->pictureBytes = png.size();
            QBuffer b(&e->thumb);
            b.open(QIODevice::WriteOnly);
            img.scaled(96, 96, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).save(&b, "PNG");
            e->hash = entry::hashBytes(png);
            e->time = e->first = time;
            r.pictures.insert(n, png);
        } else {
            const QString text = pick(o, {"text", "content", "value", "clip", "data", "body"});
            if (text.isEmpty()) continue;
            e = textEntry(text, time);
            const QString html = pick(o, {"html"});
            if (!html.isEmpty()) {
                e->html = html;
                e->flags |= flag::Formatted;
            }
        }
        if (const qint64 first = parseTime(pick(o, {"first", "firstCopied"}))) e->first = first;
        e->source = pick(o, {"source", "app", "application", "from"});
        if (pickFlag(o, {"pinned", "favorite", "favourite", "starred"})) e->flags |= flag::Pinned;
        r.items << e;
    }
    if (list.isEmpty()) r.error = tx("There is nothing in this file that Keepsake can bring in.");
    return r;
}

// RFC 4180, with commas, semicolons or tabs
QList<QStringList> csvRows(const QString& s) {
    QList<QStringList> rows;
    const QString head = s.left(s.indexOf('\n'));
    const QChar sep = head.count('\t') > head.count(',') ? QChar('\t') : head.count(';') > head.count(',') ? QChar(';') : QChar(',');
    QStringList row;
    QString cell;
    bool quoted = false;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < s.size() && s[i + 1] == '"') {
                    cell += '"';
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                cell += c;
            }
        } else if (c == '"' && cell.isEmpty()) {
            quoted = true;
        } else if (c == sep) {
            row << cell;
            cell.clear();
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
            row << cell;
            cell.clear();
            if (!(row.size() == 1 && row[0].isEmpty())) rows << row;
            row.clear();
        } else {
            cell += c;
        }
    }
    if (!cell.isEmpty() || !row.isEmpty()) {
        row << cell;
        rows << row;
    }
    return rows;
}

// A spreadsheet runs a cell that starts with = + - @ (or a tab or return before one) as a formula: a copied
// "=HYPERLINK(...)" or "=cmd|..." would act when the export is opened. Such a cell starts with ' instead, which a
// spreadsheet shows as text; Keepsake takes it off again when the file is imported. (Text that starts with ' before
// one of them gets one more, so it comes back as it was.)
bool formulaLike(const QString& s) {
    qsizetype i = 0;
    while (i < s.size() && s[i] == u'\'') ++i;
    return i < s.size() && QStringLiteral("=+-@\t\r").contains(s[i]);
}
QString fromCsvCell(const QString& s) { return s.startsWith(u'\'') && formulaLike(s) ? s.mid(1) : s; }

Loaded readCsv(const QString& s) {
    Loaded r;
    QList<QStringList> rows = csvRows(s);
    if (rows.isEmpty()) {
        r.error = tx("The file is empty.");
        return r;
    }
    int timeCol = -1, textCol = -1, sourceCol = -1, pinCol = -1;
    const QStringList head = rows.first();
    for (int i = 0; i < head.size(); ++i) {
        const QString h = head[i].trimmed().toLower();
        if (timeCol < 0 && QStringList{"time", "timestamp", "date", "datetime", "created", "copied", "when"}.contains(h)) timeCol = i;
        else if (textCol < 0 && QStringList{"text", "content", "value", "clip", "data", "body"}.contains(h)) textCol = i;
        else if (sourceCol < 0 && QStringList{"source", "app", "application", "from"}.contains(h)) sourceCol = i;
        else if (pinCol < 0 && QStringList{"pinned", "favorite", "favourite", "starred"}.contains(h)) pinCol = i;
    }
    if (timeCol >= 0 || textCol >= 0) {
        rows.removeFirst();
    } else {  // no names: a time first, if it is one, and the text after it
        if (head.size() >= 2 && parseTime(head[0])) {
            timeCol = 0;
            textCol = 1;
        } else {
            textCol = 0;
        }
    }
    if (textCol < 0) textCol = timeCol == 0 ? 1 : 0;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    qint64 n = 0;
    for (const QStringList& row : std::as_const(rows)) {
        ++n;
        if (textCol >= row.size() || row[textCol].isEmpty()) continue;
        qint64 t = timeCol >= 0 && timeCol < row.size() ? parseTime(row[timeCol]) : 0;
        EntryPtr e = textEntry(fromCsvCell(row[textCol]), t ? t : now - n);
        if (sourceCol >= 0 && sourceCol < row.size()) e->source = fromCsvCell(row[sourceCol]);
        if (pinCol >= 0 && pinCol < row.size() && QStringList{"1", "true", "yes", "y", "x"}.contains(row[pinCol].trimmed().toLower())) e->flags |= flag::Pinned;
        r.items << e;
    }
    return r;
}

Loaded readText(const QString& s, qint64 fileTime) {
    Loaded r;
    // "[2026-12-04 14:02:11] text", "2026-12-04T14:02:11Z<tab>text", "2026-12-04 14:02 - text" or just text
    static const QRegularExpression stamped(QStringLiteral(
        R"(^\s*\[?(\d{4}-\d{2}-\d{2}[T ]\d{1,2}:\d{2}(?::\d{2}(?:\.\d+)?)?(?:Z|[+-]\d{2}:?\d{2})?)\]?\s*(?:\t|\s-\s|\s\|\s|:\s|\s)\s*(.*)$)"));
    const QStringList lines = s.split('\n');
    qint64 n = 0;
    for (QString line : lines) {
        line.remove('\r');
        if (line.trimmed().isEmpty()) continue;
        ++n;
        if (const auto m = stamped.match(line); m.hasMatch()) {
            if (const qint64 t = parseTime(m.captured(1)); t && !m.captured(2).isEmpty()) {
                r.items << textEntry(m.captured(2), t);
                continue;
            }
        }
        r.items << textEntry(line, fileTime - n);
    }
    if (r.items.isEmpty()) r.error = tx("The file is empty.");
    return r;
}

Loaded readVault(const QString& path, const QString& password) {
    Loaded r;
    vault::File f;
    r.status = f.open(path, password);
    if (r.status != vault::Status::Ok) {
        r.error = vault::describe(r.status);
        return r;
    }
    QHash<quint64, EntryPtr> map;
    QList<quint64> order;
    QByteArray plain;
    while (f.next(&plain)) {
        if (plain.isEmpty()) continue;
        const QByteArray body = plain.mid(1);
        switch (vault::Type(quint8(plain[0]))) {
        case vault::Add:
            if (EntryPtr e = Entry::load(body)) {
                map.insert(e->id, e);
                order << e->id;
            }
            break;
        case vault::Picture:
            if (body.size() > 8) {
                quint64 id = 0;
                for (int i = 7; i >= 0; --i) id = (id << 8) | quint8(body[i]);
                r.pictures.insert(id, body.mid(8));
            }
            break;
        case vault::Remove: {
            QDataStream d(body);
            QList<quint64> ids;
            d >> ids;
            for (quint64 id : std::as_const(ids)) {
                map.remove(id);
                r.pictures.remove(id);
            }
            break;
        }
        case vault::Update:  // the whole item again, edited or tagged
            if (EntryPtr e = Entry::load(body); e && map.contains(e->id)) map.insert(e->id, e);
            break;
        case vault::Change: {
            QDataStream d(body);
            quint64 id = 0;
            quint32 flags = 0;
            qint64 time = 0;
            qint32 uses = 0;
            d >> id >> flags >> time >> uses;
            if (EntryPtr e = map.value(id)) {
                e->flags = flags;
                e->time = time;
                e->uses = uses;
            }
            break;
        }
        case vault::Info: break;
        }
        crypto::wipe(plain);
    }
    for (quint64 id : std::as_const(order))
        if (EntryPtr e = map.value(id)) r.items << e;
    if (f.damaged()) r.error = tx("Part of the file is damaged; what could be read was brought in.");
    return r;
}

QString iso(qint64 ms) { return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs); }

QString csvCell(QString s) {
    if (formulaLike(s)) s.prepend(u'\'');
    if (s.contains(',') || s.contains('"') || s.contains('\n') || s.contains('\r')) s = '"' + s.replace('"', "\"\"") + '"';
    return s;
}

QString kindId(Kind k) {
    switch (k) {
    case Kind::Text: return "text";
    case Kind::Link: return "link";
    case Kind::Picture: return "picture";
    case Kind::Files: return "files";
    case Kind::Color: return "color";
    }
    return "text";
}
}  // namespace

QString openFilter() {
    return tx("Everything Keepsake can bring in (*.keepsake *.egvault *.json *.csv *.tsv *.txt)") + ";;" + tx("Keepsake files (*.keepsake *.egvault)") +
           ";;" + tx("JSON (*.json)") + ";;" + tx("CSV (*.csv *.tsv)") + ";;" + tx("Text, one item per line (*.txt)");
}

bool isVault(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "keepsake" || ext == "egvault") return true;
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.read(8) == vault::magic();
}

Loaded read(const QString& path, const QString& password) {
    if (isVault(path)) return readVault(path, password);
    Loaded r;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        r.status = vault::Status::CantRead;
        r.error = vault::describe(r.status);
        return r;
    }
    if (f.size() > MAX_PLAIN) {
        r.error = tx("The file is too big to bring in (more than 256 MB).");
        return r;
    }
    const QByteArray data = f.readAll();
    const QString ext = QFileInfo(path).suffix().toLower();
    const QByteArray start = data.left(64).trimmed();
    const qint64 fileTime = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    if (ext == "json") return readJson(data);
    if (ext == "csv" || ext == "tsv") return readCsv(decode(data));
    if (ext != "txt" && ext != "log" && (start.startsWith('[') || start.startsWith('{'))) {
        Loaded j = readJson(data);
        if (!j.items.isEmpty()) return j;
    }
    return readText(decode(data), fileTime);
}

qint64 parseTime(const QString& in) {
    const QString s = in.trimmed();
    if (s.isEmpty() || s.size() > 64) return 0;
    bool number = false;
    const qint64 n = s.toLongLong(&number);
    if (number) {
        if (n > 100000000000ll && n < 10000000000000ll) return n;     // ms
        if (n > 100000000ll && n < 10000000000ll) return n * 1000;    // s
        return 0;
    }
    QDateTime t = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!t.isValid()) t = QDateTime::fromString(s, Qt::ISODate);
    if (!t.isValid()) t = QDateTime::fromString(s, Qt::RFC2822Date);
    static const char* formats[] = {"yyyy-MM-dd HH:mm:ss.zzz", "yyyy-MM-dd HH:mm:ss", "yyyy-MM-dd HH:mm", "yyyy/MM/dd HH:mm:ss", "yyyy/MM/dd HH:mm",
                                    "dd.MM.yyyy HH:mm:ss", "dd.MM.yyyy HH:mm", "d.M.yyyy H:mm", "M/d/yyyy h:mm:ss AP", "M/d/yyyy h:mm AP",
                                    "M/d/yyyy H:mm:ss", "M/d/yyyy H:mm", "dd/MM/yyyy HH:mm:ss", "dd/MM/yyyy HH:mm", "yyyy-MM-dd", "dd.MM.yyyy"};
    for (const char* f : formats) {
        if (t.isValid()) break;
        t = QDateTime::fromString(s, QLatin1String(f));
    }
    if (!t.isValid()) t = i18n::locale().toDateTime(s, QLocale::ShortFormat);
    if (!t.isValid()) t = i18n::locale().toDateTime(s, QLocale::LongFormat);
    if (!t.isValid() || t.date().year() < 1990 || t.date().year() > 2200) return 0;
    return t.toMSecsSinceEpoch();
}

QString writePlain(const QString& path, const QList<EntryPtr>& items, bool json) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return vault::describe(vault::Status::CantWrite);
    QByteArray out;
    if (json) {
        QJsonArray list;
        for (auto it = items.crbegin(); it != items.crend(); ++it) {
            const EntryPtr& e = *it;
            if (e->kind == Kind::Picture || e->sensitive()) continue;
            QJsonObject o;
            o["kind"] = kindId(e->kind);
            o["time"] = iso(e->time);
            o["first"] = iso(e->first);
            if (e->kind == Kind::Files) o["files"] = QJsonArray::fromStringList(e->files());
            else o["text"] = e->text;
            if (!e->source.isEmpty()) o["source"] = e->source;
            if (e->pinned()) o["pinned"] = true;
            if (e->uses > 1) o["uses"] = e->uses;
            list.append(o);
        }
        QJsonObject root;
        root["app"] = "Keepsake";
        root["version"] = EGCLIP_VERSION;
        root["exported"] = iso(QDateTime::currentMSecsSinceEpoch());
        root["items"] = list;
        out = QJsonDocument(root).toJson(QJsonDocument::Indented);
    } else {
        QString s = "time,kind,text,source,pinned\r\n";
        for (auto it = items.crbegin(); it != items.crend(); ++it) {
            const EntryPtr& e = *it;
            if (e->kind == Kind::Picture || e->sensitive()) continue;
            s += iso(e->time) + ',' + kindId(e->kind) + ',' + csvCell(e->text) + ',' + csvCell(e->source) + ',' + (e->pinned() ? "yes" : "") + "\r\n";
        }
        out = "\xEF\xBB\xBF" + s.toUtf8();  // so Excel knows it's UTF-8
    }
    if (f.write(out) != out.size() || !f.commit()) return vault::describe(vault::Status::CantWrite);
    return {};
}
QString htmlOfClipboard(const QString& cfHtml) {
    const QByteArray b = cfHtml.toUtf8();
    // its header: Version:0.9, StartHTML:0000000105, EndHTML:…, each on a line, with the places counted in bytes of UTF-8
    const auto number = [&b](const char* name) -> qsizetype {
        const qsizetype at = b.indexOf(name);
        if (at < 0 || at > 400) return -1;
        qsizetype i = at + qsizetype(qstrlen(name)), end = i;
        while (end < b.size() && (std::isdigit(uchar(b[end])) || (end == i && b[end] == '-'))) ++end;
        bool ok = false;
        const qsizetype n = b.mid(i, end - i).toLongLong(&ok);
        return ok ? n : -1;
    };
    if (!b.startsWith("Version:")) return cfHtml;  // just HTML
    qsizetype start = number("StartHTML:"), end = number("EndHTML:");
    if (start < 0 || end <= start || end > b.size()) {  // no HTML around the part copied: that part
        start = number("StartFragment:");
        end = number("EndFragment:");
    }
    if (start < 0 || end <= start || end > b.size()) {  // places that are wrong: from the first tag on
        start = b.indexOf('<');
        end = b.size();
        if (start < 0) return {};
    }
    QString html = QString::fromUtf8(b.mid(start, end - start));
    html.remove(QStringLiteral("<!--StartFragment-->"));
    html.remove(QStringLiteral("<!--EndFragment-->"));
    return html;
}

FromWindows fromWindows(const QList<winclip::Item>& clips, const Settings& s) {
    FromWindows r;
    quint64 id = 0;
    for (const winclip::Item& c : clips) {
        auto e = std::make_shared<Entry>();
        e->id = ++id;  // for its picture, until it's in the history
        e->time = e->first = c.time > 0 ? c.time : QDateTime::currentMSecsSinceEpoch();
        if (!c.text.isEmpty()) {
            QString text = c.text;
            if (text.size() > qsizetype(s.maxTextKB) * 1024) {
                ++r.left;
                continue;
            }
            if (s.secrets != "keep") {
                if (const QString why = sensitive::check(text); !why.isEmpty()) {
                    if (s.secrets == "skip") {
                        ++r.left;
                        continue;
                    }
                    e->flags |= flag::Sensitive;
                    e->why = why;
                    ++r.hidden;
                }
            }
            e->kind = entry::kindOfText(text);
            bool cleaned = false;
            if (e->kind == Kind::Link && s.cleanLinks && !e->sensitive()) {
                int gone = 0;
                const QString clean = textops::cleanLink(text, &gone);
                if (gone > 0) {
                    text = clean;
                    cleaned = true;
                }
            }
            if (!cleaned && s.recordFormatting && !e->sensitive() && !c.html.isEmpty()) {
                const QString html = htmlOfClipboard(c.html);
                if (!html.isEmpty() && html.size() < text.size() * 8 + 65536) {
                    e->html = html;
                    e->flags |= flag::Formatted;
                }
            }
            e->text = std::move(text);
            e->hash = entry::hashText(e->text);
            r.items << e;
            continue;
        }
        // a picture: as the watcher keeps one (watcher.cpp), so that one copied in both is the same
        QImage img;
        if (!s.recordPictures || !img.loadFromData(c.picture)) {
            ++r.left;
            continue;
        }
        const QImage pic = img.hasAlphaChannel() ? img.convertToFormat(QImage::Format_ARGB32) : img.convertToFormat(QImage::Format_RGB32);
        QByteArray png;
        {
            QBuffer b(&png);
            b.open(QIODevice::WriteOnly);
            QImageWriter w(&b, "png");
            w.setQuality(60);
            w.write(pic);
        }
        if (png.size() > qint64(s.maxPictureMB) * 1024 * 1024) {
            ++r.left;
            continue;
        }
        QByteArray thumb;
        {
            QBuffer b(&thumb);
            b.open(QIODevice::WriteOnly);
            pic.scaled(96, 96, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).save(&b, "PNG");
        }
        e->kind = Kind::Picture;
        e->pictureSize = pic.size();
        e->pictureBytes = png.size();
        e->thumb = thumb;
        e->hash = entry::hashBytes(QByteArray::fromRawData(reinterpret_cast<const char*>(pic.constBits()), qsizetype(pic.sizeInBytes())));
        r.pictures.insert(e->id, png);
        r.items << e;
    }
    return r;
}
}  // namespace transfer
