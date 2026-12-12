// SPDX-License-Identifier: Apache-2.0
//
// Promoted from the media player (src/ui/Icons.h at d10a520) into displayxr::ui.
//
// Icons: every icon the player and the browser draw, as one set (#180). Hand-drawn with
// ImDrawList, so no icon font is needed and they stay sharp at any size. One look: outline
// glyphs, filled only for an active state (the source in force; play and pause are solid
// by convention).
//
// One stroke for all of them. On touch it is g_iconStroke (2 dp, set by the Android leg).
// On desktop (g_iconStroke = 0) a stroke is a fixed fraction of the glyph's box, with the
// per-part weights the player's icons have always had, so the desktop draws exactly the
// pixels it drew before the two hand-drawn sets were merged.
#pragma once

#include "imgui.h"

#include "dxr_ui/glyph.h"

namespace dxr::ui {

// The names: glyph.h (no ImGui).


// One stroke width for every outline, HUD pixels; 0 = the desktop's proportional strokes.
inline float g_iconStroke = 0.0f;

// Draw `glyph` in a `box` x `box` square centred on `center`; the glyph spans about 60% of
// it. `filled`: the active state, for a glyph that has one (a source in force).
void DrawGlyph(ImDrawList* dl, Glyph glyph, ImVec2 center, float box, ImU32 color, bool filled = false);

// The same with an explicit stroke width in HUD pixels (the kit draws its 2 dp strokes
// this way, whatever g_iconStroke says).
void DrawGlyphStroke(ImDrawList* dl, Glyph glyph, ImVec2 center, float box, ImU32 color, float stroke,
                     bool filled = false);

}  // namespace dxr::ui
