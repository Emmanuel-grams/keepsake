// The design system: colour tokens, type scale, spacing, icons, motion. Everything visible takes its looks from here.
// The dark theme's base colours are EG Player's. Taken from Freepad, the reference implementation of the EG style.
#pragma once
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QVector>

class QApplication;
class QFrame;
class QLabel;
class QPainter;
class QPushButton;
class QToolButton;
class QWidget;

namespace theme {
struct Tokens {
    bool dark = true;
    QColor window;      // title bar, status bar
    QColor panel;       // side panels
    QColor raised;      // cards, pop-ups, fields' buttons
    QColor editor;      // where you write
    QColor field;       // inputs
    QColor line;        // hairlines between areas
    QColor border;      // around controls
    QColor text, text2, text3;  // primary, secondary, hints and disabled
    QColor accent, accentHover, onAccent, accentText;
    QColor accentSoft;  // selected rows and buttons
    QColor hover, pressed;
    QColor info, good, warn, bad;
    QColor shadow;
};

const Tokens& t();

struct ThemeInfo {
    QString id, name;
};
const QVector<ThemeInfo>& themes();
struct AccentInfo {
    QString id, name;
    QColor color;
};
const QVector<AccentInfo>& accents();
QString themeId();
QString accentId();
void set(const QString& theme, const QString& accent);  // live; everything repaints
void setOverride(const QString& theme);                 // high contrast, whatever was chosen
bool highContrast();
void refresh();                                         // after changes that aren't the theme's own
void apply(QApplication& app);
// every label and tooltip shows plain text unless it's made rich on purpose (apply() does this; for tests too)
void keepLabelsPlain(QApplication& app);

class Notifier : public QObject {
    Q_OBJECT
signals:
    void changed();
};
Notifier* notifier();

// ---- spacing (a 4-pixel grid), corners, control heights
inline constexpr int S1 = 4, S2 = 8, S3 = 12, S4 = 16, S6 = 24, S8 = 32;
inline constexpr int R_CONTROL = 6, R_CARD = 10, R_FLOAT = 12;
inline constexpr int H_CONTROL = 30, H_TITLE = 42, H_BAR = 38, H_STATUS = 27;

// ---- type scale
enum class Type { Caption, Body, Strong, Subtitle, Title, Display };
QFont font(Type t);
QString family();      // the interface's typeface: EG Tessel, built in; Segoe UI if it couldn't be loaded
QString monoFamily();

// ---- icons: drawn when needed, in the colour the state and theme ask for
enum class Tint { Auto, Dim, Accent, OnAccent, Good, Warn, Bad, Info };
QIcon icon(const QString& name, Tint tint = Tint::Auto);
void paintIcon(QPainter* p, const QRectF& r, const QString& name, const QColor& c);
QPixmap pixmap(const QString& name, int size, const QColor& c, double dpr = 1);
QIcon badged(const QIcon& i);  // with a mark: shown on the other side

QToolButton* iconButton(const QString& name, const QString& tip = {}, int size = 16, bool checkable = false, QWidget* parent = nullptr);
void setButtonIcon(QToolButton* b, const QString& name, Tint tint = Tint::Auto);
void balance(QLabel* l);  // a centred label's lines of nearly the same length: no word alone on the last one
void fitIcon(QPushButton* b);  // after a push button's words change: its icon's room beside them, or none without words
QFrame* vline(QWidget* parent = nullptr);
QLabel* label(const QString& text, Type type = Type::Body, const char* role = nullptr);  // role: "dim", "hint", "panelTitle"

QString tip(const QString& what, const QString& keys = {});  // a tooltip with its shortcut
QColor blend(const QColor& a, const QColor& b, double k);
QColor alpha(QColor c, double a);
double contrast(const QColor& a, const QColor& b);
bool motion();               // false when Windows' animations are switched off
void roundPopup(QWidget* w); // Windows 11's rounded corners for a pop-up window
}  // namespace theme
