// What Keepsake asks of Windows' own newer parts (WinRT), straight through their interfaces: no extra DLLs.
// Each call runs on a thread of its own, and its answer comes back in ctx's thread (if ctx is still there).
#pragma once
#include <QByteArray>
#include <QImage>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

// Windows Hello: a key of Keepsake's own, kept by Windows (in the PC's security chip, where there is one), that
// signs only after the person shows their face, finger or PIN. The same data always gives the same signature: a key
// made from it opens what was locked with it, and nothing else can make it.
namespace hello {
enum class Result { Ok, Canceled, Unavailable, Failed };
void available(QObject* ctx, std::function<void(bool)> done);  // set up on this PC, for this account
// create: a new key in place of any old one (when it's turned on); else the one there is
void sign(const QByteArray& data, bool create, QObject* ctx, std::function<void(Result, const QByteArray& signature)> done);
void forget();  // the key goes (when it's turned off)
}  // namespace hello

// The text in a picture, read by Windows: in every language it has text recognition for, and the reading that fits
// best is the one. More languages are parts of Windows it downloads (add).
namespace ocr {
void available(QObject* ctx, std::function<void(bool)> done);
void languages(QObject* ctx, std::function<void(const QStringList& tags)> done);  // the ones Windows reads now: "en-US"…
// the picture is wiped once it's read, when nothing else holds it (it may be part of the screen)
void read(QImage picture, QObject* ctx, std::function<void(bool ok, const QString& text)> done);

// how well a reading fits, for a reader of this script ("Latn", "Cyrl", "Jpan"…): the best one is kept
double fit(const QString& text, const QString& script);
QString joinSigns(const QString& line);  // Chinese and Japanese without the spaces Windows puts between their signs

QStringList offered();  // the languages Windows can add text recognition for
enum class Added { Yes, Declined, NotOffered, Failed };
// Windows asks for an administrator's permission first, then downloads them: that can take minutes
void add(const QStringList& tags, QObject* ctx, std::function<void(Added)> done);
}  // namespace ocr

// Windows' own clipboard history (Win+V), when it's on: what it kept, to bring into Keepsake. Up to 25 items of text
// (with its formatting) and pictures, each with the time it was copied.
namespace winclip {
struct Item {
    qint64 time = 0;     // when it was copied: ms since 1970, UTC
    QString text;
    QString html;        // as Windows keeps it: CF_HTML, with its header (transfer::htmlOfClipboard)
    QByteArray picture;  // as Windows keeps it, a BMP or a PNG
};
enum class State { Ok, Off, Denied, Failed };
// whether it's on, and how many items it has now
void count(QObject* ctx, std::function<void(State, int n)> done);
void read(QObject* ctx, std::function<void(State, QList<Item> items)> done);
}  // namespace winclip
