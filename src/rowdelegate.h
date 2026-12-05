// How one row of the history looks: a tile for its kind (or the picture, or the colour), the first line of it, and a
// line about it (when, from where, how big). Pointed at, it shows its buttons: pin and delete. With tick boxes (for
// choosing items, as the export does) it has a box in front instead, and a click or Space ticks it.
#pragma once
#include <QColor>
#include <QStyledItemDelegate>
#include <functional>

#include "entry.h"
#include "search.h"

class HistoryModel;

namespace rows {
// one line, the words looked for (or what's close to them) in bold, in `mark` (the accent's text colour when it's not
// given), cut with … where it doesn't fit; a match beyond the end shows the words around it instead
void drawLine(QPainter* p, const QRect& r, const QString& text, const QFont& f, const QColor& c, const search::Query& q, const QColor& mark = {});
}  // namespace rows

class RowDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    static constexpr int HEIGHT = 56;
    explicit RowDelegate(HistoryModel* model, QObject* parent = nullptr);
    RowDelegate(std::function<EntryPtr(int row)> at, QObject* parent);  // rows from anywhere
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override;
    bool editorEvent(QEvent* e, QAbstractItemModel* m, const QStyleOptionViewItem& o, const QModelIndex& i) override;
    bool helpEvent(QHelpEvent* e, QAbstractItemView* v, const QStyleOptionViewItem& o, const QModelIndex& i) override;
    void setWords(const QString& w) { query_ = search::parse(w); }
    void setNumbers(bool on) { numbers_ = on; }
    bool numbers() const { return numbers_; }  // 1 to 9 on the first rows, while Ctrl is held: Ctrl+1 to 9 picks them
    void setChecks(bool on) { checks_ = on; }  // the model's Qt::CheckStateRole, ticked here
    void setButtons(bool on) { buttons_ = on; }  // pin and delete, while a row is pointed at

signals:
    void pinClicked(quint64 id);
    void deleteClicked(quint64 id);

private:
    QRect button(const QRect& row, int which) const;  // 0: pin, 1: delete
    std::function<EntryPtr(int)> at_;
    HistoryModel* model_ = nullptr;  // where close matches begin, when the rows are a model's
    search::Query query_;
    bool numbers_ = false, checks_ = false, buttons_ = true;
};
