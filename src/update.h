// Updates, for builds that know where to look (build.ps1 -UpdateUrl, with the release key's public half in
// installer\update-key.txt). Nothing else is ever sent or fetched: once a day at most, Keepsake asks that address
// for a small file saying what the newest version is, and nothing about the person goes with it.
//
// What it gets is believed only if it's signed with Keepsake's release key (ECDSA P-256, made by tools\update-key.ps1
// and kept in its maker's Windows key store, with a backup locked by a password). The file names the installer,
// its size and its SHA-256; the installer is used only if it's exactly that, and, when this Keepsake is signed
// with a certificate (Authenticode), only if it's signed by the same one. Older versions are never offered.
#pragma once
#include <QByteArray>
#include <QObject>
#include <QString>
#include <functional>

namespace update {
struct Release {
    QString version, url, notes;
    QByteArray sha256;  // of the installer
    qint64 size = 0;
};

bool enabled();         // this build knows where to look
QString address();      // where; EGCLIP_UPDATE_URL can say elsewhere (for testing): the key still decides
QByteArray publicKey(); // the release key's public half: X and Y, 64 bytes

int compare(const QString& a, const QString& b);  // versions, by their numbers: <0, 0, >0
// manifest: the JSON file; signature: its ECDSA P-256 signature over SHA-256, r and s (64 bytes, as base64 or not)
bool verify(const QByteArray& manifest, const QByteArray& signature, const QByteArray& publicKey);
bool parse(const QByteArray& manifest, Release* r);  // also: for Keepsake, an https address (or this PC's)
bool safeAddress(const QString& url);  // https, or http to this PC itself (for testing)

// fetched with Windows' own HTTP (WinHTTP); limit: no bigger than this. progress may say stop (false)
QByteArray fetch(const QString& url, qint64 limit, QString* error, const std::function<bool(qint64 got, qint64 all)>& progress = {});

enum class Found { Nothing, Newer, Failed };
// from address(), checked against publicKey() and this version. done: in ctx's thread
void check(QObject* ctx, std::function<void(Found, const Release&, const QString& error)> done);
void check(const QString& url, const QByteArray& key, const QString& current, QObject* ctx, std::function<void(Found, const Release&, const QString& error)> done);
// the installer, into a folder of its own in TEMP, checked as said above. done: its path, or why not
void download(const Release& r, QObject* ctx, std::function<void(int percent)> progress, std::function<void(const QString& path, const QString& error)> done);
bool sameSigner(const QString& file);  // signed by the certificate this program is signed with, if it is signed
bool install(const QString& setup);    // runs the installer; it closes Keepsake itself and starts it again
void clearDownloads();                 // installers downloaded before: used by now, or not wanted
}  // namespace update
