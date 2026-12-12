// SPDX-License-Identifier: Apache-2.0
//
// Promoted from the media player (src/ui/UiScale.h at d10a520) into displayxr::ui.
//
// The UI is laid out in HUD pixels so text is pixel-exact at every display scale.
// Hard-coded sizes are written in design units (pixels at 100% scaling) and go
// through Px(); text and ImGui style metrics are already scaled, so never wrap those.
#pragma once

namespace dxr::ui {

// HUD pixels per design unit: the OS display scale on desktop (1.0 at 100%),
// density / 1.5 on Android. Set by ImGuiLayer::SetUiScale.
inline float g_uiScale = 1.0f;

inline float Px(float v) { return v * g_uiScale; }

// Android's dp in HUD pixels. There g_uiScale = density / 1.5, so a design unit is 2/3 dp.
// Only touch code sizes things in dp (the browser, the touch player's chrome).
inline float Dp(float v) { return Px(v * 1.5f); }

// The system's font size setting (Android's Configuration.fontScale, clamped by the
// caller): every UI font size is multiplied by it. Always 1 on desktop.
inline float g_fontScale = 1.0f;

// Top edge (HUD pixels) of the bottom transport this frame, or 0 when none is showing.
// Written by BuildTransportUI, which runs before Pro's UI, so the Pro status line can
// sit above the strip instead of under it.
inline float g_transportTop = 0.0f;

// Top edge of everything docked on the bottom edge this frame — the transport and the Pro
// status line sitting on it — or 0 when nothing is. Bottom-anchored panels (scopes, the
// rig history) end above it rather than covering the status line.
inline float g_bottomUiTop = 0.0f;

// HUD pixels the system's status and nav bars cover at the top and bottom (Android, #180),
// 0 elsewhere. The UI stays clear of them.
inline float g_systemBarTop = 0.0f;
inline float g_systemBarBottom = 0.0f;

// The kit's density-independent pixel (displayxr::ui chrome): HUD pixels per dp. The OS
// scale on desktop (DPI / 96 on Windows, the backing scale on macOS, the window helper's
// scale on Linux), density (dpi / 160) on Android. 0 = derive from g_uiScale (desktop
// metrics) -- set it with ImGuiLayer::SetDpScale. Kit fonts are rasterized at it.
inline float g_pxPerDp = 0.0f;
inline float PxPerDp() { return g_pxPerDp > 0.0f ? g_pxPerDp : g_uiScale; }
inline float KitDp(float v) { return v * PxPerDp(); }

}  // namespace dxr::ui
