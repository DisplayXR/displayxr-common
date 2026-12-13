// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The setting chip's timing (displayxr::ui_layout, header-only).
 *
 * The chip is the kit's one transient message pill (it is also what ChromeFrame::toast
 * draws): when a setting changes and its new value is not otherwise on screen -- the
 * lighting preset, 2D / 3D, auto-rotate, a reset, play / pause, a clip, anything a key or
 * a gesture changed -- one pill names the new state ("Lighting · Studio", "3D on").
 *
 * The rules: fade in over 150 ms, hold 1.2 s, fade out over 300 ms. One chip at a time --
 * a new one replaces the text in place and restarts the hold (no stacking, no queue);
 * while it is already showing it does not fade in again. Reduced motion: no fades, it is
 * simply shown for the in + hold time and then gone. It takes no input and never brings
 * the rest of the chrome back (it shows while the chrome is auto-hidden in 3D -- then it
 * is the only feedback). Pure: the caller passes the clock.
 */
#pragma once

#include "dxr_ui/glyph.h"
#include "dxr_ui/theme.h"

#include <string>

namespace dxr::ui {

class ChipTimer {
public:
    //! A new chip at `now`. Replacing a visible chip keeps it fully shown (no new fade-in).
    void Show(double now, const Theme& t = DefaultTheme()) {
        const float a = Alpha(now, false, t);
        // Already (partly) up: start as if the fade-in had just finished.
        start_ = a > 0.0f ? now - t.chipFadeInSeconds : now;
    }
    void Clear() { start_ = -1.0; }

    //! 0..1 this frame. `reducedMotion`: 1 for the in + hold time, then 0.
    float Alpha(double now, bool reducedMotion, const Theme& t = DefaultTheme()) const {
        if (start_ < 0.0) return 0.0f;
        const double e = now - start_;
        const double in = t.chipFadeInSeconds, hold = t.chipHoldSeconds, out = t.chipFadeOutSeconds;
        if (e < 0.0) return 0.0f;
        if (reducedMotion) return e < in + hold ? 1.0f : 0.0f;
        if (e < in) return in > 0.0 ? (float)(e / in) : 1.0f;
        if (e < in + hold) return 1.0f;
        if (e < in + hold + out) return out > 0.0 ? (float)(1.0 - (e - in - hold) / out) : 0.0f;
        return 0.0f;
    }
    bool Active(double now, bool reducedMotion, const Theme& t = DefaultTheme()) const {
        return Alpha(now, reducedMotion, t) > 0.0f;
    }

private:
    double start_ = -1.0;
};

}  // namespace dxr::ui
