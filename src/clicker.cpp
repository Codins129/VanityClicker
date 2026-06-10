#include "clicker.h"
#include "config.h"
#include "held.h"
#include <mmsystem.h>
#include <chrono>
#include <random>
#include <string>

volatile int g_rebindTarget = -1;

static HWND          g_owner          = nullptr;
static HHOOK         g_hook           = nullptr;
static HANDLE        g_engine         = nullptr;
static volatile bool g_running        = false;
static volatile bool g_physLeftDown   = false;   // real (non-injected) LMB state
static volatile bool g_physRightDown  = false;   // real (non-injected) RMB state
static std::mt19937  g_rng;

// Read-only view of the held-item flags published by the injected agent.
static const HeldState* g_held = nullptr;
static volatile bool    g_agentLive = false;
bool heldAgentLive() { return g_agentLive; }

static void openHeld() {
    if (g_held) return;
    HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, HELD_MAP_NAME);
    if (!m) return;
    g_held = (const HeldState*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(HeldState));
    if (!g_held) g_held = (const HeldState*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
}

static Channel* channel(int i) { return i == 0 ? &g_set.left : &g_set.right; }

// Is the foreground window owned by javaw.exe? Cached by handle so the process lookup runs
// only when focus changes.
static bool foregroundIsJavaw(HWND fg) {
    static HWND lastHwnd = (HWND)-1;
    static bool last = false;
    if (fg == lastHwnd) return last;
    lastHwnd = fg; last = false;
    if (fg) {
        DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (h) {
            wchar_t path[MAX_PATH]; DWORD sz = MAX_PATH;
            if (QueryFullProcessImageNameW(h, 0, path, &sz)) {
                std::wstring p = path;
                size_t k = p.find_last_of(L"\\/");
                std::wstring base = (k == std::wstring::npos) ? p : p.substr(k + 1);
                last = (_wcsicmp(base.c_str(), L"javaw.exe") == 0);
            }
            CloseHandle(h);
        }
    }
    return last;
}

// SendInput marks its events LLMHF_INJECTED, so the hook below ignores them.
static void sendLeft() {
    INPUT in[2] = {};
    in[0].type = INPUT_MOUSE; in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(2, in, sizeof(INPUT));
}
static void sendRight() {
    INPUT in[2] = {};
    in[0].type = INPUT_MOUSE; in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    in[1].type = INPUT_MOUSE; in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    SendInput(2, in, sizeof(INPUT));
}

// Gap until the next click, with optional jitter, never below the 15-CPS floor.
static double nextGap(double cps) {
    if (cps < CPS_MIN) cps = CPS_MIN;
    double base = 1000.0 / cps;
    double gap  = base;
    if (g_set.jitter) {
        double spread = base * g_set.jitterPct;
        std::uniform_real_distribution<double> d(-spread, spread);
        gap = base + d(g_rng);
    }
    return gap < MIN_GAP_MS ? MIN_GAP_MS : gap;
}

// Tracks the real button state; never swallows a click.
static LRESULT CALLBACK mouseProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        auto* m = reinterpret_cast<MSLLHOOKSTRUCT*>(l);
        if (!(m->flags & LLMHF_INJECTED)) {
            switch (w) {
                case WM_LBUTTONDOWN: g_physLeftDown  = true;  break;
                case WM_LBUTTONUP:   g_physLeftDown  = false; break;
                case WM_RBUTTONDOWN: g_physRightDown = true;  break;
                case WM_RBUTTONUP:   g_physRightDown = false; break;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

void installMouseHook(HWND owner) {
    g_owner = owner;
    g_hook  = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
}
void removeMouseHook() {
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
}

static DWORD WINAPI engineThread(LPVOID) {
    timeBeginPeriod(1);   // 1 ms scheduler resolution for tight pacing
    using clock = std::chrono::high_resolution_clock;

    auto longAgo = clock::now() - std::chrono::hours(1);
    clock::time_point tLeft = longAgo, tRight = longAgo, lastHbTime = longAgo;
    double gapLeft = MIN_GAP_MS, gapRight = MIN_GAP_MS;
    bool   prevKey[2] = { false, false };
    bool   prevLeftActive = false, prevRightActive = false;
    long   lastHb = 0; bool haveHb = false;
    int    openTry = 0;

    while (g_running) {
        auto now = clock::now();
        auto msSince = [&](clock::time_point t) {
            return std::chrono::duration<double, std::milli>(now - t).count();
        };

        // Hotkey rebinding: capture the next key, Esc unbinds.
        int rt = g_rebindTarget;
        if (rt >= 0 && rt < 2) {
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
                channel(rt)->hotkey = 0;
                g_rebindTarget = -1; prevKey[rt] = true;
                PostMessageW(g_owner, WM_VC_STATECHANGED, 0, 0);
            } else {
                // Start at 0x05 so the side buttons (XBUTTON1/2) bind; left/right/middle are
                // below 0x05 and stay reserved for clicking.
                for (int vk = 0x05; vk <= 0xFE; vk++) {
                    if (GetAsyncKeyState(vk) & 0x8000) {
                        channel(rt)->hotkey = vk;
                        g_rebindTarget = -1; prevKey[rt] = true;
                        PostMessageW(g_owner, WM_VC_STATECHANGED, 0, 0);
                        break;
                    }
                }
            }
        }

        // Foreground gate: in MC-only mode, act only while javaw is focused. Governs clicking
        // and hotkey arming alike, so stray key presses elsewhere have no effect.
        HWND fg = GetForegroundWindow();
        bool active = g_set.mcOnly ? foregroundIsJavaw(fg)
                                   : (fg != nullptr && fg != g_owner);

        // Hotkey toggles, edge-detected, suspended while rebinding.
        if (g_rebindTarget < 0) {
            for (int i = 0; i < 2; i++) {
                int  hk   = channel(i)->hotkey;
                bool down = hk && (GetAsyncKeyState(hk) & 0x8000) != 0;
                if (down && !prevKey[i] && active) {
                    channel(i)->enabled = !channel(i)->enabled;
                    PostMessageW(g_owner, WM_VC_STATECHANGED, 0, 0);
                }
                prevKey[i] = down;
            }
        }

        // Held-item gate. The agent is "live" only while its heartbeat keeps advancing; the
        // gates fail closed (no click) when it isn't.
        if (!g_held && (++openTry % 400 == 0)) openHeld();
        bool heldWeapon = false, heldBlock = false, screenOpen = false;
        if (g_held) {
            long hb = g_held->heartbeat;
            if (!haveHb || hb != lastHb) { lastHb = hb; haveHb = true; lastHbTime = now; }
            g_agentLive = (msSince(lastHbTime) < 500.0);
            heldWeapon  = g_held->weapon != 0;
            heldBlock   = g_held->block  != 0;
            screenOpen  = g_held->screen != 0;
        } else {
            g_agentLive = false;
        }
        // Weapons-only is a combat gate; in an open inventory the left clicker should always
        // work (subject only to its own ON state below), so the gate is bypassed there.
        bool inInventory = g_agentLive && screenOpen;
        bool leftGateOK  = inInventory || !g_set.left.gate || (g_agentLive && heldWeapon);
        bool rightGateOK = !g_set.right.gate || (g_agentLive && heldBlock);

        // A fresh press restarts the timer rather than clicking, so the first injected click
        // waits a full gap instead of doubling up on the real press.
        bool leftActive = active && g_physLeftDown && g_set.left.enabled && leftGateOK;
        if (leftActive && !prevLeftActive) {
            tLeft = now; gapLeft = nextGap(g_set.left.cps);
        } else if (leftActive && msSince(tLeft) >= gapLeft) {
            sendLeft();
            tLeft = now; gapLeft = nextGap(g_set.left.cps);
        }
        prevLeftActive = leftActive;

        bool rightActive = active && g_physRightDown && g_set.right.enabled && rightGateOK;
        if (rightActive && !prevRightActive) {
            tRight = now; gapRight = nextGap(g_set.right.cps);
        } else if (rightActive && msSince(tRight) >= gapRight) {
            sendRight();
            tRight = now; gapRight = nextGap(g_set.right.cps);
        }
        prevRightActive = rightActive;

        Sleep(1);
    }

    timeEndPeriod(1);
    return 0;
}

void startEngine(HWND owner) {
    g_owner = owner;
    LARGE_INTEGER seed; QueryPerformanceCounter(&seed);
    g_rng.seed((unsigned)(seed.QuadPart ^ (seed.QuadPart >> 32)));
    g_running = true;
    g_engine  = CreateThread(nullptr, 0, engineThread, nullptr, 0, nullptr);
}
void stopEngine() {
    g_running = false;
    if (g_engine) { WaitForSingleObject(g_engine, 1000); CloseHandle(g_engine); g_engine = nullptr; }
}
