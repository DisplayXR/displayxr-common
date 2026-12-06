// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// GridView: THE drawing seam of the content browser. It owns a scrolling grid in a band of
// the host's window (a GridLayout under a TouchScroller), takes the pointer in host pixels,
// and says each frame which tiles are on screen and where. It draws nothing: the host walks
// Visible() and paints each tile with whatever it has (Dear ImGui draw lists, Vulkan quads,
// Direct2D), so the module needs no UI library and no graphics API.
//
// A frame, in the host:
//
//   view.SetViewport(x, y, w, h);                 // the band the grid scrolls in
//   view.Build({items.size()}, false, columns, tile, gutter, 0.0f, tile + captionH);
//   if (pressStarted) view.Press(px, py, now);     // also Move / Release / Wheel
//   size_t tapped;
//   if (released && view.Release(now, tapped)) open(items[tapped]);
//   view.Update(now);                              // the fling
//   view.Visible(tiles);                           // then draw each, clipped to the band
//
// Coordinates are host pixels, y down. Pure logic, render thread; times in seconds.
//
// THE LONG-PRESS RULE. A press held still on a tile is a tap when it is released, however
// long it was held, unless the host calls TakeLongPress() while it is held: the call that
// returns true turns that press into a long press, and its release is then no tap. A host
// with no long-press action (a picker with nothing but "open") never calls it, and a slow
// finger still opens the tile.
#pragma once

#include "dxr_browser/layout.h"
#include "dxr_browser/touch_scroller.h"

#include <cstddef>
#include <vector>

namespace dxr::browser {

// One tile on screen this frame.
struct VisibleTile {
    size_t position = 0;               // its place in the grid, 0..Layout().Tiles()-1
    float x = 0.0f, y = 0.0f;          // top left, host px, scrolled; may lie partly outside the viewport
    float w = 0.0f, h = 0.0f;
    bool pressed = false;              // under a press that has not become a drag: highlight it
};

class GridView {
public:
    // The tile width that fits `columns` tiles and their gutters in `width`, floored to a
    // whole pixel and capped at `maxTile` (<= 0: no cap). Never negative.
    static float TileWidth(float width, int columns, float gutter, float maxTile = 0.0f);

    // The band of the window the grid scrolls in, host px. The grid is clipped to it.
    void SetViewport(float x, float y, float w, float h);
    // Space inside the band: the grid's left edge `left` px in (e.g. to centre a short row),
    // `top` px of padding above the first row and `bottom` px below the last.
    void SetPadding(float left, float top, float bottom);
    // How far a press may move and still be a tap, px.
    void SetSlop(float px) { scroller_.SetSlop(px); }
    // Centre the grid in the viewport when its widest row is narrower than the space
    // (fewer tiles than columns): the rows start where that row is centred, and a short last
    // row stays aligned under the others. The left padding is then ignored. Off by default.
    void SetCentered(bool on);
    // Back to the top with no press in progress (the browser is about to show again).
    void Reset();

    // Lay the grid out (GridLayout::Build) and clamp the scroll to it. Call every frame or
    // whenever the content or the viewport changes.
    void Build(const std::vector<size_t>& sections, bool headers, int columns, float tile, float gutter,
               float headerHeight, float tileHeight = -1.0f);

    // --- Pointer, host px ---
    // A press. False (and ignored) outside the viewport.
    bool Press(float x, float y, double t);
    void Move(float x, float y, double t);
    // The press ends. True when it was a tap on a tile, which is then `tapped`. A held
    // press is a tap too unless TakeLongPress() claimed it (see the long-press rule above).
    bool Release(double t, size_t& tapped);
    // The press is not ours after all (the system took it): end it with no tap and no fling.
    void Cancel();
    // True once when the press has been held still on a tile long enough (TouchScroller's
    // long press, 0.5 s); `tile` is that tile. The release that follows is then not a tap.
    // Never called: a held press stays a tap.
    bool TakeLongPress(double t, size_t& tile);
    // A wheel or trackpad scroll: `dy` px, + scrolls the content up. Stops a fling.
    void Wheel(float dy);
    // Advance a fling to `t`. Once a frame.
    void Update(double t) { scroller_.Update(t); }

    // --- What to draw ---
    // The tiles in rows that reach into the viewport, in grid order.
    void Visible(std::vector<VisibleTile>& out) const;
    // The tile under (x, y), host px; false over a gutter, a header, outside the viewport or
    // past the last tile.
    bool TileAt(float x, float y, size_t& p) const;
    // Tile `p`'s rect, host px, scrolled.
    bool TileRect(size_t p, float& x, float& y, float& w, float& h) const;
    // Where the grid's content point (0, 0) is in host px this frame: add a GridLayout
    // position (a section header's HeaderY()) to place it.
    void Origin(float& x, float& y) const;

    // --- Scroll ---
    float Offset() const { return scroller_.Offset(); }
    void SetOffset(float offset) { scroller_.SetOffset(offset); }
    // Scroll so tile `p`'s row (or its section's header) is at the top.
    void ScrollTo(size_t p) { scroller_.SetOffset(layout_.OffsetOf(p)); }
    // The largest offset: what does not fit in the viewport.
    float Limit() const;

    const GridLayout& Layout() const { return layout_; }
    const TouchScroller& Scroller() const { return scroller_; }
    // The tile under the current press, if any (for a press highlight drawn elsewhere).
    bool PressedTile(size_t& p) const;

private:
    bool InViewport(float x, float y) const;
    float Left() const;  // the grid's left edge within the viewport

    GridLayout layout_;
    TouchScroller scroller_;
    float vx_ = 0.0f, vy_ = 0.0f, vw_ = 0.0f, vh_ = 0.0f;
    float padLeft_ = 0.0f, padTop_ = 0.0f, padBottom_ = 0.0f;
    float tileW_ = 0.0f, tileH_ = 0.0f;
    float rowW_ = 0.0f;  // the widest row's width
    bool centered_ = false;
    bool pressing_ = false;
    bool hasPressedTile_ = false;
    size_t pressedTile_ = 0;
};

}  // namespace dxr::browser
