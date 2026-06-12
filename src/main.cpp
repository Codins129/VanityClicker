// Entry point: a frameless GDI+ window that drives the click engine and, when a held-item
// gate is enabled, injects the agent into javaw. WndProc forwards input to ui.cpp and reacts
// to the engine's WM_VC_STATECHANGED by repainting and persisting.
#include "ui.h"
#include "clicker.h"
#include "config.h"
#include "inject.h"
#include "resource.h"
#include "held.h"
#include <windows.h>
#include <windowsx.h>
#include <string>

static const wchar_t* kClass = L"VanityClickerWnd";
static const int      CORNER = 28;   // rounded-corner diameter (RAD * 2)
static std::wstring   g_agentPath;

static std::wstring agentDllPath() {
    wchar_t p[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; size_t k = s.find_last_of(L"\\/");
    return (k == std::wstring::npos ? L"." : s.substr(0, k)) + L"\\vanityagent.dll";
}

// The agent DLL is embedded in the exe (resource IDR_AGENT) so the app runs from anywhere. Extract
// it next to the config file and return that path for injection. Returns "" when no agent is
// embedded (a no-JDK build) so the caller can fall back to a sibling vanityagent.dll.
static std::wstring extractAgent() {
    HMODULE self = GetModuleHandleW(nullptr);
    HRSRC   src  = FindResourceW(self, MAKEINTRESOURCEW(IDR_AGENT), reinterpret_cast<LPCWSTR>(RT_RCDATA));
    if (!src) return L"";
    DWORD   size = SizeofResource(self, src);
    HGLOBAL res  = LoadResource(self, src);
    if (!res || !size) return L"";
    void*   data = LockResource(res);
    if (!data) return L"";

    std::wstring cfg = configPath();                 // ...\VanityClicker\config.ini (dir is created)
    size_t k = cfg.find_last_of(L"\\/");
    std::wstring path = (k == std::wstring::npos ? L"." : cfg.substr(0, k)) + L"\\vanityagent.dll";

    // Overwrite with the current build. If it's locked (still loaded in a javaw from a prior run),
    // the write fails and we reuse the existing, identical file.
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(f, data, size, &wrote, nullptr);
        CloseHandle(f);
    }
    return path;
}

// Publish our PID so each injected agent can watch this process and unload itself when we exit
// (normally or via a force-kill). The mapping handle is held for the whole process lifetime so the
// section stays alive until the agent picks it up; the OS reclaims it on exit/kill.
static void publishOwnerPid() {
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                  0, sizeof(DWORD), OWNER_MAP_NAME);
    if (!m) return;
    if (void* v = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(DWORD)))
        *static_cast<DWORD*>(v) = GetCurrentProcessId();
}

static void applyRegion(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, CORNER, CORNER), TRUE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        SetTimer(hwnd, 1, 120, nullptr);
        return 0;
    case WM_TIMER: {
        InvalidateRect(hwnd, nullptr, FALSE);
        static int tick = 0;
        // Inject unconditionally (not only when a gate is on): the agent's screen flag also drives
        // the inventory drag-pause, and gates then respond instantly when toggled.
        if (++tick % 8 == 0)   // ~1 s
            ensureAgentInjected(g_agentPath.c_str());
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        uiPaint(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        applyRegion(hwnd);
        return 0;
    case WM_LBUTTONDOWN: uiOnLDown(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_LBUTTONUP:   uiOnLUp(hwnd);                                       return 0;
    case WM_MOUSEMOVE:   uiOnMove(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));  return 0;
    case WM_MOUSELEAVE:  uiOnLeave(hwnd);                                     return 0;
    case WM_RBUTTONDOWN: uiOnRDown(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_CHAR:        uiOnChar(hwnd, (wchar_t)wp);                         return 0;

    case WM_VC_STATECHANGED:   // engine toggled a channel or finished a rebind
        saveSettings(g_set);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_EXITSIZEMOVE: {     // persist window position after a drag
        RECT rc; GetWindowRect(hwnd, &rc);
        g_set.winX = rc.left; g_set.winY = rc.top;
        saveSettings(g_set);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    loadSettings(g_set);
    g_agentPath = extractAgent();                              // embedded agent -> %APPDATA% path
    if (g_agentPath.empty()) g_agentPath = agentDllPath();     // no-JDK build: fall back to a sibling DLL
    publishOwnerPid();   // let injected agents self-unload when this process goes away

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    wc.hIcon = wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APPICON));   // embedded resource
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_APPWINDOW, kClass, L"VanityClicker", WS_POPUP,
        g_set.winX, g_set.winY, uiWidth(), uiHeight(),
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    uiLayout();
    uiInit(hwnd);
    applyRegion(hwnd);
    installMouseHook(hwnd);
    startEngine(hwnd);

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    stopEngine();
    removeMouseHook();
    saveSettings(g_set);
    uiShutdown();
    return 0;
}
