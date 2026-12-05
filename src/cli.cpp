// keepsake.exe, in Keepsake's bin folder, which the installer puts on the PATH: what a terminal runs for
// "keepsake --paste 3". A terminal doesn't wait for a windowed program like Keepsake.exe, so its answer and its exit
// code would be lost; this small console program starts it, waits for it and passes both on. When Keepsake wasn't
// running, it goes on running after the command, and this returns as soon as it's up.
//
// Nothing but Windows itself: it's linked statically, so it needs no DLL beside it (and its folder holds no other).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {
bool keepsakeRunning() {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\Keepsake.Running");
    if (m) CloseHandle(m);
    return m != nullptr;
}

// this program's arguments as they were typed: everything after its own name
const wchar_t* arguments() {
    const wchar_t* p = GetCommandLineW();
    bool quoted = false;
    while (*p && (quoted || (*p != L' ' && *p != L'\t'))) {
        if (*p == L'"') quoted = !quoted;
        ++p;
    }
    while (*p == L' ' || *p == L'\t') ++p;
    return p;
}

// where the output goes (the terminal, a file, a pipe), as a handle Keepsake.exe can be given
HANDLE inheritable(DWORD which) {
    const HANDLE h = GetStdHandle(which);
    HANDLE copy = nullptr;
    if (!h || h == INVALID_HANDLE_VALUE) return nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS)) return nullptr;
    return copy;
}

void say(const wchar_t* text) {
    DWORD done = 0, mode = 0;
    const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (GetConsoleMode(err, &mode)) WriteConsoleW(err, text, DWORD(lstrlenW(text)), &done, nullptr);
}
}  // namespace

int main() {
    // Keepsake.exe is in the folder above this one
    wchar_t exe[MAX_PATH + 32];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return 1;
    int cut = 0, slashes = 0;
    for (int i = int(n) - 1; i >= 0 && slashes < 2; --i)
        if (exe[i] == L'\\') cut = i, ++slashes;
    if (slashes < 2) return 1;
    lstrcpyW(exe + cut + 1, L"Keepsake.exe");
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) {
        say(L"Keepsake.exe isn't in the folder above this one. Install Keepsake again.\n");
        return 1;
    }

    // "...\Keepsake.exe" and the arguments as they were
    const wchar_t* args = arguments();
    const int size = lstrlenW(exe) + lstrlenW(args) + 4;
    auto* line = static_cast<wchar_t*>(HeapAlloc(GetProcessHeap(), 0, size * sizeof(wchar_t)));
    if (!line) return 1;
    lstrcpyW(line, L"\"");
    lstrcatW(line, exe);
    lstrcatW(line, L"\" ");
    lstrcatW(line, args);

    // it writes its answers where this one's go, and inherits nothing else
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = inheritable(STD_OUTPUT_HANDLE);
    si.StartupInfo.hStdError = inheritable(STD_ERROR_HANDLE);
    HANDLE handles[2];
    int count = 0;
    if (si.StartupInfo.hStdOutput) handles[count++] = si.StartupInfo.hStdOutput;
    if (si.StartupInfo.hStdError) handles[count++] = si.StartupInfo.hStdError;
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    si.lpAttributeList = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(), 0, listSize));
    const bool list = count && si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &listSize) &&
                      UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, count * sizeof(HANDLE), nullptr, nullptr);

    const bool wasRunning = keepsakeRunning();
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, line, nullptr, nullptr, list, list ? EXTENDED_STARTUPINFO_PRESENT : 0, nullptr, nullptr, &si.StartupInfo, &pi)) {
        say(L"Keepsake couldn't be started.\n");
        return 1;
    }
    CloseHandle(pi.hThread);

    // a running Keepsake answers at once; one that starts now is waited for only until it's up
    for (DWORD waited = 0;; waited += 50) {
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            return int(code);
        }
        if (wasRunning ? waited >= 15000 : keepsakeRunning()) return 0;  // (a hand-over never takes that long)
    }
}
