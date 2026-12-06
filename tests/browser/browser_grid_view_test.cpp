// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// Contract test for the content browser's drawing seam (browser/grid_view.h) and its
// thumbnail feeder (browser/thumbnail_feeder.h): which tiles are on screen and where, in
// host pixels, as the grid scrolls; hit testing over tiles, gutters and the outside of the
// viewport; a tap opens, a drag scrolls, a wheel scrolls and clamps; and the feeder asks a
// provider for exactly what the visible tiles lack, uploads into the slots the cache picks,
// keeps a thumbnail the host could not take this frame, and never asks twice for one that
// cannot be made. Pure logic, runs everywhere.

#include "dxr_browser/grid_view.h"
#include "dxr_browser/thumbnail_feeder.h"

#include <cmath>
#include <cstdio>
#include <deque>
#include <vector>

using dxr::browser::ContentProvider;
using dxr::browser::GridView;
using dxr::browser::Item;
using dxr::browser::Thumbnail;
using dxr::browser::ThumbnailFeeder;
using dxr::browser::ThumbnailRequest;
using dxr::browser::VisibleTile;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                            \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "  FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__); \
            ++g_failures;                                                           \
        }                                                                           \
    } while (0)

bool Near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// A 3-column grid of 100 px square tiles with 10 px gutters (row pitch 110), 20 tiles (7
// rows; GridLayout counts a gutter under the last, so 770 px), in a viewport at (50, 100), 400 x 300, padded 5 px left, 8 px top and
// 12 px bottom.
GridView Make() {
    GridView v;
    v.SetViewport(50.0f, 100.0f, 400.0f, 300.0f);
    v.SetPadding(5.0f, 8.0f, 12.0f);
    v.SetSlop(10.0f);
    v.Build({20}, false, 3, 100.0f, 10.0f, 0.0f);
    return v;
}

void TestTileWidth() {
    CHECK(Near(GridView::TileWidth(320.0f, 3, 10.0f), 100.0f), "three 100 px tiles and two gutters in 320");
    CHECK(Near(GridView::TileWidth(325.0f, 3, 10.0f), 101.0f), "floored to a whole pixel");
    CHECK(Near(GridView::TileWidth(1000.0f, 2, 10.0f, 280.0f), 280.0f), "capped");
    CHECK(Near(GridView::TileWidth(5.0f, 3, 10.0f), 0.0f), "never negative");
    CHECK(Near(GridView::TileWidth(100.0f, 0, 10.0f), 100.0f), "at least one column");
}

void TestVisible() {
    GridView v = Make();
    CHECK(Near(v.Limit(), 8.0f + 770.0f + 12.0f - 300.0f), "the limit: padded content minus the viewport");
    std::vector<VisibleTile> tiles;
    v.Visible(tiles);
    // Rows start at content y 0, 110, 220: the viewport (300 px, 8 px padding) reaches the
    // third row (8 + 220 = 228 < 300) but not the fourth (338).
    CHECK(tiles.size() == 9, "three rows of three at the top");
    if (!tiles.empty()) {
        CHECK(tiles[0].position == 0 && Near(tiles[0].x, 55.0f) && Near(tiles[0].y, 108.0f), "tile 0 at the padded origin");
        CHECK(Near(tiles[0].w, 100.0f) && Near(tiles[0].h, 100.0f), "square by default");
        CHECK(Near(tiles[4].x, 55.0f + 110.0f) && Near(tiles[4].y, 108.0f + 110.0f), "tile 4: second row, middle");
    }
    v.SetOffset(115.0f);
    v.Visible(tiles);
    CHECK(!tiles.empty() && tiles[0].position == 0, "a row half scrolled out is still drawn (the host clips)");
    v.SetOffset(130.0f);
    v.Visible(tiles);
    CHECK(!tiles.empty() && tiles[0].position == 3 && Near(tiles[0].y, 100.0f + 8.0f + 110.0f - 130.0f),
          "scrolled past the first row: it is gone, the second moves up");
    CHECK(tiles.back().position <= 14, "and no row below the viewport");

    v.SetOffset(1e6f);
    CHECK(Near(v.Offset(), v.Limit()), "the offset is clamped to the limit");
    v.Visible(tiles);
    CHECK(!tiles.empty() && tiles.back().position == 19, "at the bottom the last tile shows");

    GridView captions;
    captions.SetViewport(0.0f, 0.0f, 400.0f, 1000.0f);
    captions.Build({4}, false, 2, 100.0f, 10.0f, 0.0f, 140.0f);
    captions.Visible(tiles);
    CHECK(tiles.size() == 4 && Near(tiles[2].y, 150.0f) && Near(tiles[2].h, 140.0f), "a captioned tile is taller");
    CHECK(Near(captions.Limit(), 0.0f), "content that fits does not scroll");

    GridView empty;
    empty.SetViewport(0.0f, 0.0f, 100.0f, 100.0f);
    empty.SetPadding(0.0f, 500.0f, 500.0f);
    empty.Build({}, false, 3, 10.0f, 1.0f, 0.0f);
    empty.Visible(tiles);
    CHECK(tiles.empty() && Near(empty.Limit(), 0.0f), "no tiles: nothing to draw, no scroll from padding alone");
}

void TestCentered() {
    GridView v;
    v.SetViewport(0.0f, 0.0f, 1000.0f, 500.0f);
    v.SetPadding(16.0f, 0.0f, 0.0f);
    v.SetCentered(true);
    v.Build({2}, false, 4, 100.0f, 10.0f, 0.0f);  // two tiles, a 210 px row
    float x = 0, y = 0, w = 0, h = 0;
    CHECK(v.TileRect(0, x, y, w, h) && Near(x, 395.0f), "a short grid is centred: (1000 - 210) / 2");
    size_t p = 99;
    CHECK(v.TileAt(400.0f, 50.0f, p) && p == 0 && !v.TileAt(50.0f, 50.0f, p), "and hit-tested where drawn");
    v.Build({6}, false, 4, 100.0f, 10.0f, 0.0f);  // a full row of 430 px and a short one
    CHECK(v.TileRect(0, x, y, w, h) && Near(x, 285.0f), "the widest row is centred");
    CHECK(v.TileRect(4, x, y, w, h) && Near(x, 285.0f), "a short last row stays aligned under it");
    v.Build({40}, false, 10, 100.0f, 10.0f, 0.0f);  // 1090 px: wider than the viewport
    CHECK(v.TileRect(0, x, y, w, h) && Near(x, 16.0f), "too wide to centre: the left padding");
    v.SetCentered(false);
    v.Build({2}, false, 4, 100.0f, 10.0f, 0.0f);
    CHECK(v.TileRect(0, x, y, w, h) && Near(x, 16.0f), "off: the left padding");
}

void TestSections() {
    GridView v;
    v.SetViewport(0.0f, 0.0f, 400.0f, 1000.0f);
    v.Build({2, 3}, true, 2, 100.0f, 10.0f, 30.0f);
    float ox = 0.0f, oy = 0.0f;
    v.Origin(ox, oy);
    const dxr::browser::GridLayout& l = v.Layout();
    CHECK(l.Headers() == 2 && Near(oy + l.HeaderY(1), 30.0f + 110.0f), "a section header in host px");
    float x = 0, y = 0, w = 0, h = 0;
    CHECK(v.TileRect(2, x, y, w, h) && Near(y, 30.0f + 110.0f + 30.0f), "the next section's first tile under its header");
    size_t p = 99;
    CHECK(!v.TileAt(10.0f, 150.0f, p), "a press on a header is no tile");
    v.ScrollTo(2);
    CHECK(Near(v.Offset(), 0.0f), "content that fits cannot scroll to a section");
}

void TestHitTest() {
    GridView v = Make();
    size_t p = 99;
    CHECK(v.TileAt(56.0f, 109.0f, p) && p == 0, "the top-left pixel of tile 0");
    CHECK(v.TileAt(55.0f + 220.0f + 50.0f, 108.0f + 110.0f + 50.0f, p) && p == 5, "the middle of tile 5");
    CHECK(!v.TileAt(55.0f + 105.0f, 150.0f, p), "a column gutter");
    CHECK(!v.TileAt(100.0f, 108.0f + 105.0f, p), "a row gutter");
    CHECK(!v.TileAt(52.0f, 150.0f, p), "the left padding");
    CHECK(!v.TileAt(100.0f, 99.0f, p), "above the viewport");
    CHECK(!v.TileAt(500.0f, 150.0f, p), "right of the viewport");
    CHECK(!v.TileAt(55.0f + 330.0f + 10.0f, 150.0f, p), "a fourth column that does not exist");
    v.SetOffset(110.0f);
    CHECK(v.TileAt(56.0f, 109.0f, p) && p == 3, "scrolled one row: the press lands on tile 3");
    CHECK(!v.TileAt(56.0f, 50.0f, p), "a tile scrolled out above the viewport is not hit");

    GridView last;
    last.SetViewport(0.0f, 0.0f, 400.0f, 400.0f);
    last.Build({4}, false, 3, 100.0f, 10.0f, 0.0f);
    CHECK(!last.TileAt(150.0f, 150.0f, p), "an empty cell after the last tile");
    CHECK(last.TileAt(50.0f, 150.0f, p) && p == 3, "the last tile");
}

void TestPointer() {
    GridView v = Make();
    size_t tapped = 99;
    CHECK(!v.Press(10.0f, 10.0f, 0.0), "a press outside the viewport is not the grid's");
    CHECK(!v.Release(0.1, tapped), "and its release is nothing");

    CHECK(v.Press(56.0f + 110.0f, 120.0f, 1.0), "a press on tile 1");
    std::vector<VisibleTile> tiles;
    v.Visible(tiles);
    CHECK(tiles.size() > 1 && tiles[1].pressed && !tiles[0].pressed, "only the pressed tile is highlighted");
    v.Move(58.0f + 110.0f, 123.0f, 1.05);
    CHECK(v.Release(1.1, tapped) && tapped == 1, "within the slop: a tap on tile 1");
    CHECK(Near(v.Offset(), 0.0f), "a tap does not scroll");

    v.Press(100.0f, 300.0f, 2.0);
    for (int i = 1; i <= 10; ++i) v.Move(100.0f, 300.0f - 10.0f * (float)i, 2.0 + 0.01 * i);
    v.Visible(tiles);
    bool any = false;
    for (const VisibleTile& t : tiles) any = any || t.pressed;
    CHECK(!any, "a drag highlights nothing");
    size_t under = 99;
    CHECK(!v.PressedTile(under), "and leaves no pressed tile");
    CHECK(!v.Release(2.11, tapped), "a drag is no tap");
    CHECK(v.Offset() > 80.0f, "the drag scrolled the grid");
    v.Update(10.0);
    CHECK(v.Offset() > 100.0f && v.Offset() <= v.Limit(), "and its fling carried on, within the limit");

    // The long-press rule: a held tile is a tap unless the host calls TakeLongPress().
    v.SetOffset(0.0f);
    v.Press(56.0f, 120.0f, 15.0);
    CHECK(v.Release(17.0, tapped) && tapped == 0, "held 2 s with no TakeLongPress: still a tap");

    v.Press(56.0f, 120.0f, 20.0);
    size_t held = 99;
    CHECK(!v.TakeLongPress(20.2, held), "not yet a long press");
    CHECK(v.TakeLongPress(20.6, held) && held == 0, "held still on tile 0: a long press");
    CHECK(!v.Release(20.7, tapped), "the release after a long press is no tap");

    v.SetOffset(0.0f);
    v.Press(100.0f, 300.0f, 30.0);
    for (int i = 1; i <= 10; ++i) v.Move(100.0f, 300.0f - 10.0f * (float)i, 30.0 + 0.01 * i);
    const float before = v.Offset();
    v.Cancel();
    CHECK(!v.Release(30.2, tapped), "a cancelled press ends with no tap");
    v.Update(40.0);
    CHECK(Near(v.Offset(), before), "and no fling");

    v.SetOffset(0.0f);
    CHECK(v.Press(56.0f, 120.0f, 50.0), "a press on tile 0");
    v.SetOffset(200.0f);
    v.Reset();
    CHECK(Near(v.Offset(), 0.0f), "Reset: back to the top");
    CHECK(!v.Release(50.1, tapped), "and the press in progress is gone");

    v.SetOffset(0.0f);
    v.Wheel(50.0f);
    CHECK(Near(v.Offset(), 50.0f), "the wheel scrolls");
    v.Wheel(-500.0f);
    CHECK(Near(v.Offset(), 0.0f), "and clamps at the top");
}

// A provider over ids 1..N whose thumbnails are 4 x 4 (id 13 has none), made in request
// order, one per TakeThumbnail().
class FakeProvider : public ContentProvider {
public:
    int wantCalls = 0;
    std::vector<ThumbnailRequest> last;
    std::deque<ThumbnailRequest> queue;

    void Refresh() override {}
    bool TakeItems(std::vector<Item>&) override { return false; }
    void WantThumbnails(const std::vector<ThumbnailRequest>& wanted) override {
        ++wantCalls;
        last = wanted;
        queue.assign(wanted.begin(), wanted.end());
    }
    bool TakeThumbnail(Thumbnail& out) override {
        if (queue.empty()) return false;
        out = Thumbnail();
        out.id = queue.front().id;
        queue.pop_front();
        if (out.id != 13) {
            out.width = out.height = 4;
            out.rgba.assign(64, (uint8_t)out.id);
        }
        return true;
    }
    void Open(int64_t) override {}
};

void TestFeeder() {
    FakeProvider provider;
    ThumbnailFeeder feeder;
    feeder.Reset(3);
    std::vector<std::pair<int, int64_t>> uploads;
    int budget = 100;
    const ThumbnailFeeder::Upload upload = [&](int slot, const Thumbnail& t) {
        if (budget <= 0) return false;
        --budget;
        uploads.emplace_back(slot, t.id);
        return t.rgba.size() == 64 && t.rgba[0] == (uint8_t)t.id;
    };

    feeder.NextFrame();
    feeder.Pump(provider, {1, 2}, 256, 1, upload);
    CHECK(provider.wantCalls == 1 && provider.last.size() == 2 && provider.last[0].id == 1, "asks for the window");
    CHECK(provider.last[0].maxEdge == 256 && provider.last[0].flags == 0, "at the edge given, with no flags");
    CHECK(uploads.size() == 1 && uploads[0].second == 1, "takes at most maxTake a frame");
    int slot = -1;
    CHECK(feeder.Use(1, slot) && slot == uploads[0].first, "the uploaded thumbnail is in its slot");
    CHECK(!feeder.Use(2, slot), "the other is not there yet");

    feeder.NextFrame();
    feeder.Pump(provider, {1, 2}, 256, 1, upload);
    CHECK(provider.wantCalls == 2 && provider.last.size() == 1 && provider.last[0].id == 2,
          "once 1 is in, the list shrinks to what is missing");
    CHECK(uploads.size() == 2 && uploads[1].second == 2, "then 2 arrives");
    feeder.NextFrame();
    feeder.Pump(provider, {1, 2}, 256, 4, upload);
    CHECK(provider.wantCalls == 3 && provider.last.empty(), "nothing missing: an empty list, once");
    feeder.NextFrame();
    feeder.Pump(provider, {1, 2}, 256, 4, upload);
    CHECK(provider.wantCalls == 3, "an unchanged list is not sent again");

    // A thumbnail that cannot be made is not asked for again.
    feeder.NextFrame();
    feeder.Pump(provider, {13}, 256, 4, upload);
    CHECK(feeder.Missing(13) && uploads.size() == 2, "no thumbnail: Missing, nothing uploaded");
    feeder.NextFrame();
    feeder.Pump(provider, {13}, 256, 4, upload);
    CHECK(provider.last.empty(), "a missing id is not asked again");

    // The host's budget runs out: the thumbnail is kept and offered again.
    budget = 0;
    feeder.NextFrame();
    feeder.Pump(provider, {5}, 256, 4, upload);
    CHECK(!feeder.Use(5, slot) && uploads.size() == 2, "refused by the host: not placed");
    budget = 100;
    const int callsBefore = provider.wantCalls;
    feeder.NextFrame();
    feeder.Pump(provider, {5}, 256, 4, upload);
    CHECK(feeder.Use(5, slot) && uploads.size() == 3 && uploads[2].second == 5, "placed the next frame");
    CHECK(provider.wantCalls == callsBefore + 1 && provider.last.empty(), "without asking the provider again");

    // Scrolled away before it was placed: dropped.
    budget = 0;
    feeder.NextFrame();
    feeder.Pump(provider, {6}, 256, 4, upload);
    budget = 100;
    feeder.NextFrame();
    feeder.Pump(provider, {7}, 256, 0, upload);
    feeder.NextFrame();
    feeder.Pump(provider, {6}, 256, 4, upload);
    CHECK(provider.last.size() == 1 && provider.last[0].id == 6, "a dropped thumbnail is asked for again");

    // Every slot drawn this frame: the newcomer waits.
    feeder.Reset(2);
    uploads.clear();
    feeder.NextFrame();
    feeder.Pump(provider, {1, 2, 3}, 256, 4, upload);
    CHECK(uploads.size() == 2 && !feeder.Use(3, slot), "two slots, both drawn this frame: 3 waits");
    feeder.NextFrame();
    feeder.Pump(provider, {3}, 256, 4, upload);
    CHECK(feeder.Use(3, slot) && uploads.size() == 3, "next frame it takes the slot drawn least recently");
    CHECK(feeder.Cache().Contains(3) && feeder.Cache().Contains(1) != feeder.Cache().Contains(2), "one of 1, 2 lost its slot");

    feeder.Forget(3);
    CHECK(!feeder.Cache().Contains(3), "Forget empties its slot");

    // The tiles overload: ids looked up by grid position; a position with no item is skipped.
    feeder.Reset(4);
    uploads.clear();
    std::vector<VisibleTile> tiles(3);
    tiles[0].position = 0, tiles[1].position = 1, tiles[2].position = 7;
    const std::vector<int64_t> shown = {21, 22};
    feeder.NextFrame();
    feeder.Pump(provider, tiles,
                [&](size_t position, int64_t& id) {
                    if (position >= shown.size()) {
                        id = 999;  // a lookup that fails may leave anything in id
                        return false;
                    }
                    id = shown[position];
                    return true;
                },
                128, 4, upload);
    CHECK(provider.last.size() == 2 && provider.last[0].id == 21 && provider.last[1].id == 22 &&
              provider.last[0].maxEdge == 128,
          "tiles overload: asks for the looked-up ids, skips a position with no item");
    CHECK(uploads.size() == 2 && feeder.Use(22, slot), "and uploads them");
}

}  // namespace

int main() {
    TestTileWidth();
    TestVisible();
    TestCentered();
    TestSections();
    TestHitTest();
    TestPointer();
    TestFeeder();
    if (g_failures) {
        std::fprintf(stderr, "browser_grid_view_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("browser_grid_view_test: all passed\n");
    return 0;
}
