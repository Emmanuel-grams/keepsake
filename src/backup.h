// Backups, off until the person turns them on (Settings › Backups). Then, every day or every week, the whole history
// goes to a folder they chose (OneDrive, a USB drive) as a .keepsake file locked with a backup password of its own:
// it opens on any PC, with that password, through Import. The newest few are kept; older ones go.
//
// The password itself isn't kept. Its key is (vault::makeKey made it once), protected by the Windows account, so the
// backups are made without asking; on another PC only the password opens them.
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

#include "vault.h"

namespace backup {
QString fileName(const QDateTime& when);                         // "Keepsake backup 2026-12-04 19.30.keepsake", local time
QDateTime timeOf(const QString& fileName);                       // when a backup was made; invalid if it isn't one
QStringList existing(const QString& folder);                     // the backups there, newest first, with their paths
QStringList beyond(const QStringList& newestFirst, int keep);    // the ones to go, when only the newest keep stay
bool due(qint64 last, int days, qint64 now);                     // (an hour early is on time: no drifting later each day)

QByteArray protectKey(const vault::PasswordKey& key);            // for settings: only this Windows account opens it
vault::PasswordKey openKey(const QByteArray& kept);              // invalid if it can't be opened here
}  // namespace backup
