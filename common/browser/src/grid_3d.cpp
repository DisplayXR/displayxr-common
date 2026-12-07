// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_browser/grid_3d.h"

#include <algorithm>
#include <cmath>

namespace dxr::browser {

bool OtherViewRegion(PairPacking packing, uint32_t fullW, uint32_t fullH, uint32_t x, uint32_t y, uint32_t w,
                     uint32_t h, uint32_t& ox, uint32_t& oy) {
    ox = x;
    oy = y;
    switch (packing) {
        case PairPacking::SideBySide:
            ox = x + fullW / 2;
            break;
        case PairPacking::TopBottom:
            oy = y + fullH / 2;
            break;
        default:
            return false;
    }
    return w > 0 && h > 0 && ox + w <= fullW && oy + h <= fullH;
}

float TileShift(const TileDepth& d, float cropFrac, const DepthPolicy& policy) {
    if (!(cropFrac > 0.0f)) cropFrac = 1.0f;
    float s = policy.unmeasured;
    if (d.ok) {
        // In tile widths, crossed (+ = in front). A shift s leaves the subject at s - subject
        // behind the plane.
        const float subject = d.subject / cropFrac;
        const float nearest = std::max(d.nearest, d.subject) / cropFrac;
        s = subject + policy.subjectBehind;
        // The nearest content at the plane, as long as the subject stays within maxBehind.
        if (nearest > s) s = std::max(s, std::min(nearest, subject + policy.maxBehind));
    }
    const float m = std::max(0.0f, policy.maxShift);
    return std::max(-m, std::min(m, s));
}

bool ApplyShift(UvRect& first, UvRect& second, const UvRect& firstView, const UvRect& secondView, float shift) {
    if (!(std::fabs(shift) < 0.5f)) return false;
    const float hw = std::min(first.W(), second.W()) * 0.5f;
    if (!(hw > 0.0f)) return false;
    // A crop of half-width h moved by shift * h (its own width times shift / 2): the first
    // crop's centre moves by +, the second's by -. Largest h that keeps both inside.
    float h = hw;
    auto fit = [&](const UvRect& crop, const UvRect& view, float dir) {
        const float c = (crop.u0 + crop.u1) * 0.5f;
        const float s = dir * shift;
        h = std::min(h, (view.u1 - c) / (1.0f + s));
        h = std::min(h, (c - view.u0) / (1.0f - s));
    };
    fit(first, firstView, 1.0f);
    fit(second, secondView, -1.0f);
    if (!(h > hw * 0.5f)) return false;  // more than a 2x zoom: leave the tile unshifted
    const float scale = h / hw;
    auto place = [&](UvRect& crop, float dir) {
        const float cu = (crop.u0 + crop.u1) * 0.5f + dir * shift * h;
        const float cv = (crop.v0 + crop.v1) * 0.5f, hv = crop.H() * 0.5f * scale;
        crop.u0 = cu - h;
        crop.u1 = cu + h;
        crop.v0 = cv - hv;
        crop.v1 = cv + hv;
    };
    place(first, 1.0f);
    place(second, -1.0f);
    return true;
}

float PairCrops(const TileDepth* d, const DepthPolicy& policy, UvRect& first, UvRect& second) {
    first = second = UvRect{};
    const TileDepth none;
    const TileDepth& depth = d ? *d : none;
    const float shift = TileShift(depth, depth.cropFrac, policy);
    if (shift == 0.0f) return 0.0f;  // the whole slot, unzoomed
    const UvRect whole;
    return ApplyShift(first, second, whole, whole, shift) ? shift : 0.0f;
}

UvRect InSlot(const UvRect& r, float slotU0, float slotV0, float slotU1, float slotV1) {
    const float su = slotU1 - slotU0, sv = slotV1 - slotV0;
    return UvRect{slotU0 + su * r.u0, slotV0 + sv * r.v0, slotU0 + su * r.u1, slotV0 + sv * r.v1};
}

void TileFade(float fadePx, float tileW, float tileH, float out[2]) {
    const float f = std::max(0.0f, fadePx);
    out[0] = tileW > 0.0f ? std::min(0.5f, f / tileW) : 0.0f;
    out[1] = tileH > 0.0f ? std::min(0.5f, f / tileH) : 0.0f;
}

float FadeWeight(float s, float t, const float fade[2]) {
    auto axis = [](float p, float f) {
        const float e = std::min(p, 1.0f - p) / std::max(f, 1e-5f);
        const float x = std::min(1.0f, std::max(0.0f, e));
        return x * x * (3.0f - 2.0f * x);
    };
    return axis(s, fade[0]) * axis(t, fade[1]);
}

bool ViewQuad(float x0, float y0, float x1, float y1, float uiW, float uiH, UvRect& out) {
    if (!(uiW > 0.0f) || !(uiH > 0.0f) || !(x1 > x0) || !(y1 > y0)) return false;
    out = UvRect{x0 / uiW, y0 / uiH, x1 / uiW, y1 / uiH};
    return true;
}

bool ViewScissor(const float clip[4], float uiW, float uiH, uint32_t tx, uint32_t ty, uint32_t renderW,
                 uint32_t renderH, int32_t& x, int32_t& y, uint32_t& w, uint32_t& h) {
    if (!(uiW > 0.0f) || !(uiH > 0.0f) || renderW == 0 || renderH == 0) return false;
    const float sx = (float)renderW / uiW, sy = (float)renderH / uiH;
    auto edge = [](float v, float scale, uint32_t size) {
        return (int32_t)std::min((float)size, std::max(0.0f, std::floor(v * scale + 0.5f)));
    };
    const int32_t a = edge(clip[0], sx, renderW), b = edge(clip[1], sy, renderH);
    const int32_t c = edge(clip[2], sx, renderW), d = edge(clip[3], sy, renderH);
    if (c <= a || d <= b) return false;
    x = (int32_t)(tx * renderW) + a;
    y = (int32_t)(ty * renderH) + b;
    w = (uint32_t)(c - a);
    h = (uint32_t)(d - b);
    return true;
}

bool ShowsSecond(uint32_t view, uint32_t cols) { return cols > 1 ? (view % cols) != 0 : view != 0; }

int32_t BrowserMode(bool grid3D, int32_t flat, int32_t mode3D) {
    if (grid3D && mode3D >= 0) return mode3D;
    return flat;
}

int32_t ModeBorrow::Borrow(int32_t want, int32_t active) {
    if (want < 0 || active < 0) return -1;
    if (active != lastActive_) {  // the runtime changed mode: what was asked is answered
        lastActive_ = active;
        requested_ = -1;
    }
    if (borrowed_ < 0) before_ = active;
    borrowed_ = want;
    if (want == active) {
        // Already in force, but an earlier request for another mode may still be on its way
        // (a splash's flat, issued the same frame): ask for this one over it.
        if (requested_ >= 0 && requested_ != want) {
            requested_ = -1;
            return want;
        }
        return -1;
    }
    if (requested_ == want) return -1;  // asked already; the switch is in flight
    requested_ = want;
    return want;
}

int32_t ModeBorrow::Return(int32_t active) {
    const int32_t back =
        (borrowed_ >= 0 && before_ >= 0 && active == borrowed_ && before_ != active) ? before_ : -1;
    before_ = borrowed_ = requested_ = lastActive_ = -1;
    return back;
}

}  // namespace dxr::browser
