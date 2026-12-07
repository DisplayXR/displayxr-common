// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Grid3D: the browser grid in 3D. Each tile's thumbnail is a pair of views; with the panel
// in its 3D mode the host draws the first view's picture into the views that show the left
// image and the second view's picture into the others, into its projection layer, at the
// rects the 2D UI laid out THAT frame. The UI stays the flat chrome on top (one image, at
// the display plane), transparent over the tiles. In 2D only the first view is drawn.
//
// This file is the pure part, so it has unit tests: where a tile's second picture is, how
// far apart the two crops move to set the tile's depth (and the zoom that makes room for
// it), the flat border every tile fades to, the tile-rect to per-view quad and scissor
// maths, which view shows which picture, and the rendering-mode borrow the browser holds
// while it shows. No UI library, no graphics API, no OpenXR. Render thread.
//
// Moved from the media player's src/browser/StereoGrid.h (displayxr-demo-mediaplayer #180).
// Left in the player: its stereo layouts (this takes a PairPacking) and its depth
// measurement (this takes a TileDepth from wherever the host gets one).
//
// Units. "Tile widths" are fractions of the tile's own width; a disparity in tile widths
// is the same at every tile size, so a picture keeps its proportions in depth as the tile
// grows or shrinks. Uncrossed is + (behind the display plane), crossed is - (in front).
#pragma once

#include <cstdint>
#include <vector>

namespace dxr::browser {

// A rectangle in normalised coordinates ([0, 1] over an image, or over a view).
struct UvRect {
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    float W() const { return u1 - u0; }
    float H() const { return v1 - v0; }
};

// How a thumbnail carries its two views: one picture (flat), side by side (first view on
// the left half), or top and bottom (first view on top).
enum class PairPacking { None, SideBySide, TopBottom };

// The second view's copy of the first view's region (x, y, w, h) of a fullW x fullH
// thumbnail: the same place in the other half. False for PairPacking::None or a region that
// does not fit in the other half.
bool OtherViewRegion(PairPacking packing, uint32_t fullW, uint32_t fullH, uint32_t x, uint32_t y, uint32_t w,
                     uint32_t h, uint32_t& ox, uint32_t& oy);

// A tile's slot holds the first view's picture under the item's id. The second view's goes
// in a slot of its own, under this key (ids are >= 0; -1 is "none").
inline int64_t SecondViewKey(int64_t id) { return -id - 2; }

// What is known about a pair's depth, as fractions of the view's width, crossed + (the sign
// of an auto-convergence estimate: x_first - x_second, + = in front of the plane).
struct TileDepth {
    bool ok = false;
    float subject = 0.0f;   // the subject (the nearest strong disparity mode)
    float nearest = 0.0f;   // the nearest content, >= subject
    float cropFrac = 1.0f;  // the tile's square's width over the view's width
};

// How deep a tile sits, in tile widths, uncrossed (+ = behind the plane).
struct DepthPolicy {
    float subjectBehind = 0.0025f;  // where the subject goes: just behind the plane
    float maxBehind = 0.01f;        // the subject is pushed no further back than this
    float unmeasured = 0.005f;      // no estimate: bias the whole picture back by this
    float maxShift = 0.06f;         // a bad estimate never moves a crop further than this
};

// A pair authored with its depth already placed (rendered with the viewer's own rig,
// converged where the app wants it): no shift at all, measured or not.
inline DepthPolicy AuthoredDepth() { return DepthPolicy{0.0f, 0.0f, 0.0f, 0.0f}; }

// The uncrossed disparity to ADD to a tile, in tile widths: puts the subject at
// policy.subjectBehind, then pushes further (up to maxBehind for the subject) so the
// nearest content is not in front of the plane, clamped to +-maxShift. `cropFrac` is the
// crop's width over the view's width (a measured fraction of the view becomes a fraction
// of the tile).
float TileShift(const TileDepth& d, float cropFrac, const DepthPolicy& policy);

// Move the two crops apart by `shift` tile widths: the first view's picture moves left and
// the second view's right by half each, adding `shift` of uncrossed disparity. Both crops
// stay inside their view: when the shift would leave one, both zoom in about their centres
// by the same amount. False (crops unchanged) when it would take more than a 2x zoom.
bool ApplyShift(UvRect& first, UvRect& second, const UvRect& firstView, const UvRect& secondView, float shift);

// A pair tile's two crops, each normalised over its view's slot image, moved apart by
// TileShift (`d` may be null: unmeasured). Returns the shift applied, in tile widths (0 when
// it did not fit, or the policy asked for none).
float PairCrops(const TileDepth* d, const DepthPolicy& policy, UvRect& first, UvRect& second);

// `r` (normalised over a slot's image) mapped into the page uv of the slot, uv0..uv1.
UvRect InSlot(const UvRect& r, float slotU0, float slotV0, float slotU1, float slotV1);

// The flat border. A tile fades to the grid's background over `fadePx` at each edge, the
// same in every view, so its edge sits at the display plane and never cuts something in
// front of it. The fade as a fraction of the tile's width and height (what a shader takes):
void TileFade(float fadePx, float tileW, float tileH, float out[2]);
// The weight of the picture (1) against the background (0) at (s, t) in [0, 1] across the
// tile: smoothstep over the fade at each edge, the two axes multiplied. The reference for
// the host's fragment shader:
//     vec2 e = min(local, 1.0 - local) / max(fade, vec2(1e-5));
//     vec2 k = smoothstep(0.0, 1.0, clamp(e, 0.0, 1.0));
//     colour = mix(background, picture, k.x * k.y);
float FadeWeight(float s, float t, const float fade[2]);

// One tile of the 3D grid, this frame. A flat tile has the same page and crop twice.
struct PairTile {
    uint64_t texture[2] = {0, 0};                      // the host's texture for each view (opaque)
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;  // UI px
    UvRect uv[2];                                      // page uv: the first view's crop, the second's
};

// What the host's renderer draws into its projection layer this frame. The UI fills each
// view's tile of the atlas, so a UI pixel maps to the same place in every view.
struct Grid3DFrame {
    bool active = false;
    float uiW = 0.0f, uiH = 0.0f;
    float clip[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // UI px: the grid; nothing is drawn outside it
    float background[3] = {0.0f, 0.0f, 0.0f};  // display-referred: the colour behind the tiles
    float fade = 0.0f;                          // UI px: the flat border every tile fades to
    std::vector<PairTile> tiles;
};

// A UI-px rect as a quad in one view, normalised over the view's tile. False when it is
// empty or the UI has no size.
bool ViewQuad(float x0, float y0, float x1, float y1, float uiW, float uiH, UvRect& out);
// A UI-px clip as a scissor in an atlas of render tiles: tile (tx, ty) of renderW x
// renderH. False when nothing is left.
bool ViewScissor(const float clip[4], float uiW, float uiH, uint32_t tx, uint32_t ty, uint32_t renderW,
                 uint32_t renderH, int32_t& x, int32_t& y, uint32_t& w, uint32_t& h);
// Whether view `view` of a `cols`-column atlas shows the second picture: view 0 shows the
// first; with more than one column a view shows the second unless it is in the first
// column, so a 2x2 quad mode alternates by column.
bool ShowsSecond(uint32_t view, uint32_t cols);

// The rendering mode the browser wants: its 3D mode when the 3D grid is on and the mode
// exists, else the flat mode. -1 when neither exists.
int32_t BrowserMode(bool grid3D, int32_t flat, int32_t mode3D);

// The rendering mode the browser borrows while it shows, and hands back on close. Borrow()
// is called whenever the wanted mode may have changed (each frame the browser shows is
// fine); it returns a mode to request, or -1. It asks once per change, asks again when the
// runtime lands on another mode, and asks for the mode already in force when a request it
// made for another one may still be pending. The mode in force when the first borrow began
// is the one Return() hands back, and only if the borrowed mode is still the one in force
// (the user may have changed it meanwhile).
class ModeBorrow {
public:
    int32_t Borrow(int32_t want, int32_t active);
    int32_t Return(int32_t active);
    bool Borrowing() const { return borrowed_ >= 0; }
    int32_t Borrowed() const { return borrowed_; }
    int32_t Before() const { return before_; }

private:
    int32_t before_ = -1;
    int32_t borrowed_ = -1;
    int32_t requested_ = -1;  // the last mode asked for, until the runtime changes mode
    int32_t lastActive_ = -1;
};

}  // namespace dxr::browser
