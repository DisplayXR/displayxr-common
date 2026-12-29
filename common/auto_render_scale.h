// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
/*!
 * @file
 * @brief  Automatic render scale: lowers the scale each view renders at until the
 *         frames arrive in time, and carefully tries to raise it again.
 *
 * Fed once per rendered frame with the time and the display period. The answer,
 * scale(), is a multiple of 0.05 in [floor, 1] (a floor that is no multiple of 0.05
 * is itself the last, shorter step). It is relative to the size the app would render
 * at without it: 1 is whatever the app calls full size, and the app passes the floor
 * it wants (0.5 unless it says otherwise). Pure C++17: no graphics API, no platform,
 * no clock of its own, and nothing about what is drawn.
 *
 *     dxr::AutoRenderScale autoScale;                       // app-global
 *     ...
 *     if (autoScale.frame({nowSeconds, displayPeriodMs}))   // once per frame
 *         applyScale(autoScale.scale());                    // autoScale.lastChange() says why
 *
 * The first frame() after the construction, after a restore(), and after an
 * allowExtraStep(false) that took the extra step away, returns true too, so
 * that the app takes over the scale it starts from.
 *
 * TWO MODES. By default (Config::judgeLowering = false) missed frames always lower the scale,
 * down to the last step, and only a raise that holds brings it up again. This is the
 * controller this class comes from, step for step; a test compares the two. Its price: where
 * the number of pixels is not what makes the frames late (a display that delivers every
 * second refresh, a slow decoder), it ends at the last step and stays there for nothing.
 * judgeLowering = true tries to find that out and go back up. It is EXPERIMENTAL: see the
 * end of this text. Do not make it the default of anything that ships.
 *
 * MEASURING
 *   - The mean frame interval over a window of 30 frames (or half a second, at least 6
 *     frames, on a slow device), against the display period. Above targetRatio (1.12)
 *     times the period the window is a miss. Anything up to that is on time: a device that
 *     paces normally can sit a few percent above its period.
 *   - A single frame above 4x the period is a hitch, not a measurement: it is dropped. A
 *     second one in a row counts.
 *   - The first 4 frames after a change of the scale or the extra step are not measured:
 *     they can still be frames of the state before.
 *   - A period shorter than minPeriodMs counts as minPeriodMs, so a panel that switches
 *     between 60 and 120 Hz is not asked for 120 frames a second.
 *
 * LOWERING. Two misses in a row lower the scale. The cost is taken as proportional to
 * scale squared, so a large miss takes a large step: to scale / sqrt(interval / period -
 * 0.5), rounded down to a step, and at least one step. At the last step nothing more happens.
 *
 * THE EXTRA STEP. Where the cost is not mainly in the number of pixels, fewer pixels
 * may not be enough. An app that has one more way to save (a simpler effect, a limit
 * on something expensive) says so with allowExtraStep(true). Two more misses in a row AT
 * the floor then turn on extraStep(); what it does is the app's business. It is one more
 * step below the floor scale, so it is only ever on there, and the first raise from it is
 * "extra step off, same scale", a trial like every other.
 * With Config::extraStepFirst the order is turned round, for content whose element
 * count costs more than its pixels: the extra step comes on first, at the scale of the
 * moment, then the scale goes down; raising brings the scale back to 1 first and takes
 * the extra step off last.
 * THE LAST STEP, below, is the floor, plus the extra step if there is one.
 *
 * RAISING. Vsync hides how much time is left over, so a raise is a trial.
 *   - After a wait on time, minWaitS (4 s) at first, the scale goes one step up.
 *   - Probation: one miss in the first 2 s takes it back at once (Reason::RaiseFailed).
 *   - Late failure: when two misses in a row lower the scale within 60 s of a raise that
 *     had held, that raise counts as failed as well.
 *   - A failed raise doubles the wait, up to maxWaitS (60 s). When the next raise starts
 *     after one that has held, the wait is halved, but not to less than minWaitS.
 *   - The step is 0.10. After a failed raise it is 0.05, until the wait is back at
 *     minWaitS.
 * The GPU time is no input, on purpose: a GPU that is not busy lowers its clock, so its
 * times sit near the period at any scale and say nothing about the room left.
 *
 * A NEW SCENE (reset()) KEEPS the scale, starts the wait over and judges afresh. Going back
 * to 1 would show a slower GPU's user a sharp, stuttering second at every scene; from the
 * kept scale a lighter scene climbs in a few small steps instead.
 *
 * AFTER A LOAD the frames can be slow for many seconds while the GPU speeds up. loaded()
 * is reset() for that moment. For afterLoadS (30 s) after it, misses lower the scale at
 * once, as always, but
 *   - afterLoadWaitS (2 s) takes the place of minWaitS: it is the shortest wait before
 *     every raise. A raise that fails still doubles the wait (2, 4, 8 s...). When the time
 *     is over, the wait is counted from minWaitS again, with the same number of doublings;
 *   - a raise that fails does not make the raise step smaller: the cost is expected to
 *     fall, so the step stays 0.10;
 *   - nothing from that time is remembered.
 * A loaded() that comes within afterLoadS of the one before it is only a reset() for the
 * raises: the time with the shorter wait and the fixed step is not extended, or content that
 * loads all the time would be raised, and miss frames, all the time. What is not remembered
 * is extended.
 *
 * WHAT TO REMEMBER. The scale of the moment can be a passing one, so the controller says
 * what to save: stateToSave() is the last state that was on time for rememberAfterS (30 s)
 * without a miss or a change. Time within afterLoadS of a load does not count.
 * Until a state has held like that it is the one the controller started from, with
 * held = false: then leave what is stored, and its age, as they are.
 * The last step is remembered after rememberAfterS there also when it misses frames: a
 * device that is too slow at any scale would otherwise start at full scale, and stutter,
 * every time. (With judgeLowering there is more to it, see below.) It no longer counts when
 * allowExtraStep(true) puts one more step below it.
 * A state that held goes out of date: after rememberAfterS below it, in total and not
 * necessarily in one piece, held is false until a state holds again.
 *
 * WHEN THE APP MUST CALL pause(), because something other than the drawing decides the
 * frame rate:
 *   - while content loads (every frame of it);
 *   - while the window is covered, minimized or in the background;
 *   - at the first frames after a resume;
 *   - at a 2D/3D switch;
 *   - when the display's refresh rate changes.
 *
 * ---------------------------------------------------------------------------------------
 * EXPERIMENTAL: Config::judgeLowering = true
 *
 * Everything from here on applies only then. The rules were made and tested on simulated
 * devices only. Three reviews each found devices on which they went wrong: content that
 * would fit at a lower scale was left missing frames. Not for shipping defaults until
 * there are measurements from real devices. Known to be weak: a reset() every few seconds
 * makes the scale move several times per scene; an uneven frame rate or whole-refresh
 * vsync can end a climb above its budget; slow spells that keep coming back.
 *
 * LOWERING MUST PAY. If fewer pixels do not shorten the frame interval, pixels are not
 * the limit (the CPU, a decoder, a display paced at half rate), and a low scale only
 * costs sharpness. Where lowering begins, its scale s0 and interval t0 are kept, and
 *
 *     sp = s0 * sqrt(1 / (t0 / period)), rounded down to a step
 *
 * is the scale at which the frame should fit, by the same cost model. Each step is
 * measured when two windows in a row still miss there (t = the mean of the two).
 * Lowering does not pay when
 *   - stepsWithoutGain (3) steps in a row, at or below sp, TOGETHER gained less than
 *     gainThreshold (7 %); after every 3 the count starts again. Steps ABOVE sp are
 *     not judged: with vsync the interval can move in whole periods, so "no gain yet" is normal on a device that will fit
 *     lower down; or
 *   - the last step is reached and the total gain against t0 is less than gainThreshold.
 *     If sp (before rounding) is below the floor, only this one decides.
 * In the afterLoadS after a load nothing is judged: the frames get faster by themselves.
 * Lowering is over when the frames have been on time for onTimeS (2 s). Until then a miss
 * belongs to the lowering that is under way; after that it is a new start (new s0, t0).
 *
 * NOT PIXEL-BOUND. When lowering does not pay, the scale climbs back up (below), and the
 * longest of t0 and the intervals measured since that verdict becomes ta, the interval to
 * live with. Lowering starts again when two windows in a row are more than worseBy (20 %)
 * longer than ta, or once this state has ended. It is also tried again, from scratch, when
 * misses have been accepted at one scale for lowerAgainS (30 s): the verdict can be wrong, or
 * the content another. Each try is a visible loss of sharpness for a few seconds, so
 * the wait doubles every time, up to retestMaxS, and starts over with the re-tests' (below).
 * The state ends
 *   - when the frames have been on time for onTimeS (2 s) without a miss: the limit is gone.
 *     From the second such verdict on it takes onTimeAgainS (10 s), doubled by every
 *     further one, up to maxWaitS, so that a limit that comes and goes does not make the
 *     scale go up and down with it. Only restore() starts this over. The price: after
 *     many verdicts, content that IS pixel-bound can stay at scale 1 and miss frames, until
 *     there have been up to maxWaitS of frames on time or it is worseBy longer than ta;
 *   - when a raise has held: ta was measured at another scale;
 *   - at reset().
 *
 * THE CLIMB is the only way up after that verdict, and it does not end at s0 but at 1, with
 * the extra step off: s0 can be a leftover of another scene or another day.
 *   - It goes in raise steps of 0.10 (or the extra step off), with no wait but the settle
 *     frames and one window at each step.
 *   - A step up costs something when the interval is longer than at the step before it, by
 *     so much that going back down would gain gainThreshold (7 %) or more. It also does
 *     when the interval is more than climbBudget (10 %) longer than where the way up began:
 *     many small costs add up. A step that does not cost something is kept.
 *   - The budget is for the whole way up. A re-test that goes on from where a climb ended
 *     gets what is left of it, not a new one: the part that is spent is kept as a factor,
 *     so it still holds when the content changes. It starts over with new lowering, a held
 *     raise, reset(), loaded(), restore() and allowExtraStep() with a new value.
 *   - Where the way up began, the interval is the mean of the last 8 windows there (or as many
 *     as there are); the interval of the moment instead when that is longer by gainThreshold,
 *     because then a slow spell is on and the step will be measured in it too.
 *   - What is spent is measured where the climb ended, as the mean of 8 windows. Once some of it
 *     is spent, a step up also gets up to 8 windows instead of two (fewer when it is too long
 *     by another gainThreshold): with an uneven frame rate two windows are wrong now and
 *     then, and every wrong "it costs nothing" would take the scale further up.
 *   - When two windows in a row (and their mean) say that a step costs something, the climb
 *     ends: back to the last state that was kept (Reason::RaiseFailed).
 *
 * THE RE-TEST. A slow spell at the wrong moment (t0 was measured in it) looks like
 * lowering that pays, or like a step that costs something. So, except in the
 * afterLoadS after a load, wherever the scale rests below 1 (or with the extra step on) and frames still miss, at the last step or where a
 * climb ended, it is tested from time to time: retestAfterS (10 s) after it got there, two
 * misses in a row start a climb (Reason::Retest). Its first step is judged by the mean of
 * two windows. That stutters less than a jump on a device that really is slow.
 *   - The step costs something: back down (Reason::RaiseFailed). If the step still costs
 *     something against the first window there, the test says that it is worth being here.
 *     TWO such tests at the same state CONFIRM it. If it does not, the test says nothing;
 *   - It does not: the verdict is "not pixel-bound", and the climb goes on. If that state is
 *     the remembered one, it is no longer held.
 *   - The wait for the next test doubles after every climb that a step has ended, up to
 *     retestMaxS (10 min), also when the state is confirmed: a wrong answer always ends.
 *   - reset(), loaded(), restore() and allowExtraStep() with a new value start all of this
 *     over. So does new lowering, but the wait only if the frames had been on time for
 *     onTimeAgainS in one piece.
 *
 * WHAT TO REMEMBER, with judging. A state that misses frames counts only once the re-tests
 * have confirmed it, and rememberAfterS after the last of them. That also holds for a
 * state that was restored: until it is confirmed it keeps its old age. When a later re-test
 * says that it is not worth being there, held becomes false again.
 *
 * ---------------------------------------------------------------------------------------
 *
 * tests/auto_render_scale/ holds the behaviour as JSON cases (simulated devices) for
 * this class and for ports to other languages, and the comparison with the original.
 */

#pragma once

#include <limits>

namespace dxr {

struct AutoRenderScaleConfig {
    //! EXPERIMENTAL when true; leave it false in anything that ships. False: a miss always
    //! lowers. True: lowering is also judged (verdicts, climbs, re-tests).
    bool judgeLowering = false;
    double floor = 0.5;              //!< the lowest scale
    double startScale = 1.0;         //!< without a remembered state
    bool extraStep = false;          //!< the app has an extra step to offer
    bool extraStepFirst = false;     //!< it comes before the scale steps, not after them
    double targetRatio = 1.12;       //!< x the period: above it frames are being missed
    double minWaitS = 4.0;           //!< on target before a raise...
    double maxWaitS = 60.0;          //!< ...doubling up to this
    double rememberAfterS = 30.0;    //!< on time (or at the last step) this long: worth remembering
    double afterLoadS = 30.0;        //!< how long loaded() has an effect
    double afterLoadWaitS = 2.0;     //!< takes the place of minWaitS in that time
    double minPeriodMs = 16.6;       //!< a shorter display period counts as this; 0 = off
    double stateExpiryS = 86400.0;   //!< an older remembered state is ignored
    // Only with judgeLowering:
    double gainThreshold = 0.07;     //!< a step that shortens the interval by less gained nothing
    int stepsWithoutGain = 3;        //!< so many in a row: pixels are not the limit
    double worseBy = 0.20;           //!< then lower again only when the interval grew by this
    double onTimeS = 2.0;            //!< on time this long: lowering, or "not pixel-bound" (the first time), is over
    double climbBudget = 0.10;       //!< all steps of a way up together may cost this much
    double onTimeAgainS = 10.0;      //!< the same for "not pixel-bound" from its second time in a run on
    double lowerAgainS = 30.0;       //!< misses accepted this long: lower once more; the wait doubles up to retestMaxS
    double retestAfterS = 10.0;      //!< at rest below 1 and still missing: is it worth being there?
    double retestMaxS = 600.0;       //!< the wait doubles after every one that said yes, up to this
};

class AutoRenderScale {
public:
    using Config = AutoRenderScaleConfig;

    struct Frame {
        double nowS = 0.0;       //!< monotonic time, seconds; any zero point
        double periodMs = 0.0;   //!< the display period; <= 0 = unknown (the frame is ignored)
    };

    enum class Reason {
        Start,          //!< nothing has happened yet, or a remembered state was ignored
        Missed,         //!< frames were missed: lowered (or the extra step came on)
        RaiseTrial,     //!< on time for long enough: raised, on trial
        RaiseFailed,    //!< the trial (or a re-test) did worse: back to where it came from
        NotPixelBound,  //!< lowering did not pay, or a step up cost nothing: one step up
        Retest,         //!< still missing frames below 1: one step up, to see if it matters
        Restored,       //!< restore() used a remembered state
        Reset,          //!< reset(): the scale is kept
        ExtraStepOff,   //!< allowExtraStep(false) while it was on
    };

    struct Change {
        float scale = 1.0f;
        float previous = 1.0f;
        bool extraStep = false;
        Reason reason = Reason::Start;
    };

    struct SavedState {
        float scale = 1.0f;
        bool extraStep = false;
        bool held = false;  //!< it has held since the start or restore(), and still counts: save it (age 0)
    };

    explicit AutoRenderScale(const Config& config = Config());

    //! Once per rendered frame. True when the app has to take over scale() and extraStep():
    //! they changed, or this is the first frame since the construction, restore() or an
    //! allowExtraStep(false) that changed them.
    //! lastChange() says why.
    bool frame(const Frame& f);

    //! Ignore everything until `nowS + forS`. See "when the app must call pause()" above:
    //! every frame while it lasts, and once after a resume. What was learned is kept.
    void pause(double nowS, double forS = 1.0);

    //! A new scene: keep the scale, measure afresh, try to raise soon.
    void reset();

    //! Content has just finished loading: as reset(), and see "after a load" above. Call it
    //! once, at the end of the load. A later reset() or restore() does not cut that time short.
    void loaded(double nowS);

    //! Start from a remembered state, `ageSeconds` old (then as reset()). True if it was used.
    //! Older than stateExpiryS (or an age or scale that makes no sense): ignored, and the
    //! scale is Config::startScale. A scale out of range is clamped. extraStep only counts
    //! if it is allowed (call allowExtraStep() first) and, unless extraStepFirst, at the floor.
    bool restore(float scale, bool extraStep, double ageSeconds);

    //! Whether the app has an extra step to offer. Overrides Config::extraStep.
    void allowExtraStep(bool on);

    float scale() const { return static_cast<float>(scaleOf(at_.idx)); }
    bool extraStep() const { return at_.extra; }
    //! The last change, by frame() or by one of the calls above.
    const Change& lastChange() const { return last_; }
    //! What to remember for the next start: never a passing state. Only store it when held.
    SavedState stateToSave() const { return saved_; }
    //! The mean frame interval of the last full window.
    double intervalMs() const { return intervalMs_; }
    //! This state is still being tried out (a raise on trial, lowering that has not paid
    //! yet, or a re-test). For what to remember, use stateToSave().
    bool onTrial() const { return trial_ || (lowering_ && !decided_) || climb_; }
    //! Lowering did not pay: missing frames are accepted (see "lowering must pay").
    bool notPixelBound() const { return notPixelBound_; }

    static const char* reasonName(Reason reason);

private:
    struct State {
        int idx = 20;  // the scale in steps of 0.05; floorIdx_ = the floor
        bool extra = false;
        bool operator==(const State& o) const { return idx == o.idx && extra == o.extra; }
    };

    double scaleOf(int idx) const;
    int indexOf(double scale) const;
    bool judges() const { return cfg_.judgeLowering; }
    bool atLastStep() const { return at_.idx <= floorIdx_ && (at_.extra || !extraAllowed_); }

    bool measure(const Frame& f);
    bool evaluate(double ratio, double periodMs, double seconds);
    bool lower(double ratio);
    void hold(double seconds);
    bool loweringPays(double ms);
    bool raise();
    bool afterLoad() const { return lastS_ < loadUntilS_; }
    bool raiseSoon() const { return lastS_ < raiseSoonUntilS_; }
    void raiseFailed();
    void remember(bool asLowest);
    bool climb(bool missing, double seconds);
    bool startClimb(double ms, Reason reason);
    bool endClimb(double ms);
    bool retestDue() const;
    bool lowerAgainDue();
    void forgetTests();
    double longMs() const;
    bool costs(double ms, double fromMs, double startMs) const;
    void notPixelBound(double acceptedMs);
    State raisedOnce(int steps) const;
    bool moveTo(State to, Reason reason);
    void setLast(int fromIdx, Reason reason);
    void clearWindow();

    static constexpr double kNever = -std::numeric_limits<double>::infinity();

    Config cfg_;
    int floorIdx_ = 10;
    bool extraAllowed_ = false;
    State at_;
    Change last_;
    bool report_ = true;        // frame() has yet to tell the app about at_
    double intervalMs_ = 0.0;

    // The open window
    bool hasLast_ = false;      // lastS_ is the frame before this one
    double lastS_ = 0.0;
    double pausedUntilS_ = kNever;
    double sumMs_ = 0.0;
    int frames_ = 0;
    int settle_ = 0;            // frames still in flight at the previous scale
    bool lastWasLong_ = false;

    // Between windows
    int badWindows_ = 0;        // in a row
    double lastBadMs_ = 0.0;    // the interval of the last of them
    double stableS_ = 0.0;      // time without a missing window at this scale

    // Remembering, and the time after a load
    SavedState saved_;
    double heldS_ = 0.0;        // on time at this state, without the time after a load
    double loadUntilS_ = kNever;
    double raiseSoonUntilS_ = kNever;  // the same, but a load soon after another does not extend it
    double belowS_ = 0.0;       // time below saved_ since it held
    bool savedAsLowest_ = false;  // saved_ held only because there was nothing lower

    // Lowering
    bool lowering_ = false;     // it began, and not on time for onTimeS yet
    bool decided_ = false;      // the last step was reached, and it was worth it
    double startMs_ = 0.0;      // t0
    double fitScale_ = 1.0;     // sp, before rounding
    double blockMs_ = 0.0;      // the interval where the steps being counted began
    double stepMs_ = 0.0;       // the interval at the step before
    int noGain_ = 0;            // steps counted: judged together when there are stepsWithoutGain
    double restS_ = 0.0;        // at this state, on time or not
    int agreed_ = 0;            // re-tests in a row that say it is worth being here
    double retestWaitS_ = 10.0;
    bool wasOnTime_ = false;    // for onTimeAgainS, since lowering last began
    double worseMs_ = 0.0;      // the interval one step up, until the next window here (0 = none)
    bool climb_ = false;        // on the way up, for as long as nothing gets worse
    bool retest_ = false;       // ...the first step of it
    State climbFrom_;
    State kept_;                // ...the last step that cost nothing
    double keptMs_ = 0.0;
    double climbStartMs_ = 0.0; // the interval where the way up began...
    double spent_ = 1.0;        // ...and how much longer (a factor) it is at the state it led to
    bool spentDue_ = false;     // ...which is measured there
    static constexpr int kLongWindows = 8;
    double recentMs_[kLongWindows] = {};  // the last windows at this state
    double lowerAgainWaitS_ = 30.0;
    bool again_ = false;        // this lowering is such a try
    int recent_ = 0;            // so many since it got here
    bool notPixelBound_ = false;
    double limitGoneS_ = 2.0;   // on time this long ends it...
    double nextLimitGoneS_ = 2.0;  // ...and this long after the next verdict
    double acceptedMs_ = 0.0;   // ...and the interval that is accepted then

    // Raising
    double waitFactor_ = 1.0;   // the wait, in units of minWaitS (afterLoadWaitS after a load)
    bool coarse_ = true;        // nothing has failed: raise by 0.10
    bool trial_ = false;        // the last raise is still on probation
    double trialS_ = 0.0;
    State trialFrom_;
    bool raised_ = false;       // this scale was reached by a raise...
    double sinceRaiseS_ = 0.0;  // ...this long ago
};

} // namespace dxr
