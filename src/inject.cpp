// Classic LoadLibrary injection of vanityagent.dll into javaw.exe.
#include "inject.h"
#include <tlhelp32.h>
#include <cwchar>

static DWORD g_lastPid = 0;

static DWORD findJavaw() {
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"javaw.exe") == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool injectInto(DWORD pid, const wchar_t* dllPath) {
    HANDLE h = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION |
                           PROCESS_VM_WRITE | PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
                           FALSE, pid);
    if (!h) return false;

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
    return ok;
}

bool ensureAgentInjected(const wchar_t* dllPath) {
    DWORD pid = findJavaw();
    if (!pid) { g_lastPid = 0; return false; }
    if (pid == g_lastPid) return true;
    if (injectInto(pid, dllPath)) { g_lastPid = pid; return true; }
    return false;
}
