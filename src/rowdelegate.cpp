#include "rowdelegate.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QToolTip>

#include "historymodel.h"
#include "i18n.h"
#include "keymap.h"
#include "pinkeys.h"
#include "snippets.h"
#include "theme.h"

namespace {
constexpr int PAD = 8, TILE = 36, BTN = 28;

void tileIcon(QPainter* p, const QRectF& r, const QString& name, const QColor& c) { theme::paintIcon(p, r.adjusted(10, 10, -10, -10), name, c); }

void checkers(QPainter* p, const QRectF& r) {
    const theme::Tokens& k = theme::t();
    p->fillRect(r, k.dark ? QColor("#3a3a40") : QColor("#ffffff"));
    const QColor dark = k.dark ? QColor("#2a2a2e") : QColor("#dcdce2");
    for (int y = 0; y < int(r.height()); y += 6)
        for (int x = (y / 6) % 2 * 6; x < int(r.width()); x += 12) p->fillRect(QRectF(r.x() + x, r.y() + y, 6, 6), dark);
}
}  // namespace

void rows::drawLine(QPainter* p, const QRect& r, const QString& text, const QFont& f, const QColor& c, const search::Query& q, const QColor& mark) {
    const QFontMetrics fm(f);
    QString shown = fm.elidedText(text, Qt::ElideRight, r.width());
    QList<search::Span> found;
    if (!q.empty()) {
        found = search::spans(shown, q);
        // a match beyond the visible part: show the words around it instead
        if (found.isEmpty() && shown != text) {
            const QList<search::Span> beyond = search::spans(text.left(4000), q);
            if (!beyond.isEmpty() && beyond.first().start > 0) {
                shown = fm.elidedText(QStringLiteral("…") + text.mid(qMax(0, beyond.first().start - 24)), Qt::ElideRight, r.width());
                found = search::spans(shown, q);
            }
        }
    }
    QList<QTextLayout::FormatRange> marks;
    for (const search::Span& s : std::as_const(found)) {
        QTextLayout::FormatRange m;
        m.start = s.start;
        m.length = s.length;
        m.format.setForeground(mark.isValid() ? mark : theme::t().accentText);
        m.format.setFontWeight(QFont::DemiBold);
        marks << m;
    }
    QTextLayout l(shown, f);
    l.setFormats(marks);
    QTextOption o;
    o.setWrapMode(QTextOption::NoWrap);
    l.setTextOption(o);
    l.beginLayout();
    QTextLine line = l.createLine();
    line.setLineWidth(r.width() + 40);
    l.endLayout();
    p->setPen(c);
    l.draw(p, QPointF(r.x(), r.y() + (r.height() - line.height()) / 2));
}

namespace {
using rows::drawLine;
}  // namespace

RowDelegate::RowDelegate(HistoryModel* model, QObject* parent) : RowDelegate([model](int row) { return model->at(row); }, parent) { model_ = model; }
RowDelegate::RowDelegate(std::function<EntryPtr(int)> at, QObject* parent) : QStyledItemDelegate(parent), at_(std::move(at)) {}

QSize RowDelegate::sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const { return {o.rect.width(), HEIGHT}; }

QRect RowDelegate::button(const QRect& row, int which) const {
    const int right = row.right() - PAD - (1 - which) * (BTN + 2);
    return QRect(right - BTN + 1, row.center().y() - BTN / 2 + 1, BTN, BTN);
}

void RowDelegate::paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const {
    const EntryPtr e = at_(i.row());
    if (!e) return;
    const theme::Tokens& k = theme::t();
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    const QRect row = o.rect.adjusted(2, 1, -2, -1);
    const bool selected = o.state & QStyle::State_Selected, hovered = o.state & QStyle::State_MouseOver;
    const auto* view = qobject_cast<const QAbstractItemView*>(o.widget);
    // close matches come after the exact ones, with a line between them, and each says it's one
    const bool close = model_ && model_->isClose(i.row());
    if (close && i.row() == model_->closeFrom() && i.row() > 0) {
        p->setPen(QPen(k.border, 1));
        p->drawLine(QPointF(row.left() + PAD, o.rect.top() + .5), QPointF(row.right() - PAD, o.rect.top() + .5));
    }
    if (selected || hovered) {
        QPainterPath path;
        path.addRoundedRect(QRectF(row), 6, 6);
        p->fillPath(path, selected ? k.accentSoft : k.hover);
        if (selected && theme::highContrast()) {
            p->setPen(QPen(k.accent, 1));
            p->drawPath(path);
        }
    }
    if (view && view->hasFocus() && view->currentIndex() == i && (o.state & QStyle::State_HasFocus)) {
        p->setPen(QPen(k.accent, 1));
        p->setBrush(Qt::NoBrush);
        p->drawRoundedRect(QRectF(row).adjusted(.5, .5, -.5, -.5), 6, 6);
    }

    // the tick box, when there are some
    int lead = row.x() + PAD;
    if (checks_) {
        const bool on = i.data(Qt::CheckStateRole).toInt() == Qt::Checked;
        const QRectF box(lead + .5, row.center().y() - 8 + .5, 16, 16);
        p->setPen(QPen(on || hovered ? k.accent : k.text3, 1));
        p->setBrush(on ? k.accent : k.field);
        p->drawRoundedRect(box, 4, 4);
        if (on) theme::paintIcon(p, box.adjusted(2, 2, -2, -2), "check", k.onAccent);
        lead += 16 + 12;
    }

    // the tile
    const QRectF tile(lead, row.center().y() - TILE / 2.0 + 1, TILE, TILE);
    QPainterPath tilePath;
    tilePath.addRoundedRect(tile, 8, 8);
    if (e->sensitive()) {
        p->fillPath(tilePath, k.raised);
        tileIcon(p, tile, "lock", k.warn);
    } else if (e->kind == Kind::Picture && !e->thumb.isEmpty()) {
        if (e->thumbImage.isNull()) e->thumbImage.loadFromData(e->thumb, "PNG");
        p->save();
        p->setClipPath(tilePath);
        checkers(p, tile);
        const QImage& img = e->thumbImage;
        const double s = qMax(tile.width() / img.width(), tile.height() / img.height());
        const QSizeF size(img.width() * s, img.height() * s);
        p->setRenderHint(QPainter::SmoothPixmapTransform);
        p->drawImage(QRectF(tile.center().x() - size.width() / 2, tile.center().y() - size.height() / 2, size.width(), size.height()), img);
        p->restore();
    } else if (e->kind == Kind::Color) {
        p->save();
        p->setClipPath(tilePath);
        checkers(p, tile);
        p->fillRect(tile, entry::color(e->text));
        p->restore();
    } else {
        p->fillPath(tilePath, k.raised);
        const char* glyph = e->snippet() ? "snippet" : e->kind == Kind::Link ? "link" : e->kind == Kind::Files ? "folder" : e->kind == Kind::Picture ? "image" : e->flags & flag::Formatted ? "rich" : "text";
        tileIcon(p, tile, glyph, k.text2);
    }
    p->setPen(QPen(e->kind == Kind::Color ? k.border : k.line, 1));
    p->setBrush(Qt::NoBrush);
    p->drawPath(tilePath);

    // what is on the right: the buttons while pointed at, else whether it's pinned
    const bool buttons = hovered && view && !checks_ && buttons_;
    int right = row.right() - PAD;
    if (buttons) {
        const QPoint mouse = view->viewport()->mapFromGlobal(QCursor::pos());
        for (int b = 0; b < 2; ++b) {
            const QRect r = button(row, b);
            if (r.contains(mouse)) {
                QPainterPath bp;
                bp.addRoundedRect(QRectF(r), 6, 6);
                p->fillPath(bp, k.hover);
            }
            const QString name = b == 0 ? (e->pinned() ? "unpin" : "pin") : "delete";
            theme::paintIcon(p, QRectF(r).adjusted(7, 7, -7, -7), name, r.contains(mouse) ? k.text : k.text2);
        }
        right = button(row, 0).left() - 6;
    } else if (numbers_ && !checks_ && i.row() < 9) {
        const QRectF badge(right - 18, row.center().y() - 10, 18, 20);
        QPainterPath bp;
        bp.addRoundedRect(badge, 5, 5);
        p->fillPath(bp, k.raised);
        p->setPen(QPen(k.border, 1));
        p->drawPath(bp);
        p->setPen(k.text);
        p->setFont(theme::font(theme::Type::Caption));
        p->drawText(badge, Qt::AlignCenter, QString::number(i.row() + 1));
        right = int(badge.left()) - 8;
    } else if (e->kept()) {
        if (e->pinned()) {
            const QRectF pin(right - 16, row.center().y() - 7, 14, 14);
            theme::paintIcon(p, pin, "pinned", k.accentText);
            right = int(pin.left()) - 8;
        }
        if (const QString key = pinkeys::text(e->id); !key.isEmpty()) {  // the key that pastes it in any app
            const QFont f = theme::font(theme::Type::Caption);
            const int w = QFontMetrics(f).horizontalAdvance(key) + 12;
            const QRectF pill(right - w, row.center().y() - 10, w, 20);
            QPainterPath kp;
            kp.addRoundedRect(pill.adjusted(.5, .5, -.5, -.5), 5, 5);
            p->fillPath(kp, k.raised);
            p->setPen(QPen(k.border, 1));
            p->drawPath(kp);
            p->setPen(k.text2);
            p->setFont(f);
            p->drawText(pill, Qt::AlignCenter, key);
            right = int(pill.left()) - 8;
        }
    }

    // the two lines
    const int left = int(tile.right()) + 12;
    const QRect first(left, row.y() + 9, right - left, 20), second(left, row.y() + 30, right - left, 16);
    QFont body = theme::font(theme::Type::Body), caption = theme::font(theme::Type::Caption);
    if (!e->title.isEmpty()) {  // its name: a snippet's, or one the person gave it
        drawLine(p, first, e->title, theme::font(theme::Type::Strong), k.text, query_);
    } else if (e->sensitive()) {
        p->save();
        p->setPen(Qt::NoPen);
        p->setBrush(k.text2);
        for (int i = 0; i < 10; ++i) p->drawEllipse(QPointF(first.left() + 3.5 + i * 9, first.center().y() + 1), 2.6, 2.6);
        p->restore();
    } else if (e->kind == Kind::Picture) {
        // the text in it, when that's what the search found
        if (!query_.empty() && !e->seen.isEmpty() && !search::spans(e->seen.left(4000), query_).isEmpty())
            drawLine(p, first, tx("Picture: %1").arg(e->seen.simplified()), body, k.text, query_);
        else
            drawLine(p, first, tx("Picture"), body, k.text, {});
    } else {
        drawLine(p, first, e->line(), body, k.text, query_);
    }
    QStringList about;
    if (e->snippet()) {  // a snippet says what it holds, and whether it asks for anything when it's used
        if (close) about << tx("Close match");
        if (!e->title.isEmpty()) about << e->line().left(120);
        const int n = int(snippets::fields(e->text).size());
        if (n) about << (n == 1 ? tx("asks for 1 thing") : tx("asks for %1 things").arg(n));
        for (const QString& t : std::as_const(e->tags)) about << QLatin1Char('#') + t;
        drawLine(p, second, about.join(QStringLiteral(" · ")), caption, k.text3, {});
        p->restore();
        return;
    }
    // what's said in the warning's colour first: hidden, erased later
    QStringList warn;
    if (e->sensitive()) warn << tx("Hidden: looks like %1").arg(e->why);
    if (const QString f = entry::forgetText(*e); !f.isEmpty()) warn << f;
    if (!e->title.isEmpty() && !e->sensitive() && e->kind != Kind::Picture) {  // under its name, how what it holds begins
        const QString held = e->line().simplified();
        about << (held.size() > 40 ? held.left(39).trimmed() + QChar(0x2026) : held);
    }
    about << entry::when(e->time);
    if (!e->source.isEmpty()) about << e->source;
    if (!e->sensitive() || e->kind != Kind::Text) about << e->sizeText();
    if (e->flags & flag::Formatted && !e->sensitive()) about << tx("formatted");
    if (e->uses > 1) about << tx("copied %1 times").arg(e->uses);
    if (e->flags & flag::Imported) about << tx("imported");
    if (e->privateWindow()) about << tx("private window");
    for (const QString& t : std::as_const(e->tags)) about << QLatin1Char('#') + t;
    about.removeAll(QString());
    if (close) about.prepend(tx("Close match"));
    if (!warn.isEmpty()) {  // the warning in its own colour, then the rest
        const QFontMetrics fm(caption);
        const QString said = warn.join(QStringLiteral(" · "));
        const int w = qMin(second.width(), fm.horizontalAdvance(said));
        drawLine(p, QRect(second.x(), second.y(), w, second.height()), said, caption, k.warn, {});
        const QString rest = QStringLiteral(" · ") + about.join(QStringLiteral(" · "));
        drawLine(p, QRect(second.x() + w, second.y(), second.width() - w, second.height()), rest, caption, k.text3, {});
    } else {
        drawLine(p, second, about.join(QStringLiteral(" · ")), caption, k.text3, {});
    }
    p->restore();
}

bool RowDelegate::editorEvent(QEvent* ev, QAbstractItemModel* model, const QStyleOptionViewItem& o, const QModelIndex& i) {
    if (checks_) {
        // a click anywhere on the row, or Space, ticks it
        if (!(i.flags() & Qt::ItemIsUserCheckable)) return false;
        bool tick = false;
        if (ev->type() == QEvent::MouseButtonRelease) {
            const auto* m = static_cast<QMouseEvent*>(ev);
            tick = m->button() == Qt::LeftButton && o.rect.contains(m->position().toPoint());
        } else if (ev->type() == QEvent::MouseButtonDblClick) {
            return static_cast<QMouseEvent*>(ev)->button() == Qt::LeftButton;
        } else if (ev->type() == QEvent::KeyPress) {
            const int k = static_cast<QKeyEvent*>(ev)->key();
            tick = k == Qt::Key_Space || k == Qt::Key_Select;
        }
        if (!tick) return false;
        const bool on = i.data(Qt::CheckStateRole).toInt() == Qt::Checked;
        return model->setData(i, on ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
    }
    if (ev->type() != QEvent::MouseButtonRelease && ev->type() != QEvent::MouseButtonPress && ev->type() != QEvent::MouseButtonDblClick) return false;
    auto* m = static_cast<QMouseEvent*>(ev);
    if (m->button() != Qt::LeftButton) return false;
    const QRect row = o.rect.adjusted(2, 1, -2, -1);
    for (int b = 0; b < 2 && buttons_; ++b)
        if (button(row, b).contains(m->position().toPoint())) {
            if (ev->type() == QEvent::MouseButtonRelease) {
                const quint64 id = i.data(Qt::UserRole).toULongLong();
                b == 0 ? emit pinClicked(id) : emit deleteClicked(id);
            }
            return true;  // the row isn't chosen by its buttons
        }
    return false;
}

bool RowDelegate::helpEvent(QHelpEvent* e, QAbstractItemView* v, const QStyleOptionViewItem& o, const QModelIndex& i) {
    const QRect row = o.rect.adjusted(2, 1, -2, -1);
    const EntryPtr x = at_(i.row());
    if (x && e->type() == QEvent::ToolTip && !checks_ && buttons_) {
        if (button(row, 0).contains(e->pos())) {
            QToolTip::showText(e->globalPos(), theme::tip(x->pinned() ? "Unpin" : "Pin", keymap::text(QStringLiteral("pin"))), v);
            return true;
        }
        if (button(row, 1).contains(e->pos())) {
            QToolTip::showText(e->globalPos(), theme::tip("Delete", keymap::text(QStringLiteral("delete"))), v);
            return true;
        }
    }
    QToolTip::hideText();
    return true;
}
