// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
#include "dxr_ui/layout.h"

#include <algorithm>
#include <cmath>

namespace dxr::ui {

namespace {

float Measure(const MeasureFn& m, const std::string& text, float fontPx) {
    if (text.empty()) return 0.0f;
    return m ? m(text, fontPx) : ApproxTextWidth(text, fontPx);
}

bool Folds(const Control& c) { return c.priority > 1 && c.kind != ControlKind::ModeSwitch; }

// Compact folds a menu before a plain button: a menu needs its text to mean anything.
int EffectivePriority(const Control& c, SizeClass cls) {
    return c.priority + (cls == SizeClass::Compact && c.kind == ControlKind::Menu ? 2 : 0);
}

// The highest effective priority number among `items` passing `pred`, the later one on a
// tie (declared order is the app's order of importance within a priority). -1: none.
template <typename Pred>
int PickLowest(const std::vector<int>& items, const std::vector<Control>& cs, SizeClass cls, Pred pred) {
    int best = -1, bestPrio = -1;
    for (int k = 0; k < (int)items.size(); ++k) {
        const Control& c = cs[items[k]];
        if (!pred(k, c)) continue;
        const int p = EffectivePriority(c, cls);
        if (p >= bestPrio) {
            bestPrio = p;
            best = k;
        }
    }
    return best;
}

struct RowFit {
    std::vector<int> items;        // spec indices, in order
    std::vector<char> label;       // parallel to items
    std::vector<int> folded;
};

// Widths of a row of controls: items, gaps and dividers, no padding.
float RowWidth(const std::vector<Control>& cs, const RowFit& r, float btn, float dp, bool compact,
               const MeasureFn& m, const Theme& t) {
    float w = 0.0f;
    for (size_t k = 0; k < r.items.size(); ++k) {
        const Control& c = cs[r.items[k]];
        if (k > 0) {
            w += t.gap * dp;
            if (c.separatorBefore) w += (1.0f + 2.0f * t.separatorInset) * dp;
        }
        w += ControlWidth(c, r.label[k] != 0, btn, dp, compact, m, t);
    }
    return w;
}

// Folds `r` until it is at most `cap` controls and fits `avail` pixels, with `extra`
// pixels of fixed content beside it (padding, More). `moreW` is added once something
// folded (the More button that then appears). Labels drop before controls fold.
void FitRow(const std::vector<Control>& cs, RowFit& r, size_t cap, float avail, float extra, float moreW, float btn,
            float dp, SizeClass cls, const MeasureFn& m, const Theme& t) {
    const bool compact = cls == SizeClass::Compact;
    for (int guard = 0; guard < 256; ++guard) {
        const float w = RowWidth(cs, r, btn, dp, compact, m, t) + extra + (r.folded.empty() ? 0.0f : moreW);
        const bool tooMany = r.items.size() > cap;
        const bool tooWide = w > avail + 0.01f;
        if (!tooMany && !tooWide) return;
        if (tooWide && !tooMany) {
            // A label first: the lowest-priority labelled button or toggle.
            const int k = PickLowest(r.items, cs, cls, [&](int kk, const Control& c) {
                return r.label[kk] && (c.kind == ControlKind::Button || c.kind == ControlKind::Toggle) &&
                       c.icon != Glyph::None;
            });
            if (k >= 0) {
                r.label[k] = 0;
                continue;
            }
        }
        const int k = PickLowest(r.items, cs, cls, [&](int, const Control& c) { return Folds(c); });
        if (k < 0) return;  // only what never folds is left: it overflows rather than vanish
        r.folded.push_back(r.items[k]);
        r.items.erase(r.items.begin() + k);
        r.label.erase(r.label.begin() + k);
    }
}

// Lays a fitted row out left to right from x at height `btn` centred on `cy`.
void PlaceRow(const std::vector<Control>& cs, const RowFit& r, float x, float cy, float btn, float dp, bool compact,
              const MeasureFn& m, const Theme& t, std::vector<PlacedControl>& out, std::vector<Rect>& seps,
              float spread = 0.0f) {
    for (size_t k = 0; k < r.items.size(); ++k) {
        const Control& c = cs[r.items[k]];
        if (k > 0) {
            x += t.gap * dp + spread;
            if (c.separatorBefore) {
                x += t.separatorInset * dp;
                const float sh = btn * 0.64f;
                seps.push_back(Rect{x, cy - sh * 0.5f, 1.0f * dp, sh});
                x += (1.0f + t.separatorInset) * dp;
            }
        }
        const float w = ControlWidth(c, r.label[k] != 0, btn, dp, compact, m, t);
        const float h = c.kind == ControlKind::ModeSwitch ? btn : btn;
        PlacedControl p;
        p.index = r.items[k];
        p.rect = Rect{x, cy - h * 0.5f, w, h};
        p.label = r.label[k] != 0;
        out.push_back(p);
        x += w;
    }
}

// Which controls are labelled to begin with, per class (the proposal's table):
// Expanded every labelled control; Medium only menus (their value is the point) --
// the 2D / 3D switch is text and always "labelled"; Compact none.
bool StartsLabelled(const Control& c, SizeClass cls) {
    if (c.kind == ControlKind::ModeSwitch) return true;
    if (c.iconOnly && c.icon != Glyph::None) return false;
    if (c.icon == Glyph::None) return true;  // text-only: the label is all it has
    if (cls == SizeClass::Expanded) return !c.label.empty();
    if (cls == SizeClass::Medium) return c.kind == ControlKind::Menu;
    return false;
}

RowFit StartRow(const std::vector<Control>& cs, SizeClass cls) {
    RowFit r;
    for (int i = 0; i < (int)cs.size(); ++i) {
        if (!cs[i].visible) continue;
        r.items.push_back(i);
        r.label.push_back(StartsLabelled(cs[i], cls) ? 1 : 0);
    }
    return r;
}

// The rail's column: each control is one button tall (the 2D | 3D switch two), with
// gaps and horizontal dividers. No padding.
float ItemHeight(const Control& c, float btn, float dp) {
    return c.kind == ControlKind::ModeSwitch ? RailModeSwitchHeight(btn, dp) : btn;
}
float ColumnLength(const std::vector<Control>& cs, const RowFit& r, float btn, float dp, const Theme& t) {
    float h = 0.0f;
    for (size_t k = 0; k < r.items.size(); ++k) {
        const Control& c = cs[r.items[k]];
        if (k > 0) {
            h += t.gap * dp;
            if (c.separatorBefore) h += (1.0f + 2.0f * t.separatorInset) * dp;
        }
        h += ItemHeight(c, btn, dp);
    }
    return h;
}

}  // namespace

float RailModeSwitchHeight(float btn, float dp) { return 2.0f * btn + 6.0f * dp; }

float ApproxTextWidth(const std::string& text, float fontPx) {
    // Inter SemiBold averages ~0.56 em per character over UI words; count UTF-8 lead
    // bytes only. Deliberately a little generous so headless layouts err on folding.
    size_t n = 0;
    for (unsigned char ch : text)
        if ((ch & 0xC0) != 0x80) ++n;
    return (float)n * fontPx * 0.58f;
}

float ControlButtonDp(bool touch, bool dock, const Theme& t) {
    if (dock) return touch ? t.dockButtonTouch : t.dockButton;
    return touch ? t.buttonTouch : t.button;
}

float ControlWidth(const Control& c, bool label, float btn, float dp, bool compact, const MeasureFn& m,
                   const Theme& t) {
    const float labelPx = t.textLabel * dp;
    switch (c.kind) {
        case ControlKind::ModeSwitch: {
            const float pad = (compact ? 12.0f : t.segmentPadding) * dp;
            const float seg = 2.0f * pad + std::max(Measure(m, "2D", labelPx), Measure(m, "3D", labelPx));
            return 2.0f * 3.0f * dp + 2.0f * seg;
        }
        case ControlKind::Menu: {
            if (!label && c.icon != Glyph::None) return btn;
            const std::string& v = c.value.empty() ? c.label : c.value;
            float w = t.labelPadding * dp + Measure(m, v, labelPx);
            if (!c.detail.empty()) w += t.iconLabelGap * dp + Measure(m, c.detail, t.textSmall * dp);
            w += t.iconLabelGap * dp + 18.0f * dp + 12.0f * dp;  // the chevron and its side
            return std::max(w, btn);
        }
        case ControlKind::Stepper:
            return std::max(btn, 2.0f * btn + Measure(m, c.value, labelPx) + 2.0f * t.gap * dp);
        case ControlKind::Button:
        case ControlKind::Toggle:
            break;
    }
    if (!label || c.label.empty()) return btn;
    float w = Measure(m, c.label, labelPx) + t.labelPadding * dp;
    w += c.icon != Glyph::None ? (12.0f + 20.0f + t.iconLabelGap) * dp : t.labelPadding * dp;
    return std::max(w, btn);
}

std::vector<Rect> ChromeLayout::HitRects() const {
    std::vector<Rect> r;
    if (hasTopBar) r.push_back(topBar);
    if (hasDock && !merged) r.push_back(dock);
    return r;
}

Rect ChromeLayout::ContentArea() const {
    float top = safeArea.y, bottom = safeArea.Bottom(), right = safeArea.Right();
    if (hasTopBar && !merged) top = std::max(top, topBar.Bottom());
    if (hasTopBar && merged) bottom = std::min(bottom, topBar.y);
    if (hasDock && !merged) {
        if (rail) right = std::min(right, dock.x);
        else bottom = std::min(bottom, dock.y);
    }
    return Rect{safeArea.x, top, std::max(0.0f, right - safeArea.x), std::max(0.0f, bottom - top)};
}

ChromeLayout LayoutChrome(const ChromeSpec& spec, const MeasureFn& m, const Theme& t) {
    ChromeLayout L;
    const float dp = spec.pxPerDp > 0.0f ? spec.pxPerDp : 1.0f;
    L.dp = dp;
    L.safeArea = Rect{spec.safe.left, spec.safe.top, spec.width - spec.safe.left - spec.safe.right,
                      spec.height - spec.safe.top - spec.safe.bottom};
    if (L.safeArea.w <= 0.0f || L.safeArea.h <= 0.0f) return L;
    L.cls = Classify(L.safeArea.w / dp, L.safeArea.h / dp, t);
    const SizeClass cls = L.cls.width;
    const bool compact = cls == SizeClass::Compact;
    const float margin = (compact ? t.marginCompact : t.marginWide) * dp;
    const float x0 = L.safeArea.x + margin, x1 = L.safeArea.Right() - margin;
    const float pad = t.barPadding * dp;
    const float topBtn = ControlButtonDp(spec.touch, false, t) * dp;
    const float dockBtn = ControlButtonDp(spec.touch, true, t) * dp;
    const float labelPx = t.textLabel * dp;

    // The rail: landscape (wider than tall) puts the dock on the right edge, so it never
    // covers the bottom of a model standing in front of the glass. It also replaces the
    // merged bar -- with the bottom band free, a short landscape window needs no merging.
    L.rail = spec.showDock && (spec.dockPlacement == DockPlacement::Rail ||
                               (spec.dockPlacement == DockPlacement::Auto && L.safeArea.w > L.safeArea.h));
    L.merged = L.cls.shortHeight && spec.showTopBar && spec.showDock && !L.rail;

    // ---------------- The top bar (or, merged, the one bottom bar) ----------------
    if (spec.showTopBar) {
        const float btn = L.merged ? dockBtn : topBtn;
        const float barH = std::max(52.0f * dp, btn + (L.merged ? 2.0f * pad : 4.0f * dp));
        const float barY = L.merged ? L.safeArea.Bottom() - margin - barH : L.safeArea.y + margin;
        L.hasTopBar = true;
        L.topBar = Rect{x0, barY, x1 - x0, barH};
        const float cy = barY + barH * 0.5f;
        const float inner0 = x0 + pad * (L.merged ? 1.0f : 0.67f), inner1 = x1 - pad * (L.merged ? 1.0f : 0.67f);

        // Back: labelled on Medium / Expanded (unmerged), an icon on Compact.
        bool backLabel = spec.showBack && !compact && !L.merged && !spec.backLabel.empty();
        // Top actions: Compact none, Medium priority 1 only, Expanded all -- unless merged,
        // where they go to More (the bar belongs to the dock's controls).
        RowFit topRow = StartRow(spec.top, cls);
        for (size_t k = 0; k < topRow.items.size();) {
            const Control& c = spec.top[topRow.items[k]];
            const bool keep = !L.merged && (cls == SizeClass::Expanded || (cls == SizeClass::Medium && c.priority <= 1));
            topRow.label[k] = keep && cls == SizeClass::Expanded && !c.iconOnly && !c.label.empty();
            if (!keep) {
                topRow.folded.push_back(topRow.items[k]);
                topRow.items.erase(topRow.items.begin() + k);
                topRow.label.erase(topRow.label.begin() + k);
            } else {
                ++k;
            }
        }

        // The dock's row, when merged into this bar.
        RowFit dockRow;
        if (L.merged) dockRow = StartRow(spec.dock, cls);

        const float backW = [&] {
            if (!spec.showBack) return 0.0f;
            if (!backLabel) return btn;
            return (12.0f + 20.0f + t.iconLabelGap) * dp + Measure(m, spec.backLabel, labelPx) + 12.0f * dp;
        }();
        const float dividerW = backLabel ? (1.0f + 2.0f * 6.0f) * dp : 0.0f;
        const float minTitle = t.minTitle * dp;

        // Fit: the More button is always there when the app has More rows or anything folds.
        auto moreShown = [&] {
            return spec.moreHasItems || !topRow.folded.empty() || !dockRow.folded.empty();
        };
        for (int guard = 0; guard < 64; ++guard) {
            const float bw = spec.showBack ? (backLabel ? backW : btn) : 0.0f;
            const float fixed = bw + (backLabel ? dividerW : 0.0f) + (moreShown() ? btn + t.gap * dp : 0.0f) +
                                t.gap * dp * 2.0f;
            const float avail = (inner1 - inner0) - fixed - minTitle;
            float used = 0.0f;
            if (!topRow.items.empty()) used += RowWidth(spec.top, topRow, btn, dp, compact, m, t) + t.gap * dp;
            if (L.merged && !dockRow.items.empty())
                used += RowWidth(spec.dock, dockRow, btn, dp, compact, m, t) + t.gap * dp;
            if (used <= avail + 0.01f && (!L.merged || dockRow.items.size() <= (compact ? 4u : 6u))) break;
            // Give way in this order: the back label, top-bar labels, top-bar actions,
            // then the merged dock row (labels, then controls).
            if (backLabel) {
                backLabel = false;
                continue;
            }
            bool changed = false;
            for (int k = (int)topRow.items.size() - 1; k >= 0 && !changed; --k)
                if (topRow.label[k]) topRow.label[k] = 0, changed = true;
            if (changed) continue;
            if (!topRow.items.empty()) {
                const int k = PickLowest(topRow.items, spec.top, cls, [](int, const Control&) { return true; });
                topRow.folded.push_back(topRow.items[k]);
                topRow.items.erase(topRow.items.begin() + k);
                topRow.label.erase(topRow.label.begin() + k);
                continue;
            }
            if (L.merged && !dockRow.items.empty()) {
                const float dockAvail = avail;
                const size_t cap = compact ? 4u : 6u;
                const size_t before = dockRow.items.size() + dockRow.folded.size();
                RowFit trial = dockRow;
                FitRow(spec.dock, trial, cap, dockAvail, 0.0f, 0.0f, btn, dp, cls, m, t);
                (void)before;
                if (trial.items.size() == dockRow.items.size() && trial.label == dockRow.label) break;  // no progress
                dockRow = trial;
                continue;
            }
            break;
        }

        // Place: back, divider, title, top actions / dock row, More.
        float x = inner0;
        if (spec.showBack) {
            L.hasBack = true;
            L.backLabel = backLabel;
            const float bw = backLabel ? backW : btn;
            L.back = Rect{x, cy - btn * 0.5f, bw, btn};
            x += bw;
            if (backLabel) {
                L.backDivider = Rect{x + 6.0f * dp, cy - 12.0f * dp, 1.0f * dp, 24.0f * dp};
                x += dividerW;
            }
            x += t.gap * dp;
        } else {
            x += 6.0f * dp;
        }
        float right = inner1;
        if (moreShown()) {
            L.hasMore = true;
            L.more = Rect{right - btn, cy - btn * 0.5f, btn, btn};
            right -= btn + t.gap * dp;
        }
        if (L.merged && !dockRow.items.empty()) {
            const float w = RowWidth(spec.dock, dockRow, btn, dp, compact, m, t);
            PlaceRow(spec.dock, dockRow, right - w, cy, btn, dp, compact, m, t, L.dockItems, L.separators);
            right -= w + t.gap * dp;
        }
        if (!topRow.items.empty()) {
            const float w = RowWidth(spec.top, topRow, btn, dp, compact, m, t);
            PlaceRow(spec.top, topRow, right - w, cy, btn, dp, compact, m, t, L.top, L.separators);
            right -= w + t.gap * dp;
        }
        const float titleH = std::ceil(t.textTitle * dp * 1.4f);
        // The title fills what is left -- or, when only the controls that never fold fit
        // (a tiny short window), it gives way entirely rather than show a sliver.
        if (right - x + 0.01f >= minTitle) L.title = Rect{x, cy - titleH * 0.5f, right - x, titleH};
        L.foldedTop = topRow.folded;
        L.foldedDock = dockRow.folded;
        if (L.merged) {
            L.hasDock = !L.dockItems.empty();
            L.dock = L.topBar;
        }
    }

    // ---------------- The rail (landscape) ----------------
    if (spec.showDock && L.rail) {
        RowFit col = StartRow(spec.dock, cls);
        // Icon-first: nothing is labelled, and a control with no icon (it is only text)
        // cannot sit on a rail -- it lives in More.
        for (size_t k = 0; k < col.items.size();) {
            const Control& c = spec.dock[col.items[k]];
            col.label[k] = 0;
            if (c.icon == Glyph::None && c.kind != ControlKind::ModeSwitch && Folds(c)) {
                col.folded.push_back(col.items[k]);
                col.items.erase(col.items.begin() + k);
                col.label.erase(col.label.begin() + k);
            } else {
                ++k;
            }
        }
        if (!col.items.empty() || !col.folded.empty()) {
            const float railW = dockBtn + 2.0f * pad;
            const float top = (L.hasTopBar ? L.topBar.Bottom() + t.railGap * dp : L.safeArea.y + margin);
            const float bottom = L.safeArea.Bottom() - margin;
            const float avail = bottom - top;
            const float moreH = dockBtn + t.gap * dp;
            // Fold by priority until the column fits its height (and at most 6 controls,
            // the Medium dock's cap): lowest priority first, priority 1 never.
            for (int guard = 0; guard < 64; ++guard) {
                const float len = ColumnLength(spec.dock, col, dockBtn, dp, t) + 2.0f * pad +
                                  (col.folded.empty() ? 0.0f : moreH);
                if (len <= avail + 0.01f && col.items.size() <= 6u) break;
                const int k = PickLowest(col.items, spec.dock, cls, [&](int, const Control& c) { return Folds(c); });
                if (k < 0) break;  // only what never folds is left: it overflows rather than vanish
                col.folded.push_back(col.items[k]);
                col.items.erase(col.items.begin() + k);
                col.label.erase(col.label.begin() + k);
            }
            const float content = ColumnLength(spec.dock, col, dockBtn, dp, t) +
                                  (col.folded.empty() ? 0.0f : (col.items.empty() ? dockBtn : moreH));
            const float h = content + 2.0f * pad;
            // Vertically centred on the safe area, but never up under the top bar.
            float y = std::round(L.safeArea.y + (L.safeArea.h - h) * 0.5f);
            y = std::max(top, std::min(y, bottom - h));
            const float x = L.safeArea.Right() - margin - railW;
            L.hasDock = true;
            L.dock = Rect{x, y, railW, h};
            const float cx = x + railW * 0.5f;
            float yy = y + pad;
            for (size_t k = 0; k < col.items.size(); ++k) {
                const Control& c = spec.dock[col.items[k]];
                if (k > 0) {
                    yy += t.gap * dp;
                    if (c.separatorBefore) {
                        yy += t.separatorInset * dp;
                        const float sw = dockBtn * 0.64f;
                        L.separators.push_back(Rect{cx - sw * 0.5f, yy, sw, 1.0f * dp});
                        yy += (1.0f + t.separatorInset) * dp;
                    }
                }
                const float ih = ItemHeight(c, dockBtn, dp);
                PlacedControl p;
                p.index = col.items[k];
                p.rect = Rect{x + pad, yy, dockBtn, ih};
                p.label = false;
                L.dockItems.push_back(p);
                yy += ih;
            }
            if (!col.folded.empty()) {
                L.hasDockMore = true;
                L.dockMore = Rect{x + pad, L.dock.Bottom() - pad - dockBtn, dockBtn, dockBtn};
            }
            L.foldedDock = col.folded;
        }
    }

    // ---------------- The dock ----------------
    if (spec.showDock && !L.merged && !L.rail) {
        RowFit row = StartRow(spec.dock, cls);
        if (!row.items.empty()) {
            const size_t cap = compact ? 4u : cls == SizeClass::Medium ? 6u : 64u;
            const float dockH = dockBtn + 2.0f * pad;
            const float avail = x1 - x0;
            const float moreW = dockBtn + t.gap * dp;
            FitRow(spec.dock, row, cap, avail, 2.0f * pad, moreW, dockBtn, dp, cls, m, t);
            L.hasDock = true;
            L.dockFullWidth = compact;
            const float bottom = L.safeArea.Bottom() - (compact ? margin : t.dockBottomWide * dp);
            const float content = RowWidth(spec.dock, row, dockBtn, dp, compact, m, t) +
                                  (row.folded.empty() ? 0.0f : moreW);
            const float w = compact ? avail : std::min(avail, content + 2.0f * pad);
            const float x = compact ? x0 : std::round(L.safeArea.x + (L.safeArea.w - w) * 0.5f);
            L.dock = Rect{x, bottom - dockH, w, dockH};
            const float cy = L.dock.y + dockH * 0.5f;
            // Compact spreads the controls over the bar (space-between); otherwise packed.
            const int gaps = (int)row.items.size() - 1 + (row.folded.empty() ? 0 : 1);
            const float spread = compact && gaps > 0 ? std::max(0.0f, (w - 2.0f * pad - content) / (float)gaps) : 0.0f;
            PlaceRow(spec.dock, row, x + pad, cy, dockBtn, dp, compact, m, t, L.dockItems, L.separators, spread);
            if (!row.folded.empty()) {
                L.hasDockMore = true;
                L.dockMore = Rect{L.dock.Right() - pad - dockBtn, cy - dockBtn * 0.5f, dockBtn, dockBtn};
            }
            L.foldedDock = row.folded;
        }
    }
    return L;
}


Rect LayoutSheet(float width, float height, float dp, const Insets& safe, bool touch, const Rect& anchor,
                 float contentHeight, bool* bottomSheet, const Theme& t, bool leftOfAnchor) {
    if (dp <= 0.0f) dp = 1.0f;
    const Rect area{safe.left, safe.top, width - safe.left - safe.right, height - safe.top - safe.bottom};
    const WindowClass cls = Classify(area.w / dp, area.h / dp, t);
    if (leftOfAnchor && !anchor.Empty()) {
        // From the rail: a popover to its left, centred on the button that opened it.
        if (bottomSheet) *bottomSheet = false;
        const float margin = t.marginCompact * dp;
        const float w = std::min(t.popoverWidth * dp, std::max(0.0f, anchor.x - margin - area.x - margin));
        const float h = std::min(contentHeight, area.h - 2.0f * margin);
        float x = anchor.x - margin - w;
        x = std::max(area.x + margin, x);
        float y = anchor.y + anchor.h * 0.5f - h * 0.5f;
        y = std::max(area.y + margin, std::min(y, area.Bottom() - margin - h));
        return Rect{std::round(x), std::round(y), w, h};
    }
    const bool bottom = touch && (cls.width == SizeClass::Compact || cls.shortHeight);
    if (bottomSheet) *bottomSheet = bottom;
    if (bottom) {
        // Across the full width, from the bottom edge (it covers the nav bar's inset and
        // pads its content by it).
        const float h = std::min(contentHeight + safe.bottom, (area.h + safe.top) * 0.85f);
        return Rect{0.0f, height - h, width, h};
    }
    const float margin = t.marginCompact * dp;
    const float w = std::min(t.popoverWidth * dp, area.w - 2.0f * margin);
    const float maxH = area.h - 2.0f * margin;
    const float h = std::min(contentHeight, maxH);
    float x = anchor.Empty() ? area.Right() - margin - w : anchor.Right() - w;
    x = std::max(area.x + margin, std::min(x, area.Right() - margin - w));
    float y;
    const bool above = !anchor.Empty() && anchor.y + anchor.h * 0.5f > area.y + area.h * 0.5f;
    if (anchor.Empty()) y = area.y + (area.h - h) * 0.5f;
    else if (above) y = anchor.y - margin - h;
    else y = anchor.Bottom() + margin;
    y = std::max(area.y + margin, std::min(y, area.Bottom() - margin - h));
    return Rect{x, y, w, h};
}

}  // namespace dxr::ui
