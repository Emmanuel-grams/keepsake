// How things move: the durations and curves of Windows 11, and the few kinds of transition the app is made of.
//
// What they have in common: they say where something comes from or goes to, nothing waits for them (a key, a click or the
// wheel ends them at once, and what is underneath is already the new state), and they can be made quicker or turned off.
#pragma once
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

class QStackedWidget;

namespace motion {
// milliseconds
inline constexpr int FASTER = 83;   // fades, states of controls
inline constexpr int FAST = 167;    // small things, and everything that leaves
inline constexpr int NORMAL = 250;  // panels, things that move from place to place
inline constexpr int SLOW = 333;    // the largest

enum class Ease {
    Enter,  // 0,0,0,1: comes in quickly and settles
    Move,   // .55,.55,0,1: from one place to another
    Exit,   // 1,0,1,1: gets out of the way
    Fade    // even
};
double eased(Ease e, double t);

bool on();            // Windows and the person want it
int ms(int usual);    // at the chosen speed
void refresh();       // after one of them changed their mind
void force(int state);  // for tests: 1 on, 0 off, -1 whatever is set
int running();        // how many transitions there are right now

// What moves gets a tick for each frame of the screen. When the app was held up, it goes on from where it was instead of
// making up for it with a jump.
class Moving {
public:
    virtual ~Moving();
    bool running() const { return on_; }

protected:
    void begin(int ms);
    void halt();
    virtual void step(double t) = 0;  // even, 0 to 1
    virtual void done() = 0;

private:
    friend class Driver;
    bool on_ = false;
    double spent_ = 0, whole_ = 1;
};

// A number that gets somewhere. Sent elsewhere on its way, it goes on from where it is.
class Value : public QObject, public Moving {
    Q_OBJECT
public:
    Value(QWidget* of, std::function<void()> changed, double start = 0);
    void to(double end, int ms = FAST, Ease e = Ease::Enter);
    void set(double v);
    void stop() {
        halt();
        end_ = now_;
    }
    double now() const { return now_; }
    double end() const { return end_; }
    std::function<void()> finished;

private:
    void step(double t) override;
    void done() override;
    QPointer<QWidget> of_;
    std::function<void()> changed_;
    Ease ease_ = Ease::Enter;
    double start_, end_, now_;
};

// Pictures in front of a part of the window, from what was there to what is there.
class Stage : public QWidget, public Moving {
    Q_OBJECT
public:
    using Draw = std::function<void(QPainter& p, const QPixmap& from, const QPixmap& to, double t)>;  // t is even, 0 to 1
    Stage(QWidget* over, const QPixmap& from);
    void play(const Draw& draw, int ms);
    void finish();
    QWidget* over() const { return over_; }
    static Stage* on(QWidget* over);  // the one in front of it
    static void finishAll();

protected:
    void paintEvent(QPaintEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void step(double t) override {
        t_ = t;
        update();
    }
    void done() override { finish(); }
    QPointer<QWidget> over_;
    QPixmap from_, to_;
    Draw draw_;
    qint64 born_;
    double t_ = 0;
};

enum class Way {
    Fade,
    Up,     // a page comes up a little
    Left,   // the next one comes from the right
    Right,  // the one before
    In      // closer
};

// Make one before something changes, play it afterwards.
class Change {
public:
    explicit Change(QWidget* over, bool wanted = true);
    ~Change();
    void play(Way w, int ms = FAST);
    // a panel of `over` comes in from an edge or leaves over it; `panel` is where it is while it's there
    enum Beside { Covered, Moves, Fades };  // what is next to it
    void panel(Qt::Edge edge, const std::function<QRect()>& panel, bool in, Beside beside = Covered);
    // something in a row appears at x, or goes, and what is to the right of it moves along
    void row(int x, int width, bool in, int until);
    // what was there goes, and the parts of a page come up one after the other
    void cascade(const QList<QWidget*>& parts);
    void play(const Stage::Draw& draw, int ms);
    bool wanted() const { return !from_.isNull(); }

private:
    QPointer<QWidget> over_;
    QPixmap from_;
};

void switchTo(QStackedWidget* stack, QWidget* page, Way w);
// parts of a page come up one after the other
void cascade(QWidget* page, const QList<QWidget*>& parts);
// a menu or a pop-up: it fades in, and drops into its place
void popIn(QWidget* popup, int drop = 6);
// everything that is open, from one look to the other
void restyle(const std::function<void()>& change);
}  // namespace motion
