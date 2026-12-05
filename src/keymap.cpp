#include "keymap.h"

#include <QKeyEvent>

#include "i18n.h"
#include "settings.h"

namespace keymap {
namespace {
QKeyCombination plain(QKeyCombination c) {
    // the Enter of the number pad is Enter too; Shift+Tab arrives as Backtab
    Qt::Key k = c.key();
    if (k == Qt::Key_Enter) k = Qt::Key_Return;
    if (k == Qt::Key_Backtab) k = Qt::Key_Tab;
    return QKeyCombination(c.keyboardModifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier), k);
}

QKeyCombination first(const QKeySequence& k) { return k.isEmpty() ? QKeyCombination() : plain(k[0]); }

bool digit(Qt::Key k) { return k >= Qt::Key_1 && k <= Qt::Key_9; }

// the same key for both? "first" is nine keys: its keys with each of 1 to 9
bool clash(const QString& a, const QKeySequence& ka, const QString& b, const QKeySequence& kb) {
    if (ka.isEmpty() || kb.isEmpty()) return false;
    const QKeyCombination x = first(ka), y = first(kb);
    const bool fa = a == u"first", fb = b == u"first";
    if (fa && fb) return true;
    if (fa) return digit(y.key()) && y.keyboardModifiers() == x.keyboardModifiers();
    if (fb) return digit(x.key()) && x.keyboardModifiers() == y.keyboardModifiers();
    return x == y;
}

QString* anywhere(const QString& id) {
    Settings& s = settings();
    if (id == u"open") return &s.hotkey;
    if (id == u"screenText") return &s.textHotkey;
    if (id == u"next") return &s.nextHotkey;
    if (id == u"quick") return &s.quickHotkey;
    return nullptr;
}
}  // namespace

const QList<Action>& all() {
    static const QList<Action> list = {
        {"open", "Open Keepsake", "Press it in any app: Keepsake comes up with the search ready, and Enter pastes what you chose.", "Meta+Alt+V", Scope::Anywhere},
        {"quick", "Quick list at the text cursor", "The nine newest things you copied, right where you type. A number key pastes one, and typing searches them all.",
         "Meta+Alt+C", Scope::Anywhere},
        {"screenText", "Copy text from the screen", "Drag over any part of the screen, or click a window, and the text there is copied.", "Meta+Alt+S",
         Scope::Anywhere},
        {"next", "Paste the next one", "After “Paste one after another”, press it in any app for each next item.", "Meta+Alt+N", Scope::Anywhere},
        {"search", "Search", nullptr, "Ctrl+F", Scope::Window},
        {"paste", "Paste or copy the chosen item", nullptr, "Return", Scope::Window},
        {"plain", "The same, as plain text", nullptr, "Shift+Return", Scope::Window},
        {"first", "Paste or copy one of the first nine", "Press the keys with a number. Hold them to see the numbers.", "Ctrl+1", Scope::Window},
        {"edit", "Edit the text before pasting it", nullptr, "F2", Scope::Window},
        {"tags", "Tags", nullptr, "Ctrl+T", Scope::Window},
        {"name", "Name the chosen item", nullptr, "Ctrl+R", Scope::Window},
        {"snippet", "New snippet", nullptr, "Ctrl+N", Scope::Window},
        {"readText", "Copy the text in a picture", nullptr, "Ctrl+Shift+C", Scope::Window},
        {"pin", "Pin or unpin", nullptr, "Ctrl+P", Scope::Window},
        {"delete", "Delete", nullptr, "Del", Scope::Window},
        {"details", "Show or hide the details", nullptr, "Ctrl+D", Scope::Window},
        {"import", "Import", nullptr, "Ctrl+I", Scope::Window},
        {"export", "Export", nullptr, "Ctrl+E", Scope::Window},
        {"lock", "Lock", nullptr, "Ctrl+L", Scope::Window},
        {"settings", "Settings", nullptr, "Ctrl+,", Scope::Window},
        {"back", "Clear the search, or go back", nullptr, "Esc", Scope::Window},
        {"quit", "Quit Keepsake", nullptr, "Ctrl+Q", Scope::Window},
    };
    return list;
}

const Action* find(const QString& id) {
    for (const Action& a : all())
        if (id == QLatin1String(a.id)) return &a;
    return nullptr;
}

QKeySequence standard(const QString& id) {
    const Action* a = find(id);
    return a ? QKeySequence::fromString(QLatin1String(a->standard), QKeySequence::PortableText) : QKeySequence();
}

QKeySequence of(const QString& id) {
    if (const QString* s = anywhere(id)) return QKeySequence::fromString(*s, QKeySequence::PortableText);
    const auto it = settings().keys.constFind(id);
    if (it == settings().keys.constEnd()) return standard(id);
    return QKeySequence::fromString(*it, QKeySequence::PortableText);
}

void set(const QString& id, const QKeySequence& k) {
    const QString s = k.isEmpty() ? QString() : QKeySequence(first(k)).toString(QKeySequence::PortableText);
    if (QString* g = anywhere(id)) {
        *g = s;
        return;
    }
    if (!find(id)) return;
    if (!k.isEmpty() && first(k) == first(standard(id))) settings().keys.remove(id);
    else settings().keys.insert(id, s);
}

bool changed(const QString& id) {
    const QKeySequence now = of(id), was = standard(id);
    return now.isEmpty() != was.isEmpty() || first(now) != first(was);
}

QString text(const QKeySequence& k) {
    QString s = k.toString(QKeySequence::PortableText);
    s.replace(QLatin1String("Meta+"), QLatin1String("Win+"));
    s.replace(QLatin1String("Return"), QLatin1String("Enter"));
    return s;
}

QString text(const QString& id, const QKeySequence& k) {
    if (k.isEmpty()) return {};
    if (id != u"first") return text(k);
    return text(QKeySequence(QKeyCombination(first(k).keyboardModifiers(), Qt::Key_1))) + QStringLiteral("…9");
}

QString text(const QString& id) { return text(id, of(id)); }

bool matches(const QString& id, const QKeyEvent* e) {
    const QKeySequence k = of(id);
    if (k.isEmpty() || !e) return false;
    return plain(e->keyCombination()) == first(k);
}

Qt::KeyboardModifiers firstMods() {
    const QKeySequence k = of(QStringLiteral("first"));
    return k.isEmpty() ? Qt::NoModifier : first(k).keyboardModifiers();
}

Qt::Key firstHold() {
    const Qt::KeyboardModifiers m = firstMods();
    if (m & Qt::ControlModifier) return Qt::Key_Control;
    if (m & Qt::AltModifier) return Qt::Key_Alt;
    if (m & Qt::ShiftModifier) return Qt::Key_Shift;
    return Qt::Key_unknown;
}

QString problem(const QString& id, const QKeySequence& k) {
    const Action* a = find(id);
    if (!a || k.isEmpty()) return {};
    const QKeyCombination c = first(k);
    const Qt::Key key = c.key();
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    const bool ctrl = m & Qt::ControlModifier, alt = m & Qt::AltModifier, win = m & Qt::MetaModifier, shift = m & Qt::ShiftModifier;
    const QString name = text(k);
    // Windows' own, wherever they're pressed
    if ((alt && !ctrl && !win && (key == Qt::Key_F4 || key == Qt::Key_Tab || key == Qt::Key_Escape || key == Qt::Key_Space)) ||
        (ctrl && !alt && !win && key == Qt::Key_Escape) || (ctrl && alt && key == Qt::Key_Delete) || (win && !ctrl && !alt && !shift && key == Qt::Key_L))
        return tx("%1 belongs to Windows. Choose another.").arg(name);
    if (a->scope == Scope::Anywhere) return anywhereProblem(k);
    if (win) return tx("Keys with Win belong to Windows here. Use Ctrl or Alt.");
    if (id == u"first") {
        if (!ctrl && !alt) return tx("Use Ctrl or Alt with the numbers, so they can still be typed in the search.");
        return {};
    }
    if (ctrl && !alt) {
        const bool editing = (!shift && (key == Qt::Key_C || key == Qt::Key_V || key == Qt::Key_X || key == Qt::Key_A || key == Qt::Key_Z || key == Qt::Key_Y)) ||
                             (shift && key == Qt::Key_Z);
        if (editing) return tx("%1 copies, pastes or undoes in the search and the list. Choose another.").arg(name);
    }
    if (ctrl || alt || (key >= Qt::Key_F1 && key <= Qt::Key_F35)) return {};
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Escape:
    case Qt::Key_Delete:
    case Qt::Key_Insert:
    case Qt::Key_Pause:
        return {};
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_Tab:
    case Qt::Key_Backspace:
        return tx("%1 moves through the list or edits the search. Choose another.").arg(name);
    default: return tx("%1 types in the search. Use it with Ctrl or Alt.").arg(name);
    }
}

QString anywhereProblem(const QKeySequence& k) {
    if (k.isEmpty()) return {};
    const QKeyCombination c = first(k);
    const Qt::Key key = c.key();
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    const bool ctrl = m & Qt::ControlModifier, alt = m & Qt::AltModifier, win = m & Qt::MetaModifier, shift = m & Qt::ShiftModifier;
    const QString name = text(k);
    if ((alt && !ctrl && !win && (key == Qt::Key_F4 || key == Qt::Key_Tab || key == Qt::Key_Escape || key == Qt::Key_Space)) ||
        (ctrl && !alt && !win && key == Qt::Key_Escape) || (ctrl && alt && key == Qt::Key_Delete) || (win && !ctrl && !alt && !shift && key == Qt::Key_L))
        return tx("%1 belongs to Windows. Choose another.").arg(name);
    if (!ctrl && !alt && !win) return tx("Use it with Win, Ctrl or Alt, so it doesn't get in the way of typing in other apps.");
    const bool digit = key >= Qt::Key_0 && key <= Qt::Key_9;
    // Win with a number: the apps on the taskbar (with Alt, their jump lists; with Ctrl, their last window)
    if (win && digit) return tx("Windows opens the apps on the taskbar with %1. Choose another.").arg(name);
    // Win+Alt with these: the Game Bar's, and the recording it does
    if (win && alt && !ctrl && !shift &&
        (key == Qt::Key_B || key == Qt::Key_D || key == Qt::Key_G || key == Qt::Key_H || key == Qt::Key_K || key == Qt::Key_R || key == Qt::Key_T ||
         key == Qt::Key_Return || key == Qt::Key_Print || key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right))
        return tx("%1 belongs to Windows' Game Bar. Choose another.").arg(name);
    // Ctrl+Alt is AltGr on many keyboards: Ctrl+Alt+7 types { in German, Ctrl+Alt+E types €
    if (ctrl && alt && !win && (digit || key == Qt::Key_E || key == Qt::Key_Q))
        return tx("On many keyboards %1 types a character, like { or €. Choose another.").arg(name);
    return {};
}

QString owner(const QString& id, const QKeySequence& k) {
    for (const Action& a : all()) {
        const QString other = QLatin1String(a.id);
        if (other == id) continue;
        if (clash(id, k, other, of(other))) return other;
    }
    return {};
}
}  // namespace keymap
