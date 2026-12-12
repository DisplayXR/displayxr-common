// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The viewer kit's controls and its layout (displayxr::ui_layout).
 *
 * An app describes its chrome as DATA -- a title, the top bar's actions, the dock's
 * controls, each with an id, an icon, a label, a key hint, a priority and its state --
 * and gets back where everything goes for this window: LayoutChrome() is pure (no
 * ImGui, no graphics, no clock), so the same rules are unit-tested headless
 * (tests/ui/ui_layout_test.cpp) and drawn by chrome.h on every leg.
 *
 * The rules (the proposal's, in code):
 *  - Size in dp, never in window fractions (spec.pxPerDp): a dock button is 44 dp on
 *    desktop and 48 dp on touch whatever the window size.
 *  - When space runs out, fold, never shrink: labels drop first (lowest priority
 *    first), then whole controls move into "More" (lowest priority first; priority 1
 *    never folds). Compact keeps at most 4 dock controls, Medium 6.
 *  - Three size classes (size_class.h); under 480 dp tall the top bar and the dock
 *    merge into one bottom bar.
 *  - Everything stays inside the safe area (spec.safe).
 *
 * The kit draws nothing app-specific: the app owns what each id means.
 */
#pragma once

#include "dxr_ui/glyph.h"
#include "dxr_ui/scale.h"
#include "dxr_ui/size_class.h"
#include "dxr_ui/theme.h"

#include <functional>
#include <string>
#include <vector>

namespace dxr::ui {

struct Rect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    bool Empty() const { return !(w > 0.0f && h > 0.0f); }
    bool Contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    //! Interiors intersect (touching edges do not count).
    bool Overlaps(const Rect& o, float eps = 0.01f) const {
        return x + eps < o.Right() && o.x + eps < Right() && y + eps < o.Bottom() && o.y + eps < Bottom();
    }
    bool Inside(const Rect& o, float eps = 0.01f) const {
        return x + eps >= o.x && y + eps >= o.y && Right() <= o.Right() + eps && Bottom() <= o.Bottom() + eps;
    }
};

enum class ControlKind {
    Button,      //!< does something once (Reset, Open)
    Toggle,      //!< on/off, drawn filled with the accent while on (Auto-rotate)
    Menu,        //!< opens a list to choose from (the animation clip): shows `value`
    ModeSwitch,  //!< the 2D | 3D segmented switch (mode_switch_control.h)
    Stepper,     //!< - value + (exposure); More rows only
};

struct Control {
    std::string id;               //!< what the app gets back when it is pressed
    Glyph icon = Glyph::None;
    std::string label;            //!< "Auto-rotate": shown when there is room, the More row's text
    std::string keyHint;          //!< "M": the tooltip names the key
    std::string tooltip;          //!< state-specific tooltip text; empty = the label
    int priority = 5;             //!< 1 never folds; higher numbers fold first
    ControlKind kind = ControlKind::Button;
    bool on = false;              //!< Toggle: on. ModeSwitch: 3D
    bool enabled = true;          //!< false: drawn dimmed, not pressable (tooltip says why)
    bool visible = true;          //!< false: not shown anywhere this frame
    bool iconOnly = false;        //!< never labelled in the bars (Help)
    bool separatorBefore = false; //!< a divider before it in the dock
    std::string value;            //!< Menu: the choice in force ("Survey"). Stepper: the value
    std::string detail;           //!< Menu: small text after the value ("1 of 3")
    std::vector<std::string> options;        //!< Menu: the list it opens
    std::vector<std::string> optionDetails;  //!< Menu: small text per option ("3.4 s")
    int selected = -1;            //!< Menu: the option in force
    bool busy = false;            //!< ModeSwitch: a switch is in flight (dxr::ModeSwitch::active())
};

//! What a press means. `option`: Menu = the index picked; ModeSwitch = 0 (2D) or 1 (3D);
//! Stepper = -1 or +1; Button / Toggle = -1.
struct Press {
    std::string id;
    int option = -1;
};

//! Measures `text` at `fontPx` in HUD pixels. The ImGui leg measures with the real font;
//! the default (ApproxTextWidth) is a conservative estimate for headless use.
using MeasureFn = std::function<float(const std::string& text, float fontPx)>;
float ApproxTextWidth(const std::string& text, float fontPx);

struct ChromeSpec {
    float width = 0.0f, height = 0.0f;  //!< the HUD (= the window), pixels
    float pxPerDp = 1.0f;
    Insets safe;                        //!< pixels the system covers
    bool touch = false;                 //!< 48 dp targets, bottom sheets
    std::string title;
    bool showBack = true;               //!< the top bar's way back (to the Library)
    std::string backLabel = "Library";
    bool showTopBar = true;
    bool showDock = true;
    std::vector<Control> top;           //!< actions after the title (Open, Help); never "More"
    std::vector<Control> dock;
    //! The app has rows that only ever live in More (see-through, info, ...): the top
    //! bar shows "More" even when nothing folded.
    bool moreHasItems = true;
};

struct PlacedControl {
    int index = -1;      //!< into spec.top / spec.dock
    Rect rect;
    bool label = false;  //!< drawn with its label (else icon only)
};

struct ChromeLayout {
    WindowClass cls;
    float dp = 1.0f;     //!< pixels per dp, as given
    Rect safeArea;       //!< the window minus the insets
    bool merged = false; //!< short window: one bottom bar carries the top bar and the dock

    bool hasTopBar = false;
    Rect topBar;         //!< merged: the one bar
    bool hasBack = false;
    Rect back;
    bool backLabel = false;
    Rect backDivider;    //!< empty unless the back button is labelled
    Rect title;          //!< may be empty when there was no room
    std::vector<PlacedControl> top;
    bool hasMore = false;
    Rect more;           //!< the top bar's (or merged bar's) More

    bool hasDock = false;
    bool dockFullWidth = false;  //!< Compact: a full-width bar, controls spread out
    Rect dock;
    std::vector<PlacedControl> dockItems;  //!< merged: these sit in the one bar
    std::vector<Rect> separators;
    bool hasDockMore = false;
    Rect dockMore;       //!< the dock's own More (Compact / Medium when controls folded)

    std::vector<int> foldedTop;   //!< spec.top indices now in the More sheet, in order
    std::vector<int> foldedDock;  //!< spec.dock indices now in the More sheet, in order

    //! Every rect that takes the pointer (bars, dock). Under a transparent window these
    //! must stay clickable.
    std::vector<Rect> HitRects() const;
};

ChromeLayout LayoutChrome(const ChromeSpec& spec, const MeasureFn& measure = {},
                          const Theme& theme = DefaultTheme());

//! The see-through mini dock: a small pill on the model's bottom-right corner (the
//! click-through region's anchor), inside the window. `expanded` false lays out only the
//! first control (the "3D" chip that stays at rest).
struct MiniDockLayout {
    Rect pill;
    std::vector<PlacedControl> items;  //!< index into the controls passed in
};
MiniDockLayout LayoutMiniDock(float width, float height, float pxPerDp, const Insets& safe, const Rect& anchor,
                              const std::vector<Control>& controls, bool expanded, const MeasureFn& measure = {},
                              const Theme& theme = DefaultTheme());

//! A sheet: on touch in a Compact or short window, a bottom sheet across the width (up
//! to 85 % of the height); elsewhere a popover `popoverWidth` dp wide next to `anchor`
//! (above it when the anchor is in the bottom half, else below), kept inside the safe area.
//! `contentHeight` in pixels; the result may be shorter (the sheet then scrolls).
Rect LayoutSheet(float width, float height, float pxPerDp, const Insets& safe, bool touch, const Rect& anchor,
                 float contentHeight, bool* bottomSheet = nullptr, const Theme& theme = DefaultTheme());

//! Widths, in pixels, the layout uses (exposed for the drawing side and the tests).
float ControlButtonDp(bool touch, bool dock, const Theme& theme = DefaultTheme());
float ControlWidth(const Control& c, bool label, float buttonPx, float pxPerDp, bool compact,
                   const MeasureFn& measure, const Theme& theme = DefaultTheme());

}  // namespace dxr::ui
