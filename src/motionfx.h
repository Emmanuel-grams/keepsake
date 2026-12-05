// Small movements: what buttons, sliders and fields do when they are pointed at, pressed or chosen.
#pragma once
#include <QPixmap>
#include <QPointer>
#include <QTabBar>
#include <QWidget>
#include <functional>

#include "motion.h"

class QToolButton;

namespace motion {
void install();  // for every button, slider and field of the app

// Marks what is chosen in a row or column, and slides when that changes.
class SlideMark : public QWidget {
    Q_OBJECT
public:
    SlideMark(QWidget* in, Qt::Orientation o);
    void moveTo(const QRect& r);  // none: it shrinks away
    QRect target() const { return to_; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QRectF now() const;
    Qt::Orientation o_;
    QRect from_, to_;
    Value t_;
};

// The chosen tab's background: it slides from tab to tab.
class TabPill : public QObject {
    Q_OBJECT
public:
    explicit TabPill(QTabBar* bar);
    void snap();  // without a way

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QRect rectOf(int i) const;
    void setPlain(bool on);
    QTabBar* bar_;
    QRectF from_, to_;
    int tab_ = -1, hoverTab_ = -1;
    QRectF hoverFrom_, hoverTo_;
    Value t_, hover_, hoverWay_;
    bool pressed_ = false, plain_ = false;
    QPoint pressAt_;
};

// Something is being done, nobody knows how long: a light runs along a thin line.
class BusyLine : public QWidget {
    Q_OBJECT
public:
    explicit BusyLine(QWidget* parent = nullptr);
    void setBusy(bool on);
    bool busy() const { return busy_; }
    QSize sizeHint() const override { return {80, 2}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void run();
    bool busy_ = false;
    QVariantAnimation anim_;
    double t_ = 0;
    Value shown_;
};

void setBusy(QWidget* panel, bool on);  // in the panel's header

// "Drop it here", while files are dragged over the window.
class DropCover : public QWidget {
    Q_OBJECT
public:
    explicit DropCover(QWidget* over);
    void show(bool on, int files = 0);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    Value shown_;
    QString text_;
};
}  // namespace motion
