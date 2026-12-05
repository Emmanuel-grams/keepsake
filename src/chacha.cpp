// ChaCha20-Poly1305 (RFC 8439): the outer of Keepsake's two layers of encryption. Windows' CNG has it only on
// some versions, so it is here, written after the RFC and checked against its test vectors (tests.cpp). It is the
// second layer: the inner one, AES-256-GCM, is Windows' own, with a key of its own, so a mistake here could never make
// the history easier to read than AES-256-GCM alone.
#include <cstring>

#include "crypto.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace crypto {
namespace {
inline quint32 rotl(quint32 v, int n) { return (v << n) | (v >> (32 - n)); }
inline quint32 le32(const unsigned char* p) { return quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24; }
inline quint64 le64(const unsigned char* p) { return quint64(le32(p)) | quint64(le32(p + 4)) << 32; }
inline void put32(unsigned char* p, quint32 v) {
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}
inline void put64(unsigned char* p, quint64 v) {
    for (int i = 0; i < 8; ++i) p[i] = (unsigned char)(v >> (8 * i));
}

#define QR(a, b, c, d) \
    a += b; d ^= a; d = rotl(d, 16); \
    c += d; b ^= c; b = rotl(b, 12); \
    a += b; d ^= a; d = rotl(d, 8);  \
    c += d; b ^= c; b = rotl(b, 7);

void block(const quint32 in[16], unsigned char out[64]) {
    quint32 x[16];
    std::memcpy(x, in, sizeof(x));
    for (int i = 0; i < 10; ++i) {
        QR(x[0], x[4], x[8], x[12]) QR(x[1], x[5], x[9], x[13]) QR(x[2], x[6], x[10], x[14]) QR(x[3], x[7], x[11], x[15])
        QR(x[0], x[5], x[10], x[15]) QR(x[1], x[6], x[11], x[12]) QR(x[2], x[7], x[8], x[13]) QR(x[3], x[4], x[9], x[14])
    }
    for (int i = 0; i < 16; ++i) put32(out + 4 * i, x[i] + in[i]);
    SecureZeroMemory(x, sizeof(x));
}
#undef QR

void setup(quint32 s[16], const unsigned char key[32], quint32 counter, const unsigned char nonce[12]) {
    s[0] = 0x61707865;
    s[1] = 0x3320646e;
    s[2] = 0x79622d32;
    s[3] = 0x6b206574;
    for (int i = 0; i < 8; ++i) s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    for (int i = 0; i < 3; ++i) s[13 + i] = le32(nonce + 4 * i);
}

// Poly1305, 44/44/42-bit limbs (as poly1305-donna-64): constant time, no tables
struct Poly {
    quint64 r[3], h[3] = {0, 0, 0}, pad[2];
    unsigned char buf[16];
    int used = 0;

    explicit Poly(const unsigned char key[32]) {
        const quint64 t0 = le64(key), t1 = le64(key + 8);
        r[0] = t0 & 0xffc0fffffffULL;
        r[1] = ((t0 >> 44) | (t1 << 20)) & 0xfffffc0ffffULL;
        r[2] = (t1 >> 24) & 0x00ffffffc0fULL;
        pad[0] = le64(key + 16);
        pad[1] = le64(key + 24);
    }
    ~Poly() {
        SecureZeroMemory(r, sizeof(r));
        SecureZeroMemory(h, sizeof(h));
        SecureZeroMemory(pad, sizeof(pad));
        SecureZeroMemory(buf, sizeof(buf));
    }

    void blocks(const unsigned char* m, size_t n, quint64 hibit) {
        using u128 = unsigned __int128;
        const quint64 r0 = r[0], r1 = r[1], r2 = r[2];
        const quint64 s1 = r1 * (5 << 2), s2 = r2 * (5 << 2);
        quint64 h0 = h[0], h1 = h[1], h2 = h[2];
        while (n >= 16) {
            const quint64 t0 = le64(m), t1 = le64(m + 8);
            h0 += t0 & 0xfffffffffffULL;
            h1 += ((t0 >> 44) | (t1 << 20)) & 0xfffffffffffULL;
            h2 += ((t1 >> 24) & 0x3ffffffffffULL) | hibit;
            const u128 d0 = u128(h0) * r0 + u128(h1) * s2 + u128(h2) * s1;
            u128 d1 = u128(h0) * r1 + u128(h1) * r0 + u128(h2) * s2;
            u128 d2 = u128(h0) * r2 + u128(h1) * r1 + u128(h2) * r0;
            quint64 c = quint64(d0 >> 44);
            h0 = quint64(d0) & 0xfffffffffffULL;
            d1 += c;
            c = quint64(d1 >> 44);
            h1 = quint64(d1) & 0xfffffffffffULL;
            d2 += c;
            c = quint64(d2 >> 42);
            h2 = quint64(d2) & 0x3ffffffffffULL;
            h0 += c * 5;
            c = h0 >> 44;
            h0 &= 0xfffffffffffULL;
            h1 += c;
            m += 16;
            n -= 16;
        }
        h[0] = h0;
        h[1] = h1;
        h[2] = h2;
    }

    void update(const unsigned char* m, size_t n) {
        if (used) {
            const size_t take = qMin<size_t>(16 - used, n);
            std::memcpy(buf + used, m, take);
            used += int(take);
            m += take;
            n -= take;
            if (used < 16) return;
            blocks(buf, 16, quint64(1) << 40);
            used = 0;
        }
        const size_t whole = n & ~size_t(15);
        if (whole) blocks(m, whole, quint64(1) << 40);
        m += whole;
        n -= whole;
        if (n) {
            std::memcpy(buf, m, n);
            used = int(n);
        }
    }

    void finish(unsigned char mac[16]) {
        if (used) {
            buf[used] = 1;
            for (int i = used + 1; i < 16; ++i) buf[i] = 0;
            blocks(buf, 16, 0);
            used = 0;
        }
        quint64 h0 = h[0], h1 = h[1], h2 = h[2], c;
        c = h1 >> 44; h1 &= 0xfffffffffffULL;
        h2 += c; c = h2 >> 42; h2 &= 0x3ffffffffffULL;
        h0 += c * 5; c = h0 >> 44; h0 &= 0xfffffffffffULL;
        h1 += c; c = h1 >> 44; h1 &= 0xfffffffffffULL;
        h2 += c; c = h2 >> 42; h2 &= 0x3ffffffffffULL;
        h0 += c * 5; c = h0 >> 44; h0 &= 0xfffffffffffULL;
        h1 += c;
        // h - p, and whichever of the two is below p
        quint64 g0 = h0 + 5;
        c = g0 >> 44; g0 &= 0xfffffffffffULL;
        quint64 g1 = h1 + c;
        c = g1 >> 44; g1 &= 0xfffffffffffULL;
        quint64 g2 = h2 + c - (quint64(1) << 42);
        c = (g2 >> 63) - 1;
        g0 &= c; g1 &= c; g2 &= c;
        c = ~c;
        h0 = (h0 & c) | g0;
        h1 = (h1 & c) | g1;
        h2 = (h2 & c) | g2;
        // + s
        const quint64 t0 = pad[0], t1 = pad[1];
        h0 += t0 & 0xfffffffffffULL;
        c = h0 >> 44; h0 &= 0xfffffffffffULL;
        h1 += (((t0 >> 44) | (t1 << 20)) & 0xfffffffffffULL) + c;
        c = h1 >> 44; h1 &= 0xfffffffffffULL;
        h2 += ((t1 >> 24) & 0x3ffffffffffULL) + c;
        h2 &= 0x3ffffffffffULL;
        put64(mac, h0 | (h1 << 44));
        put64(mac + 8, (h1 >> 20) | (h2 << 24));
    }
};

const unsigned char ZEROS[16] = {};

void tagOf(const unsigned char otk[32], const QByteArray& extra, const unsigned char* c, size_t n, unsigned char tag[16]) {
    Poly p(otk);
    p.update(reinterpret_cast<const unsigned char*>(extra.constData()), size_t(extra.size()));
    if (extra.size() % 16) p.update(ZEROS, 16 - extra.size() % 16);
    p.update(c, n);
    if (n % 16) p.update(ZEROS, 16 - n % 16);
    unsigned char lens[16];
    put64(lens, quint64(extra.size()));
    put64(lens + 8, quint64(n));
    p.update(lens, 16);
    p.finish(tag);
}

void oneTimeKey(const unsigned char key[32], const unsigned char nonce[12], unsigned char otk[32]) {
    quint32 s[16];
    unsigned char b[64];
    setup(s, key, 0, nonce);
    block(s, b);
    std::memcpy(otk, b, 32);
    SecureZeroMemory(b, sizeof(b));
    SecureZeroMemory(s, sizeof(s));
}
}  // namespace

void chacha20(const QByteArray& key, quint32 counter, const QByteArray& nonce, unsigned char* data, qint64 n) {
    if (key.size() != KEY || nonce.size() != NONCE) return;
    quint32 s[16];
    unsigned char b[64];
    setup(s, reinterpret_cast<const unsigned char*>(key.constData()), counter, reinterpret_cast<const unsigned char*>(nonce.constData()));
    while (n > 0) {
        block(s, b);
        const int take = int(qMin<qint64>(64, n));
        for (int i = 0; i < take; ++i) data[i] ^= b[i];
        data += take;
        n -= take;
        ++s[12];
    }
    SecureZeroMemory(b, sizeof(b));
    SecureZeroMemory(s, sizeof(s));
}

QByteArray poly1305(const QByteArray& key, const QByteArray& message) {
    if (key.size() != 32) return {};
    Poly p(reinterpret_cast<const unsigned char*>(key.constData()));
    p.update(reinterpret_cast<const unsigned char*>(message.constData()), size_t(message.size()));
    QByteArray mac(16, 0);
    p.finish(reinterpret_cast<unsigned char*>(mac.data()));
    return mac;
}

ChaCha::~ChaCha() { clear(); }

void ChaCha::clear() { wipe(key_); }

bool ChaCha::setKey(const QByteArray& key) {
    clear();
    if (key.size() != KEY) return false;
    key_ = QByteArray(key.constData(), key.size());  // our own copy, so wipe() reaches it
    return true;
}

bool ChaCha::seal(const QByteArray& nonce, const QByteArray& extra, const QByteArray& plain, QByteArray* out) const {
    if (!valid() || nonce.size() != NONCE) return false;
    const auto* k = reinterpret_cast<const unsigned char*>(key_.constData());
    const auto* nn = reinterpret_cast<const unsigned char*>(nonce.constData());
    *out = QByteArray(plain.constData(), plain.size());
    out->resize(plain.size() + TAG);
    auto* o = reinterpret_cast<unsigned char*>(out->data());
    chacha20(key_, 1, nonce, o, plain.size());
    unsigned char otk[32];
    oneTimeKey(k, nn, otk);
    tagOf(otk, extra, o, size_t(plain.size()), o + plain.size());
    SecureZeroMemory(otk, sizeof(otk));
    return true;
}

bool ChaCha::open(const QByteArray& nonce, const QByteArray& extra, const QByteArray& sealed, QByteArray* plain) const {
    if (!valid() || nonce.size() != NONCE || sealed.size() < TAG) return false;
    const auto* k = reinterpret_cast<const unsigned char*>(key_.constData());
    const auto* nn = reinterpret_cast<const unsigned char*>(nonce.constData());
    const qint64 n = sealed.size() - TAG;
    const auto* c = reinterpret_cast<const unsigned char*>(sealed.constData());
    unsigned char otk[32], want[16];
    oneTimeKey(k, nn, otk);
    tagOf(otk, extra, c, size_t(n), want);
    SecureZeroMemory(otk, sizeof(otk));
    unsigned char diff = 0;  // compared in constant time
    for (int i = 0; i < TAG; ++i) diff |= want[i] ^ c[n + i];
    if (diff) return false;
    *plain = QByteArray(sealed.constData(), int(n));
    chacha20(key_, 1, nonce, reinterpret_cast<unsigned char*>(plain->data()), n);
    return true;
}
}  // namespace crypto
