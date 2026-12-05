// Settings, as a page of the window (the history comes back with Esc): what Keepsake does, what it keeps, how it
// keeps it safe, and how it looks. Every change counts at once; there is nothing to save.
#pragma once
#include <QHash>
#include <QStringList>
#include <QWidget>
#include <functional>

class History;
class KeyField;
class QKeySequence;
class QToolButton;
class Host;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class ToggleSwitch;

class SettingsPage : public QWidget {
    Q_OBJECT
public:
    enum Page { General, Keys, Kept, Privacy, Backups, Appearance, About };
    SettingsPage(History* history, Host* host, QWidget* parent = nullptr);
    void showPage(int page);
    int page() const;
    void refresh();  // after something changed elsewhere: the password, the shortcut
    void setUpdateText(const QString& text);  // what the last look for a new version found; empty: when it was
    void setUpdateOffer(const QString& version);  // a new version to install: its button instead of "Check now"; empty: none
    static void forgetHello();  // Windows Hello no longer opens it (the password changed, or was reset)
    void chooseLanguages();     // more languages for reading text on the screen
    void refreshRules();        // the person's rules for what they copy (rules.h)
    void editRule(int index);   // -1: a new one
    void setPassword() { choosePassword(); }  // the welcome's "Set a password…"
    void setUpBackups();        // a folder and a password for backups, then the first backup; off again if either is missing
    void refreshBackups();
    void setBackupProblem(const QString& why);  // the last backup failed: why; empty: it worked

signals:
    void changed();  // the window applies what it has to
    void message(const QString& text, const QString& icon);
    void messageWithAction(const QString& text, const QString& icon, const QString& action, const std::function<void()>& f);
    void clearRequested();
    void eraseAllRequested();
    void openSealedRequested(const QString& path);  // a history locked with an old password
    void checkRequested();  // look for a new version now
    void installRequested();  // the new version that was found
    void backupRequested();   // a backup now
    void restoreRequested();  // a backup chosen, and imported
    void reportRequested();   // "Report a problem"
    void whatsNewRequested(); // the note about what's new, on the history again
    void restartRequested();  // the language changed: Keepsake starts again, in the new one
    void back();

protected:
    void keyPressEvent(QKeyEvent* e) override;

private:
    QWidget* general();
    QWidget* keysPage();
    QWidget* kept();
    QWidget* privacy();
    QWidget* backups();
    void changeBackupPassword();
    // the password's key (slow on purpose: in a thread of its own), kept for this Windows account. done: whether it was
    void keepBackupKey(const QString& password, std::function<void(bool)> done);
    QWidget* appearance();
    QWidget* about();
    QWidget* scroll(QWidget* page);
    void saveAndApply();
    void choosePassword();
    void changePassword();
    void removePassword();
    void verify(const QString& title, const std::function<void(const QString&)>& then, const QString& error = {});
    // a list of apps (their .exe), with a way to add and remove them; usual: the password managers to add back
    bool chooseApps(QStringList* apps, const QString& title, const QString& text, const QStringList& usual = {});
    void refreshLanguages();
    void refreshSealed();
    QWidget* keyControl(const QString& id);  // the keys of one of keymap's actions, and a way back to its own
    void setKey(const QString& id, const QKeySequence& k);  // as the person pressed them: checked, and asked about
    bool applyKey(const QString& id, const QKeySequence& k, bool quiet = false);  // false: Windows didn't give them
    void resetAllKeys();
    void refreshKeys();
    void refreshPinKeys();  // the pinned items that have keys of their own (pinkeys.h)
    void setHello(bool on);

    History* history_;
    Host* host_;
    QListWidget* nav_;
    QStackedWidget* stack_;
    QLabel *privacySub_ = nullptr, *passwordText_ = nullptr, *appsText_ = nullptr, *plainText_ = nullptr;
    QPushButton *setPw_ = nullptr, *changePw_ = nullptr, *removePw_ = nullptr;
    QComboBox* lockAfter_ = nullptr;
    QHash<QString, KeyField*> keyFields_;
    QHash<QString, QToolButton*> keyResets_;
    QPushButton* resetKeys_ = nullptr;
    QLabel *keysText_ = nullptr, *trayText_ = nullptr;
    ToggleSwitch *lockWithWindows_ = nullptr, *eraseAfterTries_ = nullptr, *hello_ = nullptr;
    QLabel *helloText_ = nullptr, *updateText_ = nullptr;
    QPushButton* checkNow_ = nullptr;
    QString offered_;  // the version its button installs
    QLabel* languagesText_ = nullptr;
    QPushButton* addLanguage_ = nullptr;
    QStringList languages_;  // the ones Windows reads now
    bool adding_ = false;
    bool helloAvailable_ = false;
    QWidget* sealedBox_ = nullptr;
    QStringList sealedShown_;
    bool working_ = false;
    ToggleSwitch* backupOn_ = nullptr;
    QLabel *backupText_ = nullptr, *backupFolderText_ = nullptr, *backupLastText_ = nullptr;
    QPushButton *backupNow_ = nullptr, *backupFolder_ = nullptr, *backupPassword_ = nullptr;
    QComboBox *backupEvery_ = nullptr, *backupKeep_ = nullptr;
    QString backupProblem_;
    ToggleSwitch* winV_ = nullptr;
    QLabel* winVText_ = nullptr;
    QWidget* pinKeysBox_ = nullptr;
    QWidget* rulesBox_ = nullptr;
    QList<quint64> pinKeysShown_;
};
