// GDI+ window: header, two clicker cards, footer. main.cpp owns the WndProc and forwards
// input here; this module owns layout, painting, and widget interaction, writing any change
// back to g_set.
#pragma once
#include <windows.h>

void uiInit(HWND owner);     // GDI+ startup, fonts, optional logo, apply always-on-top
void uiShutdown();
void uiLayout();             // compute hit rects (call once after init)

int  uiWidth();
int  uiHeight();
int  uiCollapsedHeight();

void uiPaint(HWND, HDC);
void uiOnLDown(HWND, int x, int y);
void uiOnLUp(HWND);
void uiOnMove(HWND, int x, int y);
void uiOnRDown(HWND, int x, int y);
void uiOnChar(HWND, wchar_t);
void uiOnLeave(HWND);
void uiApplyTopmost(HWND);
