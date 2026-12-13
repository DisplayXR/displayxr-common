// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Window size classes (displayxr::ui_layout, header-only).
 *
 * The layout changes on the class, live while the window is resized, never on raw
 * pixels: Compact under 600 dp wide (phone portrait, a small desktop window), Medium
 * 600-1023 dp (phone landscape, tablet portrait, half a screen), Expanded from 1024 dp.
 * Height counts too: under 480 dp tall the top bar and the dock merge into one bar so
 * the model keeps the screen -- but only when the dock is at the bottom. A landscape
 * window (wider than tall, which is every short phone-landscape window) puts the dock on
 * a vertical rail at the right edge instead (layout.h), so the bottom band is free and
 * nothing needs merging.
 */
#pragma once

#include "dxr_ui/theme.h"

namespace dxr::ui {

enum class SizeClass { Compact, Medium, Expanded };

struct WindowClass {
    SizeClass width = SizeClass::Expanded;
    bool shortHeight = false;  //!< under theme.shortBelow dp tall: one merged bar
};

inline WindowClass Classify(float widthDp, float heightDp, const Theme& t = DefaultTheme()) {
    WindowClass c;
    c.width = widthDp < t.compactBelow    ? SizeClass::Compact
              : widthDp < t.expandedFrom ? SizeClass::Medium
                                          : SizeClass::Expanded;
    c.shortHeight = heightDp < t.shortBelow;
    return c;
}

inline const char* SizeClassName(SizeClass c) {
    return c == SizeClass::Compact ? "compact" : c == SizeClass::Medium ? "medium" : "expanded";
}

}  // namespace dxr::ui
