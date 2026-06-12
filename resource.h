// Resource IDs for assets embedded into VanityClicker.exe (see app.rc).
#pragma once

#define IDI_APPICON 1     // ID 1 also becomes the exe's shell (Explorer/taskbar) icon
#define IDR_LOGO    101   // logo.png, stored as raw RCDATA and decoded by GDI+ at runtime
#define IDR_AGENT   102   // vanityagent.dll, embedded so the exe runs standalone (extracted at runtime)
