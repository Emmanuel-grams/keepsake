#include "screentext.h"

#include <QAccessible>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QScreen>
#include <QVariantAnimation>
#include <QWindow>
#include <QtGui/qscreen_platform.h>

#include "i18n.h"
#include "motion.h"
#include "theme.h"
#include "widgets.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

using theme::t;

namespace {
constexpr int HINT_H = 40, NOTE_H = 40, SHADOW = 12;

// the screen's pixels as they are now, menus and tooltips included (they're windows of their own)
QImage grab(const QRect& r) {
    QImage img;
    if (r.isEmpty()) return img;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = r.width();
    bi.bmiHeader.biHeight = -r.height();  // top row first
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    if (HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        const HGDIOBJ old = SelectObject(mem, dib);
        if (bits && BitBlt(mem, 0, 0, r.width(), r.height(), screen, r.left(), r.top(), SRCCOPY | CAPTUREBLT)) {
            GdiFlush();
            img = QImage(static_cast<const uchar*>(bits), r.width(), r.height(), r.width() * 4, QImage::Format_RGB32).copy();
        }
        SelectObject(mem, old);
        if (bits) SecureZeroMemory(bits, size_t(r.width()) * size_t(r.height()) * 4);
        DeleteObject(dib);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return img;
}

// the windows on the screen, top first: what a click picks
BOOL CALLBACK addWindow(HWND h, LPARAM list) {
    if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;  // Keepsake's own
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;  // on another desktop
    DWORD affinity = 0;
    if (GetWindowDisplayAffinity(h, &affinity) && affinity != 0) return TRUE;  // it keeps itself out of screen pictures
    const LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_LAYERED) && (ex & WS_EX_TRANSPARENT)) return TRUE;  // see-through layers over everything
    wchar_t cls[32] = {};
    GetClassNameW(h, cls, 32);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return TRUE;  // the desktop: Enter takes the whole screen
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
    if (r.right - r.left < 8 || r.bottom - r.top < 8) return TRUE;
    reinterpret_cast<QList<screentext::Window>*>(list)->append({quintptr(h), QRect(r.left, r.top, r.right - r.left, r.bottom - r.top)});
    return TRUE;
}

QString hintText() { return tx("Drag over the text to copy, or click a window"); }
QString colorHintText() { return tx("Click to copy a colour"); }
constexpr int LOUPE_N = 11, LOUPE_CELL = 14;  // the magnifier: 11 × 11 pixels, each 14 wide

void paintShadow(QPainter* p, const QRectF& r) {
    p->setPen(Qt::NoPen);
    const QColor s = t().shadow;
    for (int i = SHADOW - 2; i > 0; i -= 2) {
        QColor c = s;
        c.setAlphaF(float(s.alphaF() * .11 * (1 - double(i) / SHADOW)));
        p->setBrush(c);
        p->drawRoundedRect(r.adjusted(-i, -i + 4, i, i + 3), theme::R_FLOAT + i, theme::R_FLOAT + i);
    }
}
}  // namespace

namespace screentext {
// One screen, standing still under a dark veil: what's chosen shows through it, with the accent around it.
class Overlay : public QWidget {
public:
    // native: the screen in Windows' pixels; logical: the same in Qt's coordinates
    Overlay(ScreenPicker* picker, QImage frozen, const QRect& native, const QRect& logical, const QList<Window>& windows, QWidget* parent = nullptr,
            bool color = false)
        : QWidget(parent), picker_(picker), frozen_(std::move(frozen)), native_(native), color_(color) {
        scale_ = logical.width() > 0 ? native.width() / double(logical.width()) : 1.0;
        frozen_.setDevicePixelRatio(scale_);
        resize(logical.size());
        for (const Window& w : windows)
            if (const QRect n = w.native & native_; !n.isEmpty()) windows_.append({toLogical(n), w.id});
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(color ? tx("Pick a colour from the screen") : tx("Copy text from the screen"));
        setAccessibleDescription(color ? colorHintText() + ". " + tx("The arrow keys move one pixel; Enter copies the colour; Esc cancels.")
                                       : hintText() + ". " + tx("Enter copies the text of the whole screen; Esc cancels."));
        hint_ = !picker || logical.contains(QCursor::pos());
    }

    void place(QScreen* screen) {
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
        create();
        windowHandle()->setScreen(screen);
        setGeometry(screen->geometry());
        BOOL off = TRUE;  // there at once: no fade in
        DwmSetWindowAttribute(reinterpret_cast<HWND>(winId()), DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
        if (color_ && geometry().contains(QCursor::pos())) setPixel(mapFromGlobal(QCursor::pos()));  // the magnifier at once
        show();
    }

    void activate() {
        raise();
        activateWindow();
        SetForegroundWindow(reinterpret_cast<HWND>(winId()));
        setFocus();
    }

    void showChosen(const QRect& r) {  // for pictures of it
        hover_ = r;
        update();
    }
    void showPixel(const QPoint& px) {  // the same, for colours
        at_ = px;
        atSet_ = true;
        update();
    }
    QPoint logicalOf(const QPoint& px) const { return QPointF((px.x() + .5) / scale_, (px.y() + .5) / scale_).toPoint(); }

    void wipe() { frozen_.fill(0); }
    const QImage& frozen() const { return frozen_; }
    QPoint nativeOrigin() const { return native_.topLeft(); }

    // a part of this screen, in the frozen picture's pixels
    QRect toNative(const QRect& l) const {
        return QRectF(l.x() * scale_, l.y() * scale_, l.width() * scale_, l.height() * scale_).toAlignedRect() & QRect(QPoint(), frozen_.size());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.drawImage(QPointF(0, 0), frozen_);
        if (color_) {  // as it is, undimmed: the colours are what's picked
            if (atSet_) paintLoupe(p);
            if (hint_ && !(atSet_ && loupeRect().intersects(hintRect().adjusted(-8, -8, 8, 8)))) paintHint(p);
            return;
        }
        const QRect sel = chosen();
        QRegion veil(rect());
        if (!sel.isEmpty()) veil -= sel;
        p.setClipRegion(veil);
        p.fillRect(rect(), QColor(0, 0, 0, 118));
        p.setClipping(false);
        if (!sel.isEmpty()) {
            // around it, not over it: nothing of what's chosen is covered
            QRegion ring(sel.adjusted(-2, -2, 2, 2));
            ring -= sel;
            for (const QRect& r : ring) p.fillRect(r, t().accent);
        }
        if (hint_ && !(dragging_ && sel.intersects(hintRect().adjusted(-8, -8, 8, 8)))) paintHint(p);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (!picker_) return;
        if (e->button() == Qt::RightButton) {
            picker_->cancel();
            return;
        }
        if (e->button() != Qt::LeftButton) return;
        if (color_) {
            setPixel(e->position().toPoint());
            picker_->finishColor(this, at_);  // (this is gone after)
            return;
        }
        pressed_ = true;
        dragging_ = false;
        from_ = to_ = inside(e->position().toPoint());
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (color_) {
            setPixel(e->position().toPoint());
            return;
        }
        const QPoint at = inside(e->position().toPoint());
        if (pressed_) {
            to_ = at;
            if (!dragging_ && (to_ - from_).manhattanLength() >= 5) dragging_ = true;
            update();
            return;
        }
        QRect h;
        for (const auto& [r, id] : std::as_const(windows_))
            if (r.contains(at)) {
                h = r;
                break;
            }
        if (h != hover_) {
            hover_ = h;
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (!picker_ || e->button() != Qt::LeftButton || !pressed_) return;
        pressed_ = false;
        if (dragging_) {
            dragging_ = false;
            const QRect sel = QRect(from_, to_).normalized();
            if (sel.width() >= 6 && sel.height() >= 6) picker_->finish(this, sel);  // (this is gone after)
            else update();
            return;
        }
        if (!hover_.isEmpty()) picker_->finish(this, hover_);
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (!picker_) return;
        if (color_) {  // the arrows move one pixel, of the screen's own; with Shift, ten
            const int step = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
            QPoint d;
            switch (e->key()) {
            case Qt::Key_Left: d = {-step, 0}; break;
            case Qt::Key_Right: d = {step, 0}; break;
            case Qt::Key_Up: d = {0, -step}; break;
            case Qt::Key_Down: d = {0, step}; break;
            case Qt::Key_Escape: picker_->cancel(); return;
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Space:
                if (atSet_) picker_->finishColor(this, at_);
                return;
            default: return;
            }
            if (!atSet_) setPixel(mapFromGlobal(QCursor::pos()));
            movePixel(at_ + d);
            return;
        }
        if (e->key() == Qt::Key_Escape) picker_->cancel();
        else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) picker_->finish(this, rect());
    }

    void enterEvent(QEnterEvent*) override {
        hint_ = true;
        update();
    }
    void leaveEvent(QEvent*) override {
        if (!picker_ || pressed_) return;
        hint_ = false;
        hover_ = {};
        atSet_ = false;
        update();
    }
    void changeEvent(QEvent* e) override {
        QWidget::changeEvent(e);
        if (e->type() == QEvent::ActivationChange && picker_) picker_->activeChanged();
    }

private:
    QRect toLogical(const QRect& n) const {
        return QRectF((n.x() - native_.x()) / scale_, (n.y() - native_.y()) / scale_, n.width() / scale_, n.height() / scale_).toAlignedRect() &
               QRect(QPoint(), size());
    }
    QPoint inside(const QPoint& p) const { return {qBound(0, p.x(), width() - 1), qBound(0, p.y(), height() - 1)}; }
    QRect chosen() const { return dragging_ ? QRect(from_, to_).normalized() : hover_; }

    QString hint() const { return color_ ? colorHintText() : hintText(); }
    QString enterWord() const { return color_ ? tx("Copy") : tx("Whole screen"); }

    QRect hintRect() const {
        const QFontMetrics fm(theme::font(theme::Type::Body));
        const int w = 16 + 16 + 8 + fm.horizontalAdvance(hint()) + 24 + KeyCaps::width("Enter") + 6 + fm.horizontalAdvance(enterWord()) + 16 +
                      KeyCaps::width("Esc") + 6 + fm.horizontalAdvance(tx("Cancel")) + 16;
        return QRect((width() - w) / 2, theme::S6, w, HINT_H);
    }

    // colours: the pixel under a point of this window, and the magnifier over it
    void setPixel(const QPoint& logical) {
        movePixel(QPoint(int(qBound(0, logical.x(), width() - 1) * scale_ + scale_ / 2), int(qBound(0, logical.y(), height() - 1) * scale_ + scale_ / 2)));
    }
    void movePixel(QPoint px) {
        px = QPoint(qBound(0, px.x(), frozen_.width() - 1), qBound(0, px.y(), frozen_.height() - 1));
        const QRect before = atSet_ ? loupeRect().adjusted(-SHADOW, -SHADOW, SHADOW, SHADOW) : QRect();
        at_ = px;
        atSet_ = true;
        update(before.united(loupeRect().adjusted(-SHADOW, -SHADOW, SHADOW, SHADOW)).united(hintRect().adjusted(-SHADOW, -SHADOW, SHADOW, SHADOW)));
    }
    QRect loupeRect() const {
        const int grid = LOUPE_N * LOUPE_CELL, w = grid + 12, h = grid + 12 + 32;
        const QPoint c = logicalOf(at_);
        QRect r(c.x() + 22, c.y() + 22, w, h);
        if (r.right() > width() - 8) r.moveRight(c.x() - 22);
        if (r.bottom() > height() - 8) r.moveBottom(c.y() - 22);
        r.moveLeft(qBound(8, r.left(), qMax(8, width() - 8 - r.width())));  // on the screen, whatever its size
        r.moveTop(qBound(8, r.top(), qMax(8, height() - 8 - r.height())));
        return r;
    }
    void paintLoupe(QPainter& p) {
        const QRect r = loupeRect();
        const QColor c = frozen_.pixelColor(at_);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        paintShadow(&p, QRectF(r));
        p.setBrush(t().raised);
        p.setPen(QPen(t().border, 1));
        p.drawRoundedRect(QRectF(r).adjusted(.5, .5, -.5, -.5), theme::R_FLOAT, theme::R_FLOAT);
        const QRect grid(r.left() + 6, r.top() + 6, LOUPE_N * LOUPE_CELL, LOUPE_N * LOUPE_CELL);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(grid), 8, 8);
        p.setClipPath(clip);
        p.setRenderHint(QPainter::Antialiasing, false);
        const int half = LOUPE_N / 2;
        for (int dy = -half; dy <= half; ++dy)
            for (int dx = -half; dx <= half; ++dx) {
                const QPoint q = at_ + QPoint(dx, dy);
                const bool in = q.x() >= 0 && q.y() >= 0 && q.x() < frozen_.width() && q.y() < frozen_.height();
                p.fillRect(QRect(grid.left() + (dx + half) * LOUPE_CELL, grid.top() + (dy + half) * LOUPE_CELL, LOUPE_CELL, LOUPE_CELL),
                           in ? frozen_.pixelColor(q) : t().window);
            }
        // the pixels apart, faintly; the middle one framed, black and white, so it shows on any colour
        QColor seam(0, 0, 0, 28);
        for (int i = 1; i < LOUPE_N; ++i) {
            p.fillRect(QRect(grid.left() + i * LOUPE_CELL, grid.top(), 1, grid.height()), seam);
            p.fillRect(QRect(grid.left(), grid.top() + i * LOUPE_CELL, grid.width(), 1), seam);
        }
        p.setClipping(false);
        const QRect mid(grid.left() + half * LOUPE_CELL, grid.top() + half * LOUPE_CELL, LOUPE_CELL, LOUPE_CELL);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 1));
        p.drawRect(mid.adjusted(-2, -2, 1, 1));
        p.setPen(QPen(Qt::white, 1));
        p.drawRect(mid.adjusted(-1, -1, 0, 0));
        // under it: the colour, its HEX, and its RGB
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF sw(r.left() + 8, grid.bottom() + 10, 16, 16);
        p.setBrush(c);
        p.setPen(QPen(t().border, 1));
        p.drawRoundedRect(sw.adjusted(.5, .5, -.5, -.5), 4, 4);
        QFont mono(theme::monoFamily());
        mono.setPixelSize(12);
        mono.setWeight(QFont::DemiBold);
        p.setFont(mono);
        p.setPen(t().text);
        const QRect line(int(sw.right()) + 8, int(sw.top()) - 2, r.right() - 8 - (int(sw.right()) + 8), 20);
        const QString hex = c.name(QColor::HexRgb).toUpper();
        p.drawText(line, Qt::AlignVCenter | Qt::AlignLeft, hex);
        // the RGB beside it, only where it fits with room between them
        const QFont caption = theme::font(theme::Type::Caption);
        const QString rgb = QStringLiteral("%1, %2, %3").arg(c.red()).arg(c.green()).arg(c.blue());
        if (QFontMetrics(mono).horizontalAdvance(hex) + 10 + QFontMetrics(caption).horizontalAdvance(rgb) <= line.width()) {
            p.setFont(caption);
            p.setPen(t().text3);
            p.drawText(line, Qt::AlignVCenter | Qt::AlignRight, rgb);
        }
        p.restore();
    }

    void paintHint(QPainter& p) {
        const QRect r = hintRect();
        const QFont f = theme::font(theme::Type::Body);
        const QFontMetrics fm(f);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        paintShadow(&p, QRectF(r));
        p.setBrush(t().raised);
        p.setPen(QPen(t().border, 1));
        p.drawRoundedRect(QRectF(r).adjusted(.5, .5, -.5, -.5), theme::R_FLOAT, theme::R_FLOAT);
        int x = r.left() + 16;
        theme::paintIcon(&p, QRectF(x, r.center().y() - 7.5, 16, 16), color_ ? "eyedropper" : "screen_text", t().accentText);
        x += 24;
        auto words = [&](const QString& s, const QColor& c) {
            p.setFont(f);
            p.setPen(c);
            const int w = fm.horizontalAdvance(s);
            p.drawText(QRect(x, r.top(), w + 2, r.height()), Qt::AlignVCenter | Qt::AlignLeft, s);
            x += w;
        };
        auto caps = [&](const QString& k) {
            const int w = KeyCaps::width(k);
            KeyCaps::paint(&p, QRect(x, r.top(), w, r.height()), k);
            x += w + 6;
        };
        words(hint(), t().text);
        x += 24;
        caps("Enter");
        words(enterWord(), t().text2);
        x += 16;
        caps("Esc");
        words(tx("Cancel"), t().text2);
        p.restore();
    }

    ScreenPicker* picker_;
    QImage frozen_;
    QRect native_;
    double scale_ = 1;
    QList<QPair<QRect, quintptr>> windows_;
    QRect hover_;
    QPoint from_, to_;
    bool pressed_ = false, dragging_ = false, hint_ = true;
    bool color_ = false;
    QPoint at_;  // colours: the pixel under the crosshair, in the frozen picture's pixels
    bool atSet_ = false;
};

// The screen as it is again, and the note under what was read: only for the pictures of every screen.
class NoteStill : public QWidget {
public:
    NoteStill(QImage screen, const QRect& chosen, const QString& note, QWidget* parent) : QWidget(parent), screen_(std::move(screen)), chosen_(chosen), note_(note) {
        resize(screen_.size() / screen_.devicePixelRatio());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.drawImage(QPointF(0, 0), screen_);
        const QSize s = ScreenNote::sizeFor(note_);
        const QRect r(chosen_.center().x() - s.width() / 2, chosen_.bottom() + 10 - SHADOW, s.width(), s.height());
        ScreenNote::paint(&p, r.adjusted(SHADOW, SHADOW, -SHADOW, -SHADOW), note_, "check", t().good);
    }

private:
    QImage screen_;
    QRect chosen_;
    QString note_;
};
}  // namespace screentext

// ---------------------------------------------------------------- the picker
ScreenPicker::ScreenPicker(QObject* parent) : QObject(parent) {}

ScreenPicker::~ScreenPicker() { closeAll(); }

bool ScreenPicker::start(Picked picked, std::function<void()> canceled, Mode mode) {
    if (active()) return false;
    // every screen as it is this moment, before anything of Keepsake's comes up over it
    windows_.clear();
    EnumWindows(addWindow, reinterpret_cast<LPARAM>(&windows_));
    struct Still {
        QScreen* screen;
        QImage image;
        QRect native;
    };
    QList<Still> stills;
    for (QScreen* s : QGuiApplication::screens()) {
        auto* w = s->nativeInterface<QNativeInterface::QWindowsScreen>();
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        if (!w || !GetMonitorInfoW(w->handle(), &mi)) continue;
        const QRect native(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top);
        QImage img = grab(native);
        if (!img.isNull()) stills.append({s, std::move(img), native});
    }
    if (stills.isEmpty()) {
        windows_.clear();
        return false;
    }
    picked_ = std::move(picked);
    canceled_ = std::move(canceled);
    for (Still& st : stills) {
        auto* o = new screentext::Overlay(this, std::move(st.image), st.native, st.screen->geometry(), windows_, nullptr, mode == Mode::Color);
        o->place(st.screen);
        overlays_ << o;
    }
    // the one under the pointer takes the keys
    screentext::Overlay* first = overlays_.first();
    for (screentext::Overlay* o : std::as_const(overlays_))
        if (o->geometry().contains(QCursor::pos())) first = o;
    first->activate();
    return true;
}

void ScreenPicker::finish(screentext::Overlay* o, const QRect& chosen) {
    if (!overlays_.contains(o)) return;
    const QRect px = o->toNative(chosen);
    QImage part = o->frozen().copy(px);
    part.setDevicePixelRatio(1);
    const QRect where = chosen.translated(o->geometry().topLeft());
    const QPoint middle = o->nativeOrigin() + px.center();
    quintptr window = 0;
    for (const screentext::Window& w : std::as_const(windows_))
        if (w.native.contains(middle)) {
            window = w.id;
            break;
        }
    Picked done = std::move(picked_);
    picked_ = nullptr;
    canceled_ = nullptr;
    closeAll();
    if (done) done(std::move(part), where, window);
}

void ScreenPicker::finishColor(screentext::Overlay* o, const QPoint& px) {
    if (!overlays_.contains(o)) return;
    QImage part(1, 1, QImage::Format_RGB32);
    part.setPixelColor(0, 0, o->frozen().pixelColor(px));
    const QRect where(o->geometry().topLeft() + o->logicalOf(px), QSize(1, 1));
    const QPoint native = o->nativeOrigin() + px;
    quintptr window = 0;
    for (const screentext::Window& w : std::as_const(windows_))
        if (w.native.contains(native)) {
            window = w.id;
            break;
        }
    Picked done = std::move(picked_);
    picked_ = nullptr;
    canceled_ = nullptr;
    closeAll();
    if (done) done(std::move(part), where, window);
}

void ScreenPicker::cancel() {
    if (!active()) return;
    auto canceled = std::move(canceled_);
    canceled_ = nullptr;
    picked_ = nullptr;
    closeAll();
    if (canceled) canceled();
}

void ScreenPicker::closeAll() {
    for (screentext::Overlay* o : std::as_const(overlays_)) {
        o->hide();
        o->wipe();
        o->deleteLater();
    }
    overlays_.clear();
    windows_.clear();
}

// another window came forward (Alt+Tab, a click on the taskbar…): the screen doesn't stand still any more
void ScreenPicker::activeChanged() {
    QTimer::singleShot(120, this, [this] {
        if (!active()) return;
        bool ours = false;
        for (screentext::Overlay* o : std::as_const(overlays_)) ours = ours || o->isActiveWindow();
        const HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (!ours && fg && pid != GetCurrentProcessId()) cancel();
    });
}

QWidget* ScreenPicker::preview(const QImage& screen, const QRect& chosen, const QString& note, QWidget* parent) {
    const QSize logical = screen.size() / screen.devicePixelRatio();
    if (!note.isEmpty()) return new screentext::NoteStill(screen, chosen, note, parent);
    auto* o = new screentext::Overlay(nullptr, screen, QRect(QPoint(), screen.size()), QRect(QPoint(), logical), {}, parent);
    o->showChosen(chosen);
    return o;
}

QWidget* ScreenPicker::previewColor(const QImage& screen, const QPoint& pixel, QWidget* parent) {
    const QSize logical = screen.size() / screen.devicePixelRatio();
    auto* o = new screentext::Overlay(nullptr, screen, QRect(QPoint(), screen.size()), QRect(QPoint(), logical), {}, parent, true);
    o->showPixel(pixel);
    return o;
}

// ---------------------------------------------------------------- the note
ScreenNote::ScreenNote(QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &ScreenNote::dismiss);
    fade_ = new QVariantAnimation(this);
    connect(fade_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { setWindowOpacity(v.toDouble()); });
    connect(fade_, &QVariantAnimation::finished, this, [this] {
        if (windowOpacity() < .01) hide();
    });
}

QSize ScreenNote::sizeFor(const QString& text) {
    const QFontMetrics fm(theme::font(theme::Type::Body));
    return {16 + 16 + 10 + qMin(fm.horizontalAdvance(text), 460) + 18 + 2 * SHADOW, NOTE_H + 2 * SHADOW};
}

QString ScreenNote::shorten(QString line, int most) {
    line = line.simplified();
    if (line.size() <= most) return line;
    int cut = int(line.lastIndexOf(u' ', most - 1));
    if (cut < most / 2) cut = most - 1;  // one long word (a link, a number): cut inside it
    if (cut > 0 && line.at(cut - 1).isHighSurrogate()) --cut;
    line.truncate(cut);
    while (!line.isEmpty() && QStringView(u" .,;:!?").contains(line.back())) line.chop(1);
    return line + QChar(0x2026);
}

void ScreenNote::paint(QPainter* p, const QRect& r, const QString& text, const QString& icon, const QColor& iconColor) {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    paintShadow(p, QRectF(r));
    p->setBrush(t().raised);
    p->setPen(QPen(t().border, 1));
    p->drawRoundedRect(QRectF(r).adjusted(.5, .5, -.5, -.5), theme::R_FLOAT, theme::R_FLOAT);
    theme::paintIcon(p, QRectF(r.left() + 16, r.center().y() - 7.5, 16, 16), icon, iconColor);
    p->setFont(theme::font(theme::Type::Body));
    p->setPen(t().text);
    const QRect words = r.adjusted(16 + 16 + 10, 0, -16, 0);
    p->drawText(words, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(p->font()).elidedText(text, Qt::ElideRight, words.width()));
    p->restore();
}

void ScreenNote::say(const QString& text, const QString& icon, const QColor& iconColor, const QRect& around, int ms) {
    text_ = text;
    icon_ = icon;
    iconColor_ = iconColor;
    const QSize s = sizeFor(text);
    // under what was read, or over it when there's no room below, or inside it; always on its screen
    const QScreen* screen = QGuiApplication::screenAt(around.center());
    const QRect room = screen ? screen->availableGeometry() : around;
    QPoint at(around.center().x() - s.width() / 2, around.bottom() + 10 - SHADOW);
    if (at.y() + s.height() > room.bottom()) at.setY(around.top() - 10 - s.height() + SHADOW);
    if (at.y() < room.top()) at.setY(around.bottom() - s.height() - theme::S3);
    at.setX(qBound(room.left(), at.x(), room.right() - s.width()));
    at.setY(qBound(room.top(), at.y(), room.bottom() - s.height()));
    resize(s);
    move(at);
    update();
    if (!isVisible() || fade_->state() == QAbstractAnimation::Running) {
        fade_->stop();
        if (theme::motion()) {
            setWindowOpacity(isVisible() ? windowOpacity() : 0);
            show();
            fade_->setStartValue(windowOpacity());
            fade_->setEndValue(1.0);
            fade_->setDuration(motion::FAST);
            fade_->setEasingCurve(QEasingCurve::OutCubic);
            fade_->start();
        } else {
            setWindowOpacity(1);
            show();
        }
    }
    QAccessibleAnnouncementEvent ev(this, text);  // screen readers say it too
    QAccessible::updateAccessibility(&ev);
    if (ms > 0) timer_.start(ms);
    else timer_.stop();
}

void ScreenNote::dismiss() {
    timer_.stop();
    if (!isVisible()) return;
    if (!theme::motion()) {
        hide();
        return;
    }
    fade_->stop();
    fade_->setStartValue(windowOpacity());
    fade_->setEndValue(0.0);
    fade_->setDuration(motion::FAST);
    fade_->setEasingCurve(QEasingCurve::InCubic);
    fade_->start();
}

void ScreenNote::paintEvent(QPaintEvent*) {
    QPainter p(this);
    paint(&p, rect().adjusted(SHADOW, SHADOW, -SHADOW, -SHADOW), text_, icon_, iconColor_);
}
