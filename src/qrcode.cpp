#include "qrcode.h"

#include <QPainter>
#include <algorithm>
#include <cstdlib>

namespace qr {
namespace {
// per level (Low, Medium, Quartile, High) and version: error correction codewords in each block, and how many blocks
constexpr int ECC_PER_BLOCK[4][41] = {
    {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
};
constexpr int BLOCKS[4][41] = {
    {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81},
};

int lv(Level l) { return int(l); }

// modules that carry data and error correction, once the fixed patterns are taken out
int rawModules(int ver) {
    int r = (16 * ver + 128) * ver + 64;
    if (ver >= 2) {
        const int align = ver / 7 + 2;
        r -= (25 * align - 10) * align - 55;
        if (ver >= 7) r -= 36;
    }
    return r;
}

quint8 mul(quint8 x, quint8 y) {  // in GF(2^8), modulo x^8 + x^4 + x^3 + x^2 + 1
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return quint8(z);
}

QByteArray divisor(int degree) {
    QByteArray r(degree, 0);
    r[degree - 1] = 1;
    quint8 root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            r[j] = char(mul(quint8(r[j]), root));
            if (j + 1 < degree) r[j] = char(quint8(r[j]) ^ quint8(r[j + 1]));
        }
        root = mul(root, 0x02);
    }
    return r;
}

QByteArray remainder(const QByteArray& data, const QByteArray& div) {
    QByteArray r(div.size(), 0);
    for (const char c : data) {
        const quint8 factor = quint8(c) ^ quint8(r[0]);
        r.remove(0, 1);
        r.append(char(0));
        for (int i = 0; i < r.size(); ++i) r[i] = char(quint8(r[i]) ^ mul(quint8(div[i]), factor));
    }
    return r;
}

QVector<int> alignments(int ver) {
    if (ver == 1) return {};
    const int n = ver / 7 + 2;
    const int step = (ver * 8 + n * 3 + 5) / (n * 4 - 4) * 2;
    QVector<int> r(n);
    r[0] = 6;
    for (int i = n - 1, pos = ver * 4 + 10; i >= 1; --i, pos -= step) r[i] = pos;
    return r;
}

struct Grid {
    int size;
    QVector<bool> dark, fixed;
    explicit Grid(int s) : size(s), dark(s * s, false), fixed(s * s, false) {}
    void set(int x, int y, bool d) {
        dark[y * size + x] = d;
        fixed[y * size + x] = true;
    }
    bool get(int x, int y) const { return dark[y * size + x]; }
};

void drawFormat(Grid& g, Level level, int mask) {
    const int bits = formatBits(level, mask);
    auto bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
    const int s = g.size;
    for (int i = 0; i <= 5; ++i) g.set(8, i, bit(i));
    g.set(8, 7, bit(6));
    g.set(8, 8, bit(7));
    g.set(7, 8, bit(8));
    for (int i = 9; i < 15; ++i) g.set(14 - i, 8, bit(i));
    for (int i = 0; i < 8; ++i) g.set(s - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; ++i) g.set(8, s - 15 + i, bit(i));
    g.set(8, s - 8, true);  // always dark
}

void drawFixed(Grid& g, int ver, Level level) {
    const int s = g.size;
    for (int i = 0; i < s; ++i) {
        g.set(6, i, i % 2 == 0);
        g.set(i, 6, i % 2 == 0);
    }
    for (const auto& [cx, cy] : {std::pair{3, 3}, std::pair{s - 4, 3}, std::pair{3, s - 4}})
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx) {
                const int x = cx + dx, y = cy + dy;
                if (x < 0 || y < 0 || x >= s || y >= s) continue;
                const int d = std::max(std::abs(dx), std::abs(dy));
                g.set(x, y, d != 2 && d != 4);
            }
    const QVector<int> a = alignments(ver);
    const int n = int(a.size());
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;  // the finders are there
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) g.set(a[i] + dx, a[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
        }
    drawFormat(g, level, 0);  // its place is taken now; the real one comes with the mask
    if (ver >= 7) {
        const int bits = versionBits(ver);
        for (int i = 0; i < 18; ++i) {
            const bool b = ((bits >> i) & 1) != 0;
            const int x = s - 11 + i % 3, y = i / 3;
            g.set(x, y, b);
            g.set(y, x, b);
        }
    }
}

void drawData(Grid& g, const QByteArray& words) {
    const int s = g.size;
    qsizetype i = 0;
    const qsizetype total = words.size() * 8;
    for (int right = s - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;  // the vertical timing pattern
        for (int vert = 0; vert < s; ++vert)
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                const bool upward = ((right + 1) & 2) == 0;
                const int y = upward ? s - 1 - vert : vert;
                if (g.fixed[y * s + x] || i >= total) continue;
                g.dark[y * s + x] = ((quint8(words[i >> 3]) >> (7 - (i & 7))) & 1) != 0;
                ++i;
            }
    }
}

bool masked(int mask, int x, int y) {
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

void applyMask(Grid& g, int mask) {
    for (int y = 0; y < g.size; ++y)
        for (int x = 0; x < g.size; ++x)
            if (!g.fixed[y * g.size + x] && masked(mask, x, y)) g.dark[y * g.size + x] = !g.dark[y * g.size + x];
}

// how hard the code is to read with this mask: long runs, blocks, things that look like finders, too much of one colour
long penalty(const Grid& g) {
    const int s = g.size;
    long p = 0;
    auto line = [&](bool rows) {
        for (int a = 0; a < s; ++a) {
            int run = 0;
            bool last = false;
            for (int b = 0; b < s; ++b) {
                const bool d = rows ? g.get(b, a) : g.get(a, b);
                if (b > 0 && d == last) {
                    ++run;
                } else {
                    if (run >= 5) p += 3 + (run - 5);
                    run = 1;
                    last = d;
                }
            }
            if (run >= 5) p += 3 + (run - 5);
            // 1:1:3:1:1 with four light modules on one side
            static const bool look[7] = {true, false, true, true, true, false, true};
            for (int b = 0; b + 7 <= s; ++b) {
                bool same = true;
                for (int k = 0; k < 7 && same; ++k) same = (rows ? g.get(b + k, a) : g.get(a, b + k)) == look[k];
                if (!same) continue;
                auto light = [&](int from, int to) {
                    for (int k = from; k < to; ++k) {
                        if (k < 0 || k >= s) continue;  // outside is the quiet zone: light
                        if (rows ? g.get(k, a) : g.get(a, k)) return false;
                    }
                    return true;
                };
                if (light(b - 4, b) || light(b + 7, b + 11)) p += 40;
            }
        }
    };
    line(true);
    line(false);
    for (int y = 0; y + 1 < s; ++y)
        for (int x = 0; x + 1 < s; ++x) {
            const bool d = g.get(x, y);
            if (d == g.get(x + 1, y) && d == g.get(x, y + 1) && d == g.get(x + 1, y + 1)) p += 3;
        }
    long darkCount = 0;
    for (const bool d : g.dark) darkCount += d;
    const long total = long(s) * s;
    const long k = (std::abs(darkCount * 20 - total * 10) + total - 1) / total - 1;
    p += std::max(0L, k) * 10;
    return p;
}

int levelBits(Level l) {
    switch (l) {
    case Level::Low: return 1;
    case Level::Medium: return 0;
    case Level::Quartile: return 3;
    case Level::High: return 2;
    }
    return 0;
}
}  // namespace

int dataCodewords(int version, Level level) {
    if (version < 1 || version > 40) return 0;
    return rawModules(version) / 8 - ECC_PER_BLOCK[lv(level)][version] * BLOCKS[lv(level)][version];
}

QByteArray errorCorrection(const QByteArray& data, int length) { return remainder(data, divisor(length)); }

int formatBits(Level level, int mask) {
    const int data = levelBits(level) << 3 | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    return (data << 10 | rem) ^ 0x5412;
}

int versionBits(int version) {
    int rem = version;
    for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    return version << 12 | rem;
}

int maxBytes(Level level) { return (dataCodewords(40, level) * 8 - 4 - 16) / 8; }

Code encode(const QByteArray& data, Level least) {
    // the smallest version that holds it: byte mode, 4 bits for the mode, 8 or 16 for the length
    auto bitsNeeded = [&data](int ver) { return 4 + (ver < 10 ? 8 : 16) + int(data.size()) * 8; };
    int ver = 1;
    while (ver <= 40 && bitsNeeded(ver) > dataCodewords(ver, least) * 8) ++ver;
    if (ver > 40) return {};
    Level level = least;
    for (Level l : {Level::Medium, Level::Quartile, Level::High})
        if (lv(l) > lv(level) && bitsNeeded(ver) <= dataCodewords(ver, l) * 8) level = l;

    // the bits: mode, length, the bytes, an end, and filler up to what the version holds
    const int capacity = dataCodewords(ver, level) * 8;
    QVector<bool> bits;
    auto put = [&bits](quint32 v, int n) {
        for (int i = n - 1; i >= 0; --i) bits.append(((v >> i) & 1) != 0);
    };
    put(0x4, 4);
    put(quint32(data.size()), ver < 10 ? 8 : 16);
    for (const char c : data) put(quint8(c), 8);
    put(0, std::min(4, capacity - int(bits.size())));
    put(0, (8 - int(bits.size()) % 8) % 8);
    for (quint8 pad = 0xEC; int(bits.size()) < capacity; pad ^= 0xEC ^ 0x11) put(pad, 8);
    QByteArray words(bits.size() / 8, 0);
    for (qsizetype i = 0; i < bits.size(); ++i)
        if (bits[i]) words[i >> 3] = char(quint8(words[i >> 3]) | (1 << (7 - (i & 7))));

    // in blocks, each with its error correction, then interleaved
    const int nBlocks = BLOCKS[lv(level)][ver], eccLen = ECC_PER_BLOCK[lv(level)][ver];
    const int raw = rawModules(ver) / 8;
    const int nShort = nBlocks - raw % nBlocks, shortLen = raw / nBlocks;
    const QByteArray div = divisor(eccLen);
    QList<QByteArray> blocks;
    for (int i = 0, k = 0; i < nBlocks; ++i) {
        const int len = shortLen - eccLen + (i < nShort ? 0 : 1);
        QByteArray b = words.mid(k, len);
        k += len;
        const QByteArray ecc = remainder(b, div);
        if (i < nShort) b.append(char(0));
        blocks << b + ecc;
    }
    QByteArray all;
    for (int i = 0; i < blocks.first().size(); ++i)
        for (int j = 0; j < nBlocks; ++j)
            if (i != shortLen - eccLen || j >= nShort) all.append(blocks[j][i]);

    Grid g(ver * 4 + 17);
    drawFixed(g, ver, level);
    drawData(g, all);
    int best = 0;
    long lowest = -1;
    for (int m = 0; m < 8; ++m) {
        applyMask(g, m);
        drawFormat(g, level, m);
        const long p = penalty(g);
        if (lowest < 0 || p < lowest) {
            lowest = p;
            best = m;
        }
        applyMask(g, m);  // back again
    }
    applyMask(g, best);
    drawFormat(g, level, best);

    Code c;
    c.version = ver;
    c.size = g.size;
    c.level = level;
    c.mask = best;
    c.dark = g.dark;
    return c;
}

QImage image(const Code& c, int scale) {
    if (c.isNull() || scale < 1) return {};
    const int side = (c.size + 8) * scale;
    QImage img(side, side, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    for (int y = 0; y < c.size; ++y)
        for (int x = 0; x < c.size; ++x)
            if (c.at(x, y)) p.fillRect((x + 4) * scale, (y + 4) * scale, scale, scale, Qt::black);
    return img;
}
}  // namespace qr
