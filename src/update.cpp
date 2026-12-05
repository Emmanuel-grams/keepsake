#include "update.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QUrl>
#include <QVersionNumber>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <wintrust.h>

#include "crypto.h"
#include "version.h"

namespace update {
namespace {
// the answer of a thread, in the window's thread, if what asked is still there. The guard is made where the question
// was asked (in the window's thread), never in the thread: what asked may be gone by the time it answers
template <typename F>
void answer(const QPointer<QObject>& c, F f) {
    QMetaObject::invokeMethod(qApp, [c, f] {
        if (c) f();
    }, Qt::QueuedConnection);
}

struct Http {  // closes what it holds
    HINTERNET h = nullptr;
    ~Http() {
        if (h) WinHttpCloseHandle(h);
    }
};

std::wstring wide(const QString& s) { return s.toStdWString(); }
const char DOWNLOADS[] = "Keepsake-update-";  // the start of a downloaded installer's folder's name, in TEMP
}  // namespace

QString address() {
    const QString env = qEnvironmentVariable("EGCLIP_UPDATE_URL");
    return env.isEmpty() ? QStringLiteral(EGCLIP_UPDATE_URL) : env;
}

QByteArray publicKey() { return QByteArray::fromBase64(QByteArrayLiteral(EGCLIP_UPDATE_KEY)); }

bool enabled() { return !address().isEmpty() && publicKey().size() == 64; }

int compare(const QString& a, const QString& b) { return QVersionNumber::compare(QVersionNumber::fromString(a), QVersionNumber::fromString(b)); }

bool verify(const QByteArray& manifest, const QByteArray& signature, const QByteArray& key) {
    // the 64 bytes themselves, or base64 (with a line break, as a .sig file has it); raw bytes are never trimmed: a
    // signature may start or end with what looks like a space
    QByteArray sig = signature.size() == 64 ? signature : QByteArray::fromBase64(signature.trimmed());
    if (sig.size() != 64 || key.size() != 64) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        QByteArray blob(sizeof(BCRYPT_ECCKEY_BLOB), 0);
        auto* head = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
        head->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
        head->cbKey = 32;
        blob += key;
        if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &k, reinterpret_cast<PUCHAR>(blob.data()), ULONG(blob.size()), 0) == 0) {
            QByteArray hash = crypto::sha256(manifest);
            ok = BCryptVerifySignature(k, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()), reinterpret_cast<PUCHAR>(sig.data()),
                                       ULONG(sig.size()), 0) == 0;
            BCryptDestroyKey(k);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

bool safeAddress(const QString& url) {
    const QUrl u(url);
    if (!u.isValid() || u.host().isEmpty()) return false;
    if (u.scheme() == u"https") return true;
    return u.scheme() == u"http" && (u.host() == u"localhost" || u.host() == u"127.0.0.1");
}

bool parse(const QByteArray& manifest, Release* r) {
    QJsonParseError err{};
    const QJsonObject o = QJsonDocument::fromJson(manifest, &err).object();
    if (err.error != QJsonParseError::NoError || o.value("app").toString() != u"Keepsake") return false;
    r->version = o.value("version").toString();
    r->url = o.value("url").toString();
    r->notes = o.value("notes").toString().left(2000);
    r->size = qint64(o.value("size").toDouble());
    r->sha256 = QByteArray::fromHex(o.value("sha256").toString().toLatin1());
    return !QVersionNumber::fromString(r->version).isNull() && safeAddress(r->url) && r->size > 0 && r->size < 512ll * 1024 * 1024 && r->sha256.size() == 32;
}

QByteArray fetch(const QString& url, qint64 limit, QString* error, const std::function<bool(qint64, qint64)>& progress) {
    auto fail = [error](const QString& why) {
        if (error) *error = why;
        return QByteArray();
    };
    if (!safeAddress(url)) return fail(QStringLiteral("not a safe address"));
    const QUrl u(url);
    const bool tls = u.scheme() == u"https";
    Http session, connection, request;
    session.h = WinHttpOpen(wide(QStringLiteral("Keepsake/%1").arg(EGCLIP_VERSION)).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) return fail(QStringLiteral("no connection"));
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000 /* TLS 1.3 */;
    if (!WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    connection.h = WinHttpConnect(session.h, wide(u.host()).c_str(), INTERNET_PORT(u.port(tls ? 443 : 80)), 0);
    if (!connection.h) return fail(QStringLiteral("no connection"));
    QString path = u.path(QUrl::FullyEncoded);
    if (u.hasQuery()) path += u'?' + u.query(QUrl::FullyEncoded);
    request.h = WinHttpOpenRequest(connection.h, L"GET", wide(path.isEmpty() ? QStringLiteral("/") : path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, (tls ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_REFRESH);
    if (!request.h) return fail(QStringLiteral("no connection"));
    // no cookies, no saved sign-ins: nothing about the person goes with it
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off));
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.h, nullptr))
        return fail(QStringLiteral("no answer"));
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return fail(QStringLiteral("HTTP %1").arg(status));
    qint64 all = -1;
    DWORD length = 0;
    size = sizeof(length);
    if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &length, &size, WINHTTP_NO_HEADER_INDEX))
        all = length;
    if (all > limit) return fail(QStringLiteral("too big"));
    QByteArray body;
    for (;;) {
        DWORD here = 0;
        if (!WinHttpQueryDataAvailable(request.h, &here)) return fail(QStringLiteral("cut off"));
        if (here == 0) break;
        if (body.size() + qint64(here) > limit) return fail(QStringLiteral("too big"));
        const qsizetype at = body.size();
        body.resize(at + here);
        DWORD got = 0;
        if (!WinHttpReadData(request.h, body.data() + at, here, &got)) return fail(QStringLiteral("cut off"));
        body.resize(at + got);
        if (progress && !progress(body.size(), all)) return fail(QStringLiteral("stopped"));
    }
    return body;
}

void check(const QString& url, const QByteArray& key, const QString& current, QObject* ctx, std::function<void(Found, const Release&, const QString&)> done) {
    std::thread([url, key, current, ctx = QPointer<QObject>(ctx), done] {
        QString error;
        Release r;
        Found found = Found::Failed;
        const QByteArray manifest = fetch(url, 64 * 1024, &error);
        if (!manifest.isEmpty()) {
            const QByteArray sig = fetch(url + QStringLiteral(".sig"), 1024, &error);
            if (!verify(manifest, sig, key)) error = QStringLiteral("the update's signature isn't right");
            else if (!parse(manifest, &r)) error = QStringLiteral("the update's description can't be read");
            else found = compare(r.version, current) > 0 ? Found::Newer : Found::Nothing;
        }
        answer(ctx, [done, found, r, error] { done(found, r, error); });
    }).detach();
}

void check(QObject* ctx, std::function<void(Found, const Release&, const QString&)> done) {
    if (!enabled()) {
        answer(ctx, [done] { done(Found::Nothing, {}, {}); });
        return;
    }
    check(address(), publicKey(), QStringLiteral(EGCLIP_VERSION), ctx, std::move(done));
}

namespace {
// the SHA-1 thumbprint of the certificate that signed file (Authenticode); empty if it isn't signed
QByteArray signer(const QString& file) {
    const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
    HCERTSTORE store = nullptr;
    HCRYPTMSG msg = nullptr;
    QByteArray thumb;
    if (!CryptQueryObject(CERT_QUERY_OBJECT_FILE, path.c_str(), CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED, CERT_QUERY_FORMAT_FLAG_BINARY, 0, nullptr, nullptr,
                          nullptr, &store, &msg, nullptr))
        return {};
    DWORD n = 0;
    if (CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, nullptr, &n)) {
        QByteArray info(int(n), 0);
        if (CryptMsgGetParam(msg, CMSG_SIGNER_CERT_INFO_PARAM, 0, info.data(), &n)) {
            auto* ci = reinterpret_cast<CERT_INFO*>(info.data());
            if (PCCERT_CONTEXT cert = CertFindCertificateInStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_SUBJECT_CERT, ci, nullptr)) {
                DWORD len = 20;
                thumb.resize(20);
                if (!CertGetCertificateContextProperty(cert, CERT_HASH_PROP_ID, thumb.data(), &len)) thumb.clear();
                CertFreeCertificateContext(cert);
            }
        }
    }
    CryptMsgClose(msg);
    CertCloseStore(store, 0);
    return thumb;
}

bool trusted(const QString& file) {
    const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
    WINTRUST_FILE_INFO fi{};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = path.c_str();
    WINTRUST_DATA wd{};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG r = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    return r == ERROR_SUCCESS;
}
}  // namespace

bool sameSigner(const QString& file) {
    const QByteArray mine = signer(QCoreApplication::applicationFilePath());
    if (mine.isEmpty()) return true;  // this one isn't signed: the release key is all there is
    return trusted(file) && signer(file) == mine;
}

void download(const Release& r, QObject* ctx, std::function<void(int)> progress, std::function<void(const QString&, const QString&)> done) {
    std::thread([r, ctx = QPointer<QObject>(ctx), progress, done] {
        QString error;
        int last = -1;
        const QByteArray body = fetch(r.url, r.size, &error, [&](qint64 got, qint64) {
            const int pc = int(got * 100 / qMax<qint64>(1, r.size));
            if (pc != last) {
                last = pc;
                answer(ctx, [progress, pc] { progress(pc); });
            }
            return true;
        });
        QString path;
        if (!body.isEmpty()) {
            if (body.size() != r.size || crypto::sha256(body) != r.sha256) {
                error = QStringLiteral("the download isn't the one that was announced");
            } else {
                // a folder of its own, with a name nobody can guess, so nothing can be put in its place meanwhile
                const QString dir = QDir::tempPath() + u'/' + QLatin1StringView(DOWNLOADS) + QString::fromLatin1(crypto::random(8).toHex());
                QDir().mkpath(dir);
                path = dir + QStringLiteral("/Keepsake-Setup-%1.exe").arg(r.version);
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) {
                    error = QStringLiteral("it can't be saved");
                    path.clear();
                }
                f.close();
                if (!path.isEmpty() && !sameSigner(path)) {
                    error = QStringLiteral("the installer isn't signed by the same publisher");
                    QFile::remove(path);
                    path.clear();
                }
            }
        }
        answer(ctx, [done, path, error] { done(path, error); });
    }).detach();
}

void clearDownloads() {
    // (an installer that's still running can't be removed: it's left for the next time)
    const QDir temp(QDir::tempPath());
    for (const QString& name : temp.entryList({QLatin1StringView(DOWNLOADS) + u'*'}, QDir::Dirs | QDir::NoDotAndDotDot))
        QDir(temp.filePath(name)).removeRecursively();
}

bool install(const QString& setup) {
    const std::wstring file = QDir::toNativeSeparators(setup).toStdWString();
    // as it was installed: for this account or for everyone (the installer remembers), with its own small window
    const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", file.c_str(), L"/SILENT /SUPPRESSMSGBOXES /NORESTART", nullptr, SW_SHOWNORMAL));
    return r > 32;
}
}  // namespace update
