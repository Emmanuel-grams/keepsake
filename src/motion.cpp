#include "motion.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QPaintEvent>
#include <QScreen>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>

#include "access.h"
#include "theme.h"

namespace motion {
namespace {
int forced = -1, known = -1;
QList<Stage*> stages;
QList<Change*> open;
QList<Value*> moving;

double bezier(double x1, double y1, double x2, double y2, double x) {
    auto at = [](double a, double b, double t) {
        const double u = 1 - t;
        return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
    };
    double lo = 0, hi = 1;
    for (int i = 0; i < 24; ++i) {
        const double mid = (lo + hi) / 2;
        (at(x1, x2, mid) < x ? lo : hi) = mid;
    }
    return at(y1, y2, (lo + hi) / 2);
}

qint64 clockNow() {
    static QElapsedTimer t = [] {
        QElapsedTimer x;
        x.start();
        return x;
    }();
    return t.elapsed();
}
}  // namespace

// ---------------------------------------------------------------- the frames
class Driver : public QObject {
public:
    static Driver& get() {
        static QPointer<Driver> d;
        if (!d) d = new Driver(qApp);
        return *d;
    }
    void add(Moving* m) {
        if (!list_.contains(m)) list_ << m;
        if (timer_.isActive()) return;
        double hz = 60;
        if (auto* w = QApplication::activeWindow()) hz = w->screen()->refreshRate();
        timer_.start(int(std::lround(1000 / qBound(50.0, hz, 120.0))));
        clock_.start();
    }
    void drop(Moving* m) {
        list_.removeAll(m);
        if (list_.isEmpty()) timer_.stop();
    }

private:
    explicit Driver(QObject* p) : QObject(p) {
        timer_.setTimerType(Qt::PreciseTimer);
        connect(&timer_, &QTimer::timeout, this, [this] {
            const double passed = qMin(34.0, clock_.nsecsElapsed() / 1e6);
            clock_.start();
            const auto now = list_;
            for (auto* m : now) {
                if (!list_.contains(m) || !m->on_) continue;
                m->spent_ += passed;
                if (m->spent_ >= m->whole_) {
                    m->on_ = false;
                    drop(m);
                    m->done();
                } else {
                    m->step(m->spent_ / m->whole_);
                }
            }
        });
    }
    QTimer timer_;
    QElapsedTimer clock_;
    QList<Moving*> list_;
};

Moving::~Moving() {
    if (on_ && qApp) Driver::get().drop(this);
}

void Moving::begin(int ms) {
    spent_ = 0;
    whole_ = qMax(1, ms);
    on_ = true;
    Driver::get().add(this);
}

void Moving::halt() {
    if (!on_) return;
    on_ = false;
    if (qApp) Driver::get().drop(this);
}

double eased(Ease e, double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    switch (e) {
    case Ease::Enter: return bezier(0, 0, 0, 1, t);
    case Ease::Move: return bezier(.55, .55, 0, 1, t);
    case Ease::Exit: return bezier(1, 0, 1, 1, t);
    case Ease::Fade: break;
    }
    return t;
}

bool on() {
    if (forced >= 0) return forced;
    if (known < 0) known = access::motion();
    return known;
}

int ms(int usual) { return on() ? qMax(1, usual * qBound(25, access::opt().pace, 300) / 100) : 1; }

void refresh() {
    const bool was = on();
    known = -1;
    if (on() == was) return;
    if (!on()) Stage::finishAll();
    theme::refresh();  // buttons show themselves what they are, or don't
}

void force(int state) {
    const bool was = on();
    forced = state;
    if (on() != was) theme::refresh();
}

int running() {
    int n = int(stages.size());
    for (auto* v : std::as_const(moving)) n += v->running();
    return n;
}

// ---------------------------------------------------------------- a number
Value::Value(QWidget* of, std::function<void()> changed, double start) : QObject(of), of_(of), changed_(std::move(changed)), start_(start), end_(start), now_(start) {
    moving << this;
    connect(this, &QObject::destroyed, [this] { moving.removeAll(this); });
}

void Value::step(double t) {
    now_ = start_ + (end_ - start_) * eased(ease_, t);
    if (changed_) changed_();
}

void Value::done() {
    now_ = end_;
    if (changed_) changed_();
    if (finished) finished();
}

void Value::to(double end, int duration, Ease e) {
    if (end == end_ && (running() || now_ == end)) return;
    if (!on() || (of_ && !of_->isVisible())) {
        set(end);
        if (finished) finished();
        return;
    }
    start_ = now_;
    end_ = end;
    ease_ = e;
    begin(ms(duration));
}

void Value::set(double v) {
    halt();
    if (now_ == v && end_ == v) return;
    now_ = end_ = v;
    if (changed_) changed_();
}

// ---------------------------------------------------------------- before and after
static QWidget* homeFor(QWidget* over) {
    if (over->isWindow()) return over;
    QWidget* p = over->parentWidget();
    while (p && !p->isWindow() && (qobject_cast<QSplitter*>(p) || qobject_cast<QStackedWidget*>(p))) p = p->parentWidget();  // a splitter would make it one of its parts
    return p;
}

Stage::Stage(QWidget* over, const QPixmap& from) : QWidget(homeFor(over)), over_(over), from_(from), born_(clockNow()) {
    setObjectName("stage");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    setGeometry(over->isWindow() ? over->rect() : QRect(over->mapTo(parentWidget(), QPoint()), over->size()));
    stages << this;
    connect(this, &QObject::destroyed, [this] { stages.removeAll(this); });
    connect(over, &QObject::destroyed, this, &Stage::finish);
    over->installEventFilter(this);
    qApp->installEventFilter(this);
    raise();
    show();
}

Stage* Stage::on(QWidget* over) {
    for (auto* s : std::as_const(stages))
        if (s->over_ == over) return s;
    return nullptr;
}

void Stage::finishAll() {
    const auto all = stages;
    for (auto* s : all) s->finish();
}

void Stage::play(const Draw& draw, int duration) {
    draw_ = draw;
    // what is underneath settles first: layouts, what scrolls into view, colours
    QTimer::singleShot(0, this, [this, duration] {
        if (!over_ || !over_->isVisible()) return finish();
        const bool self = over_ == parentWidget();
        if (self) hide();
        to_ = over_->grab();
        if (self) {
            show();
            raise();
        }
        begin(ms(duration));
        update();
    });
}

void Stage::finish() {
    if (!stages.contains(this)) return;
    stages.removeAll(this);
    qApp->removeEventFilter(this);
    halt();
    hide();
    deleteLater();
}

bool Stage::eventFilter(QObject* o, QEvent* e) {
    switch (e->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
    case QEvent::InputMethod:
        // not the one that started it
        if (clockNow() - born_ > 40) finish();
        break;
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::Hide:
        if (o == over_) finish();
        break;
    default: break;
    }
    return false;
}

void Stage::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (to_.isNull() || !draw_) {
        p.drawPixmap(0, 0, from_);
        return;
    }
    draw_(p, from_, to_, t_);
}

Change::Change(QWidget* over, bool wanted) : over_(over) {
    if (!wanted || !on() || !over || !over->isVisible() || over->window()->isMinimized() || over->width() < 40 || over->height() < 16) return;
    for (auto* c : std::as_const(open))  // it is part of something that is about to change as a whole
        if (c->wanted() && c->over_ && (c->over_ == over || c->over_->isAncestorOf(over))) return;
    if (Stage* s = Stage::on(over)) {  // from where that one has got to
        from_ = s->grab();
        s->finish();
    } else {
        from_ = over->grab();
    }
    open << this;
}

Change::~Change() { open.removeAll(this); }

void Change::play(const Stage::Draw& draw, int duration) {
    open.removeAll(this);
    if (from_.isNull() || !over_ || !over_->isVisible()) return;
    // smaller ones within it would show up in its picture
    const auto all = stages;
    for (auto* s : all)
        if (s->over() && over_->isAncestorOf(s->over())) s->finish();
    (new Stage(over_, from_))->play(draw, duration);
}

void Change::play(Way w, int duration) {
    if (w == Way::Fade) {  // the same things in another light
        play(
            [](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
                p.drawPixmap(0, 0, from);
                p.setOpacity(t);
                p.drawPixmap(0, 0, to);
            },
            duration);
        return;
    }
    // other things: the old ones are gone before the new ones can be seen, so they are never seen through each other
    play(
        [w](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
            const double out = qBound(0.0, 1 - t / .28, 1.0), in = qBound(0.0, (t - .16) / .5, 1.0), e = eased(Ease::Enter, qBound(0.0, (t - .1) / .9, 1.0));
            const QSizeF s = to.deviceIndependentSize();
            p.fillRect(QRectF(QPointF(0, 0), s), theme::t().editor);
            if (out > 0) {
                p.setOpacity(out);
                p.drawPixmap(0, 0, from);
            }
            if (in <= 0) return;
            p.setOpacity(in);
            switch (w) {
            case Way::Fade: break;
            case Way::Up: p.translate(0, std::round(20 * (1 - e))); break;
            case Way::Left: p.translate(std::round(24 * (1 - e)), 0); break;
            case Way::Right: p.translate(std::round(-24 * (1 - e)), 0); break;
            case Way::In:
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.translate(s.width() / 2, s.height() / 2);
                p.scale(.97 + .03 * e, .97 + .03 * e);
                p.translate(-s.width() / 2, -s.height() / 2);
                break;
            }
            p.drawPixmap(0, 0, to);
        },
        duration);
}

// Between what is tied to the left and what is tied to the right there is a gap for a moment. It is filled with what is
// there anyway: the quietest column of the neighbourhood, made wide.
static int quietColumn(const QImage& img, int right, int far) {
    int best = qBound(0, right - 1, img.width() - 1), fewest = INT_MAX;
    for (int x = right - 1; x > qMax(0, right - far); x -= 3) {
        int changes = 0;
        for (int y = 2; y < img.height(); y += 2) changes += img.pixel(x, y) != img.pixel(x, y - 2);
        if (changes < fewest) {
            fewest = changes;
            best = x;
        }
    }
    return best;
}

void Change::panel(Qt::Edge edge, const std::function<QRect()>& where, bool in, Beside beside) {
    const bool across = edge == Qt::LeftEdge || edge == Qt::RightEdge;
    const int way = edge == Qt::LeftEdge || edge == Qt::TopEdge ? -1 : 1;
    auto known = std::make_shared<QRect>(in ? QRect() : where());
    auto column = std::make_shared<int>(-1);
    play(
        [=](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
            if (!known->isValid()) *known = where();
            const QRect r = *known;
            const int size = across ? r.width() : r.height();
            const double e = eased(in ? Ease::Enter : Ease::Move, t);
            const double gone = in ? 1 - e : e;  // how much of it is out of sight
            const int d = int(std::round(way * size * gone));
            const QPointF off(across ? d : 0, across ? 0 : d);
            const QPixmap &still = in ? from : to, &moves = in ? to : from;
            const double k = moves.devicePixelRatio(), all = moves.deviceIndependentSize().width(), high = moves.deviceIndependentSize().height();
            auto part = [&](const QPixmap& pm, const QRectF& to, const QRectF& of) { p.drawPixmap(to, pm, QRectF(of.x() * k, of.y() * k, of.width() * k, of.height() * k)); };
            if (beside == Moves && edge == Qt::LeftEdge && all - r.right() > 420) {
                const double seam = all - 200;  // what is right of it belongs to the other edge, and stays
                if (*column < 0) *column = quietColumn(moves.toImage(), int(seam * k), int(90 * k));
                const double end = seam + d;
                p.drawPixmap(0, 0, in ? to : from);
                p.setClipRect(QRectF(r.left(), 0, seam - r.left(), high));
                part(moves, QRectF(r.left() + d, 0, seam - r.left(), high), QRectF(r.left(), 0, seam - r.left(), high));
                part(moves, QRectF(end, 0, seam - end, high), QRectF(*column / k, 0, 1 / k, high));
                return;
            }
            if (beside == Fades) {
                const double out = qBound(0.0, 1 - t / .3, 1.0), comes = qBound(0.0, (t - .18) / .5, 1.0);
                const QRectF next = edge == Qt::LeftEdge ? QRectF(r.left(), 0, all - r.left(), high) : QRectF(0, 0, r.right() + 1, high);
                p.drawPixmap(0, 0, to);
                p.setClipRect(next);
                p.fillRect(next, theme::t().editor);
                p.setOpacity(out);
                p.drawPixmap(0, 0, from);
                p.setOpacity(comes);
                p.drawPixmap(0, 0, to);
                p.setOpacity(1);
                p.fillRect(QRectF(r).translated(off).adjusted(across && way < 0 ? -size : 0, 0, 0, 0) & QRectF(r), theme::t().panel);
            } else {
                p.drawPixmap(0, 0, still);
            }
            p.setClipRect(r);
            part(moves, QRectF(r).translated(off), QRectF(r));
        },
        in ? NORMAL : FAST);
}

void Change::row(int x, int width, bool in, int until) {
    play(
        [=](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
            const double e = eased(in ? Ease::Enter : Ease::Move, t);
            const double k = to.devicePixelRatio(), h = to.deviceIndependentSize().height();
            p.drawPixmap(0, 0, to);
            const int w = int(std::round(width * (in ? e : 1 - e)));  // the room it takes just now
            const QRectF strip(x, 0, until - x, h);
            p.fillRect(strip, theme::t().window);
            p.setClipRect(strip);
            const QPixmap& there = in ? to : from;  // where it can be seen
            p.save();
            p.setClipRect(QRectF(x, 0, w, h), Qt::IntersectClip);
            p.setOpacity(in ? qMin(1.0, t * 1.4) : 1 - t);
            p.drawPixmap(QPointF(x, 0), there, QRectF(x * k, 0, width * k, h * k));
            p.restore();
            const int right = in ? x + width : x;  // what follows it, in the picture of now
            p.drawPixmap(QPointF(x + w, 0), to, QRectF(right * k, 0, (until - right) * k, h * k));
        },
        in ? NORMAL : FAST);
}

void switchTo(QStackedWidget* stack, QWidget* page, Way w) {
    if (!page || stack->currentWidget() == page) return;
    Change c(stack);
    stack->setCurrentWidget(page);
    c.play(w);
}

static Stage::Draw cascading(QWidget* over, const QList<QWidget*>& parts, int all, int each, bool old) {
    QList<QPointer<QWidget>> list;
    for (auto* w : parts) list << w;
    auto rects = std::make_shared<QList<QRect>>();
    const QPointer<QWidget> whole(over);
    return [=](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
        if (rects->isEmpty() && whole)
            for (auto& w : list)
                if (w && w->isVisible()) *rects << QRect(w->mapTo(whole.data(), QPoint()), w->size());
        p.fillRect(QRectF(QPointF(0, 0), to.deviceIndependentSize()), theme::t().window);
        const double ms = t * all;
        if (old && ms < FASTER) {
            p.setOpacity(1 - ms / FASTER);
            p.drawPixmap(0, 0, from);
        }
        const double k = to.devicePixelRatio();
        for (int i = 0; i < rects->size(); ++i) {
            const double mine = qBound(0.0, (ms - (old ? 50 : 0) - qMin(i, 9) * each) / SLOW, 1.0);
            if (mine <= 0) continue;
            const QRect r = (*rects)[i];
            p.setOpacity(qMin(1.0, mine * 1.8));
            p.drawPixmap(QPointF(r.x(), r.y() + std::round(18 * (1 - eased(Ease::Enter, mine)))), to, QRectF(r.x() * k, r.y() * k, r.width() * k, r.height() * k));
        }
    };
}

void cascade(QWidget* page, const QList<QWidget*>& parts) {
    if (!on() || !page->isVisible() || page->window()->isMinimized()) return;
    QPixmap blank(page->size() * page->devicePixelRatioF());
    blank.setDevicePixelRatio(page->devicePixelRatioF());
    blank.fill(theme::t().window);
    if (Stage* s = Stage::on(page)) s->finish();
    const int each = 34, all = SLOW + each * int(qMin<qsizetype>(parts.size(), 9));
    (new Stage(page, blank))->play(cascading(page, parts, all, each, false), all);
}

void Change::cascade(const QList<QWidget*>& parts) {
    const int each = 34, all = 50 + SLOW + each * int(qMin<qsizetype>(parts.size(), 9));
    play(cascading(over_, parts, all, each, true), all);
}

// ---------------------------------------------------------------- windows of their own
namespace {
class PopIn : public QObject {
public:
    PopIn(QWidget* w, int drop) : QObject(w), w_(w), drop_(drop) {
        setObjectName("popIn");
        w->installEventFilter(this);
        anim_.setStartValue(0.0);
        anim_.setEndValue(1.0);
        connect(&anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { place(v.toDouble()); });
    }
    void start() {
        at_ = w_->pos();
        anim_.stop();
        place(0);
        anim_.setDuration(ms(FAST));
        anim_.start();
    }
    bool running() const { return anim_.state() == QAbstractAnimation::Running; }

protected:
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Hide && running()) {
            anim_.stop();
            w_->setWindowOpacity(1);
        }
        return false;
    }

private:
    void place(double t) {
        w_->setWindowOpacity(qMin(1.0, t * 2));  // there at half time
        if (drop_) w_->move(at_.x(), at_.y() - int(std::round(drop_ * (1 - eased(Ease::Enter, t)))));
    }
    QWidget* w_;
    int drop_;
    QPoint at_;
    QVariantAnimation anim_;
};
}  // namespace

void popIn(QWidget* w, int drop) {
    if (!on()) return;
    auto* p = static_cast<PopIn*>(w->findChild<QObject*>("popIn", Qt::FindDirectChildrenOnly));
    if (!p) p = new PopIn(w, drop);
    p->start();
}

void restyle(const std::function<void()>& change) {
    QList<QPair<QPointer<QWidget>, QPixmap>> before;
    if (on())
        for (auto* w : QApplication::topLevelWidgets())
            if (w->isVisible() && !w->isMinimized() && (w->inherits("QMainWindow") || w->inherits("QDialog"))) {
                if (Stage* s = Stage::on(w)) s->finish();
                before.append({w, w->grab()});
            }
    if (!before.isEmpty()) Stage::finishAll();
    change();
    for (auto& [w, pm] : before)
        if (w && w->isVisible())
            (new Stage(w, pm))->play(
                [](QPainter& p, const QPixmap& from, const QPixmap& to, double t) {
                    p.drawPixmap(0, 0, from);
                    p.setOpacity(t);
                    p.drawPixmap(0, 0, to);
                },
                SLOW);
}
}  // namespace motion
