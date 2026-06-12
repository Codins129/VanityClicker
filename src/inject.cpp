// Classic LoadLibrary injection of vanityagent.dll into javaw.exe. Injects into every javaw it
// finds, once each; the agent self-limits to the real Minecraft process, so a stray javaw (IDE,
// Gradle daemon) just hosts a dormant agent.
#include "inject.h"
#include <tlhelp32.h>
#include <cwchar>
#include <set>

static std::set<DWORD> g_injected;   // PIDs we've already loaded the DLL into

static void log(const wchar_t* msg, DWORD pid) {
    wchar_t buf[128];
    std::swprintf(buf, 128, L"[vanityclicker] inject: %ls (pid %lu)\n", msg, pid);
    OutputDebugStringW(buf);
}

static bool injectInto(DWORD pid, const wchar_t* dllPath) {
    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION |
                           PROCESS_VM_WRITE | PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
                           FALSE, pid);
    if (!h) { log(L"OpenProcess failed", pid); return false; }

    bool ok = false;
    SIZE_T bytes = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    LPVOID remote = VirtualAllocEx(h, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (remote) {
        if (WriteProcessMemory(h, remote, dllPath, bytes, nullptr)) {
            HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
            auto loadW = reinterpret_cast<LPTHREAD_START_ROUTINE>(
                             reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryW")));
            HANDLE t = loadW ? CreateRemoteThread(h, nullptr, 0, loadW, remote, 0, nullptr) : nullptr;
            if (t) {
                WaitForSingleObject(t, 5000);
                DWORD exit = 0; GetExitCodeThread(t, &exit);   // low bits of the loaded HMODULE
                ok = (exit != 0);
                CloseHandle(t);
            }
        }
        VirtualFreeEx(h, remote, 0, MEM_RELEASE);
    }
    CloseHandle(h);
    log(ok ? L"injected" : L"injection failed", pid);
    return ok;
}

bool ensureAgentInjected(const wchar_t* dllPath) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    bool any = false;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"javaw.exe") != 0) continue;
            DWORD pid = pe.th32ProcessID;
            if (g_injected.count(pid)) { any = true; continue; }   // already loaded here
            if (injectInto(pid, dllPath)) { g_injected.insert(pid); any = true; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return any;
}
