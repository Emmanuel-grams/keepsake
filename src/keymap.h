// Every key Keepsake listens to: what it does, its key out of the box, and what the person changed it to (kept in
// settings.ini). Five work anywhere in Windows (Windows hands them to Keepsake), and so do pinned items' own keys
// (pinkeys.h); the rest only in its window.
#pragma once
#include <QKeySequence>
#include <QList>
#include <QString>

class QKeyEvent;

namespace keymap {
enum class Scope { Anywhere, Window };
struct Action {
    const char* id;
    const char* what;      // in English: tx() it to show it
    const char* about;     // a line under it, or nullptr
    const char* standard;  // the key out of the box; "first" is pressed with a number, so it's those keys and 1
    Scope scope;
};
const QList<Action>& all();
const Action* find(const QString& id);

QKeySequence of(const QString& id);  // what it is now; empty: none
QKeySequence standard(const QString& id);
void set(const QString& id, const QKeySequence& k);  // into settings(); saving them is the caller's
bool changed(const QString& id);                     // isn't what it was out of the box
QString text(const QString& id);                     // "Ctrl+F", "Win+Alt+V", "Ctrl+1…9"; empty: none
QString text(const QKeySequence& k);                 // "Win+Alt+V"
QString text(const QString& id, const QKeySequence& k);  // k as id's keys would be: "Alt+1…9" for "first"
bool matches(const QString& id, const QKeyEvent* e);
Qt::KeyboardModifiers firstMods();  // what the first nine are pressed with, Ctrl out of the box
Qt::Key firstHold();                // the key that, held, shows their numbers

// in words, why it can't be that key (a key for typing, or one Windows keeps); empty: it can
QString problem(const QString& id, const QKeySequence& k);
// the other action that has that key already; empty: none
QString owner(const QString& id, const QKeySequence& k);
// for a key that works anywhere in Windows: why it can't be that one; empty: it can
QString anywhereProblem(const QKeySequence& k);
}  // namespace keymap
