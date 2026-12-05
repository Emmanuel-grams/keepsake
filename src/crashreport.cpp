#include "crashreport.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QDebug>
#include <csignal>

#include "version.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace crash {
namespace {
// everything the handler needs is ready before it runs: it allocates nothing and calls nothing but Windows
wchar_t g_folder[MAX_PATH];
char g_text[16384];
int g_used = 0;
DWORD g_mainThread = 0;
char g_fatal[512];  // the last fatal message of Qt's, if it was one (qFatal, then abort)
volatile LONG g_writing = 0;

void put(const char* s) {
    while (*s && g_used < int(sizeof(g_text)) - 1) g_text[g_used++] = *s++;
}

void putHex(DWORD64 v, int digits = 0) {
    char b[17];
    int n = 0;
    do {
        b[n++] = "0123456789abcdef"[v & 15];
        v >>= 4;
    } while ((v || n < digits) && n < 16);
    put("0x");
    char out[17];
    for (int i = 0; i < n; ++i) out[i] = b[n - 1 - i];
    out[n] = 0;
    put(out);
}

void putNum(DWORD v, int digits = 0) {
    char b[11];
    int n = 0;
    do {
        b[n++] = char('0' + v % 10);
        v /= 10;
    } while ((v || n < digits) && n < 10);
    char out[11];
    for (int i = 0; i < n; ++i) out[i] = b[n - 1 - i];
    out[n] = 0;
    put(out);
}

// "Keepsake.exe+0x1a2b3": which program or DLL, and where in it; no paths
void putPlace(DWORD64 pc) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(pc), &m) || !m) {
        putHex(pc);
        return;
    }
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(m, path, MAX_PATH);
    int start = 0;
    for (DWORD i = 0; i < n; ++i)
        if (path[i] == L'\\' || path[i] == L'/') start = int(i) + 1;
    char name[MAX_PATH];
    int k = 0;
    for (DWORD i = DWORD(start); i < n && k < MAX_PATH - 1; ++i) name[k++] = path[i] < 128 ? char(path[i]) : '?';
    name[k] = 0;
    put(name);
    put("+");
    putHex(pc - DWORD64(m));
}

DWORD osBuild(DWORD* major, DWORD* minor) {
    // GetVersionEx says 6.2 to programs without a manifest that names Windows 10; ntdll's RtlGetVersion doesn't lie
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) f(&v);
    *major = v.dwMajorVersion;
    *minor = v.dwMinorVersion;
    return v.dwBuildNumber;
}

void walk(CONTEXT ctx) {
    put("Stack:\r\n");
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    for (int i = 0; i < 48 && ctx.Rip; ++i) {
        put("  ");
        putPlace(ctx.Rip);
        put("\r\n");
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
        if (f) {
            PVOID data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, f, &ctx, &data, &frame, nullptr);
        } else {
            // a leaf function: the return address is on top of the stack (if the stack is still the thread's)
            if (ctx.Rsp < low || ctx.Rsp + 8 > high) break;
            ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
            ctx.Rsp += 8;
        }
    }
}

void write(const char* what, const CONTEXT* ctx, const EXCEPTION_RECORD* rec) {
    if (InterlockedExchange(&g_writing, 1)) return;  // one report, even if two threads fail at once
    g_used = 0;
    SYSTEMTIME t;
    GetLocalTime(&t);
    DWORD major = 0, minor = 0;
    const DWORD build = osBuild(&major, &minor);
    put("Keepsake " EGCLIP_VERSION " stopped: ");
    put(what);
    put("\r\nWhen: ");
    putNum(t.wYear, 4), put("-"), putNum(t.wMonth, 2), put("-"), putNum(t.wDay, 2), put(" "), putNum(t.wHour, 2), put(":"), putNum(t.wMinute, 2);
    put("\r\nWindows: "), putNum(major), put("."), putNum(minor), put("."), putNum(build);
    put("\r\nThread: "), put(GetCurrentThreadId() == g_mainThread ? "the window's" : "another");
    if (rec) {
        put("\r\nError: "), putHex(rec->ExceptionCode, 8), put(" at "), putPlace(DWORD64(rec->ExceptionAddress));
        if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
            const ULONG_PTR how = rec->ExceptionInformation[0];
            put(how == 0 ? ", reading " : how == 1 ? ", writing " : ", running "), putHex(rec->ExceptionInformation[1]);
        }
    }
    if (g_fatal[0]) put("\r\nMessage: "), put(g_fatal);
    put("\r\n");
    if (ctx) walk(*ctx);

    wchar_t file[MAX_PATH + 64];
    CreateDirectoryW(g_folder, nullptr);
    wsprintfW(file, L"%s\\crash %04u-%02u-%02u %02u.%02u.%02u.txt", g_folder, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD done = 0;
        WriteFile(h, g_text, DWORD(g_used), &done, nullptr);
        CloseHandle(h);
    }
}

LONG WINAPI onException(EXCEPTION_POINTERS* e) {
    write("an error it couldn't recover from", e->ContextRecord, e->ExceptionRecord);
    return EXCEPTION_EXECUTE_HANDLER;  // it ends here, without Windows' own "stopped working"
}

void onAbort(int) {
    CONTEXT c{};
    RtlCaptureContext(&c);
    write("it gave up (abort)", &c, nullptr);
    TerminateProcess(GetCurrentProcess(), 3);
}

QtMessageHandler g_previous = nullptr;
void onMessage(QtMsgType type, const QMessageLogContext& ctx, const QString& text) {
    if (type == QtFatalMsg) {
        const QByteArray m = text.left(int(sizeof(g_fatal)) - 1).toUtf8().left(int(sizeof(g_fatal)) - 1);
        memcpy(g_fatal, m.constData(), size_t(m.size()));
        g_fatal[m.size()] = 0;
    }
    if (g_previous) g_previous(type, ctx, text);
}
}  // namespace

void install(const QString& dir) {
    const QString native = QDir::toNativeSeparators(dir);
    const int n = int(qMin<qsizetype>(native.size(), MAX_PATH - 1));
    memcpy(g_folder, native.utf16(), size_t(n) * sizeof(wchar_t));
    g_folder[n] = 0;
    g_mainThread = GetCurrentThreadId();
    ULONG room = 64 * 1024;  // so the report can still be written when the stack has run out
    SetThreadStackGuarantee(&room);
    SetUnhandledExceptionFilter(onException);
    std::signal(SIGABRT, onAbort);
    g_previous = qInstallMessageHandler(onMessage);
}

QString folder() { return QString::fromWCharArray(g_folder); }

QStringList unseen() {
    QStringList r;
    const QFileInfoList files = QDir(folder()).entryInfoList({QStringLiteral("crash *.txt")}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QFileInfo& f : files) r << f.absoluteFilePath();
    return r;
}

void markSeen() {
    QDir d(folder());
    d.mkpath(QStringLiteral("seen"));
    for (const QString& f : unseen()) QFile::rename(f, d.filePath(QStringLiteral("seen/") + QFileInfo(f).fileName()));
    const QFileInfoList seen = QDir(d.filePath(QStringLiteral("seen"))).entryInfoList({QStringLiteral("crash *.txt")}, QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = 20; i < seen.size(); ++i) QFile::remove(seen[i].absoluteFilePath());
}

QString read(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.read(64 * 1024)).replace(QStringLiteral("\r\n"), QStringLiteral("\n")).trimmed();
}

QString windowsVersion() {
    DWORD major = 0, minor = 0;
    const DWORD build = osBuild(&major, &minor);
    return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(build);
}

bool canReport() { return QStringLiteral(EGCLIP_REPORT_URL).startsWith(QStringLiteral("https://")); }

QString reportUrl(const QString& title, const QString& body) {
    if (!canReport()) return {};
    // each part encoded on its own, so an "&" or "=" in the text stays text
    return QStringLiteral(EGCLIP_REPORT_URL "?title=") + QString::fromLatin1(QUrl::toPercentEncoding(title)) + QStringLiteral("&body=") +
           QString::fromLatin1(QUrl::toPercentEncoding(body));
}

void crashForTesting() {
    volatile int* nowhere = nullptr;
    *nowhere = 1;
}
}  // namespace crash
