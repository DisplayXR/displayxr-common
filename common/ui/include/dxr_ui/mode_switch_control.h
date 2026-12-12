// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The 2D | 3D segmented switch as a kit control, wired to dxr::ModeSwitch
 *         (displayxr::ui_layout, header-only).
 *
 * The switch never requests a rendering mode itself. A press comes back as a Press
 * {id, option 0 = 2D / 1 = 3D}; the app raises the SAME request its Ctrl+Shift+2 / +1
 * keys raise (mode_keys.h: dxr::ApplyModeKey(state, To2D / To3D), or its own
 * equivalent), so every 2D/3D change still goes through the app's dxr::ModeSwitch and
 * keeps the eased glide. ModeSwitchControl() reads the sequencer to show a switch in
 * flight. Under a workspace controller the controller owns the display mode: the switch
 * shows disabled, with a tooltip saying so.
 */
#pragma once

#include "dxr_ui/layout.h"
#include "../../../mode_switch.h"  // displayxr-common/common: dxr::ModeSwitch (header-only)

#include <string>

namespace dxr::ui {

constexpr const char* kModeSwitchId = "mode";

//! What a press on the switch asks for.
enum class ModeRequest { None, To2D, To3D };

inline ModeRequest ModeRequestFor(const Press& p) {
    if (p.id != kModeSwitchId) return ModeRequest::None;
    return p.option == 0 ? ModeRequest::To2D : p.option == 1 ? ModeRequest::To3D : ModeRequest::None;
}

//! The switch for this frame. `have3D`: the display has a 3D mode (false hides it);
//! `is3D`: the mode in force; `lockedByWorkspace`: a workspace controller owns the mode;
//! `sequencer`: the app's dxr::ModeSwitch (may be null) -- while a switch is in flight
//! the segment shows the target. `chordHint`: the key that toggles ("Ctrl+Shift+3", or
//! "Control+Shift+3" on macOS).
inline Control ModeSwitchControl(bool have3D, bool is3D, bool lockedByWorkspace, const dxr::ModeSwitch* sequencer,
                                 const std::string& chordHint = "Ctrl+Shift+3") {
    Control c;
    c.id = kModeSwitchId;
    c.kind = ControlKind::ModeSwitch;
    c.label = "2D / 3D";
    c.priority = 1;
    c.visible = have3D;
    c.on = is3D;
    c.busy = sequencer != nullptr && sequencer->active();
    c.enabled = !lockedByWorkspace;
    c.keyHint = chordHint;
    c.tooltip = lockedByWorkspace ? "The workspace sets 2D / 3D" : is3D ? "Showing in 3D" : "Showing in 2D";
    return c;
}

}  // namespace dxr::ui
