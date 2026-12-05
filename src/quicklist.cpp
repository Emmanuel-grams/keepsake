#include "quicklist.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCursor>
#include <QDateTime>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QScreen>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include "history.h"
#include "historymodel.h"
#include "i18n.h"
#include "keymap.h"
#include "rowdelegate.h"
#include "settings.h"
#include "textops.h"
#include "theme.h"
#include "widgets.h"
#include "winsys.h"

namespace {
// how long ago, as short as it can be said: "now", "4 min", "2 h", "Yesterday", "Mon", "3 Dec"
QString ago(qint64 ms) {
    const QDateTime t = QDateTime::fromMSecsSinceEpoch(ms).toLocalTime(), now = QDateTime::currentDateTime();
    const qint64 s = t.secsTo(now);
    if (s < 45) return tx("now");
    if (s < 3600) return tx("%1 min").arg(qMax<qint64>(1, (s + 30) / 60));
    const qint64 days = t.date().daysTo(now.date());
    if (days == 0) return tx("%1 h").arg(qMax<qint64>(1, s / 3600));
    if (days == 1) return tx("Yesterday");
    const QLocale l = i18n::locale();
    if (days < 7) return l.dayName(t.date().dayOfWeek(), QLocale::ShortFormat);
    return l.toString(t.date(), QStringLiteral("d MMM"));
}

// the number of a digit key, 0 to 8; -1: not one. By the key's place, so Shift with it (and the French keyboards,
// where the digits are under Shift) are the same key
int digit(const QKeyEvent* k) {
    const quint32 vk = k->nativeVirtualKey();
    if (vk >= 0x31 && vk <= 0x39) return int(vk - 0x31);  // the row above the letters
    if (vk >= 0x61 && vk <= 0x69) return int(vk - 0x61);  // the number pad
    if (vk == 0 && k->key() >= Qt::Key_1 && k->key() <= Qt::Key_9) return k->key() - Qt::Key_1;  // not from a keyboard
    return -1;
}
}  // namespace

// the line above the keys it takes
class Hairline : public QWidget {
public:
    Hairline() { setFixedHeight(1); }

protected:
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect().adjusted(theme::S1, 0, -theme::S1, 0), theme::t().line); }
};

// one row: the number's key, what kind of thing it is, its first line (with the words searched for), and how long ago
class QuickRow : public QStyledItemDelegate {
public:
    explicit QuickRow(QuickList* menu) : QStyledItemDelegate(menu), menu_(menu) {}
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex&) const override { return {o.rect.width(), QuickList::ROW}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const EntryPtr e = menu_->at(i.row());
        if (!e) return;
        const theme::Tokens& k = theme::t();
        const search::Query& words = menu_->model_->query();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF row = QRectF(o.rect).adjusted(0, 1, 0, -1);
        const bool hit = i.row() == menu_->hit_, selected = o.state & QStyle::State_Selected, hovered = o.state & QStyle::State_MouseOver;
        QPainterPath path;
        path.addRoundedRect(row, 5, 5);
        if (hit) p->fillPath(path, k.accent);
        else if (selected) p->fillPath(path, k.accentSoft);
        else if (hovered) p->fillPath(path, k.hover);
        if (selected && !hit && theme::highContrast()) {
            p->setPen(QPen(k.accent, 1));
            p->drawPath(path);
        }
        const QColor ink = hit ? k.onAccent : k.text, soft = hit ? k.onAccent : k.text2, faint = hit ? k.onAccent : k.text3;
        const double cy = row.center().y();

        // the key with the number on it
        const QRectF cap(row.left() + 6.5, cy - 9 + .5, 17, 17);
        QPainterPath capPath;
        capPath.addRoundedRect(cap, 4, 4);
        if (!hit) p->fillPath(capPath, theme::blend(k.raised, k.text, theme::highContrast() ? 0 : .05));
        const QColor edge = hit ? k.onAccent : selected ? k.accent : k.border;
        p->setPen(QPen(edge, 1));
        p->drawPath(capPath);
        p->drawLine(QPointF(cap.left() + 3, cap.bottom() + .5), QPointF(cap.right() - 3, cap.bottom() + .5));  // its lower edge, a key's
        QFont small = theme::font(theme::Type::Caption);
        small.setWeight(QFont::DemiBold);
        p->setFont(small);
        p->setPen(hit ? k.onAccent : selected ? k.accentText : k.text2);
        p->drawText(cap, Qt::AlignCenter, QString::number(i.row() + 1));

        // what it is
        const QRectF icon(cap.right() + 8.5, cy - 7, 20, 14);
        if (e->sensitive()) {
            theme::paintIcon(p, QRectF(icon.center().x() - 7, cy - 7, 14, 14), "lock", hit ? k.onAccent : k.warn);
        } else if (e->kind == Kind::Picture && !e->thumb.isEmpty()) {
            if (e->thumbImage.isNull()) e->thumbImage.loadFromData(e->thumb, "PNG");
            QPainterPath clip;
            clip.addRoundedRect(icon, 3, 3);
            p->save();
            p->setClipPath(clip);
            const QImage& img = e->thumbImage;
            if (!img.isNull()) {
                const double s = qMax(icon.width() / img.width(), icon.height() / img.height());
                const QSizeF size(img.width() * s, img.height() * s);
                p->setRenderHint(QPainter::SmoothPixmapTransform);
                p->drawImage(QRectF(icon.center().x() - size.width() / 2, icon.center().y() - size.height() / 2, size.width(), size.height()), img);
            }
            p->restore();
        } else if (e->kind == Kind::Color) {
            const QRectF sw(icon.center().x() - 7, cy - 7, 14, 14);
            QPainterPath swPath;
            swPath.addRoundedRect(sw, 3, 3);
            p->fillPath(swPath, entry::color(e->text));
            p->setPen(QPen(hit ? k.onAccent : k.border, 1));
            p->drawPath(swPath);
        } else {
            const char* glyph = e->kind == Kind::Link ? "link" : e->kind == Kind::Files ? "folder" : e->kind == Kind::Picture ? "image" : e->flags & flag::Formatted ? "rich" : "text";
            theme::paintIcon(p, QRectF(icon.center().x() - 7, cy - 7, 14, 14), glyph, soft);
        }

        // on the right: how long ago (or that it's only close to the words), and whether it's pinned (among the newest)
        double right = row.right() - 8;
        const QFont caption = theme::font(theme::Type::Caption);
        const QString when = menu_->model_->isClose(i.row()) ? tx("Close match") : ago(e->time);
        const double ww = QFontMetricsF(caption).horizontalAdvance(when);
        p->setFont(caption);
        p->setPen(faint);
        p->drawText(QRectF(right - ww, row.top(), ww, row.height()), Qt::AlignVCenter | Qt::AlignRight, when);
        right -= ww + 8;
        if (e->pinned() && !(menu_->showsPinned() && !menu_->searching())) {
            theme::paintIcon(p, QRectF(right - 12, cy - 6, 12, 12), "pinned", hit ? k.onAccent : k.accentText);
            right -= 12 + 8;
        }

        // its first line; a picture found by its text says that text
        const double left = icon.right() + 8;
        const QFont body = theme::font(theme::Type::Body);
        QString text;
        bool marked = !words.empty();
        QFont font = body;
        if (!e->title.isEmpty()) {  // its name
            text = e->title;
            font = theme::font(theme::Type::Strong);
        } else if (e->sensitive()) {
            text = tx("Hidden: looks like %1").arg(e->why);
            marked = false;
        } else if (e->kind == Kind::Picture) {
            if (marked && !e->seen.isEmpty() && !search::spans(e->seen.left(4000), words).isEmpty()) {
                text = tx("Picture: %1").arg(e->seen.simplified());
            } else {
                text = tx("Picture, %1").arg(e->sizeText());
                marked = false;
            }
        } else {
            text = e->line();
        }
        const QRect where = QRectF(left, row.top(), qMax(0.0, right - left), row.height()).toRect();
        rows::drawLine(p, where, text.left(4000), font, e->sensitive() && e->title.isEmpty() && !hit ? k.warn : ink, marked ? words : search::Query(), hit ? k.onAccent : k.accentText);
        p->restore();
    }

private:
    QuickList* menu_;
};

// a colour, on a chequerboard where it's see-through, with its values under it
class QuickSwatch : public QWidget {
public:
    QColor color;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
        p.setClipPath(path);
        p.fillRect(rect(), QColor("#ffffff"));
        for (int y = 0; y < height(); y += 8)
            for (int x = (y / 8) % 2 * 8; x < width(); x += 16) p.fillRect(x, y, 8, 8, QColor("#d6d6dc"));
        p.fillRect(rect(), color);
        p.setClipping(false);
        p.setPen(QPen(theme::t().border, 1));
        p.drawPath(path);
    }
};

// The window beside the quick list. Shown without being activated, and never focused: the keys stay in the list.
class QuickPreview : public QWidget {
public:
    static constexpr int WIDTH = 360;
    enum Page { TextPage, PicturePage, ColorPage, SecretPage };

    QuickPreview(History* history, QWidget* owner)
        : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus),
          history_(history) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setFocusPolicy(Qt::NoFocus);
        setWindowTitle(tx("Keepsake"));
        setAccessibleName(tx("All of it"));
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        panel_ = new FloatingPanel;
        outer->addWidget(panel_);
        auto* v = new QVBoxLayout(panel_->body());
        v->setContentsMargins(theme::S3, theme::S2 + 2, theme::S3, theme::S3);
        v->setSpacing(theme::S2);

        head_ = new QLabel;
        head_->setProperty("role", "hint");
        head_->setFont(theme::font(theme::Type::Caption));
        head_->setTextFormat(Qt::RichText);
        v->addWidget(head_);

        stack_ = new QStackedWidget;
        text_ = new QPlainTextEdit;
        text_->setObjectName("preview");
        text_->setReadOnly(true);
        text_->setFocusPolicy(Qt::NoFocus);
        text_->setTextInteractionFlags(Qt::NoTextInteraction);  // it's never focused: nothing could be done with a selection
        text_->setAccessibleName(tx("All of it"));
        text_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        stack_->addWidget(text_);
        picture_ = new QLabel;
        picture_->setObjectName("previewImage");
        picture_->setAlignment(Qt::AlignCenter);
        picture_->setProperty("role", "dim");
        picture_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);  // the picture never sizes the window
        stack_->addWidget(picture_);
        auto* colorPage = new QWidget;
        auto* cv = new QVBoxLayout(colorPage);
        cv->setContentsMargins(0, 0, 0, 0);
        cv->setSpacing(theme::S2);
        swatch_ = new QuickSwatch;
        cv->addWidget(swatch_, 1);
        colorValues_ = new QLabel;
        colorValues_->setFont(QFont(theme::monoFamily(), 10));
        colorValues_->setTextInteractionFlags(Qt::NoTextInteraction);
        cv->addWidget(colorValues_);
        stack_->addWidget(colorPage);
        secret_ = new QLabel;
        secret_->setObjectName("previewImage");
        secret_->setAlignment(Qt::AlignCenter);
        secret_->setWordWrap(true);
        secret_->setProperty("role", "dim");
        secret_->setContentsMargins(theme::S6, 0, theme::S6, 0);
        theme::balance(secret_);
        stack_->addWidget(secret_);
        v->addWidget(stack_, 1);

        seen_ = new QLabel;
        seen_->setTextFormat(Qt::PlainText);  // the text read in a picture: never read as HTML
        seen_->setProperty("role", "dim");
        seen_->setFont(theme::font(theme::Type::Caption));
        seen_->setWordWrap(true);
        seen_->hide();
        v->addWidget(seen_);
    }

    void showEntry(const EntryPtr& e) {
        if (e != e_ || (e && e->id != pngId_)) png_.clear();
        e_ = e;
        if (!e) return;
        const bool hidden = e->sensitive();

        // what it is, how big, where from and when: on one line, the end cut off where it doesn't fit
        QStringList rest;
        if (!hidden && e->kind != Kind::Color) {
            QString size = e->sizeText();
            if (const qsizetype lines = e->text.count('\n') + 1; e->kind == Kind::Text && lines > 1) size += tx(", %1 lines").arg(lines);
            rest << size;
        }
        if (!e->source.isEmpty()) rest << e->source;
        rest << entry::when(e->time);
        const QString kind = e->snippet() ? tx("Snippet") : e->kindName();
        const QString dot = QStringLiteral(" · ");
        QFont strong = head_->font();
        strong.setWeight(QFont::DemiBold);
        const int room = WIDTH - 2 * theme::S3 - QFontMetrics(strong).horizontalAdvance(kind) - 2;
        const QString tail = QFontMetrics(head_->font()).elidedText(dot + rest.join(dot), Qt::ElideRight, qMax(0, room));
        head_->setText(QStringLiteral("<span style=\"color:%1;font-weight:600\">%2</span>%3")
                           .arg(theme::t().text2.name(), kind.toHtmlEscaped(), tail.toHtmlEscaped()));

        seen_->setVisible(!hidden && !e->seen.isEmpty());
        if (hidden) {
            stack_->setCurrentIndex(SecretPage);
            secret_->setText(tx("Hidden, because it looks like %1. It can still be copied without being shown.").arg(e->why));
        } else if (e->kind == Kind::Picture) {
            stack_->setCurrentIndex(PicturePage);
            const QString s = e->seen.simplified();
            seen_->setText(tx("Text in it: %1").arg(s.size() > 160 ? s.left(159).trimmed() + QChar(0x2026) : s));
            if (png_.isEmpty()) {
                picture_->setPixmap({});
                picture_->setText(tx("Loading…"));
                const quint64 id = e->id;
                history_->picture(id, this, [this, id](const QByteArray& png) {
                    if (!e_ || e_->id != id) return;  // another one was chosen meanwhile
                    png_ = png;
                    pngId_ = id;
                    showPicture();
                });
            } else {
                showPicture();
            }
        } else if (e->kind == Kind::Color) {
            stack_->setCurrentIndex(ColorPage);
            const QColor c = entry::color(e->text);
            swatch_->color = c;
            swatch_->update();
            QString values = QStringLiteral("HEX  %1\nRGB  %2, %3, %4").arg(c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb)).arg(c.red()).arg(c.green()).arg(c.blue());
            values += QStringLiteral("\nHSL  %1°, %2%, %3%").arg(qMax(0, c.hslHue())).arg(qRound(c.hslSaturationF() * 100)).arg(qRound(c.lightnessF() * 100));
            colorValues_->setText(values);
        } else {
            stack_->setCurrentIndex(TextPage);
            const bool code = e->kind == Kind::Text && textops::looksLikeCode(e->text);
            QFont f = code ? QFont(theme::monoFamily()) : theme::font(theme::Type::Body);
            if (code) f.setPixelSize(12);
            text_->setFont(f);
            text_->setWordWrapMode(code ? QTextOption::NoWrap : QTextOption::WrapAtWordBoundaryOrAnywhere);
            text_->setPlainText(e->text.left(100000));
        }
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        if (e_ && e_->kind == Kind::Picture && !e_->sensitive() && !png_.isEmpty()) showPicture();
    }

private:
    void showPicture() {
        QImage img;
        if (png_.isEmpty() || !img.loadFromData(png_, "PNG")) {
            picture_->setText(tx("This picture couldn't be read."));
            return;
        }
        layout()->activate();
        const QSize room = picture_->size() - QSize(16, 16);
        const double dpr = devicePixelRatioF();
        QImage fitted = img.width() > room.width() || img.height() > room.height() ? img.scaled(room * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
        if (fitted.size() != img.size()) fitted.setDevicePixelRatio(dpr);
        picture_->setPixmap(QPixmap::fromImage(fitted));
    }

    History* history_;
    FloatingPanel* panel_;
    QLabel *head_, *picture_, *colorValues_, *secret_, *seen_;
    QStackedWidget* stack_;
    QPlainTextEdit* text_;
    QuickSwatch* swatch_;
    EntryPtr e_;
    QByteArray png_;  // the picture shown, as it was kept
    quint64 pngId_ = 0;
};

QuickList::QuickList(History* history, QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint), history_(history) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(tx("Keepsake"));
    setAccessibleName(tx("Quick list"));
    preview_ = new QuickPreview(history, this);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    panel_ = new FloatingPanel;
    outer->addWidget(panel_);
    auto* v = new QVBoxLayout(panel_->body());
    v->setContentsMargins(theme::S1, theme::S1, theme::S1, theme::S1);
    v->setSpacing(theme::S1);

    // at the top: the newest, or the pinned ones (Tab goes from one to the other), and the search, which takes their
    // place as soon as something is typed; both the same height, so nothing moves
    top_ = new QStackedWidget;
    top_->setFixedHeight(theme::H_CONTROL);
    tabs_ = new QWidget;
    auto* tabs = new QHBoxLayout(tabs_);
    tabs->setContentsMargins(2, 0, 0, 0);
    tabs->setSpacing(0);
    auto* group = new QButtonGroup(this);
    for (QToolButton** b : {&newest_, &pins_}) {
        *b = new QToolButton;
        (*b)->setProperty("kind", "text");
        (*b)->setCheckable(true);
        (*b)->setFocusPolicy(Qt::NoFocus);
        (*b)->setFont(theme::font(theme::Type::Caption));
        group->addButton(*b);
        tabs->addWidget(*b);
    }
    newest_->setText(tx("Newest"));
    pins_->setText(tx("Pinned"));
    newest_->setChecked(true);
    tabs->addStretch(1);
    find_ = new QToolButton;
    find_->setProperty("kind", "text");
    find_->setFocusPolicy(Qt::NoFocus);
    find_->setFont(theme::font(theme::Type::Caption));
    find_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    find_->setIcon(theme::icon("search"));
    find_->setIconSize(QSize(12, 12));
    find_->setText(tx("Type to search"));
    find_->setAccessibleName(tx("Search the history"));
    tabs->addWidget(find_);
    top_->addWidget(tabs_);
    search_ = new SearchField(tx("Search everything"));
    search_->setAccessibleName(tx("Search the history"));
    top_->addWidget(search_);
    v->addWidget(top_);
    connect(newest_, &QToolButton::clicked, this, [this] { showPinned(false); });
    connect(pins_, &QToolButton::clicked, this, [this] { showPinned(true); });
    connect(find_, &QToolButton::clicked, this, [this] { startSearch(); });

    model_ = new HistoryModel(history, this);
    list_ = new QListView;
    list_->setObjectName("quickList");
    list_->setModel(model_);
    list_->setItemDelegate(new QuickRow(this));
    list_->setUniformItemSizes(true);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setMouseTracking(true);
    list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    list_->setAccessibleName(tx("The newest things you copied"));
    v->addWidget(list_);
    empty_ = new QLabel;
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    empty_->setProperty("role", "dim");
    empty_->setFixedHeight(ROW * 3);
    empty_->setContentsMargins(theme::S3, 0, theme::S3, 0);
    theme::balance(empty_);
    empty_->hide();
    v->addWidget(empty_);

    auto* line = new Hairline;
    v->addWidget(line);
    hint_ = new QLabel;
    hint_->setProperty("role", "hint");
    hint_->setFont(theme::font(theme::Type::Caption));
    hint_->setWordWrap(true);
    hint_->setContentsMargins(theme::S1, 0, theme::S1, 2);
    v->addWidget(hint_);

    searchLater_.setSingleShot(true);
    searchLater_.setInterval(70);
    connect(&searchLater_, &QTimer::timeout, this, &QuickList::searchNow);
    connect(search_, &QLineEdit::textChanged, this, [this] {
        if (history_->items().size() > 4000) searchLater_.start();  // as in the window
        else searchNow();
    });
    connect(list_, &QListView::entered, this, [this](const QModelIndex& i) {
        // not just because the pointer was there when it opened (where scaling rounds, it seems to move a pixel)
        if (moved_ || (QCursor::pos() - pointer_).manhattanLength() > 4) {
            moved_ = true;
            select(i.row());
        }
    });
    connect(list_, &QListView::clicked, this, [this](const QModelIndex& i) {
        choose(i.row(), QApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    // what's copied while it's open shows at once; and it's never more than nine
    connect(model_, &QAbstractItemModel::rowsInserted, this, [this] { fit(); });
    connect(model_, &QAbstractItemModel::rowsRemoved, this, [this] { fit(); });
    connect(model_, &QAbstractItemModel::modelReset, this, [this] { fit(); });
    list_->installEventFilter(this);
    search_->installEventFilter(this);
    connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { updatePreview(); });
    setFixedWidth(WIDTH + 2 * FloatingPanel::SHADOW);
    applyKeys();
}

void QuickList::applyKeys() {
    // two lines, each hint kept whole
    QStringList one, two;
    if (searching_) {
        const QString paste = keymap::text(QStringLiteral("paste")), plain = keymap::text(QStringLiteral("plain")), first = keymap::text(QStringLiteral("first"));
        if (!paste.isEmpty()) one << tx("%1 pastes").arg(paste);
        if (!plain.isEmpty()) one << tx("%1 as plain text").arg(plain);
        if (!first.isEmpty()) two << tx("%1 pastes by number").arg(first);
        two << tx("Esc goes back");
    } else {
        one << tx("1–9 pastes") << tx("Shift+number as plain text");
        two << (previewing() ? tx("Space: hide the preview") : tx("Space: preview")) << (pinned_ ? tx("Tab: the newest") : tx("Tab: pinned items")) << tx("Esc closes");
    }
    const QString dot = QStringLiteral("  ·  ");
    for (QStringList* l : {&one, &two})
        for (QString& p : *l) p.replace(u' ', QChar(0x00A0));
    hint_->setText(one.isEmpty() ? two.join(dot) : one.join(dot) + QStringLiteral("\n") + two.join(dot));
}

int QuickList::rows() const { return std::min(ROWS, model_->rowCount()); }

EntryPtr QuickList::at(int row) const { return row >= 0 && row < rows() ? model_->at(row) : nullptr; }

void QuickList::popUp(const QRect& caret) {
    caret_ = caret.isEmpty() ? QRect(QCursor::pos(), QSize(1, 1)) : caret;  // it stays there, when it changes size
    pointer_ = QCursor::pos();
    moved_ = false;
    choosing_ = false;
    hit_ = -1;
    // the newest, each time
    searching_ = false;
    searchLater_.stop();
    search_->blockSignals(true);
    search_->clear();
    search_->blockSignals(false);
    top_->setCurrentWidget(tabs_);
    showPinned(false);
    show();
    raise();
    activateWindow();
    winsys::bringToFront(this);
    winsys::hideFromCapture(this, settings().hideFromCapture);
    select(0);
    list_->setFocus();
    updatePreview();
}

void QuickList::showPinned(bool on) {
    pinned_ = on;
    (on ? pins_ : newest_)->setChecked(true);
    list_->setAccessibleName(on ? tx("Pinned items") : tx("The newest things you copied"));
    model_->setSearch({});
    model_->setNarrow({});
    model_->setFilter(on ? HistoryModel::Pinned : HistoryModel::All);
    applyKeys();
    fit();
    select(0);
}

void QuickList::startSearch(const QString& typed) {
    searching_ = true;
    top_->setCurrentWidget(search_);
    search_->blockSignals(true);
    search_->setText(typed);
    search_->blockSignals(false);
    search_->setFocus();
    search_->end(false);
    model_->setFilter(HistoryModel::All);  // everything, the pinned items too
    list_->setAccessibleName(tx("History"));
    applyKeys();
    searchNow();
}

void QuickList::stopSearch() {
    searchLater_.stop();
    searching_ = false;
    search_->blockSignals(true);
    search_->clear();
    search_->blockSignals(false);
    top_->setCurrentWidget(tabs_);
    list_->setFocus();
    showPinned(pinned_);  // back where it was
}

void QuickList::searchNow() {
    searchLater_.stop();
    if (!searching_) return;
    model_->setSearch(search_->text());
    fit();
    select(0);
}

void QuickList::fit() {
    const int n = rows();
    list_->setFixedHeight(n * ROW);
    list_->setVisible(n > 0);
    empty_->setVisible(n == 0);
    if (n == 0)
        empty_->setText(searching_ && !model_->search().isEmpty() ? tx("Nothing matches “%1”.").arg(model_->search())
                        : pinned_ && !searching_                ? tx("Nothing is pinned yet. Pin what you paste often, and it's here.")
                                                                : tx("Nothing is kept yet. What you copy shows up here."));
    if (list_->currentIndex().row() >= n) select(n - 1);
    list_->scrollToTop();
    const int h = panel_->neededHeight();  // smaller too, as when there are fewer pinned items, or matches
    layout()->activate();
    resize(width(), h);
    if (!caret_.isNull()) move(FloatingPanel::placeAt(caret_, size()));
    placePreview();
}

void QuickList::dismiss() {
    if (!isVisible()) return;
    hide();
    if (!choosing_) emit dismissed();
}

void QuickList::select(int row) {
    if (row < 0 || row >= rows()) return;
    list_->setCurrentIndex(model_->index(row));
}

void QuickList::choose(int row, bool plain) {
    const EntryPtr e = at(row);
    if (!e || choosing_) return;
    choosing_ = true;
    hit_ = row;
    list_->viewport()->update();
    emit chosen(e, plain);  // pasted at once; the menu, in the accent colour, goes a moment later
    QTimer::singleShot(90, this, [this, row] {
        if (!choosing_ || hit_ != row) return;  // opened again meanwhile
        hide();
        hit_ = -1;
    });
}

bool QuickList::eventFilter(QObject* o, QEvent* e) {
    if (e->type() != QEvent::KeyPress || (o != list_ && o != search_)) return QWidget::eventFilter(o, e);
    auto* k = static_cast<QKeyEvent*>(e);
    const Qt::KeyboardModifiers mods = k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    const bool shift = mods & Qt::ShiftModifier, held = mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (searchLater_.isActive() && (k->text().isEmpty() || !k->text().at(0).isPrint())) searchNow();  // what was typed counts first
    if (keymap::matches(QStringLiteral("plain"), k) || keymap::matches(QStringLiteral("paste"), k)) {
        choose(list_->currentIndex().row(), keymap::matches(QStringLiteral("plain"), k));
        return true;
    }
    if (const int n = digit(k); n >= 0) {
        // a number alone pastes; in the search it's typed, and the keys held for the first nine in the window choose
        if (!searching_ && !held) {
            choose(n, shift);
            return true;
        }
        const Qt::KeyboardModifiers first = keymap::firstMods();
        if (first != Qt::NoModifier && (mods & ~Qt::ShiftModifier) == (first & ~Qt::ShiftModifier)) {
            choose(n, shift && !(first & Qt::ShiftModifier));
            return true;
        }
    }
    const int n = rows(), at = list_->currentIndex().row();
    switch (k->key()) {
    case Qt::Key_Escape:
        if (searching_) stopSearch();
        else dismiss();
        return true;
    case Qt::Key_Space:
        if (searching_ || held) break;  // in the search, a space is typed
        setPreview(!previewing());
        return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        if (!searching_) showPinned(!pinned_);
        return true;
    case Qt::Key_Down:
        if (n) select((at + 1) % n);
        return true;
    case Qt::Key_Up:
        if (n) select((at - 1 + n) % n);
        return true;
    case Qt::Key_PageUp: select(0); return true;
    case Qt::Key_PageDown: select(n - 1); return true;
    case Qt::Key_Home:
    case Qt::Key_End:
        if (searching_) break;  // in the search: where its text cursor goes
        select(k->key() == Qt::Key_Home ? 0 : n - 1);
        return true;
    case Qt::Key_Backspace:
        if (searching_ && search_->text().isEmpty()) {  // nothing more to take away: the newest again
            stopSearch();
            return true;
        }
        break;
    default: break;
    }
    if (keymap::matches(QStringLiteral("search"), k)) {
        if (!searching_) startSearch();
        return true;
    }
    if (!searching_) {
        // a letter, or anything else that types but a space, starts the search with it
        const QString t = k->text();
        if (!held && !t.isEmpty() && t.at(0).isPrint() && !t.at(0).isSpace()) startSearch(t);
        return true;  // nothing else here
    }
    if (o == list_) {  // typing goes to the search
        search_->setFocus();
        QApplication::sendEvent(search_, e);
        return true;
    }
    return false;  // the search's own: what's typed, Backspace, ← →, Ctrl+A
}

bool QuickList::previewing() const { return settings().quickPreview; }

QWidget* QuickList::previewWindow() const { return preview_; }

void QuickList::setPreview(bool on) {
    if (settings().quickPreview != on) {
        settings().quickPreview = on;
        settings().save();
    }
    applyKeys();
    fit();  // the hints may take a line more, or less
    updatePreview();
}

void QuickList::updatePreview() {
    const EntryPtr e = previewing() && isVisible() && !choosing_ ? at(list_->currentIndex().row()) : nullptr;
    if (!e) {
        preview_->hide();
        return;
    }
    preview_->showEntry(e);
    if (preview_->isVisible()) return;
    placePreview();
    preview_->show();
    winsys::hideFromCapture(preview_, settings().hideFromCapture);
}

void QuickList::placePreview() {
    if (!previewing()) return;
    // the same height as the list (within reason), level with its top; with its bottom, when the list is above the
    // text cursor
    const int sh = FloatingPanel::SHADOW, gap = theme::S2;
    const QRect me = geometry();
    const QRect room = (screen() ? screen() : QGuiApplication::primaryScreen())->availableGeometry();
    const QSize size(QuickPreview::WIDTH + 2 * sh, std::clamp(me.height(), 240 + 2 * sh, 420 + 2 * sh));
    const int right = me.right() + 1 - 2 * sh + gap, left = me.left() + 2 * sh - gap - size.width();
    // where it doesn't fit on either side: on the side with more room, over the list a little
    const bool fitsRight = right + size.width() - sh <= room.right() + 1;
    int x = fitsRight || room.right() - me.right() >= me.left() - room.left() ? right : left;
    if (!fitsRight && left + sh >= room.left()) x = left;
    const bool above = me.center().y() < caret_.center().y();
    int y = above ? me.bottom() + 1 - size.height() : me.top();
    x = std::clamp(x, room.left() - sh, room.right() - size.width() + sh);
    y = std::clamp(y, room.top() - (sh - 4), room.bottom() - size.height() + sh + 4);
    preview_->setGeometry(QRect(QPoint(x, y), size));
}

void QuickList::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    preview_->hide();
}

void QuickList::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    // a click anywhere else, or another window in front: it goes, as a menu would
    if (e->type() == QEvent::ActivationChange && !isActiveWindow() && isVisible())
        QMetaObject::invokeMethod(this, [this] {
            if (QApplication::activeWindow() == preview_) {  // the preview is never meant to have it (where Windows gave it anyway)
                activateWindow();
                return;
            }
            if (!isActiveWindow() && !QApplication::activePopupWidget()) dismiss();
        }, Qt::QueuedConnection);
}
