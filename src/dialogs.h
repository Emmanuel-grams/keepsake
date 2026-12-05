// The few questions Keepsake asks, in the EG look: a title, one line of explanation, the fields, and the buttons on
// the right with the main one last.
#pragma once
#include <QDialog>
#include <QHash>
#include <QStringList>

#include "entry.h"
#include "vault.h"

class QBoxLayout;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class Segmented;

class Dialog : public QDialog {
    Q_OBJECT
public:
    Dialog(QWidget* parent, const QString& title, const QString& text);
    QBoxLayout* body() const { return body_; }
    QPushButton* addButton(const QString& text, bool main = false);
    void setError(const QString& text);  // under the fields, with an icon; empty hides it

protected:
    void showEvent(QShowEvent* e) override;

private:
    QBoxLayout *body_, *buttons_;
    QLabel *error_, *errorIcon_;
    QWidget* errorRow_;
};

// "Clear the history?" with the verb on the main button; true if it was chosen
bool confirm(QWidget* parent, const QString& title, const QString& text, const QString& verb);

// a password for something that has one; empty if the person went back. error: from the last try
QString askPassword(QWidget* parent, const QString& title, const QString& text, const QString& error = {});

// a new password, twice; empty if the person went back
QString newPassword(QWidget* parent, const QString& title, const QString& text, const QString& verb);

// what's wrong with a new password, in words: too short, or one of the passwords everybody tries first. Empty: nothing
QString passwordProblem(const QString& password);

// Forgot the password: a new one, and what becomes of the history that is locked with the old one. false: went back
struct ResetChoice {
    QString password;
    bool erase = false;  // false: kept, locked with the old password
};
bool askReset(QWidget* parent, ResetChoice* c);

struct ExportChoice {
    enum Format { EgClip, Json, Csv } format = EgClip;
    QList<EntryPtr> items;  // the ticked ones that go in, newest first (as in the history)
    vault::Lock lock = vault::Lock::Password;
    QString password;
    bool pictures = true;
};
// what to export, and how: the history's items, each with a tick box (ticked at first: these, or all when it's
// empty), what kind of file, and who can open it. false if the person went back
bool askExport(QWidget* parent, const QList<EntryPtr>& items, const QList<EntryPtr>& ticked, ExportChoice* c);

QLabel* strengthMeter(QLineEdit* field);  // bars and a word under a new password

// text, a link or a colour, changed before it's used: saved in its place, or as a new item beside it
enum class EditResult { Cancel, Save, SaveAsNew };
EditResult editText(QWidget* parent, QString* text);

// a snippet: its name, its text (a template if it has {fields}) and its tags. false: went back
bool editSnippet(QWidget* parent, const QString& title, QString* name, QString* text, QStringList* tags);

// an item's name, for search to find it by; empty takes it away. false: went back
bool askName(QWidget* parent, QString* name);

// the tags of one or more items, with the ones already in use to choose from. false: went back
bool askTags(QWidget* parent, const QStringList& current, const QStringList& all, QStringList* out);

// a template's fields, filled in before it's pasted or copied (verb: "Paste" or "Copy"). false: went back
bool fillTemplate(QWidget* parent, const QString& name, const QStringList& fields, QHash<QString, QString>* values, const QString& verb);
