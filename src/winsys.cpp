#include "winsys.h"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QtGui/qpa/qplatformscreen.h>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <QFileInfo>
#include <QHash>
#include <QMimeData>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QWidget>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <aclapi.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propsys.h>
#include <wtsapi32.h>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace {
const wchar_t* HOST_CLASS = L"Keepsake.Host";
// what tells this Keepsake from another: nothing for the usual one (the installer looks for "Keepsake" and
// Local\Keepsake.Running), or its data folder, when EGCLIP_DATA says another one (to try a build beside the installed
// one). The mutex, the hidden window's title, --show and --quit all go by it
const QString& instance() {
    static const QString s = [] {
        const QString data = qEnvironmentVariable("EGCLIP_DATA");
        return data.isEmpty() ? QString() : QLatin1Char('.') + QString::number(qHash(QDir::cleanPath(data).toLower()), 16);
    }();
    return s;
}
std::wstring runningName() { return (QStringLiteral("Local\\Keepsake.Running") + instance()).toStdWString(); }
std::wstring hostTitle() { return (QStringLiteral("Keepsake") + instance()).toStdWString(); }
constexpr ULONG_PTR HANDOVER = 0xEC1;
constexpr int HOTKEY_ID = 1, NEXT_ID = 2, TEXT_ID = 3, QUICK_ID = 4, WINV_ID = 5;  // (6 was 1.2's first number menu)

QString describe(const QString& path) {
    static QHash<QString, QString> known;
    if (const auto it = known.constFind(path); it != known.constEnd()) return *it;
    QString name;
    const std::wstring w = QDir::toNativeSeparators(path).toStdWString();
    DWORD dummy = 0;
    const DWORD size = GetFileVersionInfoSizeW(w.c_str(), &dummy);
    if (size > 0) {
        QByteArray info(int(size), 0);
        if (GetFileVersionInfoW(w.c_str(), 0, size, info.data())) {
            struct Lang {
                WORD language, page;
            }* langs = nullptr;
            UINT len = 0;
            if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&langs), &len) && len >= sizeof(Lang)) {
                const QString key = QString::asprintf("\\StringFileInfo\\%04x%04x\\FileDescription", langs[0].language, langs[0].page);
                wchar_t* text = nullptr;
                UINT n = 0;
                if (VerQueryValueW(info.data(), reinterpret_cast<const wchar_t*>(key.utf16()), reinterpret_cast<void**>(&text), &n) && n > 1)
                    name = QString::fromWCharArray(text, int(n) - 1).trimmed();
            }
        }
    }
    if (name.isEmpty() || name.size() > 60) name = QFileInfo(path).completeBaseName();
    known.insert(path, name);
    return name;
}

winsys::App appOfWindow(HWND h) {
    if (!h) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return {};
    const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t buf[MAX_PATH * 2];
    DWORD n = MAX_PATH * 2;
    QString path;
    if (QueryFullProcessImageNameW(p, 0, buf, &n)) path = QString::fromWCharArray(buf, int(n));
    CloseHandle(p);
    if (path.isEmpty()) return {};
    return {describe(path), QFileInfo(path).fileName()};
}

bool openClipboard() {
    for (int i = 0; i < 8; ++i) {
        if (OpenClipboard(nullptr)) return true;
        Sleep(8);
    }
    return false;
}

bool vkOf(const QKeySequence& k, UINT* mods, UINT* vk) {
    if (k.isEmpty()) return false;
    const QKeyCombination c = k[0];
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    *mods = MOD_NOREPEAT;
    if (m & Qt::ControlModifier) *mods |= MOD_CONTROL;
    if (m & Qt::ShiftModifier) *mods |= MOD_SHIFT;
    if (m & Qt::AltModifier) *mods |= MOD_ALT;
    if (m & Qt::MetaModifier) *mods |= MOD_WIN;
    const int key = c.key();
    if (key >= Qt::Key_A && key <= Qt::Key_Z) *vk = UINT('A' + (key - Qt::Key_A));
    else if (key >= Qt::Key_0 && key <= Qt::Key_9) *vk = UINT('0' + (key - Qt::Key_0));
    else if (key >= Qt::Key_F1 && key <= Qt::Key_F24) *vk = UINT(VK_F1 + (key - Qt::Key_F1));
    else {
        switch (key) {
        case Qt::Key_Space: *vk = VK_SPACE; break;
        case Qt::Key_Insert: *vk = VK_INSERT; break;
        case Qt::Key_Home: *vk = VK_HOME; break;
        case Qt::Key_End: *vk = VK_END; break;
        case Qt::Key_PageUp: *vk = VK_PRIOR; break;
        case Qt::Key_PageDown: *vk = VK_NEXT; break;
        case Qt::Key_QuoteLeft: *vk = VK_OEM_3; break;
        default: {
            const SHORT s = VkKeyScanW(wchar_t(key));
            if (s == -1) return false;
            *vk = UINT(s & 0xff);
        }
        }
    }
    return (*mods & ~MOD_NOREPEAT) != 0;
}
}  // namespace

namespace winsys {
App clipboardOwner() {
    App a = appOfWindow(GetClipboardOwner());
    if (a.exe.isEmpty()) a = appOfWindow(GetForegroundWindow());  // some apps put things there without an owner
    return a;
}

App appOf(quintptr window) { return appOfWindow(reinterpret_cast<HWND>(window)); }

bool ownsClipboard() {
    DWORD pid = 0;
    if (const HWND h = GetClipboardOwner()) GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

Mark clipboardMark() {
    static const UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    static const UINT ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    static const UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    static const UINT cloud = RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
    if (IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(ignore)) return Mark::Secret;
    if (!IsClipboardFormatAvailable(history) && !IsClipboardFormatAvailable(cloud)) return Mark::None;
    // they say whether Windows' own clipboard history and cloud clipboard may keep it: 0 means no
    if (!openClipboard()) return Mark::Secret;  // can't tell: better not to keep it
    bool no = false;
    for (const UINT f : {history, cloud})
        if (const HANDLE h = GetClipboardData(f)) {
            if (const void* p = GlobalLock(h)) {
                if (GlobalSize(h) >= sizeof(DWORD)) no = no || *static_cast<const DWORD*>(p) == 0;
                GlobalUnlock(h);
            }
        }
    CloseClipboard();
    return no ? Mark::NoHistory : Mark::None;
}

bool isBrowser(const QString& exe) {
    static const QStringList browsers = {"chrome.exe",   "msedge.exe",   "comet.exe",   "brave.exe",    "opera.exe",       "vivaldi.exe",
                                         "firefox.exe",  "arc.exe",      "chromium.exe", "thorium.exe",  "librewolf.exe",   "waterfox.exe",
                                         "floorp.exe",   "zen.exe",      "whale.exe",    "duckduckgo.exe", "iexplore.exe", "mercury.exe",
                                         "sidekick.exe", "dia.exe",      "browser.exe",  "yandex.exe",   "palemoon.exe",    "seamonkey.exe"};
    for (const QString& b : browsers)
        if (exe.compare(b, Qt::CaseInsensitive) == 0) return true;
    return false;
}

void markPrivate(QMimeData* m) {
    const QByteArray zero(4, 0);
    for (const char* f : {"ExcludeClipboardContentFromMonitorProcessing", "CanIncludeInClipboardHistory", "CanUploadToCloudClipboard"})
        m->setData(QStringLiteral("application/x-qt-windows-mime;value=\"%1\"").arg(QLatin1String(f)), zero);
}

quint32 clipboardNumber() { return GetClipboardSequenceNumber(); }

quintptr foreground() { return quintptr(GetForegroundWindow()); }

void pasteInto(quintptr window) {
    const HWND h = reinterpret_cast<HWND>(window);
    if (!IsWindow(h)) return;
    SetForegroundWindow(h);
    QTimer::singleShot(90, qApp, [h] {
        if (GetForegroundWindow() != h) return;  // somebody else came forward: don't paste into it
        QVector<INPUT> in;
        auto key = [&](WORD vk, bool up) {
            INPUT i{};
            i.type = INPUT_KEYBOARD;
            i.ki.wVk = vk;
            i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
            in << i;
        };
        // keys still held from choosing would turn Ctrl+V into something else
        for (WORD vk : {WORD(VK_SHIFT), WORD(VK_MENU), WORD(VK_LWIN), WORD(VK_RWIN)})
            if (GetAsyncKeyState(vk) & 0x8000) key(vk, true);
        key(VK_CONTROL, false);
        key('V', false);
        key('V', true);
        key(VK_CONTROL, true);
        SendInput(UINT(in.size()), in.data(), sizeof(INPUT));
    });
}

void pressTab(quintptr window) {
    const HWND h = reinterpret_cast<HWND>(window);
    if (!IsWindow(h) || GetForegroundWindow() != h) return;
    QVector<INPUT> in;
    auto key = [&](WORD vk, bool up) {
        INPUT i{};
        i.type = INPUT_KEYBOARD;
        i.ki.wVk = vk;
        i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        in << i;
    };
    // a key still held (the shortcut's Win and Alt) would make it Alt+Tab
    for (WORD vk : {WORD(VK_SHIFT), WORD(VK_CONTROL), WORD(VK_MENU), WORD(VK_LWIN), WORD(VK_RWIN)})
        if (GetAsyncKeyState(vk) & 0x8000) key(vk, true);
    key(VK_TAB, false);
    key(VK_TAB, true);
    SendInput(UINT(in.size()), in.data(), sizeof(INPUT));
}

namespace {
// a rectangle in the screen's own pixels, as Qt counts its screens
QRect fromPhysical(const RECT& r) {
    const QPoint c(int((r.left + r.right) / 2), int((r.top + r.bottom) / 2));
    for (QScreen* s : QGuiApplication::screens()) {
        const QRect native = s->handle()->geometry();
        if (!native.contains(c)) continue;
        const double k = s->devicePixelRatio();
        const QPoint origin = s->geometry().topLeft();
        auto map = [&](LONG x, LONG y) { return origin + QPoint(qRound((x - native.left()) / k), qRound((y - native.top()) / k)); };
        return QRect(map(r.left, r.top), map(r.right, r.bottom)).normalized();
    }
    return {};
}

struct CaretAnswer {
    std::mutex m;
    std::condition_variable cv;
    bool done = false, found = false;
    RECT r{};
};
}  // namespace

QRect caretRect(quintptr window, bool quick) {
    const HWND top = reinterpret_cast<HWND>(window);
    if (!IsWindow(top)) return {};
    // apps that show the classic text cursor say where it is
    GUITHREADINFO gi{};
    gi.cbSize = sizeof gi;
    if (GetGUIThreadInfo(GetWindowThreadProcessId(top, nullptr), &gi) && gi.hwndCaret && !IsRectEmpty(&gi.rcCaret)) {
        POINT a{gi.rcCaret.left, gi.rcCaret.top}, b{gi.rcCaret.right, gi.rcCaret.bottom};
        if (ClientToScreen(gi.hwndCaret, &a) && ClientToScreen(gi.hwndCaret, &b)) return fromPhysical(RECT{a.x, a.y, b.x, b.y});
    }
    if (quick) return {};
    // the others (browsers, Office, newer apps) tell assistive technology; asked in a thread of its own, as an app that
    // doesn't answer mustn't hold Keepsake up
    const HWND focus = gi.hwndFocus ? gi.hwndFocus : top;
    auto answer = std::make_shared<CaretAnswer>();
    std::thread([answer, focus] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        RECT r{};
        bool found = false;
        IAccessible* acc = nullptr;
        if (SUCCEEDED(AccessibleObjectFromWindow(focus, DWORD(OBJID_CARET), IID_IAccessible, reinterpret_cast<void**>(&acc))) && acc) {
            VARIANT self;
            VariantInit(&self);
            self.vt = VT_I4;
            self.lVal = CHILDID_SELF;
            long x = 0, y = 0, w = 0, h = 0;
            if (SUCCEEDED(acc->accLocation(&x, &y, &w, &h, self)) && (w > 0 || h > 0) && (x || y)) {
                r = RECT{x, y, x + std::max(1L, w), y + std::max(1L, h)};
                found = true;
            }
            acc->Release();
        }
        if (SUCCEEDED(co)) CoUninitialize();
        {
            std::lock_guard<std::mutex> l(answer->m);
            answer->r = r;
            answer->found = found;
            answer->done = true;
        }
        answer->cv.notify_all();
    }).detach();
    std::unique_lock<std::mutex> l(answer->m);
    if (answer->cv.wait_for(l, std::chrono::milliseconds(250), [&answer] { return answer->done; }) && answer->found) return fromPhysical(answer->r);
    return {};
}

Front front() {
    QUERY_USER_NOTIFICATION_STATE state{};
    if (FAILED(SHQueryUserNotificationState(&state))) return Front::Normal;
    if (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE) return Front::DoNotDisturb;
    return state == QUNS_BUSY ? Front::FullScreen : Front::Normal;
}

void giveFocusBack(quintptr window) {
    const HWND h = reinterpret_cast<HWND>(window);
    if (IsWindow(h)) SetForegroundWindow(h);
}

void bringToFront(QWidget* w) {
    w->show();
    w->setWindowState((w->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    w->raise();
    w->activateWindow();
    const HWND h = reinterpret_cast<HWND>(w->winId());
    if (GetForegroundWindow() != h) {
        // Windows lets only the app in front give the front away; the shortcut makes that us
        const DWORD them = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId();
        AttachThreadInput(them, me, TRUE);
        SetForegroundWindow(h);
        AttachThreadInput(them, me, FALSE);
    }
}

void hideFromCapture(QWidget* w, bool on) {
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(w->winId()), on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
}

void frame(QWidget* w, bool dark) {
    const HWND h = reinterpret_cast<HWND>(w->winId());
    const BOOL d = dark;
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &d, sizeof(d));
}

static QSettings runKey() { return QSettings(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)", QSettings::NativeFormat); }

static QString command(const QString& arg) {
    return QStringLiteral("\"%1\" %2").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()), arg);
}

bool startsWithWindows() { return runKey().value("Keepsake").toString() == command("--hidden"); }

void setStartWithWindows(bool on) {
    QSettings s = runKey();
    if (on) s.setValue("Keepsake", command("--hidden"));
    else s.remove("Keepsake");
}

// ---------------------------------------------------------------- the icon on the desktop
namespace {
// FOLDERID_Desktop and FOLDERID_PublicDesktop (written out: libuuid, which has them, has IID_IAccessible as well, and so has
// oleacc)
const KNOWNFOLDERID desktopFolder = {0xB4BFCC3A, 0xDB2C, 0x424C, {0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}};
const KNOWNFOLDERID publicDesktopFolder = {0xC4AA340D, 0xF20F, 0x4863, {0xAF, 0xEF, 0xF8, 0x7E, 0xF2, 0xE6, 0xBA, 0x25}};

QString knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    QString r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) r = QDir::fromNativeSeparators(QString::fromWCharArray(p));
    CoTaskMemFree(p);
    return r;
}

// the desktops a shortcut to Keepsake may be on: this account's (where Keepsake puts it), and everyone's (where an
// installer for everyone on the PC puts it)
QStringList desktopLinks(const QString& folder) {
    if (!folder.isEmpty()) return {folder + QStringLiteral("/Keepsake.lnk")};
    QStringList r;
    for (const QString& d : {knownFolder(desktopFolder), knownFolder(publicDesktopFolder)})
        if (!d.isEmpty()) r << d + QStringLiteral("/Keepsake.lnk");
    return r;
}

bool fileThere(const QString& path) { return GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16())) != INVALID_FILE_ATTRIBUTES; }

// a shortcut called Keepsake that opens a program called as this one is: ours, wherever that copy of Keepsake is
bool ours(const QString& link) {
    if (!fileThere(link)) return false;
    const QString to = QFileInfo(link).symLinkTarget();
    return to.section(u'/', -1).compare(QCoreApplication::applicationFilePath().section(u'/', -1), Qt::CaseInsensitive) == 0;
}

// as the installer makes it (installer\Keepsake.iss): with Keepsake's AppUserModelID, so Windows groups the window,
// pins and notifications with it
// (the GUIDs written out, as above)
const GUID shellLink = {0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID shellLinkW = {0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID propertyStore = {0x886D8EEB, 0x8CF2, 0x4446, {0x8D, 0x02, 0xCD, 0xBA, 0x1D, 0xBD, 0xCF, 0x99}};
const GUID persistFile = {0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

bool makeLink(const QString& path) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool ok = false;
    IShellLinkW* link = nullptr;
    if (SUCCEEDED(CoCreateInstance(shellLink, nullptr, CLSCTX_INPROC_SERVER, shellLinkW, reinterpret_cast<void**>(&link))) && link) {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        const QString dir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
        link->SetPath(reinterpret_cast<LPCWSTR>(exe.utf16()));
        link->SetWorkingDirectory(reinterpret_cast<LPCWSTR>(dir.utf16()));
        link->SetIconLocation(reinterpret_cast<LPCWSTR>(exe.utf16()), 0);
        link->SetDescription(L"Everything you copy, encrypted, on this PC");
        IPropertyStore* props = nullptr;
        if (SUCCEEDED(link->QueryInterface(propertyStore, reinterpret_cast<void**>(&props))) && props) {
            // PKEY_AppUserModel_ID
            const PROPERTYKEY appId = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};
            PROPVARIANT v;
            PropVariantInit(&v);
            v.vt = VT_LPWSTR;
            v.pwszVal = const_cast<LPWSTR>(L"EG.Keepsake");  // not to be freed: PropVariantClear isn't called
            ok = SUCCEEDED(props->SetValue(appId, v)) && SUCCEEDED(props->Commit());
            props->Release();
        }
        IPersistFile* file = nullptr;
        if (ok && SUCCEEDED(link->QueryInterface(persistFile, reinterpret_cast<void**>(&file))) && file) {
            const QString to = QDir::toNativeSeparators(path);
            ok = SUCCEEDED(file->Save(reinterpret_cast<LPCWSTR>(to.utf16()), TRUE));
            file->Release();
        } else {
            ok = false;
        }
        link->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}
}  // namespace

bool hasDesktopIcon(const QString& folder) {
    for (const QString& l : desktopLinks(folder))
        if (ours(l)) return true;
    return false;
}

bool setDesktopIcon(bool on, const QString& folder) {
    const QStringList links = desktopLinks(folder);
    if (links.isEmpty()) return false;
    if (on) {
        for (const QString& l : links)
            if (ours(l)) return true;  // there is one already: everyone's, perhaps
        if (!makeLink(links.first())) return false;
        SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(links.first()).utf16()), nullptr);
        return true;
    }
    bool gone = true;
    for (const QString& l : links) {
        if (!ours(l)) continue;
        const QString n = QDir::toNativeSeparators(l);
        // everyone's desktop: only an administrator may take things from it
        if (DeleteFileW(reinterpret_cast<LPCWSTR>(n.utf16()))) SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, reinterpret_cast<LPCWSTR>(n.utf16()), nullptr);
        else gone = false;
    }
    return gone;
}

void associate(bool on) {
    QSettings c(R"(HKEY_CURRENT_USER\Software\Classes)", QSettings::NativeFormat);
    const QString open = command("\"%1\"");
    const bool ours = c.value("Keepsake.File/shell/open/command/.").toString() == open && c.value(".keepsake/.").toString() == "Keepsake.File";
    if (on == ours) return;  // as it should be: the registry stays untouched
    if (on) {
        c.setValue(".keepsake/.", "Keepsake.File");
        c.setValue(".keepsake/Content Type", "application/x-keepsake");
        c.setValue("Keepsake.File/.", "Keepsake file");
        c.setValue("Keepsake.File/FriendlyTypeName", "Keepsake file");
        c.setValue("Keepsake.File/DefaultIcon/.", QStringLiteral("\"%1\",1").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
        c.setValue("Keepsake.File/shell/open/command/.", open);
    } else if (c.value("Keepsake.File/shell/open/command/.").toString().contains(QCoreApplication::applicationFilePath().section('/', -1), Qt::CaseInsensitive)) {
        c.remove("Keepsake.File");
        if (c.value(".keepsake/.").toString() == "Keepsake.File") c.remove(".keepsake");
    }
    c.sync();
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

QString keysText(const QKeySequence& k) {
    QString s = k.toString(QKeySequence::PortableText);
    s.replace("Meta+", "Win+");
    return s;
}

void showInFolder(const QString& path) {
    const std::wstring native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(native.c_str())) {
        SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
        ILFree(item);
    }
}

static HANDLE g_running = nullptr;
bool runningAlready() {
    static const bool already = [] {
        // one Keepsake per history: another data folder (EGCLIP_DATA) is another Keepsake
        g_running = CreateMutexW(nullptr, FALSE, runningName().c_str());
        return g_running && GetLastError() == ERROR_ALREADY_EXISTS;
    }();
    return already;
}

void letGoOfRunning() {
    if (g_running) CloseHandle(g_running);
    g_running = nullptr;
}

int handOverAnswer(const QStringList& args) {
    for (int i = 0; i < 40; ++i) {  // it may be starting itself, just now
        if (const HWND h = FindWindowExW(HWND_MESSAGE, nullptr, HOST_CLASS, hostTitle().c_str())) {
            AllowSetForegroundWindow(ASFW_ANY);
            const QString all = args.join(QChar(0));
            COPYDATASTRUCT cd{HANDOVER, DWORD((all.size() + 1) * sizeof(wchar_t)), const_cast<ushort*>(all.utf16())};
            DWORD_PTR r = 0;
            return SendMessageTimeoutW(h, WM_COPYDATA, 0, LPARAM(&cd), SMTO_ABORTIFHUNG, 3000, &r) ? int(r) : 0;
        }
        QThread::msleep(50);
    }
    return 0;
}

bool handOver(const QStringList& args) { return handOverAnswer(args) == 1; }

void tellTerminal(const QString& text) {
    // written where the output goes: a file or a pipe it was sent to, or the terminal it was started from
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
        out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE) return;
    }
    const QString t = text.endsWith(u'\n') ? text : text + u'\n';
    DWORD done = 0;
    if (GetConsoleMode(out, &mode)) {
        WriteConsoleW(out, t.utf16(), DWORD(t.size()), &done, nullptr);
    } else {
        const QByteArray u = t.toUtf8();
        WriteFile(out, u.constData(), DWORD(u.size()), &done, nullptr);
    }
}

bool isRunning() {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, runningName().c_str());
    if (m) CloseHandle(m);
    return m != nullptr;
}

bool waitTillGone(int ms) {
    for (int waited = 0;; waited += 50) {
        const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, runningName().c_str());
        if (!m) return true;
        CloseHandle(m);
        if (waited >= ms) return false;
        Sleep(50);
    }
}

void hardenProcess() {
    // DLLs: the program's folder and System32, not the current folder or the PATH
    SetDllDirectoryW(L"");
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
    // and never from a network share, or from a place that low-integrity programs (a browser's sandbox) can write to
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY image{};
    image.NoRemoteImages = 1;
    image.NoLowMandatoryLabelImages = 1;
    image.PreferSystem32Images = 1;
    SetProcessMitigationPolicy(ProcessImageLoadPolicy, &image, sizeof(image));
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
}

void protectFolder(const QString& dir) {
    // only this account and SYSTEM, inherited by everything inside, nothing from above
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return;
    DWORD need = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &need);
    QByteArray buf(int(need), 0);
    const bool got = need && GetTokenInformation(token, TokenUser, buf.data(), need, &need);
    CloseHandle(token);
    if (!got) return;
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) return;
    const QString sddl = QStringLiteral("D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;%1)").arg(QString::fromWCharArray(sid));
    LocalFree(sid);
    const std::wstring path = QDir::toNativeSeparators(dir).toStdWString();
    // as it should be already: the disk stays untouched
    PSECURITY_DESCRIPTOR now = nullptr;
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr, &now) == ERROR_SUCCESS) {
        LPWSTR text = nullptr;
        bool same = false;
        if (ConvertSecurityDescriptorToStringSecurityDescriptorW(now, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text, nullptr)) {
            same = QString::fromWCharArray(text).replace("D:PAI(", "D:P(") == sddl;
            LocalFree(text);
        }
        LocalFree(now);
        if (same) return;
    }
    PSECURITY_DESCRIPTOR want = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(reinterpret_cast<LPCWSTR>(sddl.utf16()), SDDL_REVISION_1, &want, nullptr)) return;
    BOOL present = FALSE, defaulted = FALSE;
    PACL dacl = nullptr;
    if (GetSecurityDescriptorDacl(want, &present, &dacl, &defaulted) && present)
        SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                              dacl, nullptr);
    LocalFree(want);
}
}  // namespace winsys

// ---------------------------------------------------------------- the hidden window
Host::Host(QObject* parent) : QObject(parent) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = reinterpret_cast<WNDPROC>(&Host::proc);
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = HOST_CLASS;
    RegisterClassExW(&wc);
    const HWND h = CreateWindowExW(0, HOST_CLASS, hostTitle().c_str(), 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    hwnd_ = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(this));
    AddClipboardFormatListener(h);
    WTSRegisterSessionNotification(h, NOTIFY_FOR_THIS_SESSION);
    power_ = RegisterSuspendResumeNotification(h, DEVICE_NOTIFY_WINDOW_HANDLE);
}

Host::~Host() {
    const HWND h = static_cast<HWND>(hwnd_);
    if (registered_) UnregisterHotKey(h, HOTKEY_ID);
    if (nextRegistered_) UnregisterHotKey(h, NEXT_ID);
    if (textRegistered_) UnregisterHotKey(h, TEXT_ID);
    if (quickRegistered_) UnregisterHotKey(h, QUICK_ID);
    for (const Pin& p : std::as_const(pins_))
        if (p.registered) UnregisterHotKey(h, p.id);
    if (winVRegistered_) UnregisterHotKey(h, WINV_ID);
    RemoveClipboardFormatListener(h);
    WTSUnRegisterSessionNotification(h);
    if (power_) UnregisterSuspendResumeNotification(static_cast<HPOWERNOTIFY>(power_));
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    DestroyWindow(h);
}

bool Host::setHotkey(const QKeySequence& keys) {
    const HWND h = static_cast<HWND>(hwnd_);
    if (registered_) UnregisterHotKey(h, HOTKEY_ID);
    registered_ = false;
    keys_ = keys;
    UINT mods = 0, vk = 0;
    if (keys.isEmpty()) return true;
    if (!vkOf(keys, &mods, &vk)) return false;
    registered_ = RegisterHotKey(h, HOTKEY_ID, mods, vk);
    return registered_;
}

bool Host::setNextHotkey(const QKeySequence& keys) {
    const HWND h = static_cast<HWND>(hwnd_);
    if (nextRegistered_) UnregisterHotKey(h, NEXT_ID);
    nextRegistered_ = false;
    nextKeys_ = keys;
    UINT mods = 0, vk = 0;
    if (keys.isEmpty()) return true;
    if (!vkOf(keys, &mods, &vk)) return false;
    nextRegistered_ = RegisterHotKey(h, NEXT_ID, mods, vk);
    return nextRegistered_;
}

bool Host::setTextHotkey(const QKeySequence& keys) {
    const HWND h = static_cast<HWND>(hwnd_);
    if (textRegistered_) UnregisterHotKey(h, TEXT_ID);
    textRegistered_ = false;
    textKeys_ = keys;
    UINT mods = 0, vk = 0;
    if (keys.isEmpty()) return true;
    if (!vkOf(keys, &mods, &vk)) return false;
    textRegistered_ = RegisterHotKey(h, TEXT_ID, mods, vk);
    return textRegistered_;
}

bool Host::setQuickHotkey(const QKeySequence& keys) {
    const HWND h = static_cast<HWND>(hwnd_);
    if (quickRegistered_) UnregisterHotKey(h, QUICK_ID);
    quickRegistered_ = false;
    quickKeys_ = keys;
    UINT mods = 0, vk = 0;
    if (keys.isEmpty()) return true;
    if (!vkOf(keys, &mods, &vk)) return false;
    quickRegistered_ = RegisterHotKey(h, QUICK_ID, mods, vk);
    return quickRegistered_;
}

bool Host::setPinHotkey(quint64 item, const QKeySequence& keys) {
    const HWND h = static_cast<HWND>(hwnd_);
    auto it = pins_.find(item);
    if (it != pins_.end()) {
        if (it->registered && !paused_) UnregisterHotKey(h, it->id);
        if (keys.isEmpty()) {
            pins_.erase(it);
            return true;
        }
    } else {
        if (keys.isEmpty()) return true;
        it = pins_.insert(item, Pin{nextPinId_++, {}, false});
    }
    it->keys = keys;
    it->registered = false;
    UINT mods = 0, vk = 0;
    if (!vkOf(keys, &mods, &vk)) return false;
    it->registered = paused_ || RegisterHotKey(h, it->id, mods, vk);  // paused: registered when Settings lets go
    return it->registered;
}

namespace winsys {
namespace {
const wchar_t* const ADVANCED = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
QString disabledHotkeys() {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, ADVANCED, L"DisabledHotkeys", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return QString::fromWCharArray(buf);
}
}  // namespace

QString withLetter(const QString& letters, QChar c, bool on) {
    QString r;
    for (const QChar ch : letters)
        if (ch.toUpper() != c.toUpper()) r += ch;
    if (on) r += c.toUpper();
    return r;
}

bool winVTaken() { return disabledHotkeys().contains(u'V', Qt::CaseInsensitive); }

bool takeWinV(bool take) {
    const QString now = disabledHotkeys(), next = withLetter(now, u'V', take);
    if (next == now) return true;
    if (next.isEmpty()) {
        const LSTATUS r = RegDeleteKeyValueW(HKEY_CURRENT_USER, ADVANCED, L"DisabledHotkeys");
        return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
    }
    return RegSetKeyValueW(HKEY_CURRENT_USER, ADVANCED, L"DisabledHotkeys", REG_SZ, reinterpret_cast<const wchar_t*>(next.utf16()),
                           DWORD((next.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
}  // namespace winsys

bool Host::setWinV(bool on) {
    const HWND h = static_cast<HWND>(hwnd_);
    winV_ = on;
    if (!on) {
        winVRetry_.stop();
        if (winVRegistered_) UnregisterHotKey(h, WINV_ID);
        winVRegistered_ = false;
        return true;
    }
    if (!winVRegistered_ && !paused_) winVRegistered_ = RegisterHotKey(h, WINV_ID, MOD_WIN | MOD_NOREPEAT, 'V');
    // Windows lets go of it when Explorer starts again (after signing in again, say): until then, tried again now and then
    if (!winVRegistered_ && !winVRetry_.isActive()) {
        winVRetry_.setInterval(20000);
        connect(&winVRetry_, &QTimer::timeout, this, [this] {
            if (!winV_ || winVRegistered_) return winVRetry_.stop();
            if (!paused_ && (winVRegistered_ = RegisterHotKey(static_cast<HWND>(hwnd_), WINV_ID, MOD_WIN | MOD_NOREPEAT, 'V'))) winVRetry_.stop();
        }, Qt::UniqueConnection);
        winVRetry_.start();
    }
    return winVRegistered_;
}

void Host::pauseHotkeys(bool on) {
    if (on == paused_) return;
    paused_ = on;
    const HWND h = static_cast<HWND>(hwnd_);
    struct K {
        int id;
        bool* registered;
        const QKeySequence* keys;
    };
    for (const K& k : {K{HOTKEY_ID, &registered_, &keys_}, K{TEXT_ID, &textRegistered_, &textKeys_}, K{NEXT_ID, &nextRegistered_, &nextKeys_},
                       K{QUICK_ID, &quickRegistered_, &quickKeys_}}) {
        if (!*k.registered) continue;
        UINT mods = 0, vk = 0;
        if (on) UnregisterHotKey(h, k.id);
        else if (vkOf(*k.keys, &mods, &vk)) *k.registered = RegisterHotKey(h, k.id, mods, vk);
    }
    for (Pin& p : pins_) {
        if (!p.registered) continue;
        UINT mods = 0, vk = 0;
        if (on) UnregisterHotKey(h, p.id);
        else if (vkOf(p.keys, &mods, &vk)) p.registered = RegisterHotKey(h, p.id, mods, vk);
    }
    if (winVRegistered_) {
        if (on) UnregisterHotKey(h, WINV_ID);
        else winVRegistered_ = RegisterHotKey(h, WINV_ID, MOD_WIN | MOD_NOREPEAT, 'V');
    }
}

qintptr __stdcall Host::proc(void* hwnd, unsigned msg, quintptr wp, qintptr lp) {
    const HWND h = static_cast<HWND>(hwnd);
    auto* self = reinterpret_cast<Host*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    static const UINT quit = RegisterWindowMessageW(L"Keepsake.Quit");  // from the installer: let it replace the program
    if (self && msg == quit) {
        QTimer::singleShot(0, self, [self] { emit self->quitRequested(); });
        return 0;
    }
    if (self) {
        switch (msg) {
        case WM_CLIPBOARDUPDATE: emit self->clipboardChanged(); return 0;
        case WM_HOTKEY:
            if (wp == HOTKEY_ID || wp == WINV_ID) emit self->hotkeyPressed();
            else if (wp == NEXT_ID) emit self->nextPressed();
            else if (wp == TEXT_ID) emit self->textPressed();
            else if (wp == QUICK_ID) emit self->quickPressed();
            else
                for (auto it = self->pins_.cbegin(); it != self->pins_.cend(); ++it)
                    if (it->id == int(wp)) {
                        emit self->pinPressed(it.key());
                        break;
                    }
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_SESSION_LOCK) emit self->sessionLocked();
            return 0;
        case WM_POWERBROADCAST:
            // sleep or hibernation: locked before the memory is kept, or written to the disk
            if (wp == PBT_APMSUSPEND) emit self->sessionLocked();
            return TRUE;
        case WM_COPYDATA: {
            const auto* cd = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (!cd || cd->dwData != HANDOVER || cd->cbData < sizeof(wchar_t)) return FALSE;
            const QString all = QString::fromWCharArray(static_cast<const wchar_t*>(cd->lpData), int(cd->cbData / sizeof(wchar_t)) - 1);
            const QStringList args = all.split(QChar(0), Qt::SkipEmptyParts);
            const int answer = self->check_ ? self->check_(args) : 1;
            if (answer == 1) QTimer::singleShot(0, self, [self, args] { emit self->handed(args); });  // not while the other one waits
            return answer;
        }
        default: break;
        }
    }
    return DefWindowProcW(h, msg, WPARAM(wp), LPARAM(lp));
}
