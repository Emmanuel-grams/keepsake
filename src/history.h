// Everything that was copied, newest first. The list lives here, in memory, for the window; the disk is the business of
// a helper thread (the journal), so nothing the person does ever waits for it.
//
// On the disk it's a journal of encrypted records (vault.h): an item added, a picture, an item removed or changed. It is
// written anew, with a new key, when enough of it is about what was removed (and soon after any deletion, with "erase at
// once"), so what was deleted can't be read again even from the old places on the disk.
#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <functional>

#include "entry.h"
#include "vault.h"

class Journal;

class History : public QObject {
    Q_OBJECT
public:
    enum class State { Closed, Opening, Locked, Ready, Failed };
    explicit History(const QString& path, QObject* parent = nullptr);
    ~History() override;

    QString path() const { return path_; }
    State state() const { return state_; }
    vault::Lock lock() const { return lock_; }
    bool hasPassword() const { return vault::needsPassword(lock_); }
    QString problem() const { return problem_; }

    void open();                           // reads the file, or asks for its password (Locked)
    void unlock(const QString& password);  // → stateChanged() or unlockFailed()
    void unlockWithKey(const QByteArray& key);  // the password's key itself (from Windows Hello), the same way
    // the open history's password key, for Windows Hello to keep; empty without a password. done: in ctx's thread
    void passwordKey(QObject* ctx, std::function<void(const QByteArray&)> done);
    void startOver();                      // the file can't be read: it's put aside, and a new one begins
    // with a password: the list and the keys leave memory, and the password is needed again. What is copied meanwhile
    // waits, and goes in when it is unlocked
    void relock();
    int waiting() const { return int(waiting_.size()); }
    void setPassword(const QString& password, std::function<void(bool)> done);  // empty: the Windows account alone
    static vault::Lock passwordLock();  // how a password locks it: with the Windows account too, unless it's portable
    void checkPassword(const QString& password, QObject* ctx, std::function<void(bool)> done);  // is it the history's?

    // The password is forgotten: a new, empty history begins, locked with a new one (or with the Windows account alone,
    // if it's empty). The old history is either erased for good, or kept just as it is, locked with the old password:
    // only that password ever opens it again (sealed(), and the import of a file). Nothing about the reset unlocks it.
    void resetPassword(const QString& newPassword, bool eraseOld, std::function<void(bool)> done = {});
    QStringList sealed() const;                // histories kept locked with an old password, newest first
    static bool isSealed(const QString& path);  // one of those

    const QList<EntryPtr>& items() const { return items_; }
    EntryPtr find(quint64 id) const { return byId_.value(id); }
    int pinnedCount() const;

    // a new copy, with its picture's PNG if it is one; the same thing copied again goes to the top instead
    EntryPtr add(EntryPtr e, const QByteArray& png = {});
    void touch(const EntryPtr& e);  // copied from the history: to the top
    void setPinned(const QList<quint64>& ids, bool on);
    void reveal(quint64 id);        // a hidden item that was harmless after all
    // the text Windows read in a picture (picturereader.h), kept for search; forgetSeen: all of it goes
    void setSeen(quint64 id, const QString& text);
    void forgetSeen();

    // text, a link or a colour, changed by the person: its formatting goes, the rest stays
    void edit(quint64 id, const QString& text);
    void setTags(const QList<quint64>& ids, const QStringList& tags);  // in place of the ones they had
    void addTag(const QList<quint64>& ids, const QString& tag, bool on);
    QStringList allTags() const;   // every tag in use, most used first
    QStringList allApps() const;   // every app things came from, most used first

    // snippets: text kept on purpose, with a name, apart from the history (snippets.h)
    EntryPtr addSnippet(const QString& title, const QString& text, const QStringList& tags = {});
    void editSnippet(quint64 id, const QString& title, const QString& text);
    void setTitle(quint64 id, const QString& title);  // any item's name; empty: none
    // "Erase it later": at that time (ms since 1970), or once it's used; 0 and false: as the settings say
    void setForget(const QList<quint64>& ids, qint64 at, bool once);
    // it was pasted or copied from Keepsake: to the top, as touch(); and erased in a moment when it asked for that
    void used(const EntryPtr& e);

    // deleting is undoable for a few seconds: the items are gone from the list at once, from the disk when it is
    // committed (by itself, after the time for Undo)
    void remove(const QList<quint64>& ids);
    bool undoRemove();
    void commitRemovals();
    void clear(bool keepPinned);
    void applyLimits();

    struct Imported {
        int added = 0, same = 0;
        QList<quint64> ids;
    };
    Imported importItems(QList<EntryPtr> items, const QHash<quint64, QByteArray>& pictures);

    // done is called in this thread
    void picture(quint64 id, QObject* ctx, std::function<void(const QByteArray& png)> done);
    QByteArray pictureNow(quint64 id);  // waits for it: only where it's needed at once (a drag out of the list)
    void exportTo(const QString& file, vault::Lock lock, const QString& password, const QList<EntryPtr>& which, bool pictures, QObject* ctx,
                  std::function<void(vault::Status)> done);
    // locked with a password's key made before (a backup's): it opens with that password
    void exportTo(const QString& file, const vault::PasswordKey& key, const QList<EntryPtr>& which, bool pictures, QObject* ctx,
                  std::function<void(vault::Status)> done);
    void flush();  // before quitting: everything on the disk

signals:
    void stateChanged();
    void unlockFailed(const QString& why);
    void inserted(int at);
    void moved(int from, int to);
    void removed(const QList<quint64>& ids);
    void changed(quint64 id);
    void reset();
    void failed(const QString& why);

private:
    friend class Journal;
    void loaded(vault::Status s, vault::Lock lock, QList<EntryPtr> items, bool compactSoon);
    void write(const QByteArray& record);
    void writeChange(const EntryPtr& e);
    void writeUpdate(const EntryPtr& e);  // the whole item again, and the list told
    void compactLater();
    void compactNow(vault::Lock lock, const QString& password, std::function<void(bool)> done = {});
    void dropNow(const QList<quint64>& ids);  // without Undo
    void scheduleExpiry();
    void exportWith(const QString& file, vault::Lock lock, const QString& password, const vault::PasswordKey& key, const QList<EntryPtr>& which,
                    bool pictures, QObject* ctx, std::function<void(vault::Status)> done);
    int indexOf(quint64 id) const;
    qint64 newest() const;
    EntryPtr same(const EntryPtr& e) const;

    QString path_;
    State state_ = State::Closed;
    vault::Lock lock_ = vault::Lock::Account;
    QString problem_;
    QList<EntryPtr> items_;
    QHash<quint64, EntryPtr> byId_;
    QMultiHash<quint64, quint64> byHash_;
    quint64 nextId_ = 1;
    QList<QPair<EntryPtr, QByteArray>> waiting_;  // copied before the history could be read
    QList<EntryPtr> removing_;                    // deleted, until Undo is too late
    QTimer commit_, compact_, expiry_;
    QThread thread_;
    Journal* journal_ = nullptr;
};
