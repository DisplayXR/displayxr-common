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
 * 0.5), rounded down to a step, and at least one step.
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
 * LOWERING MUST PAY. If fewer pixels do not shorten the frame interval, pixels are not
 * the limit (the CPU, a decoder, a display paced at half rate), and a low scale only
 * costs sharpness. Where lowering begins, its scale s0 and interval t0 are kept, and
 *
 *     sp = s0 * sqrt(1 / (t0 / period)), rounded down to a step
 *
 * is the scale at which the frame should fit, by the same cost model. Each step is
 * measured when two windows in a row still miss there (t = the mean of the two), and
 * its gain is taken against the step before it. Lowering does not pay when
 *   - stepsWithoutGain (3) steps in a row, at or below sp, each gained less than
 *     gainThreshold (7 %). Steps ABOVE sp are not judged: with vsync the interval can
 *     move in whole periods, so "no gain yet" is normal on a device that will fit
 *     lower down; or
 *   - the last step is reached and the total gain against t0 is less than gainThreshold.
 *     If sp (before rounding) is below the floor, only this one decides.
 * Lowering is over when the frames have been on time for onTimeS (2 s). Until then a miss
 * belongs to the lowering that is under way; after that it is a new start (new s0, t0).
 *
 * NOT PIXEL-BOUND. When lowering does not pay, the scale (and the extra step) goes back to
 * s0 at once (Reason::NotPixelBound), and the longer of t0 and the last t becomes ta, the
 * interval to live with. It is NOT retried on a timer, since each try is a visible loss of
 * sharpness that buys nothing.
 * Lowering starts again when two windows in a row are more than worseBy (20 %) longer
 * than ta, or once this state has ended. It ends
 *   - when the frames have been on time for onTimeS (2 s) without a miss: the limit is gone.
 *     From the second such verdict on it takes onTimeAgainS (10 s), doubled by every
 *     further one, up to maxWaitS, so that a limit that comes and goes does not make the
 *     scale go up and down with it. Only restore() starts this over;
 *   - when a raise has held: ta was measured at another scale;
 *   - at reset().
 *
 * THE RE-TEST. A slow spell at the wrong moment (t0 was measured in it) looks like
 * lowering that pays, and a remembered last step can come from another day. So the last
 * step is tested once if frames still miss there: retestAfterS (10 s) after it was reached,
 * two misses in a row take the scale ONE step up (0.10, or the extra step off;
 * Reason::Retest). That stutters less than a jump on a device that really is slow. The
 * mean of the last two windows at the last step is the reference, and two windows are
 * taken after the step. If their mean is
 *   - longer by gainThreshold (7 %) or more: the last step is worth it. The scale goes back
 *     to it (Reason::RaiseFailed). If the first window there is shorter again by the same
 *     factor, it is CONFIRMED: no more tests;
 *   - else the verdict is "not pixel-bound", and the scale climbs all the way up in steps of
 *     0.10 (Reason::NotPixelBound), with no wait but the settle frames and one window at
 *     each. Two windows in a row that are longer than the reference by gainThreshold end
 *     the climb: back to the last step, as above (vsync had hidden the cost of one step).
 * A window on time in between becomes the reference. After a test that confirmed nothing
 * the next one comes after another retestAfterS.
 * The test is due again after reset(), loaded(), restore() and allowExtraStep() with a new
 * value, and when lowering starts anew after frames that were on time.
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
 * kept scale a lighter scene climbs in a few small steps instead. If lowering was under way
 * and not decided, the scale it began at is not forgotten: "not pixel-bound" still goes
 * back to that one, however many resets come in between. (For a re-test or a climb that is
 * cut short it is 1.)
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
 *
 * WHAT TO REMEMBER. The scale of the moment can be a passing one, so the controller says
 * what to save: stateToSave() is the last state that was on time for rememberAfterS (30 s)
 * without a miss or a change. Time within afterLoadS of a load does not count.
 * Until a state has held like that it is the one the controller started from, with
 * held = false: then leave what is stored, and its age, as they are.
 * The last step need not be on time: a device that misses frames even there would
 * otherwise start at full scale, and stutter, every time. To have stayed there for
 * rememberAfterS is enough, but only once the re-test has confirmed it, and counted from
 * then. That also holds for a last step that was restored: until it is confirmed it
 * keeps its old age.
 *
 * WHEN THE APP MUST CALL pause(), because something other than the drawing decides the
 * frame rate:
 *   - while content loads (every frame of it);
 *   - while the window is covered, minimized or in the background;
 *   - at the first frames after a resume;
 *   - at a 2D/3D switch;
 *   - when the display's refresh rate changes.
 *
 * tests/auto_render_scale/ holds the behaviour as JSON cases (simulated devices) for
 * this class and for ports to other languages.
 */

#pragma once

#include <limits>

namespace dxr {

struct AutoRenderScaleConfig {
    double floor = 0.5;              //!< the lowest scale
    double startScale = 1.0;         //!< without a remembered state
    bool extraStep = false;          //!< the app has an extra step to offer
    bool extraStepFirst = false;     //!< it comes before the scale steps, not after them
    double targetRatio = 1.12;       //!< x the period: above it frames are being missed
    double gainThreshold = 0.07;     //!< a step that shortens the interval by less gained nothing
    int stepsWithoutGain = 3;        //!< so many in a row: pixels are not the limit
    double worseBy = 0.20;           //!< then lower again only when the interval grew by this
    double onTimeS = 2.0;            //!< on time this long: lowering, or "not pixel-bound" (the first time), is over
    double onTimeAgainS = 10.0;      //!< the same for "not pixel-bound" from its second time in a run on
    double retestAfterS = 10.0;      //!< at the last step and still missing: is it worth being there?
    double minWaitS = 4.0;           //!< on target before a raise...
    double maxWaitS = 60.0;          //!< ...doubling up to this
    double rememberAfterS = 30.0;    //!< on time (or at the last step) this long: worth remembering
    double afterLoadS = 30.0;        //!< how long loaded() has an effect
    double afterLoadWaitS = 2.0;     //!< takes the place of minWaitS in that time
    double minPeriodMs = 16.6;       //!< a shorter display period counts as this; 0 = off
    double stateExpiryS = 86400.0;   //!< an older remembered state is ignored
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
        NotPixelBound,  //!< lowering did not pay: back to where it began, or a step on the way up
        Retest,         //!< still missing frames at the last step: one step up, to see if it matters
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
        bool held = false;  //!< it has held since the start or restore(): save it (age 0)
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
    //! Lowering did not pay here: missing frames are accepted (see "lowering must pay").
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
    bool atLastStep() const { return at_.idx <= floorIdx_ && (at_.extra || !extraAllowed_); }

    bool measure(const Frame& f);
    bool evaluate(double ratio, double periodMs, double seconds);
    bool lower(double ratio);
    void hold(double seconds);
    bool loweringPays(double ms);
    bool raise();
    bool afterLoad() const { return lastS_ < loadUntilS_; }
    void raiseFailed();
    bool climb(bool missing, double seconds);
    void stopClimb();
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

    // Lowering
    bool lowering_ = false;     // since start_, and not on time for onTimeS yet
    bool decided_ = false;      // the last step was reached, and it was worth it
    State start_;
    double startMs_ = 0.0;      // t0
    double fitScale_ = 1.0;     // sp, before rounding
    double stepMs_ = 0.0;       // the interval at the step before
    int noGain_ = 0;            // steps in a row without a gain
    bool unproven_ = false;     // reset() came before it was decided: start_ is still where it began
    double lastStepS_ = 0.0;    // at the last step, on time or not
    bool confirmed_ = false;    // the re-test showed that the last step is worth it
    bool climb_ = false;        // the re-test, and the way up if nothing gets worse
    double climbMs_ = 0.0;      // ...and the interval that may not get worse
    double worseMs_ = 0.0;      // ...and the one that did, until it is confirmed (0 = none)
    State climbFrom_;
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
