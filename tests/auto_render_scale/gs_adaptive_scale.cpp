// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// TEST REFERENCE ONLY, not part of the library: an unchanged copy of the controller that
// dxr::AutoRenderScale comes from (displayxr-demo-gaussiansplat v1.34.0, 3dgs_common/gs_adaptive_scale.cpp).
// auto_render_scale_reference_test.cpp compares the two. Do not edit.
//! @file  Automatic render scale. The rules are in gs_adaptive_scale.h.

#include "gs_adaptive_scale.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr int kWindowFrames = 30;
constexpr double kWindowMs = 500.0;     // a slow device closes a window on time...
constexpr int kWindowMinFrames = 6;     // ...with at least this many frames
constexpr int kSettleFrames = 4;
constexpr double kOutlier = 4.0;        // x the period
constexpr double kMissing = 1.12;       // x the period
constexpr double kTrialS = 2.0;         // probation after a raise
constexpr double kLateFailS = 60.0;     // a miss this soon after a raise counts against it

}  // namespace

void GsAdaptiveScale::clearWindow()
{
    sumMs_ = 0.0;
    frames_ = 0;
    lastWasLong_ = false;
}

void GsAdaptiveScale::pause(double nowS, double forS)
{
    pausedUntilS_ = std::max(pausedUntilS_, nowS + forS);
    lastS_ = -1.0;
    badWindows_ = 0;
    clearWindow();
}

void GsAdaptiveScale::reset()
{
    lastS_ = -1.0;
    badWindows_ = 0;
    clearWindow();
    stableS_ = 0.0;
    waitS_ = kMinWaitS;
    coarse_ = true;
    trial_ = false;
    raised_ = false;
}

void GsAdaptiveScale::restore(float scale, bool capped)
{
    idx_ = std::clamp((int)std::lround(scale * kStepsPerUnit), kFloorIdx, kMaxIdx);
    if (capped && capAllowed_ && idx_ == kFloorIdx) idx_ = kCapIdx;
    prevIdx_ = idx_;
    reset();
}

void GsAdaptiveScale::allowCap(bool on)
{
    capAllowed_ = on;
    if (!on && idx_ == kCapIdx) idx_ = kFloorIdx;
    if (!on && trialFrom_ == kCapIdx) trialFrom_ = kFloorIdx;
}

bool GsAdaptiveScale::moveTo(int idx)
{
    idx = std::clamp(idx, capAllowed_ ? kCapIdx : kFloorIdx, kMaxIdx);
    badWindows_ = 0;
    stableS_ = 0.0;
    if (idx == idx_) return false;
    prevIdx_ = idx_;
    idx_ = idx;
    settle_ = kSettleFrames;
    return true;
}

void GsAdaptiveScale::raiseFailed()
{
    waitS_ = std::min(kMaxWaitS, waitS_ * 2.0);
    coarse_ = false;
    trial_ = false;
    raised_ = false;
}

bool GsAdaptiveScale::frame(const Frame& f)
{
    if (f.nowS < pausedUntilS_) return false;
    const double prevS = lastS_;
    lastS_ = f.nowS;
    if (prevS < 0.0) return false;
    const double dtMs = (f.nowS - prevS) * 1000.0;
    if (!(f.periodMs > 0.0) || !(dtMs > 0.0)) return false;
    if (settle_ > 0) {
        --settle_;
        return false;
    }
    // One long frame alone is a hitch. A second in a row is a slow device.
    const bool isLong = dtMs > kOutlier * f.periodMs;
    const bool hitch = isLong && !lastWasLong_;
    lastWasLong_ = isLong;
    if (hitch) return false;

    sumMs_ += dtMs;
    ++frames_;
    if (frames_ < kWindowFrames && (sumMs_ < kWindowMs || frames_ < kWindowMinFrames)) return false;
    const double seconds = sumMs_ / 1000.0;
    intervalMs_ = sumMs_ / frames_;
    sumMs_ = 0.0;
    frames_ = 0;
    return evaluate(intervalMs_ / f.periodMs, seconds);
}

bool GsAdaptiveScale::evaluate(double ratio, double seconds)
{
    sinceRaiseS_ += seconds;
    const bool missing = ratio > kMissing;

    if (trial_) {
        // On probation: one missing window ends it.
        if (missing) {
            raiseFailed();
            return moveTo(trialFrom_);
        }
        trialS_ += seconds;
        if (trialS_ >= kTrialS) trial_ = false;
        stableS_ += seconds;
        return false;
    }

    if (missing) {
        stableS_ = 0.0;
        if (++badWindows_ < 2) return false;
        if (raised_ && sinceRaiseS_ < kLateFailS) raiseFailed();
        raised_ = false;
        if (idx_ <= kFloorIdx) return moveTo(kCapIdx);
        // Vsync rounds the interval up by up to a period, so take half of one off
        // before reading it as a cost.
        const double fit = std::min(1.0, 1.0 / std::sqrt(ratio - 0.5));
        return moveTo(std::max(kFloorIdx, std::min(idx_ - 1, (int)std::floor(idx_ * fit + 1e-6))));
    }
    badWindows_ = 0;
    stableS_ += seconds;
    return raise();
}

bool GsAdaptiveScale::raise()
{
    if (idx_ >= kMaxIdx || stableS_ < waitS_) return false;
    // From the cap: only take the cap off.
    const int to = std::min(kMaxIdx, idx_ + (coarse_ && idx_ != kCapIdx ? 2 : 1));
    if (raised_) {  // the raise before this one held
        waitS_ = std::max(kMinWaitS, waitS_ * 0.5);
        if (waitS_ <= kMinWaitS) coarse_ = true;
    }
    trial_ = true;
    trialS_ = 0.0;
    trialFrom_ = idx_;
    raised_ = true;
    sinceRaiseS_ = 0.0;
    return moveTo(to);
}
