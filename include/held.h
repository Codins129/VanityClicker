// Shared-memory contract between vanityagent.dll (writer) and VanityClicker.exe (reader).
#pragma once

struct HeldState {
    volatile long heartbeat;   // bumped each agent poll; stops advancing if the agent dies
    volatile long weapon;      // 1 = selected hotbar item is a sword or axe
    volatile long block;       // 1 = selected hotbar item is a placeable block
    volatile long screen;      // 1 = a GUI/inventory screen is open
    volatile long splittable;  // 1 = the cursor holds a stackable item (a drag = a stack split)
};

static const wchar_t* HELD_MAP_NAME = L"Local\\VanityClickerHeldState";

// VanityClicker publishes its own PID here at startup; the agent opens a handle to that process and
// unloads itself (FreeLibraryAndExitThread) when it exits -- so the DLL is removed from javaw on a
// normal close AND on a force-kill, neither of which can run cleanup code in VanityClicker itself.
static const wchar_t* OWNER_MAP_NAME = L"Local\\VanityClickerOwner";
