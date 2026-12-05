// Encryption. Everything Keepsake stores is encrypted twice, each time with a key of its own:
//
//   inside   AES-256-GCM, from Windows itself (CNG)
//   outside  ChaCha20-Poly1305 (RFC 8439, chacha.cpp)
//
// Two ciphers of different families: if one were ever broken, the other would still hold. Passwords become keys with
// Argon2id (RFC 9106, argon2.cpp), which needs 128 MB for every guess; older files used PBKDF2-SHA256. The Windows
// account's own protection (DPAPI) is put around the keys as well.
#pragma once
#include <QByteArray>
#include <QString>

namespace crypto {
inline constexpr int KEY = 32, NONCE = 12, TAG = 16;
inline constexpr int ROUNDS = 600000;  // PBKDF2-SHA256, for files of version 1
// Argon2id: 4 passes over 128 MB in 4 lanes, twice what RFC 9106's second recommendation asks for: about a tenth of a
// second for the person who knows the password, and 128 MB of memory for every guess of someone who doesn't
inline constexpr quint32 ARGON_PASSES = 4, ARGON_MEMORY = 128 * 1024, ARGON_LANES = 4;

QByteArray random(int n);
QByteArray sha256(const QByteArray& data);
QByteArray hmacSha256(const QByteArray& key, const QByteArray& data);
QByteArray derive(const QString& password, const QByteArray& salt, int rounds);  // PBKDF2; 32 bytes; empty if it failed
QByteArray passwordBytes(const QString& password);                              // the same on every PC: NFC, UTF-8
QByteArray blake2b(const QByteArray& data, int outLen = 64);
QByteArray argon2id(const QByteArray& password, const QByteArray& salt, quint32 passes, quint32 memoryKiB, quint32 lanes, int outLen,
                    const QByteArray& secret = {}, const QByteArray& extra = {});
void wipe(QByteArray& b);  // zeros first, then empties
void wipe(QString& s);

// One key, used again and again: AES-256-GCM. The result of seal() is the cipher text followed by the 16-byte tag.
class Gcm {
public:
    Gcm() = default;
    explicit Gcm(const QByteArray& key) { setKey(key); }
    ~Gcm();
    Gcm(const Gcm&) = delete;
    Gcm& operator=(const Gcm&) = delete;
    bool setKey(const QByteArray& key);
    bool valid() const { return key_ != nullptr; }
    bool seal(const QByteArray& nonce, const QByteArray& extra, const QByteArray& plain, QByteArray* out) const;
    bool open(const QByteArray& nonce, const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const;
    void clear();

private:
    void* key_ = nullptr;  // BCRYPT_KEY_HANDLE
    QByteArray object_;    // the key's memory, which CNG wants from us
};

// ChaCha20-Poly1305, the same way round as Gcm
class ChaCha {
public:
    ChaCha() = default;
    ~ChaCha();
    ChaCha(const ChaCha&) = delete;
    ChaCha& operator=(const ChaCha&) = delete;
    bool setKey(const QByteArray& key);
    bool valid() const { return key_.size() == KEY; }
    bool seal(const QByteArray& nonce, const QByteArray& extra, const QByteArray& plain, QByteArray* out) const;
    bool open(const QByteArray& nonce, const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const;
    void clear();

private:
    QByteArray key_;
};
void chacha20(const QByteArray& key, quint32 counter, const QByteArray& nonce, unsigned char* data, qint64 n);  // for the tests
QByteArray poly1305(const QByteArray& key, const QByteArray& message);                                         // for the tests

// The two layers together. keys: 64 bytes, the first 32 for AES, the others for ChaCha20. What seal() gives is
//   AES nonce (12) | ChaCha20 nonce (12) | ChaCha20-Poly1305( AES-256-GCM(plain) + its tag ) + its tag
// and both layers check the same additional data.
class Cascade {
public:
    static constexpr int KEYS = 2 * KEY, OVERHEAD = 2 * NONCE + 2 * TAG;
    bool setKeys(const QByteArray& keys);
    bool valid() const { return inner_.valid() && outer_.valid(); }
    bool seal(const QByteArray& extra, const QByteArray& plain, QByteArray* out) const;
    bool open(const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const;
    void clear();

private:
    Gcm inner_;
    ChaCha outer_;
};

// A secret kept scrambled while it waits in memory (CryptProtectMemory): a memory dump or the page file shows noise.
class Hidden {
public:
    Hidden() = default;
    ~Hidden() { clear(); }
    Hidden(const Hidden&) = delete;
    Hidden& operator=(const Hidden&) = delete;
    void set(const QByteArray& secret);
    QByteArray get() const;  // wipe() it after use
    bool isEmpty() const { return size_ == 0; }
    void clear();

private:
    QByteArray box_;
    int size_ = 0;
};

// Only the Windows account that protected it can unprotect it (DPAPI, CryptProtectData).
QByteArray protectForAccount(const QByteArray& secret, const QByteArray& entropy);
bool unprotectForAccount(const QByteArray& blob, const QByteArray& entropy, QByteArray* secret);

// A secret locked with a signature: Windows Hello's, of challenge, made by a key only Windows Hello can use. The key
// comes from the signature (HMAC-SHA256); the secret is sealed with it (AES-256-GCM, the challenge bound in), then with
// the Windows account (DPAPI). Neither a copy of the settings nor the account alone opens it: it takes the signature.
QByteArray sealWithSignature(const QByteArray& signature, const QByteArray& challenge, const QByteArray& secret);
bool openWithSignature(const QByteArray& signature, const QByteArray& challenge, const QByteArray& sealed, QByteArray* secret);
}  // namespace crypto
