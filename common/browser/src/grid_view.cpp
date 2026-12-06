// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_browser/grid_view.h"

#include <algorithm>
#include <cmath>

namespace dxr::browser {

float GridView::TileWidth(float width, int columns, float gutter, float maxTile) {
    const int c = std::max(1, columns);
    float tile = std::floor((width - gutter * (float)(c - 1)) / (float)c);
    if (maxTile > 0.0f) tile = std::min(tile, maxTile);
    return std::max(0.0f, tile);
}

void GridView::SetViewport(float x, float y, float w, float h) {
    vx_ = x;
    vy_ = y;
    vw_ = std::max(0.0f, w);
    vh_ = std::max(0.0f, h);
    scroller_.SetLimit(Limit());
}

void GridView::SetPadding(float left, float top, float bottom) {
    padLeft_ = left;
    padTop_ = top;
    padBottom_ = bottom;
    scroller_.SetLimit(Limit());
}

void GridView::SetCentered(bool on) { centered_ = on; }

void GridView::Reset() {
    Cancel();
    scroller_.SetOffset(0.0f);
}

float GridView::Left() const {
    if (centered_ && rowW_ > 0.0f && rowW_ < vw_) return std::round((vw_ - rowW_) * 0.5f);
    return padLeft_;
}

void GridView::Build(const std::vector<size_t>& sections, bool headers, int columns, float tile, float gutter,
                     float headerHeight, float tileHeight) {
    layout_.Build(sections, headers, columns, tile, gutter, headerHeight, tileHeight);
    tileW_ = tile;
    tileH_ = tileHeight < 0.0f ? tile : tileHeight;
    size_t widest = 0;
    for (size_t count : sections) widest = std::max(widest, count);
    widest = std::min(widest, (size_t)std::max(1, columns));
    rowW_ = widest ? (float)widest * (tile + gutter) - gutter : 0.0f;
    scroller_.SetLimit(Limit());
    if (hasPressedTile_ && pressedTile_ >= layout_.Tiles()) hasPressedTile_ = false;
}

float GridView::Limit() const {
    const float content = layout_.Tiles() ? padTop_ + layout_.Height() + padBottom_ : 0.0f;
    return std::max(0.0f, content - vh_);
}

bool GridView::InViewport(float x, float y) const {
    return x >= vx_ && y >= vy_ && x < vx_ + vw_ && y < vy_ + vh_;
}

void GridView::Origin(float& x, float& y) const {
    x = vx_ + Left();
    y = vy_ + padTop_ - scroller_.Offset();
}

bool GridView::Press(float x, float y, double t) {
    if (!InViewport(x, y)) return false;
    pressing_ = true;
    scroller_.Press(x, y, t);
    hasPressedTile_ = TileAt(x, y, pressedTile_);
    return true;
}

void GridView::Move(float x, float y, double t) {
    if (!pressing_) return;
    scroller_.Move(x, y, t);
    if (scroller_.Dragging()) hasPressedTile_ = false;
}

bool GridView::Release(double t, size_t& tapped) {
    if (!pressing_) return false;
    pressing_ = false;
    const bool tap = scroller_.Release(t);
    const bool onTile = hasPressedTile_;
    hasPressedTile_ = false;
    if (!tap || !onTile) return false;
    tapped = pressedTile_;
    return true;
}

void GridView::Cancel() {
    if (!pressing_) return;
    pressing_ = false;
    hasPressedTile_ = false;
    const float offset = scroller_.Offset();
    (void)scroller_.Release(0.0);
    scroller_.SetOffset(offset);  // stops a fling the release may have started
}

bool GridView::TakeLongPress(double t, size_t& tile) {
    if (!pressing_ || !hasPressedTile_ || !scroller_.TakeLongPress(t)) return false;
    tile = pressedTile_;
    return true;
}

void GridView::Wheel(float dy) { scroller_.SetOffset(scroller_.Offset() + dy); }

void GridView::Visible(std::vector<VisibleTile>& out) const {
    out.clear();
    size_t first = 0, end = 0;
    const float top = scroller_.Offset() - padTop_;
    layout_.Range(top, top + vh_, first, end);
    float ox = 0.0f, oy = 0.0f;
    Origin(ox, oy);
    const bool highlight = pressing_ && hasPressedTile_ && scroller_.Pressed() && !scroller_.Dragging();
    for (size_t p = first; p < end; ++p) {
        float x = 0.0f, y = 0.0f;
        if (!layout_.TilePos(p, x, y)) continue;
        VisibleTile v;
        v.position = p;
        v.x = ox + x;
        v.y = oy + y;
        v.w = tileW_;
        v.h = tileH_;
        v.pressed = highlight && pressedTile_ == p;
        out.push_back(v);
    }
}

bool GridView::TileAt(float x, float y, size_t& p) const {
    if (!InViewport(x, y)) return false;
    float ox = 0.0f, oy = 0.0f;
    Origin(ox, oy);
    return layout_.TileAt(x - ox, y - oy, p);
}

bool GridView::TileRect(size_t p, float& x, float& y, float& w, float& h) const {
    float tx = 0.0f, ty = 0.0f;
    if (!layout_.TilePos(p, tx, ty)) return false;
    float ox = 0.0f, oy = 0.0f;
    Origin(ox, oy);
    x = ox + tx;
    y = oy + ty;
    w = tileW_;
    h = tileH_;
    return true;
}

bool GridView::PressedTile(size_t& p) const {
    if (!pressing_ || !hasPressedTile_) return false;
    p = pressedTile_;
    return true;
}

}  // namespace dxr::browser
