// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  The DisplayXR 2D/3D keys: Ctrl+Shift+3 toggles, Ctrl+Shift+2 = 2D,
 *         Ctrl+Shift+1 = 3D. Header-only and platform-neutral.
 *
 * The bare V / 0 / 1 mode keys are retired: they fired whenever someone typed
 * in a DisplayXR window. The chord is matched on the PHYSICAL top-row digit key
 * (scancode, not the character it types), so it is the same key on every
 * keyboard layout, and Ctrl+Shift+4 is reserved for conversion. On macOS the
 * modifier is Control, never Command.
 *
 * Each platform's key handler decodes its own event into a ModeKeyEvent and
 * calls ResolveModeKey() BEFORE its bare-key handlers, then ApplyModeKey() to
 * raise the usual InputState requests (XrSessionUpdateModeSwitch resolves them).
 * The Windows handler (input_handler.cpp) does this; a hand-rolled handler
 * (Linux, macOS, Android) does the same with its own scancodes.
 *
 * A user whose chord setting is "V" (the one legacy option) gets the old bare
 * keys back: set InputState::modeKeysBareV. Otherwise a bare V raises
 * InputState::modeKeyHintRequested for one release, so the app can show
 * kModeChordHint in a toast. Do not route key events typed into a text field
 * through here.
 */

#pragma once

#include "input_state.h"

namespace dxr {

//! Shown once per bare-V press for one release after the chord change.
constexpr const wchar_t* kModeChordHint = L"2D/3D is now Ctrl+Shift+3";
constexpr const char* kModeChordHintUtf8 = "2D/3D is now Ctrl+Shift+3";

struct ModeKeyEvent
{
    bool ctrl = false;   //!< Control (macOS: Control, not Command)
    bool shift = false;
    bool alt = false;    //!< Alt / Option
    bool meta = false;   //!< Windows key / Command: never part of the chord
    int digit = -1;      //!< physical top-row digit key 0-9, -1 = not a digit key (numpad digits are not)
    bool isV = false;    //!< the physical V key
    bool repeat = false; //!< auto-repeat of a held key
};

enum class ModeKeyAction
{
    None,   //!< not a mode key: let the app's other handlers have it
    Toggle, //!< 2D <-> 3D
    To2D,
    To3D,
    Hint,   //!< bare V under the chord: show kModeChordHint (consumed, does nothing else)
};

//! @param bareV  the user's chord setting is "V": bare V toggles, bare 0 / 1 = 2D / 3D.
inline ModeKeyAction ResolveModeKey(const ModeKeyEvent& e, bool bareV)
{
    if (e.repeat) {
        // A held chord must not flicker the panel between 2D and 3D.
        return ModeKeyAction::None;
    }
    const bool noMods = !e.ctrl && !e.shift && !e.alt && !e.meta;
    if (bareV) {
        if (!noMods) return ModeKeyAction::None;
        if (e.isV) return ModeKeyAction::Toggle;
        if (e.digit == 0) return ModeKeyAction::To2D;
        if (e.digit == 1) return ModeKeyAction::To3D;
        return ModeKeyAction::None;
    }
    if (e.ctrl && e.shift && !e.alt && !e.meta) {
        switch (e.digit) {
        case 3: return ModeKeyAction::Toggle;
        case 2: return ModeKeyAction::To2D;
        case 1: return ModeKeyAction::To3D;
        default: return ModeKeyAction::None; // 4 = conversion, owned elsewhere
        }
    }
    if (noMods && e.isV) return ModeKeyAction::Hint;
    return ModeKeyAction::None;
}

//! Raise the InputState request for @p a. Returns true when the key was a mode key.
inline bool ApplyModeKey(InputState& state, ModeKeyAction a)
{
    switch (a) {
    case ModeKeyAction::Toggle: state.cycleRenderingModeRequested = true; return true;
    case ModeKeyAction::To2D: state.absoluteRenderingModeRequested = 0; return true;
    case ModeKeyAction::To3D:
        // The stereo() mode with two modes; inert on a display with one mode.
        if (state.renderingModeCount > 1) state.absoluteRenderingModeRequested = 1;
        return true;
    case ModeKeyAction::Hint: state.modeKeyHintRequested = true; return true;
    case ModeKeyAction::None: break;
    }
    return false;
}

} // namespace dxr
