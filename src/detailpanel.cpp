#include "detailpanel.h"

#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include "history.h"
#include "i18n.h"
#include "pinkeys.h"
#include "keymap.h"
#include "settings.h"
#include "snippets.h"
#include "textops.h"
#include "theme.h"
#include "widgets.h"

namespace {
enum Page { TextPage, PicturePage, ColorPage, SecretPage };

// a colour, big, over checkers for its transparency
class Swatch : public QLabel {
public:
    using QLabel::QLabel;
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
}  // namespace

DetailPanel::DetailPanel(History* history, QWidget* parent) : QWidget(parent), history_(history) {
    setObjectName("detail");
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(312);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 14, 16, 14);
    v->setSpacing(12);

    auto* head = new QHBoxLayout;
    title_ = theme::label("Details", theme::Type::Subtitle);
    close_ = theme::iconButton("close", {}, 14);
    connect(close_, &QToolButton::clicked, this, &DetailPanel::hideRequested);
    head->addWidget(title_, 1);
    head->addWidget(close_);
    v->addLayout(head);

    nothing_ = new EmptyState("text", tx("Nothing chosen"), tx("Choose an item to see all of it here."), {}, this);
    v->addWidget(nothing_, 1);

    body_ = new QWidget(this);
    auto* bv = new QVBoxLayout(body_);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(12);
    stack_ = new QStackedWidget(body_);
    text_ = new QPlainTextEdit;
    text_->setObjectName("preview");
    text_->setReadOnly(true);
    text_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text_->setAccessibleName(tx("All of it"));
    stack_->addWidget(text_);
    picture_ = new QLabel;
    picture_->setObjectName("previewImage");
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setMinimumHeight(120);
    stack_->addWidget(picture_);
    auto* colorPage = new QWidget;
    auto* cv = new QVBoxLayout(colorPage);
    cv->setContentsMargins(0, 0, 0, 0);
    cv->setSpacing(10);
    swatch_ = new Swatch;
    swatch_->setFixedHeight(120);
    colorValues_ = new QLabel;
    colorValues_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    colorValues_->setFont(QFont(theme::monoFamily(), 10));
    cv->addWidget(swatch_);
    cv->addWidget(colorValues_);
    cv->addStretch();
    stack_->addWidget(colorPage);
    auto* secret = new QWidget;
    auto* sv = new QVBoxLayout(secret);
    sv->setContentsMargins(4, 16, 4, 0);
    sv->setSpacing(10);
    auto* lock = new QLabel;
    lock->setPixmap(theme::pixmap("lock", 32, theme::t().text3, devicePixelRatioF()));
    lock->setAlignment(Qt::AlignHCenter);
    secretText_ = new QLabel;
    secretText_->setWordWrap(true);
    secretText_->setAlignment(Qt::AlignHCenter);
    secretText_->setProperty("role", "dim");
    theme::balance(secretText_);
    show_ = new QPushButton(tx("Show it"));
    notSecret_ = new QPushButton(tx("It isn't secret"));
    notSecret_->setProperty("kind", "link");
    auto* sb = new QHBoxLayout;
    sb->addStretch();
    sb->addWidget(show_);
    sb->addStretch();
    auto* sb2 = new QHBoxLayout;
    sb2->addStretch();
    sb2->addWidget(notSecret_);
    sb2->addStretch();
    sv->addWidget(lock);
    sv->addWidget(secretText_);
    sv->addLayout(sb);
    sv->addLayout(sb2);
    sv->addStretch();
    stack_->addWidget(secret);
    bv->addWidget(stack_, 1);
    connect(show_, &QPushButton::clicked, this, [this] {
        shown_ = true;
        showEntry(e_);
    });
    connect(notSecret_, &QPushButton::clicked, this, [this] {
        if (e_) history_->reveal(e_->id);
    });

    meta_ = new QWidget(body_);
    auto* g = new QGridLayout(meta_);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(12);
    g->setVerticalSpacing(6);
    for (int i = 0; i < 10; ++i) {
        auto* k = new QLabel;
        k->setProperty("role", "hint");
        auto* val = new QLabel;
        val->setTextFormat(Qt::PlainText);  // names, apps, sites and tags come from outside: never read as HTML
        val->setWordWrap(true);
        val->setTextInteractionFlags(Qt::TextSelectableByMouse);
        g->addWidget(k, i, 0, Qt::AlignTop);
        g->addWidget(val, i, 1);
        metaKeys_ << k;
        metaValues_ << val;
    }
    g->setColumnStretch(1, 1);
    bv->addWidget(meta_);

    actions_ = new QWidget(body_);
    auto* a = new QHBoxLayout(actions_);
    a->setContentsMargins(0, 0, 0, 0);
    a->setSpacing(8);
    copy_ = new QPushButton(theme::icon("copy", theme::Tint::OnAccent), tx("Copy"));
    copy_->setProperty("accent", true);
    plain_ = new QPushButton(theme::icon("text"), tx("Copy as plain text"));
    plain_->setAccessibleName(tx("Copy as plain text"));
    pin_ = theme::iconButton("pin", {}, 16, true);
    delete_ = theme::iconButton("delete", {});
    ocr_ = new QPushButton(theme::icon("scan"), tx("Copy text"));
    ocr_->setAccessibleName(tx("Copy text"));
    edit_ = theme::iconButton("edit", {});
    tags_ = theme::iconButton("tag", {});
    applyKeys();
    a->addWidget(copy_);
    a->addWidget(plain_);
    a->addWidget(ocr_);
    a->addStretch();
    a->addWidget(edit_);
    a->addWidget(tags_);
    a->addWidget(pin_);
    a->addWidget(delete_);
    bv->addWidget(actions_);
    v->addWidget(body_, 1);
    connect(copy_, &QPushButton::clicked, this, [this] { emit copyRequested(false); });
    connect(plain_, &QPushButton::clicked, this, [this] { emit copyRequested(true); });
    connect(pin_, &QToolButton::clicked, this, [this] { emit pinRequested(); });
    connect(edit_, &QToolButton::clicked, this, [this] { emit editRequested(); });
    connect(tags_, &QToolButton::clicked, this, [this] { emit tagsRequested(); });
    connect(ocr_, &QPushButton::clicked, this, [this] { emit textRequested(); });
    connect(delete_, &QToolButton::clicked, this, [this] { emit deleteRequested(); });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this, lock] {
        lock->setPixmap(theme::pixmap("lock", 32, theme::t().text3, devicePixelRatioF()));
        refresh();
    });
    showEntry(nullptr);
}

void DetailPanel::showEntry(const EntryPtr& e) {
    if (e != e_) {
        shown_ = false;
        png_.clear();
    }
    e_ = e;
    nothing_->setVisible(!e);
    body_->setVisible(bool(e));
    if (!e) {
        title_->setText(tx("Details"));
        return;
    }
    title_->setText(e->snippet() ? tx("Snippet") : e->kindName());
    const bool hidden = e->sensitive() && !shown_;
    if (hidden) {
        stack_->setCurrentIndex(SecretPage);
        secretText_->setText(tx("Hidden, because it looks like %1. It can still be copied without being shown.").arg(e->why));
    } else if (e->kind == Kind::Picture) {
        stack_->setCurrentIndex(PicturePage);
        if (png_.isEmpty()) {
            picture_->setText(tx("Loading…"));
            const quint64 id = e->id;
            history_->picture(id, this, [this, id](const QByteArray& png) {
                if (!e_ || e_->id != id) return;
                png_ = png;
                showPicture();
            });
        } else {
            showPicture();
        }
    } else if (e->kind == Kind::Color) {
        stack_->setCurrentIndex(ColorPage);
        const QColor c = entry::color(e->text);
        static_cast<Swatch*>(swatch_)->color = c;
        swatch_->update();
        QString values = QStringLiteral("HEX  %1\nRGB  %2, %3, %4").arg(c.name(c.alpha() < 255 ? QColor::HexArgb : QColor::HexRgb)).arg(c.red()).arg(c.green()).arg(c.blue());
        values += QStringLiteral("\nHSL  %1°, %2%, %3%").arg(qMax(0, c.hslHue())).arg(qRound(c.hslSaturationF() * 100)).arg(qRound(c.lightnessF() * 100));
        if (c.alpha() < 255) values += QStringLiteral("\nAlpha  %1%").arg(qRound(c.alphaF() * 100));
        colorValues_->setText(values);
    } else {
        stack_->setCurrentIndex(TextPage);
        const bool code = e->kind == Kind::Text && textops::looksLikeCode(e->text);
        QFont f = code ? QFont(theme::monoFamily()) : theme::font(theme::Type::Body);
        if (code) f.setPixelSize(12);
        text_->setFont(f);
        text_->setWordWrapMode(code ? QTextOption::NoWrap : QTextOption::WrapAtWordBoundaryOrAnywhere);
        text_->setPlainText(e->text.left(200000));
    }
    QList<QPair<QString, QString>> rows;
    if (!e->snippet() && !e->title.isEmpty()) rows << QPair<QString, QString>{tx("Name"), e->title};
    if (e->snippet()) {
        rows << QPair<QString, QString>{tx("Name"), e->title};
        const QStringList f = snippets::fields(e->text);
        if (!f.isEmpty()) rows << QPair<QString, QString>{tx("Asks for"), f.join(QStringLiteral(", "))};
    }
    rows << QPair<QString, QString>{e->snippet() ? tx("Saved") : tx("Copied"), entry::when(e->time, true)};
    if (e->first && e->first != e->time) rows << QPair<QString, QString>{tx("First copied"), entry::when(e->first, true)};
    if (!e->source.isEmpty() && !e->snippet()) rows << QPair<QString, QString>{tx("From"), e->sourceExe.isEmpty() || e->source == e->sourceExe ? e->source : QStringLiteral("%1 (%2)").arg(e->source, e->sourceExe)};
    if (e->privateWindow()) {
        const int min = settings().forgetSecretsMin;
        const QString gone = i18n::locale().toString(QDateTime::fromMSecsSinceEpoch(e->time + qint64(min) * 60000).time(), QLocale::ShortFormat);
        rows << QPair<QString, QString>{tx("Private window"), e->pinned() ? tx("Kept, because it's pinned") : min > 0 ? tx("Erased at %1").arg(gone) : tx("Kept")};
    }
    if (e->forgetOnce()) rows << QPair<QString, QString>{tx("Erased"), tx("Once it's used")};
    else if (e->forgetAt) rows << QPair<QString, QString>{tx("Erased"), entry::when(e->forgetAt, true)};
    if (!hidden) {
        QString size = e->sizeText();
        if (const qsizetype lines = e->text.count('\n') + 1; e->kind == Kind::Text && lines > 1) size += tx(", %1 lines").arg(lines);  // one: not said
        if (e->kind == Kind::Picture) size += QStringLiteral(", ") + i18n::locale().formattedDataSize(e->pictureBytes, 1, QLocale::DataSizeTraditionalFormat);
        if (e->kind != Kind::Color) rows << QPair<QString, QString>{e->kind == Kind::Link ? tx("Site") : tx("Size"), size};
    }
    if (e->uses > 1) rows << QPair<QString, QString>{e->snippet() ? tx("Used") : tx("Copied"), tx("%1 times").arg(e->uses)};
    if (!e->tags.isEmpty()) rows << QPair<QString, QString>{tx("Tags"), QLatin1Char('#') + e->tags.join(QStringLiteral("  #"))};
    if (const QString key = pinkeys::text(e->id); !key.isEmpty()) rows << QPair<QString, QString>{tx("Key"), tx("%1, in any app").arg(key)};
    if (!e->seen.isEmpty()) {  // the start of what Windows read in it, on two lines or so
        const QString s = e->seen.simplified();
        rows << QPair<QString, QString>{tx("Text in it"), s.size() > 90 ? s.left(89).trimmed() + QChar(0x2026) : s};
    }
    for (int i = 0; i < metaKeys_.size(); ++i) {
        const bool here = i < rows.size();
        metaKeys_[i]->setVisible(here);
        metaValues_[i]->setVisible(here);
        if (here) {
            metaKeys_[i]->setText(rows[i].first);
            metaValues_[i]->setText(rows[i].second);
        }
    }
    plain_->setVisible(!e->html.isEmpty());
    ocr_->setVisible(e->kind == Kind::Picture);
    edit_->setVisible(e->editable() && !hidden);
    pin_->setVisible(!e->snippet());
    pin_->setChecked(e->pinned());
    pin_->setToolTip(theme::tip(e->pinned() ? "Unpin" : "Pin", keymap::text(QStringLiteral("pin"))));
    theme::setButtonIcon(pin_, e->pinned() ? "pinned" : "pin");
    fitActions();
}

void DetailPanel::fitActions() {
    // Copy and the tools always; "Copy as plain text" or "Copy text" with its words when they fit beside them, and
    // otherwise as an icon like the tools, with the words in its tip
    const std::pair<QPushButton*, QString> second[] = {{plain_, tx("Copy as plain text")}, {ocr_, tx("Copy text")}};
    int need = 0, shown = 0;
    for (const auto& [b, words] : second) {
        b->setText(words);
        b->setProperty("iconOnly", false);
    }
    for (QWidget* w : {static_cast<QWidget*>(copy_), static_cast<QWidget*>(plain_), static_cast<QWidget*>(ocr_), static_cast<QWidget*>(edit_),
                       static_cast<QWidget*>(tags_), static_cast<QWidget*>(pin_), static_cast<QWidget*>(delete_)})
        if (w->isVisibleTo(this)) {
            need += w->sizeHint().width();
            ++shown;
        }
    need += (shown + 1) * actions_->layout()->spacing();  // and room between the two groups
    const bool fits = need <= actions_->width();
    for (const auto& [b, words] : second) {
        if (!fits) b->setText({});
        b->setProperty("iconOnly", !fits);
        b->style()->unpolish(b);
        b->style()->polish(b);
    }
}

void DetailPanel::showPicture() {
    QImage img;
    if (png_.isEmpty() || !img.loadFromData(png_, "PNG")) {
        picture_->setText(tx("This picture couldn't be read."));
        return;
    }
    const QSize room = picture_->size() - QSize(16, 16);
    const double dpr = devicePixelRatioF();
    QImage fitted = img.size().width() > room.width() || img.size().height() > room.height()
                        ? img.scaled(room * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        : img;
    if (fitted.size() != img.size()) fitted.setDevicePixelRatio(dpr);
    picture_->setPixmap(QPixmap::fromImage(fitted));
}

void DetailPanel::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (e_ && e_->kind == Kind::Picture && !png_.isEmpty()) showPicture();
    if (e_) fitActions();
}

void DetailPanel::applyKeys() {
    auto k = [](const char* id) { return keymap::text(QString::fromLatin1(id)); };
    close_->setToolTip(theme::tip("Hide the details", k("details")));
    copy_->setToolTip(theme::tip("Put it on the clipboard", k("paste")));
    plain_->setToolTip(theme::tip("Without the formatting", k("plain")));
    pin_->setToolTip(theme::tip(e_ && e_->pinned() ? "Unpin" : "Pin", k("pin")));
    delete_->setToolTip(theme::tip("Delete", k("delete")));
    ocr_->setToolTip(theme::tip("Copy the text in the picture", k("readText")));
    edit_->setToolTip(theme::tip("Edit", k("edit")));
    tags_->setToolTip(theme::tip("Tags", k("tags")));
}
