// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
/*!
 * @file
 * @brief  dxr::AutoRenderScale without judgeLowering against the controller it comes from
 *         (gs_adaptive_scale.h, an unchanged copy): the same scale and extra step after
 *         every frame, on random devices with random histories. Each controller drives its
 *         own simulated device, so a first difference does not heal by itself.
 *         loaded() and restore() are left out: they are new or differ on purpose.
 *         CPU only; exit 0 = pass.
 */

#include "auto_render_scale.h"
#include "gs_adaptive_scale.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {

//! The same numbers on every platform.
struct Random {
    std::uint64_t state;
    double unit()
    {
        state += 0x9E3779B97F4A7C15ull;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<double>(z >> 11) / 9007199254740992.0;
    }
    double in(double lo, double hi) { return lo + (hi - lo) * unit(); }
    bool chance(double p) { return unit() < p; }
    int below(int n) { return (std::min)(n - 1, static_cast<int>(unit() * n)); }
};

struct Device {
    double periodMs = 1000.0 / 60.0;
    double fixed = 0.0, pixels = 1.0, extraSaves = 0.0;
    int vsync = 0;  // 0 free-running, 1 whole periods with the right mean, 2 every frame waits
    double noise = 0.0;
};

//! One frame's interval; `noise` and `debt` are the caller's.
double intervalMs(const Device& d, double scale, bool extra, double noise, double& debt)
{
    const double px = d.pixels * scale * scale * (extra ? 1.0 - d.extraSaves : 1.0);
    double periods = (std::max)(1.0, (d.fixed + px) * (1.0 + noise) - 1e-6);
    if (d.vsync == 1) {
        debt += periods;
        periods = std::floor(debt + 1e-9);
        debt -= periods;
    } else if (d.vsync == 2) {
        periods = std::ceil(periods);
    }
    return periods * d.periodMs;
}

struct Totals {
    long frames = 0, changes = 0, extraFrames = 0, failedRaises = 0, pauses = 0, resets = 0, switches = 0;
};

bool sameHistory(std::uint64_t seed, Totals& total)
{
    Random rnd{seed};
    Device dev;
    const double periods[] = {1000.0 / 60.0, 20.0, 1000.0 / 30.0, 1000.0 / 90.0, 1000.0 / 120.0};
    dev.periodMs = periods[rnd.chance(0.6) ? 0 : rnd.below(5)];
    const auto newDevice = [&] {
        dev.fixed = rnd.chance(0.3) ? 0.0 : rnd.in(0.0, rnd.chance(0.8) ? 1.0 : 3.0);
        dev.pixels = rnd.in(0.1, rnd.chance(0.8) ? 4.0 : 14.0);
        dev.extraSaves = rnd.chance(0.5) ? rnd.in(0.0, 0.9) : 0.0;
        dev.vsync = rnd.below(3);
        dev.noise = rnd.chance(0.4) ? 0.0 : rnd.in(0.0, 0.15);
    };
    newDevice();

    dxr::AutoRenderScaleConfig config;  // judgeLowering is false unless somebody asks for it
    if (dev.periodMs < 16.6) config.minPeriodMs = 0.0;  // the reference has no such limit
    bool allowed = rnd.chance(0.6);
    config.extraStep = allowed;
    dxr::AutoRenderScale ctl(config);
    GsAdaptiveScale ref;
    ref.allowCap(allowed);

    double refS = 0.0, ctlS = 0.0, refDebt = 0.0, ctlDebt = 0.0, spell = 1.0;
    const double endS = rnd.in(60.0, 300.0);
    while (ctlS < endS) {
        if (rnd.chance(1.0 / 2000)) {  // the content or the clock speed changes
            newDevice();
            refDebt = ctlDebt = 0.0;
        }
        if (rnd.chance(1.0 / 1500)) spell = spell > 1.0 ? 1.0 : rnd.in(1.2, 6.0);
        if (rnd.chance(1.0 / 1500)) {
            ctl.reset();
            ref.reset();
            ++total.resets;
        }
        if (rnd.chance(1.0 / 1500)) {
            const double forS = rnd.in(0.0, 3.0);
            ctl.pause(ctlS, forS);
            ref.pause(refS, forS);
            ++total.pauses;
        }
        if (rnd.chance(1.0 / 3000)) {
            allowed = !allowed;
            ctl.allowExtraStep(allowed);
            ref.allowCap(allowed);
            ++total.switches;
        }
        const double noise = dev.noise * rnd.in(-1.0, 1.0);
        const double hitch = rnd.chance(1.0 / 400) ? rnd.in(2.0, 20.0) : 1.0;
        const double slower = spell * hitch;
        refS += slower * intervalMs(dev, static_cast<double>(ref.scale()), ref.capped(), noise, refDebt) / 1000.0;
        ctlS += slower * intervalMs(dev, static_cast<double>(ctl.scale()), ctl.extraStep(), noise, ctlDebt) / 1000.0;
        const double periodMs = rnd.chance(1.0 / 1000) ? 0.0 : dev.periodMs;  // sometimes unknown
        const bool refChanged = ref.frame({refS, periodMs});
        const float before = ctl.scale();
        const bool extraBefore = ctl.extraStep();
        ctl.frame({ctlS, periodMs});
        const bool changed = before != ctl.scale() || extraBefore != ctl.extraStep();

        ++total.frames;
        total.changes += changed;
        total.extraFrames += ctl.extraStep();
        total.failedRaises += changed && ctl.lastChange().reason == dxr::AutoRenderScale::Reason::RaiseFailed;
        const bool same = std::fabs(ref.scale() - ctl.scale()) < 1e-6f && ref.capped() == ctl.extraStep() &&
                          refChanged == changed && ref.onTrial() == ctl.onTrial() &&
                          ref.intervalMs() == ctl.intervalMs() && !ctl.notPixelBound();
        if (!same) {
            std::printf("FAIL  history %llu at %.3f s: scale %.2f%s, the reference %.2f%s\n",
                        static_cast<unsigned long long>(seed), ctlS, static_cast<double>(ctl.scale()),
                        ctl.extraStep() ? " + extra" : "", static_cast<double>(ref.scale()),
                        ref.capped() ? " + extra" : "");
            return false;
        }
    }
    return true;
}

}  // namespace

int main()
{
    constexpr int kHistories = 4000;
    Totals total;
    int different = 0;
    for (int i = 1; i <= kHistories && different < 10; i++) different += !sameHistory(static_cast<std::uint64_t>(i) * 7919u, total);
    std::printf("%d histories: %ld frames, %ld changes, %ld failed raises, %ld frames with the extra step, "
                "%ld resets, %ld pauses, %ld switches of the extra step; %d different\n",
                kHistories, total.frames, total.changes, total.failedRaises, total.extraFrames, total.resets,
                total.pauses, total.switches, different);
    // A comparison in which nothing happens proves nothing.
    const bool busy = total.changes > 20000 && total.failedRaises > 2000 && total.extraFrames > 100000 &&
                      total.resets > 1000 && total.pauses > 1000 && total.switches > 500;
    if (!busy) std::printf("FAIL  too little happened\n");
    return different == 0 && busy ? 0 : 1;
}
