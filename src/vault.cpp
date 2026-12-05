#include "vault.h"

#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QIODevice>

#include "i18n.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <io.h>

namespace vault {
namespace {
constexpr int MAX_WRAP = 4096;
constexpr qint64 MAX_RECORD = qint64(1) << 30;  // 1 GB: anything bigger is damage
// this label and the two in wrapKeys() are part of the file format, from before the app was called Keepsake: they
// stay as they are, or no file written before opens
const QByteArray WRAP_LABEL = "EG Clipboard key";

void putU16(QByteArray& b, quint16 v) {
    for (int i = 0; i < 2; ++i) b.append(char((v >> (8 * i)) & 0xff));
}
void putU32(QByteArray& b, quint32 v) {
    for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xff));
}
void putU64(QByteArray& b, quint64 v) {
    for (int i = 0; i < 8; ++i) b.append(char((v >> (8 * i)) & 0xff));
}
quint64 getLE(const char* p, int n) {
    quint64 v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | quint8(p[i]);
    return v;
}

bool readExactly(QIODevice* d, char* to, qint64 n) {
    qint64 got = 0;
    while (got < n) {
        const qint64 r = d->read(to + got, n - got);
        if (r <= 0) return false;
        got += r;
    }
    return true;
}

// the header as it is written, and as it is read back
QByteArray encode(const Header& h) {
    QByteArray b = magic();
    putU16(b, h.version);
    b.append(char(h.purpose));
    b.append(char(h.lock));
    b.append(h.fileId);
    putU64(b, quint64(h.created));
    if (h.version >= 2) {
        b.append(char(h.suite));
        b.append(char(h.kdf));
        putU32(b, h.passes);
        putU32(b, h.memory);
        b.append(char(h.lanes));
    } else {
        putU32(b, h.passes);
    }
    b.append(h.salt);
    putU32(b, quint32(h.wrapped.size()));
    b.append(h.wrapped);
    return b;
}

Status decode(QIODevice* d, Header* h) {
    const QByteArray m = magic();
    QByteArray start(int(m.size()) + 2, 0);
    if (!readExactly(d, start.data(), start.size())) return d->size() < m.size() || !start.startsWith(m) ? Status::NotOurs : Status::Damaged;
    if (!start.startsWith(m)) return Status::NotOurs;
    h->version = quint16(getLE(start.constData() + m.size(), 2));
    if (h->version > VERSION) return Status::Newer;
    if (h->version == 0) return Status::Damaged;
    const int rest = h->version >= 2 ? 1 + 1 + 16 + 8 + 1 + 1 + 4 + 4 + 1 + 16 + 4 : 1 + 1 + 16 + 8 + 4 + 16 + 4;
    QByteArray fixed(rest, 0);
    if (!readExactly(d, fixed.data(), rest)) return Status::Damaged;
    const char* p = fixed.constData();
    h->purpose = Purpose(quint8(*p++));
    h->lock = Lock(quint8(*p++));
    if (h->lock != Lock::Account && h->lock != Lock::Password && h->lock != Lock::Both && h->lock != Lock::Open) return Status::Damaged;
    if (h->lock == Lock::Open && h->purpose != Purpose::Export) return Status::Damaged;  // a history is never open
    h->fileId = QByteArray(p, 16);
    p += 16;
    h->created = qint64(getLE(p, 8));
    p += 8;
    if (h->version >= 2) {
        h->suite = quint8(*p++);
        h->kdf = Kdf(quint8(*p++));
        h->passes = quint32(getLE(p, 4));
        p += 4;
        h->memory = quint32(getLE(p, 4));
        p += 4;
        h->lanes = quint8(*p++);
        if (h->suite != 2) return Status::Damaged;
    } else {
        h->suite = 1;
        h->kdf = needsPassword(h->lock) ? Kdf::Pbkdf2 : Kdf::None;
        h->passes = quint32(getLE(p, 4));
        p += 4;
    }
    h->salt = QByteArray(p, 16);
    p += 16;
    const quint32 wrapLen = quint32(getLE(p, 4));
    if (wrapLen == 0 || wrapLen > MAX_WRAP) return Status::Damaged;
    if (needsPassword(h->lock)) {
        // within reason, so a made-up file can't make Keepsake work for hours or take all the memory
        if (h->kdf == Kdf::Pbkdf2) {
            if (h->passes < 100000 || h->passes > 20000000) return Status::Damaged;
        } else if (h->kdf == Kdf::Argon2id) {
            if (h->passes < 1 || h->passes > 16 || h->lanes < 1 || h->lanes > 16 || h->memory < 8u * h->lanes || h->memory > (1u << 20)) return Status::Damaged;
        } else {
            return Status::Damaged;
        }
    }
    h->wrapped = QByteArray(int(wrapLen), 0);
    if (!readExactly(d, h->wrapped.data(), wrapLen)) return Status::Damaged;
    h->raw = start + fixed + h->wrapped;
    return Status::Ok;
}

// the key the password makes, as the header says
QByteArray passwordKey(const Header& h, const QString& password) {
    if (h.kdf == Kdf::Pbkdf2) return crypto::derive(password, h.salt, int(h.passes));
    if (h.kdf == Kdf::Argon2id) {
        QByteArray pw = crypto::passwordBytes(password);
        QByteArray k = crypto::argon2id(pw, h.salt, h.passes, h.memory, h.lanes, crypto::KEY);
        crypto::wipe(pw);
        return k;
    }
    return {};
}

// the two keys that wrap the file's keys, from the password's key
QByteArray wrapKeys(const QByteArray& kek) {
    QByteArray a = crypto::hmacSha256(kek, "EG Clipboard wrap: AES-256-GCM"), c = crypto::hmacSha256(kek, "EG Clipboard wrap: ChaCha20-Poly1305");
    QByteArray both = a + c;
    crypto::wipe(a);
    crypto::wipe(c);
    return both;
}
}  // namespace

QByteArray magic() { return QByteArray("\x89" "EGCLIP\n", 8); }

QString describe(Status s) {
    switch (s) {
    case Status::Ok: return {};
    case Status::Missing: return tx("The file isn't there any more.");
    case Status::NotOurs: return tx("This isn't a Keepsake file.");
    case Status::Newer: return tx("This file was made by a newer version of Keepsake. Update Keepsake to open it.");
    case Status::NeedPassword: return tx("This file needs its password.");
    case Status::WrongPassword: return tx("That isn't the password.");
    case Status::OtherAccount: return tx("This file can only be opened by the Windows account that made it.");
    case Status::Damaged: return tx("The file is damaged.");
    case Status::CantRead: return tx("The file can't be read.");
    case Status::CantWrite: return tx("The file can't be written. Is the disk full?");
    }
    return {};
}

File::~File() { close(); }

void File::close() {
    if (own_) own_->close();
    own_.reset();
    dev_ = nullptr;
    gcm_.clear();
    two_.clear();
    kek_.clear();
    count_ = 0;
    good_ = end_ = 0;
    damaged_ = false;
}

Status File::peek(const QString& path, Header* h) {
    QFile f(path);
    if (!f.exists()) return Status::Missing;
    if (!f.open(QIODevice::ReadOnly)) return Status::CantRead;
    return decode(&f, h);
}

bool File::outdated() const {
    if (head_.version < VERSION || head_.suite != 2) return true;
    if (!needsPassword(head_.lock)) return false;
    return head_.kdf != Kdf::Argon2id || head_.passes < crypto::ARGON_PASSES || head_.memory < crypto::ARGON_MEMORY;
}

Status File::unwrap(const QString& password, const QByteArray& key) {
    QByteArray keys, inner = head_.wrapped;
    if (head_.lock == Lock::Open) keys = inner;
    if (head_.lock == Lock::Account || head_.lock == Lock::Both) {
        if (!crypto::unprotectForAccount(head_.wrapped, head_.fileId, &inner)) return Status::OtherAccount;
        if (head_.lock == Lock::Account) keys = std::move(inner);
    }
    if (needsPassword(head_.lock)) {
        if (password.isEmpty() && key.isEmpty()) return Status::NeedPassword;
        QByteArray kek = key.isEmpty() ? passwordKey(head_, password) : key;
        if (kek.size() != crypto::KEY) return Status::Damaged;
        bool ok = false;
        if (head_.suite == 1) {
            crypto::Gcm g(kek);
            ok = inner.size() == crypto::NONCE + crypto::KEY + crypto::TAG && g.open(inner.left(crypto::NONCE), WRAP_LABEL + head_.fileId, inner.mid(crypto::NONCE), &keys);
        } else {
            crypto::Cascade c;
            QByteArray wk = wrapKeys(kek);
            ok = c.setKeys(wk) && c.open(WRAP_LABEL + head_.fileId, inner, &keys);
            crypto::wipe(wk);
        }
        if (!ok) {
            crypto::wipe(kek);
            crypto::wipe(inner);
            return Status::WrongPassword;
        }
        kek_.set(kek);
        crypto::wipe(kek);
    }
    crypto::wipe(inner);
    const bool ok = head_.suite == 1 ? keys.size() == crypto::KEY && gcm_.setKey(keys) : two_.setKeys(keys);
    crypto::wipe(keys);
    return ok ? Status::Ok : Status::Damaged;
}

Status File::open(const QString& path, const QString& password, bool forWriting, const QByteArray& key) {
    close();
    own_ = std::make_unique<QFile>(path);
    if (!own_->exists()) {
        own_.reset();
        return Status::Missing;
    }
    if (!own_->open(forWriting ? QIODevice::ReadWrite : QIODevice::ReadOnly)) {
        own_.reset();
        return Status::CantRead;
    }
    dev_ = own_.get();
    const Status s = decode(dev_, &head_);
    if (s != Status::Ok) {
        close();
        return s;
    }
    if (const Status u = unwrap(password, key); u != Status::Ok) {
        close();
        return u;
    }
    headHash_ = crypto::sha256(head_.raw);
    good_ = end_ = head_.raw.size();
    return Status::Ok;
}

QByteArray PasswordKey::save() const {
    QByteArray b;
    QDataStream d(&b, QIODevice::WriteOnly);
    d.setVersion(QDataStream::Qt_6_5);
    d << quint8(1) << quint8(Kdf::Argon2id) << passes << memory << lanes << salt << kek;
    return b;
}

PasswordKey PasswordKey::load(const QByteArray& bytes) {
    PasswordKey k;
    QDataStream d(bytes);
    d.setVersion(QDataStream::Qt_6_5);
    quint8 v = 0, kdf = 0;
    d >> v >> kdf >> k.passes >> k.memory >> k.lanes >> k.salt >> k.kek;
    if (d.status() != QDataStream::Ok || v != 1 || kdf != quint8(Kdf::Argon2id) || !k.valid()) return {};
    return k;
}

PasswordKey makeKey(const QString& password) {
    Header h;
    h.kdf = Kdf::Argon2id;
    h.passes = crypto::ARGON_PASSES;
    h.memory = crypto::ARGON_MEMORY;
    h.lanes = crypto::ARGON_LANES;
    h.salt = crypto::random(16);
    PasswordKey k;
    k.kek = passwordKey(h, password);
    k.salt = h.salt;
    k.passes = h.passes;
    k.memory = h.memory;
    k.lanes = h.lanes;
    return k.valid() ? k : PasswordKey{};
}

Status File::create(QIODevice* dev, Purpose purpose, Lock lock, const QString& password, const File* sameAs, quint16 version, const PasswordKey* given) {
    if (lock == Lock::Open && purpose != Purpose::Export) return Status::CantWrite;  // a history always has a lock
    QByteArray kek;
    Header h;
    h.version = version;
    h.purpose = purpose;
    h.lock = lock;
    h.fileId = crypto::random(16);
    h.created = QDateTime::currentMSecsSinceEpoch();
    h.suite = version >= 2 ? 2 : 1;
    h.salt = crypto::random(16);
    if (needsPassword(lock)) {
        if (given) {
            // a key made before, with its salt and settings: the file opens with the password it came from
            if (!given->valid() || version < 2) return Status::NeedPassword;
            kek = given->kek;
            h.kdf = Kdf::Argon2id;
            h.passes = given->passes;
            h.memory = given->memory;
            h.lanes = given->lanes;
            h.salt = given->salt;
        } else if (password.isEmpty()) {
            // written anew without the password: the same password's key, the same way of making it
            if (!sameAs || sameAs->kek_.isEmpty() || !needsPassword(sameAs->head_.lock)) return Status::NeedPassword;
            if (version < 2 && sameAs->head_.kdf != Kdf::Pbkdf2) return Status::NeedPassword;
            kek = sameAs->kek_.get();
            h.kdf = sameAs->head_.kdf;
            h.passes = sameAs->head_.passes;
            h.memory = sameAs->head_.memory;
            h.lanes = sameAs->head_.lanes;
            h.salt = sameAs->head_.salt;
        } else if (version >= 2) {
            h.kdf = Kdf::Argon2id;
            h.passes = crypto::ARGON_PASSES;
            h.memory = crypto::ARGON_MEMORY;
            h.lanes = crypto::ARGON_LANES;
            kek = passwordKey(h, password);
        } else {
            h.kdf = Kdf::Pbkdf2;
            h.passes = crypto::ROUNDS;
            kek = passwordKey(h, password);
        }
        if (kek.size() != crypto::KEY) return Status::CantWrite;
    }
    close();
    head_ = h;
    QByteArray keys = crypto::random(head_.suite == 1 ? crypto::KEY : crypto::Cascade::KEYS), wrapped = keys;
    if (needsPassword(lock)) {
        if (head_.suite == 1) {
            crypto::Gcm g(kek);
            const QByteArray nonce = crypto::random(crypto::NONCE);
            QByteArray sealed;
            if (!g.seal(nonce, WRAP_LABEL + head_.fileId, keys, &sealed)) return Status::CantWrite;
            wrapped = nonce + sealed;
        } else {
            crypto::Cascade c;
            QByteArray wk = wrapKeys(kek);
            const bool ok = c.setKeys(wk) && c.seal(WRAP_LABEL + head_.fileId, keys, &wrapped);
            crypto::wipe(wk);
            if (!ok) return Status::CantWrite;
        }
        kek_.set(kek);
        crypto::wipe(kek);
    }
    if (lock == Lock::Account || lock == Lock::Both) {
        wrapped = crypto::protectForAccount(wrapped, head_.fileId);
        if (wrapped.isEmpty()) return Status::CantWrite;
    }
    head_.wrapped = wrapped;
    head_.raw = encode(head_);
    const bool ok = head_.suite == 1 ? gcm_.setKey(keys) : two_.setKeys(keys);
    crypto::wipe(keys);
    if (!ok) return Status::CantWrite;
    dev_ = dev;
    if (dev_->write(head_.raw) != head_.raw.size()) {
        close();
        return Status::CantWrite;
    }
    headHash_ = crypto::sha256(head_.raw);
    good_ = end_ = head_.raw.size();
    return Status::Ok;
}

bool File::adopt(const QString& path) {
    if (!gcm_.valid() && !two_.valid()) return false;
    auto f = std::make_unique<QFile>(path);
    if (!f->open(QIODevice::ReadWrite) || f->size() != end_) return false;
    own_ = std::move(f);
    dev_ = own_.get();
    return true;
}

void File::release() {
    if (own_) own_->close();
    own_.reset();
    dev_ = nullptr;
}

QByteArray File::extra(quint64 index) const {
    QByteArray e = headHash_;
    putU64(e, index);
    return e;
}

int File::minBody() const { return head_.suite == 1 ? crypto::NONCE + crypto::TAG + 1 : crypto::Cascade::OVERHEAD + 1; }

bool File::seal(quint64 index, const QByteArray& plain, QByteArray* body) const {
    if (head_.suite != 1) return two_.seal(extra(index), plain, body);
    const QByteArray nonce = crypto::random(crypto::NONCE);
    QByteArray sealed;
    if (!gcm_.seal(nonce, extra(index), plain, &sealed)) return false;
    *body = nonce + sealed;
    return true;
}

bool File::openBody(quint64 index, const QByteArray& body, QByteArray* plain) const {
    if (head_.suite != 1) return two_.open(extra(index), body, plain);
    return gcm_.open(body.left(crypto::NONCE), extra(index), body.mid(crypto::NONCE), plain);
}

bool File::next(QByteArray* plain, qint64* at, quint64* index) {
    if (!dev_ || damaged_) return false;
    if (!dev_->seek(good_)) return false;
    char len[4];
    const qint64 r = dev_->read(len, 4);
    if (r == 0) return false;  // the end
    if (r != 4) {
        damaged_ = true;
        return false;
    }
    const qint64 n = qint64(getLE(len, 4));
    if (n < minBody() || n > MAX_RECORD) {
        damaged_ = true;
        return false;
    }
    QByteArray body(int(n), 0);
    if (!readExactly(dev_, body.data(), n) || !openBody(count_, body, plain)) {
        damaged_ = true;
        return false;
    }
    if (at) *at = good_;
    if (index) *index = count_;
    ++count_;
    good_ += 4 + n;
    end_ = good_;
    return true;
}

bool File::cutAfterGood() {
    auto* f = qobject_cast<QFileDevice*>(dev_);
    if (!f || !f->resize(good_)) return false;
    damaged_ = false;
    end_ = good_;
    return true;
}

bool File::append(const QByteArray& plain, qint64* at, quint64* index) {
    if (!dev_ || (!gcm_.valid() && !two_.valid())) return false;
    QByteArray body;
    if (!seal(count_, plain, &body)) return false;
    QByteArray rec;
    rec.reserve(4 + body.size());
    putU32(rec, quint32(body.size()));
    rec.append(body);
    if (!dev_->isSequential() && !dev_->seek(end_)) return false;
    if (dev_->write(rec) != rec.size()) return false;
    if (at) *at = end_;
    if (index) *index = count_;
    ++count_;
    end_ += rec.size();
    good_ = end_;
    return true;
}

bool File::readAt(qint64 at, quint64 index, QByteArray* plain) {
    if (!dev_ || !dev_->seek(at)) return false;
    char len[4];
    if (!readExactly(dev_, len, 4)) return false;
    const qint64 n = qint64(getLE(len, 4));
    if (n < minBody() || n > MAX_RECORD) return false;
    QByteArray body(int(n), 0);
    if (!readExactly(dev_, body.data(), n)) return false;
    return openBody(index, body, plain);
}

bool File::flush() {
    auto* f = qobject_cast<QFileDevice*>(dev_);
    if (!f) return true;
    if (!f->flush()) return false;
    // all the way to the disk, so a power cut can't take what was written
    if (const HANDLE h = HANDLE(_get_osfhandle(f->handle())); h != INVALID_HANDLE_VALUE) FlushFileBuffers(h);
    return true;
}

qint64 File::size() const { return end_; }

bool erase(const QString& path) {
    QFile f(path);
    if (!f.exists()) return true;
    if (f.open(QIODevice::ReadWrite)) {
        const qint64 size = f.size();
        qint64 done = 0;
        while (done < size) {
            const QByteArray noise = crypto::random(int(qMin<qint64>(1 << 20, size - done)));
            if (f.write(noise) != noise.size()) break;
            done += noise.size();
        }
        f.flush();
        if (const HANDLE h = HANDLE(_get_osfhandle(f.handle())); h != INVALID_HANDLE_VALUE) FlushFileBuffers(h);
        f.close();
    }
    // a name that says nothing, then away
    const QString gone = QFileInfo(path).absolutePath() + "/" + QString::fromLatin1(crypto::random(12).toHex()) + ".tmp";
    if (QFile::rename(path, gone)) return QFile::remove(gone);
    return QFile::remove(path);
}
}  // namespace vault
