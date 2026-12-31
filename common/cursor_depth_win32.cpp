// Copyright 2026, DisplayXR contributors
// SPDX-License-Identifier: Apache-2.0
/*!
 * @file
 * @brief Win32 window adapter for dxr::CursorDepth (cursor_depth.h).
 *
 * Pointer: GetCursorPos -> ScreenToClient over GetClientRect. Both are in the
 * process's DPI space, so the ratio is right whatever the awareness.
 *
 * OS cursor: Windows re-sets the cursor on every WM_SETCURSOR, so hiding it
 * means answering WM_SETCURSOR (HTCLIENT) with SetCursor(NULL). The adapter
 * subclasses the window procedure (SetWindowLongPtrW, chained with
 * CallWindowProcW — callable from the render thread, unlike
 * SetWindowSubclass) and, on each hide/show transition, posts itself a
 * private message so the change takes effect on the WINDOW's thread without
 * waiting for the next mouse move. Only the client area is affected: the
 * frame, title bar and other windows keep their cursors. The original
 * procedure is restored on destruction when ours is still installed.
 *
 * The render thread hooks and unhooks while the window's thread may be inside
 * our procedure, or just about to enter it. So the state is complete before
 * the procedure goes in, and it stays with the window afterwards: a message
 * that arrives late still reaches the app. Handing it to DefWindowProc instead
 * destroyed the window on a WM_CLOSE posted as the render thread ended, and the
 * app, which never saw that message, did not quit.
 */
#ifdef _WIN32

#include "cursor_depth.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>

namespace dxr {
namespace {

const wchar_t *const kProp = L"DisplayXR.CursorDepth";

UINT
refreshMessage()
{
    static const UINT msg = RegisterWindowMessageW(L"DisplayXR.CursorDepth.Refresh");
    return msg;
}

struct Win32State
{
    HWND hwnd = nullptr;
    std::atomic<WNDPROC> prev{nullptr};
    std::atomic<bool> hidden{false};
    // Only touched where adapters are made and destroyed (the render thread).
    bool installed = false; // our procedure is in the window's chain
    int users = 0;          // adapters alive on this window
};

bool
pointerOverClient(HWND hwnd)
{
    POINT pt;
    if (!GetCursorPos(&pt) || WindowFromPoint(pt) != hwnd) return false;
    RECT rc;
    if (!GetClientRect(hwnd, &rc) || !ScreenToClient(hwnd, &pt)) return false;
    return pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom;
}

LRESULT CALLBACK
cursorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Win32State *s = static_cast<Win32State *>(GetPropW(hwnd, kProp));
    if (s == nullptr) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && s->hidden.load()) {
        SetCursor(nullptr);
        return TRUE;
    }
    if (msg == refreshMessage()) {
        if (pointerOverClient(hwnd)) {
            // Re-run the normal WM_SETCURSOR path: hidden -> NULL above; shown
            // -> the app's own handler (or DefWindowProc's class cursor).
            SendMessageW(hwnd, WM_SETCURSOR, (WPARAM)hwnd, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        }
        return 0;
    }
    return CallWindowProcW(s->prev.load(), hwnd, msg, wp, lp);
}

class Win32CursorPlatform final : public CursorPlatform
{
public:
    explicit Win32CursorPlatform(HWND hwnd)
    {
        if (hwnd == nullptr || !IsWindow(hwnd)) {
            m_state = new Win32State;
            m_state->hwnd = hwnd;
            return;
        }
        refreshMessage();
        // The state an earlier adapter left on this window (see the destructor).
        m_state = static_cast<Win32State *>(GetPropW(hwnd, kProp));
        if (m_state != nullptr && m_state->installed) {
            // Already in the chain (a replaced adapter not destroyed yet, or a later
            // subclass kept us there): hooking twice would make us call ourselves.
            ++m_state->users;
            m_hooked = true;
            return;
        }
        if (m_state == nullptr) {
            m_state = new Win32State;
            m_state->hwnd = hwnd;
            if (!SetPropW(hwnd, kProp, m_state)) return;
        }
        m_state->prev = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
        const LONG_PTR prev = SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&cursorWndProc));
        if (prev == 0) return;
        m_state->prev = reinterpret_cast<WNDPROC>(prev);
        m_state->installed = true;
        ++m_state->users;
        m_hooked = true;
    }

    ~Win32CursorPlatform() override
    {
        HWND hwnd = m_state->hwnd;
        if (m_hooked && --m_state->users > 0) return; // another adapter has taken over
        m_state->hidden = false;
        // The state is not freed: the window's thread may still be using it. A few
        // bytes, once per window, and the next adapter on this window takes them over.
        if (!m_hooked || !IsWindow(hwnd)) return;
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC)) == &cursorWndProc) {
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m_state->prev.load()));
            m_state->installed = false;
            PostMessageW(hwnd, WM_MOUSEMOVE, 0, 0); // let the app's cursor come back promptly
            return;
        }
        // Someone subclassed after us: leave our proc chained, inert (hidden =
        // false), rather than cut their chain off.
    }

    bool pointerUV(XrVector2f &uv) override
    {
        HWND hwnd = m_state->hwnd;
        if (hwnd == nullptr) return false;
        POINT pt;
        RECT rc;
        if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt) || !GetClientRect(hwnd, &rc)) return false;
        return cursorCanvasUV(pt.x, pt.y, rc.right - rc.left, rc.bottom - rc.top, false, uv);
    }

    void setOsCursorHidden(bool hidden) override
    {
        m_state->hidden = hidden;
        if (m_hooked) PostMessageW(m_state->hwnd, refreshMessage(), 0, 0);
    }

private:
    Win32State *m_state = nullptr; // heap: outlives us (see the destructor)
    bool m_hooked = false;
};

} // namespace

std::unique_ptr<CursorPlatform>
cursorPlatformWin32(void *hwnd)
{
    return std::make_unique<Win32CursorPlatform>(static_cast<HWND>(hwnd));
}

} // namespace dxr

#endif // _WIN32
