// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
#include "dxr_ui/chrome.h"

#include "dxr_ui/icons.h"
#include "dxr_ui/style.h"
#include "dxr_ui/text.h"
#include "dxr_ui/ui_scale.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace dxr::ui {

namespace {

const Theme& T() { return DefaultTheme(); }

ImU32 Col(const Color& c, float alpha) { return ImGui::GetColorU32(ImVec4(c.r, c.g, c.b, c.a * alpha)); }
ImVec2 TL(const Rect& r) { return ImVec2(r.x, r.y); }
ImVec2 BR(const Rect& r) { return ImVec2(r.Right(), r.Bottom()); }

ImFont* Font(KitText s) {
    ImFont* f = KitFont(s);
    return f ? f : ImGui::GetFont();
}
float FontPx(KitText s) {
    ImFont* f = KitFont(s);
    return f ? f->FontSize : ImGui::GetFontSize();
}
float TextWidth(KitText s, const std::string& text) {
    if (text.empty()) return 0.0f;
    return Font(s)->CalcTextSizeA(FontPx(s), FLT_MAX, 0.0f, text.c_str()).x;
}
// Text with its top-left at `pos`, snapped to whole pixels.
void Text(ImDrawList* dl, KitText s, ImVec2 pos, ImU32 col, const std::string& text) {
    if (text.empty()) return;
    dl->AddText(Font(s), FontPx(s), ImVec2(std::round(pos.x), std::round(pos.y)), col, text.c_str());
}
// Text vertically centred on `cy`, starting at x.
void TextMid(ImDrawList* dl, KitText s, float x, float cy, ImU32 col, const std::string& text) {
    Text(dl, s, ImVec2(x, cy - FontPx(s) * 0.5f - 0.5f), col, text);
}

void Panel(ImDrawList* dl, const Rect& r, const Color& fill, const Color& stroke, float radius, float alpha,
           float dp) {
    dl->AddRectFilled(TL(r), BR(r), Col(fill, alpha), radius);
    if (stroke.a > 0.0f)
        dl->AddRect(TL(r), BR(r), Col(stroke, alpha), radius, 0, std::max(1.0f, std::round(dp)));
}

void Icon(ImDrawList* dl, Glyph g, ImVec2 c, float dp, ImU32 col, float box = 0.0f) {
    if (g == Glyph::None) return;
    DrawGlyphStroke(dl, g, c, box > 0.0f ? box : T().iconBox * dp, col, T().stroke * dp, false);
}

std::string TipFor(const Control& c) {
    std::string t = !c.tooltip.empty() ? c.tooltip : c.label;
    if (c.kind == ControlKind::Toggle && c.tooltip.empty() && !c.label.empty()) t += c.on ? " on" : " off";
    if (!c.keyHint.empty()) t += "  \xC2\xB7  " + c.keyHint;  // a middle dot
    return t;
}

MeasureFn KitMeasure() {
    return [](const std::string& text, float px) {
        ImFont* f = KitFont(KitText::Label);
        if (!f) f = ImGui::GetFont();
        return f->CalcTextSizeA(px, FLT_MAX, 0.0f, text.c_str()).x;
    };
}

struct Pointer {
    float x = -FLT_MAX, y = -FLT_MAX;
    bool valid = false, down = false, clicked = false, released = false;
};
Pointer g_ptr;  // this Build()'s pointer, read once

}  // namespace

bool Chrome::PressedIn(const std::string& key, const Rect& r, bool enabled) {
    const bool over = g_ptr.valid && r.Contains(g_ptr.x, g_ptr.y);
    if (g_ptr.clicked && over && enabled) pressKey_ = key;
    if (g_ptr.released && pressKey_ == key) {
        pressKey_.clear();
        return over && enabled;
    }
    return false;
}

void Chrome::ShowMore(bool show) {
    if (show) {
        const Rect anchor = layout_.hasMore ? layout_.more : layout_.hasDockMore ? layout_.dockMore : Rect{};
        if (anchor.w <= 0.0f) return;  // nothing laid out yet, or no More button
        sheet_ = Sheet::More;
        sheetAnchor_ = anchor;
        sheetFromRail_ = !layout_.hasMore && layout_.rail;
        sheetScroll_ = 0.0f;
    } else if (sheet_ == Sheet::More) {
        sheet_ = Sheet::None;
    }
}

void Chrome::ShowHelp(bool show) {
    if (show) {
        sheet_ = Sheet::Help;
        sheetScroll_ = 0.0f;
    } else if (sheet_ == Sheet::Help) {
        sheet_ = Sheet::None;
    }
}

void Chrome::ShowChip(Glyph icon, const std::string& text) {
    std::lock_guard<std::mutex> lock(chipMutex_);
    chipPending_ = true;
    chipClear_ = false;
    chipPendingIcon_ = icon;
    chipPendingText_ = text;
}

void Chrome::ClearChip() {
    std::lock_guard<std::mutex> lock(chipMutex_);
    chipPending_ = false;
    chipClear_ = true;
}

bool Chrome::Escape() {
    if (sheet_ == Sheet::None) return false;
    sheet_ = Sheet::None;
    return true;
}

bool Chrome::Hit(float x, float y) const {
    std::lock_guard<std::mutex> lock(hitMutex_);
    if (hitAll_) return true;
    for (const Rect& r : hitRects_)
        if (r.Contains(x, y)) return true;
    return false;
}

std::vector<Rect> Chrome::HitRects() const {
    std::lock_guard<std::mutex> lock(hitMutex_);
    return hitRects_;
}

ChromeResult Chrome::Build(const ChromeFrame& f) {
    ChromeResult res;
    const ImGuiIO& io = ImGui::GetIO();
    g_ptr.x = io.MousePos.x;
    g_ptr.y = io.MousePos.y;
    g_ptr.valid = io.MousePos.x > -FLT_MAX * 0.5f && io.MousePos.y > -FLT_MAX * 0.5f;
    g_ptr.down = io.MouseDown[0];
    g_ptr.clicked = io.MouseClicked[0];
    g_ptr.released = io.MouseReleased[0];

    const float dp = f.spec.pxPerDp > 0.0f ? f.spec.pxPerDp : 1.0f;
    const double poke = poke_.load(std::memory_order_relaxed);
    if (poke >= 0.0) autoHide_.Poke(std::max(poke, autoHide_.LastInput()));
    if (g_ptr.clicked || (g_ptr.valid && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)))
        autoHide_.Poke(f.now);

    {
        std::lock_guard<std::mutex> lock(chipMutex_);
        if (chipClear_ || !f.visible) {
            chipClear_ = false;
            chip_.Clear();
            chipSince_ = -1.0;
        }
        if (chipPending_ && f.visible) {
            chipPending_ = false;
            chipIcon_ = chipPendingIcon_;
            chipText_ = chipPendingText_;
            chip_.Show(f.now);
            chipSince_ = f.now;
        } else if (!f.visible) {
            chipPending_ = false;  // see-through: no UI at all, and nothing saved for later
        }
    }
    if (f.toast != lastToast_) {
        lastToast_ = f.toast;
        toastSince_ = f.toast.empty() ? -1.0 : f.now;
    }
    chipRect_ = Rect{};

    if (!f.visible) {
        sheet_ = Sheet::None;
        pressKey_.clear();
        std::lock_guard<std::mutex> lock(hitMutex_);
        hitRects_.clear();
        hitAll_ = false;
        return res;
    }

    // Layout first: the hover test that holds the chrome up needs the rects.
    const MeasureFn measure = KitMeasure();
    layout_ = LayoutChrome(f.spec, measure);
    bool overChrome = false;
    if (g_ptr.valid && !f.spec.touch) {
        for (const Rect& r : layout_.HitRects())
            if (r.Contains(g_ptr.x, g_ptr.y)) overChrome = true;
    }
    const bool held = sheet_ != Sheet::None || overChrome || !pressKey_.empty();
    const float alpha = autoHide_.Alpha(f.now, f.canAutoHide, held);
    alpha_ = alpha;
    res.alpha = alpha;
    const bool hiddenNow = alpha < 0.5f;
    if (hiddenNow) {
        // A press while hidden only brings the chrome back: it never lands on a control.
        if (g_ptr.clicked) pressKey_.clear();
        g_ptr.clicked = false;
        g_ptr.released = g_ptr.released && !pressKey_.empty();
    }

    std::vector<Press>& presses = res.presses;
    const std::string hoverBefore = hoverKey_;
    hoverTip_.clear();
    if (alpha > 0.0f) {
        DrawBars(f, alpha, presses);
        res.drew = true;
    }
    if (hoverTip_.empty()) hoverKey_.clear();

    // The setting chip / the app's toast: one pill, top centre, at its own alpha --
    // drawn while the rest of the chrome is auto-hidden too.
    DrawChip(f, res.drew);

    // Info panel (top left, under the top bar).
    if (!f.info.empty() && alpha > 0.0f) {
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        const float lh = FontPx(KitText::Small) * 1.35f;
        float w = 0.0f;
        for (const std::string& l : f.info) w = std::max(w, TextWidth(KitText::Small, l));
        const float pad = 12.0f * dp;
        const float y0 = layout_.hasTopBar && !layout_.merged ? layout_.topBar.Bottom() + 8.0f * dp
                                                              : f.spec.safe.top + 8.0f * dp;
        const float x0 = f.spec.safe.left + (layout_.cls.width == SizeClass::Compact ? 8.0f : 16.0f) * dp;
        const Rect r{x0, y0, std::min(w + 2.0f * pad, f.spec.width - x0 - 8.0f * dp), lh * f.info.size() + 2.0f * pad};
        Panel(dl, r, T().glass, T().glassStroke, T().radiusBar * dp, alpha, dp);
        float y = r.y + pad;
        for (const std::string& l : f.info) {
            Text(dl, KitText::Small, ImVec2(r.x + pad, y), Col(T().textSubtle, alpha), FitText(l, r.w - 2.0f * pad));
            y += lh;
        }
        res.drew = true;
    }

    if (sheet_ != Sheet::None) DrawSheet(f, presses);
    if (alpha > 0.5f && sheet_ == Sheet::None) DrawTooltip(f);
    if (sheet_ != Sheet::None) res.drew = true;
    (void)hoverBefore;

    if (g_ptr.released) pressKey_.clear();

    // Kit-handled ids.
    for (const Press& p : presses)
        if (p.id == kHelpId) ShowHelp(sheet_ != Sheet::Help);

    res.sheetOpen = sheet_ != Sheet::None;
    {
        std::lock_guard<std::mutex> lock(hitMutex_);
        hitRects_.clear();
        hitAll_ = sheet_ != Sheet::None;
        if (!hiddenNow) hitRects_ = layout_.HitRects();
    }
    return res;
}

void Chrome::DrawBars(const ChromeFrame& f, float a, std::vector<Press>& presses) {
    const ChromeLayout& L = layout_;
    const float dp = L.dp;
    const Theme& t = T();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const bool interactive = a >= 0.5f;

    // One control: its fill, its content, the press and the hover.
    auto control = [&](const Control& c, const std::string& key, const Rect& r, bool label, bool inTopBar,
                       int tipSide) {
        const bool over = interactive && g_ptr.valid && r.Contains(g_ptr.x, g_ptr.y);
        const bool pressing = over && g_ptr.down && pressKey_ == key;
        const float rad = (inTopBar ? t.radiusControl : 12.0f) * dp;
        const float cy = r.y + r.h * 0.5f;
        ImU32 fg = Col(c.enabled ? t.text : t.disabledText, a);

        if (c.kind == ControlKind::ModeSwitch) {
            dl->AddRectFilled(TL(r), BR(r), Col(t.control, a), 12.0f * dp);
            const float inset = 3.0f * dp;
            // On the rail the switch stands upright: 2D over 3D.
            const bool upright = r.h > r.w;
            const float segW = (r.w - 2.0f * inset) * (upright ? 1.0f : 0.5f);
            const float segH = upright ? (r.h - 2.0f * inset) * 0.5f : r.h - 2.0f * inset;
            for (int s = 0; s < 2; ++s) {
                const Rect sr = upright ? Rect{r.x + inset, r.y + inset + s * segH, segW, segH}
                                        : Rect{r.x + inset + s * segW, r.y + inset, segW, segH};
                // The press target is the segment's whole half of the control (>= one button).
                const Rect hr = upright ? Rect{r.x, r.y + s * r.h * 0.5f, r.w, r.h * 0.5f}
                                        : Rect{r.x + s * r.w * 0.5f, r.y, r.w * 0.5f, r.h};
                const bool sel = (s == 1) == c.on;
                const bool sOver = interactive && g_ptr.valid && hr.Contains(g_ptr.x, g_ptr.y);
                if (sel) {
                    Color fill = t.accent;
                    if (c.busy) fill.a = 0.6f;
                    if (!c.enabled) fill = t.controlHover;
                    dl->AddRectFilled(TL(sr), BR(sr), Col(fill, a), 9.0f * dp);
                } else if (sOver && c.enabled) {
                    dl->AddRectFilled(TL(sr), BR(sr), Col(t.controlHover, a), 9.0f * dp);
                }
                const std::string txt = s == 0 ? "2D" : "3D";
                const float tw = TextWidth(KitText::Label, txt);
                const Color tc = !c.enabled ? t.disabledText : sel ? t.onAccent : t.textSubtle;
                TextMid(dl, KitText::Label, sr.x + (sr.w - tw) * 0.5f, sr.y + sr.h * 0.5f, Col(tc, a), txt);
                if (PressedIn(key + (s == 0 ? "#2d" : "#3d"), hr, c.enabled && interactive) && !sel)
                    presses.push_back(Press{c.id, s});
            }
            if (over) {
                if (hoverKey_ != key) hoverKey_ = key, hoverSince_ = f.now;
                hoverRect_ = r;
                hoverTip_ = TipFor(c);
                hoverSide_ = tipSide;
            }
            return;
        }

        Color fill{0, 0, 0, 0};
        if (c.kind == ControlKind::Menu || (inTopBar && label && c.kind == ControlKind::Button)) fill = t.control;
        if (c.kind == ControlKind::Toggle && c.on) {
            fill = t.toggleOn;
            fg = Col(t.toggleOnText, a);
        }
        if (over && c.enabled) fill = pressing ? t.controlPressed : (fill.a > 0.0f ? t.controlHover : t.control);
        if (fill.a > 0.0f) dl->AddRectFilled(TL(r), BR(r), Col(fill, a), rad);

        if (c.kind == ControlKind::Menu && (label || c.icon == Glyph::None)) {
            float x = r.x + t.labelPadding * dp;
            const std::string& v = c.value.empty() ? c.label : c.value;
            TextMid(dl, KitText::Label, x, cy, fg, v);
            x += TextWidth(KitText::Label, v);
            if (!c.detail.empty()) {
                x += t.iconLabelGap * dp;
                TextMid(dl, KitText::Small, x, cy, Col(t.textFaint, a), c.detail);
            }
            Icon(dl, Glyph::ChevronDown, ImVec2(r.Right() - 12.0f * dp - 9.0f * dp, cy), dp, fg, 18.0f * dp);
        } else if (label && !c.label.empty()) {
            float x = r.x + (c.icon != Glyph::None ? 12.0f : t.labelPadding) * dp;
            if (c.icon != Glyph::None) {
                Icon(dl, c.icon, ImVec2(x + 10.0f * dp, cy), dp, fg, 20.0f * dp);
                x += (20.0f + t.iconLabelGap) * dp;
            }
            TextMid(dl, KitText::Label, x, cy, fg, c.label);
        } else {
            Icon(dl, c.icon != Glyph::None ? c.icon : Glyph::MoreHorizontal, ImVec2(r.x + r.w * 0.5f, cy), dp, fg);
        }

        if (PressedIn(key, r, c.enabled && interactive)) {
            if (c.kind == ControlKind::Menu) {
                sheet_ = sheet_ == Sheet::Menu && menuId_ == c.id ? Sheet::None : Sheet::Menu;
                menuId_ = c.id;
                sheetAnchor_ = r;
                sheetFromRail_ = tipSide == 2;
                sheetScroll_ = 0.0f;
            } else {
                presses.push_back(Press{c.id, -1});
            }
        }
        if (over) {
            if (hoverKey_ != key) hoverKey_ = key, hoverSince_ = f.now;
            hoverRect_ = r;
            hoverTip_ = TipFor(c);
            hoverSide_ = tipSide;
        }
    };

    auto moreButton = [&](const Rect& r, const std::string& key, int tipSide, bool labelled) {
        const bool over = interactive && g_ptr.valid && r.Contains(g_ptr.x, g_ptr.y);
        const bool open = sheet_ == Sheet::More;
        Color fill = labelled ? t.control : Color{0, 0, 0, 0};
        if (open) fill = t.controlPressed;
        else if (over) fill = g_ptr.down ? t.controlPressed : t.controlHover;
        if (fill.a > 0.0f) dl->AddRectFilled(TL(r), BR(r), Col(fill, a), 12.0f * dp);
        Icon(dl, Glyph::MoreHorizontal, ImVec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f), dp, Col(t.text, a));
        if (PressedIn(key, r, interactive)) {
            sheet_ = open ? Sheet::None : Sheet::More;
            sheetAnchor_ = r;
            sheetFromRail_ = tipSide == 2;
            sheetScroll_ = 0.0f;
        }
        if (over) {
            if (hoverKey_ != key) hoverKey_ = key, hoverSince_ = f.now;
            hoverRect_ = r;
            hoverTip_ = "More";
            hoverSide_ = tipSide;
        }
    };

    if (L.hasTopBar) {
        Panel(dl, L.topBar, t.glass, t.glassStroke, (L.merged ? 16.0f : t.radiusBar) * dp, a, dp);
        const int tipSide = L.merged ? 0 : 1;
        if (L.hasBack) {
            Control back;
            back.id = kBackId;
            back.icon = Glyph::ChevronLeft;
            back.label = f.spec.backLabel;
            back.tooltip = "Back to " + f.spec.backLabel;
            control(back, "@back", L.back, L.backLabel, false, tipSide);
            if (!L.backDivider.Empty())
                dl->AddRectFilled(TL(L.backDivider), BR(L.backDivider), Col(t.separator, a));
        }
        if (!L.title.Empty()) {
            const std::string title = FitText(f.spec.title, L.title.w);
            TextMid(dl, KitText::Title, L.title.x, L.title.y + L.title.h * 0.5f, Col(t.text, a), title);
        }
        for (const PlacedControl& p : L.top)
            control(f.spec.top[p.index], "top:" + f.spec.top[p.index].id, p.rect, p.label, true, tipSide);
        if (L.merged)
            for (const PlacedControl& p : L.dockItems)
                control(f.spec.dock[p.index], "dock:" + f.spec.dock[p.index].id, p.rect, p.label, false, 0);
        if (L.hasMore) moreButton(L.more, "@more", tipSide, false);
    }
    if (L.hasDock && !L.merged) {
        Panel(dl, L.dock, t.glass, t.glassStroke, (L.dockFullWidth ? t.radiusBar : t.radiusDock) * dp, a, dp);
        const int side = L.rail ? 2 : 0;  // the rail's tooltips open to its left
        for (const PlacedControl& p : L.dockItems)
            control(f.spec.dock[p.index], "dock:" + f.spec.dock[p.index].id, p.rect, p.label, false, side);
        if (L.hasDockMore) moreButton(L.dockMore, "@dockmore", side, true);
    }
    for (const Rect& s : L.separators) dl->AddRectFilled(TL(s), BR(s), Col(t.separator, a));
    (void)presses;
}

void Chrome::DrawChip(const ChromeFrame& f, bool& drew) {
    const bool reduced = reducedMotion_.load(std::memory_order_relaxed);
    const float chipA = chip_.Alpha(f.now, reduced);
    const bool toastOn = !f.toast.empty() && f.toastAlpha > 0.0f;
    // One slot: the newer of the kit's chip and the app's toast.
    const bool useChip = chipA > 0.0f && (!toastOn || chipSince_ >= toastSince_);
    if (!useChip && !toastOn) return;
    const std::string& text = useChip ? chipText_ : f.toast;
    const Glyph icon = useChip ? chipIcon_ : f.toastIcon;
    const float a = useChip ? chipA : f.toastAlpha;
    const Theme& t = T();
    const float dp = f.spec.pxPerDp > 0.0f ? f.spec.pxPerDp : 1.0f;
    const float h = t.chipHeight * dp;
    const float iconBox = 18.0f * dp;
    const float padL = (icon != Glyph::None ? 12.0f : 16.0f) * dp, padR = 16.0f * dp;
    const float iconW = icon != Glyph::None ? iconBox + t.iconLabelGap * dp : 0.0f;
    // Top centre of what the chrome leaves: just below the top bar (or the top safe edge
    // when the bar is merged at the bottom), clear of the rail.
    const Rect area = layout_.ContentArea();
    const float ax = area.w > 0.0f ? area.x : f.spec.safe.left;
    const float aw = area.w > 0.0f ? area.w : f.spec.width - f.spec.safe.left - f.spec.safe.right;
    const float maxText = std::max(0.0f, aw - 16.0f * dp - padL - padR - iconW);
    const std::string shown = FitText(text, maxText);
    const float w = padL + iconW + TextWidth(KitText::Label, shown) + padR;
    const float y = (layout_.hasTopBar && !layout_.merged ? layout_.topBar.Bottom() : f.spec.safe.top) + t.chipGap * dp;
    const Rect r{std::round(ax + (aw - w) * 0.5f), std::round(y), w, h};
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    // The dock's pill, a size smaller and a little more opaque: legible over any backdrop.
    Panel(dl, r, Rgb(0x0D0F14, 0.90f), t.glassStroke, h * 0.5f, a, dp);
    float x = r.x + padL;
    const ImU32 fg = Col(t.text, a);
    if (icon != Glyph::None) {
        Icon(dl, icon, ImVec2(x + iconBox * 0.5f, r.y + h * 0.5f), dp, fg, iconBox);
        x += iconW;
    }
    TextMid(dl, KitText::Label, x, r.y + h * 0.5f, fg, shown);
    chipRect_ = r;
    drew = true;
}

void Chrome::DrawTooltip(const ChromeFrame& f) {
    if (f.spec.touch || hoverTip_.empty() || hoverKey_.empty()) return;
    if (f.now - hoverSince_ < T().tooltipDelaySeconds) return;
    const float dp = f.spec.pxPerDp > 0.0f ? f.spec.pxPerDp : 1.0f;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float tw = TextWidth(KitText::Small, hoverTip_);
    const float w = tw + 20.0f * dp, h = FontPx(KitText::Small) + 14.0f * dp;
    float x = hoverRect_.x + hoverRect_.w * 0.5f - w * 0.5f;
    float y = hoverSide_ == 0 ? hoverRect_.y - 12.0f * dp - h : hoverRect_.Bottom() + 12.0f * dp;
    if (hoverSide_ == 2) {
        // Left of a rail control, vertically centred on it.
        x = hoverRect_.x - 12.0f * dp - w;
        y = hoverRect_.y + hoverRect_.h * 0.5f - h * 0.5f;
    } else {
        if (y < 0.0f) y = hoverRect_.Bottom() + 12.0f * dp;
        if (y + h > f.spec.height) y = hoverRect_.y - 12.0f * dp - h;
    }
    x = std::max(f.spec.safe.left + 4.0f * dp, std::min(x, f.spec.width - f.spec.safe.right - 4.0f * dp - w));
    const Rect r{std::round(x), std::round(y), w, h};
    Panel(dl, r, T().tooltip, T().tooltipStroke, 8.0f * dp, 1.0f, dp);
    TextMid(dl, KitText::Small, r.x + 10.0f * dp, r.y + h * 0.5f, Col(T().text, 1.0f), hoverTip_);
}

void Chrome::DrawSheet(const ChromeFrame& f, std::vector<Press>& presses) {
    const float dp = f.spec.pxPerDp > 0.0f ? f.spec.pxPerDp : 1.0f;
    const Theme& t = T();
    const bool touch = f.spec.touch;
    const float rowH = (touch ? t.sheetRow : t.popoverRow) * dp;
    const float padX = 16.0f * dp, padY = 12.0f * dp;

    // ---- What the sheet lists ----
    struct Row {
        const Control* c = nullptr;
        std::string text;   // a section title when c is null
        int option = -1;    // a menu's option
    };
    std::vector<Row> rows;
    std::string title;
    const Control* menu = nullptr;
    if (sheet_ == Sheet::More) {
        title = "More";
        // A folded control whose id is also one of More's own rows is listed once, as
        // the row (it carries the fuller label: "Lighting: sky", not "Lighting").
        auto inMore = [&f](const std::string& id) {
            for (const Control& c : f.more)
                if (c.visible && c.id == id) return true;
            return false;
        };
        for (int i : layout_.foldedTop)
            if (!inMore(f.spec.top[i].id)) rows.push_back(Row{&f.spec.top[i], {}, -1});
        for (int i : layout_.foldedDock)
            if (!inMore(f.spec.dock[i].id)) rows.push_back(Row{&f.spec.dock[i], {}, -1});
        for (const Control& c : f.more)
            if (c.visible) rows.push_back(Row{&c, {}, -1});
    } else if (sheet_ == Sheet::Menu) {
        for (const Control& c : f.spec.dock)
            if (c.id == menuId_) menu = &c;
        for (const Control& c : f.more)
            if (c.id == menuId_) menu = &c;
        if (!menu) {
            sheet_ = Sheet::None;
            return;
        }
        title = menu->label;
        for (int i = 0; i < (int)menu->options.size(); ++i) rows.push_back(Row{menu, menu->options[i], i});
    } else if (sheet_ == Sheet::Help) {
        title = f.helpTitle;
    }

    // ---- Size and place ----
    const float titleH = (touch ? 44.0f : 36.0f) * dp;
    float contentH = padY + titleH;
    // Help: two columns of sections where they fit side by side, else one.
    const float helpLine = FontPx(KitText::Label) * 1.5f;
    float keyW = 0.0f, textW = 0.0f;
    for (const HelpRow& r : f.help) {
        if (!r.key.empty()) keyW = std::max(keyW, TextWidth(KitText::Label, r.key));
        textW = std::max(textW, TextWidth(KitText::Label, r.text));
    }
    keyW += 24.0f * dp;
    if (sheet_ == Sheet::Help) contentH += helpLine * (float)f.help.size() + padY;
    else contentH += rowH * (float)rows.size() + padY;
    if (touch) contentH += 24.0f * dp;  // the grabber

    Rect anchor = sheetAnchor_;
    if (sheet_ == Sheet::Help) anchor = Rect{};
    bool bottom = false;
    Rect r = LayoutSheet(f.spec.width, f.spec.height, dp, f.spec.safe, touch, anchor, contentH, &bottom, T(),
                         sheetFromRail_ && sheet_ != Sheet::Help);
    if (sheet_ == Sheet::Help && !bottom) {
        // The help sheet is wider than a popover: the table's own width, centred.
        // Centred in what the chrome leaves (left of the rail, when there is one).
        const Rect area = layout_.ContentArea();
        const float areaW = area.w > 0.0f ? area.w : f.spec.width - f.spec.safe.left - f.spec.safe.right;
        const float areaX = area.w > 0.0f ? area.x : f.spec.safe.left;
        const float w = std::min(areaW - 32.0f * dp, std::max(360.0f * dp, keyW + textW + 2.0f * padX));
        r.x = std::round(areaX + (areaW - w) * 0.5f);
        r.w = w;
        r.y = std::round(f.spec.safe.top + (f.spec.height - f.spec.safe.top - f.spec.safe.bottom - r.h) * 0.5f);
        // Between the bars, not over them: the sheet scrolls when the gap is shorter.
        const float gap = 8.0f * dp;
        const float lo = (layout_.hasTopBar && !layout_.merged) ? layout_.topBar.Bottom() + gap : r.y;
        const float hi = layout_.hasDock && !layout_.rail && !layout_.merged ? layout_.dock.y - gap
                         : (layout_.merged && layout_.hasTopBar) ? layout_.topBar.y - gap : r.Bottom();
        if (hi - lo > 120.0f * dp) {
            if (r.h > hi - lo) r.h = hi - lo;
            r.y = std::round(std::min(std::max(r.y, lo), hi - r.h));
        }
    }
    sheetRect_ = r;
    sheetBottom_ = bottom;

    // The scrim goes over the bars (background list, drawn after them) and under the sheet.
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    if (bottom) bg->AddRectFilled(ImVec2(0, 0), ImVec2(f.spec.width, f.spec.height), Col(t.scrim, 1.0f));

    // A press outside the sheet closes it (and does nothing else).
    const bool outside = g_ptr.valid && !r.Contains(g_ptr.x, g_ptr.y);
    if (g_ptr.clicked && outside) {
        // Unless it is on the button that opened it: that button toggles it itself.
        if (!sheetAnchor_.Contains(g_ptr.x, g_ptr.y) || sheet_ == Sheet::Help) pressKey_ = "@outside";
    }
    if (g_ptr.released && pressKey_ == "@outside") {
        pressKey_.clear();
        sheet_ = Sheet::None;
        return;
    }

    // Scrolling: wheel on desktop, a drag on touch.
    const float viewH = r.h - (bottom ? f.spec.safe.bottom : 0.0f);
    const float maxScroll = std::max(0.0f, contentH - viewH);
    const ImGuiIO& io = ImGui::GetIO();
    if (g_ptr.valid && r.Contains(g_ptr.x, g_ptr.y)) {
        sheetScroll_ -= io.MouseWheel * rowH;
        if (touch && g_ptr.down && std::fabs(io.MouseDragMaxDistanceSqr[0]) > 100.0f * dp * dp) {
            sheetScroll_ -= io.MouseDelta.y;
            pressKey_ = "@drag";
        }
    }
    sheetScroll_ = std::max(0.0f, std::min(sheetScroll_, maxScroll));

    // Draw on a window of its own so the sheet sits above the bars and clips its rows.
    ImGui::SetNextWindowPos(TL(r));
    ImGui::SetNextWindowSize(ImVec2(r.w, r.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("##dxr_ui_sheet", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rad = t.radiusSheet * dp;
    // A bottom sheet covers the dock, so it is opaque: at the theme's 97 % the dock
    // shows through its last row.
    Color sheetBg = t.sheet;
    if (bottom) sheetBg.a = 1.0f;
    dl->AddRectFilled(TL(r), BR(r), Col(sheetBg, 1.0f), bottom ? rad : 14.0f * dp,
                      bottom ? ImDrawFlags_RoundCornersTop : ImDrawFlags_RoundCornersAll);
    if (!bottom) dl->AddRect(TL(r), BR(r), Col(t.glassStroke, 1.0f), 14.0f * dp, 0, std::max(1.0f, std::round(dp)));
    dl->PushClipRect(TL(r), BR(r), true);

    float y = r.y + padY - sheetScroll_;
    if (touch) {
        dl->AddRectFilled(ImVec2(r.x + r.w * 0.5f - 20.0f * dp, y), ImVec2(r.x + r.w * 0.5f + 20.0f * dp, y + 5.0f * dp),
                          Col(Rgb(0x4A515C), 1.0f), 3.0f * dp);
        y += 24.0f * dp - padY * 0.5f;
    }
    // Title row, with a close cross on desktop.
    TextMid(dl, KitText::SheetTitle, r.x + padX, y + titleH * 0.5f, Col(t.text, 1.0f), title);
    {
        const float cs = 32.0f * dp;
        const Rect cr{r.Right() - padX * 0.5f - cs, y + (titleH - cs) * 0.5f, cs, cs};
        const bool over = g_ptr.valid && cr.Contains(g_ptr.x, g_ptr.y);
        if (over) dl->AddRectFilled(TL(cr), BR(cr), Col(t.controlHover, 1.0f), 8.0f * dp);
        Icon(dl, Glyph::Close, ImVec2(cr.x + cs * 0.5f, cr.y + cs * 0.5f), dp, Col(t.textMuted, 1.0f), 20.0f * dp);
        if (PressedIn("@sheetclose", cr, true)) {
            sheet_ = Sheet::None;
        }
    }
    y += titleH;

    if (sheet_ == Sheet::Help) {
        // Two columns where they fit, split at the section boundary nearest the middle.
        const int n = (int)f.help.size();
        int split = n;
        for (int i = 1, best = n; i < n; ++i) {
            if (!f.help[i].key.empty()) continue;
            if (std::abs(n - 2 * i) < best) best = std::abs(n - 2 * i), split = i;
        }
        const float colW = keyW + textW;
        const bool two = split < n && 2.0f * colW + 40.0f * dp <= r.w - 2.0f * padX;
        auto column = [&](int from, int to, float x0, float y0) {
            float yy = y0;
            for (int i = from; i < to; ++i) {
                const HelpRow& h = f.help[i];
                if (h.key.empty()) {
                    if (i != from) yy += helpLine * 0.4f;
                    TextMid(dl, KitText::Label, x0, yy + helpLine * 0.5f, Col(t.accent, 1.0f), h.text);
                } else {
                    TextMid(dl, KitText::Label, x0, yy + helpLine * 0.5f, Col(t.text, 1.0f), h.key);
                    TextMid(dl, KitText::Label, x0 + keyW, yy + helpLine * 0.5f, Col(t.textMuted, 1.0f),
                            FitText(h.text, r.Right() - padX - x0 - keyW));
                }
                yy += helpLine;
            }
        };
        if (two) {
            column(0, split, r.x + padX, y);
            column(split, n, r.x + padX + colW + 40.0f * dp, y);
        } else {
            column(0, n, r.x + padX, y);
        }
    } else {
        for (const Row& row : rows) {
            const Rect rr{r.x + 8.0f * dp, y, r.w - 16.0f * dp, rowH};
            y += rowH;
            if (rr.Bottom() < r.y || rr.y > r.Bottom()) continue;
            const Control& c = *row.c;
            const float cy = rr.y + rr.h * 0.5f;
            const bool over = g_ptr.valid && rr.Contains(g_ptr.x, g_ptr.y) && r.Contains(g_ptr.x, g_ptr.y);
            const std::string key = "sheet:" + c.id + "#" + std::to_string(row.option);
            const ImU32 fg = Col(c.enabled ? t.text : t.disabledText, 1.0f);
            if (row.option >= 0) {
                // A menu option: a radio, the name, its detail.
                const bool sel = row.option == c.selected;
                if (sel) dl->AddRectFilled(TL(rr), BR(rr), Col(Rgb(0x33A6FF, 0.16f), 1.0f), 12.0f * dp);
                else if (over) dl->AddRectFilled(TL(rr), BR(rr), Col(t.controlHover, 1.0f), 12.0f * dp);
                const ImVec2 rc(rr.x + 22.0f * dp, cy);
                if (sel) dl->AddCircle(rc, 7.0f * dp, Col(t.accent, 1.0f), 0, 6.0f * dp);
                else dl->AddCircle(rc, 9.0f * dp, Col(Rgb(0x6B7380), 1.0f), 0, 2.0f * dp);
                TextMid(dl, KitText::Label, rr.x + 44.0f * dp, cy, fg, row.text);
                if (row.option < (int)c.optionDetails.size()) {
                    const std::string& d = c.optionDetails[row.option];
                    TextMid(dl, KitText::Small, rr.Right() - 12.0f * dp - TextWidth(KitText::Small, d), cy,
                            Col(t.textFaint, 1.0f), d);
                }
                if (pressKey_ != "@drag" && PressedIn(key, rr, c.enabled)) {
                    presses.push_back(Press{c.id, row.option});
                    sheet_ = Sheet::None;
                }
                continue;
            }
            if (over && c.enabled) dl->AddRectFilled(TL(rr), BR(rr), Col(t.controlHover, 1.0f), 12.0f * dp);
            float x = rr.x + 12.0f * dp;
            const Glyph g = c.kind == ControlKind::Menu && c.icon == Glyph::None ? Glyph::ChevronDown : c.icon;
            if (g != Glyph::None) Icon(dl, g, ImVec2(x + 10.0f * dp, cy), dp, fg, 20.0f * dp);
            x += 32.0f * dp;
            TextMid(dl, KitText::Label, x, cy, fg, c.label);
            float right = rr.Right() - 12.0f * dp;
            if (c.kind == ControlKind::Stepper) {
                // - value +
                const float bs = (touch ? 40.0f : 30.0f) * dp;
                const Rect plus{right - bs, cy - bs * 0.5f, bs, bs};
                const float vw = TextWidth(KitText::Label, c.value);
                const Rect minus{plus.x - 8.0f * dp - vw - 8.0f * dp - bs, cy - bs * 0.5f, bs, bs};
                for (int s = 0; s < 2; ++s) {
                    const Rect& b = s == 0 ? minus : plus;
                    // At the end of the range the button is dimmed and does nothing.
                    const bool can = c.enabled && (s == 0 ? c.canDecrease : c.canIncrease);
                    const bool bo = can && g_ptr.valid && b.Contains(g_ptr.x, g_ptr.y);
                    dl->AddRectFilled(TL(b), BR(b), Col(bo ? t.controlPressed : t.control, 1.0f), 8.0f * dp);
                    Icon(dl, s == 0 ? Glyph::Minus : Glyph::Plus, ImVec2(b.x + bs * 0.5f, cy), dp,
                         can ? fg : Col(t.disabledText, 1.0f), 18.0f * dp);
                    if (pressKey_ != "@drag" && PressedIn(key + (s == 0 ? "-" : "+"), b, can))
                        presses.push_back(Press{c.id, s == 0 ? -1 : 1});
                }
                TextMid(dl, KitText::Label, minus.Right() + 8.0f * dp, cy, Col(t.textSubtle, 1.0f), c.value);
                continue;
            }
            if (c.kind == ControlKind::Toggle) {
                // A small switch.
                const float sw = 36.0f * dp, sh = 20.0f * dp;
                const Rect s{right - sw, cy - sh * 0.5f, sw, sh};
                dl->AddRectFilled(TL(s), BR(s), Col(c.on ? t.accent : Rgb(0xFFFFFF, 0.18f), 1.0f), sh * 0.5f);
                const float kx = c.on ? s.Right() - sh * 0.5f : s.x + sh * 0.5f;
                dl->AddCircleFilled(ImVec2(kx, cy), sh * 0.5f - 3.0f * dp, Col(t.text, 1.0f));
                right = s.x - 12.0f * dp;
            } else if (c.kind == ControlKind::Menu) {
                Icon(dl, Glyph::ChevronDown, ImVec2(right - 9.0f * dp, cy), dp, Col(t.textMuted, 1.0f), 18.0f * dp);
                right -= 26.0f * dp;
                if (!c.value.empty()) {
                    const float vw = TextWidth(KitText::Label, c.value);
                    TextMid(dl, KitText::Label, right - vw, cy, Col(t.textSubtle, 1.0f), c.value);
                    right -= vw + 12.0f * dp;
                }
            }
            if (!c.keyHint.empty() && !touch) {
                const float kw = TextWidth(KitText::Small, c.keyHint);
                TextMid(dl, KitText::Small, right - kw, cy, Col(t.textMuted, 1.0f), c.keyHint);
            }
            if (pressKey_ != "@drag" && PressedIn(key, rr, c.enabled)) {
                if (c.kind == ControlKind::Menu) {
                    sheet_ = Sheet::Menu;
                    menuId_ = c.id;
                    sheetScroll_ = 0.0f;
                } else if (c.kind == ControlKind::ModeSwitch) {
                    presses.push_back(Press{c.id, c.on ? 0 : 1});
                    sheet_ = Sheet::None;
                } else {
                    presses.push_back(Press{c.id, -1});
                    // A toggle stays open (you see it flip); anything else closes it.
                    if (c.kind != ControlKind::Toggle && c.id != kHelpId) sheet_ = Sheet::None;
                }
            }
        }
    }
    dl->PopClipRect();
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (g_ptr.released && pressKey_ == "@drag") pressKey_.clear();
}

}  // namespace dxr::ui
