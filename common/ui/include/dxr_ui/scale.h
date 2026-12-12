// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  dp from the OS scale, and the safe-area insets (displayxr::ui_layout).
 *
 * The kit sizes everything in dp and never in window fractions. Each leg turns its
 * platform's scale into HUD pixels per dp once (and again when the window moves to a
 * display with another scale):
 *
 *   Windows  GetDpiForWindow(hwnd) / 96
 *   macOS    NSWindow.backingScaleFactor (when the HUD is in backing pixels)
 *   Linux    the window helper's scale (dxr_linux_window: Xft.dpi / 96, Wayland's
 *            preferred fractional scale)
 *   Android  AConfiguration_getDensity / 160 (DisplayMetrics.density)
 *
 * Insets are the edges the system covers -- status bar, navigation bar, camera
 * cutout -- in HUD pixels (Android: the activity's WindowInsets; zero elsewhere).
 * The chrome keeps out of them.
 */
#pragma once

namespace dxr::ui {

inline float PxPerDpFromDpi(float dpi, float baseDpi) { return dpi > 0.0f && baseDpi > 0.0f ? dpi / baseDpi : 1.0f; }
//! Windows: GetDpiForWindow.
inline float PxPerDpFromWindowsDpi(float dpi) { return PxPerDpFromDpi(dpi, 96.0f); }
//! Android: AConfiguration_getDensity (dpi).
inline float PxPerDpFromAndroidDensityDpi(float dpi) { return PxPerDpFromDpi(dpi, 160.0f); }

struct Insets {
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;  //!< HUD pixels
};

}  // namespace dxr::ui
