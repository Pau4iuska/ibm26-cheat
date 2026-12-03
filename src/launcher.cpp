// IBM26_Cheat.exe - launches IBM 2026 with ibm26_cheat.dll injected,
// then opens the score window. If the game is already running, injects
// into the existing process instead of starting a second copy.

#include <windows.h>
#include <tlhelp32.h>
#include <string>

static bool FileExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring DirOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return (p == std::wstring::npos) ? std::wstring() : path.substr(0, p);
}

static DWORD FindGamePid() {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"IBM 2026.exe") == 0) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool InjectDll(HANDLE hProc, const std::wstring& dll) {
    size_t bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* mem = VirtualAllocEx(hProc, nullptr, bytes,
                               MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) return false;
    bool ok = false;
    if (WriteProcessMemory(hProc, mem, dll.c_str(), bytes, nullptr)) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
        HANDLE th = CreateRemoteThread(hProc, nullptr, 0, load, mem, 0, nullptr);
        if (th) {
            WaitForSingleObject(th, 15000);
            CloseHandle(th);
            ok = true;
        }
    }
    VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
    return ok;
}

// Keeps the copy next to the game in sync with the freshly built one, so a
// rebuild never needs a manual deploy. Silently does nothing when the game is
// already running (the DLL is mapped and the file is locked).
static void SyncDll(const std::wstring& dir) {
    wchar_t home[MAX_PATH] = {0};
    if (!GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) return;
    std::wstring src = std::wstring(home) +
                       L"\\Documents\\IBM2026-tools\\score_cheat\\ibm26_cheat.dll";
    if (!FileExists(src)) return;
    std::wstring dst = dir + L"\\ibm26_cheat.dll";
    CopyFileW(src.c_str(), dst.c_str(), FALSE);
}

// The window lives either next to the launcher (release zip) or in the
// tools folder (development layout). Both are checked, no absolute paths.
static std::wstring FindScript(const std::wstring& dir) {
    wchar_t home[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    const std::wstring candidates[] = {
        dir + L"\\ibm26_score_gui.pyw",
        std::wstring(home) + L"\\Documents\\IBM2026-tools\\ibm26_score_gui.pyw",
        dir + L"\\..\\IBM2026-tools\\ibm26_score_gui.pyw",
    };
    for (const std::wstring& c : candidates) {
        if (FileExists(c)) return c;
    }
    return std::wstring();
}

static std::wstring FindPython() {
    wchar_t local[MAX_PATH] = {0};
    wchar_t home[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    const wchar_t* versions[] = {L"Python313", L"Python312", L"Python311", L"Python310"};
    for (const wchar_t* v : versions) {
        std::wstring p = std::wstring(local) + L"\\Programs\\Python\\" + v + L"\\pythonw.exe";
        if (FileExists(p)) return p;
    }
    for (const wchar_t* v : versions) {
        std::wstring p = std::wstring(home) + L"\\AppData\\Local\\Programs\\Python\\" + v +
                         L"\\pythonw.exe";
        if (FileExists(p)) return p;
    }
    if (FileExists(L"pythonw.exe")) return L"pythonw.exe";
    if (FileExists(L"pyw.exe")) return L"pyw.exe";
    return L"pythonw.exe";
}

static void StartGui(const std::wstring& dir) {
    std::wstring script = FindScript(dir);
    if (script.empty()) return;                 // no window, cheat still works
    std::wstring pyw = FindPython();

    std::wstring cmd = L"\"" + pyw + L"\" \"" + script + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                       0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    wchar_t self[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir = DirOf(self);

    std::wstring game = dir + L"\\IBM 2026.exe";
    std::wstring dll  = dir + L"\\ibm26_cheat.dll";

    DWORD pid = FindGamePid();
    if (pid == 0) SyncDll(dir);   // only when the file is not mapped by the game

    if (!FileExists(dll)) {
        MessageBoxW(nullptr,
                    L"ibm26_cheat.dll not found next to IBM26_Cheat.exe.",
                    L"IBM 26 cheat", MB_ICONERROR);
        return 1;
    }

    if (pid != 0) {
        HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_WRITE,
                                   FALSE, pid);
        bool ok = false;
        if (hProc) {
            ok = InjectDll(hProc, dll);
            CloseHandle(hProc);
        }
        StartGui(dir);
        if (!ok) {
            MessageBoxW(nullptr,
                        L"Game is already running, but the DLL could not be injected.\n"
                        L"Close the game and use this shortcut again.",
                        L"IBM 26 cheat", MB_ICONWARNING);
        }
        return 0;
    }

    if (!FileExists(game)) {
        MessageBoxW(nullptr,
                    L"IBM 2026.exe not found next to IBM26_Cheat.exe.\n"
                    L"Put both files into the game folder.",
                    L"IBM 26 cheat", MB_ICONERROR);
        return 1;
    }

    std::wstring cmd = L"\"" + game + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED, nullptr, dir.c_str(), &si, &pi)) {
        wchar_t buf[256];
        wsprintfW(buf, L"CreateProcess failed: %lu", GetLastError());
        MessageBoxW(nullptr, buf, L"IBM 26 cheat", MB_ICONERROR);
        return 1;
    }

    bool injected = InjectDll(pi.hProcess, dll);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    StartGui(dir);

    if (!injected) {
        MessageBoxW(nullptr,
                    L"Game started, but the cheat DLL was not injected.\n"
                    L"Check IBM2026-tools\\cheat_log.txt.",
                    L"IBM 26 cheat", MB_ICONWARNING);
    }
    return 0;
}
