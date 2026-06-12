#include "ui.h"
#include "config.h"
#include "clicker.h"
#include "resource.h"
#include <windowsx.h>
#include <objidl.h>
#include <objbase.h>     // CreateStreamOnHGlobal
#include <gdiplus.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
using namespace Gdiplus;

// ---- geometry ----
static const int WIN_W       = 380;
static const int HEADER_H    = 56;
static const int CARD_H      = 92;
static const int N_CARDS     = 2;
static const int FOOTER_H    = 42;
static const int WIN_H       = HEADER_H + N_CARDS * CARD_H + FOOTER_H;
static const int COLLAPSED_H = HEADER_H;
static const float RAD       = 14.0f;

static const wchar_t* kTitles[2] = { L"LEFT CLICKER", L"RIGHT CLICKER" };
static const wchar_t* kGate[2]   = { L"Weapons only", L"Blocks only" };

// hit rects, computed once in uiLayout
static RECT   g_pill[2], g_keychip[2], g_sliderHit[2], g_gate[2];
static double g_tx0[2], g_tx1[2], g_ty[2];
static RECT   g_min, g_close, g_jitter, g_top, g_mc;

// interaction state
static bool g_minimized   = false;
static int  g_dragChannel = -1;
static int  g_editChannel = -1;
static wchar_t g_editBuf[8] = {0};
static int  g_hoverPill = -1, g_hoverKey = -1;
static bool g_hoverClose = false, g_hoverMin = false;

// gdi+ resources
static ULONG_PTR g_token = 0;
static Image*    g_logo       = nullptr;
static IStream*  g_logoStream = nullptr;   // kept alive: GDI+ decodes the logo lazily from it
static Font *fWord=nullptr,*fTitle=nullptr,*fPill=nullptr,*fVal=nullptr,*fLabel=nullptr,*fHint=nullptr,*fTiny=nullptr;

// ---- palette + draw helpers ----
static Color C(BYTE r, BYTE g, BYTE b, BYTE a = 255) { return Color(a, r, g, b); }
static const Color BG       = C(14, 14, 18);
static const Color CARD     = C(26, 26, 34);
static const Color CARDHOV  = C(34, 34, 46);
static const Color PURPLE   = C(124, 58, 237);
static const Color PURPLEHI = C(150, 96, 250);
static const Color WHITE    = C(238, 238, 245);
static const Color GRAY     = C(150, 150, 165);
static const Color TRACKCOL = C(48, 48, 62);
static const Color FIRECOL  = C(80, 220, 140);

static void fillRound(Graphics& g, const Color& col, RectF r, float rad) {
    GraphicsPath p; float d = rad * 2;
    p.AddArc(r.X,               r.Y,                d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y,                d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d,   0, 90);
    p.AddArc(r.X,               r.Y + r.Height - d, d, d,  90, 90);
    p.CloseFigure();
    SolidBrush b(col); g.FillPath(&b, &p);
}
static void text(Graphics& g, const wchar_t* s, Font* f, const Color& c, RectF r,
                 StringAlignment h = StringAlignmentNear, StringAlignment v = StringAlignmentCenter) {
    SolidBrush b(c);
    StringFormat sf; sf.SetAlignment(h); sf.SetLineAlignment(v);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(s, -1, f, r, &sf, &b);
}
static RectF RF(const RECT& r) { return RectF((REAL)r.left,(REAL)r.top,(REAL)(r.right-r.left),(REAL)(r.bottom-r.top)); }
static bool  hit(const RECT& r, int x, int y) { return x>=r.left && x<r.right && y>=r.top && y<r.bottom; }

static std::wstring exeDir() {
    wchar_t p[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; size_t k = s.find_last_of(L"\\/");
    return (k == std::wstring::npos) ? L"." : s.substr(0, k);
}

// Decode the logo from the IDR_LOGO resource embedded in the exe. Returns the Image and hands the
// caller the backing IStream (which must outlive the Image, since GDI+ reads from it lazily).
static Image* loadLogoResource(IStream** outStream) {
    *outStream = nullptr;
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC src = FindResourceW(mod, MAKEINTRESOURCEW(IDR_LOGO), reinterpret_cast<LPCWSTR>(RT_RCDATA));
    if (!src) return nullptr;
    DWORD   size = SizeofResource(mod, src);
    HGLOBAL res  = LoadResource(mod, src);
    if (!res || !size) return nullptr;
    void* data = LockResource(res);
    if (!data) return nullptr;

    HGLOBAL buf = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!buf) return nullptr;
    void* p = GlobalLock(buf);
    if (!p) { GlobalFree(buf); return nullptr; }
    memcpy(p, data, size);
    GlobalUnlock(buf);

    IStream* stm = nullptr;
    if (CreateStreamOnHGlobal(buf, TRUE, &stm) != S_OK) { GlobalFree(buf); return nullptr; }
    Image* img = Image::FromStream(stm);
    if (!img || img->GetLastStatus() != Ok) { delete img; stm->Release(); return nullptr; }
    *outStream = stm;   // released (and buf freed) in uiShutdown
    return img;
}

void uiInit(HWND owner) {
    GdiplusStartupInput gsi; GdiplusStartup(&g_token, &gsi, nullptr);
    static FontFamily ff(L"Segoe UI");
    fWord  = new Font(&ff, 17, FontStyleBold,    UnitPixel);
    fTitle = new Font(&ff, 14, FontStyleBold,    UnitPixel);
    fPill  = new Font(&ff, 11, FontStyleBold,    UnitPixel);
    fVal   = new Font(&ff, 15, FontStyleBold,    UnitPixel);
    fLabel = new Font(&ff, 11, FontStyleBold,    UnitPixel);
    fHint  = new Font(&ff, 10, FontStyleRegular, UnitPixel);
    fTiny  = new Font(&ff, 11, FontStyleBold,    UnitPixel);

    g_logo = loadLogoResource(&g_logoStream);   // embedded in the exe
    if (!g_logo) {                               // dev fallback: load from a sibling assets folder
        std::wstring logo = exeDir() + L"\\assets\\logo.png";
        g_logo = Image::FromFile(logo.c_str());
        if (g_logo && g_logo->GetLastStatus() != Ok) { delete g_logo; g_logo = nullptr; }
    }
    uiApplyTopmost(owner);
}
void uiShutdown() {
    delete g_logo;  g_logo = nullptr;
    if (g_logoStream) { g_logoStream->Release(); g_logoStream = nullptr; }
    delete fWord; delete fTitle; delete fPill; delete fVal; delete fLabel; delete fHint; delete fTiny;
    if (g_token) { GdiplusShutdown(g_token); g_token = 0; }
}

void uiLayout() {
    g_min   = { WIN_W - 58, 17, WIN_W - 36, 39 };
    g_close = { WIN_W - 32, 17, WIN_W - 12, 39 };
    for (int i = 0; i < N_CARDS; i++) {
        int Y = HEADER_H + i * CARD_H;
        g_pill[i]      = { WIN_W - 84, Y + 12, WIN_W - 28, Y + 36 };
        g_tx0[i] = 66;  g_tx1[i] = WIN_W - 92;  g_ty[i] = Y + 50;
        g_sliderHit[i] = { 58, Y + 40, WIN_W - 84, Y + 62 };
        g_keychip[i]   = { 92, Y + 64, 150, Y + 86 };
        g_gate[i]      = { 158, Y + 64, WIN_W - 14, Y + 86 };
    }
    int FY = HEADER_H + N_CARDS * CARD_H;
    g_jitter = { 16,  FY + 11, 120, FY + 33 };
    g_top    = { 140, FY + 11, 240, FY + 33 };
    g_mc     = { 250, FY + 11, 366, FY + 33 };
}

int uiWidth()           { return WIN_W; }
int uiHeight()          { return WIN_H; }
int uiCollapsedHeight() { return COLLAPSED_H; }

void uiApplyTopmost(HWND hwnd) {
    SetWindowPos(hwnd, g_set.alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

// ---- slider value <-> x ----
static double cpsToX(int i, double cps) {
    double f = (cps - CPS_MIN) / (CPS_CAP - CPS_MIN);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return g_tx0[i] + f * (g_tx1[i] - g_tx0[i]);
}
static double cpsFromX(int i, double px) {
    double f = (px - g_tx0[i]) / (g_tx1[i] - g_tx0[i]);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    double v = CPS_MIN + f * (CPS_CAP - CPS_MIN);
    return std::floor(v * 10.0 + 0.5) / 10.0;   // snap to 0.1
}
static Channel* chan(int i) { return i == 0 ? &g_set.left : &g_set.right; }

static void commitEdit() {
    if (g_editChannel >= 0 && g_editBuf[0]) {
        double v = wcstod(g_editBuf, nullptr);
        if (v < CPS_MIN) v = CPS_MIN;
        if (v > CPS_CAP) v = CPS_CAP;
        chan(g_editChannel)->cps = std::floor(v * 10.0 + 0.5) / 10.0;
        saveSettings(g_set);
    }
    g_editChannel = -1; g_editBuf[0] = 0;
}

// ---- painting ----
static void drawDot(Graphics& g, float cx, float cy, float r, const Color& col) {
    SolidBrush b(col); g.FillEllipse(&b, cx - r, cy - r, r * 2, r * 2);
}

static void drawHeader(Graphics& g) {
    LinearGradientBrush grad(PointF(0,0), PointF((REAL)WIN_W,(REAL)HEADER_H), C(64,28,120), C(26,14,46));
    GraphicsPath hp; float d = RAD*2;
    hp.AddArc(0.0f, 0.0f, d, d, 180.0f, 90.0f);
    hp.AddArc((REAL)WIN_W - d, 0.0f, d, d, 270.0f, 90.0f);
    hp.AddLine((REAL)WIN_W, (REAL)HEADER_H, 0.0f, (REAL)HEADER_H);
    hp.CloseFigure();
    g.FillPath(&grad, &hp);

    RectF lr(14, 14, 28, 28);
    if (g_logo) g.DrawImage(g_logo, lr);
    else { fillRound(g, PURPLE, lr, 8); text(g, L"V", fWord, WHITE, lr, StringAlignmentCenter, StringAlignmentCenter); }

    text(g, L"VANITYCLICKER", fWord, WHITE, RectF(50, 14, 200, 28));

    if (g_minimized) {
        const wchar_t* lbl[2] = { L"L", L"R" };
        Channel* cs[2] = { &g_set.left, &g_set.right };
        float x = 210;
        for (int i = 0; i < N_CARDS; i++) {
            text(g, lbl[i], fTiny, GRAY, RectF(x, 18, 14, 22));
            drawDot(g, x + 22, 28, 4, cs[i]->enabled ? PURPLE : C(70,70,86));
            x += 44;
        }
    } else {
        bool anyArmed = g_set.left.enabled || g_set.right.enabled;
        drawDot(g, WIN_W - 92, 28, 5, anyArmed ? FIRECOL : C(70,70,86));
    }

    text(g, L"—", fTitle, g_hoverMin ? WHITE : GRAY, RF(g_min), StringAlignmentCenter, StringAlignmentCenter);
    text(g, L"✕", fTitle, g_hoverClose ? C(255,120,120) : GRAY, RF(g_close), StringAlignmentCenter, StringAlignmentCenter);
}

static void drawCard(Graphics& g, int i) {
    int Y = HEADER_H + i * CARD_H;
    Channel* c = chan(i);
    RectF panel(12, (REAL)(Y + 4), (REAL)(WIN_W - 24), (REAL)(CARD_H - 8));
    bool hov = (g_hoverPill == i || g_hoverKey == i);
    fillRound(g, hov ? CARDHOV : CARD, panel, 12);

    RectF stripe(12, (REAL)(Y + 4), 4, (REAL)(CARD_H - 8));     // accent, lit when armed
    fillRound(g, c->enabled ? PURPLE : C(54,54,68), stripe, 2);

    text(g, kTitles[i], fTitle, WHITE, RectF(30, (REAL)(Y + 12), 200, 24));

    // ON/OFF pill
    bool on = c->enabled;
    Color pf = on ? (g_hoverPill==i ? PURPLEHI : PURPLE) : (g_hoverPill==i ? C(60,60,76) : C(44,44,58));
    fillRound(g, pf, RF(g_pill[i]), (g_pill[i].bottom - g_pill[i].top) / 2.0f);
    text(g, on ? L"ON" : L"OFF", fPill, on ? WHITE : GRAY, RF(g_pill[i]), StringAlignmentCenter, StringAlignmentCenter);

    // CPS slider
    text(g, L"CPS", fLabel, GRAY, RectF(30, (REAL)(Y + 40), 36, 22));
    double tx0 = g_tx0[i], tx1 = g_tx1[i], ty = g_ty[i];
    Pen track(TRACKCOL, 4.0f); track.SetStartCap(LineCapRound); track.SetEndCap(LineCapRound);
    g.DrawLine(&track, (REAL)tx0, (REAL)ty, (REAL)tx1, (REAL)ty);
    double kx = cpsToX(i, c->cps);
    Pen fillp(PURPLE, 4.0f); fillp.SetStartCap(LineCapRound); fillp.SetEndCap(LineCapRound);
    g.DrawLine(&fillp, (REAL)tx0, (REAL)ty, (REAL)kx, (REAL)ty);
    SolidBrush knob(WHITE); g.FillEllipse(&knob, (REAL)(kx - 7), (REAL)(ty - 7), 14.0f, 14.0f);

    wchar_t val[16];
    if (g_editChannel == i) std::swprintf(val, 16, L"%ls_", g_editBuf);   // live typed buffer
    else                    std::swprintf(val, 16, L"%.1f", c->cps);
    text(g, val, fVal, g_editChannel==i ? PURPLEHI : WHITE,
         RectF((REAL)(WIN_W - 86), (REAL)(Y + 40), 72, 22), StringAlignmentFar, StringAlignmentCenter);

    // hotkey chip
    text(g, L"Hotkey", fLabel, GRAY, RectF(30, (REAL)(Y + 64), 60, 22));
    bool rebinding = (g_rebindTarget == i);
    fillRound(g, g_hoverKey==i ? C(58,58,74) : C(40,40,52), RF(g_keychip[i]), 8);
    text(g, rebinding ? L"press…" : vkName(c->hotkey).c_str(),
         fTiny, rebinding ? PURPLEHI : WHITE, RF(g_keychip[i]), StringAlignmentCenter, StringAlignmentCenter);

    // held-item gate: box is green when the agent is live, amber when on but not yet detecting
    bool gateOn = c->gate;
    RECT gr = g_gate[i];
    RectF box((REAL)gr.left, (REAL)(gr.top + 3), 16, 16);
    Color boxCol = !gateOn ? C(44,44,58) : (heldAgentLive() ? C(70,200,130) : C(220,170,70));
    fillRound(g, boxCol, box, 4);
    if (gateOn) text(g, L"✓", fTiny, WHITE, box, StringAlignmentCenter, StringAlignmentCenter);
    text(g, kGate[i], fHint, gateOn ? WHITE : GRAY,
         RectF((REAL)(gr.left + 22), (REAL)gr.top, (REAL)(WIN_W - gr.left - 36), 22));
}

static void drawFooterToggle(Graphics& g, const RECT& r, const wchar_t* label, bool on) {
    RectF box((REAL)r.left, (REAL)(r.top + 2), 18, 18);
    fillRound(g, on ? PURPLE : C(44,44,58), box, 5);
    if (on) text(g, L"✓", fTiny, WHITE, box, StringAlignmentCenter, StringAlignmentCenter);
    text(g, label, fHint, on ? WHITE : GRAY, RectF((REAL)(r.left + 24), (REAL)r.top, (REAL)(r.right - r.left - 24), 22));
}

static void drawFooter(Graphics& g) {
    drawFooterToggle(g, g_jitter, L"Jitter",  g_set.jitter);
    drawFooterToggle(g, g_top,    L"On Top",  g_set.alwaysOnTop);
    drawFooterToggle(g, g_mc,     L"MC Only", g_set.mcOnly);
}

void uiPaint(HWND hwnd, HDC hdc) {
    (void)hwnd;
    int H = g_minimized ? COLLAPSED_H : WIN_H;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, WIN_W, H);
    HBITMAP oldb = (HBITMAP)SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.Clear(BG);
        fillRound(g, BG, RectF(0, 0, (REAL)WIN_W, (REAL)H), RAD);
        drawHeader(g);
        if (!g_minimized) {
            for (int i = 0; i < N_CARDS; i++) drawCard(g, i);
            drawFooter(g);
        }
    }
    BitBlt(hdc, 0, 0, WIN_W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldb); DeleteObject(bmp); DeleteDC(mem);
}

// ---- input ----
static void resizeForState(HWND hwnd) {
    SetWindowPos(hwnd, nullptr, 0, 0, WIN_W, g_minimized ? COLLAPSED_H : WIN_H,
                 SWP_NOMOVE | SWP_NOZORDER);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void uiOnLDown(HWND hwnd, int x, int y) {
    if (g_editChannel >= 0) commitEdit();

    if (hit(g_close, x, y)) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
    if (hit(g_min, x, y))   { g_minimized = !g_minimized; resizeForState(hwnd); return; }

    if (!g_minimized) {
        for (int i = 0; i < N_CARDS; i++) {
            if (hit(g_pill[i], x, y)) {
                chan(i)->enabled = !chan(i)->enabled; saveSettings(g_set);
                InvalidateRect(hwnd, nullptr, FALSE); return;
            }
            if (hit(g_keychip[i], x, y)) {
                g_rebindTarget = (g_rebindTarget == i) ? -1 : i;
                InvalidateRect(hwnd, nullptr, FALSE); return;
            }
            if (hit(g_gate[i], x, y)) {
                chan(i)->gate = !chan(i)->gate; saveSettings(g_set);
                InvalidateRect(hwnd, nullptr, FALSE); return;
            }
            if (hit(g_sliderHit[i], x, y)) {
                g_dragChannel = i; SetCapture(hwnd);
                chan(i)->cps = cpsFromX(i, x);
                InvalidateRect(hwnd, nullptr, FALSE); return;
            }
        }
        if (hit(g_jitter, x, y)) { g_set.jitter = !g_set.jitter; saveSettings(g_set); InvalidateRect(hwnd,nullptr,FALSE); return; }
        if (hit(g_top, x, y))    { g_set.alwaysOnTop = !g_set.alwaysOnTop; saveSettings(g_set); uiApplyTopmost(hwnd); InvalidateRect(hwnd,nullptr,FALSE); return; }
        if (hit(g_mc, x, y))     { g_set.mcOnly = !g_set.mcOnly; saveSettings(g_set); InvalidateRect(hwnd,nullptr,FALSE); return; }
    }

    if (y < HEADER_H) {   // drag the window by the header
        ReleaseCapture();
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }
}

void uiOnLUp(HWND hwnd) {
    if (g_dragChannel >= 0) {
        g_dragChannel = -1; ReleaseCapture();
        saveSettings(g_set);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void uiOnMove(HWND hwnd, int x, int y) {
    if (g_dragChannel >= 0) {
        chan(g_dragChannel)->cps = cpsFromX(g_dragChannel, x);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    int hp = -1, hk = -1;
    if (!g_minimized) for (int i = 0; i < N_CARDS; i++) {
        if (hit(g_pill[i], x, y))    hp = i;
        if (hit(g_keychip[i], x, y)) hk = i;
    }
    bool hc = hit(g_close, x, y), hm = hit(g_min, x, y);
    if (hp != g_hoverPill || hk != g_hoverKey || hc != g_hoverClose || hm != g_hoverMin) {
        g_hoverPill = hp; g_hoverKey = hk; g_hoverClose = hc; g_hoverMin = hm;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
    TrackMouseEvent(&tme);
}

void uiOnLeave(HWND hwnd) {
    if (g_hoverPill != -1 || g_hoverKey != -1 || g_hoverClose || g_hoverMin) {
        g_hoverPill = g_hoverKey = -1; g_hoverClose = g_hoverMin = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void uiOnRDown(HWND hwnd, int x, int y) {
    if (!g_minimized) for (int i = 0; i < N_CARDS; i++) {
        if (hit(g_sliderHit[i], x, y)) {        // right-click a slider to type an exact value
            if (g_editChannel == i) commitEdit();
            else { commitEdit(); g_editChannel = i; g_editBuf[0] = 0; SetFocus(hwnd); }
            InvalidateRect(hwnd, nullptr, FALSE); return;
        }
    }
    if (g_editChannel >= 0) { commitEdit(); InvalidateRect(hwnd, nullptr, FALSE); }
}

void uiOnChar(HWND hwnd, wchar_t ch) {
    if (g_editChannel < 0) return;
    size_t n = wcslen(g_editBuf);
    if      (ch == 13) commitEdit();                              // Enter
    else if (ch == 27) { g_editChannel = -1; g_editBuf[0] = 0; }  // Esc
    else if (ch == 8)  { if (n) g_editBuf[n - 1] = 0; }           // Backspace
    else if (((ch >= L'0' && ch <= L'9') || ch == L'.') && n < 5) {
        if (ch != L'.' || !wcschr(g_editBuf, L'.')) { g_editBuf[n] = ch; g_editBuf[n + 1] = 0; }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}
