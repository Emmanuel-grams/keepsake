#include "widgets.h"

#include <QApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>
#include <QShortcut>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QAction>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <cmath>

#include "i18n.h"
#include "keymap.h"
#include "access.h"
#include "theme.h"

using theme::t;

// ---------------------------------------------------------------- switch
ToggleSwitch::ToggleSwitch(QWidget* parent) : QAbstractButton(parent), hover_(this, [this] { update(); }), press_(this, [this] { update(); }) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setFixedSize(38, 22);
    anim_ = new QVariantAnimation(this);
    connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        pos_ = v.toDouble();
        update();
    });
    connect(this, &QAbstractButton::pressed, this, [this] { press_.to(1, motion::FASTER); });
    connect(this, &QAbstractButton::released, this, [this] { press_.to(0, motion::FAST); });
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        if (!isVisible() || !theme::motion()) {
            pos_ = on;
            return update();
        }
        anim_->stop();
        anim_->setStartValue(pos_);
        anim_->setEndValue(on ? 1.0 : 0.0);
        anim_->setDuration(motion::ms(motion::FAST));
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        anim_->start();
    });
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(1, 2, 36, 18);
    QColor off = t().border, on = hover_.now() > .5 ? t().accentHover : t().accent;
    QColor track(int(off.red() + (on.red() - off.red()) * pos_), int(off.green() + (on.green() - off.green()) * pos_), int(off.blue() + (on.blue() - off.blue()) * pos_));
    p.setPen(Qt::NoPen);
    p.setBrush(isEnabled() ? track : t().line);
    p.drawRoundedRect(r, 9, 9);
    p.setBrush(isEnabled() ? QColor(Qt::white) : t().text3);
    // the knob grows a little when pointed at, and gets longer towards the other side when pressed
    const double rad = 6.3 + .7 * hover_.now(), longer = 4 * press_.now();
    const double cx = r.left() + 9 + pos_ * 18;
    p.drawRoundedRect(QRectF(cx - rad - longer * pos_, r.center().y() - rad, 2 * rad + longer, 2 * rad), rad, rad);
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(t().accent, 1.4));
        p.drawRoundedRect(QRectF(rect()).adjusted(.7, .7, -.7, -.7), 11, 11);
    }
}

// ---------------------------------------------------------------- segmented
Segmented::Segmented(QWidget* parent) : QWidget(parent), way_(this, [this] { update(); }, 1) {
    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(3, 3, 3, 3);
    row_->setSpacing(2);
    setFixedHeight(32);
}

void Segmented::addOption(const QString& text, const QString& id, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName("segment");
    b->setText(text);
    b->setToolTip(tip);
    b->setCheckable(true);
    b->setFixedHeight(26);
    b->setProperty("id", id);
    b->setFocusPolicy(Qt::NoFocus);
    connect(b, &QToolButton::clicked, this, [this, id] {
        setCurrent(id);
        emit picked(id);
    });
    row_->addWidget(b);
    buttons_ << b;
    if (cur_.isEmpty()) setCurrent(id);
}

void Segmented::setCurrent(const QString& id) {
    const bool other = cur_ != id && !cur_.isEmpty() && isVisible();
    cur_ = id;
    for (auto* b : std::as_const(buttons_)) b->setChecked(b->property("id").toString() == id);
    if (other && to_.isValid()) {
        from_ = to_;
        way_.set(0);
        way_.to(1, motion::NORMAL, motion::Ease::Fade);
    }
    update();
}

QStringList Segmented::texts() const {
    QStringList l;
    for (auto* b : buttons_) l << b->text();
    return l;
}

void Segmented::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(t().line, 1));
    p.setBrush(t().field);
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 7, 7);
    if (!motion::on()) return;  // the style sheet does it
    for (auto* b : std::as_const(buttons_))
        if (b->property("id").toString() == cur_) to_ = QRectF(b->geometry());
    if (!from_.isValid()) from_ = to_;
    // the side that leads is ahead of the other
    const double lead = motion::eased(motion::Ease::Enter, way_.now()), trail = motion::eased(motion::Ease::Move, way_.now());
    const bool right = to_.x() >= from_.x();
    const double l = from_.left() + (to_.left() - from_.left()) * (right ? trail : lead), r = from_.right() + (to_.right() - from_.right()) * (right ? lead : trail);
    p.setPen(Qt::NoPen);
    QColor on = t().text;
    on.setAlphaF(t().dark ? .13f : .10f);
    p.setBrush(on);
    p.drawRoundedRect(QRectF(l, to_.y(), r - l, to_.height()), 5, 5);
}

// ---------------------------------------------------------------- floating panel
FloatingPanel::FloatingPanel(QWidget* parent) : QWidget(parent) {
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(SHADOW, SHADOW - 4, SHADOW, SHADOW + 4);
    body_ = new QWidget;
    body_->setObjectName("stripBody");
    body_->setCursor(Qt::ArrowCursor);
    l->addWidget(body_);
    setAttribute(Qt::WA_NoMousePropagation);
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] { update(); });
}

QPoint FloatingPanel::placeAt(const QRect& caret, const QSize& window) {
    const QPoint at = caret.isEmpty() ? QCursor::pos() : caret.bottomLeft();
    QScreen* screen = QGuiApplication::screenAt(at);
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QRect room = screen->availableGeometry();
    const int sh = SHADOW;
    QPoint pos(at.x() - sh, at.y() + (caret.isEmpty() ? 4 : 2) - (sh - 4));
    if (pos.y() + window.height() - sh > room.bottom()) {
        const int top = caret.isEmpty() ? at.y() : caret.top();
        pos.setY(top - window.height() + sh - 2);
    }
    pos.setX(std::clamp(pos.x(), room.left() - sh, room.right() - window.width() + sh));
    pos.setY(std::clamp(pos.y(), room.top() - (sh - 4), room.bottom() - window.height() + sh + 4));
    return pos;
}

int FloatingPanel::neededHeight() {
    // hiding something doesn't reach the layouts around it before the next round of events
    if (body_->layout()) body_->layout()->activate();
    layout()->invalidate();
    layout()->activate();
    return sizeHint().height();
}

// The shadow isn't part of the panel: what happens there is meant for what lies below.
bool FloatingPanel::event(QEvent* e) {
    auto pass = [&](const QPointF& at) {
        const bool outside = !body_->geometry().contains(at.toPoint());
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) through_ = outside;
        return e->type() == QEvent::Wheel ? outside : through_;
    };
    switch (e->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove: {
        auto* m = static_cast<QMouseEvent*>(e);
        if (!parentWidget() || !pass(m->position())) break;
        QMouseEvent x(m->type(), mapToParent(m->position()), m->globalPosition(), m->button(), m->buttons(), m->modifiers(), m->pointingDevice());
        QApplication::sendEvent(parentWidget(), &x);
        if (m->type() == QEvent::MouseButtonRelease && m->buttons() == Qt::NoButton) through_ = false;
        return true;
    }
    case QEvent::Wheel: {
        auto* w = static_cast<QWheelEvent*>(e);
        if (!parentWidget() || !pass(w->position())) break;
        QWheelEvent x(mapToParent(w->position()), w->globalPosition(), w->pixelDelta(), w->angleDelta(), w->buttons(), w->modifiers(), w->phase(), w->inverted());
        QApplication::sendEvent(parentWidget(), &x);
        return true;
    }
    default: break;
    }
    return QWidget::event(e);
}

void FloatingPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(body_->geometry()).adjusted(-.5, -.5, .5, .5);
    // a soft shadow from a few widening outlines; cheap enough to paint every time
    p.setPen(Qt::NoPen);
    const QColor s = t().shadow;
    for (int i = SHADOW - 2; i > 0; i -= 2) {
        QColor c = s;
        c.setAlphaF(float(s.alphaF() * .11 * (1 - double(i) / SHADOW)));
        p.setBrush(c);
        p.drawRoundedRect(r.adjusted(-i, -i + 4, i, i + 3).intersected(QRectF(rect())), theme::R_FLOAT + i, theme::R_FLOAT + i);
    }
    p.setBrush(t().raised);
    p.setPen(QPen(t().border, 1));
    p.drawRoundedRect(r, theme::R_FLOAT, theme::R_FLOAT);
}

// ---------------------------------------------------------------- search field
SearchField::SearchField(const QString& placeholder, QWidget* parent) : QLineEdit(parent) {
    setPlaceholderText(placeholder);
    setClearButtonEnabled(false);
    addAction(theme::icon("search", theme::Tint::Dim), QLineEdit::LeadingPosition)->setText(tx("Search"));  // its name, for screen readers
    QAction* x = addAction(theme::icon("close", theme::Tint::Dim), QLineEdit::TrailingPosition);
    x->setText(tx("Clear the search"));
    x->setToolTip(tx("Clear the search"));
    x->setVisible(false);
    connect(x, &QAction::triggered, this, &QLineEdit::clear);
    connect(this, &QLineEdit::textChanged, this, [x](const QString& s) { x->setVisible(!s.isEmpty()); });
    setMinimumHeight(30);
}

// ---------------------------------------------------------------- empty state
EmptyState::EmptyState(const QString& iconName, const QString& title, const QString& text, const QString& button, QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 24, 20, 24);
    v->setSpacing(6);
    v->addStretch(2);
    auto* ic = new QToolButton;
    ic->setIcon(theme::icon(iconName, theme::Tint::Dim));
    ic->setIconSize(QSize(30, 30));
    ic->setEnabled(true);
    ic->setAttribute(Qt::WA_TransparentForMouseEvents);
    ic->setAccessibleName(tx(title));
    ic->setProperty("picture", true);  // nothing to press
    v->addWidget(ic, 0, Qt::AlignHCenter);
    v->addSpacing(4);
    title_ = theme::label(title, theme::Type::Strong);
    title_->setAlignment(Qt::AlignCenter);
    title_->setWordWrap(true);
    text_ = theme::label(text, theme::Type::Body, "dim");
    text_->setAlignment(Qt::AlignCenter);
    text_->setWordWrap(true);
    theme::balance(title_);
    theme::balance(text_);
    v->addWidget(title_);
    v->addWidget(text_);
    if (!button.isEmpty()) {
        v->addSpacing(8);
        auto* b = new QPushButton(button);
        connect(b, &QPushButton::clicked, this, &EmptyState::clicked);
        v->addWidget(b, 0, Qt::AlignHCenter);
    }
    v->addStretch(3);
}

void EmptyState::setText(const QString& title, const QString& text) {
    title_->setText(title);
    text_->setText(text);
}

// ---------------------------------------------------------------- toast
Toast::Toast(QWidget* parent) : QWidget(parent) {
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(26, 18, 26, 24);
    h->setSpacing(10);
    icon_ = new QLabel;
    text_ = new QLabel;
    text_->setTextFormat(Qt::PlainText);  // messages name items, files and apps: never read as HTML
    text_->setWordWrap(true);
    text_->setMaximumWidth(380);
    action_ = new QPushButton;
    action_->setProperty("kind", "link");
    action_->setFocusPolicy(Qt::NoFocus);
    action_->setCursor(Qt::PointingHandCursor);
    h->addWidget(icon_);
    h->addWidget(text_, 1);
    h->addWidget(action_);
    connect(action_, &QPushButton::clicked, this, [this] {
        fade(false);
        key_->setEnabled(false);
        if (f_) f_();
    });
    key_ = new QShortcut(parent);  // the window's: wherever its focus is, unless a field uses the key itself
    key_->setContext(Qt::WindowShortcut);
    key_->setEnabled(false);
    connect(key_, &QShortcut::activated, this, [this] {
        if (isVisible() && action_->isVisible()) action_->click();
    });
    timer_.setSingleShot(true);
    timer_.setInterval(3800);
    connect(&timer_, &QTimer::timeout, this, [this] { fade(false); });
    anim_ = new QVariantAnimation(this);
    anim_->setDuration(160);
    anim_->setEasingCurve(QEasingCurve::OutCubic);
    auto* fx = new QGraphicsOpacityEffect(this);
    fx->setOpacity(0);
    setGraphicsEffect(fx);
    connect(anim_, &QVariantAnimation::valueChanged, this, [this, fx](const QVariant& v) {
        shown_ = v.toDouble();
        fx->setOpacity(shown_);
        place();
    });
    connect(anim_, &QVariantAnimation::finished, this, [this] {
        if (shown_ < .01) {
            hide();
            key_->setEnabled(false);
        }
    });
    parent->installEventFilter(this);
    hide();
}

void Toast::say(const QString& text, const QString& iconName, const QString& action, const std::function<void()>& f, const QKeySequence& key) {
    const QColor c = iconName == "error" ? t().bad : iconName == "warning" ? t().warn : iconName == "check" ? t().good : t().info;
    icon_->setPixmap(theme::pixmap(iconName, 16, c, devicePixelRatioF()));
    text_->setText(text);
    action_->setText(action);
    action_->setVisible(!action.isEmpty());
    f_ = f;
    const bool keyed = !action.isEmpty() && !key.isEmpty();
    const QString keys = key.toString(QKeySequence::NativeText);
    key_->setKey(key);
    key_->setEnabled(keyed);
    action_->setToolTip(keyed ? theme::tip(action, keys) : QString());
    text_->setMaximumWidth(qMax(120, qMin(380, parentWidget()->width() - 140)));
    const QFontMetrics fm(text_->font());
    text_->setMinimumWidth(qMin(text_->maximumWidth(), fm.horizontalAdvance(text) + 6));
    adjustSize();
    raise();
    show();
    fade(true);
    const int ms = access::toastTime(3800);
    if (ms) timer_.start(ms);
    else timer_.stop();  // until it is clicked
    // heard with its key: "Deleted. Undo: Ctrl+Z"
    access::announce(keyed ? tx("%1. %2: %3").arg(text, action, keys) : text, this, iconName == "error" || iconName == "warning");
    if (iconName == "error") access::failed();
}

void Toast::mousePressEvent(QMouseEvent*) { fade(false); }

void Toast::fade(bool in) {
    anim_->stop();
    anim_->setStartValue(shown_);
    anim_->setEndValue(in ? 1.0 : 0.0);
    // up into its place, quickly away
    anim_->setDuration(theme::motion() ? motion::ms(in ? motion::NORMAL : motion::FAST) : 1);
    anim_->setEasingCurve(in ? QEasingCurve::OutQuart : QEasingCurve::InQuad);
    anim_->start();
}

void Toast::place() {
    const QWidget* p = parentWidget();
    move((p->width() - width()) / 2, p->height() - height() - 20 + int((1 - shown_) * 22));
}

bool Toast::eventFilter(QObject* o, QEvent* e) {
    if (o == parent() && e->type() == QEvent::Resize && isVisible()) place();
    return QWidget::eventFilter(o, e);
}

void Toast::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(12.5, 8.5, -12.5, -14.5);
    p.setPen(Qt::NoPen);
    for (int i = 10; i > 0; i -= 2) {
        QColor c = t().shadow;
        c.setAlphaF(float(c.alphaF() * .14 * (1 - i / 12.0)));
        p.setBrush(c);
        p.drawRoundedRect(r.adjusted(-i, -i + 3, i, i + 3), 10 + i, 10 + i);
    }
    p.setBrush(t().raised);
    p.setPen(QPen(t().border, 1));
    p.drawRoundedRect(r, theme::R_CARD, theme::R_CARD);
}

// ---------------------------------------------------------------- key caps
namespace {
QStringList capsOf(const QString& keys) {
    QString k = keys;
    const bool plus = k.endsWith("++") || k == "+";
    QStringList l = k.split('+', Qt::SkipEmptyParts);
    if (plus) l << "+";
    return l;
}
}  // namespace

KeyCaps::KeyCaps(const QString& keys, QWidget* parent) : QWidget(parent), keys_(keys) { setFixedSize(sizeHint()); }

QSize KeyCaps::sizeHint() const { return {width(keys_), 20}; }

int KeyCaps::width(const QString& keys) {
    const QFontMetrics fm(theme::font(theme::Type::Caption));
    int w = 0;
    for (auto& k : capsOf(keys)) w += qMax(18, fm.horizontalAdvance(k) + 10) + 3;
    return qMax(0, w - 3);
}

void KeyCaps::paint(QPainter* p, const QRect& r, const QString& keys) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setFont(theme::font(theme::Type::Caption));
    const QFontMetrics fm(p->font());
    int x = r.right() - width(keys) + 1;
    for (auto& k : capsOf(keys)) {
        const int w = qMax(18, fm.horizontalAdvance(k) + 10);
        const QRectF c(x + .5, r.center().y() - 9 + .5, w - 1, 18);
        p->setPen(QPen(t().border, 1));
        p->setBrush(t().dark ? t().panel : t().window);
        p->drawRoundedRect(c, 4, 4);
        p->setPen(t().text2);
        p->drawText(c, Qt::AlignCenter, k);
        x += w + 3;
    }
    p->restore();
}

void KeyCaps::paintEvent(QPaintEvent*) {
    QPainter p(this);
    paint(&p, rect(), keys_);
}

// ---------------------------------------------------------------- small things
Card::Card(QWidget* parent) : QFrame(parent) { setObjectName("card"); }

QFrame* hline(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("hline");
    return f;
}

QWidget* panelHeader(const QString& title, const QList<QWidget*>& buttons, QLabel** label) {
    auto* w = new QWidget;
    w->setObjectName("sideHead");
    w->setFixedHeight(40);
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(14, 0, 8, 0);
    h->setSpacing(0);
    auto* l = theme::label(title, theme::Type::Strong, "panelTitle");
    h->addWidget(l, 1);
    for (auto* b : buttons) h->addWidget(b);
    if (label) *label = l;
    return w;
}

QToolButton* textButton(const QString& text, const QString& tip, bool checkable) {
    auto* b = new QToolButton;
    b->setText(text);
    b->setToolTip(tip);
    b->setProperty("kind", "text");
    b->setCheckable(checkable);
    b->setFocusPolicy(Qt::NoFocus);
    b->setFixedHeight(28);
    return b;
}

// ---------------------------------------------------------------- key field
KeyField::KeyField(const QKeySequence& keys, QWidget* parent) : QAbstractButton(parent), keys_(keys) {
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(28);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(tx("Click, then press the keys. Backspace leaves it without keys, Esc stops."));
    connect(this, &QAbstractButton::clicked, this, [this] {
        if (taking_) return stop();
        taking_ = true;
        emit listening(true);
        grabKeyboard();
        updateGeometry();
        update();
    });
}

void KeyField::setKeys(const QKeySequence& k) {
    keys_ = k;
    updateGeometry();
    update();
}

void KeyField::setDigits(bool on) {
    digits_ = on;
    updateGeometry();
    update();
}

QString KeyField::shown() const {
    if (keys_.isEmpty()) return {};
    if (!digits_) return keymap::text(keys_);
    return keymap::text(QKeySequence(QKeyCombination(keys_[0].keyboardModifiers(), Qt::Key_1))) + QStringLiteral("…9");
}

QSize KeyField::sizeHint() const {
    return QSize(taking_ || keys_.isEmpty() ? 130 : qMax(60, KeyCaps::width(shown()) + 16), 28);
}

void KeyField::stop() {
    if (!taking_) return;
    taking_ = false;
    releaseKeyboard();
    updateGeometry();
    update();
    emit listening(false);
}

void KeyField::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (taking_ || underMouse() || hasFocus()) {
        p.setPen(QPen(taking_ || hasFocus() ? t().accent : t().border, 1));
        p.setBrush(t().field);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), theme::R_CONTROL, theme::R_CONTROL);
    }
    if (taking_ || keys_.isEmpty()) {
        p.setFont(theme::font(theme::Type::Caption));
        p.setPen(taking_ ? t().accentText : t().text3);
        p.drawText(rect().adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight,
                   taking_ ? (digits_ ? tx("Press the keys with 1…") : tx("Press keys…")) : tx("None"));
        return;
    }
    KeyCaps::paint(&p, rect().adjusted(0, 0, -8, 0), shown());
}

bool KeyField::event(QEvent* e) {
    // Tab and shortcuts are keys like any other while it listens
    if (taking_ && (e->type() == QEvent::ShortcutOverride || (e->type() == QEvent::KeyPress))) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (e->type() == QEvent::KeyPress) keyPressEvent(k);
        e->accept();
        return true;
    }
    return QAbstractButton::event(e);
}

void KeyField::keyPressEvent(QKeyEvent* e) {
    if (!taking_) return QAbstractButton::keyPressEvent(e);
    int k = e->key();
    if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta || k == Qt::Key_AltGr || k == Qt::Key_unknown) return;
    const auto mods = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    // the number keys, also with Shift (which makes them !, " and the like)
    if (const quint32 vk = e->nativeVirtualKey(); vk >= '0' && vk <= '9') k = Qt::Key_0 + int(vk - '0');
    stop();
    if (k == Qt::Key_Escape && !mods) return;
    if (k == Qt::Key_Backspace && !mods) return emit picked(QKeySequence());
    if (digits_) return emit picked(QKeySequence(QKeyCombination(mods, Qt::Key_1)));
    emit picked(QKeySequence(QKeyCombination(mods, Qt::Key(k == Qt::Key_Backtab ? Qt::Key_Tab : k == Qt::Key_Enter ? Qt::Key_Return : k))));
}

void KeyField::focusOutEvent(QFocusEvent* e) {
    stop();
    QAbstractButton::focusOutEvent(e);
}
