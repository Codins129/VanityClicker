// Persistent settings, shared live between the GUI (writer) and engine (reader) threads.
#pragma once
#include <string>

// 15-CPS ceiling. The slider range and loadSettings() clamp the stored value; the engine
// floors every gap at MIN_GAP_MS. The floor sits slightly above 1000/15 ms so a one-second
// sample can never contain a 16th click.
static const double CPS_CAP    = 15.0;
static const double CPS_MIN    = 1.0;
static const double MIN_GAP_MS = 1000.0 / CPS_CAP + 1.8;   // ~68.5 ms

struct Channel {
    bool   enabled;   // armed
    double cps;       // 1..15
    int    hotkey;    // virtual-key code; 0 = unbound
    bool   gate;      // held-item gate (left: weapons only, right: blocks only)
};

struct Settings {
    Channel left, right;
    bool    jitter;
    double  jitterPct;    // jitter spread as a fraction of the base gap
    bool    alwaysOnTop;
    bool    mcOnly;       // act only while javaw.exe is the foreground window
    int     winX, winY;
};

extern Settings g_set;

Settings     defaultSettings();
void         clampSettings(Settings& s);
std::wstring configPath();
void         loadSettings(Settings& s);
void         saveSettings(const Settings& s);
std::wstring vkName(int vk);   // virtual-key -> display name
