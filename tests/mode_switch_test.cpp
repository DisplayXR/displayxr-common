// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Contract test for the parallax half of dxr::ModeSwitch (mode_switch.h):
 *         a 3D->2D switch glides the viewpoint to the rest pose (parallax 0)
 *         BEFORE the 2D request fires, a 2D->3D switch starts at the rest pose
 *         and eases up, a reversal is clean, duration 0 is instant, and the
 *         parallax stays at 0 while the runtime is in 2D.
 *
 * The ipd half (sequencing, first press, step() routing) is pinned by
 * common_smoke.cpp; this file only adds what parallax changes.
 */

#include <cmath>
#include <cstdio>

#include "mode_switch.h"

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                       \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

static bool Near(float a, float b, float eps = 1e-4f)
{
    return std::fabs(a - b) <= eps;
}

// Modes: 0 = 2D (1 view), 1 = stereo (2 views).
static const uint32_t kVCs[2] = {1, 2};
static const float DT = 0.03f;        // 6 frames span the default 0.18 s ramp
static const float kSteadyIpd = 0.8f; // user-tuned, NOT 1.0
static const float kSteadyPar = 0.6f; // user-tuned, NOT 1.0

// 3D -> 2D: parallax eases down with ipd and reaches 0 on (not after) the fire.
static void TestDownReachesRestBeforeFire()
{
    dxr::ModeSwitch ms;
    uint32_t current = 1;

    dxr::ModeSwitchFrame f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(!f.fire && Near(f.parallax, kSteadyPar) && Near(f.ipd, kSteadyIpd)); // idle 3D: steady verbatim

    f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(!f.fire && f.parallax > 0.0f && f.parallax < kSteadyPar); // a ramp, not a snap

    float prev = f.parallax;
    int fires = 0;
    int frames = 1;
    while (ms.active() && frames < 30) {
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        frames++;
        CHECK(f.parallax <= prev + 1e-5f); // monotonic
        // Same curve as ipd: both are the same fraction of their steady value.
        CHECK(Near(f.parallax / kSteadyPar, f.ipd / kSteadyIpd, 1e-3f));
        prev = f.parallax;
        if (f.fire) {
            fires++;
            CHECK(f.mode == 0);
            CHECK(Near(f.parallax, 0.0f)); // at rest ON the fire frame
            CHECK(Near(f.ipd, 0.0f));
        } else if (ms.active()) {
            // Not at rest early: no dwell before the fire. (The last frame
            // before landing may round to ~0: the dt/duration accumulation.)
            CHECK(f.parallax > 0.0f || frames >= 6);
        }
    }
    CHECK(fires == 1);

    // Between the fire and the mode-changed event the runtime is already 2D:
    // parallax must stay at rest, not pop back to steady.
    for (int i = 0; i < 3; i++) {
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(!f.fire && Near(f.parallax, 0.0f));
    }
    current = 0; // the event lands
    for (int i = 0; i < 3; i++) {
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(!f.fire && Near(f.parallax, 0.0f)); // idle 2D: held at rest
    }
}

// 2D -> 3D: request fires on the first frame, parallax starts at (near) 0 and
// eases up to the user's steady value, never the default 1.
static void TestUpStartsAtRest()
{
    dxr::ModeSwitch ms;
    uint32_t current = 0;

    dxr::ModeSwitchFrame f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(Near(f.parallax, 0.0f)); // idle in 2D = rest pose

    f = ms.step(DT, 1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(f.fire && f.mode == 1);
    CHECK(f.parallax >= 0.0f && f.parallax < 0.1f * kSteadyPar); // first 3D frame ~ at rest

    float prev = f.parallax;
    int frames = 0;
    while (ms.active() && frames < 30) {
        if (frames == 1) current = 1; // the event lands mid-ramp
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        frames++;
        CHECK(!f.fire);
        CHECK(f.parallax >= prev - 1e-5f);
        CHECK(Near(f.parallax / kSteadyPar, f.ipd / kSteadyIpd, 1e-3f));
        prev = f.parallax;
    }
    CHECK(Near(f.parallax, kSteadyPar));

    // Idle in 3D tracks a live re-tune of the steady value.
    f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, 0.3f);
    CHECK(Near(f.parallax, 0.3f));
}

// Reversal: an un-fired 3D->2D reversed mid-ramp never fires and restores the
// steady parallax; a 2D->3D reversed mid-ramp ramps back down from where it is
// and lands at rest on the 2D fire.
static void TestReversal()
{
    {
        dxr::ModeSwitch ms;
        const uint32_t current = 1;
        dxr::ModeSwitchFrame f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(!f.fire && f.parallax > 0.0f && f.parallax < kSteadyPar);
        const float mid = f.parallax;

        f = ms.step(DT, 1, 2, kVCs, current, kSteadyIpd, kSteadyPar); // back to 3D
        CHECK(!f.fire);
        CHECK(f.parallax >= mid - 1e-5f); // continues from the value on screen
        bool fired = false;
        while (ms.active()) {
            f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
            fired = fired || f.fire;
        }
        CHECK(!fired);
        CHECK(Near(f.parallax, kSteadyPar) && Near(f.ipd, kSteadyIpd));
    }
    {
        dxr::ModeSwitch ms;
        uint32_t current = 0;
        dxr::ModeSwitchFrame f = ms.step(DT, 1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(f.fire && f.mode == 1);
        current = 1;
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        const float mid = f.parallax;
        CHECK(mid > 0.0f && mid < kSteadyPar);

        f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar); // back to 2D
        CHECK(!f.fire && f.parallax <= mid + 1e-5f);
        int fires = 0;
        while (ms.active()) {
            f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
            if (f.fire) {
                fires++;
                CHECK(f.mode == 0 && Near(f.parallax, 0.0f));
            }
        }
        CHECK(fires == 1);
    }
    {
        // Toggled again BEFORE the 2D event arrives: the runtime is already in
        // 2D, so this is a 2D->3D that must fire (it used to be taken for a
        // no-op back to currentMode) and start from rest.
        dxr::ModeSwitch ms;
        ms.configure(0.0f);
        const uint32_t current = 1; // event not delivered yet
        dxr::ModeSwitchFrame f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(f.fire && f.mode == 0);
        f = ms.step(DT, 1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
        CHECK(f.fire && f.mode == 1 && Near(f.parallax, kSteadyPar));
    }
}

// Duration 0: both values jump to their endpoint on the fire frame.
static void TestInstant()
{
    dxr::ModeSwitch ms;
    ms.configure(0.0f);
    uint32_t current = 1;
    dxr::ModeSwitchFrame f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(f.fire && f.mode == 0 && Near(f.parallax, 0.0f) && Near(f.ipd, 0.0f) && !ms.active());
    current = 0;
    f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(!f.fire && Near(f.parallax, 0.0f));

    f = ms.step(DT, 1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(f.fire && f.mode == 1 && Near(f.parallax, kSteadyPar) && Near(f.ipd, kSteadyIpd) && !ms.active());
    // Event not delivered yet: the runtime is already in 3D, so steady, not rest.
    f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(!f.fire && Near(f.parallax, kSteadyPar));
}

// A request the runtime never honours must not pin the viewpoint at rest.
static void TestRejectedRequestReleases()
{
    dxr::ModeSwitch ms;
    ms.configure(0.0f);
    const uint32_t current = 1;
    dxr::ModeSwitchFrame f = ms.step(DT, 0, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(f.fire);
    for (int i = 0; i < 40; i++) // 1.2 s, past the hold timeout
        f = ms.step(DT, -1, 2, kVCs, current, kSteadyIpd, kSteadyPar);
    CHECK(Near(f.parallax, kSteadyPar));
}

// The six-argument step() (written before the parallax ramp) still compiles and
// reports parallax against a steady value of 1.
static void TestLegacySignature()
{
    dxr::ModeSwitch ms;
    dxr::ModeSwitchFrame f = ms.step(DT, -1, 2, kVCs, 1, kSteadyIpd);
    CHECK(Near(f.parallax, 1.0f) && Near(f.ipd, kSteadyIpd));
    float ipd = 0.0f;
    bool fire = false;
    uint32_t mode = 0;
    ms.request(0, 1, 1, 2, 1.0f, 1.0f); // the old six-argument request()
    ms.update(DT, &ipd, &fire, &mode);  // the old four-argument update()
    CHECK(ipd < 1.0f && ms.parallax() < 1.0f);
}

int main()
{
    TestDownReachesRestBeforeFire();
    TestUpStartsAtRest();
    TestReversal();
    TestInstant();
    TestRejectedRequestReleases();
    TestLegacySignature();
    if (g_failures) {
        std::fprintf(stderr, "mode_switch_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("mode_switch_test: OK\n");
    return 0;
}
