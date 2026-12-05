#include "history.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <algorithm>
#include <memory>

#include "i18n.h"
#include "settings.h"
#include "version.h"

namespace {
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

QByteArray record(vault::Type t, const QByteArray& payload) {
    QByteArray r;
    r.reserve(payload.size() + 1);
    r.append(char(t));
    r.append(payload);
    return r;
}

QByteArray idBytes(quint64 id) {
    QByteArray b(8, 0);
    for (int i = 0; i < 8; ++i) b[i] = char((id >> (8 * i)) & 0xff);
    return b;
}

quint64 idOf(const QByteArray& b) {
    quint64 v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | quint8(b[i]);
    return v;
}

bool newerFirst(const EntryPtr& a, const EntryPtr& b) { return a->time != b->time ? a->time > b->time : a->id > b->id; }
}  // namespace

// ---------------------------------------------------------------- the journal: everything here runs in its own thread
class Journal : public QObject {
public:
    struct Loc {
        qint64 at = 0;
        quint64 index = 0;
    };
    QString path;
    std::unique_ptr<vault::File> file;
    QHash<quint64, Loc> pictures;
    QPointer<History> owner;

    void post(std::function<void(History*)> f) {
        QMetaObject::invokeMethod(owner, [o = owner, f] {
            if (o) f(o);
        }, Qt::QueuedConnection);
    }

    void fail(const QString& why) {
        post([why](History* h) { emit h->failed(why); });
    }

    bool create(vault::Lock lock, const QString& password) {
        QSaveFile out(path);
        auto nf = std::make_unique<vault::File>();
        if (!out.open(QIODevice::WriteOnly) || nf->create(&out, vault::Purpose::History, lock, password) != vault::Status::Ok || !out.commit())
            return false;
        if (!nf->adopt(path)) return false;
        file = std::move(nf);
        pictures.clear();
        return true;
    }

    void open(const QString& password, const QByteArray& key = {}) {
        vault::Header head;
        const vault::Status peeked = vault::File::peek(path, &head);
        if (peeked == vault::Status::Missing) {
            const bool ok = create(vault::Lock::Account, {});
            post([ok](History* h) { h->loaded(ok ? vault::Status::Ok : vault::Status::CantWrite, vault::Lock::Account, {}, false); });
            return;
        }
        if (peeked != vault::Status::Ok) {
            post([peeked](History* h) { h->loaded(peeked, vault::Lock::Account, {}, false); });
            return;
        }
        if (vault::needsPassword(head.lock) && password.isEmpty() && key.isEmpty()) {
            post([lock = head.lock](History* h) { h->loaded(vault::Status::NeedPassword, lock, {}, false); });
            return;
        }
        auto f = std::make_unique<vault::File>();
        const vault::Status s = f->open(path, password, true, key);
        if (s != vault::Status::Ok) {
            post([s, lock = head.lock](History* h) { h->loaded(s, lock, {}, false); });
            return;
        }
        QHash<quint64, EntryPtr> map;
        pictures.clear();
        QByteArray plain;
        qint64 at = 0;
        quint64 index = 0, records = 0;
        while (f->next(&plain, &at, &index)) {
            ++records;
            if (plain.isEmpty()) continue;
            const auto type = vault::Type(quint8(plain[0]));
            const QByteArray body = plain.mid(1);
            switch (type) {
            case vault::Add:
                if (EntryPtr e = Entry::load(body)) map.insert(e->id, e);
                break;
            case vault::Picture:
                if (body.size() >= 8) pictures.insert(idOf(body), {at, index});
                break;
            case vault::Remove: {
                QDataStream d(body);
                QList<quint64> ids;
                d >> ids;
                for (quint64 id : std::as_const(ids)) {
                    map.remove(id);
                    pictures.remove(id);
                }
                break;
            }
            case vault::Change: {
                QDataStream d(body);
                quint64 id = 0;
                quint32 flags = 0;
                qint64 time = 0;
                qint32 uses = 0;
                d >> id >> flags >> time >> uses;
                if (EntryPtr e = map.value(id)) {
                    e->flags = flags;
                    e->time = time;
                    e->uses = uses;
                }
                break;
            }
            case vault::Update:
                // the item as it is now: edited, tagged, renamed. Only for one that is still there
                if (EntryPtr e = Entry::load(body); e && map.contains(e->id)) map.insert(e->id, e);
                break;
            case vault::Info: break;
            }
            crypto::wipe(plain);
        }
        bool cut = false;
        if (f->damaged()) {
            // keep what can't be read, in case it's worth something to somebody, then go on from the last good record
            const QString aside = QFileInfo(path).absolutePath() + "/history.damaged-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".egvault";
            QFile::copy(path, aside);
            cut = f->cutAfterGood();
        }
        file = std::move(f);
        QList<EntryPtr> items = map.values();
        std::sort(items.begin(), items.end(), newerFirst);
        bool compact = records > quint64(2 * (items.size() + pictures.size()) + 64);
        // written by an older Keepsake (one layer, PBKDF2): written anew at once, with both layers and Argon2id
        if (file->outdated()) {
            QList<QByteArray> entries;
            QList<quint64> pics;
            for (auto it = items.crbegin(); it != items.crend(); ++it) {
                entries << (*it)->save();
                if ((*it)->kind == Kind::Picture) pics << (*it)->id;
            }
            if (rewrite(entries, pics, head.lock, vault::needsPassword(head.lock) ? password : QString())) compact = false;
        }
        post([items, lock = head.lock, compact, cut](History* h) {
            h->loaded(vault::Status::Ok, lock, items, compact);
            if (cut) emit h->failed(tx("Part of the history couldn't be read. A copy of the file was put aside."));
        });
    }

    void write(const QByteArray& rec, quint64 pictureOf = 0) {
        if (!file) return;
        qint64 at = 0;
        quint64 index = 0;
        if (!file->append(rec, &at, &index)) {
            fail(vault::describe(vault::Status::CantWrite));
            return;
        }
        if (pictureOf) pictures.insert(pictureOf, {at, index});
        // on the disk for good straight after: once for what came together (an import of thousands), not once each
        if (!flushing) {
            flushing = true;
            QMetaObject::invokeMethod(this, [this] {
                flushing = false;
                if (file && !file->flush()) fail(vault::describe(vault::Status::CantWrite));
            }, Qt::QueuedConnection);
        }
    }
    bool flushing = false;

    QByteArray readPicture(quint64 id) {
        const auto it = pictures.constFind(id);
        if (!file || it == pictures.constEnd()) return {};
        QByteArray plain;
        if (!file->readAt(it->at, it->index, &plain) || plain.size() < 9) return {};
        return plain.mid(9);  // the type and the id come first
    }

    // the history written anew, with a new key: what was deleted is gone, also from where the old file was
    bool rewrite(const QList<QByteArray>& entries, const QList<quint64>& withPictures, vault::Lock lock, const QString& password) {
        if (!file) return false;
        QSaveFile out(path);
        auto nf = std::make_unique<vault::File>();
        if (!out.open(QIODevice::WriteOnly) || nf->create(&out, vault::Purpose::History, lock, password, file.get()) != vault::Status::Ok) return false;
        QHash<quint64, Loc> moved;
        for (const QByteArray& e : entries)
            if (!nf->append(record(vault::Add, e))) return false;
        for (quint64 id : withPictures) {
            const auto it = pictures.constFind(id);
            QByteArray plain;
            if (it == pictures.constEnd() || !file->readAt(it->at, it->index, &plain)) continue;
            Loc l;
            if (!nf->append(plain, &l.at, &l.index)) return false;
            crypto::wipe(plain);
            moved.insert(id, l);
        }
        file->release();  // Windows won't replace a file that is open
        if (!out.commit()) {
            file->adopt(path);
            return false;
        }
        if (!nf->adopt(path)) {
            fail(vault::describe(vault::Status::CantRead));
            return false;
        }
        file = std::move(nf);
        pictures = moved;
        return true;
    }

    vault::Status exportFile(const QString& to, vault::Lock lock, const QString& password, const vault::PasswordKey& key, const QList<QByteArray>& entries,
                             const QList<quint64>& withPictures) {
        QSaveFile out(to);
        vault::File nf;
        if (!out.open(QIODevice::WriteOnly)) return vault::Status::CantWrite;
        const vault::Status s = key.valid() ? nf.create(&out, vault::Purpose::Export, key) : nf.create(&out, vault::Purpose::Export, lock, password);
        if (s != vault::Status::Ok) return s;
        QByteArray info;
        {
            QDataStream d(&info, QIODevice::WriteOnly);
            d.setVersion(QDataStream::Qt_6_5);
            d << now() << QStringLiteral("Keepsake " EGCLIP_VERSION) << qint32(entries.size());
        }
        if (!nf.append(record(vault::Info, info))) return vault::Status::CantWrite;
        for (const QByteArray& e : entries)
            if (!nf.append(record(vault::Add, e))) return vault::Status::CantWrite;
        for (quint64 id : withPictures) {
            const auto it = pictures.constFind(id);
            QByteArray plain;
            if (it == pictures.constEnd() || !file || !file->readAt(it->at, it->index, &plain)) continue;
            if (!nf.append(plain)) return vault::Status::CantWrite;
            crypto::wipe(plain);
        }
        return out.commit() ? vault::Status::Ok : vault::Status::CantWrite;
    }
};

// ---------------------------------------------------------------- the history, in the window's thread
History::History(const QString& path, QObject* parent) : QObject(parent), path_(path) {
    journal_ = new Journal;
    journal_->path = path;
    journal_->owner = this;
    journal_->moveToThread(&thread_);
    thread_.setObjectName("journal");
    thread_.start(QThread::LowPriority);
    commit_.setSingleShot(true);
    connect(&commit_, &QTimer::timeout, this, &History::commitRemovals);
    compact_.setSingleShot(true);
    connect(&compact_, &QTimer::timeout, this, [this] { compactNow(lock_, {}); });
    expiry_.setSingleShot(true);
    connect(&expiry_, &QTimer::timeout, this, &History::applyLimits);
}

History::~History() {
    flush();
    thread_.quit();
    thread_.wait();
    delete journal_;
}

void History::open() {
    state_ = State::Opening;
    emit stateChanged();
    QMetaObject::invokeMethod(journal_, [j = journal_] { j->open({}); }, Qt::QueuedConnection);
}

void History::unlock(const QString& password) {
    QMetaObject::invokeMethod(journal_, [j = journal_, password] { j->open(password); }, Qt::QueuedConnection);
}

void History::unlockWithKey(const QByteArray& key) {
    QMetaObject::invokeMethod(journal_, [j = journal_, key] { j->open({}, key); }, Qt::QueuedConnection);
}

void History::passwordKey(QObject* ctx, std::function<void(const QByteArray&)> done) {
    QPointer<QObject> c(ctx);
    QMetaObject::invokeMethod(journal_, [j = journal_, c, done] {
        const QByteArray k = j->file ? j->file->kek() : QByteArray();
        QMetaObject::invokeMethod(qApp, [c, done, k] {
            if (c) done(k);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void History::startOver() {
    QMetaObject::invokeMethod(journal_, [j = journal_] {
        const QString aside = QFileInfo(j->path).absolutePath() + "/history.unreadable-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".egvault";
        QFile::rename(j->path, aside);
        j->open({});
    }, Qt::QueuedConnection);
}

static QString sealedName(const QString& path) {
    const QString base = QFileInfo(path).absolutePath() + "/history.locked-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QString name = base + ".egvault";
    for (int i = 2; QFile::exists(name); ++i) name = base + QStringLiteral("-%1.egvault").arg(i);
    return name;
}

void History::resetPassword(const QString& password, bool eraseOld, std::function<void(bool)> done) {
    if (state_ == State::Ready) flush();
    commit_.stop();
    compact_.stop();
    expiry_.stop();
    for (const EntryPtr& e : std::as_const(items_)) e->forget();
    items_.clear();
    byId_.clear();
    byHash_.clear();
    removing_.clear();
    const vault::Lock was = lock_;
    state_ = State::Opening;
    emit reset();
    emit stateChanged();
    QMetaObject::invokeMethod(journal_, [j = journal_, password, eraseOld, was, done] {
        j->file.reset();
        j->pictures.clear();
        if (QFile::exists(j->path)) {
            if (eraseOld) {
                vault::erase(j->path);  // its content is noise now, even if the name stays: the new one replaces it
            } else if (!QFile::rename(j->path, sealedName(j->path))) {
                // it can't be put aside: it stays, locked as it was, and nothing new begins over it
                j->post([was, done](History* h) {
                    h->loaded(vault::Status::NeedPassword, was, {}, false);
                    if (done) done(false);
                });
                return;
            }
        }
        const vault::Lock lock = password.isEmpty() ? vault::Lock::Account : History::passwordLock();
        const bool made = j->create(lock, password);
        j->post([made, lock, done](History* h) {
            h->loaded(made ? vault::Status::Ok : vault::Status::CantWrite, lock, {}, false);
            if (done) done(made);
        });
    }, Qt::QueuedConnection);
}

QStringList History::sealed() const {
    QStringList r;
    const QDir d(QFileInfo(path_).absolutePath());
    for (const QFileInfo& f : d.entryInfoList({"history.locked-*.egvault", "history.unreadable-*.egvault"}, QDir::Files, QDir::Time)) r << f.absoluteFilePath();
    return r;
}

bool History::isSealed(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    return name.endsWith(".egvault") && (name.startsWith("history.locked-") || name.startsWith("history.unreadable-"));
}

void History::relock() {
    if (state_ != State::Ready || !hasPassword()) return;
    flush();
    commit_.stop();
    compact_.stop();
    expiry_.stop();
    // what was in memory is overwritten, as far as it is only ours, before it is let go
    for (const EntryPtr& e : std::as_const(items_)) e->forget();
    for (const EntryPtr& e : std::as_const(removing_)) e->forget();
    items_.clear();
    byId_.clear();
    byHash_.clear();
    removing_.clear();
    state_ = State::Locked;
    QMetaObject::invokeMethod(journal_, [j = journal_] {
        j->file.reset();
        j->pictures.clear();
    }, Qt::QueuedConnection);
    emit reset();
    emit stateChanged();
}

void History::loaded(vault::Status s, vault::Lock lock, QList<EntryPtr> items, bool compactSoon) {
    lock_ = lock;
    if (s == vault::Status::NeedPassword) {
        state_ = State::Locked;
        emit stateChanged();
        return;
    }
    if (s == vault::Status::WrongPassword) {
        emit unlockFailed(vault::describe(s));
        return;
    }
    if (s != vault::Status::Ok) {
        problem_ = vault::describe(s);
        state_ = State::Failed;
        emit stateChanged();
        return;
    }
    items_ = std::move(items);
    byId_.clear();
    byHash_.clear();
    nextId_ = 1;
    for (const EntryPtr& e : std::as_const(items_)) {
        byId_.insert(e->id, e);
        byHash_.insert(e->hash, e->id);
        nextId_ = qMax(nextId_, e->id + 1);
    }
    state_ = State::Ready;
    emit reset();
    emit stateChanged();
    const auto waiting = std::exchange(waiting_, {});
    for (const auto& [e, png] : waiting) add(e, png);
    applyLimits();
    if (compactSoon) compactLater();
}

void History::write(const QByteArray& rec) {
    QMetaObject::invokeMethod(journal_, [j = journal_, rec] { j->write(rec); }, Qt::QueuedConnection);
}

void History::writeUpdate(const EntryPtr& e) {
    write(record(vault::Update, e->save()));
    emit changed(e->id);
}

void History::writeChange(const EntryPtr& e) {
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d << e->id << e->flags << e->time << e->uses;
    write(record(vault::Change, b));
}

qint64 History::newest() const {
    // later than the one on top: the order is the same when the file is read again, even within one millisecond
    return items_.isEmpty() ? now() : qMax(now(), items_.first()->time + 1);
}

int History::indexOf(quint64 id) const {
    for (int i = 0; i < items_.size(); ++i)
        if (items_[i]->id == id) return i;
    return -1;
}

int History::pinnedCount() const {
    int n = 0;
    for (const EntryPtr& e : items_) n += e->pinned();
    return n;
}

EntryPtr History::same(const EntryPtr& e) const {
    for (auto it = byHash_.constFind(e->hash); it != byHash_.constEnd() && it.key() == e->hash; ++it) {
        const EntryPtr x = byId_.value(it.value());
        if (!x || x->kind != e->kind || x->snippet() != e->snippet()) continue;  // a snippet isn't a copy
        if (e->kind == Kind::Picture ? x->pictureSize == e->pictureSize : x->text == e->text) return x;
    }
    return nullptr;
}

EntryPtr History::add(EntryPtr e, const QByteArray& png) {
    if (state_ != State::Ready) {
        waiting_.append({e, png});
        return e;
    }
    if (EntryPtr old = same(e)) {
        // the same thing again: it goes to the top, and keeps whatever it had (pinned, where it first came from)
        if (old->html.isEmpty() && !e->html.isEmpty()) old->html = e->html;
        if (old->privateWindow() && !e->privateWindow()) old->flags &= ~flag::PrivateWindow;  // copied again where it may stay
        old->uses += 1;
        touch(old);
        return old;
    }
    e->id = nextId_++;
    if (!e->time) e->time = newest();
    if (!e->first) e->first = e->time;
    items_.prepend(e);
    byId_.insert(e->id, e);
    byHash_.insert(e->hash, e->id);
    write(record(vault::Add, e->save()));
    if (!png.isEmpty()) {
        const quint64 id = e->id;
        QMetaObject::invokeMethod(journal_, [j = journal_, id, png] { j->write(record(vault::Picture, idBytes(id) + png), id); }, Qt::QueuedConnection);
    }
    emit inserted(0);
    applyLimits();
    return e;
}

void History::touch(const EntryPtr& e) {
    const int from = indexOf(e->id);
    if (from < 0) return;
    e->time = from == 0 ? qMax(e->time, now()) : newest();
    if (from != 0) {
        items_.move(from, 0);
        emit moved(from, 0);
    }
    emit changed(e->id);
    writeChange(e);
}

void History::used(const EntryPtr& e) {
    touch(e);
    if (!e->forgetOnce() || !find(e->id)) return;
    e->flags &= ~flag::ForgetOnce;
    e->forgetAt = now() + 1500;  // what it holds is on the clipboard already, cleared later as a hidden item's is
    writeUpdate(e);
    scheduleExpiry();
}

void History::setTitle(quint64 id, const QString& title) {
    const EntryPtr e = find(id);
    if (!e) return;
    const QString t = title.simplified().left(120);
    if (t == e->title) return;
    e->title = t;
    writeUpdate(e);
}

void History::setForget(const QList<quint64>& ids, qint64 at, bool once) {
    for (quint64 id : ids)
        if (EntryPtr e = find(id)) {
            e->forgetAt = once ? 0 : at;
            e->flags = once ? e->flags | flag::ForgetOnce : e->flags & ~flag::ForgetOnce;
            writeUpdate(e);
        }
    applyLimits();
}

void History::setPinned(const QList<quint64>& ids, bool on) {
    for (quint64 id : ids)
        if (EntryPtr e = find(id)) {
            e->flags = on ? e->flags | flag::Pinned : e->flags & ~flag::Pinned;
            writeChange(e);
            emit changed(id);
        }
    if (!on) applyLimits();
}

void History::reveal(quint64 id) {
    if (EntryPtr e = find(id); e && e->sensitive()) {
        e->flags &= ~flag::Sensitive;
        e->why.clear();
        writeChange(e);
        emit changed(id);
    }
}

void History::setSeen(quint64 id, const QString& text) {
    const EntryPtr e = find(id);
    if (!e || e->kind != Kind::Picture) return;
    crypto::wipe(e->seen);
    e->seen = text;
    e->flags |= flag::Read;
    writeUpdate(e);
}

void History::forgetSeen() {
    bool any = false;
    for (const EntryPtr& e : std::as_const(items_)) {
        if (!(e->flags & flag::Read)) continue;
        any = any || !e->seen.isEmpty();
        crypto::wipe(e->seen);
        e->seen.clear();
        e->flags &= ~flag::Read;
        writeUpdate(e);
    }
    if (any && settings().eraseAtOnce) compactLater();  // the records with the text, gone from the disk too
}

void History::edit(quint64 id, const QString& text) {
    const EntryPtr e = find(id);
    if (!e || !e->editable() || text == e->text) return;
    for (auto it = byHash_.find(e->hash); it != byHash_.end() && it.key() == e->hash; ++it)
        if (it.value() == id) {
            byHash_.erase(it);
            break;
        }
    crypto::wipe(e->text);
    crypto::wipe(e->html);
    e->text = text;
    e->flags &= ~flag::Formatted;
    if (!e->snippet()) e->kind = entry::kindOfText(text);
    e->hash = entry::hashText(text);
    byHash_.insert(e->hash, id);
    crypto::wipe(e->oneLine);
    writeUpdate(e);
}

void History::setTags(const QList<quint64>& ids, const QStringList& tags) {
    QStringList clean;
    for (const QString& t : tags) {
        const QString s = t.simplified().remove(QLatin1Char('#')).left(40);
        if (!s.isEmpty() && !clean.contains(s, Qt::CaseInsensitive)) clean << s;
    }
    for (quint64 id : ids)
        if (EntryPtr e = find(id); e && e->tags != clean) {
            e->tags = clean;
            writeUpdate(e);
        }
}

void History::addTag(const QList<quint64>& ids, const QString& tag, bool on) {
    const QString t = tag.simplified().remove(QLatin1Char('#')).left(40);
    if (t.isEmpty()) return;
    for (quint64 id : ids) {
        const EntryPtr e = find(id);
        if (!e) continue;
        const bool has = e->tags.contains(t, Qt::CaseInsensitive);
        if (has == on) continue;
        if (on) e->tags << t;
        else e->tags.removeIf([&](const QString& x) { return x.compare(t, Qt::CaseInsensitive) == 0; });
        writeUpdate(e);
    }
}

static QStringList byUse(const QHash<QString, int>& n) {
    QStringList r = n.keys();
    std::sort(r.begin(), r.end(), [&](const QString& a, const QString& b) {
        return n[a] != n[b] ? n[a] > n[b] : a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return r;
}

QStringList History::allTags() const {
    QHash<QString, int> n;
    for (const EntryPtr& e : items_)
        for (const QString& t : std::as_const(e->tags)) ++n[t];
    return byUse(n);
}

QStringList History::allApps() const {
    QHash<QString, int> n;
    for (const EntryPtr& e : items_)
        if (!e->snippet() && !e->source.isEmpty()) ++n[e->source];
    return byUse(n);
}

EntryPtr History::addSnippet(const QString& title, const QString& text, const QStringList& tags) {
    if (state_ != State::Ready) return nullptr;
    auto e = std::make_shared<Entry>();
    e->id = nextId_++;
    e->time = e->first = newest();
    e->kind = Kind::Text;
    e->flags = flag::Snippet;
    e->title = title.simplified().left(120);
    e->text = text;
    e->tags = tags;
    e->source = QStringLiteral("Keepsake");
    e->hash = entry::hashText(text);
    items_.prepend(e);
    byId_.insert(e->id, e);
    byHash_.insert(e->hash, e->id);
    write(record(vault::Add, e->save()));
    emit inserted(0);
    return e;
}

void History::editSnippet(quint64 id, const QString& title, const QString& text) {
    const EntryPtr e = find(id);
    if (!e || !e->snippet()) return;
    const QString t = title.simplified().left(120);
    if (t != e->title) {
        e->title = t;
        if (text == e->text) writeUpdate(e);
    }
    edit(id, text);
}

void History::remove(const QList<quint64>& ids) {
    commitRemovals();  // Undo is for the last time only
    QList<quint64> gone;
    for (quint64 id : ids) {
        const int i = indexOf(id);
        if (i < 0) continue;
        EntryPtr e = items_.takeAt(i);
        byId_.remove(id);
        byHash_.remove(e->hash, id);
        removing_ << e;
        gone << id;
    }
    if (gone.isEmpty()) return;
    emit removed(gone);
    commit_.start(7000);
}

bool History::undoRemove() {
    if (removing_.isEmpty()) return false;
    commit_.stop();
    for (const EntryPtr& e : std::as_const(removing_)) {
        items_.insert(std::lower_bound(items_.begin(), items_.end(), e, newerFirst), e);
        byId_.insert(e->id, e);
        byHash_.insert(e->hash, e->id);
    }
    removing_.clear();
    emit reset();
    return true;
}

void History::commitRemovals() {
    commit_.stop();
    if (removing_.isEmpty()) return;
    QList<quint64> ids;
    for (const EntryPtr& e : std::as_const(removing_)) ids << e->id;
    removing_.clear();
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d << ids;
    write(record(vault::Remove, b));
    if (settings().eraseAtOnce) compactLater();
}

void History::dropNow(const QList<quint64>& ids) {
    if (ids.isEmpty()) return;
    QList<quint64> gone;
    for (quint64 id : ids) {
        const int i = indexOf(id);
        if (i < 0) continue;
        const EntryPtr e = items_.takeAt(i);
        byId_.remove(id);
        byHash_.remove(e->hash, id);
        gone << id;
    }
    if (gone.isEmpty()) return;
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d << gone;
    write(record(vault::Remove, b));
    emit removed(gone);
    if (settings().eraseAtOnce) compactLater();
}

void History::clear(bool keepPinned) {
    commitRemovals();
    QList<quint64> ids;
    for (const EntryPtr& e : std::as_const(items_))
        if (!keepPinned || !e->kept()) ids << e->id;  // Clear keeps pinned items and snippets; Erase everything doesn't
    dropNow(ids);
    compact_.stop();
    compactNow(lock_, {});
}

void History::applyLimits() {
    if (state_ != State::Ready) return;
    const Settings& s = settings();
    const qint64 t = now();
    QList<quint64> drop;
    int kept = 0;
    for (const EntryPtr& e : std::as_const(items_)) {
        if (e->forgetAt && e->forgetAt <= t) {  // the person asked for it to go then, pinned or not
            drop << e->id;
            continue;
        }
        if (e->kept()) continue;
        const bool forget = e->passing() && s.forgetSecretsMin > 0;
        if (forget && e->time < t - qint64(s.forgetSecretsMin) * 60000) drop << e->id;
        else if (s.keepDays > 0 && e->time < t - qint64(s.keepDays) * 86400000) drop << e->id;
        else if (s.maxItems > 0 && ++kept > s.maxItems) drop << e->id;
    }
    dropNow(drop);
    scheduleExpiry();
}

void History::scheduleExpiry() {
    const Settings& s = settings();
    qint64 next = 0;
    for (const EntryPtr& e : std::as_const(items_)) {
        if (e->forgetAt && (!next || e->forgetAt < next)) next = e->forgetAt;
        if (e->kept()) continue;
        qint64 at = 0;
        if (e->passing() && s.forgetSecretsMin > 0) at = e->time + qint64(s.forgetSecretsMin) * 60000;
        if (s.keepDays > 0) at = at ? qMin(at, e->time + qint64(s.keepDays) * 86400000) : e->time + qint64(s.keepDays) * 86400000;
        if (at && (!next || at < next)) next = at;
    }
    if (!next) {
        expiry_.stop();  // idle means idle
        return;
    }
    expiry_.start(int(qBound(qint64(1000), next - now() + 250, qint64(3600000))));
}

void History::compactLater() {
    if (!compact_.isActive()) compact_.start(4000);
}

void History::compactNow(vault::Lock lock, const QString& password, std::function<void(bool)> done) {
    if (state_ != State::Ready) {
        if (done) done(false);
        return;
    }
    QList<QByteArray> entries;
    QList<quint64> pics;
    auto take = [&](const EntryPtr& e) {
        entries << e->save();
        if (e->kind == Kind::Picture) pics << e->id;
    };
    // oldest first, as they came; those waiting for Undo too, they're still on the disk until then
    for (auto it = items_.crbegin(); it != items_.crend(); ++it) take(*it);
    for (const EntryPtr& e : std::as_const(removing_)) take(e);
    QPointer<History> self(this);
    QMetaObject::invokeMethod(journal_, [j = journal_, entries, pics, lock, password, self, done] {
        const bool ok = j->rewrite(entries, pics, lock, password);
        QMetaObject::invokeMethod(self, [self, ok, lock, done] {
            if (!self) return;
            if (ok) self->lock_ = lock;
            if (done) done(ok);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

vault::Lock History::passwordLock() {
    // the Windows account as well, as a second lock; a portable Keepsake goes from PC to PC, and only the password goes with it
    return portable() ? vault::Lock::Password : vault::Lock::Both;
}

void History::setPassword(const QString& password, std::function<void(bool)> done) {
    compact_.stop();
    compactNow(password.isEmpty() ? vault::Lock::Account : passwordLock(), password, std::move(done));
}

void History::checkPassword(const QString& password, QObject* ctx, std::function<void(bool)> done) {
    QPointer<QObject> c(ctx);
    QMetaObject::invokeMethod(journal_, [j = journal_, password, c, done] {
        vault::File f;
        const bool ok = f.open(j->path, password) == vault::Status::Ok;
        f.close();
        QMetaObject::invokeMethod(qApp, [c, done, ok] {
            if (c) done(ok);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

History::Imported History::importItems(QList<EntryPtr> items, const QHash<quint64, QByteArray>& pictures) {
    Imported r;
    if (state_ != State::Ready) return r;
    for (EntryPtr& e : items) {
        if (!e->hash) e->hash = e->kind == Kind::Picture ? entry::hashBytes(pictures.value(e->id)) : entry::hashText(e->text);
        if (EntryPtr old = same(e)) {
            ++r.same;
            continue;
        }
        const quint64 was = e->id;
        e->id = nextId_++;
        e->flags |= flag::Imported;
        if (!e->first) e->first = e->time;
        items_.append(e);
        byId_.insert(e->id, e);
        byHash_.insert(e->hash, e->id);
        write(record(vault::Add, e->save()));
        if (e->kind == Kind::Picture && pictures.contains(was)) {
            const quint64 id = e->id;
            const QByteArray png = pictures.value(was);
            QMetaObject::invokeMethod(journal_, [j = journal_, id, png] { j->write(record(vault::Picture, idBytes(id) + png), id); }, Qt::QueuedConnection);
        }
        r.ids << e->id;
    }
    std::stable_sort(items_.begin(), items_.end(), newerFirst);
    emit reset();
    applyLimits();
    for (quint64 id : std::as_const(r.ids)) r.added += byId_.contains(id);
    return r;
}

void History::picture(quint64 id, QObject* ctx, std::function<void(const QByteArray&)> done) {
    QPointer<QObject> c(ctx);
    QMetaObject::invokeMethod(journal_, [j = journal_, id, c, done] {
        const QByteArray png = j->readPicture(id);
        QMetaObject::invokeMethod(qApp, [c, done, png] {
            if (c) done(png);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

QByteArray History::pictureNow(quint64 id) {
    if (!journal_ || QThread::currentThread() == &thread_) return {};
    QByteArray png;
    QMetaObject::invokeMethod(journal_, [j = journal_, id, &png] { png = j->readPicture(id); }, Qt::BlockingQueuedConnection);
    return png;
}

void History::exportTo(const QString& file, vault::Lock lock, const QString& password, const QList<EntryPtr>& which, bool withPictures, QObject* ctx,
                       std::function<void(vault::Status)> done) {
    exportWith(file, lock, password, {}, which, withPictures, ctx, std::move(done));
}

void History::exportTo(const QString& file, const vault::PasswordKey& key, const QList<EntryPtr>& which, bool withPictures, QObject* ctx,
                       std::function<void(vault::Status)> done) {
    if (!key.valid()) {
        done(vault::Status::NeedPassword);
        return;
    }
    exportWith(file, vault::Lock::Password, {}, key, which, withPictures, ctx, std::move(done));
}

void History::exportWith(const QString& file, vault::Lock lock, const QString& password, const vault::PasswordKey& key, const QList<EntryPtr>& which,
                         bool withPictures, QObject* ctx, std::function<void(vault::Status)> done) {
    QList<QByteArray> entries;
    QList<quint64> pics;
    for (auto it = which.crbegin(); it != which.crend(); ++it) {
        const EntryPtr& e = *it;
        if (e->kind == Kind::Picture && !withPictures) continue;
        entries << e->save();
        if (e->kind == Kind::Picture) pics << e->id;
    }
    QPointer<QObject> c(ctx);
    QMetaObject::invokeMethod(journal_, [j = journal_, file, lock, password, key, entries, pics, c, done] {
        const vault::Status s = j->exportFile(file, lock, password, key, entries, pics);
        QMetaObject::invokeMethod(qApp, [c, done, s] {
            if (c) done(s);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void History::flush() {
    commitRemovals();
    if (compact_.isActive()) {
        compact_.stop();
        compactNow(lock_, {});
    }
    if (thread_.isRunning())
        QMetaObject::invokeMethod(journal_, [j = journal_] {
            if (j->file) j->file->flush();
        }, Qt::BlockingQueuedConnection);
}
