// Settings load/save as INI under %APPDATA%\VanityClicker.
#include "config.h"
#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <cstdio>
#include <cwchar>

Settings g_set;

Settings defaultSettings() {
    Settings s{};
    s.left  = { false, 12.0, 'Z', false };
    s.right = { false,  8.0, 'X', false };
    s.jitter      = true;
    s.jitterPct   = 0.20;
    s.alwaysOnTop = true;
    s.mcOnly      = true;
    s.winX = 200;
    s.winY = 200;
    return s;
}

static double clampCps(double v) {
    if (v < CPS_MIN) v = CPS_MIN;
    if (v > CPS_CAP) v = CPS_CAP;
    return v;
}

void clampSettings(Settings& s) {
    s.left.cps  = clampCps(s.left.cps);
    s.right.cps = clampCps(s.right.cps);
    if (s.jitterPct < 0.0) s.jitterPct = 0.0;
    if (s.jitterPct > 0.9) s.jitterPct = 0.9;
}

std::wstring configPath() {
    wchar_t base[MAX_PATH] = {0};
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, base) != S_OK)
        return L"config.ini";
    std::wstring dir = std::wstring(base) + L"\\VanityClicker";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\config.ini";
}

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

void loadSettings(Settings& s) {
    s = defaultSettings();

    std::ifstream f(configPath().c_str());
    if (!f) return;

    std::string line, section;
    while (std::getline(f, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t[0] == '[') { section = trim(t.substr(1, t.find(']') - 1)); continue; }

        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(t.substr(0, eq));
        std::string raw = trim(t.substr(eq + 1));
        std::string val = trim(raw.substr(0, raw.find(';')));   // drop inline comment
        if (val.empty()) continue;

        Channel* ch = (section == "left") ? &s.left : (section == "right") ? &s.right : nullptr;
        if (ch) {
            if      (key == "enabled") ch->enabled = (std::atoi(val.c_str()) != 0);
            else if (key == "cps")     ch->cps     = std::atof(val.c_str());
            else if (key == "hotkey")  ch->hotkey  = (int)std::strtol(val.c_str(), nullptr, 0);
            else if (key == "gate")    ch->gate    = (std::atoi(val.c_str()) != 0);
        } else if (section == "ui") {
            if      (key == "jitter")        s.jitter      = (std::atoi(val.c_str()) != 0);
            else if (key == "jitter_pct")    s.jitterPct   = std::atof(val.c_str());
            else if (key == "always_on_top") s.alwaysOnTop = (std::atoi(val.c_str()) != 0);
            else if (key == "mc_only")       s.mcOnly      = (std::atoi(val.c_str()) != 0);
            else if (key == "win_x")         s.winX        = std::atoi(val.c_str());
            else if (key == "win_y")         s.winY        = std::atoi(val.c_str());
        }
    }
    clampSettings(s);
}

static void writeChannel(std::ostream& o, const char* sec, const Channel& c) {
    std::wstring wn = vkName(c.hotkey);
    char name[16] = {0};
    for (int i = 0; wn[i] && i < 15; i++) name[i] = (char)wn[i];

    char buf[64];
    o << "[" << sec << "]\n";
    o << "enabled=" << (c.enabled ? 1 : 0) << "\n";
    std::snprintf(buf, sizeof(buf), "cps=%.1f\n", c.cps);                              o << buf;
    std::snprintf(buf, sizeof(buf), "hotkey=0x%02X  ; %s\n", c.hotkey & 0xFF, name);   o << buf;
    o << "gate=" << (c.gate ? 1 : 0) << "\n\n";
}

void saveSettings(const Settings& s) {
    std::ofstream f(configPath().c_str(), std::ios::trunc);
    if (!f) return;
    f << "; VanityClicker settings (written by the app; CPS is clamped to 1..15 on load).\n\n";
    writeChannel(f, "left",  s.left);
    writeChannel(f, "right", s.right);

    char buf[64];
    f << "[ui]\n";
    f << "jitter=" << (s.jitter ? 1 : 0) << "\n";
    std::snprintf(buf, sizeof(buf), "jitter_pct=%.2f\n", s.jitterPct); f << buf;
    f << "always_on_top=" << (s.alwaysOnTop ? 1 : 0) << "\n";
    f << "mc_only=" << (s.mcOnly ? 1 : 0) << "\n";
    f << "win_x=" << s.winX << "\n";
    f << "win_y=" << s.winY << "\n";
}

std::wstring vkName(int vk) {
    if (vk == 0) return L"--";
    if (vk == VK_MBUTTON)  return L"Mouse3";
    if (vk == VK_XBUTTON1) return L"Mouse4";
    if (vk == VK_XBUTTON2) return L"Mouse5";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        wchar_t c[2] = { (wchar_t)vk, 0 };
        return c;
    }
    UINT sc = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
    LONG lparam = (LONG)(sc << 16);
    switch (vk) {   // extended keys need the extended bit
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
            lparam |= (1 << 24); break;
    }
    wchar_t buf[32] = {0};
    if (GetKeyNameTextW(lparam, buf, 32) > 0 && buf[0]) return buf;
    wchar_t f[8]; std::swprintf(f, 8, L"0x%02X", vk); return f;
}
