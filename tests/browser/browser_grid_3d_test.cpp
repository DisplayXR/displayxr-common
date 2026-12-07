// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Contract test for browser/grid_3d.h (displayxr::browser): where a tile's second picture
// is, the per-tile depth shift and its clamp, an authored pair left alone, keeping a
// shifted crop inside its view, the flat border fade (and that the shader reference fades
// to the background at every edge), the tile-rect to per-view quad and scissor maths,
// which view shows which picture, and the rendering-mode borrow that takes the panel to 3D
// while the 3D grid is on and hands back the mode the app had.
//
// Ported from the media player's tests/stereo_grid_test.cpp (displayxr-demo-mediaplayer
// #180), whose numbers it keeps.

#include "dxr_browser/grid_3d.h"

#include <cmath>
#include <cstdio>

using namespace dxr::browser;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                            \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "  FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); \
            ++g_failures;                                                           \
        }                                                                           \
    } while (0)

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
bool Inside(const UvRect& r, const UvRect& bounds) {
    const float e = 1e-5f;
    return r.u0 >= bounds.u0 - e && r.u1 <= bounds.u1 + e && r.v0 >= bounds.v0 - e && r.v1 <= bounds.v1 + e;
}
float Centre(const UvRect& r) { return (r.u0 + r.u1) * 0.5f; }

void TestOtherView() {
    std::printf("[the second picture: the same place in the other half]\n");
    CHECK(SecondViewKey(0) < -1, "a second-view key is never an id or none");
    CHECK(SecondViewKey(7) != SecondViewKey(8) && SecondViewKey(7) != 7, "keys stay apart");

    // A 1024 x 288 side-by-side thumbnail: the tile's square of the first view is 288 px at 112.
    uint32_t ox = 0, oy = 0;
    CHECK(OtherViewRegion(PairPacking::SideBySide, 1024, 288, 112, 0, 288, 288, ox, oy), "side by side: fits");
    CHECK(ox == 112 + 512 && oy == 0, "side by side: the right half");
    CHECK(OtherViewRegion(PairPacking::TopBottom, 512, 576, 0, 16, 512, 256, ox, oy), "top and bottom: fits");
    CHECK(ox == 0 && oy == 16 + 288, "top and bottom: the bottom half");
    // A 1024 x 512 pair of 512 px squares (a model thumbnail, *_2x1.png): the whole right half.
    CHECK(OtherViewRegion(PairPacking::SideBySide, 1024, 512, 0, 0, 512, 512, ox, oy) && ox == 512 && oy == 0,
          "a 2x1 pair: the right square");
    CHECK(!OtherViewRegion(PairPacking::None, 512, 512, 0, 0, 512, 512, ox, oy), "one picture: no second view");
    CHECK(!OtherViewRegion(PairPacking::SideBySide, 1024, 288, 600, 0, 288, 288, ox, oy), "past the frame: refused");
}

void TestTileShift() {
    std::printf("[the shift: subject just behind, nearest to the plane, a bias, a cap]\n");
    const DepthPolicy p;
    TileDepth none;
    CHECK(Near(TileShift(none, 0.5f, p), p.unmeasured), "no estimate: biased back");

    // The subject 2 % of the view in front, the crop half the view: 4 % of the tile.
    TileDepth e;
    e.ok = true;
    e.subject = 0.02f;
    e.nearest = 0.02f;
    float s = TileShift(e, 0.5f, p);
    CHECK(Near(s, 0.04f + p.subjectBehind), "the subject goes just behind the plane");

    // Nearer content 0.5 % of the tile in front of the subject: pushed to the plane.
    e.nearest = 0.02f + 0.005f * 0.5f;
    CHECK(Near(TileShift(e, 0.5f, p), 0.045f), "the nearest content to the plane");
    // ...but the subject never goes more than maxBehind back.
    e.nearest = 0.10f;
    CHECK(Near(TileShift(e, 0.5f, p) - 0.04f, p.maxBehind), "the subject stops at maxBehind");

    // A subject behind the plane is pulled forward to just behind it.
    e.subject = e.nearest = -0.01f;
    CHECK(Near(TileShift(e, 1.0f, p), -0.01f + p.subjectBehind), "a subject behind: pulled forward");

    // A wild estimate is capped.
    e.subject = e.nearest = 0.5f;
    CHECK(Near(TileShift(e, 0.5f, p), p.maxShift), "capped in front");
    e.subject = e.nearest = -0.5f;
    CHECK(Near(TileShift(e, 0.5f, p), -p.maxShift), "capped behind");
    CHECK(Near(TileShift(e, 0.0f, p), -p.maxShift), "a zero crop counts as the whole view");
    DepthPolicy bad = p;
    bad.maxShift = -0.1f;
    CHECK(Near(TileShift(e, 1.0f, bad), 0.0f), "a negative cap allows no shift");
}

void TestAuthored() {
    std::printf("[an authored pair: no shift, no zoom, measured or not]\n");
    const DepthPolicy a = AuthoredDepth();
    TileDepth e;
    e.ok = true;
    e.subject = e.nearest = 0.03f;
    CHECK(Near(TileShift(TileDepth{}, 1.0f, a), 0.0f), "unmeasured: none");
    CHECK(Near(TileShift(e, 0.5f, a), 0.0f), "measured: none");
    UvRect l, r;
    CHECK(Near(PairCrops(&e, a, l, r), 0.0f), "no shift applied");
    const UvRect whole;
    CHECK(Near(l.u0, whole.u0) && Near(l.u1, whole.u1) && Near(l.v0, 0.0f) && Near(l.v1, 1.0f), "first: the slot");
    CHECK(Near(r.u0, whole.u0) && Near(r.u1, whole.u1) && Near(r.v0, 0.0f) && Near(r.v1, 1.0f), "second: the slot");
}

void TestApplyShift() {
    std::printf("[moving the crops apart, inside their views]\n");
    const UvRect viewL{0.0f, 0.0f, 0.5f, 1.0f}, viewR{0.5f, 0.0f, 1.0f, 1.0f};
    const float half = 0.5f * 288.0f / 512.0f * 0.5f;  // a square crop of a 512 x 288 view
    UvRect l{0.25f - half, 0.0f, 0.25f + half, 1.0f}, r{0.75f - half, 0.0f, 0.75f + half, 1.0f};
    const float w = l.W(), cl = Centre(l), cr = Centre(r);
    CHECK(ApplyShift(l, r, viewL, viewR, 0.02f), "room in a wide view");
    CHECK(Near(l.W(), w) && Near(r.W(), w), "no zoom needed");
    CHECK(Near(Centre(l) - cl, 0.01f * w), "first crop: +shift/2 of its width");
    CHECK(Near(Centre(r) - cr, -0.01f * w), "second crop: -shift/2 of its width");
    CHECK(Near(((Centre(l) - cl) - (Centre(r) - cr)) / w, 0.02f), "adds the shift, in tile widths");

    // A crop that fills its view has no room: both zoom in by the same amount, inside.
    UvRect fl = viewL, fr = viewR;
    CHECK(ApplyShift(fl, fr, viewL, viewR, 0.04f), "zooms to make room");
    CHECK(Inside(fl, viewL) && Inside(fr, viewR), "both crops inside their view");
    CHECK(Near(fl.W(), fr.W()) && fl.W() < viewL.W(), "the same zoom for both");
    CHECK(Near(fl.W() / fl.H(), viewL.W() / viewL.H(), 1e-3f), "aspect kept");
    CHECK(Near(((Centre(fl) - 0.25f) - (Centre(fr) - 0.75f)) / fl.W(), 0.04f), "still the asked shift");

    UvRect bl = viewL, br = viewR;
    CHECK(!ApplyShift(bl, br, viewL, viewR, 0.9f), "an absurd shift is refused");
    CHECK(Near(bl.u0, viewL.u0) && Near(br.u1, viewR.u1), "...and leaves the crops alone");
}

void TestPairCrops() {
    std::printf("[a tile's crops over its two slots]\n");
    const DepthPolicy p;
    UvRect l, r;
    const float s = PairCrops(nullptr, p, l, r);
    CHECK(Near(s, p.unmeasured), "unmeasured: biased back");
    const UvRect whole;
    CHECK(Inside(l, whole) && Inside(r, whole), "inside the slots");
    CHECK(Centre(l) > 0.5f && Centre(r) < 0.5f, "first crop right, second crop left (in uv)");
    CHECK(Near((Centre(l) - Centre(r)) / l.W(), s), "adds the shift");

    // A measured subject in front, the square a third of the view: three times its share.
    TileDepth e;
    e.ok = true;
    e.subject = e.nearest = 0.005f;
    e.cropFrac = 1.0f / 3.0f;
    CHECK(Near(PairCrops(&e, p, l, r), 0.015f + p.subjectBehind), "measured: subject just behind");

    const UvRect m = InSlot(UvRect{0.0f, 0.0f, 0.5f, 1.0f}, 0.25f, 0.5f, 0.5f, 0.75f);
    CHECK(Near(m.u0, 0.25f) && Near(m.u1, 0.375f) && Near(m.v0, 0.5f) && Near(m.v1, 0.75f), "mapped into its slot");
}

void TestFade() {
    std::printf("[the flat border: background at every edge, the picture inside]\n");
    float f[2];
    TileFade(3.0f, 300.0f, 150.0f, f);
    CHECK(Near(f[0], 0.01f) && Near(f[1], 0.02f), "the fade as a fraction of the tile");
    TileFade(-1.0f, 300.0f, 150.0f, f);
    CHECK(Near(f[0], 0.0f) && Near(f[1], 0.0f), "a negative fade: none");
    TileFade(400.0f, 300.0f, 0.0f, f);
    CHECK(Near(f[0], 0.5f) && Near(f[1], 0.0f), "never past the middle; no size, no fade");

    TileFade(3.0f, 300.0f, 300.0f, f);
    CHECK(Near(FadeWeight(0.0f, 0.5f, f), 0.0f) && Near(FadeWeight(1.0f, 0.5f, f), 0.0f), "left, right edges flat");
    CHECK(Near(FadeWeight(0.5f, 0.0f, f), 0.0f) && Near(FadeWeight(0.5f, 1.0f, f), 0.0f), "top, bottom edges flat");
    CHECK(Near(FadeWeight(0.5f, 0.5f, f), 1.0f), "the middle is the picture");
    CHECK(Near(FadeWeight(0.02f, 0.5f, f), 1.0f), "past the fade: the picture");
    CHECK(Near(FadeWeight(0.005f, 0.5f, f), 0.5f), "half way through the fade: half");
    CHECK(Near(FadeWeight(0.005f, 0.005f, f), 0.25f), "a corner: both axes");
    CHECK(Near(FadeWeight(0.0025f, 0.5f, f), 0.15625f), "a quarter in: smoothstep, not linear");
    CHECK(FadeWeight(0.002f, 0.5f, f) < FadeWeight(0.004f, 0.5f, f), "rises into the tile");
    const float none[2] = {0.0f, 0.0f};
    CHECK(Near(FadeWeight(0.001f, 0.999f, none), 1.0f), "no fade: the picture to the edge");
}

void TestViewMath() {
    std::printf("[the tile in every view, the clip as a scissor, which view shows which]\n");
    UvRect q;
    CHECK(ViewQuad(100.0f, 50.0f, 300.0f, 250.0f, 1000.0f, 500.0f, q), "quad");
    CHECK(Near(q.u0, 0.1f) && Near(q.v0, 0.1f) && Near(q.u1, 0.3f) && Near(q.v1, 0.5f), "normalised over the UI");
    CHECK(!ViewQuad(10.0f, 0.0f, 10.0f, 5.0f, 100.0f, 100.0f, q), "an empty rect has no quad");
    CHECK(!ViewQuad(0.0f, 0.0f, 5.0f, 5.0f, 0.0f, 100.0f, q), "no UI, no quad");

    // A 1600 x 1000 UI over 800 x 1000 render tiles (half-width views), view 1 at tile (1, 0).
    const float clip[4] = {200.0f, 100.0f, 1600.0f, 1000.0f};
    int32_t x = 0, y = 0;
    uint32_t w = 0, h = 0;
    CHECK(ViewScissor(clip, 1600.0f, 1000.0f, 1, 0, 800, 1000, x, y, w, h), "scissor");
    CHECK(x == 900 && y == 100 && w == 700 && h == 900, "view 1's scissor");
    const float off[4] = {1700.0f, 0.0f, 1800.0f, 10.0f};
    CHECK(!ViewScissor(off, 1600.0f, 1000.0f, 0, 0, 800, 1000, x, y, w, h), "off the UI: nothing");

    CHECK(!ShowsSecond(0, 2) && ShowsSecond(1, 2), "2x1: view 0 first, view 1 second");
    CHECK(!ShowsSecond(2, 2) && ShowsSecond(3, 2), "2x2 quad: by column");
    CHECK(!ShowsSecond(0, 1) && ShowsSecond(1, 1), "one column: by view");
    CHECK(!ShowsSecond(3, 3) && ShowsSecond(2, 3), "three columns: only the first column shows the first");
}

void TestBrowserMode() {
    std::printf("[the browser's mode: the 3D grid decides; no 3D mode, flat]\n");
    CHECK(BrowserMode(true, 0, 1) == 1, "3D grid: the 3D mode");
    CHECK(BrowserMode(false, 0, 1) == 0, "otherwise flat");
    CHECK(BrowserMode(true, 0, -1) == 0, "no 3D mode: flat");
}

void TestModeBorrow() {
    std::printf("[the borrow: asked once, handed back only over its own mode]\n");
    const int32_t flat = 0, mode3D = 1;
    {
        // The app was in 3D. The browser opens (flat), the user turns the 3D grid on, then picks.
        ModeBorrow b;
        CHECK(b.Borrow(flat, mode3D) == flat, "open: request flat");
        CHECK(b.Borrow(flat, mode3D) == -1, "asked once, not every frame");
        CHECK(b.Borrow(flat, flat) == -1, "flat landed");
        CHECK(b.Borrow(mode3D, flat) == mode3D, "3D grid: request 3D");
        CHECK(b.Borrow(mode3D, flat) == -1, "...once, even while the switch is in flight");
        CHECK(b.Before() == mode3D, "still hands back what the app had");
        CHECK(b.Return(mode3D) == -1, "the app had 3D and 3D is in force: nothing to do");
        CHECK(!b.Borrowing(), "returned");
    }
    {
        // The app was flat: picking from the 3D grid hands flat back.
        ModeBorrow b;
        CHECK(b.Borrow(flat, flat) == -1, "already flat: nothing to request");
        CHECK(b.Borrowing() && b.Borrowed() == flat, "but it is a borrow");
        CHECK(b.Borrow(mode3D, flat) == mode3D, "the 3D grid from a flat start");
        CHECK(b.Return(mode3D) == flat, "back to flat for the app");
    }
    {
        // The 3D grid turned off again: flat, and the app's 3D is handed back on close.
        ModeBorrow b;
        b.Borrow(flat, mode3D);
        b.Borrow(mode3D, flat);
        CHECK(b.Borrow(flat, mode3D) == flat, "3D grid off: flat again");
        CHECK(b.Return(flat) == mode3D, "the app's 3D back");
    }
    {
        // Two requests in one frame: only the last is issued.
        ModeBorrow b;
        CHECK(b.Borrow(flat, mode3D) == flat, "flat first");
        CHECK(b.Borrow(mode3D, mode3D) == mode3D, "3D still in force: asked for over the pending flat");
        CHECK(b.Borrow(mode3D, mode3D) == -1, "...once");
        CHECK(b.Return(mode3D) == -1, "and nothing to hand back");
    }
    {
        // Off while the switch to 3D is in flight, and the runtime lands on 3D anyway.
        ModeBorrow b;
        b.Borrow(flat, flat);
        CHECK(b.Borrow(mode3D, flat) == mode3D, "3D asked");
        CHECK(b.Borrow(flat, flat) == flat, "off before it landed: flat over it");
        CHECK(b.Borrow(flat, mode3D) == flat, "landed on 3D anyway: flat again");
        CHECK(b.Borrow(flat, mode3D) == -1, "...once");
    }
    {
        // The user changed the mode meanwhile: the borrow is not handed back over it.
        ModeBorrow b;
        b.Borrow(flat, mode3D);
        CHECK(b.Return(2) == -1, "another mode in force: leave it");
    }
    {
        ModeBorrow b;
        CHECK(b.Borrow(-1, 0) == -1 && !b.Borrowing(), "no mode: no borrow");
        CHECK(b.Borrow(flat, -1) == -1 && !b.Borrowing(), "no active mode yet: no borrow");
    }
}

}  // namespace

int main() {
    TestOtherView();
    TestTileShift();
    TestAuthored();
    TestApplyShift();
    TestPairCrops();
    TestFade();
    TestViewMath();
    TestBrowserMode();
    TestModeBorrow();
    if (g_failures) {
        std::fprintf(stderr, "browser_grid_3d_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("browser_grid_3d_test: all passed\n");
    return 0;
}
