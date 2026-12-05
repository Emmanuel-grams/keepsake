// Shared controls, so every part of the app looks and behaves the same.
#pragma once
#include <QAbstractButton>
#include <QKeySequence>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QTimer>
#include <QWidget>

#include "motion.h"

class QHBoxLayout;
class QPushButton;
class QToolButton;
class QVariantAnimation;

class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
public:
    explicit ToggleSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return {38, 22}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override { hover_.to(1, motion::FASTER, motion::Ease::Fade); }
    void leaveEvent(QEvent*) override { hover_.to(0, motion::FAST, motion::Ease::Fade); }

private:
    QVariantAnimation* anim_;
    double pos_ = 0;
    motion::Value hover_, press_;
};

// One of a few choices, side by side.
class Segmented : public QWidget {
    Q_OBJECT
public:
    explicit Segmented(QWidget* parent = nullptr);
    void addOption(const QString& text, const QString& id, const QString& tip = {});
    void setCurrent(const QString& id);
    QString current() const { return cur_; }
    QStringList texts() const;
signals:
    void picked(const QString& id);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QHBoxLayout* row_;
    QList<QToolButton*> buttons_;
    QString cur_;
    QRectF from_, to_;
    motion::Value way_;
};

// A bar or panel that floats above the canvas: rounded, with a soft shadow. Content goes into body().
class FloatingPanel : public QWidget {
    Q_OBJECT
public:
    explicit FloatingPanel(QWidget* parent = nullptr);
    QWidget* body() const { return body_; }
    int neededHeight();  // as things are now: what was just shown or hidden counts already
    static constexpr int SHADOW = 14;  // room around the body
    // where a window of this size, a panel with its shadow, goes for a text cursor: under it, its left edge at the
    // cursor; where there's no room, above it; always on its screen. No cursor (empty): at the mouse pointer
    static QPoint placeAt(const QRect& caret, const QSize& window);

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;

private:
    QWidget* body_;
    bool through_ = false;
};

class SearchField : public QLineEdit {
    Q_OBJECT
public:
    explicit SearchField(const QString& placeholder, QWidget* parent = nullptr);
};

// What an empty area says instead of nothing.
class EmptyState : public QWidget {
    Q_OBJECT
public:
    EmptyState(const QString& icon, const QString& title, const QString& text, const QString& button = {}, QWidget* parent = nullptr);
    void setText(const QString& title, const QString& text);
signals:
    void clicked();

private:
    QLabel *title_, *text_;
};

// A short message at the bottom of the window that goes away by itself.
class Toast : public QWidget {
    Q_OBJECT
public:
    explicit Toast(QWidget* parent);
    // key: does the action too, from anywhere in the window while the toast is there (its button can't take focus)
    void say(const QString& text, const QString& icon = "info", const QString& action = {}, const std::function<void()>& f = {},
             const QKeySequence& key = {});

protected:
    void paintEvent(QPaintEvent*) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void enterEvent(QEnterEvent*) override { timer_.stop(); }
    void leaveEvent(QEvent*) override {
        if (timer_.interval() > 0) timer_.start();
    }
    void mousePressEvent(QMouseEvent*) override;

private:
    void place();
    void fade(bool in);
    QLabel *icon_, *text_;
    QPushButton* action_;
    class QShortcut* key_;
    std::function<void()> f_;
    QTimer timer_;
    QVariantAnimation* anim_;
    double shown_ = 0;
};

// "Ctrl" "P": little key caps.
class KeyCaps : public QWidget {
    Q_OBJECT
public:
    explicit KeyCaps(const QString& keys, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    static int width(const QString& keys);
    static void paint(QPainter* p, const QRect& r, const QString& keys);  // right-aligned

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString keys_;
};

// Shows a key combination; click it and press another. Backspace: none; Esc: as it was.
class KeyField : public QAbstractButton {
    Q_OBJECT
public:
    explicit KeyField(const QKeySequence& keys, QWidget* parent = nullptr);
    void setKeys(const QKeySequence& k);
    QKeySequence keys() const { return keys_; }
    // only the keys held with a number count, shown as "Ctrl" "1…9" (and picked as them with 1)
    void setDigits(bool on);
    QSize sizeHint() const override;
signals:
    void picked(const QKeySequence& keys);
    void listening(bool on);  // waiting for keys: Keepsake's own shortcuts mustn't take them meanwhile

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;
    bool event(QEvent* e) override;

private:
    void stop();
    QString shown() const;
    QKeySequence keys_;
    bool taking_ = false, digits_ = false;
};

class Card : public QFrame {
    Q_OBJECT
public:
    explicit Card(QWidget* parent = nullptr);
};

QFrame* hline(QWidget* parent = nullptr);
// The header every side panel has: a small title and its buttons.
QWidget* panelHeader(const QString& title, const QList<QWidget*>& buttons, QLabel** label = nullptr);
QToolButton* textButton(const QString& text, const QString& tip = {}, bool checkable = false);
