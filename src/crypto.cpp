#include "crypto.h"

#include <QCryptographicHash>
#include <cstring>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <bcrypt.h>
#include <dpapi.h>

namespace crypto {
namespace {
// opened once: opening a provider costs far more than using it
BCRYPT_ALG_HANDLE aes() {
    static BCRYPT_ALG_HANDLE h = [] {
        BCRYPT_ALG_HANDLE a = nullptr;
        if (BCryptOpenAlgorithmProvider(&a, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return BCRYPT_ALG_HANDLE(nullptr);
        if (BCryptSetProperty(a, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) < 0) {
            BCryptCloseAlgorithmProvider(a, 0);
            return BCRYPT_ALG_HANDLE(nullptr);
        }
        return a;
    }();
    return h;
}

BCRYPT_ALG_HANDLE hmac() {
    static BCRYPT_ALG_HANDLE h = [] {
        BCRYPT_ALG_HANDLE a = nullptr;
        return BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0 ? BCRYPT_ALG_HANDLE(nullptr) : a;
    }();
    return h;
}

PUCHAR bytes(const QByteArray& b) { return reinterpret_cast<PUCHAR>(const_cast<char*>(b.constData())); }
}  // namespace

QByteArray random(int n) {
    QByteArray b(n, 0);
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(b.data()), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) qFatal("No random numbers");
    return b;
}

QByteArray sha256(const QByteArray& data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }

QByteArray hmacSha256(const QByteArray& key, const QByteArray& data) {
    QByteArray out(32, 0);
    if (!hmac() || BCryptHash(hmac(), bytes(key), ULONG(key.size()), bytes(data), ULONG(data.size()), reinterpret_cast<PUCHAR>(out.data()), ULONG(out.size())) < 0)
        return {};
    return out;
}

QByteArray passwordBytes(const QString& password) {
    QString n = password.normalized(QString::NormalizationForm_C);
    QByteArray b = n.toUtf8();
    wipe(n);
    return b;
}

QByteArray derive(const QString& password, const QByteArray& salt, int rounds) {
    if (!hmac()) return {};
    QByteArray pw = passwordBytes(password), out(KEY, 0);
    const NTSTATUS s = BCryptDeriveKeyPBKDF2(hmac(), reinterpret_cast<PUCHAR>(pw.data()), ULONG(pw.size()), bytes(salt), ULONG(salt.size()), ULONGLONG(rounds),
                                             reinterpret_cast<PUCHAR>(out.data()), ULONG(out.size()), 0);
    wipe(pw);
    if (s < 0) wipe(out);
    return out;
}

void wipe(QByteArray& b) {
    if (!b.isEmpty() && !b.isDetached()) b.detach();  // only our own copy is cleared, never someone else's
    if (!b.isEmpty()) SecureZeroMemory(b.data(), size_t(b.size()));
    b.clear();
}

void wipe(QString& s) {
    if (!s.isEmpty() && s.isDetached()) SecureZeroMemory(s.data(), size_t(s.size()) * sizeof(QChar));
    s.clear();
}

// ---------------------------------------------------------------- the two layers
bool Cascade::setKeys(const QByteArray& keys) {
    clear();
    if (keys.size() != KEYS) return false;
    QByteArray a = keys.left(KEY), c = keys.mid(KEY);
    const bool ok = inner_.setKey(a) && outer_.setKey(c);
    wipe(a);
    wipe(c);
    if (!ok) clear();
    return ok;
}

void Cascade::clear() {
    inner_.clear();
    outer_.clear();
}

bool Cascade::seal(const QByteArray& extra, const QByteArray& plain, QByteArray* out) const {
    if (!valid()) return false;
    const QByteArray n1 = random(NONCE), n2 = random(NONCE);
    QByteArray in, both;
    if (!inner_.seal(n1, extra, plain, &in) || !outer_.seal(n2, extra, in, &both)) return false;
    out->clear();
    out->reserve(2 * NONCE + both.size());
    out->append(n1);
    out->append(n2);
    out->append(both);
    return true;
}

bool Cascade::open(const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const {
    if (!valid() || sealed.size() < OVERHEAD) return false;
    QByteArray in;
    if (!outer_.open(sealed.mid(NONCE, NONCE), extra, sealed.mid(2 * NONCE), &in)) return false;
    const bool ok = inner_.open(sealed.left(NONCE), extra, in, plain);
    wipe(in);
    return ok;
}

// ---------------------------------------------------------------- secrets that wait
void Hidden::set(const QByteArray& secret) {
    clear();
    if (secret.isEmpty()) return;
    size_ = int(secret.size());
    const int padded = (size_ + CRYPTPROTECTMEMORY_BLOCK_SIZE - 1) / CRYPTPROTECTMEMORY_BLOCK_SIZE * CRYPTPROTECTMEMORY_BLOCK_SIZE;
    box_ = QByteArray(padded, 0);
    memcpy(box_.data(), secret.constData(), size_t(size_));
    if (!CryptProtectMemory(box_.data(), DWORD(padded), CRYPTPROTECTMEMORY_SAME_PROCESS)) {
        // can't scramble it: it can't be kept either
        wipe(box_);
        size_ = 0;
    }
}

QByteArray Hidden::get() const {
    if (!size_) return {};
    QByteArray open(box_.constData(), box_.size());
    if (!CryptUnprotectMemory(open.data(), DWORD(open.size()), CRYPTPROTECTMEMORY_SAME_PROCESS)) {
        wipe(open);
        return {};
    }
    QByteArray r(open.constData(), size_);
    wipe(open);
    return r;
}

void Hidden::clear() {
    wipe(box_);
    size_ = 0;
}

Gcm::~Gcm() { clear(); }

void Gcm::clear() {
    if (key_) BCryptDestroyKey(static_cast<BCRYPT_KEY_HANDLE>(key_));
    key_ = nullptr;
    wipe(object_);
}

bool Gcm::setKey(const QByteArray& key) {
    clear();
    if (key.size() != KEY || !aes()) return false;
    DWORD need = 0, got = 0;
    if (BCryptGetProperty(aes(), BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&need), sizeof(need), &got, 0) < 0) return false;
    object_ = QByteArray(int(need), 0);
    BCRYPT_KEY_HANDLE h = nullptr;
    if (BCryptGenerateSymmetricKey(aes(), &h, reinterpret_cast<PUCHAR>(object_.data()), ULONG(object_.size()), bytes(key), ULONG(key.size()), 0) < 0) {
        wipe(object_);
        return false;
    }
    key_ = h;
    return true;
}

bool Gcm::seal(const QByteArray& nonce, const QByteArray& extra, const QByteArray& plain, QByteArray* out) const {
    if (!key_ || nonce.size() != NONCE) return false;
    out->resize(plain.size() + TAG);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = bytes(nonce);
    info.cbNonce = ULONG(nonce.size());
    info.pbAuthData = bytes(extra);
    info.cbAuthData = ULONG(extra.size());
    info.pbTag = reinterpret_cast<PUCHAR>(out->data() + plain.size());
    info.cbTag = TAG;
    ULONG n = 0;
    const NTSTATUS s = BCryptEncrypt(static_cast<BCRYPT_KEY_HANDLE>(key_), bytes(plain), ULONG(plain.size()), &info, nullptr, 0,
                                     reinterpret_cast<PUCHAR>(out->data()), ULONG(plain.size()), &n, 0);
    if (s < 0) out->clear();
    return s >= 0;
}

bool Gcm::open(const QByteArray& nonce, const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const {
    if (!key_ || nonce.size() != NONCE || sealed.size() < TAG) return false;
    const int n = int(sealed.size()) - TAG;
    QByteArray tag = sealed.right(TAG);
    plain->resize(n);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = bytes(nonce);
    info.cbNonce = ULONG(nonce.size());
    info.pbAuthData = bytes(extra);
    info.cbAuthData = ULONG(extra.size());
    info.pbTag = reinterpret_cast<PUCHAR>(tag.data());
    info.cbTag = TAG;
    ULONG got = 0;
    const NTSTATUS s = BCryptDecrypt(static_cast<BCRYPT_KEY_HANDLE>(key_), bytes(sealed), ULONG(n), &info, nullptr, 0,
                                     reinterpret_cast<PUCHAR>(plain->data()), ULONG(n), &got, 0);
    if (s < 0) wipe(*plain);
    return s >= 0;
}

QByteArray protectForAccount(const QByteArray& secret, const QByteArray& entropy) {
    DATA_BLOB in{DWORD(secret.size()), bytes(secret)}, ent{DWORD(entropy.size()), bytes(entropy)}, out{};
    if (!CryptProtectData(&in, L"Keepsake", entropy.isEmpty() ? nullptr : &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    QByteArray r(reinterpret_cast<const char*>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return r;
}

bool unprotectForAccount(const QByteArray& blob, const QByteArray& entropy, QByteArray* secret) {
    DATA_BLOB in{DWORD(blob.size()), bytes(blob)}, ent{DWORD(entropy.size()), bytes(entropy)}, out{};
    if (!CryptUnprotectData(&in, nullptr, entropy.isEmpty() ? nullptr : &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    *secret = QByteArray(reinterpret_cast<const char*>(out.pbData), int(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}
}  // namespace crypto

namespace crypto {
namespace {
// part of what Windows Hello seals, from before the app was called Keepsake: it stays as it is
const QByteArray HELLO_LABEL("EG Clipboard: Windows Hello");
}

QByteArray sealWithSignature(const QByteArray& signature, const QByteArray& challenge, const QByteArray& secret) {
    if (signature.size() < 64 || challenge.isEmpty()) return {};
    QByteArray key = hmacSha256(signature, HELLO_LABEL + challenge);
    Gcm g(key);
    wipe(key);
    const QByteArray nonce = random(NONCE);
    QByteArray sealed;
    if (!g.seal(nonce, HELLO_LABEL + challenge, secret, &sealed)) return {};
    return protectForAccount(nonce + sealed, HELLO_LABEL);
}

bool openWithSignature(const QByteArray& signature, const QByteArray& challenge, const QByteArray& sealed, QByteArray* secret) {
    QByteArray inner;
    if (signature.size() < 64 || !unprotectForAccount(sealed, HELLO_LABEL, &inner) || inner.size() < NONCE + TAG) return false;
    QByteArray key = hmacSha256(signature, HELLO_LABEL + challenge);
    Gcm g(key);
    wipe(key);
    const bool ok = g.open(inner.left(NONCE), HELLO_LABEL + challenge, inner.mid(NONCE), secret);
    wipe(inner);
    return ok;
}
}  // namespace crypto
