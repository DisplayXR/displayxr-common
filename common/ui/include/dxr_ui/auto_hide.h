// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Chrome auto-hide timing (displayxr::ui_layout, header-only).
 *
 * In 3D the chrome fades after 4 s without input and comes back on any mouse move,
 * tap or key; in 2D it never hides. Anything open -- a sheet, a menu, a held button,
 * the pointer resting on the chrome -- holds it up. Pure: the caller passes the clock.
 */
#pragma once

#include "dxr_ui/theme.h"

namespace dxr::ui {

class AutoHide {
public:
    //! Any user input (pointer move, tap, key).
    void Poke(double now) { last_ = now; }

    //! The chrome's opacity this frame, 0..1. `canHide`: the display is in 3D (and the
    //! app allows hiding); `held`: a sheet is open or the pointer is on the chrome.
    float Alpha(double now, bool canHide, bool held, const Theme& t = DefaultTheme()) {
        if (last_ < 0.0) last_ = now;  // shown on first use
        if (!canHide || held) {
            last_ = now > last_ ? now : last_;
            return 1.0f;
        }
        const double idle = now - last_;
        if (idle <= t.autoHideSeconds) return 1.0f;
        const double f = (idle - t.autoHideSeconds) / (t.fadeSeconds > 0.0f ? t.fadeSeconds : 1e-3f);
        return f >= 1.0 ? 0.0f : (float)(1.0 - f);
    }

    double LastInput() const { return last_; }

private:
    double last_ = -1.0;
};

}  // namespace dxr::ui
