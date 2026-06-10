// Shared-memory contract between vanityagent.dll (writer) and VanityClicker.exe (reader).
#pragma once

struct HeldState {
    volatile long heartbeat;   // bumped each agent poll; stops advancing if the agent dies
    volatile long weapon;      // 1 = selected hotbar item is a sword or axe
    volatile long block;       // 1 = selected hotbar item is a placeable block
    volatile long screen;      // 1 = a GUI/inventory screen is open
};

static const wchar_t* HELD_MAP_NAME = L"Local\\VanityClickerHeldState";
