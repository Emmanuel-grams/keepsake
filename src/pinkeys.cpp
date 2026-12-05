#include "pinkeys.h"

#include "history.h"
#include "i18n.h"
#include "keymap.h"
#include "settings.h"
#include "winsys.h"

namespace pinkeys {
namespace {
QKeyCombination first(const QKeySequence& k) { return k.isEmpty() ? QKeyCombination() : k[0]; }
}  // namespace

QKeySequence of(quint64 id) {
    const QString s = settings().pinKeys.value(id);
    return s.isEmpty() ? QKeySequence() : QKeySequence::fromString(s, QKeySequence::PortableText);
}

QString text(quint64 id) {
    const QKeySequence k = of(id);
    return k.isEmpty() ? QString() : keymap::text(k);
}

QList<quint64> all() { return settings().pinKeys.keys(); }

QString problem(quint64 id, const QKeySequence& k) {
    if (k.isEmpty()) return {};
    if (const QString why = keymap::anywhereProblem(k); !why.isEmpty()) return why;
    const QString name = keymap::text(k);
    // Keepsake's own, anywhere or in its window (where a pinned item's key would never reach it)
    for (const keymap::Action& a : keymap::all())
        if (first(keymap::of(QLatin1String(a.id))) == first(k)) return tx("%1 is the key for “%2”. Choose another.").arg(name, tx(a.what));
    for (auto it = settings().pinKeys.cbegin(); it != settings().pinKeys.cend(); ++it)
        if (it.key() != id && first(QKeySequence::fromString(it.value(), QKeySequence::PortableText)) == first(k))
            return tx("%1 pastes another pinned item. Choose another.").arg(name);
    return {};
}

bool set(Host* host, quint64 id, const QKeySequence& k) {
    const QKeySequence before = of(id);
    if (!host->setPinHotkey(id, k)) {
        host->setPinHotkey(id, before);
        return false;
    }
    if (k.isEmpty()) settings().pinKeys.remove(id);
    else settings().pinKeys.insert(id, QKeySequence(first(k)).toString(QKeySequence::PortableText));
    settings().save();
    return true;
}

void sync(Host* host, const History& h, bool forget) {
    bool changed = false;
    const QMap<quint64, QString> keys = settings().pinKeys;
    for (auto it = keys.cbegin(); it != keys.cend(); ++it) {
        const EntryPtr e = h.find(it.key());
        const QKeySequence k = QKeySequence::fromString(it.value(), QKeySequence::PortableText);
        if (e && e->kept()) {  // pinned, or a snippet
            if (!host->pinHotkeys().contains(it.key()) || !host->pinHotkeyWorks(it.key())) host->setPinHotkey(it.key(), k);
            continue;
        }
        host->setPinHotkey(it.key(), {});
        if (e || forget) {  // unpinned, or gone for good
            settings().pinKeys.remove(it.key());
            changed = true;
        }
    }
    if (changed) settings().save();
}
}  // namespace pinkeys
