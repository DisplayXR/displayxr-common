// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//! @file  Automatic render scale. The rules are in auto_render_scale.h.

#include "auto_render_scale.h"

#include <algorithm>
#include <cmath>

namespace dxr {

namespace {

constexpr int kStepsPerUnit = 20;       // steps of 0.05
constexpr int kMaxIdx = 20;             // 1.0
constexpr int kWindowFrames = 30;
constexpr double kWindowMs = 500.0;     // a slow device closes a window on time...
constexpr int kWindowMinFrames = 6;     // ...with at least this many frames
constexpr int kSettleFrames = 4;
constexpr double kOutlier = 4.0;        // x the period
constexpr double kProbationS = 2.0;     // on time this long: a raise holds
constexpr double kLateFailS = 60.0;     // a miss this soon after a raise counts against it

}  // namespace

AutoRenderScale::AutoRenderScale(const Config& config) : cfg_(config)
{
    cfg_.floor = (std::min)(1.0, (std::max)(1.0 / kStepsPerUnit, cfg_.floor));
    floorIdx_ = static_cast<int>(std::floor(cfg_.floor * kStepsPerUnit + 1e-4));
    extraAllowed_ = cfg_.extraStep;
    at_.idx = indexOf(cfg_.startScale);
    saved_ = {scale(), false, false};
    setLast(at_.idx, Reason::Start);
}

double AutoRenderScale::scaleOf(int idx) const
{
    return idx <= floorIdx_ ? cfg_.floor : static_cast<double>(idx) / kStepsPerUnit;
}

int AutoRenderScale::indexOf(double scale) const
{
    // The step above the floor can be a short one: take the nearer of the two.
    const double next = static_cast<double>(floorIdx_ + 1) / kStepsPerUnit;
    if (!(scale >= 0.5 * (cfg_.floor + next))) return floorIdx_;
    if (scale >= 1.0) return kMaxIdx;
    return (std::max)(floorIdx_ + 1, static_cast<int>(std::lround(scale * kStepsPerUnit)));
}

void AutoRenderScale::setLast(int fromIdx, Reason reason)
{
    last_.scale = scale();
    last_.previous = static_cast<float>(scaleOf(fromIdx));
    last_.extraStep = extraStep();
    last_.reason = reason;
}

void AutoRenderScale::clearWindow()
{
    sumMs_ = 0.0;
    frames_ = 0;
    lastWasLong_ = false;
}

void AutoRenderScale::pause(double nowS, double forS)
{
    pausedUntilS_ = (std::max)(pausedUntilS_, nowS + forS);
    lastS_ = -1.0;
    badWindows_ = 0;
    clearWindow();
}

void AutoRenderScale::reset()
{
    lastS_ = -1.0;
    badWindows_ = 0;
    clearWindow();
    stableS_ = 0.0;
    heldS_ = 0.0;
    waitFactor_ = 1.0;
    coarse_ = true;
    trial_ = false;
    raised_ = false;
    lowering_ = false;
    decided_ = false;
    notPixelBound_ = false;
    setLast(at_.idx, Reason::Reset);
}

void AutoRenderScale::loaded(double nowS)
{
    reset();
    loadUntilS_ = nowS + cfg_.afterLoadS;
}

bool AutoRenderScale::restore(float scale, bool extraStep, double ageSeconds)
{
    const bool use = std::isfinite(scale) && ageSeconds >= 0.0 && ageSeconds <= cfg_.stateExpiryS;
    const int fromIdx = at_.idx;
    at_.idx = indexOf(use ? static_cast<double>(scale) : cfg_.startScale);
    at_.extra = use && extraStep && extraAllowed_ && (cfg_.extraStepFirst || at_.idx == floorIdx_);
    reset();
    lastStepPaid_ = false;
    saved_ = {this->scale(), at_.extra, false};
    setLast(fromIdx, use ? Reason::Restored : Reason::Start);
    return use;
}

void AutoRenderScale::allowExtraStep(bool on)
{
    extraAllowed_ = on;
    if (on) return;
    trialFrom_.extra = false;
    start_.extra = false;
    saved_.extraStep = false;
    if (at_.extra) {
        at_.extra = false;
        heldS_ = 0.0;
        setLast(at_.idx, Reason::ExtraStepOff);
    }
}

bool AutoRenderScale::moveTo(State to, Reason reason)
{
    badWindows_ = 0;
    stableS_ = 0.0;
    heldS_ = 0.0;
    if (to.idx == at_.idx && to.extra == at_.extra) return false;
    const int fromIdx = at_.idx;
    at_ = to;
    settle_ = kSettleFrames;
    setLast(fromIdx, reason);
    return true;
}

void AutoRenderScale::raiseFailed()
{
    const double most = cfg_.minWaitS > 0.0 ? (std::max)(1.0, cfg_.maxWaitS / cfg_.minWaitS) : 1.0;
    waitFactor_ = (std::min)(most, waitFactor_ * 2.0);
    if (!afterLoad()) coarse_ = false;  // after a load the cost is expected to fall
    trial_ = false;
    raised_ = false;
}

bool AutoRenderScale::frame(const Frame& f)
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
    const double periodMs = (std::max)(f.periodMs, cfg_.minPeriodMs);
    // One long frame alone is a hitch. A second in a row is a slow device.
    const bool isLong = dtMs > kOutlier * periodMs;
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
    return evaluate(intervalMs_ / periodMs, periodMs, seconds);
}

bool AutoRenderScale::evaluate(double ratio, double periodMs, double seconds)
{
    sinceRaiseS_ += seconds;
    const bool missing = ratio > cfg_.targetRatio;

    if (trial_) {
        // On probation: one missing window ends it.
        if (missing) {
            raiseFailed();
            return moveTo(trialFrom_, Reason::RaiseFailed);
        }
        trialS_ += seconds;
        if (trialS_ >= kProbationS) {
            trial_ = false;
            notPixelBound_ = false;  // acceptedMs_ belongs to another scale
        }
        stableS_ += seconds;
        hold(seconds);
        return false;
    }

    if (missing) {
        stableS_ = 0.0;
        if (atLastStep() && lastStepPaid_ && !notPixelBound_) hold(seconds);  // it gets no better than this
        else heldS_ = 0.0;
        if (notPixelBound_ && !(intervalMs_ > acceptedMs_ * (1.0 + cfg_.worseBy))) {
            badWindows_ = 0;
            return false;
        }
        const double meanMs = 0.5 * (lastBadMs_ + intervalMs_);
        lastBadMs_ = intervalMs_;
        if (++badWindows_ < 2) return false;
        if (raised_ && sinceRaiseS_ < kLateFailS) raiseFailed();
        raised_ = false;
        if (!lowering_) {
            if (atLastStep()) return false;
            lowering_ = true;
            decided_ = false;
            notPixelBound_ = false;
            start_ = at_;
            startMs_ = meanMs;
            fitScale_ = scaleOf(at_.idx) / std::sqrt(meanMs / periodMs);
            noGain_ = 0;
        } else if (!decided_ && !loweringPays(meanMs)) {
            lowering_ = false;
            notPixelBound_ = true;
            acceptedMs_ = startMs_;
            return moveTo(start_, Reason::NotPixelBound);
        }
        stepMs_ = meanMs;
        if (atLastStep()) {
            decided_ = true;
            lastStepPaid_ = true;
            return false;
        }
        return lower(ratio);
    }
    badWindows_ = 0;
    stableS_ += seconds;
    hold(seconds);
    if (stableS_ >= cfg_.onTimeS) {
        lowering_ = false;
        notPixelBound_ = false;  // the limit is gone
    }
    return raise();
}

//! One more window at a state that is worth remembering if it lasts.
void AutoRenderScale::hold(double seconds)
{
    // Nothing from the time after a load counts, nor the part of this window that is in it.
    heldS_ = (std::min)(heldS_ + seconds, (std::max)(0.0, lastS_ - loadUntilS_));
    if (!onTrial() && heldS_ >= cfg_.rememberAfterS) saved_ = {scale(), at_.extra, true};
}

//! Two windows in a row still miss after a step: was the step worth it?
bool AutoRenderScale::loweringPays(double ms)
{
    if (atLastStep() && ms > startMs_ * (1.0 - cfg_.gainThreshold)) return false;
    if (fitScale_ < cfg_.floor) return true;  // only the last step decides
    const int fitIdx = (std::max)(floorIdx_, static_cast<int>(std::floor(fitScale_ * kStepsPerUnit + 1e-6)));
    if (at_.idx > fitIdx) return true;
    noGain_ = ms > stepMs_ * (1.0 - cfg_.gainThreshold) ? noGain_ + 1 : 0;
    return noGain_ < cfg_.stepsWithoutGain;
}

bool AutoRenderScale::lower(double ratio)
{
    State to = at_;
    if (extraAllowed_ && !at_.extra && (cfg_.extraStepFirst || at_.idx <= floorIdx_)) {
        to.extra = true;
    } else {
        // Vsync rounds the interval up by up to a period, so take half of one off
        // before reading it as a cost.
        const double fit = (std::min)(1.0, 1.0 / std::sqrt((std::max)(0.5, ratio - 0.5)));
        to.idx = (std::min)(at_.idx - 1, static_cast<int>(std::floor(at_.idx * fit + 1e-6)));
        to.idx = (std::max)(floorIdx_, to.idx);
    }
    return moveTo(to, Reason::Missed);
}

bool AutoRenderScale::raise()
{
    const double waitS = waitFactor_ * (afterLoad() ? cfg_.afterLoadWaitS : cfg_.minWaitS);
    if ((at_.idx >= kMaxIdx && !at_.extra) || stableS_ < waitS) return false;
    lowering_ = false;
    State to = at_;
    // The way back up: the last thing that came on goes first, one thing at a time.
    if (at_.extra && (!cfg_.extraStepFirst || at_.idx >= kMaxIdx))
        to.extra = false;
    else
        to.idx = (std::min)(kMaxIdx, at_.idx + (coarse_ ? 2 : 1));
    if (raised_) {  // the raise before this one held
        waitFactor_ = (std::max)(1.0, waitFactor_ * 0.5);
        if (waitFactor_ <= 1.0) coarse_ = true;
    }
    trial_ = true;
    trialS_ = 0.0;
    trialFrom_ = at_;
    raised_ = true;
    sinceRaiseS_ = 0.0;
    return moveTo(to, Reason::RaiseTrial);
}

const char* AutoRenderScale::reasonName(Reason reason)
{
    switch (reason) {
    case Reason::Start: return "Start";
    case Reason::Missed: return "Missed";
    case Reason::RaiseTrial: return "RaiseTrial";
    case Reason::RaiseFailed: return "RaiseFailed";
    case Reason::NotPixelBound: return "NotPixelBound";
    case Reason::Restored: return "Restored";
    case Reason::Reset: return "Reset";
    case Reason::ExtraStepOff: return "ExtraStepOff";
    }
    return "?";
}

}  // namespace dxr
