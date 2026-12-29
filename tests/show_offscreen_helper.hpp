// 261226_0001 (v0.10.14): the test-suite offscreen show convention.
//
// AGENTS.md Testing Strategy: any test that must show a real window parks it
// fully offscreen (-32000,-32000, never on any monitor) via these helpers so
// the suite never flashes a window on the user's desktop. Visibility
// semantics (IsWindowVisible / the WS_VISIBLE style) are position-
// independent, so every visibility assertion keeps passing unchanged.
//
// This header is the ONLY place under tests/ allowed to call ::ShowWindow
// with a show command; the source pin in run_tests.cpp
// (TestOffscreenShowConventionPin) enforces that SW_SHOW/SW_SHOWNOACTIVATE/
// SW_SHOWDEFAULT never reappear outside it (SW_HIDE stays allowed).

#pragma once

#include <windows.h>

// Move an existing window fully offscreen without changing its size, z-order,
// or activation state. No-op for null/invalid hwnds so callers can park
// unconditionally right after a may-failed Create().
inline void ParkOffscreenForTest(HWND hwnd) {
    if (hwnd != nullptr && ::IsWindow(hwnd)) {
        ::SetWindowPos(hwnd, nullptr, -32000, -32000, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// Show a test window while keeping it offscreen: park first (a hidden window
// created at an on-screen spot, e.g. DS_CENTER dialogs, never gets a chance
// to present), run the show, then park again (covers windows that re-center
// themselves during the show call). Call BEFORE pumping messages so no
// WM_PAINT/composite ever lands on the desktop.
inline void ShowOffscreenForTest(HWND hwnd, int show_cmd = SW_SHOWNOACTIVATE) {
    ParkOffscreenForTest(hwnd);
    ::ShowWindow(hwnd, show_cmd);
    ParkOffscreenForTest(hwnd);
}

// For tests that read a window's LIVE painted surface (GetDC+BitBlt pixel
// gates): a fully offscreen window has an empty visible region, so USER
// clips every paint DC to nothing and no pixel ever lands on its surface
// (probe, 261226_0001: WM_PAINT runs offscreen but BitBlt still reads
// black). Such tests keep the window at its normal position and make it
// fully transparent instead: WS_EX_LAYERED + alpha 0 presents ZERO desktop
// pixels while the visible region stays non-empty, so paints land exactly
// as on-screen and the live-pixel assertions keep reading real content.
// Visibility semantics (WS_VISIBLE / IsWindowVisible) are unchanged.
inline void ShowTransparentForTest(HWND hwnd, int show_cmd = SW_SHOW) {
    if (hwnd == nullptr || !::IsWindow(hwnd)) return;
    const LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    ::SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
    ::ShowWindow(hwnd, show_cmd);
}
