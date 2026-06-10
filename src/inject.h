// Locate javaw.exe and load vanityagent.dll into it.
#pragma once
#include <windows.h>

// Idempotent: remembers the last javaw PID it injected and only acts on a new one (or after
// javaw restarts). Returns true if the agent is present, false if javaw isn't running or the
// injection failed.
bool ensureAgentInjected(const wchar_t* dllPath);
