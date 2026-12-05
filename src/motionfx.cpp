#include "motionfx.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHash>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>
#include <cmath>

#include "access.h"
#include "i18n.h"
#include "theme.h"

using theme::t;

namespace motion {
namespace {
QColor mix(const QColor& a, const QColor& b, double k) {
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * k), float(a.greenF() + (b.greenF() - a.greenF()) * k), float(a.blueF() + (b.blueF() - a.blueF()) * k), float(a.alphaF() + (b.alphaF() - a.alphaF()) * k));
}
QColor faded(QColor c, double k) {
    c.setAlphaF(float(c.alphaF() * k));
    return c;
}

class Fx : public QObject {
public:
    using QObject::QObject;

    bool eventFilter(QObject* o, QEvent* e) override {
        switch (e->type()) {
        case QEvent::Paint:
        case QEvent::Enter:
        case QEvent::Leave:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
        case QEvent::Hide:
        case QEvent::DynamicPropertyChange: break;
        case QEvent::Polish:
            if (auto* v = qobject_cast<QAbstractItemView*>(o); v && on()) v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            return false;
        case QEvent::Wheel: return on() && o->isWidgetType() && wheel(static_cast<QWidget*>(o), static_cast<QWheelEvent*>(e));
        case QEvent::Show:
            if (on() && o->isWidgetType() && static_cast<QWidget*>(o)->isWindow()) appear(static_cast<QWidget*>(o));
            return false;
        default: return false;
        }
        if (inside_ == o || !on() || !o->isWidgetType()) return false;
        auto* w = static_cast<QWidget*>(o);
        State* s = stateOf(w);
        if (!s) return false;
        switch (e->type()) {
        case QEvent::Enter:
            if (w->isEnabled()) s->hover.to(1, FASTER, Ease::Fade);
            break;
        case QEvent::Leave: s->hover.to(0, FAST, Ease::Fade); break;
        case QEvent::DynamicPropertyChange:  // the maximise button, which Windows watches
            if (static_cast<QDynamicPropertyChangeEvent*>(e)->propertyName() == "hot") s->hover.to(w->property("hot").toBool(), FASTER, Ease::Fade);
            break;
        case QEvent::MouseButtonPress:
            if (auto* m = static_cast<QMouseEvent*>(e); m->button() == Qt::LeftButton && w->isEnabled()) {
                s->at = m->position();
                s->grow.set(0);
                s->grow.to(1, SLOW, Ease::Enter);
                s->glow.to(1, FASTER, Ease::Fade);
            }
            break;
        case QEvent::MouseButtonRelease: s->glow.to(0, NORMAL, Ease::Fade); break;
        case QEvent::Hide:
            s->hover.set(0);
            s->glow.set(0);
            break;
        case QEvent::FocusIn: s->focus.to(1, FAST, Ease::Enter); break;
        case QEvent::FocusOut: s->focus.to(0, FAST, Ease::Fade); break;
        case QEvent::Paint: return paint(w, s, e);
        default: break;
        }
        return false;
    }

private:
    enum Kind { Tool, Push, Slide, Field };
    struct State {
        Kind kind;
        Value hover, glow, grow, check, focus;
        QPointF at;
        double radius = theme::R_CONTROL;
        QString name;
        bool ready = false, checkable = false;
        State(Kind k, QWidget* w) : kind(k), hover(w, [w] { w->update(); }), glow(w, [w] { w->update(); }), grow(w, [w] { w->update(); }), check(w, [w] { w->update(); }), focus(w, [w] { w->update(); }) {
            for (auto* v : {&hover, &glow, &grow, &check, &focus}) v->setParent(nullptr);  // they belong to this
        }
    };
    QHash<QObject*, State*> states_;
    QObject* inside_ = nullptr;

    State* stateOf(QWidget* w) {
        if (auto it = states_.constFind(w); it != states_.constEnd()) return *it;
        State* s = nullptr;
        if (auto* b = qobject_cast<QToolButton*>(w)) {
            const QString n = w->objectName();
            if (n != "segment" && n != "chip" && n != "stripMore" && !w->property("picture").toBool() && !(n != "tabClose" && w->parentWidget() && w->parentWidget()->inherits("QTabBar"))) {
                s = new State(Tool, w);
                s->name = n;
                s->checkable = b->isCheckable();
                if (n == "caption" || n == "captionClose") s->radius = 0;
                else if (n == "tabClose") s->radius = 5;
                else if (n == "statusButton" || n == "crumb") s->radius = 4;
                else if (w->parentWidget() && w->parentWidget()->objectName() == "rail") s->radius = 8;
            }
        } else if (auto* b = qobject_cast<QPushButton*>(w)) {
            const QString k = b->property("kind").toString();
            if (k != "link" && k != "heading") {
                s = new State(Push, w);
                s->name = b->property("accent").toBool() ? "accent" : k;
            }
        } else if (auto* sl = qobject_cast<QSlider*>(w)) {
            if (sl->orientation() == Qt::Horizontal) s = new State(Slide, w);
        } else if (qobject_cast<QLineEdit*>(w) || qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w)) {
            const bool part = w->parentWidget() && (qobject_cast<QComboBox*>(w->parentWidget()) || qobject_cast<QAbstractSpinBox*>(w->parentWidget()));
            if (!part && w->objectName() != "paletteField" && w->styleSheet().isEmpty()) s = new State(Field, w);
        } else {
            return nullptr;  // not worth remembering: there are many
        }
        states_.insert(w, s);
        connect(w, &QObject::destroyed, this, [this, w] { delete states_.take(w); });
        return s;
    }

    static void ripple(QPainter& p, const QRectF& r, State* s, const QColor& c) {
        if (s->glow.now() <= 0) return;
        const double far = std::hypot(qMax(s->at.x(), r.width() - s->at.x()), qMax(s->at.y(), r.height() - s->at.y()));
        p.setBrush(faded(c, s->glow.now()));
        p.drawEllipse(s->at, far * (.25 + .75 * s->grow.now()), far * (.25 + .75 * s->grow.now()));
    }

    bool paint(QWidget* w, State* s, QEvent* e) {
        const QRectF r(w->rect());
        switch (s->kind) {
        case Tool: {  // under the picture and the words
            auto* b = static_cast<QToolButton*>(w);
            const bool checked = b->isCheckable() && b->isChecked();
            if (!s->ready) {
                s->ready = true;
                s->check.set(checked);
            } else {
                s->check.to(checked, FAST, Ease::Fade);
            }
            const bool down = b->isDown() && s->glow.now() <= 0;  // by the keyboard, or its menu is open
            if (s->check.now() <= 0 && s->hover.now() <= 0 && s->glow.now() <= 0 && !down) return false;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            QPainterPath path;
            path.addRoundedRect(r, s->radius, s->radius);
            p.setClipPath(path);
            auto fill = [&](const QColor& c, double k) {
                if (k > 0) p.fillRect(r, faded(c, k));
            };
            fill(s->name == "panelTab" ? t().hover : t().accentSoft, s->check.now());
            fill(s->name == "captionClose" ? QColor("#c42b1c") : s->name == "tabClose" ? t().pressed : s->name == "runButton" ? t().accentSoft : t().hover, b->isEnabled() ? qMax(s->hover.now(), down ? 1.0 : 0.0) : 0);
            ripple(p, r, s, s->name == "captionClose" ? QColor(0, 0, 0, 60) : t().pressed);
            return false;
        }
        case Push: {  // over it
            if ((s->hover.now() <= 0 && s->glow.now() <= 0) || !w->isEnabled()) return false;
            inside_ = w;
            static_cast<QObject*>(w)->event(e);
            inside_ = nullptr;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            QPainterPath path;
            path.addRoundedRect(r.adjusted(1, 1, -1, -1), s->radius - 1, s->radius - 1);
            p.setClipPath(path);
            QColor over = s->name == "accent" ? QColor(255, 255, 255, 34) : s->name == "ghost" ? t().hover : QColor(t().text.red(), t().text.green(), t().text.blue(), 18);
            p.fillRect(r, faded(over, s->hover.now()));
            ripple(p, r, s, s->name == "accent" ? QColor(255, 255, 255, 60) : t().pressed);
            return true;
        }
        case Slide: {  // a ring around the handle, under it
            auto* sl = static_cast<QSlider*>(w);
            const double k = qMax(s->hover.now() * .6, s->glow.now());
            if (k <= 0 || !w->isEnabled()) return false;
            QStyleOptionSlider opt;
            opt.initFrom(sl);
            opt.orientation = Qt::Horizontal;
            opt.minimum = sl->minimum();
            opt.maximum = sl->maximum();
            opt.sliderPosition = sl->sliderPosition();
            opt.sliderValue = sl->value();
            opt.subControls = QStyle::SC_All;
            const QRectF h = sl->style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, sl);
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(faded(t().accent, .30));
            const double rad = qMin(h.width(), h.height()) / 2 + 1 + 5 * k;
            p.drawEllipse(h.center(), rad, rad);
            return false;
        }
        case Field: {  // a line grows along the bottom, and the edge lights up
            const double k = s->focus.now();
            if (!s->ready) {
                s->ready = true;
                s->focus.set(w->hasFocus());
            }
            if (k <= 0 || access::opt().strongFocus) return false;
            inside_ = w;
            static_cast<QObject*>(w)->event(e);
            inside_ = nullptr;
            QPainter p(w);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(faded(t().accent, k), 1));
            p.drawRoundedRect(r.adjusted(.5, .5, -.5, -.5), s->radius, s->radius);
            QPainterPath path;
            path.addRoundedRect(r, s->radius, s->radius);
            p.setClipPath(path);
            const double half = r.width() / 2 * k;
            p.fillRect(QRectF(r.center().x() - half, r.bottom() - 1.5, half * 2, 2), t().accent);
            return true;
        }
        }
        return false;
    }

    // ---- windows of their own
    static void appear(QWidget* w) {
        if (w->inherits("QMenu") || w->inherits("Popup") || w->inherits("Palette")) popIn(w);
        else if (w->inherits("QComboBoxPrivateContainer") || w->inherits("QTipLabel")) popIn(w, 0);
    }

    // ---- the wheel moves pages instead of making them jump
    struct Scroll {
        Value v;
        int target = 0;
        explicit Scroll(QScrollBar* b) : v(b, [this, b] { b->setValue(int(std::round(v.now()))); }, b->value()) {}
    };
    QHash<QObject*, Scroll*> scrolls_;

    bool wheel(QWidget* w, QWheelEvent* e) {
        auto* a = qobject_cast<QAbstractScrollArea*>(w->parentWidget());
        if (!a || a->viewport() != w || e->modifiers() || !e->pixelDelta().isNull()) return false;
        const int d = e->angleDelta().y();
        if (!d || d % 120 || e->angleDelta().x()) return false;  // touchpads are smooth by themselves
        if (auto* v = qobject_cast<QAbstractItemView*>(a)) {
            if (v->verticalScrollMode() != QAbstractItemView::ScrollPerPixel) return false;
        } else if (!qobject_cast<QScrollArea*>(a) && !qobject_cast<QTextBrowser*>(a)) {
            return false;
        }
        if (a->objectName() == "strip") return false;
        QScrollBar* b = a->verticalScrollBar();
        if (b->maximum() <= b->minimum()) return false;
        Scroll*& s = scrolls_[b];
        if (!s) {
            s = new Scroll(b);
            s->v.setParent(nullptr);
            connect(b, &QObject::destroyed, this, [this, b] { delete scrolls_.take(b); });
            connect(b, &QScrollBar::sliderPressed, this, [this, b] {
                if (auto* x = scrolls_.value(b)) x->v.set(b->value());
            });
        }
        if (!s->v.running()) {
            s->target = b->value();
            s->v.set(b->value());
        }
        const int step = int(60.0 * QApplication::wheelScrollLines() / 3);
        const int to = qBound(b->minimum(), s->target - d / 120 * step, b->maximum());
        if (to == s->target && b->value() == to) return false;  // at the end: what is around it may scroll
        s->target = to;
        s->v.to(to, NORMAL, Ease::Enter);
        e->accept();
        return true;
    }
};
}  // namespace

void install() {
    // the system's own would come on top
    for (auto x : {Qt::UI_AnimateMenu, Qt::UI_FadeMenu, Qt::UI_AnimateCombo, Qt::UI_AnimateTooltip, Qt::UI_FadeTooltip}) QApplication::setEffectEnabled(x, false);
    static QPointer<Fx> fx;
    if (fx) return;
    fx = new Fx(qApp);
    qApp->installEventFilter(fx);
}

// ---------------------------------------------------------------- the mark
SlideMark::SlideMark(QWidget* in, Qt::Orientation o) : QWidget(in), o_(o), t_(this, [this] { update(); }, 1) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setObjectName("slideMark");
    setGeometry(in->rect());
}

void SlideMark::moveTo(const QRect& r) {
    if (parentWidget()->size() != size()) setGeometry(parentWidget()->rect());
    raise();
    show();
    if (r == to_) return;
    if (t_.running()) from_ = now().toRect();
    else from_ = to_;
    if (!from_.isValid() && r.isValid()) {  // out of its middle
        from_ = r;
        if (o_ == Qt::Vertical) from_ = QRect(r.x(), r.center().y(), r.width(), 1);
        else from_ = QRect(r.center().x(), r.y(), 1, r.height());
    }
    to_ = r;
    t_.set(0);
    t_.to(1, NORMAL, Ease::Fade);
    update();
}

QRectF SlideMark::now() const {
    const double k = t_.now();
    QRectF a(from_), b(to_);
    if (!to_.isValid()) {
        b = a;
        if (o_ == Qt::Vertical) b = QRectF(a.x(), a.center().y(), a.width(), 0);
        else b = QRectF(a.center().x(), a.y(), 0, a.height());
    }
    // the end that leads is ahead of the other: it stretches on its way
    const double lead = eased(Ease::Enter, k), trail = eased(Ease::Move, k);
    auto between = [](double x, double y, double e) { return x + (y - x) * e; };
    if (o_ == Qt::Vertical) {
        const bool down = b.y() >= a.y();
        const double top = between(a.top(), b.top(), down ? trail : lead), bottom = between(a.bottom(), b.bottom(), down ? lead : trail);
        return QRectF(between(a.x(), b.x(), lead), top, between(a.width(), b.width(), lead), qMax(0.0, bottom - top));
    }
    const bool right = b.x() >= a.x();
    const double l = between(a.left(), b.left(), right ? trail : lead), r = between(a.right(), b.right(), right ? lead : trail);
    return QRectF(l, between(a.y(), b.y(), lead), qMax(0.0, r - l), between(a.height(), b.height(), lead));
}

void SlideMark::paintEvent(QPaintEvent*) {
    const QRectF r = now();
    if (r.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(t().accent);
    const double rad = qMin(r.width(), r.height()) / 2;
    p.drawRoundedRect(r, rad, rad);
}

// ---------------------------------------------------------------- tabs
TabPill::TabPill(QTabBar* bar) : QObject(bar), bar_(bar), t_(bar, [bar] { bar->update(); }, 1), hover_(bar, [bar] { bar->update(); }), hoverWay_(bar, [bar] { bar->update(); }, 1) {
    bar->installEventFilter(this);
    bar->setMouseTracking(true);
}

QRect TabPill::rectOf(int i) const { return bar_->tabRect(i).adjusted(2, 6, -2, -5); }

void TabPill::setPlain(bool on) {  // as the style sheet draws it: while a tab is dragged
    if (plain_ == on) return;
    plain_ = on;
    bar_->setProperty("plain", on);
    bar_->style()->unpolish(bar_);
    bar_->style()->polish(bar_);
    bar_->update();
}

void TabPill::snap() {
    tab_ = bar_->currentIndex();
    to_ = tab_ >= 0 ? QRectF(rectOf(tab_)) : QRectF();
    t_.set(1);
    hoverTab_ = -1;
    hover_.set(0);
    bar_->update();
}

bool TabPill::eventFilter(QObject* o, QEvent* e) {
    if (o != bar_) return false;
    switch (e->type()) {
    case QEvent::MouseButtonPress:
        pressed_ = static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton;
        pressAt_ = static_cast<QMouseEvent*>(e)->position().toPoint();
        break;
    case QEvent::MouseMove:
        if (pressed_ && (static_cast<QMouseEvent*>(e)->position().toPoint() - pressAt_).manhattanLength() >= QApplication::startDragDistance()) setPlain(true);
        [[fallthrough]];
    case QEvent::HoverMove: {
        if (!on()) break;
        const QPoint at = static_cast<QSinglePointEvent*>(e)->position().toPoint();
        const int i = bar_->tabAt(at);
        if (i == hoverTab_) break;
        if (i >= 0) {
            const QRectF r(rectOf(i));
            hoverFrom_ = hoverTab_ >= 0 && hover_.now() > .1 ? hoverTo_ : r;
            hoverTo_ = r;
            hoverWay_.set(0);
            hoverWay_.to(1, FAST, Ease::Enter);
        }
        hoverTab_ = i;
        hover_.to(i >= 0, i >= 0 ? FASTER : FAST, Ease::Fade);
        break;
    }
    case QEvent::Leave:
        hoverTab_ = -1;
        hover_.to(0, FAST, Ease::Fade);
        break;
    case QEvent::MouseButtonRelease:
        if (pressed_ && plain_) QTimer::singleShot(300, this, [this] {  // it glides into its place by itself
                if (pressed_) return;
                snap();
                setPlain(false);
            });
        pressed_ = false;
        break;
    case QEvent::Paint: {
        if (!on() || plain_) break;
        const int cur = bar_->currentIndex();
        if (cur < 0) break;
        const QRectF want(rectOf(cur));
        if (cur != tab_ && tab_ >= 0 && to_.isValid()) {
            from_ = t_.running() ? QRectF(from_.x() + (to_.x() - from_.x()) * eased(Ease::Move, t_.now()), to_.y(), to_.width(), to_.height()) : to_;
            to_ = want;
            tab_ = cur;
            t_.set(0);
            t_.to(1, NORMAL, Ease::Fade);
        } else if (want != to_) {  // the tabs have moved, not the choice
            tab_ = cur;
            to_ = want;
            if (!t_.running()) from_ = want;
        }
        const double k = t_.now(), lead = eased(Ease::Enter, k), trail = eased(Ease::Move, k);
        const bool right = to_.x() >= from_.x();
        const double l = from_.left() + (to_.left() - from_.left()) * (right ? trail : lead), r = from_.right() + (to_.right() - from_.right()) * (right ? lead : trail);
        const QRectF pill(l, to_.y(), r - l, to_.height());
        QPainter p(bar_);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        if (hover_.now() > 0 && hoverTab_ != cur) {
            const double h = hoverWay_.now();
            const QRectF hr(hoverFrom_.x() + (hoverTo_.x() - hoverFrom_.x()) * h, hoverTo_.y(), hoverFrom_.width() + (hoverTo_.width() - hoverFrom_.width()) * h, hoverTo_.height());
            p.setBrush(faded(t().hover, hover_.now()));
            p.drawRoundedRect(hr, 7, 7);
        }
        p.setBrush(t().dark ? mix(t().window, Qt::white, .085) : QColor(Qt::white));
        p.drawRoundedRect(pill, 7, 7);
        p.setBrush(t().accent);
        const double w = qMin(22.0, pill.width() * .4);
        p.drawRoundedRect(QRectF(pill.center().x() - w / 2, pill.bottom() - 2.5, w, 2.5), 1.25, 1.25);
        break;
    }
    default: break;
    }
    return false;
}

// ---------------------------------------------------------------- busy
BusyLine::BusyLine(QWidget* parent) : QWidget(parent), shown_(this, [this] { update(); }) {
    setFixedHeight(2);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (parent) {
        parent->installEventFilter(this);
        setGeometry(0, parent->height() - 2, parent->width(), 2);
    }
    anim_.setStartValue(0.0);
    anim_.setEndValue(1.0);
    anim_.setDuration(1300);
    anim_.setLoopCount(-1);
    connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        t_ = v.toDouble();
        update();
    });
    shown_.finished = [this] {
        if (!busy_) anim_.stop();
    };
}

bool BusyLine::eventFilter(QObject* o, QEvent* e) {
    if (o == parent() && e->type() == QEvent::Resize) setGeometry(0, parentWidget()->height() - 2, parentWidget()->width(), 2);
    return false;
}

void setBusy(QWidget* panel, bool on) {
    QWidget* head = panel->findChild<QWidget*>("sideHead");
    if (!head) return;
    auto* line = head->findChild<BusyLine*>();
    if (!line) {
        if (!on) return;
        line = new BusyLine(head);
        line->show();
    }
    line->setBusy(on);
}

void BusyLine::setBusy(bool on) {
    if (busy_ == on) return;
    busy_ = on;
    shown_.to(on, FAST, Ease::Fade);
    run();
    update();
}

void BusyLine::run() {
    if (busy_ && isVisible() && motion::on()) {
        if (anim_.state() != QAbstractAnimation::Running) anim_.start();
    } else if (!busy_ || !isVisible()) {
        if (shown_.now() <= 0 || !isVisible()) anim_.stop();
    }
}

void BusyLine::showEvent(QShowEvent*) {
    shown_.set(busy_);
    run();
}

void BusyLine::hideEvent(QHideEvent*) { anim_.stop(); }

void BusyLine::paintEvent(QPaintEvent*) {
    if (shown_.now() <= 0) return;
    QPainter p(this);
    p.setOpacity(shown_.now());
    p.fillRect(rect(), faded(t().accent, .18));
    if (!motion::on()) {  // still, but there
        p.fillRect(rect(), faded(t().accent, .7));
        return;
    }
    const double e = eased(Ease::Move, t_), w = width() * .34, x = -w + (width() + w) * e;
    QLinearGradient g(x, 0, x + w, 0);
    g.setColorAt(0, faded(t().accent, 0));
    g.setColorAt(.5, t().accent);
    g.setColorAt(1, faded(t().accent, 0));
    p.fillRect(QRectF(x, 0, w, height()), g);
}

// ---------------------------------------------------------------- dropping files
DropCover::DropCover(QWidget* over) : QWidget(over), shown_(this, [this] { update(); }) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setObjectName("dropCover");
    shown_.finished = [this] {
        if (shown_.now() <= 0) hide();
    };
    hide();
}

void DropCover::show(bool on, int files) {
    if (on) {
        setGeometry(parentWidget()->rect());
        text_ = files == 1 ? tx("Drop it to open it") : tx("Drop them to open them");
        raise();
        QWidget::show();
    }
    if (!isVisible()) return;
    shown_.to(on, on ? FAST : FASTER, Ease::Fade);
}

void DropCover::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(shown_.now());
    QColor veil = t().window;
    veil.setAlphaF(.82f);
    p.fillRect(rect(), veil);
    const double in = 22 - 8 * eased(Ease::Enter, shown_.now());
    const QRectF r = QRectF(rect()).adjusted(in, in, -in, -in);
    p.setPen(QPen(t().accent, 2, Qt::DashLine, Qt::RoundCap));
    p.setBrush(t().accentSoft);
    p.drawRoundedRect(r, 14, 14);
    theme::paintIcon(&p, QRectF(r.center().x() - 16, r.center().y() - 38, 32, 32), "open", t().accentText);
    p.setPen(t().text);
    p.setFont(theme::font(theme::Type::Subtitle));
    p.drawText(QRectF(r.x(), r.center().y() + 6, r.width(), 30), Qt::AlignCenter, text_);
}
}  // namespace motion
