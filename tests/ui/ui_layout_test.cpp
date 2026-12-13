// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
//
// displayxr::ui_layout: the viewer kit's layout rules, headless.
#include "dxr_ui/auto_hide.h"
#include "dxr_ui/chip.h"
#include "dxr_ui/layout.h"
#include "dxr_ui/mode_switch_control.h"
#include "dxr_ui/size_class.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace dxr::ui;

static int g_fail = 0;
static int g_checks = 0;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        ++g_checks;                                            \
        if (!(cond)) {                                         \
            ++g_fail;                                          \
            std::printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                          \
            std::printf("\n");                                 \
        }                                                      \
    } while (0)

// The Model Viewer's control list, as an app would pass it.
static ChromeSpec ViewerSpec(float wDp, float hDp, float dp, bool touch, Insets insetsDp = {}) {
    ChromeSpec s;
    s.width = wDp * dp;
    s.height = hDp * dp;
    s.pxPerDp = dp;
    s.safe = Insets{insetsDp.left * dp, insetsDp.top * dp, insetsDp.right * dp, insetsDp.bottom * dp};
    s.touch = touch;
    s.title = "Damaged Helmet with a very long file name.glb";
    Control open;
    open.id = "open", open.icon = Glyph::Open, open.label = "Open", open.keyHint = "Ctrl+O", open.priority = 1;
    Control help;
    help.id = "help", help.icon = Glyph::Help, help.label = "Help", help.keyHint = "F1", help.priority = 2,
    help.iconOnly = true;
    s.top = {open, help};
    Control pause;
    pause.id = "play", pause.icon = Glyph::Pause, pause.label = "Pause", pause.keyHint = "K", pause.priority = 2,
    pause.separatorBefore = true;
    Control clip;
    clip.id = "clip", clip.kind = ControlKind::Menu, clip.icon = Glyph::Video, clip.label = "Animation";
    clip.value = "Survey", clip.detail = "1 of 3", clip.priority = 3, clip.options = {"Survey", "Walk", "Run"};
    Control rot;
    rot.id = "autorotate", rot.kind = ControlKind::Toggle, rot.icon = Glyph::AutoRotate, rot.label = "Auto-rotate";
    rot.keyHint = "M", rot.priority = 2, rot.on = true, rot.separatorBefore = true;
    Control reset;
    reset.id = "reset", reset.icon = Glyph::Reset, reset.label = "Reset", reset.keyHint = "Space", reset.priority = 4;
    Control light;
    light.id = "lighting", light.icon = Glyph::Lighting, light.label = "Lighting", light.keyHint = "L",
    light.priority = 7;
    s.dock = {ModeSwitchControl(true, true, false, nullptr), pause, clip, rot, reset, light};
    return s;
}

static std::string Svg(const ChromeSpec& s, const ChromeLayout& L) {
    char buf[512];
    std::string o;
    std::snprintf(buf, sizeof(buf),
                  "<svg xmlns='http://www.w3.org/2000/svg' width='%.0f' height='%.0f' font-family='sans-serif'>"
                  "<rect width='100%%' height='100%%' fill='#2A2E35'/>",
                  s.width, s.height);
    o += buf;
    auto rect = [&](const Rect& r, const char* fill, const char* stroke, float rad) {
        std::snprintf(buf, sizeof(buf),
                      "<rect x='%.1f' y='%.1f' width='%.1f' height='%.1f' rx='%.1f' fill='%s' stroke='%s'/>", r.x,
                      r.y, r.w, r.h, rad, fill, stroke);
        o += buf;
    };
    auto text = [&](float x, float y, float px, const std::string& t, const char* fill) {
        std::snprintf(buf, sizeof(buf), "<text x='%.1f' y='%.1f' font-size='%.1f' fill='%s'>", x, y, px, fill);
        o += buf;
        for (char c : t) o += c == '<' ? std::string("&lt;") : c == '&' ? std::string("&amp;") : std::string(1, c);
        o += "</text>";
    };
    rect(L.safeArea, "none", "#555", 0);
    const float dp = L.dp;
    if (L.hasTopBar) rect(L.topBar, "rgba(13,15,20,0.78)", "rgba(255,255,255,0.1)", 14 * dp);
    if (L.hasDock && !L.merged) rect(L.dock, "rgba(13,15,20,0.78)", "rgba(255,255,255,0.1)", 18 * dp);
    if (L.hasBack) {
        rect(L.back, "none", "#46a", 10 * dp);
        text(L.back.x + 6 * dp, L.back.y + L.back.h * 0.62f, 15 * dp, L.backLabel ? "< Library" : "<", "#EBEFF5");
    }
    if (!L.title.Empty()) text(L.title.x, L.title.y + L.title.h * 0.7f, 16 * dp, s.title.substr(0, (size_t)(L.title.w / (9.3f * dp))), "#EBEFF5");
    auto items = [&](const std::vector<PlacedControl>& v, const std::vector<Control>& cs) {
        for (const PlacedControl& p : v) {
            const Control& c = cs[p.index];
            rect(p.rect, c.kind == ControlKind::ModeSwitch ? "#33A6FF" : c.on ? "rgba(51,166,255,0.3)" : "rgba(255,255,255,0.08)",
                 "#89a", 10 * dp);
            const std::string t = c.kind == ControlKind::ModeSwitch ? "2D|3D"
                                  : c.kind == ControlKind::Menu && p.label ? c.value + " v"
                                  : p.label ? c.label : c.id.substr(0, 3);
            text(p.rect.x + 6 * dp, p.rect.y + p.rect.h * 0.62f, 13 * dp, t, "#EBEFF5");
        }
    };
    items(L.top, s.top);
    items(L.dockItems, s.dock);
    for (const Rect& r : L.separators) rect(r, "#888", "none", 0);
    if (L.hasMore) {
        rect(L.more, "none", "#fa4", 10 * dp);
        text(L.more.x + 8 * dp, L.more.y + L.more.h * 0.62f, 15 * dp, "...", "#fa4");
    }
    if (L.hasDockMore) {
        rect(L.dockMore, "none", "#fa4", 10 * dp);
        text(L.dockMore.x + 8 * dp, L.dockMore.y + L.dockMore.h * 0.62f, 15 * dp, "...", "#fa4");
    }
    std::snprintf(buf, sizeof(buf), "%s%s  %.0fx%.0f dp @%.2f  folded dock %zu top %zu",
                  SizeClassName(L.cls.width), L.cls.shortHeight ? " short" : "", s.width / dp, s.height / dp, dp,
                  L.foldedDock.size(), L.foldedTop.size());
    text(10, s.height * 0.5f, 14 * dp, buf, "#9aa");
    o += "</svg>\n";
    return o;
}

static void CheckLayout(const char* name, const ChromeSpec& s, const ChromeLayout& L) {
    const Theme& t = DefaultTheme();
    const float dp = s.pxPerDp;
    const Rect window{0, 0, s.width, s.height};
    // Every rect, labelled, for overlap and containment checks.
    struct Named {
        std::string name;
        Rect r;
    };
    std::vector<Named> all;
    if (L.hasBack) all.push_back({"back", L.back});
    if (!L.title.Empty()) all.push_back({"title", L.title});
    if (L.hasMore) all.push_back({"more", L.more});
    if (L.hasDockMore) all.push_back({"dockMore", L.dockMore});
    for (const PlacedControl& p : L.top) all.push_back({"top:" + s.top[p.index].id, p.rect});
    for (const PlacedControl& p : L.dockItems) all.push_back({"dock:" + s.dock[p.index].id, p.rect});

    for (size_t i = 0; i < all.size(); ++i) {
        CHECK(all[i].r.Inside(L.safeArea), "%s: %s outside the safe area", name, all[i].name.c_str());
        CHECK(all[i].r.Inside(window), "%s: %s outside the window", name, all[i].name.c_str());
        for (size_t j = i + 1; j < all.size(); ++j)
            CHECK(!all[i].r.Overlaps(all[j].r), "%s: %s overlaps %s", name, all[i].name.c_str(), all[j].name.c_str());
    }
    for (const Rect& sep : L.separators)
        for (const Named& n : all)
            CHECK(!sep.Overlaps(n.r), "%s: a divider overlaps %s", name, n.name.c_str());
    if (L.hasTopBar) CHECK(L.topBar.Inside(L.safeArea), "%s: top bar outside the safe area", name);
    if (L.hasDock && !L.merged) {
        CHECK(L.dock.Inside(L.safeArea), "%s: dock outside the safe area", name);
        if (L.hasTopBar) CHECK(!L.dock.Overlaps(L.topBar), "%s: dock overlaps the top bar", name);
        for (const PlacedControl& p : L.dockItems)
            CHECK(p.rect.Inside(L.dock), "%s: %s outside the dock", name, s.dock[p.index].id.c_str());
        if (L.hasDockMore) CHECK(L.dockMore.Inside(L.dock), "%s: dock More outside the dock", name);
    }
    if (L.hasTopBar) {
        for (const PlacedControl& p : L.top) CHECK(p.rect.Inside(L.topBar), "%s: top control outside the bar", name);
        if (L.hasBack) CHECK(L.back.Inside(L.topBar), "%s: back outside the bar", name);
        if (L.hasMore) CHECK(L.more.Inside(L.topBar), "%s: More outside the bar", name);
    }

    // Minimum sizes: never shrink below the target size.
    const float topBtn = ControlButtonDp(s.touch, false) * dp;
    const float dockBtn = ControlButtonDp(s.touch, true) * dp;
    for (const PlacedControl& p : L.top)
        CHECK(p.rect.h + 0.01f >= topBtn && p.rect.w + 0.01f >= topBtn, "%s: top control under %g dp", name,
              topBtn / dp);
    for (const PlacedControl& p : L.dockItems) {
        const float b = dockBtn;
        const bool sw = s.dock[p.index].kind == ControlKind::ModeSwitch;
        // On the rail the switch stands upright: each segment a full button.
        const float minW = b * (sw && !L.rail ? 1.5f : 1.0f), minH = sw && L.rail ? 2.0f * b : b;
        CHECK(p.rect.h + 0.01f >= minH && p.rect.w + 0.01f >= minW, "%s: %s under %g dp (%gx%g)", name,
              s.dock[p.index].id.c_str(), b / dp, p.rect.w / dp, p.rect.h / dp);
        if (L.rail) CHECK(!p.label, "%s: rail %s labelled", name, s.dock[p.index].id.c_str());
    }
    // The 44 dp floor holds everywhere, desktop included.
    for (const Named& n : all)
        if (n.name != "title") CHECK(n.r.h + 0.01f >= 40.0f * dp && n.r.w + 0.01f >= 40.0f * dp, "%s: %s tiny", name, n.name.c_str());
    for (const PlacedControl& p : L.dockItems) CHECK(p.rect.w + 0.01f >= 44.0f * dp, "%s: dock target under 44 dp", name);

    // Landscape docks on the rail, portrait at the bottom; the rail replaces the merged bar.
    const bool landscape = L.safeArea.w > L.safeArea.h;
    CHECK(L.rail == landscape, "%s: rail %d in %s", name, (int)L.rail, landscape ? "landscape" : "portrait");
    if (L.rail) {
        const float margin = (L.cls.width == SizeClass::Compact ? 8.0f : 16.0f) * dp;
        CHECK(std::fabs(L.dock.Right() - (L.safeArea.Right() - margin)) < 0.5f, "%s: rail not on the right edge", name);
        CHECK(L.dock.h > L.dock.w, "%s: rail not vertical", name);
        if (L.hasTopBar) CHECK(L.dock.y >= L.topBar.Bottom() - 0.01f, "%s: rail under the top bar", name);
        for (const PlacedControl& p : L.dockItems)
            CHECK(p.rect.Inside(L.dock), "%s: %s outside the rail", name, s.dock[p.index].id.c_str());
        // Centred unless the top bar pushes it down.
        const float c = L.dock.y + L.dock.h * 0.5f, sc = L.safeArea.y + L.safeArea.h * 0.5f;
        if (L.dock.y > L.topBar.Bottom() + 8.0f * dp + 0.5f) CHECK(std::fabs(c - sc) < 1.0f, "%s: rail off centre", name);
    }
    // The content area: inside the safe area, clear of every bar.
    {
        const Rect c = L.ContentArea();
        CHECK(c.Inside(L.safeArea), "%s: content area outside the safe area", name);
        if (L.hasTopBar) CHECK(!c.Overlaps(L.topBar), "%s: content area under the top bar", name);
        if (L.hasDock && !L.merged) CHECK(!c.Overlaps(L.dock), "%s: content area under the dock", name);
        CHECK(c.w > 0.5f * L.safeArea.w && c.h > 0.4f * L.safeArea.h, "%s: content area tiny (%gx%g)", name, c.w / dp, c.h / dp);
    }
    if (L.hasBack) CHECK(L.back.h + 0.01f >= (L.merged ? dockBtn : topBtn), "%s: back under size", name);
    if (L.hasMore) CHECK(L.more.w + 0.01f >= (L.merged ? dockBtn : topBtn), "%s: More under size", name);
    if (s.touch)
        for (const Named& n : all)
            if (n.name != "title") CHECK(n.r.h + 0.01f >= 48.0f * dp, "%s: touch target %s under 48 dp", name, n.name.c_str());

    // Every visible control is reachable: on a bar, or folded into More (which is shown).
    std::set<int> topSeen, dockSeen;
    for (const PlacedControl& p : L.top) topSeen.insert(p.index);
    for (int i : L.foldedTop) topSeen.insert(i);
    for (const PlacedControl& p : L.dockItems) dockSeen.insert(p.index);
    for (int i : L.foldedDock) dockSeen.insert(i);
    for (int i = 0; i < (int)s.top.size(); ++i)
        if (s.top[i].visible) CHECK(topSeen.count(i) == 1, "%s: top %s lost", name, s.top[i].id.c_str());
    for (int i = 0; i < (int)s.dock.size(); ++i)
        if (s.dock[i].visible) CHECK(dockSeen.count(i) == 1, "%s: dock %s lost", name, s.dock[i].id.c_str());
    if (!L.foldedTop.empty() || !L.foldedDock.empty()) CHECK(L.hasMore || L.hasDockMore, "%s: folded but no More", name);
    if (!L.foldedDock.empty() && !L.merged) CHECK(L.hasDockMore || L.hasMore, "%s: dock folded without More", name);

    // The 2D/3D switch never folds; neither does anything at priority 1.
    for (int i : L.foldedDock) CHECK(s.dock[i].priority > 1, "%s: priority-1 %s folded", name, s.dock[i].id.c_str());

    // Per class.
    if (L.rail) {
        CHECK(!L.merged, "%s: rail and merged", name);
        CHECK(L.dockItems.size() <= 6, "%s: rail has %zu controls", name, L.dockItems.size());
    } else if (L.cls.shortHeight) {
        CHECK(L.merged, "%s: short window not merged", name);
    } else {
        CHECK(!L.merged, "%s: tall window merged", name);
        if (L.cls.width == SizeClass::Compact) {
            CHECK(L.dockItems.size() <= 4, "%s: compact dock has %zu controls", name, L.dockItems.size());
            CHECK(L.dockFullWidth, "%s: compact dock not full width", name);
            CHECK(!L.backLabel, "%s: compact back labelled", name);
            CHECK(L.top.empty(), "%s: compact top bar has actions", name);
            for (const PlacedControl& p : L.dockItems)
                CHECK(!p.label || s.dock[p.index].kind == ControlKind::ModeSwitch, "%s: compact %s labelled", name,
                      s.dock[p.index].id.c_str());
        } else if (L.cls.width == SizeClass::Medium) {
            CHECK(L.dockItems.size() <= 6, "%s: medium dock has %zu controls", name, L.dockItems.size());
        } else {
            CHECK(L.backLabel, "%s: expanded back not labelled", name);
            CHECK(L.top.size() == s.top.size(), "%s: expanded top bar folded %zu", name, L.foldedTop.size());
        }
    }
    CHECK(L.title.Empty() || L.title.w + 0.5f >= t.minTitle * dp, "%s: title %.0f dp, under the minimum", name,
          L.title.w / dp);
    if (!L.merged && L.hasTopBar) CHECK(L.title.w + 0.5f >= t.minTitle * dp, "%s: title %.0f dp < min", name, L.title.w / dp);
}

int main() {
    const char* svgDir = std::getenv("DXR_UI_LAYOUT_SVG_DIR");
    // ---- Size classes ----
    CHECK(Classify(599, 800).width == SizeClass::Compact, "599");
    CHECK(Classify(600, 800).width == SizeClass::Medium, "600");
    CHECK(Classify(1023, 800).width == SizeClass::Medium, "1023");
    CHECK(Classify(1024, 800).width == SizeClass::Expanded, "1024");
    CHECK(Classify(1024, 479).shortHeight && !Classify(1024, 480).shortHeight, "short");

    // ---- The sweep: widths x heights x scale x touch x insets ----
    const float widths[] = {360, 600, 900, 1280, 1920};
    const float heights[] = {844, 720, 400, 360};
    const float scales[] = {1.0f, 2.0f, 2.75f};
    int layouts = 0;
    for (float w : widths)
        for (float h : heights)
            for (float dp : scales)
                for (int touch = 0; touch < 2; ++touch)
                    for (int ins = 0; ins < 2; ++ins) {
                        // Phone-like insets: status bar + nav bar in portrait, the cutout side in landscape.
                        Insets in = ins == 0 ? Insets{} : (h > w ? Insets{0, 40, 0, 24} : Insets{48, 0, 48, 20});
                        const ChromeSpec s = ViewerSpec(w, h, dp, touch != 0, in);
                        const ChromeLayout L = LayoutChrome(s);
                        char name[128];
                        std::snprintf(name, sizeof(name), "%gx%g@%g%s%s", w, h, dp, touch ? " touch" : "",
                                      ins ? " insets" : "");
                        CheckLayout(name, s, L);
                        ++layouts;
                        // ... and portrait twins, so the bottom dock keeps its coverage.
                        if (h > w || w == 360.0f) {
                        } else {
                            const ChromeSpec sp = ViewerSpec(h, w, dp, touch != 0, ins ? Insets{0, 40, 0, 24} : Insets{});
                            char pname[160];
                            std::snprintf(pname, sizeof(pname), "%s portrait", name);
                            CheckLayout(pname, sp, LayoutChrome(sp));
                            ++layouts;
                        }
                        if (svgDir && dp == 1.0f && ins == (touch ? 1 : 0)) {
                            char path[512];
                            std::snprintf(path, sizeof(path), "%s/ui_%04.0fx%04.0f%s.svg", svgDir, w, h,
                                          touch ? "_touch" : "");
                            std::ofstream(path) << Svg(s, L);
                        }
                    }

    // ---- The mockups' headline cases ----
    {
        // Expanded desktop 1280x764 with the dock at the bottom (DockPlacement::Bottom, or a
        // portrait 1280-wide window): every primary control labelled, nothing folded.
        ChromeSpec s = ViewerSpec(1280, 764, 1.0f, false);
        s.dockPlacement = DockPlacement::Bottom;
        const ChromeLayout L = LayoutChrome(s);
        CHECK(L.foldedDock.empty() && !L.hasDockMore, "1280: dock folded %zu", L.foldedDock.size());
        int labelled = 0;
        for (const PlacedControl& p : L.dockItems) labelled += p.label ? 1 : 0;
        CHECK(labelled == (int)L.dockItems.size(), "1280: %d of %zu labelled", labelled, L.dockItems.size());
        CHECK(L.backLabel && L.hasMore && L.top.size() == 2, "1280: top bar");
    }
    {
        // Compact desktop, portrait 560x600: mode, pause, auto-rotate, reset + More; the
        // clip picker and lighting folded.
        const ChromeSpec s = ViewerSpec(560, 600, 1.0f, false);
        const ChromeLayout L = LayoutChrome(s);
        std::vector<std::string> ids;
        for (const PlacedControl& p : L.dockItems) ids.push_back(s.dock[p.index].id);
        CHECK((ids == std::vector<std::string>{"mode", "play", "autorotate", "reset"}), "560: dock %zu", ids.size());
        CHECK(L.hasDockMore, "560: no dock More");
    }
    {
        // Phone landscape 844x390 touch, cutout insets: the top bar stays at the top and the
        // dock is the right rail (no merged bar); what does not fit the height folds into
        // the rail's own More.
        const ChromeSpec s = ViewerSpec(844, 390, 2.75f, true, Insets{48, 0, 48, 0});
        const ChromeLayout L = LayoutChrome(s);
        CHECK(!L.merged && L.rail && L.hasBack && L.hasMore, "844x390: top bar + rail");
        CHECK(L.topBar.y < L.dock.y, "844x390: top bar above the rail");
        CHECK(L.hasDockMore && !L.foldedDock.empty(), "844x390: the rail folds into More");
        CHECK(L.dockItems.size() >= 2, "844x390: %zu rail controls", L.dockItems.size());
        CHECK(s.dock[L.dockItems[0].index].kind == ControlKind::ModeSwitch, "844x390: the switch first");
    }
    {
        // Desktop landscape 1280x720: the rail holds every dock control, centred.
        const ChromeSpec s = ViewerSpec(1280, 720, 1.0f, false);
        const ChromeLayout L = LayoutChrome(s);
        CHECK(L.rail && L.foldedDock.empty() && L.dockItems.size() == 6, "1280x720 rail %zu", L.dockItems.size());
        const Rect c = L.ContentArea();
        CHECK(std::fabs(c.Right() - L.dock.x) < 0.01f && std::fabs(c.y - L.topBar.Bottom()) < 0.01f &&
                  std::fabs(c.Bottom() - 720.0f) < 0.01f,
              "1280x720 content area");
        // A sheet from the rail opens to its left.
        bool bottom = true;
        const Rect r = LayoutSheet(1280, 720, 1.0f, Insets{}, false, L.dock, 300, &bottom, DefaultTheme(), true);
        CHECK(!bottom && r.Right() <= L.dock.x - 0.01f, "rail sheet not left of the rail");
        // ... on touch too (never a bottom sheet).
        const Rect rt = LayoutSheet(822, 370, 1.0f, Insets{}, true, Rect{750, 150, 48, 48}, 300, &bottom, DefaultTheme(), true);
        CHECK(!bottom && rt.Right() <= 750.0f && rt.Inside(Rect{0, 0, 822, 370}), "touch rail sheet");
    }
    {
        // Phone portrait 370x822 touch: the bottom dock, full width.
        const ChromeSpec s = ViewerSpec(370, 822, 2.75f, true, Insets{0, 40, 0, 24});
        const ChromeLayout L = LayoutChrome(s);
        CHECK(!L.rail && L.dockFullWidth, "370x822 bottom dock");
        CHECK(L.ContentArea().Bottom() <= L.dock.y + 0.01f, "370x822 content above the dock");
    }
    {
        // DockPlacement::Bottom keeps the old behaviour (merged bar under 480 tall).
        ChromeSpec s = ViewerSpec(844, 390, 2.75f, true);
        s.dockPlacement = DockPlacement::Bottom;
        const ChromeLayout L = LayoutChrome(s);
        CHECK(!L.rail && L.merged, "Bottom placement merges");
    }

    // ---- The setting chip's timing ----
    {
        ChipTimer c;
        CHECK(c.Alpha(0.0, false) == 0.0f, "no chip");
        c.Show(10.0);
        CHECK(std::fabs(c.Alpha(10.075, false) - 0.5f) < 0.01f, "fades in over 150 ms");
        CHECK(c.Alpha(10.5, false) == 1.0f && c.Alpha(11.34, false) == 1.0f, "holds 1.2 s");
        CHECK(std::fabs(c.Alpha(11.5, false) - 0.5f) < 0.01f, "fades out over 300 ms");
        CHECK(c.Alpha(11.7, false) == 0.0f, "gone");
        c.Show(20.0);
        c.Show(21.0);  // a new change while showing: replaced in place, hold restarts, no fade-in
        CHECK(c.Alpha(21.0, false) == 1.0f && c.Alpha(22.2, false) == 1.0f && c.Alpha(22.7, false) == 0.0f, "restart");
        c.Show(30.0);
        CHECK(c.Alpha(30.0, true) == 1.0f && c.Alpha(31.34, true) == 1.0f && c.Alpha(31.36, true) == 0.0f,
              "reduced motion: no fades");
    }

    // ---- A hidden control is neither placed nor folded ----
    {
        ChromeSpec s = ViewerSpec(1280, 800, 1.0f, false);
        s.dock[2].visible = false;  // no animation clips
        const ChromeLayout L = LayoutChrome(s);
        for (const PlacedControl& p : L.dockItems) CHECK(p.index != 2, "hidden placed");
        for (int i : L.foldedDock) CHECK(i != 2, "hidden folded");
    }

    // ---- Sheets stay inside the safe area ----
    for (float w : widths)
        for (int touch = 0; touch < 2; ++touch) {
            const float dp = 2.0f;
            const Insets in{0, 40 * dp, 0, 24 * dp};
            const Rect anchor{w * dp - 60 * dp, 50 * dp, 40 * dp, 40 * dp};
            bool bottom = false;
            const Rect r = LayoutSheet(w * dp, 800 * dp, dp, in, touch != 0, anchor, 2000 * dp, &bottom);
            if (bottom) {
                CHECK(r.y >= in.top && r.Bottom() <= 800 * dp + 0.01f && r.w == w * dp, "bottom sheet %g", w);
            } else {
                const Rect safe{in.left, in.top, w * dp - in.left - in.right, 800 * dp - in.top - in.bottom};
                CHECK(r.Inside(safe), "popover %g outside safe", w);
                CHECK(r.w <= 320 * dp + 0.01f, "popover %g too wide", w);
            }
            CHECK(bottom == (touch && w < 600), "sheet kind at %g touch %d", w, touch);
        }

    // ---- Auto-hide ----
    {
        AutoHide a;
        CHECK(a.Alpha(0.0, true, false) == 1.0f, "shown at first");
        CHECK(a.Alpha(3.9, true, false) == 1.0f, "shown before 4 s");
        CHECK(a.Alpha(4.5, true, false) == 0.0f, "hidden after 4 s + fade");
        CHECK(a.Alpha(100.0, false, false) == 1.0f, "never hidden in 2D");
        a.Poke(200.0);
        CHECK(a.Alpha(203.0, true, false) == 1.0f, "a poke shows it");
        CHECK(a.Alpha(250.0, true, true) == 1.0f, "held stays up");
        CHECK(a.Alpha(253.0, true, false) == 1.0f, "release restarts the timer");
        const float mid = a.Alpha(254.0 + 0.125, true, false);
        CHECK(mid > 0.0f && mid < 1.0f, "fades (%g)", mid);
    }

    // ---- The 2D/3D switch ----
    {
        dxr::ModeSwitch sw;
        Control c = ModeSwitchControl(true, false, false, &sw);
        CHECK(c.priority == 1 && c.kind == ControlKind::ModeSwitch && !c.busy && c.enabled, "switch idle");
        sw.request(1, 2, 0, 1, 0.0f, 1.0f);
        c = ModeSwitchControl(true, false, false, &sw);
        CHECK(c.busy, "switch busy while the sequencer runs");
        c = ModeSwitchControl(true, true, true, nullptr);
        CHECK(!c.enabled && !c.tooltip.empty(), "workspace locks the switch");
        CHECK(!ModeSwitchControl(false, false, false, nullptr).visible, "no 3D mode: no switch");
        CHECK(ModeRequestFor(Press{kModeSwitchId, 0}) == ModeRequest::To2D, "press 2D");
        CHECK(ModeRequestFor(Press{kModeSwitchId, 1}) == ModeRequest::To3D, "press 3D");
        CHECK(ModeRequestFor(Press{"reset", 1}) == ModeRequest::None, "other id");
    }

    std::printf("ui_layout_test: %d layouts, %d checks, %d failed\n", layouts, g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
