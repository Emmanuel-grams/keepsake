// Makes the installer's pictures from Keepsake's icon (assets/keepsake.png, drawn by tools/draw_icon.py): the tall one
// beside Setup's first and last page, in Windows' dark and light modes, and the small one at the top of the others.
// makepictures <keepsake.png> <folder>  writes wizard-{dark,light}-<width>.png and wizard-small-<size>.png there.
#include <QDir>
#include <QImage>
#include <QPainter>
#include <QRadialGradient>
#include <cstdio>
#include <utility>

namespace {
const QColor ORANGE("#ff7a3d");

QImage scaled(const QImage& icon, int size) {
    return icon.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

// the picture beside the first and last page (164:314): the icon, glowing a little, over a list of what was copied
QImage wizard(const QImage& icon, int w, bool dark) {
    const int h = w * 314 / 164;
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(dark ? QColor("#151517") : QColor("#eeeef1"));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const double u = w / 164.0;  // one unit of the 164-wide design
    const QPointF c(w / 2.0, 104 * u);
    QRadialGradient glow(c, 92 * u);
    QColor o = ORANGE;
    o.setAlphaF(dark ? 0.16 : 0.12);
    glow.setColorAt(0, o);
    o.setAlphaF(0);
    glow.setColorAt(1, o);
    p.fillRect(img.rect(), glow);
    const int tile = qRound(80 * u);
    p.drawImage(QPointF(c.x() - tile / 2.0, c.y() - tile / 2.0), scaled(icon, tile));
    // what was copied, newest first: the first row stands out, the others fade
    const QColor row = dark ? QColor("#242428") : QColor("#ffffff"), line = dark ? QColor("#35353b") : QColor("#d0d0d7");
    for (int i = 0; i < 4; ++i) {
        const QRectF r(22 * u, (176 + i * 30) * u, 120 * u, 22 * u);
        p.setOpacity(1.0 - i * 0.24);
        p.setPen(QPen(i == 0 ? ORANGE : line, 1 * u));
        p.setBrush(row);
        p.drawRoundedRect(r, 5 * u, 5 * u);
        p.setPen(Qt::NoPen);
        p.setBrush(i == 0 ? ORANGE : line);
        p.drawRoundedRect(QRectF(r.left() + 8 * u, r.center().y() - 2 * u, (i % 2 ? 58 : 84) * u, 4 * u), 2 * u, 2 * u);
    }
    p.end();
    return img;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "makepictures <keepsake.png> <folder>\n");
        return 2;
    }
    const QImage icon = QImage(QString::fromLocal8Bit(argv[1])).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (icon.isNull()) {
        std::fprintf(stderr, "makepictures: can't read %s\n", argv[1]);
        return 1;
    }
    const QString dir = QString::fromLocal8Bit(argv[2]);
    QDir().mkpath(dir);
    bool ok = true;
    // in both of Windows' modes, at the sizes Setup's pages have from 100 % to 250 %: it takes the one that fits best
    for (const auto& [name, dark] : {std::pair{"dark", true}, std::pair{"light", false}})
        for (int w : {202, 269, 336, 403, 430, 534})
            ok = ok && wizard(icon, w, dark).save(QStringLiteral("%1/wizard-%2-%3.png").arg(dir, QLatin1String(name)).arg(w));
    for (int s : {58, 77, 97, 124, 159}) ok = ok && scaled(icon, s).save(QStringLiteral("%1/wizard-small-%2.png").arg(dir).arg(s));
    return ok ? 0 : 1;
}
