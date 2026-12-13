// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// dxr::ui::Chrome: the viewer kit's drawing side. Each frame the app hands it a
// ChromeFrame -- the window, its dp scale and insets, the title, its controls as data
// (layout.h), the More-only rows, the shortcut table -- and the kit lays it out
// (LayoutChrome), draws the top bar, the dock, the More sheet / popover, the menu list,
// the help sheet, tooltips naming each key and the toast, and returns what was pressed.
// It draws nothing app-specific.
//
// Drawn with Dear ImGui into the HUD the host already renders (imgui_layer.h): call
// Build() between ImGuiLayer::BeginFrame and RenderToHud. The bars go on ImGui's
// background draw list; sheets are ImGui windows above them.
//
// Input. The host keeps feeding ImGui the pointer (desktop: every move and button;
// touch: ImGuiLayer::PushPointer). Because ImGui runs a frame behind the window's event
// thread, the host decides synchronously whether a pointer-down belongs to the chrome
// with Hit(x, y) -- thread-safe, last frame's rects -- and only then keeps it from
// orbiting the model. Poke() (thread-safe) on every input keeps the chrome up; in 3D it
// fades after 4 s idle (auto_hide.h), in 2D never.
//
// Reserved ids, handled by the kit and also reported: kBackId (the top bar's way back),
// kHelpId (toggles the help sheet). "More" is the kit's own.
#pragma once

#include "dxr_ui/auto_hide.h"
#include "dxr_ui/chip.h"
#include "dxr_ui/layout.h"

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace dxr::ui {

constexpr const char* kBackId = "back";
constexpr const char* kHelpId = "help";

//! One line of the shortcut table: `key` then what it does. An empty key makes `text`
//! a section title.
struct HelpRow {
    std::string key;
    std::string text;
};

struct ChromeFrame {
    ChromeSpec spec;                 //!< the window, the title, the top bar's and the dock's controls
    std::vector<Control> more;       //!< rows that only ever live in More, in order
    std::vector<HelpRow> help;       //!< the shortcut table (kHelpId opens it)
    std::string helpTitle = "Keyboard shortcuts";
    double now = 0.0;                //!< seconds, any monotonic clock
    bool canAutoHide = false;        //!< the display is in 3D: fade after 4 s idle
    bool visible = true;             //!< false: draw nothing (and take no input) this frame

    std::vector<std::string> info;   //!< an info panel's lines (top left); empty: none
    //! An app-timed message in the chip's slot (top centre, below the top bar); empty:
    //! none. The kit-timed way is Chrome::ShowChip(). One slot: the newer of the two shows.
    std::string toast;
    float toastAlpha = 1.0f;
    Glyph toastIcon = Glyph::None;
};

struct ChromeResult {
    std::vector<Press> presses;
    float alpha = 0.0f;       //!< the chrome's opacity this frame
    bool sheetOpen = false;   //!< More, a menu or help is open (holds the chrome up)
    bool drew = false;        //!< anything was drawn: submit the layer
};

class Chrome {
public:
    //! Render thread, inside an ImGui frame.
    ChromeResult Build(const ChromeFrame& frame);

    //! Any thread: does a pointer-down at HUD pixel (x, y) belong to the chrome (last
    //! frame)? True everywhere while a sheet is open (a press outside closes it).
    bool Hit(float x, float y) const;
    //! Any thread: the interactive rects of the last frame (empty while hidden).
    std::vector<Rect> HitRects() const;
    //! Any thread: user input happened (shows the chrome again in 3D).
    void Poke(double now) { poke_.store(now, std::memory_order_relaxed); }

    //! Any thread: the setting chip (chip.h) -- one pill, top centre below the top bar,
    //! naming a setting's new state ("Lighting · Studio"). Replaces any chip showing and
    //! restarts its hold. Drawn even while the chrome is auto-hidden, and never brings
    //! the chrome back; not drawn while the frame is invisible (see-through).
    void ShowChip(Glyph icon, const std::string& text);
    void ClearChip();
    //! Any thread: the platform asks for reduced motion: the chip shows and hides
    //! without fading.
    void SetReducedMotion(bool reduced) { reducedMotion_.store(reduced, std::memory_order_relaxed); }
    //! The chip's rect last frame (empty when none) -- for tests and captures.
    Rect ChipRect() const { return chipRect_; }

    //! Render thread (or between frames): sheets.
    void ShowHelp(bool show);
    //! Opens / closes More from its button (a menu key, a capture). Needs a laid-out frame.
    void ShowMore(bool show);
    bool MoreOpen() const { return sheet_ == Sheet::More; }
    bool HelpOpen() const { return sheet_ == Sheet::Help; }
    bool SheetOpen() const { return sheet_ != Sheet::None; }
    //! Esc / Back: closes the top sheet. True when it did (the key is consumed).
    bool Escape();
    void CloseSheets() { sheet_ = Sheet::None; }

    const ChromeLayout& Layout() const { return layout_; }

private:
    enum class Sheet { None, More, Menu, Help };
    struct Item;  // a drawn, pressable thing this frame

    void DrawBars(const ChromeFrame& f, float alpha, std::vector<Press>& presses);
    void DrawSheet(const ChromeFrame& f, std::vector<Press>& presses);
    void DrawTooltip(const ChromeFrame& f);
    void DrawChip(const ChromeFrame& f, bool& drew);
    bool PressedIn(const std::string& key, const Rect& r, bool enabled);

    ChromeLayout layout_;
    AutoHide autoHide_;
    std::atomic<double> poke_{-1.0};
    Sheet sheet_ = Sheet::None;
    std::string menuId_;          // the Menu control whose list is open
    Rect sheetAnchor_;
    Rect sheetRect_;
    bool sheetBottom_ = false;
    bool sheetFromRail_ = false;  // the open More / menu came from the rail: it opens to its left
    float sheetScroll_ = 0.0f;
    std::string pressKey_;        // the control a press started on ("" none)
    std::string hoverKey_;        // the control the pointer rests on
    double hoverSince_ = 0.0;
    Rect hoverRect_;
    std::string hoverTip_;
    int hoverSide_ = 0;           // the tooltip: 0 above, 1 below, 2 left (the rail)
    bool pointerWasDown_ = false;
    float alpha_ = 1.0f;

    // The setting chip.
    std::mutex chipMutex_;
    bool chipPending_ = false;
    bool chipClear_ = false;
    Glyph chipPendingIcon_ = Glyph::None;
    std::string chipPendingText_;
    Glyph chipIcon_ = Glyph::None;
    std::string chipText_;
    ChipTimer chip_;
    double chipSince_ = -1.0;
    std::string lastToast_;
    double toastSince_ = -1.0;
    std::atomic<bool> reducedMotion_{false};
    Rect chipRect_;

    mutable std::mutex hitMutex_;
    std::vector<Rect> hitRects_;
    bool hitAll_ = false;
};

}  // namespace dxr::ui
