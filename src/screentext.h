// Copy text from the screen, the way the Snipping Tool takes part of it: every screen stands still, dimmed, and the
// text in what you drag over, or in the window you click, is read by Windows (winrt.h) and copied, also where it
// can't be selected (pictures, videos pausing, error messages, buttons). Only the text is kept: the picture of the
// screen never leaves memory, and is wiped there once it's read.
// The same still screen, not dimmed, with a magnifier by the pointer, picks a colour: the pixel under the crosshair.
#pragma once
#include <QImage>
#include <QObject>
#include <QRect>
#include <QTimer>
#include <QWidget>
#include <functional>

class QVariantAnimation;

namespace screentext {
struct Window {    // a window that was on the screen when it stood still; Windows' own pixels
    quintptr id = 0;
    QRect native;
};
class Overlay;
}  // namespace screentext

class ScreenPicker : public QObject {
    Q_OBJECT
public:
    // part: what was picked, in the screen's own pixels; where: the same on the screen (Qt's coordinates); window: the
    // one under its middle, for the app's name
    using Picked = std::function<void(QImage part, const QRect& where, quintptr window)>;

    // Text: a part or a window, dimmed around it. Color: one pixel; part is that pixel alone, where its place
    enum class Mode { Text, Color };

    explicit ScreenPicker(QObject* parent = nullptr);
    ~ScreenPicker() override;
    // the screens stand still now: the overlays come up over them. canceled: Esc, a right click, or another window
    bool start(Picked picked, std::function<void()> canceled, Mode mode = Mode::Text);
    bool active() const { return !overlays_.isEmpty(); }
    void cancel();

    // for the pictures of every screen (--shots): how it looks over this picture, with this part chosen; with a note,
    // how the note looks after
    static QWidget* preview(const QImage& screen, const QRect& chosen, const QString& note, QWidget* parent);
    // the same for picking a colour, with the magnifier over this pixel of the picture
    static QWidget* previewColor(const QImage& screen, const QPoint& pixel, QWidget* parent);

private:
    friend class screentext::Overlay;
    void finish(screentext::Overlay* from, const QRect& chosen);
    void finishColor(screentext::Overlay* from, const QPoint& pixel);
    void closeAll();
    void activeChanged();
    QList<screentext::Overlay*> overlays_;
    QList<screentext::Window> windows_;
    Picked picked_;
    std::function<void()> canceled_;
};

// A short note on the screen, next to what was read, for when Keepsake's window isn't there to say it. It doesn't
// take the keyboard from the app you're in, and goes away by itself.
class ScreenNote : public QWidget {
    Q_OBJECT
public:
    explicit ScreenNote(QWidget* parent = nullptr);
    // around: what it is about, in Qt's screen coordinates; ms 0: it stays until the next one
    void say(const QString& text, const QString& icon, const QColor& iconColor, const QRect& around, int ms = 3000);
    void dismiss();
    static QSize sizeFor(const QString& text);
    // the start of a line, short enough for a note: cut after a word, one "…" and no stray full stop before it
    static QString shorten(QString line, int most = 40);
    static void paint(QPainter* p, const QRect& r, const QString& text, const QString& icon, const QColor& iconColor);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override { dismiss(); }

private:
    QString text_, icon_;
    QColor iconColor_;
    QTimer timer_;
    QVariantAnimation* fade_;
};
