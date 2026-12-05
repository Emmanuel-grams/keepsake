// Bringing history in from files, and taking it out to plain ones. (The encrypted .keepsake export is the journal's,
// in history.cpp, because pictures come from the history's own file.)
#pragma once
#include <QHash>
#include <QList>
#include <QString>

#include "entry.h"
#include "settings.h"
#include "vault.h"
#include "winrt.h"

namespace transfer {
struct Loaded {
    QList<EntryPtr> items;
    QHash<quint64, QByteArray> pictures;  // PNGs, by the items' ids as they are in the file
    vault::Status status = vault::Status::Ok;
    QString error;  // in words
};

QString openFilter();                       // for the file dialog
bool isVault(const QString& path);          // .keepsake or .egvault
Loaded read(const QString& path, const QString& password = {});  // any kind; safe in any thread
qint64 parseTime(const QString& s);         // ms since 1970, or 0 if it isn't a time

// JSON or CSV, with dates and times; pictures and hidden items stay out. Returns an error in words, or nothing.
QString writePlain(const QString& path, const QList<EntryPtr>& items, bool json);

// The HTML in the clipboard's own format (CF_HTML: a header with the places of the HTML in it, then the HTML), as Qt
// gives it when it's copied: the whole of the HTML, without the marks around the part that was copied
QString htmlOfClipboard(const QString& cfHtml);

// What Windows' own clipboard history kept (winclip::read), made into items as if it had been copied now: what looks
// like a password is hidden (or left out), what is too big is left out, and so are pictures when they aren't kept.
// Made in any thread: pictures are made into PNGs here.
struct FromWindows : Loaded {
    int hidden = 0, left = 0;  // hidden as secret; left out
};
FromWindows fromWindows(const QList<winclip::Item>& clips, const Settings& s);
}  // namespace transfer
