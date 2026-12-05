#include "theme.h"

#include "access.h"
#include "motionfx.h"

#include "i18n.h"

#include <QApplication>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFrame>
#include <QHash>
#include <QIconEngine>
#include <QLabel>
#include <QPainter>
#include <QRegularExpression>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QtMath>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <functional>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <dwmapi.h>

namespace theme {
QColor alpha(QColor c, double a) {
    c.setAlphaF(float(a));
    return c;
}

QColor blend(const QColor& a, const QColor& b, double k) {
    return QColor(int(a.red() + (b.red() - a.red()) * k), int(a.green() + (b.green() - a.green()) * k),
                  int(a.blue() + (b.blue() - a.blue()) * k));
}

static double luminance(const QColor& c) {
    auto f = [](double v) { return v <= .03928 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * f(c.redF()) + .7152 * f(c.greenF()) + .0722 * f(c.blueF());
}

double contrast(const QColor& a, const QColor& b) {
    const double x = luminance(a) + .05, y = luminance(b) + .05;
    return x > y ? x / y : y / x;
}

namespace {
Tokens tok;
QString curTheme = "dark", curAccent = "orange";

Tokens build(const QString& id, const QColor& accent) {
    Tokens k;
    if (id == "contrast" || id == "contrast_light") {
        k.dark = id == "contrast";
        const QColor bg = k.dark ? Qt::black : Qt::white, fg = k.dark ? Qt::white : Qt::black;
        k.window = k.panel = k.raised = k.editor = k.field = bg;
        k.line = k.border = k.dark ? QColor("#c8c8c8") : QColor("#303030");
        k.text = k.text2 = fg;
        k.text3 = k.dark ? QColor("#d2d2d2") : QColor("#2c2c2c");
        k.hover = alpha(fg, .18);
        k.pressed = alpha(fg, .3);
        k.info = k.dark ? QColor("#7fd4ff") : QColor("#003e9c");
        k.good = k.dark ? QColor("#5cff8a") : QColor("#00571f");
        k.warn = k.dark ? QColor("#ffe14d") : QColor("#6b3d00");
        k.bad = k.dark ? QColor("#ff9a91") : QColor("#9b0000");
        k.shadow = QColor(0, 0, 0, 0);
        QColor ac = accent;
        for (int i = 0; i < 30 && contrast(ac, bg) < 7; ++i) ac = k.dark ? ac.lighter(107) : ac.darker(108);
        k.accent = k.accentText = k.accentHover = ac;
        k.onAccent = contrast(ac, Qt::white) > contrast(ac, Qt::black) ? Qt::white : Qt::black;
        k.accentSoft = blend(bg, ac, k.dark ? .34 : .22);
        return k;
    }
    if (id == "light") {
        k.dark = false;
        k.window = QColor("#eeeef1");
        k.panel = QColor("#f6f6f8");
        k.raised = QColor("#ffffff");
        k.editor = QColor("#ffffff");
        k.field = QColor("#ffffff");
        k.line = QColor("#e0e0e5");
        k.border = QColor("#d0d0d7");
        k.text = QColor("#1d1d22");
        k.text2 = QColor("#5a5a64");
        k.text3 = QColor("#85858f");
        k.hover = QColor(0, 0, 0, 13);
        k.pressed = QColor(0, 0, 0, 24);
        k.info = QColor("#1a66d0");
        k.good = QColor("#1f8a53");
        k.warn = QColor("#b26a00");
        k.bad = QColor("#cf3527");
        k.shadow = QColor(20, 20, 30, 60);
    } else {
        k.window = QColor("#151517");
        k.panel = QColor("#1a1a1d");
        k.raised = QColor("#242428");
        k.editor = QColor("#111113");
        k.field = QColor("#111113");
        k.line = QColor("#26262a");
        k.border = QColor("#35353b");
        k.text = QColor("#e6e6ea");
        k.text2 = QColor("#a0a0aa");
        k.text3 = QColor("#74747e");
        k.hover = QColor(255, 255, 255, 15);
        k.pressed = QColor(255, 255, 255, 26);
        k.info = QColor("#5b9dff");
        k.good = QColor("#56c28a");
        k.warn = QColor("#f0b13c");
        k.bad = QColor("#ff6b5e");
        k.shadow = QColor(0, 0, 0, 170);
        if (id == "midnight") {
            k.window = QColor("#000000");
            k.panel = QColor("#08080a");
            k.raised = QColor("#17171a");
            k.editor = QColor("#000000");
            k.field = QColor("#0c0c0e");
            k.line = QColor("#1b1b1f");
            k.border = QColor("#2b2b31");
        } else if (id == "graphite") {
            k.window = QColor("#24252a");
            k.panel = QColor("#292a30");
            k.raised = QColor("#34353c");
            k.editor = QColor("#1f2024");
            k.field = QColor("#1f2024");
            k.line = QColor("#36373e");
            k.border = QColor("#45464f");
            k.text = QColor("#e9e9ee");
            k.text2 = QColor("#adaeb8");
            k.text3 = QColor("#82838e");
        }
    }
    k.accent = k.dark ? accent : accent.darker(108);
    k.accentHover = k.dark ? accent.lighter(112) : k.accent.darker(108);
    const QColor ink("#17120f");
    k.onAccent = contrast(k.accent, Qt::white) > contrast(k.accent, ink) ? QColor(Qt::white) : ink;
    k.accentText = k.accent;  // accent-coloured text must stay readable
    for (int i = 0; i < 12 && contrast(k.accentText, k.panel) < 4.5; ++i)
        k.accentText = k.dark ? k.accentText.lighter(108) : k.accentText.darker(110);
    k.accentSoft = alpha(k.accent, k.dark ? .16 : .12);
    const QString& cb = access::opt().colors;
    if (cb == "redgreen") {  // blue and orange instead of green and red
        k.good = k.dark ? QColor("#56b4e9") : QColor("#0072b2");
        k.bad = k.dark ? QColor("#ff8a3c") : QColor("#c24a00");
        k.warn = k.dark ? QColor("#f0e442") : QColor("#8a6d00");
        k.info = k.dark ? QColor("#b9a7ff") : QColor("#5a3fb5");
    } else if (cb == "blueyellow") {
        k.good = k.dark ? QColor("#2fd0a5") : QColor("#00795c");
        k.bad = k.dark ? QColor("#ff6b8a") : QColor("#c2143f");
        k.warn = k.dark ? QColor("#ffa9c6") : QColor("#a33a6b");
        k.info = k.dark ? QColor("#d8d8e0") : QColor("#4a4a55");
    }
    return k;
}

// Segoe Fluent Icons (Win 11) / Segoe MDL2 Assets (Win 10) share these code points.
const QHash<QString, char16_t>& glyphs() {
    static const QHash<QString, char16_t> g = {
        {"undo", 0xE7A7}, {"redo", 0xE7A6}, {"save", 0xE74E}, {"open", 0xE8E5}, {"folder", 0xE8B7},
        {"folder_open", 0xE838}, {"folder_new", 0xE8F4}, {"delete", 0xE74D}, {"add", 0xE710}, {"edit", 0xE70F},
        {"settings", 0xE713}, {"info", 0xE946}, {"check", 0xE73E}, {"zoom_in", 0xE8A3}, {"zoom_out", 0xE71F},
        {"fit", 0xE9A6}, {"grid", 0xE80A}, {"play", 0xE768}, {"stop", 0xE71A}, {"close", 0xE711}, {"rename", 0xE8AC},
        {"menu", 0xE700}, {"more", 0xE712}, {"down", 0xE70D}, {"up", 0xE70E}, {"left", 0xE76B}, {"right", 0xE76C},
        {"search", 0xE721}, {"pin", 0xE718}, {"pinned", 0xE840}, {"eye", 0xE7B3}, {"eye_off", 0xED1A},
        {"lock", 0xE72E}, {"unlock", 0xE785}, {"layers", 0xE81E}, {"pen", 0xE76D}, {"highlighter", 0xE7E6},
        {"eraser", 0xE75C}, {"select", 0xE8B0}, {"image", 0xEB9F}, {"sticky", 0xE70B}, {"hand", 0xE7C2},
        {"eyedropper", 0xEF3C}, {"code", 0xE943}, {"note", 0xE8A5}, {"copy", 0xE8C8}, {"bold", 0xE8DD},
        {"italic", 0xE8DB}, {"underline", 0xE8DC}, {"align_left", 0xE8E4}, {"align_center", 0xE8E3},
        {"align_right", 0xE8E2}, {"bullets", 0xE8FD}, {"terminal", 0xE756}, {"duplicate", 0xE8C8}, {"board", 0xEDC6},
        {"monitor", 0xE7F4}, {"refresh", 0xE72C}, {"files", 0xE8B7}, {"replace", 0xE8AB}, {"tools", 0xE90F},
        {"palette", 0xE790}, {"book", 0xE82D}, {"puzzle", 0xEA86}, {"keyboard", 0xE765}, {"history", 0xE81C},
        {"link", 0xE71B}, {"font", 0xE8D2}, {"home", 0xE80F}, {"download", 0xE896}, {"min", 0xE921}, {"max", 0xE922},
        {"restore", 0xE923}, {"x", 0xE8BB}, {"warning", 0xE7BA}, {"error", 0xEA39}, {"cut", 0xE8C6},
        {"paste", 0xE77F}, {"help", 0xE897}, {"print", 0xE749}, {"fullscreen", 0xE740}, {"accept", 0xE8FB},
        {"minus", 0xE738}, {"sort", 0xE8CB}, {"moon", 0xE708}, {"sun", 0xE706}, {"math", 0xE8EF}, {"tag", 0xE8EC}, {"tools2", 0xEC7A},
        {"import", 0xE8B5}, {"export", 0xEDE1}, {"unpin", 0xE77A}, {"shield", 0xEA18}, {"clear", 0xE894},
        {"clock", 0xE823}, {"power", 0xE7E8}, {"filter", 0xE71C}, {"color", 0xE790}, {"rich", 0xE8D2},
        {"fingerprint", 0xE928}, {"globe", 0xE774}, {"form", 0xE9D5}, {"timer", 0xE916}, {"snippet", 0xE70B}, {"queue", 0xE8FD}, {"scan", 0xE8D2}, {"qr", 0xED14}, {"cloud", 0xE753}, {"bug", 0xEBE8}, {"feedback", 0xED15}, {"star", 0xE734},
    };
    return g;
}

QPen pen(const QColor& c, double w = 1.25) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

using Draw = std::function<void(QPainter&, const QColor&)>;

// icons the font doesn't have, drawn on a 16 x 16 grid
const QHash<QString, Draw>& drawn() {
    static const QHash<QString, Draw> d = {
        {"close", [](QPainter& p, const QColor& c) {
             p.setPen(QPen(c, 1.5, Qt::SolidLine, Qt::RoundCap));
             p.drawLine(QPointF(3.2, 3.2), QPointF(12.8, 12.8));
             p.drawLine(QPointF(12.8, 3.2), QPointF(3.2, 12.8));
         }},
        {"pause", [](QPainter& p, const QColor& c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(4, 3, 2.8, 10), 1, 1);
             p.drawRoundedRect(QRectF(9.2, 3, 2.8, 10), 1, 1);
         }},
        {"record", [](QPainter& p, const QColor& c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawEllipse(QPointF(8, 8), 4.6, 4.6);
         }},
        {"key", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawEllipse(QPointF(5, 8), 3, 3);
             p.drawLine(QPointF(8, 8), QPointF(14.5, 8));
             p.drawLine(QPointF(12, 8), QPointF(12, 11));
             p.drawLine(QPointF(14.2, 8), QPointF(14.2, 10.2));
         }},
        // lines of writing
        {"text", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c, 1.4));
             p.drawLine(QPointF(2.5, 4), QPointF(13.5, 4));
             p.drawLine(QPointF(2.5, 8), QPointF(13.5, 8));
             p.drawLine(QPointF(2.5, 12), QPointF(9.5, 12));
         }},
        // a clipboard: the app's own sign
        {"clipboard", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c, 1.3));
             QPainterPath b;
             b.moveTo(5.4, 3);
             b.lineTo(4, 3);
             b.quadTo(2.6, 3, 2.6, 4.4);
             b.lineTo(2.6, 13.4);
             b.quadTo(2.6, 14.8, 4, 14.8);
             b.lineTo(12, 14.8);
             b.quadTo(13.4, 14.8, 13.4, 13.4);
             b.lineTo(13.4, 4.4);
             b.quadTo(13.4, 3, 12, 3);
             b.lineTo(10.6, 3);
             p.drawPath(b);
             p.drawRoundedRect(QRectF(5.4, 1.6, 5.2, 2.8), 1, 1);
             p.drawLine(QPointF(5.2, 8), QPointF(10.8, 8));
             p.drawLine(QPointF(5.2, 11), QPointF(9, 11));
         }},
        // text in a part of the screen: the corners of a selection, and a T
        {"screen_text", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c, 1.3));
             p.drawPolyline(QPolygonF({QPointF(2, 5.5), QPointF(2, 2), QPointF(5.5, 2)}));
             p.drawPolyline(QPolygonF({QPointF(10.5, 2), QPointF(14, 2), QPointF(14, 5.5)}));
             p.drawPolyline(QPolygonF({QPointF(14, 10.5), QPointF(14, 14), QPointF(10.5, 14)}));
             p.drawPolyline(QPolygonF({QPointF(5.5, 14), QPointF(2, 14), QPointF(2, 10.5)}));
             p.drawLine(QPointF(5.2, 5.4), QPointF(10.8, 5.4));
             p.drawLine(QPointF(8, 5.4), QPointF(8, 11));
         }},
        // a pane that comes in from the right
        {"panel_right", [](QPainter& p, const QColor& c) {
             p.setPen(pen(c));
             p.drawRoundedRect(QRectF(2, 2.5, 12, 11), 2, 2);
             p.drawLine(QPointF(9.7, 2.5), QPointF(9.7, 13.5));
         }},
    };
    return d;
}

class GlyphEngine : public QIconEngine {
public:
    GlyphEngine(const QString& n, Tint t) : name_(n), tint_(t) {}

    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const Tokens& k = t();
        QColor c = k.text2;
        switch (tint_) {
        case Tint::Auto:
            c = state == QIcon::On                                      ? k.accentText
                : mode == QIcon::Active || mode == QIcon::Selected ? k.text
                                                                        : blend(k.text, k.text2, .45);
            break;
        case Tint::Dim: c = k.text2; break;
        case Tint::Accent: c = k.accentText; break;
        case Tint::OnAccent: c = k.onAccent; break;
        case Tint::Good: c = k.good; break;
        case Tint::Warn: c = k.warn; break;
        case Tint::Bad: c = k.bad; break;
        case Tint::Info: c = k.info; break;
        }
        if (mode == QIcon::Disabled) c = alpha(k.text3, .55);
        paintIcon(p, rect, name_, c);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pm(size);
        if (pm.isNull()) return pm;
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, pm.rect(), mode, state);
        return pm;
    }

    QIconEngine* clone() const override { return new GlyphEngine(name_, tint_); }

private:
    QString name_;
    Tint tint_;
};

// Windows gives Qt a font of its own, Segoe UI 9 pt, for some kinds of widget: lists, trees, tables and combo box
// lists (QAbstractItemView), menus, the menu bar, tooltips (QTipLabel), the status bar, message boxes, dock and MDI
// titles. Qt keeps those apart from the app's font and puts them back each time the style is set: setStyle(), the
// first style sheet, clearing the sheet. So an app that sets EG Tessel and then a style sheet still draws all of them
// in Segoe UI. They're given the app's family by name after the sheet (restyle) and after Windows' settings change
// (Polisher); their sizes stay as Windows has them. The other names are kinds Qt can be given a font for on other
// versions: left alone unless they come with one of their own.
// EG Tessel's line is 2 px shorter than Segoe UI's at 12 px (14 against 16), so the rows of menus, the menu bar,
// tooltips, headers and table cells have 1 px more padding above and below than they had: each is as tall as before.
// Lists, trees and combo box lists need none: their min-height decides.
void keepFonts() {
    if (!qApp) return;
    const QFont want = QApplication::font();
    QList<const char*> changed;
    for (const char* kind : {"QAbstractItemView", "QMenu", "QMenuBar", "QTipLabel", "QStatusBar", "QMessageBox", "QDockWidgetTitle",
                             "QMdiSubWindowTitleBar", "QMenuItem", "QListView", "QHeaderView", "QComboMenuItem", "QComboLineEdit",
                             "QLabel", "QPushButton", "QCheckBox", "QRadioButton", "QToolButton", "QTabButton"}) {
        QFont f = QApplication::font(kind);
        if (f.families() == want.families()) continue;
        f.setFamilies(want.families());
        for (const QFont::Tag& tag : want.featureTags()) f.setFeature(tag, want.featureValue(tag));  // tnum and the like
        QApplication::setFont(f, kind);
        changed << kind;
    }
    if (changed.isEmpty()) return;
    // Qt tells the widgets inside windows, not windows of these kinds (menus, a list on its own): tell them
    QEvent e(QEvent::ApplicationFontChange);
    for (QWidget* w : QApplication::topLevelWidgets())
        for (const char* kind : changed)
            if (w->inherits(kind)) {
                QCoreApplication::sendEvent(w, &e);
                break;
            }
}

// Windows puts 8 px between a button's icon and its words; Qt puts 4 (QCommonStyle, and the style sheet's own drawing,
// which a proxy style can't reach). So a push button's icon gets 4 more of its own: empty room on its right
constexpr int ICON_GAP = 4;
class GapEngine : public QIconEngine {
public:
    explicit GapEngine(const QIcon& icon) : icon_(icon) {}
    void paint(QPainter* p, const QRect& r, QIcon::Mode m, QIcon::State s) override {
        const int side = qMin(r.height(), r.width());
        icon_.paint(p, QRect(r.left(), r.top() + (r.height() - side) / 2, side, side), Qt::AlignCenter, m, s);
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode m, QIcon::State s) override { return scaledPixmap(size, m, s, 1.0); }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode m, QIcon::State s, qreal scale) override {
        QPixmap pm(QSize(qCeil(size.width() * scale), qCeil(size.height() * scale)));
        if (pm.isNull()) return pm;
        pm.setDevicePixelRatio(scale);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(), size), m, s);
        return pm;
    }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override { return size; }
    QIconEngine* clone() const override { return new GapEngine(icon_); }

private:
    QIcon icon_;
};

void widenGap(QPushButton* b) {
    const QVariant done = b->property("gapIcon");
    const bool roomy = done.isValid() && done.toLongLong() == b->icon().cacheKey();
    if (roomy && b->text().isEmpty()) {  // its words were taken away: the icon alone, in the middle again
        b->setIcon(b->property("gapBase").value<QIcon>());
        b->setIconSize(b->iconSize() - QSize(ICON_GAP, 0));
        b->setProperty("gapIcon", QVariant());
        b->setProperty("gapBase", QVariant());
        return;
    }
    if (roomy || b->icon().isNull() || b->text().isEmpty()) return;
    // the icon's own size: as it was set, or as it was before its room was added (a new icon on the same button)
    QSize s = b->iconSize();
    if (done.isValid()) s.rwidth() -= ICON_GAP;
    if (s.width() != s.height()) return;  // an icon of another shape: as it is
    b->setProperty("gapBase", QVariant::fromValue(b->icon()));
    b->setIcon(QIcon(new GapEngine(b->icon())));
    b->setIconSize(QSize(s.width() + ICON_GAP, s.height()));
    b->setProperty("gapIcon", b->icon().cacheKey());
}

// rounded corners for the windows Qt makes by itself: menus, tooltips, combo box lists
class Polisher : public QObject {
public:
    using QObject::QObject;
    // buttons can be reached with Tab; clicking them still leaves the keyboard where it was
    static void reach(QWidget* w) {
        auto* b = qobject_cast<QToolButton*>(w);
        if (!b || b->objectName().startsWith("caption") || b->objectName() == "stripMore" || b->objectName() == "tabClose" || b->property("picture").toBool()) return;
        if (b->inherits("QMenuBarExtension") || (b->parentWidget() && b->parentWidget()->inherits("QTabBar"))) return;
        if (access::opt().tabButtons && b->focusPolicy() == Qt::NoFocus) {
            b->setFocusPolicy(Qt::TabFocus);
            b->setProperty("reached", true);
        } else if (!access::opt().tabButtons && b->property("reached").toBool()) {
            b->setFocusPolicy(Qt::NoFocus);
        }
        if (b->accessibleName().isEmpty() && b->text().isEmpty()) {
            static const QRegularExpression tags("<[^>]*>");
            b->setAccessibleName(b->toolTip().section("<", 0, 0).remove(tags).trimmed());
        }
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Polish && o->isWidgetType()) {
            reach(static_cast<QWidget*>(o));
            if (auto* b = qobject_cast<QPushButton*>(o)) widenGap(b);
        }
        if (e->type() == QEvent::ThemeChange) {  // Windows' settings changed: Qt may give its own fonts back
            static bool due = false;             // once, after the change has settled, however many windows hear of it
            if (!due) {
                due = true;
                QTimer::singleShot(0, qApp, [] {
                    due = false;
                    keepFonts();
                });
            }
        }
        if (e->type() == QEvent::Show && o->isWidgetType()) {
            auto* w = static_cast<QWidget*>(o);
            if (w->isWindow() && (w->inherits("QMenu") || w->inherits("QTipLabel") ||
                                  w->inherits("QComboBoxPrivateContainer") || w->property("rounded").toBool()))
                roundPopup(w);
        }
        return false;
    }
};

// Copied text is never read as HTML. A label left at Qt::AutoText shows what looks like HTML as rich text, and rich text
// loads the pictures it names straight from their paths: for <img src="\\server\x.png"> Windows contacts that server
// and signs in to it, which gives it a hash of the person's password (an NTLM leak). So every label, and every
// tooltip, shows plain text; a label made rich on purpose (Qt::RichText) escapes what it shows (toHtmlEscaped).
class PlainLabels : public QObject {
public:
    using QObject::QObject;
    static void make(QObject* o) {
        if (auto* l = qobject_cast<QLabel*>(o); l && l->textFormat() == Qt::AutoText) l->setTextFormat(Qt::PlainText);
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        // before it's shown or measured (minimumSizeHint polishes first), and as soon as it's put in a window. (A label
        // made with its window as parent isn't a QLabel yet when it's added: it's caught when it's polished.)
        if (e->type() == QEvent::Polish) make(o);
        else if (e->type() == QEvent::ChildAdded) make(static_cast<QChildEvent*>(e)->child());
        return false;
    }
};
// Lines of nearly the same length in a centred label, as CSS's text-wrap: balance makes them: no word left alone on
// the last line. Just before it's painted, the label's sides take in what its words don't need: the narrowest width that
// still gives as many lines. Worked out again only when its words, font or width change
class Balancer : public QObject {
public:
    using QObject::QObject;
    static void fit(QLabel* l) {
        const QMargins base = l->property("balanceBase").value<QMargins>();
        const int w = l->width() - base.left() - base.right();
        const QString key = QString::number(w) + u'|' + l->font().key() + u'|' + l->text();
        if (l->property("balanceKey").toString() == key) return;
        l->setProperty("balanceKey", key);
        int spare = 0;
        if (w > 0 && l->wordWrap() && l->textFormat() == Qt::PlainText && !l->text().isEmpty()) {
            const QFontMetrics fm(l->font());
            const auto height = [&](int width) {
                return fm.boundingRect(QRect(0, 0, width, 100000), Qt::TextWordWrap | Qt::AlignHCenter, l->text()).height();
            };
            const int h = height(w);
            if (h > fm.height() * 3 / 2) {  // two lines or more
                int lo = w / 2, hi = w;
                while (lo < hi) {
                    const int mid = (lo + hi) / 2;
                    if (height(mid) <= h) hi = mid;
                    else lo = mid + 1;
                }
                spare = (w - hi) / 2;
            }
        }
        const QMargins want(base.left() + spare, base.top(), base.right() + spare, base.bottom());
        if (l->contentsMargins() != want) l->setContentsMargins(want);  // this painting already has them
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Paint) fit(static_cast<QLabel*>(o));
        return false;
    }
};

}  // namespace

void fitIcon(QPushButton* b) { widenGap(b); }

void balance(QLabel* l) {
    static auto* balancer = new Balancer(qApp);
    l->setProperty("balanceBase", QVariant::fromValue(l->contentsMargins()));
    l->installEventFilter(balancer);
}

const Tokens& t() { return tok; }

Notifier* notifier() {
    static Notifier n;
    return &n;
}

const QVector<ThemeInfo>& themes() {
    static const QVector<ThemeInfo> v = {
        {"dark", "Dark"}, {"graphite", "Graphite"}, {"midnight", "Midnight"}, {"light", "Light"}};
    return v;
}

const QVector<AccentInfo>& accents() {
    static const QVector<AccentInfo> v = {
        {"orange", "Orange", QColor("#ff7a3d")}, {"amber", "Amber", QColor("#f5b53d")},
        {"green", "Green", QColor("#4cc38a")},      {"teal", "Teal", QColor("#35c0c4")},
        {"blue", "Blue", QColor("#5b9dff")},        {"violet", "Violet", QColor("#a383ff")},
        {"rose", "Rose", QColor("#ff6f9c")}};
    return v;
}

QString themeId() { return curTheme; }
QString accentId() { return curAccent; }

void paintIcon(QPainter* p, const QRectF& r, const QString& name, const QColor& c) {
    p->save();
    p->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const auto d = drawn().constFind(name);
    const double s = qMin(r.width(), r.height());
    if (d != drawn().constEnd()) {
        p->translate(r.x() + (r.width() - s) / 2, r.y() + (r.height() - s) / 2);
        p->scale(s / 16, s / 16);
        p->setBrush(Qt::NoBrush);
        (*d)(*p, c);
    } else {
        QFont f;
        f.setFamilies({"Segoe Fluent Icons", "Segoe MDL2 Assets"});  // Windows 11, Windows 10
        // looking for other fonts with these characters would load every font on the PC, at every start
        // (and colour fringes from sub-pixel smoothing make icons look dirty)
        f.setStyleStrategy(QFont::StyleStrategy(QFont::NoFontMerging | QFont::NoSubpixelAntialias));
        f.setPixelSize(qMax(1, int(s)));
        p->setFont(f);
        p->setPen(c);
        p->drawText(r.adjusted(-4, -4, 4, 4), Qt::AlignCenter, QString(QChar(glyphs().value(name, u'?'))));
    }
    p->restore();
}

QPixmap pixmap(const QString& name, int size, const QColor& c, double dpr) {
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paintIcon(&p, QRectF(0, 0, size, size), name, c);
    return pm;
}

QIcon icon(const QString& name, Tint tint) { return QIcon(new GlyphEngine(name, tint)); }

void setButtonIcon(QToolButton* b, const QString& name, Tint tint) { b->setIcon(icon(name, tint)); }

QIcon badged(const QIcon& i) {
    QIcon out;
    for (int k : {1, 2}) {
        QPixmap pm(16 * k, 16 * k);
        pm.setDevicePixelRatio(k);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        i.paint(&p, QRect(0, 0, 16, 16));
        p.setPen(Qt::NoPen);
        p.setBrush(tok.accent);
        p.drawRoundedRect(QRectF(11, 9, 5, 7), 1.5, 1.5);
        out.addPixmap(pm);
    }
    return out;
}

QToolButton* iconButton(const QString& name, const QString& tipText, int size, bool checkable, QWidget* parent) {
    auto* b = new QToolButton(parent);
    b->setIcon(icon(name));
    b->setIconSize(QSize(size, size));
    b->setFixedSize(size + 14, size + 14);
    b->setToolTip(tipText);
    b->setAccessibleName(tipText.section('<', 0, 0).trimmed());
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QFrame* vline(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("vline");
    return f;
}

QLabel* label(const QString& english, Type type, const char* role) {
    const QString text = tx(english);
    auto* l = new QLabel(text);
    l->setFont(font(type));
    if (role) l->setProperty("role", role);
    return l;
}

QString tip(const QString& what, const QString& keys) {
    if (keys.isEmpty()) return tx(what);
    return QString("%1 (%2)").arg(tx(what), keys);
}

// EG Tessel, the EG apps' own typeface, is built in: the static, hinted weights Freepad uses (Regular, Italic,
// SemiBold, Bold). Loaded once, before the first text; without them (a build without assets/fonts) Segoe UI, but not
// "Segoe UI Variable": finding its optical sizes doubles the time the app takes to start.
QString family() {
    static const QString f = [] {
        int ok = 0;
        for (const char* s : {"Regular", "Italic", "SemiBold", "Bold"}) {
            QFile file(QStringLiteral(":/fonts/EGTessel-%1.ttf").arg(QLatin1String(s)));
            if (file.open(QIODevice::ReadOnly) && QFontDatabase::addApplicationFontFromData(file.readAll()) >= 0) ++ok;
        }
        return ok == 4 ? QStringLiteral("EG Tessel") : QStringLiteral("Segoe UI");
    }();
    return f;
}

QFont font(Type type) {
    const QString base = family();
    QFont f(base);
    const bool own = access::opt().uiFont && !access::opt().readingFont.isEmpty();
    if (own) f.setFamily(access::opt().readingFont);
    auto set = [&](int px, QFont::Weight w) {
        // both keep their semibold under a family of its own name, as Windows' older font menus want
        if (w == QFont::DemiBold && !own) f.setFamily(base + (base == "Segoe UI" ? " Semibold" : " SemiBold"));
        f.setPixelSize(px);
        f.setWeight(w);
    };
    switch (type) {
    case Type::Caption: set(11, QFont::Normal); break;
    case Type::Body: set(13, QFont::Normal); break;
    case Type::Strong: set(13, QFont::DemiBold); break;
    case Type::Subtitle: set(15, QFont::DemiBold); break;
    case Type::Title: set(20, QFont::DemiBold); break;
    case Type::Display: set(30, QFont::DemiBold); break;
    }
    // Chinese and Japanese share most characters but draw them differently, and Windows' font for one lacks some of
    // the other's. Left to choose, Qt takes the font of Windows' own language, and a Chinese screen gets some
    // characters in a Japanese font. The language Keepsake speaks names its font, next after EG Tessel.
    static QString cjkFor = QStringLiteral("-"), cjk;
    if (const QString lang = i18n::current(); lang != cjkFor) {
        cjkFor = lang;
        const char* want = lang == u"ja"           ? "Yu Gothic UI"
                           : lang == u"zh-Hant"    ? "Microsoft JhengHei UI"
                           : lang.startsWith(u"zh") ? "Microsoft YaHei UI"
                           : lang == u"ko"         ? "Malgun Gothic"
                                                   : nullptr;
        cjk = want && QFontInfo(QFont(QString::fromLatin1(want))).family() == QLatin1String(want) ? QString::fromLatin1(want) : QString();
    }
    if (!cjk.isEmpty()) f.setFamilies({f.family(), cjk});
    return f;
}

QString monoFamily() {
    // asking for one family at a time: listing all installed fonts takes half a second
    static const QString fam = [] {
        for (const char* f : {"Cascadia Mono", "Consolas"}) {
            const QString name = QString::fromLatin1(f);
            if (QFontInfo(QFont(name)).family() == name) return name;
        }
        return QStringLiteral("Courier New");
    }();
    return fam;
}

bool motion() { return access::motion(); }

void roundPopup(QWidget* w) {
    const HWND h = reinterpret_cast<HWND>(w->winId());
    const int round = w->inherits("QTipLabel") ? 3 : 2;  // DWMWCP_ROUNDSMALL, DWMWCP_ROUND
    DwmSetWindowAttribute(h, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
    const COLORREF c = RGB(tok.border.red(), tok.border.green(), tok.border.blue());
    DwmSetWindowAttribute(h, 34 /* DWMWA_BORDER_COLOR */, &c, sizeof(c));
}

// ---------------------------------------------------------------- stylesheet
static const char* STYLESHEET = R"CSS(
* { outline: none; }
QMainWindow, QDialog { background: @window; }
QWidget { color: @text; }
QToolTip { background: @raised; color: @text; border: none; padding: 6px 8px; }
QMenuBar { background: @window; border: none; padding: 1px 6px; }
QMenuBar::item { padding: 5px 10px; background: transparent; border-radius: 5px; color: @text2; }
QMenuBar::item:selected { background: @hover; color: @text; }
QMenu { background: @raised; border: none; padding: 5px; }
QMenu::item { padding: 7px 28px 7px 12px; border-radius: 5px; margin: 0 1px; }
QMenu::item:selected { background: @accentSoft; color: @text; }
QMenu::item:disabled { color: @text3; background: transparent; }
QMenu::separator { height: 1px; background: @line; margin: 5px 6px; }
QMenu::icon { padding-left: 8px; }
QMenu::indicator { width: 14px; height: 14px; padding-left: 8px; }
QToolButton { border: none; border-radius: 6px; padding: 0; background: transparent; }
QToolButton:hover { background: @fxHover; }
QToolButton:pressed { background: @fxPressed; }
QToolButton:checked { background: @fxChecked; color: @accentText; }
QToolButton:disabled { color: @text3; }
QToolButton::menu-indicator { image: none; width: 0; }
QToolButton[kind="text"] { padding: 4px 10px; color: @text2; }
QToolButton[kind="text"]:hover { color: @text; }
QToolButton[kind="text"]:checked { color: @accentText; }
QPushButton { background: @raised; border: 1px solid @border; border-radius: 6px; padding: 5px 14px; min-height: 18px; }
QPushButton:hover { background: @fxRaised; }
QPushButton:pressed { background: @raised; color: @text2; }
QPushButton:focus { border-color: @accent; }
QPushButton[accent="true"] { background: @accent; color: @onAccent; border: 1px solid @accent; font-weight: 600; }
QPushButton[accent="true"]:hover { background: @fxAccent; border-color: @fxAccent; }
QPushButton[accent="true"]:disabled { background: @raised; color: @text3; border-color: @border; }
QPushButton[iconOnly="true"] { padding: 5px 6px; }
QPushButton[kind="ghost"] { background: transparent; border-color: transparent; color: @text2; }
QPushButton[kind="ghost"]:hover { background: @fxHover; color: @text; }
QPushButton[kind="link"] { background: transparent; border: none; color: @accentText; padding: 2px 0; text-align: left; }
QPushButton[kind="link"]:hover { text-decoration: underline; }
QPushButton[kind="heading"] { background: transparent; border: none; color: @text2; padding: 2px 2px; text-align: left; }
QPushButton[kind="heading"]:hover { color: @accentText; }
QPushButton:disabled { color: @text3; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit {
    background: @field; border: 1px solid @border; border-radius: 6px; padding: 4px 8px;
    selection-background-color: @selection; selection-color: @text;
}
QLineEdit:hover, QSpinBox:hover, QComboBox:hover { border-color: @borderHover; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QComboBox:on { border-color: @fxFocus; }
QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { color: @text3; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox::down-arrow { image: url(:/ui/down-@mode.png); width: 10px; height: 10px; }
QComboBox QAbstractItemView { background: @raised; border: none; padding: 4px; outline: none; selection-background-color: @accentSoft; selection-color: @text; }
QComboBox QAbstractItemView::item { min-height: 26px; border-radius: 5px; padding: 0 8px; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::down-button { width: 0; border: none; }
QSlider::groove:horizontal { height: 4px; background: @track; border-radius: 2px; }
QSlider::sub-page:horizontal { background: @accent; border-radius: 2px; }
QSlider::handle:horizontal { background: @knob; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::handle:horizontal:hover { background: @knobHover; }
QSlider::sub-page:horizontal:disabled { background: @text3; }
QSplitter::handle { background: @line; }
QSplitter::handle:horizontal { width: 1px; }
QSplitter::handle:vertical { height: 1px; }
QSplitter::handle:hover { background: @accent; }
QScrollBar:horizontal { height: 12px; background: transparent; margin: 0; }
QScrollBar:vertical { width: 12px; background: transparent; margin: 0; }
QScrollBar::handle { background: @scroll; border-radius: 3px; min-width: 28px; min-height: 28px; margin: 3px; }
QScrollBar::handle:hover { background: @scrollHover; border-radius: 4px; margin: 2px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QAbstractScrollArea::corner { background: transparent; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator, QAbstractItemView::indicator { width: 16px; height: 16px; border: 1px solid @text3; border-radius: 4px; background: @field; }
QCheckBox::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked, QAbstractItemView::indicator:checked { background: @accent; border: 1px solid @accent; image: url(:/ui/check-@mode.png); }
QLabel { background: transparent; }
QLabel[role="dim"], QLabel[role="panelTitle"] { color: @text2; }
QLabel[role="hint"] { color: @text3; }
QLabel[role="accent"] { color: @accentText; }
QTreeView, QListView { background: transparent; border: none; outline: none; }
QListView { show-decoration-selected: 1; }
QTreeView { show-decoration-selected: 0; }
QTreeView::item, QListView::item { min-height: 26px; border-radius: 5px; padding-left: 2px; color: @text; }
QListView::item:hover { background: @hover; }
QListView::item:selected { background: @accentSoft; color: @text; }
QTreeView::item:hover, QTreeView::item:selected { background: transparent; }
QTreeView::branch, QTreeView::branch:selected, QTreeView::branch:hover { background: transparent; }
QTableView { background: @editor; alternate-background-color: @panel; color: @text; border: none; outline: none; gridline-color: @line; selection-background-color: @accentSoft; selection-color: @text; }
QTableView::item { padding: 3px 6px; }
QHeaderView { background: @panel; border: none; }
QHeaderView::section { background: @panel; color: @text2; border: none; border-right: 1px solid @line; border-bottom: 1px solid @line; padding: 6px 8px; }
QHeaderView::section:vertical { color: @text3; padding: 3px 8px; }
QTableCornerButton::section { background: @panel; border: none; border-right: 1px solid @line; border-bottom: 1px solid @line; }
QScrollArea { background: transparent; border: none; }

QWidget#titleBar, QWidget#menuRow { background: @window; }
QTextBrowser#markdownView { background: @editor; border: none; border-left: 1px solid @line; }
QToolButton#chip { background: @raised; color: @text2; border: 1px solid @border; border-radius: 11px; padding: 1px 9px; }
QToolButton#chip:hover { color: @text; }
QToolButton#chip:checked { background: @accentSoft; color: @accentText; border-color: @accent; }
QWidget#lockScreen { background: @editor; }
QTabBar#tabs { background: transparent; border: none; }
QTabBar#tabs::tab { background: transparent; color: @text2; padding: 0 4px 0 10px; margin: 6px 2px 5px 2px; height: 31px; border-radius: 7px; min-width: 40px; max-width: 210px; }
QTabBar#tabs::tab:hover { background: @fxHover; color: @text; }
QTabBar#tabs::tab:selected { background: @fxTab; color: @text; }
QTabBar#tabs[plain="true"]::tab:selected { background: @tabActive; }
QTabBar#tabs::scroller { width: 24px; }
QTabBar#tabs QToolButton { background: @window; border-radius: 5px; }
QTabBar#tabs QToolButton::left-arrow { image: url(:/ui/left-@mode.png); width: 10px; height: 10px; }
QTabBar#tabs QToolButton::right-arrow { image: url(:/ui/right-@mode.png); width: 10px; height: 10px; }
QTabBar#tabs QToolButton:hover { background: @raised; }
QTabBar#tabs QToolButton#tabClose { background: transparent; }
QTabBar#tabs QToolButton#tabClose:hover { background: @fxPressed; }
QToolButton#caption { border-radius: 0; }
QToolButton#caption:hover, QToolButton#caption[hot="true"] { background: @fxHover; }
QToolButton#captionClose { border-radius: 0; }
QToolButton#captionClose:hover { background: @fxClose; }
QFrame#pane { border: none; }
QFrame#pane[split="true"] { border-top: 2px solid @window; }
QFrame#pane[active="true"] { border-top: 2px solid @accent; }
QLabel#throughNote { background: @accent; color: @onAccent; border-radius: 12px; padding: 4px 14px; font-weight: 600; }
QWidget#rail { background: @window; border-right: 1px solid @line; }
QWidget#rail QToolButton { border-radius: 8px; }
QWidget#sidebar { background: @panel; }
QWidget#bottomPanel { background: @panel; border-top: 1px solid @line; }
QWidget#codeBar { background: @editor; border-bottom: 1px solid @line; }
QWidget#findBar { background: @raised; border: 1px solid @border; border-radius: 10px; }
QToolButton#crumb { color: @text2; padding: 2px 5px; border-radius: 4px; }
QToolButton#crumb:hover { color: @text; }
QToolButton#runButton { color: @text; padding: 0 10px; border-radius: 6px; }
QToolButton#runButton:hover { background: @fxChecked; }
QToolButton#panelTab { color: @text2; padding: 0 10px; border-radius: 6px; }
QToolButton#panelTab:hover { color: @text; }
QToolButton#panelTab:checked { color: @text; background: @fxHover; }
QStatusBar { background: @window; color: @text2; border-top: 1px solid @line; }
QStatusBar::item { border: none; }
QToolButton#statusButton { color: @text2; padding: 2px 8px; border-radius: 4px; }
QToolButton#statusButton:hover { color: @text; background: @fxHover; }
QPlainTextEdit#editor { background: @editor; border: none; border-radius: 0; padding: 0; }
QWidget#layersPanel { background: @panel; border-left: 1px solid @line; }
QWidget#stripBody { background: transparent; }
QScrollArea#strip { background: transparent; border: none; }
QToolButton#stripMore { background: @raised; border-radius: 5px; }
QFrame#vline { background: @line; max-width: 1px; min-width: 1px; margin: 7px 4px; border: none; }
QFrame#hline { background: @line; max-height: 1px; min-height: 1px; border: none; }
QFrame#popup { background: @raised; border: none; }
QFrame#card { background: @panel; border: 1px solid @line; border-radius: 10px; }
QLabel#keyItem { background: @field; color: @text2; border: 1px solid @line; border-radius: 6px; padding: 6px 10px; }
QToolButton#segment { background: transparent; color: @text2; border-radius: 5px; padding: 0 10px; }
QToolButton#segment:hover { color: @text; }
QToolButton#segment:checked { background: @fxSeg; color: @text; }
QListView#palette { background: transparent; border: none; }
QListView#palette::item { min-height: 34px; border-radius: 6px; }
QLineEdit#paletteField { background: transparent; border: none; border-radius: 0; padding: 4px 4px; }
QListView#navList::item { min-height: 34px; border-radius: 7px; padding-left: 6px; }
QListView#navList { padding: 4px; }
QWidget#toolbar { background: @editor; }
QWidget#content { background: @editor; }
QListView#history { background: @editor; border: none; }
QWidget#detail { background: @panel; border-left: 1px solid @line; }
QPlainTextEdit#preview { background: @editor; border: 1px solid @line; border-radius: 8px; padding: 6px 8px; }
QLabel#previewImage { background: @editor; border: 1px solid @line; border-radius: 8px; }
QWidget#settingsNav { background: @panel; border-right: 1px solid @line; }
QWidget#settingsPage { background: @window; }
QWidget#statusBar { background: @window; border-top: 1px solid @line; }
QLabel#statusText { color: @text2; }
QLabel#statusText[role="warn"] { color: @warn; }
QToolButton#statusButton:checked { color: @accentText; background: @accentSoft; }
QToolButton#statusButton:disabled { color: @text3; }
QLabel[role="bad"] { color: @bad; }
QLabel[role="good"] { color: @good; }
QLabel[role="warn"] { color: @warn; }
QLabel#statusDot { border-radius: 4px; min-width: 8px; max-width: 8px; min-height: 8px; max-height: 8px; }
QLabel#statusDot[state="on"] { background: @good; }
QLabel#statusDot[state="off"] { background: @warn; }
QLabel#statusDot[state="locked"] { background: @text3; }
QWidget#listRow { background: transparent; }
QToolButton#chipX { border-radius: 4px; }
)CSS";

static QString override_;

static void restyle(QApplication& app) {
    QColor ac = accents().first().color;
    for (auto& a : accents())
        if (a.id == curAccent) ac = a.color;
    tok = build(override_.isEmpty() ? curTheme : override_, ac);
    app.styleHints()->setColorScheme(tok.dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);

    QPalette pal;
    auto put = [&](QPalette::ColorRole r, const QColor& c) { pal.setColor(r, c); };
    put(QPalette::Window, tok.window);
    put(QPalette::WindowText, tok.text);
    put(QPalette::Base, tok.editor);
    put(QPalette::AlternateBase, tok.panel);
    put(QPalette::ToolTipBase, tok.raised);
    put(QPalette::ToolTipText, tok.text);
    put(QPalette::Text, tok.text);
    put(QPalette::Button, tok.raised);
    put(QPalette::ButtonText, tok.text);
    put(QPalette::BrightText, Qt::white);
    put(QPalette::Highlight, blend(tok.editor, tok.accent, tok.dark ? .42 : .3));
    put(QPalette::HighlightedText, tok.text);
    put(QPalette::Link, tok.info);
    put(QPalette::PlaceholderText, tok.text3);
    put(QPalette::Accent, tok.accent);
    for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) pal.setColor(QPalette::Disabled, r, tok.text3);
    app.setPalette(pal);

    const auto& ac2 = access::opt();
    auto rgba = [](const QColor& c) {
        return QString("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alpha());
    };
    QVector<QPair<QString, QColor>> vars = {
        {"@window", tok.window}, {"@panel", tok.panel}, {"@raisedHover", blend(tok.raised, tok.text, .07)},
        {"@raised", tok.raised}, {"@editor", tok.editor}, {"@field", tok.field}, {"@line", tok.line},
        {"@borderHover", blend(tok.border, tok.text, .18)}, {"@border", tok.border}, {"@text2", tok.text2},
        {"@text3", tok.text3}, {"@text", tok.text}, {"@accentSoft", tok.accentSoft}, {"@accentHover", tok.accentHover},
        {"@accentText", tok.accentText}, {"@accent", tok.accent}, {"@onAccent", tok.onAccent}, {"@hover", tok.hover},
        {"@pressed", tok.pressed}, {"@tabActive", tok.dark ? blend(tok.window, Qt::white, .085) : QColor(Qt::white)},
        {"@selection", blend(tok.field, tok.accent, tok.dark ? .42 : .3)}, {"@track", blend(tok.panel, tok.text, .16)},
        {"@knobHover", tok.dark ? QColor(Qt::white) : tok.accentHover}, {"@knob", tok.dark ? QColor("#e6e6ea") : tok.accent},
        {"@scrollHover", alpha(tok.text, .34)}, {"@scroll", alpha(tok.text, .18)}, {"@segOn", blend(tok.field, tok.text, tok.dark ? .13 : .1)},
        {"@bad", tok.bad}, {"@good", tok.good}, {"@warn", tok.warn}};
    // with animations, what is pointed at, pressed or chosen is painted by motionfx
    const bool fx = motion::on();
    const QColor none(0, 0, 0, 0);
    vars << QPair<QString, QColor>{"@fxHover", fx ? none : tok.hover} << QPair<QString, QColor>{"@fxPressed", fx ? none : tok.pressed} << QPair<QString, QColor>{"@fxChecked", fx ? none : tok.accentSoft}
         << QPair<QString, QColor>{"@fxRaised", fx ? tok.raised : blend(tok.raised, tok.text, .07)} << QPair<QString, QColor>{"@fxAccent", fx ? tok.accent : tok.accentHover} << QPair<QString, QColor>{"@fxFocus", fx && !ac2.strongFocus ? tok.border : tok.accent}
         << QPair<QString, QColor>{"@fxTab", fx ? none : tok.dark ? blend(tok.window, Qt::white, .085) : QColor(Qt::white)} << QPair<QString, QColor>{"@fxClose", fx ? none : QColor("#c42b1c")}
         << QPair<QString, QColor>{"@fxSeg", fx ? none : blend(tok.field, tok.text, tok.dark ? .13 : .1)};
    // longer names first, so @text doesn't eat the start of @text2
    std::sort(vars.begin(), vars.end(), [](auto& a, auto& b) { return a.first.size() > b.first.size(); });
    QString css = QString::fromUtf8(STYLESHEET);
    if (highContrast())  // edges instead of shades
        css += "QMenu, QToolTip, QFrame#popup { border: 1px solid @border; } QToolButton:hover { border: 1px solid @border; } QToolButton:checked { border: 1px solid @accent; }"
               "QMenu::item:selected { border: 1px solid @accent; } QTabBar#tabs::tab:selected { border: 1px solid @accent; } QPushButton { border: 1px solid @border; }"
               "QSlider::groove:horizontal { background: @border; } QListView::item:selected { border: 1px solid @accent; } QScrollBar::handle { background: @border; }"
               "QToolButton#panelTab:checked, QToolButton#segment:checked { border: 1px solid @accent; }"
               // a button that can't be used yet must not look like one that can: its edge is dashed
               "QPushButton:disabled, QPushButton[accent=\"true\"]:disabled { border: 1px dashed @border; }";
    css += ac2.strongFocus ? QString("QToolButton:focus, QPushButton:focus, QCheckBox:focus, QListView:focus, QTreeView:focus, QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 3px solid @accent; }"
                                     "QTabBar#tabs::tab:focus { border: 2px solid @accent; } QSlider:focus { border: 2px solid @accent; border-radius: 4px; }")
                           : QString("QToolButton:focus { border: 1px solid @accent; } QSlider:focus { border: 1px solid @accent; border-radius: 4px; }");
    if (ac2.bigTargets)
        css += "QScrollBar:horizontal { height: 20px; } QScrollBar:vertical { width: 20px; } QScrollBar::handle { border-radius: 6px; min-width: 44px; min-height: 44px; }"
               "QSplitter::handle:horizontal { width: 7px; } QSplitter::handle:vertical { height: 7px; } QSlider::handle:horizontal { width: 22px; height: 22px; margin: -9px 0; border-radius: 11px; }"
               "QMenu::item { padding: 11px 34px 11px 16px; } QTreeView::item, QListView::item { min-height: 34px; } QCheckBox::indicator, QAbstractItemView::indicator { width: 22px; height: 22px; }";
    css.replace("@mode", tok.dark ? "dark" : "light");
    for (auto& [k, v] : vars) css.replace(k, v.alpha() == 255 ? v.name() : rgba(v));
    app.setStyleSheet(css);
    keepFonts();  // after the sheet, which gives lists, menus and tooltips Windows' own font again
}

void set(const QString& th, const QString& ac) {
    if (th == curTheme && ac == curAccent && tok.text.isValid()) return;
    curTheme = th;
    curAccent = ac;
    if (!qApp) return;
    restyle(*qApp);
    emit notifier()->changed();
}

void setOverride(const QString& id) {
    if (id == override_) return;
    override_ = id;
    if (!qApp || !tok.text.isValid()) return;
    restyle(*qApp);
    emit notifier()->changed();
}

bool highContrast() { return override_.startsWith("contrast") || curTheme.startsWith("contrast"); }

void refresh() {
    if (!qApp || !tok.text.isValid()) return;
    if (const QFont f = font(Type::Body); qApp->font() != f) {
        qApp->setStyleSheet({});  // with one in place, lists would forget the heights of their rows
        qApp->setFont(f);
    }
    restyle(*qApp);  // which gives lists, menus and tooltips the new family (keepFonts)
    for (auto* w : QApplication::allWidgets()) Polisher::reach(w);
    emit notifier()->changed();
}

void keepLabelsPlain(QApplication& app) {
    static QPointer<PlainLabels> guard;
    if (guard) return;
    guard = new PlainLabels(&app);
    app.installEventFilter(guard);
    for (QWidget* w : QApplication::allWidgets()) PlainLabels::make(w);
}

void apply(QApplication& app) {
    QApplication::setStyle("Fusion");
    app.setFont(font(Type::Body));
    keepLabelsPlain(app);
    app.installEventFilter(new Polisher(&app));
    motion::install();
    restyle(app);
}
}  // namespace theme
