#include "historymodel.h"

#include <QDateTime>
#include <QImage>
#include <QMimeData>
#include <QSet>
#include <QUrl>
#include <algorithm>

#include "history.h"
#include "i18n.h"
#include "pinkeys.h"
#include "winsys.h"

HistoryModel::HistoryModel(History* h, QObject* parent) : QAbstractListModel(parent), h_(h) {
    connect(h, &History::reset, this, [this] { rebuild(); });
    connect(h, &History::inserted, this, [this](int at) {
        const EntryPtr e = h_->items().value(at);
        if (!e) return;
        if (!accepts(e)) {
            if (closeMatch(e)) rebuild();  // among the close matches
            return;
        }
        int row = 0;  // after those before it that are shown
        for (int i = 0; i < at; ++i) row += accepts(h_->items()[i]);
        beginInsertRows({}, row, row);
        rows_.insert(row, e);
        if (closeFrom_ >= 0) ++closeFrom_;
        endInsertRows();
    });
    connect(h, &History::moved, this, [this](int, int to) {
        const EntryPtr e = h_->items().value(to);
        if (!e) return;
        const int from = rowOf(e->id);
        if (isClose(from) || (from < 0 && !accepts(e) && closeMatch(e))) return rebuild();  // the close matches keep their own order
        int row = 0;
        for (int i = 0; i < to; ++i) row += accepts(h_->items()[i]);
        if (from < 0) {
            if (!accepts(e)) return;
            beginInsertRows({}, row, row);
            rows_.insert(row, e);
            if (closeFrom_ >= 0) ++closeFrom_;
            endInsertRows();
        } else if (from != row) {
            beginMoveRows({}, from, from, {}, row > from ? row + 1 : row);
            rows_.move(from, row);
            endMoveRows();
        }
    });
    connect(h, &History::removed, this, [this](const QList<quint64>& ids) {
        for (quint64 id : ids) {
            const int r = rowOf(id);
            if (r < 0) continue;
            beginRemoveRows({}, r, r);
            rows_.removeAt(r);
            if (closeFrom_ > r) --closeFrom_;
            if (closeFrom_ >= int(rows_.size())) closeFrom_ = -1;
            endRemoveRows();
        }
    });
    connect(h, &History::changed, this, [this](quint64 id) {
        const int r = rowOf(id);
        const EntryPtr e = h_->find(id);
        if (!e) return;
        const bool exact = accepts(e);
        // pinned or unpinned under the Pinned filter, or a tag that's found now, or isn't
        if ((r >= 0) != (exact || closeMatch(e)) || (r >= 0 && isClose(r) == exact)) return rebuild();
        if (r >= 0) emit dataChanged(index(r), index(r));
    });
    rebuild();
}

int HistoryModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(rows_.size()); }

Qt::ItemFlags HistoryModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QAbstractListModel::flags(index);
    if (index.isValid()) f |= Qt::ItemIsDragEnabled;
    return f;
}

QStringList HistoryModel::mimeTypes() const { return {QStringLiteral("text/plain"), QStringLiteral("text/uri-list"), QStringLiteral("text/html")}; }

QMimeData* HistoryModel::mimeData(const QModelIndexList& indexes) const {
    QList<int> rows;
    for (const QModelIndex& i : indexes)
        if (i.isValid() && !rows.contains(i.row())) rows << i.row();
    std::sort(rows.begin(), rows.end());
    QList<EntryPtr> items;
    for (int r : std::as_const(rows))
        if (const EntryPtr e = at(r)) items << e;
    if (items.isEmpty()) return nullptr;
    auto* m = new QMimeData;
    bool secret = false;
    for (const EntryPtr& e : std::as_const(items)) secret = secret || e->sensitive();
    const bool allFiles = std::all_of(items.cbegin(), items.cend(), [](const EntryPtr& e) { return e->kind == Kind::Files; });
    if (items.size() == 1 && items.first()->kind == Kind::Picture) {
        const QByteArray png = h_->pictureNow(items.first()->id);  // a drop wants it now
        QImage img;
        if (!png.isEmpty() && img.loadFromData(png, "PNG")) m->setImageData(img);
        m->setData(QStringLiteral("image/png"), png);
    } else if (allFiles) {
        QList<QUrl> urls;
        QStringList text;
        for (const EntryPtr& e : std::as_const(items)) {
            for (const QString& f : e->files()) urls << QUrl::fromLocalFile(f);
            text << e->text;
        }
        m->setUrls(urls);
        m->setText(text.join(u'\n'));
    } else {
        QStringList text;
        for (const EntryPtr& e : std::as_const(items))
            if (e->kind != Kind::Picture) text << e->text;
        m->setText(text.join(u'\n'));
        if (items.size() == 1) {
            const EntryPtr& e = items.first();
            if (!e->html.isEmpty()) m->setHtml(e->html);
            if (e->kind == Kind::Link) {
                const QUrl u(e->text.trimmed());
                if (u.isValid()) m->setUrls({u});
            }
        }
    }
    if (secret) winsys::markPrivate(m);
    return m;
}

QVariant HistoryModel::data(const QModelIndex& index, int role) const {
    const EntryPtr e = at(index.row());
    if (!e) return {};
    switch (role) {
    case Qt::DisplayRole:
    case Qt::AccessibleTextRole: {
        QString s = e->sensitive()               ? tx("Hidden item, looks like %1, %2").arg(e->why, entry::when(e->time))
                    : e->kind == Kind::Picture   ? tx("Picture, %1, %2").arg(e->sizeText(), entry::when(e->time))
                                                 : QStringLiteral("%1, %2, %3").arg(e->kindName(), e->line().left(200), entry::when(e->time));
        if (role == Qt::AccessibleTextRole) {  // what the row shows on its right, said too
            if (e->pinned()) s += QStringLiteral(", ") + tx("pinned");
            if (const QString key = pinkeys::text(e->id); !key.isEmpty()) s += QStringLiteral(", ") + tx("pasted with %1").arg(key);
        }
        return s;
    }
    case Qt::UserRole: return QVariant::fromValue(e->id);
    default: return {};
    }
}

int HistoryModel::rowOf(quint64 id) const {
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_[i]->id == id) return i;
    return -1;
}

bool HistoryModel::passes(const EntryPtr& e) const {
    if (e->snippet() != (filter_ == Snippets)) return false;  // snippets have a list of their own
    if (!narrow_.app.isEmpty() && e->source != narrow_.app) return false;
    if (!narrow_.tag.isEmpty() && !e->tags.contains(narrow_.tag, Qt::CaseInsensitive)) return false;
    if (narrow_.days >= 0) {
        const QDate from = QDate::currentDate().addDays(-narrow_.days);
        if (QDateTime::fromMSecsSinceEpoch(e->time).toLocalTime().date() < from) return false;
    }
    switch (filter_) {
    case All:
    case Snippets: break;
    case Text:
        if (e->kind != Kind::Text) return false;
        break;
    case Links:
        if (e->kind != Kind::Link) return false;
        break;
    case Pictures:
        if (e->kind != Kind::Picture) return false;
        break;
    case Files:
        if (e->kind != Kind::Files) return false;
        break;
    case Colors:
        if (e->kind != Kind::Color) return false;
        break;
    case Pinned:
        if (!e->pinned()) return false;
        break;
    }
    return true;
}

bool HistoryModel::accepts(const EntryPtr& e) const { return passes(e) && e->matches(query_); }

bool HistoryModel::closeMatch(const EntryPtr& e) const { return query_.forgiving() && passes(e) && e->find(query_) == Entry::Found::Close; }

void HistoryModel::rebuild(bool narrowing) {
    QList<EntryPtr> among;
    if (narrowing && closeFrom_ < 0) {
        among = rows_;  // already in the history's order
    } else if (narrowing) {
        QSet<const Entry*> shown;
        shown.reserve(rows_.size());
        for (const EntryPtr& e : std::as_const(rows_)) shown.insert(e.get());
        for (const EntryPtr& e : h_->items())
            if (shown.contains(e.get())) among << e;
    }
    beginResetModel();
    rows_.clear();
    closeFrom_ = -1;
    QList<EntryPtr> close;  // after the exact ones, newest first too
    const bool forgiving = query_.forgiving();
    for (const EntryPtr& e : narrowing ? among : h_->items()) {
        if (!passes(e)) continue;
        if (!forgiving) {
            if (e->matches(query_)) rows_ << e;
            continue;
        }
        switch (e->find(query_)) {
        case Entry::Found::Yes: rows_ << e; break;
        case Entry::Found::Close: close << e; break;
        case Entry::Found::No: break;
        }
    }
    if (!close.isEmpty()) {
        closeFrom_ = int(rows_.size());
        rows_ += close;
    }
    endResetModel();
}

void HistoryModel::setSearch(const QString& words) {
    const QString w = words.simplified();
    if (w == search_) return;
    search_ = w;
    search::Query q = search::parse(w);
    // typing on: when each word only gets longer, and no more forgiving, what it finds is among what's listed now
    // (a word that's found, or close, has its start found or close too)
    bool narrowing = !query_.empty() && q.words.size() >= query_.words.size();
    for (int i = 0; narrowing && i < query_.words.size(); ++i)
        narrowing = q.words[i].startsWith(query_.words[i]) && q.slack[i] <= query_.slack[i];
    query_ = std::move(q);
    rebuild(narrowing);
}

void HistoryModel::setNarrow(const Narrow& n) {
    if (n == narrow_) return;
    narrow_ = n;
    rebuild();
}

void HistoryModel::setFilter(Filter f) {
    if (f == filter_) return;
    filter_ = f;
    rebuild();
}
