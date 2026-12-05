#include "backup.h"

#include <QDir>
#include <QFileInfo>
#include <QTimeZone>
#include <algorithm>

#include "crypto.h"

namespace backup {
namespace {
const QString PREFIX = QStringLiteral("Keepsake backup ");
const QString SUFFIX = QStringLiteral(".keepsake");
const QString FORMAT = QStringLiteral("yyyy-MM-dd HH.mm");
const QByteArray ENTROPY("Keepsake backup key");
}  // namespace

QString fileName(const QDateTime& when) { return PREFIX + when.toLocalTime().toString(FORMAT) + SUFFIX; }

QDateTime timeOf(const QString& name) {
    const QString n = QFileInfo(name).fileName();
    if (!n.startsWith(PREFIX, Qt::CaseInsensitive) || !n.endsWith(SUFFIX, Qt::CaseInsensitive)) return {};
    QString when = n.mid(PREFIX.size(), n.size() - PREFIX.size() - SUFFIX.size());
    // two in the same minute: "… 19.30 (2).keepsake"
    if (const int paren = int(when.indexOf(u" (")); paren > 0) when.truncate(paren);
    QDateTime t = QDateTime::fromString(when, FORMAT);
    if (t.isValid()) t.setTimeZone(QTimeZone::LocalTime);
    return t;
}

QStringList existing(const QString& folder) {
    struct Found {
        QDateTime when;
        int n;  // two in one minute: "(2)" was made after the one without
        QString path;
    };
    QList<Found> found;
    const QFileInfoList files = QDir(folder).entryInfoList({PREFIX + QStringLiteral("*") + SUFFIX}, QDir::Files);
    for (const QFileInfo& f : files) {
        const QDateTime t = timeOf(f.fileName());
        if (!t.isValid()) continue;
        const QString name = f.completeBaseName();
        int n = 1;
        if (name.endsWith(u')')) n = name.mid(name.lastIndexOf(u'(') + 1).chopped(1).toInt();
        found.append({t, qMax(n, 1), f.absoluteFilePath()});
    }
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.when != b.when ? a.when > b.when : a.n > b.n; });
    QStringList r;
    for (const Found& f : found) r << f.path;
    return r;
}

QStringList beyond(const QStringList& newestFirst, int keep) { return keep > 0 ? newestFirst.mid(keep) : QStringList(); }

bool due(qint64 last, int days, qint64 now) {
    if (last <= 0 || now < last) return true;  // never, or the clock went back
    constexpr qint64 HOUR = 3600 * 1000;
    return now - last >= qint64(qMax(days, 1)) * 24 * HOUR - HOUR;
}

QByteArray protectKey(const vault::PasswordKey& key) {
    if (!key.valid()) return {};
    QByteArray plain = key.save();
    const QByteArray kept = crypto::protectForAccount(plain, ENTROPY);
    crypto::wipe(plain);
    return kept;
}

vault::PasswordKey openKey(const QByteArray& kept) {
    QByteArray plain;
    if (kept.isEmpty() || !crypto::unprotectForAccount(kept, ENTROPY, &plain)) return {};
    vault::PasswordKey k = vault::PasswordKey::load(plain);
    crypto::wipe(plain);
    return k;
}
}  // namespace backup
