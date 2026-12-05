// Watches the clipboard and keeps what is copied, as the person's settings allow; and puts things back on it.
#pragma once
#include <QObject>
#include <QTimer>
#include <functional>

#include "entry.h"
#include "rules.h"

class History;
class Host;

class Watcher : public QObject {
    Q_OBJECT
public:
    Watcher(Host* host, History* history, QObject* parent = nullptr);
    bool paused() const { return paused_; }
    void setPaused(bool on);
    void pauseFor(int minutes);  // and then recording goes on by itself; 0: until it's turned on again
    qint64 pausedUntil() const { return until_; }  // when it goes on by itself (ms since 1970); 0: it doesn't
    // onto the clipboard; done runs once it's there (pictures come from the disk first)
    void put(const EntryPtr& e, bool plain = false, std::function<void(bool)> done = {});
    bool putFiles(const QStringList& paths);  // files themselves, to paste in File Explorer or an upload box
    // while pictures of Keepsake are taken (--shots): the real clipboard is neither read nor written, whatever is
    // pressed or clicked in the windows meanwhile
    void setHandsOff(bool on) { handsOff_ = on; }

signals:
    void pausedChanged(bool on);  // also when the time it goes on by itself changed
    void kept(const EntryPtr& e);
    void left(const QString& why);  // something wasn't kept, and why

private:
    void look();
    void keepPicture(const QImage& img, const QString& source, const QString& exe, quint32 flags, const rules::Outcome& o);
    EntryPtr keep(const EntryPtr& e, const rules::Outcome& o, const QByteArray& png = {});
    static QString ruleSecret();  // why an item a rule hides is hidden, for "It looks like %1"
    Host* host_;
    History* history_;
    QTimer settle_, resume_;
    qint64 until_ = 0;
    quint32 seen_ = 0;
    int tries_ = 0;
    bool paused_ = false;
    bool handsOff_ = false;
};
