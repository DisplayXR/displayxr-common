// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Contract test for dxr::ResolveModeKey / ApplyModeKey (mode_keys.h):
 *         Ctrl+Shift+3/2/1 = toggle / 2D / 3D, bare V / 0 / 1 retired.
 */

#include <cstdio>

#include "mode_keys.h"

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                       \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

using dxr::ModeKeyAction;
using dxr::ModeKeyEvent;
using dxr::ResolveModeKey;

static ModeKeyEvent Chord(int digit)
{
    ModeKeyEvent e;
    e.ctrl = true;
    e.shift = true;
    e.digit = digit;
    return e;
}

static ModeKeyEvent Bare(int digit, bool v = false)
{
    ModeKeyEvent e;
    e.digit = digit;
    e.isV = v;
    return e;
}

static void TestChord()
{
    CHECK(ResolveModeKey(Chord(3), false) == ModeKeyAction::Toggle);
    CHECK(ResolveModeKey(Chord(2), false) == ModeKeyAction::To2D);
    CHECK(ResolveModeKey(Chord(1), false) == ModeKeyAction::To3D);
    CHECK(ResolveModeKey(Chord(4), false) == ModeKeyAction::None); // conversion, not ours
    CHECK(ResolveModeKey(Chord(0), false) == ModeKeyAction::None);

    ModeKeyEvent e = Chord(3);
    e.repeat = true;
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None); // a held chord never flickers
    e = Chord(3);
    e.alt = true;
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
    e = Chord(3);
    e.meta = true; // Command / Windows key is never the chord's modifier
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
    e = Chord(3);
    e.shift = false; // Ctrl+3 alone
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
    e = Chord(3);
    e.ctrl = false; // Shift+3 types '#'
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
}

static void TestBareKeysRetired()
{
    CHECK(ResolveModeKey(Bare(0), false) == ModeKeyAction::None);
    CHECK(ResolveModeKey(Bare(1), false) == ModeKeyAction::None);
    CHECK(ResolveModeKey(Bare(3), false) == ModeKeyAction::None);
    CHECK(ResolveModeKey(Bare(-1, true), false) == ModeKeyAction::Hint);
    ModeKeyEvent e = Bare(-1, true);
    e.repeat = true;
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
    e = Bare(-1, true);
    e.ctrl = true; // Ctrl+V is paste, not a mode key
    CHECK(ResolveModeKey(e, false) == ModeKeyAction::None);
}

static void TestLegacyBareV()
{
    CHECK(ResolveModeKey(Bare(-1, true), true) == ModeKeyAction::Toggle);
    CHECK(ResolveModeKey(Bare(0), true) == ModeKeyAction::None); // legacy keeps V only
    CHECK(ResolveModeKey(Bare(1), true) == ModeKeyAction::None);
    CHECK(ResolveModeKey(Chord(3), true) == ModeKeyAction::None); // the setting picks ONE binding
    ModeKeyEvent e = Bare(-1, true);
    e.ctrl = true;
    CHECK(ResolveModeKey(e, true) == ModeKeyAction::None);
}

static void TestApply()
{
    InputState st;
    st.renderingModeCount = 2;
    CHECK(dxr::ApplyModeKey(st, ModeKeyAction::Toggle) && st.cycleRenderingModeRequested);
    CHECK(dxr::ApplyModeKey(st, ModeKeyAction::To2D) && st.absoluteRenderingModeRequested == 0);
    CHECK(dxr::ApplyModeKey(st, ModeKeyAction::To3D) && st.absoluteRenderingModeRequested == 1);
    CHECK(dxr::ApplyModeKey(st, ModeKeyAction::Hint) && st.modeKeyHintRequested);
    CHECK(!dxr::ApplyModeKey(st, ModeKeyAction::None));

    InputState one;
    one.renderingModeCount = 1; // a 2D-only display: 3D is consumed but inert
    CHECK(dxr::ApplyModeKey(one, ModeKeyAction::To3D) && one.absoluteRenderingModeRequested == -1);
}

int main()
{
    TestChord();
    TestBareKeysRetired();
    TestLegacyBareV();
    TestApply();
    if (g_failures) {
        std::fprintf(stderr, "mode_keys_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("mode_keys_test: OK\n");
    return 0;
}
