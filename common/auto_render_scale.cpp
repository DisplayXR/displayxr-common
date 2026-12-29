// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//! @file  Automatic render scale. The rules are in auto_render_scale.h.

#include "auto_render_scale.h"

#include <algorithm>
#include <cmath>

namespace dxr {

namespace {

constexpr int kStepsPerUnit = 20;       // steps of 0.05
constexpr int kConfirmed = 2;            // re-tests that agree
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
    nextLimitGoneS_ = cfg_.onTimeS;
    forgetTests();
    at_.idx = indexOf(cfg_.startScale);
    saved_ = {scale(), false, false};
    last_.previous = scale();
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
    // The app has not heard of the last change yet: this one is on top of it.
    if (!report_) last_.previous = static_cast<float>(scaleOf(fromIdx));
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
    hasLast_ = false;
    badWindows_ = 0;
    clearWindow();
}

void AutoRenderScale::reset()
{
    hasLast_ = false;
    badWindows_ = 0;
    clearWindow();
    stableS_ = 0.0;
    heldS_ = 0.0;
    waitFactor_ = 1.0;
    coarse_ = true;
    trial_ = false;
    raised_ = false;
    climb_ = false;
    forgetTests();
    restS_ = 0.0;
    recent_ = 0;  // the windows before this belong to another scene
    lowering_ = false;
    decided_ = false;
    notPixelBound_ = false;
    if (!report_) setLast(at_.idx, Reason::Reset);
}

void AutoRenderScale::loaded(double nowS)
{
    reset();
    // Loads that follow each other closely are for the raises what resets are.
    if (nowS >= loadUntilS_) raiseSoonUntilS_ = nowS + cfg_.afterLoadS;
    loadUntilS_ = nowS + cfg_.afterLoadS;
}

bool AutoRenderScale::restore(float scale, bool extraStep, double ageSeconds)
{
    const bool use = std::isfinite(scale) && ageSeconds >= 0.0 && ageSeconds <= cfg_.stateExpiryS;
    const int fromIdx = at_.idx;
    at_.idx = indexOf(use ? static_cast<double>(scale) : cfg_.startScale);
    at_.extra = use && extraStep && extraAllowed_ && (cfg_.extraStepFirst || at_.idx == floorIdx_);
    reset();
    nextLimitGoneS_ = cfg_.onTimeS;
    saved_ = {this->scale(), at_.extra, false};
    setLast(fromIdx, use ? Reason::Restored : Reason::Start);
    report_ = true;
    return use;
}

void AutoRenderScale::allowExtraStep(bool on)
{
    if (on == extraAllowed_) return;
    extraAllowed_ = on;
    // The last step is another one now: what was shown about the old one does not count.
    if (climb_) climb_ = notPixelBound_ = false;
    forgetTests();
    restS_ = 0.0;
    decided_ = false;
    if (on) {
        if (savedAsLowest_) saved_.held = false;  // there is something lower now
        return;
    }
    trialFrom_.extra = false;
    if (saved_.extraStep) saved_.extraStep = saved_.held = false;  // that state is gone
    if (at_.extra) {
        at_.extra = false;
        heldS_ = 0.0;
        setLast(at_.idx, Reason::ExtraStepOff);
        report_ = true;
    }
}

bool AutoRenderScale::moveTo(State to, Reason reason)
{
    badWindows_ = 0;
    stableS_ = 0.0;
    heldS_ = 0.0;
    restS_ = 0.0;
    recent_ = 0;
    spentDue_ = false;
    if (to == at_) return false;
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
    if (!raiseSoon()) coarse_ = false;  // after a load the cost is expected to fall
    trial_ = false;
    raised_ = false;
}

//! The next state on the way up: the last thing that came on goes first, one at a time.
AutoRenderScale::State AutoRenderScale::raisedOnce(int steps) const
{
    State to = at_;
    if (at_.extra && (!cfg_.extraStepFirst || at_.idx >= kMaxIdx))
        to.extra = false;
    else
        to.idx = (std::min)(kMaxIdx, at_.idx + steps);
    return to;
}

void AutoRenderScale::notPixelBound(double acceptedMs)
{
    notPixelBound_ = true;
    acceptedMs_ = acceptedMs;
    if (again_) return;  // the same verdict once more, not a new one
    limitGoneS_ = nextLimitGoneS_;
    const double next = nextLimitGoneS_ > cfg_.onTimeS ? nextLimitGoneS_ * 2.0 : cfg_.onTimeAgainS;
    nextLimitGoneS_ = (std::max)(cfg_.onTimeS, (std::min)(cfg_.maxWaitS, next));
}

void AutoRenderScale::forgetTests()
{
    agreed_ = 0;
    spent_ = 1.0;
    spentDue_ = false;
    worseMs_ = 0.0;
    retestWaitS_ = cfg_.retestAfterS;
    lowerAgainWaitS_ = cfg_.lowerAgainS;
    again_ = false;
}

//! Is `ms` too long for a step up from a state with the interval `fromMs`? `startMs` is the
//! interval where the way up began.
bool AutoRenderScale::costs(double ms, double fromMs, double startMs) const
{
    return fromMs <= ms * (1.0 - cfg_.gainThreshold) || ms > startMs * (1.0 + cfg_.climbBudget);
}

//! The mean interval of the last kLongWindows windows at this state (or as many as there are).
double AutoRenderScale::longMs() const
{
    const int n = (std::min)(recent_, kLongWindows);
    double sum = 0.0;
    for (int i = 0; i < n; i++) sum += recentMs_[i];
    return n > 0 ? sum / n : intervalMs_;
}

//! From here upward for as long as the steps cost next to nothing; `ms` is the interval here.
bool AutoRenderScale::startClimb(double ms, Reason reason)
{
    lowering_ = false;
    climb_ = true;
    retest_ = reason == Reason::Retest;
    climbFrom_ = kept_ = at_;
    keptMs_ = ms;
    // The long mean, unless this very moment is much slower: the step will be measured in it too.
    const double longerMs = longMs();
    climbStartMs_ = (longerMs <= ms * (1.0 - cfg_.gainThreshold) ? ms : longerMs) / spent_;
    return moveTo(raisedOnce(2), reason);
}

//! A step cost something: back to the last one that did not.
bool AutoRenderScale::endClimb(double ms)
{
    climb_ = false;
    retestWaitS_ = (std::max)(cfg_.retestAfterS, (std::min)(cfg_.retestMaxS, retestWaitS_ * 2.0));
    worseMs_ = ms;
    const bool changed = moveTo(kept_, Reason::RaiseFailed);
    spentDue_ = !(kept_ == climbFrom_);
    return changed;
}

//! One window of the climb (of which the re-test is the first step).
bool AutoRenderScale::climb(bool missing, double seconds)
{
    stableS_ = missing ? 0.0 : stableS_ + seconds;
    const double meanMs = badWindows_ > 0 ? 0.5 * (lastBadMs_ + intervalMs_) : intervalMs_;
    lastBadMs_ = intervalMs_;
    const auto tooLong = [&](double x) { return costs(x, keptMs_, climbStartMs_); };
    if (missing && spent_ > 1.0) {
        // Little of the budget is left, so a wrong yes adds up: only a long look will do.
        if (recent_ < 2) return false;
        const bool sure = tooLong(longMs() / (1.0 + cfg_.gainThreshold));
        if (recent_ < kLongWindows && !sure) return false;
        if (tooLong(longMs())) return endClimb(longMs());
    } else if (missing && (retest_ || tooLong(intervalMs_))) {
        if (++badWindows_ < 2) return false;
        if (tooLong(meanMs)) return endClimb(meanMs);
    }
    badWindows_ = 0;
    agreed_ = 0;  // the step cost nothing
    if (retest_) {
        retest_ = false;
        if (saved_.held && saved_.scale == static_cast<float>(scaleOf(climbFrom_.idx)) && saved_.extraStep == climbFrom_.extra)
            saved_.held = false;  // it was not worth being there
    }
    if (notPixelBound_) acceptedMs_ = (std::max)(acceptedMs_, meanMs);
    else notPixelBound((std::max)(keptMs_, meanMs));
    kept_ = at_;
    keptMs_ = spent_ > 1.0 ? longMs() : meanMs;
    if (at_ == State{kMaxIdx, false}) {
        climb_ = false;
        return false;
    }
    return moveTo(raisedOnce(2), Reason::NotPixelBound);
}

//! Two windows in a row miss at a state that is not left downward: is it worth being here?
bool AutoRenderScale::retestDue() const
{
    return !afterLoad() && !(at_ == State{kMaxIdx, false}) && restS_ >= retestWaitS_ && !spentDue_;
}

//! Misses have been accepted here for a while: time to see whether lowering pays now?
bool AutoRenderScale::lowerAgainDue()
{
    if (atLastStep() || restS_ < lowerAgainWaitS_) return false;
    lowerAgainWaitS_ = (std::max)(cfg_.lowerAgainS, (std::min)(cfg_.retestMaxS, lowerAgainWaitS_ * 2.0));
    return true;
}

bool AutoRenderScale::frame(const Frame& f)
{
    const bool report = report_;
    report_ = false;
    return measure(f) || report;
}

bool AutoRenderScale::measure(const Frame& f)
{
    if (f.nowS < pausedUntilS_) return false;
    const bool hasPrev = hasLast_;
    const double prevS = lastS_;
    hasLast_ = true;
    lastS_ = f.nowS;
    if (!hasPrev) return false;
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
    // Too long below the state that held, in one piece or not: it is out of date.
    if (scale() < saved_.scale || (scale() == saved_.scale && at_.extra && !saved_.extraStep)) belowS_ += seconds;
    if (belowS_ >= cfg_.rememberAfterS) saved_.held = false;

    recentMs_[recent_ % kLongWindows] = intervalMs_;
    if (++recent_ == 2 * kLongWindows) recent_ = kLongWindows;
    if (climb_) return climb(missing, seconds);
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
            agreed_ = 0;
            spent_ = 1.0;
        }
        stableS_ += seconds;
        hold(seconds);
        return false;
    }

    restS_ += seconds;
    if (spentDue_ && recent_ >= kLongWindows) {
        spentDue_ = false;
        // Never all of it: a step that costs nothing must stay possible.
        spent_ = (std::min)((1.0 + cfg_.climbBudget) / 1.01, (std::max)(1.0, longMs() / climbStartMs_));
    }
    if (worseMs_ > 0.0) {
        // Back from a step that cost something: was it the scale that made it worse?
        if (costs(worseMs_, intervalMs_, intervalMs_ / spent_)) ++agreed_;
        worseMs_ = 0.0;
    }
    // It gets no better than this, on time or not. The time after a load does not count.
    if ((judges() ? agreed_ >= kConfirmed : atLastStep()) && (std::min)(restS_, lastS_ - loadUntilS_) >= cfg_.rememberAfterS)
        remember(atLastStep());

    if (missing) {
        stableS_ = 0.0;
        heldS_ = 0.0;
        if (notPixelBound_ && !(intervalMs_ > acceptedMs_ * (1.0 + cfg_.worseBy))) {
            badWindows_ = 0;
            if (retestDue()) return startClimb(intervalMs_, Reason::Retest);
            if (!lowerAgainDue()) return false;
            again_ = true;
            notPixelBound_ = false;
        }
        const double meanMs = 0.5 * (lastBadMs_ + intervalMs_);
        lastBadMs_ = intervalMs_;
        if (++badWindows_ < 2) return false;
        if (raised_ && sinceRaiseS_ < kLateFailS) raiseFailed();
        raised_ = false;
        if (!judges()) {
            badWindows_ = 0;
            return !atLastStep() && lower(ratio);
        }
        if (atLastStep() && (!lowering_ || decided_)) {
            return retestDue() && startClimb(meanMs, Reason::Retest);
        }
        if (!lowering_) {
            lowering_ = true;
            decided_ = false;
            agreed_ = 0;
            spent_ = 1.0;
            if (wasOnTime_ && !again_) forgetTests();
            wasOnTime_ = false;
            notPixelBound_ = false;
            startMs_ = meanMs;
            fitScale_ = scaleOf(at_.idx) / std::sqrt(meanMs / periodMs);
            noGain_ = 0;
        } else if (!decided_ && !afterLoad() && !loweringPays(meanMs)) {
            notPixelBound((std::max)(startMs_, meanMs));
            return startClimb(meanMs, Reason::NotPixelBound);
        }
        stepMs_ = meanMs;
        if (atLastStep()) {
            decided_ = true;
            return false;
        }
        return lower(ratio);
    }
    badWindows_ = 0;
    stableS_ += seconds;
    hold(seconds);
    if (stableS_ >= cfg_.onTimeS) lowering_ = again_ = false;
    if (stableS_ >= cfg_.onTimeAgainS) wasOnTime_ = true;
    if (stableS_ >= limitGoneS_) notPixelBound_ = false;  // the limit is gone
    return raise();
}

//! One more window on time.
void AutoRenderScale::hold(double seconds)
{
    // Nothing from the time after a load counts, nor the part of this window that is in it.
    heldS_ = (std::min)(heldS_ + seconds, (std::max)(0.0, lastS_ - loadUntilS_));
    if (!onTrial() && heldS_ >= cfg_.rememberAfterS) remember(false);
}

//! This state holds. `asLowest`: only because there is nothing lower.
void AutoRenderScale::remember(bool asLowest)
{
    const bool again = saved_.held && saved_.scale == scale() && saved_.extraStep == at_.extra;
    savedAsLowest_ = asLowest && (!again || savedAsLowest_);
    saved_ = {scale(), at_.extra, true};
    belowS_ = 0.0;
}

//! Two windows in a row still miss after a step: was the step worth it?
bool AutoRenderScale::loweringPays(double ms)
{
    if (atLastStep() && ms > startMs_ * (1.0 - cfg_.gainThreshold)) return false;
    if (fitScale_ < cfg_.floor) return true;  // only the last step decides
    const int fitIdx = (std::max)(floorIdx_, static_cast<int>(std::floor(fitScale_ * kStepsPerUnit + 1e-6)));
    if (at_.idx > fitIdx) return true;
    // So many steps together, not each alone: small gains add up.
    if (noGain_++ == 0) blockMs_ = stepMs_;
    if (noGain_ < cfg_.stepsWithoutGain) return true;
    noGain_ = 0;
    return ms <= blockMs_ * (1.0 - cfg_.gainThreshold);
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
    const double waitS = waitFactor_ * (raiseSoon() ? cfg_.afterLoadWaitS : cfg_.minWaitS);
    if ((at_.idx >= kMaxIdx && !at_.extra) || stableS_ < waitS) return false;
    lowering_ = false;
    const State to = raisedOnce(coarse_ ? 2 : 1);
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
    case Reason::Retest: return "Retest";
    case Reason::Restored: return "Restored";
    case Reason::Reset: return "Reset";
    case Reason::ExtraStepOff: return "ExtraStepOff";
    }
    return "?";
}

}  // namespace dxr
