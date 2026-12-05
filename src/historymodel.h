// What the list shows: the history (or the snippets), through the search words, the chosen kind, and what it was
// narrowed to: an app, a tag, a time.
#pragma once
#include <QAbstractListModel>

#include "entry.h"
#include "search.h"

class History;

class HistoryModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Filter { All, Text, Links, Pictures, Files, Colors, Pinned, Snippets };
    struct Narrow {
        QString app, tag;  // empty: any
        int days = -1;     // copied today (0), in the last 7 or 30 days; -1: any time
        bool any() const { return !app.isEmpty() || !tag.isEmpty() || days >= 0; }
        bool operator==(const Narrow&) const = default;
    };
    explicit HistoryModel(History* h, QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    // items can be dragged out of the list into other apps, as what they hold: text, links, files, a picture
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }

    EntryPtr at(int row) const { return row >= 0 && row < rows_.size() ? rows_[row] : nullptr; }
    int rowOf(quint64 id) const;
    void setSearch(const QString& words);
    QString search() const { return search_; }
    void setFilter(Filter f);
    Filter filter() const { return filter_; }
    void setNarrow(const Narrow& n);
    const Narrow& narrow() const { return narrow_; }
    bool filtering() const { return !search_.isEmpty() || filter_ != All || narrow_.any(); }
    const search::Query& query() const { return query_; }
    // the rows from here on are close matches, after the exact ones (search.h); -1: there are none
    int closeFrom() const { return closeFrom_; }
    bool isClose(int row) const { return closeFrom_ >= 0 && row >= closeFrom_; }

private:
    bool passes(const EntryPtr& e) const;   // the kind, and what it was narrowed to
    bool accepts(const EntryPtr& e) const;  // and the search words, exactly
    bool closeMatch(const EntryPtr& e) const;  // or close to them
    void rebuild(bool narrowing = false);  // narrowing: only what's listed can stay
    History* h_;
    QList<EntryPtr> rows_;
    QString search_;
    search::Query query_;
    int closeFrom_ = -1;
    Filter filter_ = All;
    Narrow narrow_;
};
