// Locate every javaw.exe and load vanityagent.dll into it.
#pragma once
#include <windows.h>

// Idempotent: injects into each javaw PID exactly once (tracked internally), picking up newly
// launched ones on later calls. Returns true if at least one javaw has the agent, false if none is
// running. Safe to call on a timer.
bool ensureAgentInjected(const wchar_t* dllPath);
