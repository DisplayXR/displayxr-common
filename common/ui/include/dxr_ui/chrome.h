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

    //! See-through mode: the bars give way to a mini dock on the model's corner.
    bool seeThrough = false;
    Rect seeThroughAnchor;           //!< the model's silhouette bounds, HUD pixels (may be empty)
    std::vector<Control> mini;       //!< the mini dock's controls; the first is the chip at rest

    std::vector<std::string> info;   //!< an info panel's lines (top left); empty: none
    std::string toast;               //!< a transient message chip above the dock; empty: none
    float toastAlpha = 1.0f;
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

    //! Render thread (or between frames): sheets.
    void ShowHelp(bool show);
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
    void DrawMini(const ChromeFrame& f, float alpha, std::vector<Press>& presses);
    void DrawSheet(const ChromeFrame& f, std::vector<Press>& presses);
    void DrawTooltip(const ChromeFrame& f);
    bool PressedIn(const std::string& key, const Rect& r, bool enabled);

    ChromeLayout layout_;
    MiniDockLayout mini_;
    AutoHide autoHide_;
    std::atomic<double> poke_{-1.0};
    Sheet sheet_ = Sheet::None;
    std::string menuId_;          // the Menu control whose list is open
    Rect sheetAnchor_;
    Rect sheetRect_;
    bool sheetBottom_ = false;
    float sheetScroll_ = 0.0f;
    std::string pressKey_;        // the control a press started on ("" none)
    std::string hoverKey_;        // the control the pointer rests on
    double hoverSince_ = 0.0;
    Rect hoverRect_;
    std::string hoverTip_;
    bool hoverAbove_ = true;
    bool pointerWasDown_ = false;
    float alpha_ = 1.0f;

    mutable std::mutex hitMutex_;
    std::vector<Rect> hitRects_;
    bool hitAll_ = false;
};

}  // namespace dxr::ui
