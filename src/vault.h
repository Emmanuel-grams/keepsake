// The file format of Keepsake: the history (history.egvault) and exported files (.keepsake) are both made of it.
//
//   header   "\x89EGCLIP\n", version, purpose, lock, file id, created, how the password becomes a key (Argon2id and
//            its settings, and the salt), and the file's keys, wrapped
//   records  length, then the record encrypted twice: AES-256-GCM inside ChaCha20-Poly1305 (crypto.h)
//
// Every record is sealed with the file's own two random keys and bound to the header and to its place in the file (the
// header's SHA-256 and the record's number are its additional data, in both layers), so records can't be changed,
// swapped or moved between files unnoticed. The keys themselves are wrapped by the Windows account (DPAPI), by a
// password (Argon2id, 128 MB, 4 passes; then both layers again) or by both. Without the account or the password, a file
// is noise.
//
// Version 1 files (one layer, PBKDF2) are still read; a history of version 1 is written anew as version 2 when it opens.
#pragma once
#include <QByteArray>
#include <QString>
#include <memory>

#include "crypto.h"

class QFile;
class QIODevice;

namespace vault {
// Open: for exports only, the keys as they are. Anyone with Keepsake opens it; the file is still one Keepsake can tell
// apart from a damaged or changed one
enum class Lock : quint8 { Account = 1, Password = 2, Both = 3, Open = 4 };
enum class Purpose : quint8 { History = 1, Export = 2 };
enum class Kdf : quint8 { None = 0, Pbkdf2 = 1, Argon2id = 2 };
enum class Status { Ok, Missing, NotOurs, Newer, NeedPassword, WrongPassword, OtherAccount, Damaged, CantRead, CantWrite };
QString describe(Status s);  // in words, for people

inline constexpr quint16 VERSION = 2;
inline bool needsPassword(Lock l) { return l == Lock::Password || l == Lock::Both; }

// A password's key, made once (Argon2id, as for any file) to lock several files without the password each time:
// what backups keep, protected by the Windows account. The files it locks open with the password, as any other.
struct PasswordKey {
    QByteArray kek, salt;
    quint32 passes = 0, memory = 0;
    quint8 lanes = 0;
    bool valid() const { return kek.size() == crypto::KEY && salt.size() == 16 && passes && memory && lanes; }
    QByteArray save() const;  // as bytes: secret, like the password itself
    static PasswordKey load(const QByteArray& bytes);
};
PasswordKey makeKey(const QString& password);  // slow on purpose (128 MB, 4 passes): not in the window's thread

struct Header {
    quint16 version = VERSION;
    Purpose purpose = Purpose::History;
    Lock lock = Lock::Account;
    QByteArray fileId;   // 16 random bytes
    qint64 created = 0;  // ms since 1970, UTC
    quint8 suite = 2;    // 1: AES-256-GCM (version 1); 2: AES-256-GCM inside ChaCha20-Poly1305
    Kdf kdf = Kdf::None;
    quint32 passes = 0;  // PBKDF2's rounds, or Argon2id's passes
    quint32 memory = 0;  // Argon2id, in KiB
    quint8 lanes = 0;    // Argon2id
    QByteArray salt, wrapped;
    QByteArray raw;      // as it is in the file
};

// What a record is about: the first byte of its plain text.
// Update: an item written again whole (edited, tagged, renamed), in place of the one with its id
enum Type : quint8 { Add = 1, Picture = 2, Remove = 3, Change = 4, Info = 5, Update = 6 };

class File {
public:
    File() = default;
    ~File();
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    static Status peek(const QString& path, Header* h);  // only the header: what it is and how it is locked
    // an existing file; forWriting keeps it open for appending
    // key: the password's key itself, in place of the password (what Windows Hello keeps for it)
    Status open(const QString& path, const QString& password = {}, bool forWriting = false, const QByteArray& key = {});
    // a new one, written to dev (a QSaveFile, usually), which stays the caller's. A history written anew gets new keys;
    // with a password lock and no password given, they are wrapped the way sameAs's are (its password's key is kept in
    // memory, scrambled). version 1 is only for the tests.
    Status create(QIODevice* dev, Purpose purpose, Lock lock, const QString& password = {}, const File* sameAs = nullptr, quint16 version = VERSION,
                  const PasswordKey* key = nullptr);
    // locked with a password's key made before (makeKey), in place of the password
    Status create(QIODevice* dev, Purpose purpose, const PasswordKey& key) { return create(dev, purpose, Lock::Password, {}, nullptr, VERSION, &key); }
    bool adopt(const QString& path);  // goes on in the file at path (what create() wrote, now in its place), for appending
    void release();                   // lets go of the file on the disk, keeping the keys, so it can be replaced
    void close();

    // reading from the start, one after the other: false at the end, or where the file is damaged (see damaged())
    bool next(QByteArray* plain, qint64* at = nullptr, quint64* index = nullptr);
    bool damaged() const { return damaged_; }
    qint64 goodEnd() const { return good_; }  // where the last good record ends
    bool cutAfterGood();                      // a record that was half written when the PC went off: away with it

    bool append(const QByteArray& plain, qint64* at = nullptr, quint64* index = nullptr);
    bool readAt(qint64 at, quint64 index, QByteArray* plain);
    bool flush();
    qint64 size() const;
    quint64 count() const { return count_; }
    const Header& header() const { return head_; }
    bool outdated() const;  // older than what Keepsake writes now: worth writing anew
    QByteArray kek() const { return kek_.get(); }  // the key the password made; empty without one

private:
    Status unwrap(const QString& password, const QByteArray& key);
    QByteArray extra(quint64 index) const;
    bool seal(quint64 index, const QByteArray& plain, QByteArray* body) const;
    bool openBody(quint64 index, const QByteArray& body, QByteArray* plain) const;
    int minBody() const;
    QIODevice* dev_ = nullptr;
    std::unique_ptr<QFile> own_;
    Header head_;
    QByteArray headHash_;
    crypto::Hidden kek_;     // the key made from the password, for writing the history anew without asking again
    crypto::Gcm gcm_;        // version 1
    crypto::Cascade two_;    // version 2
    quint64 count_ = 0;
    qint64 good_ = 0, end_ = 0;
    bool damaged_ = false;
};

QByteArray magic();

// Overwritten with noise, then deleted: for files that must be gone for good. (On SSDs the old cells may linger until
// the drive reuses them, but they were encrypted, and the keys in the header are overwritten first.)
bool erase(const QString& path);
}  // namespace vault
