// Argon2id (RFC 9106) and the BLAKE2b it is made of (RFC 7693): how a password becomes a key. Argon2id needs a lot of
// memory for every guess (64 MB here), so trying passwords on graphics cards or special chips is slow and expensive,
// unlike PBKDF2, which they compute by the billion. Checked against the RFCs' test vectors (tests.cpp).
#include <cstring>
#include <thread>
#include <vector>

#include "crypto.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace crypto {
namespace {
inline quint64 rotr(quint64 v, int n) { return (v >> n) | (v << (64 - n)); }
inline quint64 le64(const unsigned char* p) {
    quint64 v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
inline void put64(unsigned char* p, quint64 v) {
    for (int i = 0; i < 8; ++i) p[i] = (unsigned char)(v >> (8 * i));
}
inline void put32(unsigned char* p, quint32 v) {
    for (int i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}

// ---------------------------------------------------------------- BLAKE2b
const quint64 IV[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                       0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
const unsigned char SIGMA[12][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}};

class Blake2b {
public:
    explicit Blake2b(int outLen) : out_(outLen) {
        std::memcpy(h_, IV, sizeof(h_));
        h_[0] ^= 0x01010000ULL ^ quint64(outLen);
    }
    ~Blake2b() {
        SecureZeroMemory(h_, sizeof(h_));
        SecureZeroMemory(buf_, sizeof(buf_));
    }
    void update(const void* data, size_t n) {
        auto* in = static_cast<const unsigned char*>(data);
        while (n > 0) {
            if (used_ == 128) {  // the last block waits: it is compressed differently
                count(128);
                compress(false);
                used_ = 0;
            }
            const size_t take = qMin<size_t>(128 - used_, n);
            std::memcpy(buf_ + used_, in, take);
            used_ += take;
            in += take;
            n -= take;
        }
    }
    void update(const QByteArray& b) { update(b.constData(), size_t(b.size())); }
    void u32(quint32 v) {
        unsigned char b[4];
        put32(b, v);
        update(b, 4);
    }
    void final(unsigned char* out) {
        count(used_);
        std::memset(buf_ + used_, 0, 128 - used_);
        compress(true);
        unsigned char all[64];
        for (int i = 0; i < 8; ++i) put64(all + 8 * i, h_[i]);
        std::memcpy(out, all, size_t(out_));
        SecureZeroMemory(all, sizeof(all));
    }

private:
    void count(size_t n) {
        t_[0] += n;
        if (t_[0] < n) ++t_[1];
    }
    void compress(bool last) {
        quint64 m[16], v[16];
        for (int i = 0; i < 16; ++i) m[i] = le64(buf_ + 8 * i);
        for (int i = 0; i < 8; ++i) {
            v[i] = h_[i];
            v[i + 8] = IV[i];
        }
        v[12] ^= t_[0];
        v[13] ^= t_[1];
        if (last) v[14] = ~v[14];
        auto g = [&](int a, int b, int c, int d, quint64 x, quint64 y) {
            v[a] = v[a] + v[b] + x;
            v[d] = rotr(v[d] ^ v[a], 32);
            v[c] = v[c] + v[d];
            v[b] = rotr(v[b] ^ v[c], 24);
            v[a] = v[a] + v[b] + y;
            v[d] = rotr(v[d] ^ v[a], 16);
            v[c] = v[c] + v[d];
            v[b] = rotr(v[b] ^ v[c], 63);
        };
        for (int r = 0; r < 12; ++r) {
            const unsigned char* s = SIGMA[r];
            g(0, 4, 8, 12, m[s[0]], m[s[1]]);
            g(1, 5, 9, 13, m[s[2]], m[s[3]]);
            g(2, 6, 10, 14, m[s[4]], m[s[5]]);
            g(3, 7, 11, 15, m[s[6]], m[s[7]]);
            g(0, 5, 10, 15, m[s[8]], m[s[9]]);
            g(1, 6, 11, 12, m[s[10]], m[s[11]]);
            g(2, 7, 8, 13, m[s[12]], m[s[13]]);
            g(3, 4, 9, 14, m[s[14]], m[s[15]]);
        }
        for (int i = 0; i < 8; ++i) h_[i] ^= v[i] ^ v[i + 8];
        SecureZeroMemory(m, sizeof(m));
        SecureZeroMemory(v, sizeof(v));
    }

    quint64 h_[8], t_[2] = {0, 0};
    unsigned char buf_[128];
    size_t used_ = 0;
    int out_;
};

// H' of RFC 9106: a hash of any length, from 64-byte ones
void hashLong(unsigned char* out, quint32 outLen, const unsigned char* in, size_t inLen) {
    if (outLen <= 64) {
        Blake2b b{int(outLen)};
        b.u32(outLen);
        b.update(in, inLen);
        b.final(out);
        return;
    }
    unsigned char v[64];
    {
        Blake2b b(64);
        b.u32(outLen);
        b.update(in, inLen);
        b.final(v);
    }
    std::memcpy(out, v, 32);
    out += 32;
    quint32 left = outLen - 32;
    while (left > 64) {
        Blake2b b(64);
        b.update(v, 64);
        b.final(v);
        std::memcpy(out, v, 32);
        out += 32;
        left -= 32;
    }
    Blake2b b{int(left)};
    b.update(v, 64);
    b.final(out);
    SecureZeroMemory(v, sizeof(v));
}

// ---------------------------------------------------------------- Argon2
struct Block {
    quint64 v[128];
};

inline quint64 mul(quint64 x, quint64 y) { return x + y + 2 * ((x & 0xffffffffULL) * (y & 0xffffffffULL)); }

inline void gb(quint64& a, quint64& b, quint64& c, quint64& d) {
    a = mul(a, b);
    d = rotr(d ^ a, 32);
    c = mul(c, d);
    b = rotr(b ^ c, 24);
    a = mul(a, b);
    d = rotr(d ^ a, 16);
    c = mul(c, d);
    b = rotr(b ^ c, 63);
}

inline void round16(quint64& v0, quint64& v1, quint64& v2, quint64& v3, quint64& v4, quint64& v5, quint64& v6, quint64& v7, quint64& v8, quint64& v9,
                    quint64& v10, quint64& v11, quint64& v12, quint64& v13, quint64& v14, quint64& v15) {
    gb(v0, v4, v8, v12);
    gb(v1, v5, v9, v13);
    gb(v2, v6, v10, v14);
    gb(v3, v7, v11, v15);
    gb(v0, v5, v10, v15);
    gb(v1, v6, v11, v12);
    gb(v2, v7, v8, v13);
    gb(v3, v4, v9, v14);
}

// next = G(prev, ref), or next ^= G(prev, ref) after the first pass
void fill(const Block& prev, const Block& ref, Block& next, bool withXor) {
    Block r, keep;
    for (int i = 0; i < 128; ++i) r.v[i] = ref.v[i] ^ prev.v[i];
    keep = r;
    if (withXor)
        for (int i = 0; i < 128; ++i) keep.v[i] ^= next.v[i];
    quint64* v = r.v;
    for (int i = 0; i < 8; ++i) {
        quint64* w = v + 16 * i;
        round16(w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15]);
    }
    for (int i = 0; i < 8; ++i) {
        const int k = 2 * i;
        round16(v[k], v[k + 1], v[k + 16], v[k + 17], v[k + 32], v[k + 33], v[k + 48], v[k + 49], v[k + 64], v[k + 65], v[k + 80], v[k + 81], v[k + 96], v[k + 97],
                v[k + 112], v[k + 113]);
    }
    for (int i = 0; i < 128; ++i) next.v[i] = keep.v[i] ^ r.v[i];
}

struct Instance {
    std::vector<Block> memory;
    quint32 passes, lanes, laneLength, segmentLength, blocks;
};

void fillSegment(Instance& in, quint32 pass, quint32 lane, quint32 slice) {
    const bool independent = pass == 0 && slice < 2;  // Argon2id: the first half of the first pass, as Argon2i
    Block address{}, input{}, zero{};
    auto nextAddresses = [&] {
        ++input.v[6];
        fill(zero, input, address, false);
        fill(zero, address, address, false);
    };
    if (independent) {
        input.v[0] = pass;
        input.v[1] = lane;
        input.v[2] = slice;
        input.v[3] = in.blocks;
        input.v[4] = in.passes;
        input.v[5] = 2;  // Argon2id
    }
    quint32 start = 0;
    if (pass == 0 && slice == 0) {
        start = 2;
        if (independent) nextAddresses();
    }
    quint32 cur = lane * in.laneLength + slice * in.segmentLength + start;
    quint32 prev = cur % in.laneLength == 0 ? cur + in.laneLength - 1 : cur - 1;
    for (quint32 i = start; i < in.segmentLength; ++i, ++cur, ++prev) {
        if (cur % in.laneLength == 1) prev = cur - 1;
        quint64 rnd;
        if (independent) {
            if (i % 128 == 0) nextAddresses();
            rnd = address.v[i % 128];
        } else {
            rnd = in.memory[prev].v[0];
        }
        quint32 refLane = quint32((rnd >> 32) % in.lanes);
        if (pass == 0 && slice == 0) refLane = lane;
        const bool sameLane = refLane == lane;
        // which earlier block: index_alpha of RFC 9106
        quint32 area;
        if (pass == 0) {
            if (slice == 0) area = i - 1;
            else area = sameLane ? slice * in.segmentLength + i - 1 : slice * in.segmentLength - (i == 0 ? 1 : 0);
        } else {
            area = sameLane ? in.laneLength - in.segmentLength + i - 1 : in.laneLength - in.segmentLength - (i == 0 ? 1 : 0);
        }
        quint64 rel = rnd & 0xffffffffULL;
        rel = (rel * rel) >> 32;
        rel = quint64(area) - 1 - ((quint64(area) * rel) >> 32);
        const quint32 begin = pass == 0 ? 0 : (slice == 3 ? 0 : (slice + 1) * in.segmentLength);
        const quint32 refIndex = quint32((begin + rel) % in.laneLength);
        const Block& ref = in.memory[size_t(refLane) * in.laneLength + refIndex];
        fill(in.memory[prev], ref, in.memory[cur], pass != 0);
    }
    SecureZeroMemory(&address, sizeof(address));
    SecureZeroMemory(&input, sizeof(input));
}
}  // namespace

QByteArray blake2b(const QByteArray& data, int outLen) {
    if (outLen < 1 || outLen > 64) return {};
    QByteArray out(outLen, 0);
    Blake2b b(outLen);
    b.update(data);
    b.final(reinterpret_cast<unsigned char*>(out.data()));
    return out;
}

QByteArray argon2id(const QByteArray& password, const QByteArray& salt, quint32 passes, quint32 memoryKiB, quint32 lanes, int outLen, const QByteArray& secret,
                    const QByteArray& extra) {
    if (passes < 1 || lanes < 1 || lanes > 64 || outLen < 4 || memoryKiB < 8 * lanes || memoryKiB > (1u << 22)) return {};
    unsigned char seed[72];
    {
        Blake2b h(64);
        h.u32(lanes);
        h.u32(quint32(outLen));
        h.u32(memoryKiB);
        h.u32(passes);
        h.u32(0x13);  // version 1.3
        h.u32(2);     // Argon2id
        h.u32(quint32(password.size()));
        h.update(password);
        h.u32(quint32(salt.size()));
        h.update(salt);
        h.u32(quint32(secret.size()));
        h.update(secret);
        h.u32(quint32(extra.size()));
        h.update(extra);
        h.final(seed);
    }
    Instance in;
    in.passes = passes;
    in.lanes = lanes;
    in.segmentLength = memoryKiB / (lanes * 4);
    in.blocks = in.segmentLength * lanes * 4;
    in.laneLength = in.segmentLength * 4;
    try {
        in.memory.resize(in.blocks);
    } catch (const std::bad_alloc&) {
        return {};
    }
    unsigned char bytes[1024];
    for (quint32 l = 0; l < lanes; ++l)
        for (quint32 k = 0; k < 2; ++k) {
            put32(seed + 64, k);
            put32(seed + 68, l);
            hashLong(bytes, 1024, seed, sizeof(seed));
            Block& b = in.memory[size_t(l) * in.laneLength + k];
            for (int i = 0; i < 128; ++i) b.v[i] = le64(bytes + 8 * i);
        }
    // the lanes of one slice don't depend on each other: they're filled side by side
    for (quint32 pass = 0; pass < passes; ++pass)
        for (quint32 slice = 0; slice < 4; ++slice) {
            std::vector<std::thread> others;
            for (quint32 l = 1; l < lanes; ++l) others.emplace_back([&in, pass, l, slice] { fillSegment(in, pass, l, slice); });
            fillSegment(in, pass, 0, slice);
            for (std::thread& t : others) t.join();
        }
    Block last = in.memory[in.laneLength - 1];
    for (quint32 l = 1; l < lanes; ++l) {
        const Block& b = in.memory[size_t(l) * in.laneLength + in.laneLength - 1];
        for (int i = 0; i < 128; ++i) last.v[i] ^= b.v[i];
    }
    for (int i = 0; i < 128; ++i) put64(bytes + 8 * i, last.v[i]);
    QByteArray out(outLen, 0);
    hashLong(reinterpret_cast<unsigned char*>(out.data()), quint32(outLen), bytes, sizeof(bytes));
    SecureZeroMemory(in.memory.data(), in.memory.size() * sizeof(Block));
    SecureZeroMemory(&last, sizeof(last));
    SecureZeroMemory(bytes, sizeof(bytes));
    SecureZeroMemory(seed, sizeof(seed));
    return out;
}
}  // namespace crypto
