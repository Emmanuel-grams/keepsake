// QR codes, to take an item to a phone: its bytes as they are (UTF-8 text), in the smallest code that holds them,
// with as much error correction as fits in that size (at least Medium). Made after ISO/IEC 18004.
#pragma once
#include <QByteArray>
#include <QImage>
#include <QVector>

namespace qr {
enum class Level { Low, Medium, Quartile, High };

struct Code {
    int version = 0;  // 1 to 40; 0: nothing (too long)
    int size = 0;     // modules on a side: 17 + 4 × version
    Level level = Level::Medium;
    int mask = 0;
    QVector<bool> dark;  // row by row
    bool isNull() const { return version == 0; }
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < size && y < size && dark[y * size + x]; }
};

Code encode(const QByteArray& data, Level least = Level::Medium);
int maxBytes(Level level = Level::Medium);  // the most a code can hold (version 40)
// black on white, each module scale pixels, with the quiet zone of 4 modules around it that readers need
QImage image(const Code& c, int scale);

// the parts, for the tests
int dataCodewords(int version, Level level);
QByteArray errorCorrection(const QByteArray& data, int length);  // Reed-Solomon
int formatBits(Level level, int mask);
int versionBits(int version);
}  // namespace qr
