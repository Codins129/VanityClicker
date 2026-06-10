// Input engine: a low-level mouse hook (button-state tracking only) and the capped,
// jittered click loop. A channel clicks while it is armed and its mouse button is held.
#pragma once
#include <windows.h>

#define WM_VC_STATECHANGED (WM_APP + 1)   // engine -> GUI: armed state or hotkey binding changed

extern volatile int g_rebindTarget;       // -1 = none; 0/1 = capture next key for left/right

void installMouseHook(HWND owner);         // call on the GUI thread (it pumps the messages)
void removeMouseHook();
void startEngine(HWND owner);
void stopEngine();
bool heldAgentLive();                      // true while the agent publishes fresh held-item data
