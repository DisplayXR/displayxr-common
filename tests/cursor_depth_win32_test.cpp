// Copyright 2026, DisplayXR contributors
// SPDX-License-Identifier: Apache-2.0
// The Win32 cursor adapter hooks the window procedure from the render thread. Every
// message must still reach the app, also one that arrives while the hook comes or goes:
// a WM_CLOSE that went to DefWindowProc instead destroyed the window behind the app's back.
#include "cursor_depth.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <thread>

namespace {

long g_closes = 0;
bool g_destroyed = false;

LRESULT CALLBACK
appWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_CLOSE) {
        ++g_closes; // the app decides when its window goes
        return 0;
    }
    if (msg == WM_DESTROY) g_destroyed = true;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

WNDPROC g_laterPrev = nullptr;

LRESULT CALLBACK
laterWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return CallWindowProcW(g_laterPrev, hwnd, msg, wp, lp);
}

// Pumps while `body` runs on another thread; false when a close was lost.
template <typename F>
bool
closesArriveWhile(HWND hwnd, const char *what, F body)
{
    g_closes = 0;
    std::atomic<bool> done{false};
    std::thread render([&] {
        body();
        done = true;
    });
    long sent = 0;
    do {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        ++sent;
        MSG msg;
        while (!g_destroyed && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    } while (!done && !g_destroyed);
    render.join();
    const bool ok = !g_destroyed && g_closes == sent;
    std::printf("%s: %s, %ld closes sent, %ld arrived%s\n", ok ? "ok" : "FAIL", what, sent, g_closes,
                g_destroyed ? ", window destroyed" : "");
    std::fflush(stdout);
    return ok;
}

} // namespace

int
main()
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = appWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"DisplayXRCursorDepthTest";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    if (hwnd == nullptr) {
        std::printf("FAIL: no window (%lu)\n", GetLastError());
        return 1;
    }
    const auto proc = [&] { return reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC)); };

    if (!closesArriveWhile(hwnd, "hook and unhook", [&] {
            for (int i = 0; i < 20000; ++i) dxr::cursorPlatformWin32(hwnd);
        })) return 1;
    if (proc() != appWndProc) return std::printf("FAIL: the app's procedure was not restored\n"), 1;

    // CursorDepth::setWindowWin32 makes the new adapter before it drops the old one.
    if (!closesArriveWhile(hwnd, "replace an adapter", [&] {
            auto cursor = dxr::cursorPlatformWin32(hwnd);
            for (int i = 0; i < 2000; ++i) cursor = dxr::cursorPlatformWin32(hwnd);
        })) return 1;
    if (proc() != appWndProc) return std::printf("FAIL: not restored after replacing\n"), 1;

    // Somebody subclasses after us (the display's weaver does): our procedure stays in
    // their chain, and a new adapter must not hook on top of itself.
    if (!closesArriveWhile(hwnd, "a later subclass", [&] {
            auto cursor = dxr::cursorPlatformWin32(hwnd);
            g_laterPrev = proc();
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&laterWndProc));
            cursor.reset();
            for (int i = 0; i < 2000; ++i) dxr::cursorPlatformWin32(hwnd);
        })) return 1;

    DestroyWindow(hwnd);
    return 0;
}
