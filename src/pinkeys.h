// Keys of their own for pinned items: pressed in any app, the item is pasted there at once, without anything opening.
// Kept in the settings by the item's number (no text of it); Windows hands the keys to Keepsake (Host). Unpinning or
// deleting the item takes its key away. Settings › Keys lists them, and the item's menu gives or changes one.
#pragma once
#include <QKeySequence>
#include <QList>
#include <QString>

class History;
class Host;

namespace pinkeys {
QKeySequence of(quint64 id);  // empty: none
QString text(quint64 id);     // as it's shown: "Ctrl+Shift+1"; empty: none
QList<quint64> all();         // the items that have one, oldest item first
// in words, why it can't be that key: Windows', one of Keepsake's own, or another pinned item's; empty: it can
QString problem(quint64 id, const QKeySequence& k);
// the item gets that key (empty: none), from Windows first: false when another app has it, and nothing changes
bool set(Host* host, quint64 id, const QKeySequence& k);
// the keys Windows hands over, as the history is now: those of pinned items that are there. An item that was
// unpinned loses its key; one that's gone keeps it only while its deletion can be undone (forget: not even then)
void sync(Host* host, const History& h, bool forget);
}  // namespace pinkeys
