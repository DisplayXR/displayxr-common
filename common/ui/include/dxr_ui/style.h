// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// The "dark glass" ImGui style and the UI type scales, promoted from the media player
// (src/ui/TransportUI.h at d10a520: ApplyMediaPlayerStyle and the font sizes ImGuiLayer
// bakes; the transport bar itself stays in the player). Plus the viewer kit's own type
// scale (KitText), sized in dp from theme.h.
#pragma once

#include "imgui.h"

namespace dxr::ui {

// The player's "dark glass" look. `metricScale` is 1.0 on desktop, ~1.6 on touch: it
// scales padding, grab sizes and the UI font size only.
void ApplyMediaPlayerStyle(float metricScale = 1.0f);
inline void ApplyStyle(float metricScale = 1.0f) { ApplyMediaPlayerStyle(metricScale); }

// The UI font size in HUD pixels for that metricScale, times the UI scale and the
// system font scale (ui_scale.h), rounded up.
float UiFontPx(float metricScale = 1.0f);

// The 2D/3D switch's knob label: a size up from UiFontPx (ImGuiLayer bakes it).
float SwitchFontPx(float metricScale = 1.0f);
inline ImFont* g_switchFont = nullptr;

// The touch type scale: Title ~22 dp, Row 18 dp, Small 14 dp. Rasterized on touch only
// (metricScale > 1); null elsewhere, which means the UI font.
enum class TextStyle { Title, Row, Small };
float TextStylePx(TextStyle style, float metricScale = 1.0f);
inline ImFont* g_titleFont = nullptr;
inline ImFont* g_rowFont = nullptr;
inline ImFont* g_smallFont = nullptr;
ImFont* StyleFont(TextStyle style);

// The desktop browser's type scale (unused on touch, where ImGuiLayer leaves it null).
enum class DeskText { Title, Body, Label, Meta, Badge, Count };
float DeskTextPx(DeskText style);
inline ImFont* g_deskFonts[(int)DeskText::Count] = {};
inline ImFont* DeskFont(DeskText style) { return g_deskFonts[(int)style]; }

// The viewer kit's type scale (theme.h: label 15, title 16, sheet title 18, heading 26,
// small 14 dp -- never below 14 dp, so the lens never splits a glyph into thin lines).
// Rasterized on every leg at ui_scale.h's PxPerDp() times the system font scale.
enum class KitText { Small, Label, Title, SheetTitle, Heading, Count };
float KitTextDp(KitText style);
float KitTextPx(KitText style);
inline ImFont* g_kitFonts[(int)KitText::Count] = {};
inline ImFont* KitFont(KitText style) { return g_kitFonts[(int)style]; }

}  // namespace dxr::ui
