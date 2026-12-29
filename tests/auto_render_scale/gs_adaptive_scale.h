// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
//
// TEST REFERENCE ONLY, not part of the library: an unchanged copy of the controller that
// dxr::AutoRenderScale comes from (displayxr-demo-gaussiansplat v1.34.0, 3dgs_common/gs_adaptive_scale.h).
// auto_render_scale_reference_test.cpp compares the two. Do not edit.
/*!
 * @file
 * @brief  Automatic render scale: lowers the scale each view renders at until the
 *         frames arrive in time (then caps the splat size), and carefully tries to raise it again.
 *
 * Fed once per rendered frame with the time and the display period. The answer, scale(), is a multiple of 0.05 in [0.5, 1].
 *
 * Measuring. The mean frame interval over a window of 30 frames (or half a second,
 * at least 6 frames, on a slow device), against the display period:
 * above 1.12x the period, frames are being missed. Anything up to that is on time:
 * a device that paces normally can sit a few percent above its period.
 * A single frame above 4x the period is a hitch, not a measurement: it is dropped.
 *
 * Lowering. Two missing windows in a row lower the scale. The cost is taken as
 * proportional to scale squared, so a large miss takes a large step.
 *
 * The cap. Where a few very large splats are the cost, fewer pixels are not enough.
 * Two more missing windows AT the floor turn on capped(): the caller then limits how
 * large one splat may be drawn (kSplatCap). It is one more step below the floor scale,
 * so it is only ever on there, and the first raise from it is "cap off, same scale",
 * a trial like every other.
 *
 * Raising. Vsync hides how much time is left over, so a raise is a trial. After
 * `wait` seconds on target (4 at first) the scale goes one step up; if frames are
 * then missed, it goes back at once and `wait` doubles, up to 60 s. A raise that
 * holds halves it again. While nothing has failed yet a step is 0.10, else 0.05.
 * The GPU time is no input, on purpose: a GPU that is not busy lowers its clock, so
 * its times sit near the period at any scale and say nothing about the room left.
 *
 * A new scene (reset()) KEEPS the scale and starts the wait over. Going back to 1
 * would show a slower GPU's user a sharp, stuttering second at every scene; from
 * the kept scale a lighter scene climbs in a few small steps instead.
 *
 * Pure C++ (no Vulkan, no platform): gs_adaptive_scale_test simulates devices.
 */
#pragma once

class GsAdaptiveScale {
public:
    struct Frame {
        double nowS = 0.0;       //!< monotonic time, seconds
        double periodMs = 0.0;   //!< the display period; <= 0 = unknown (ignored)
    };

    //! The cap that goes with capped(): a splat's radius, as a fraction of the view height.
    static constexpr float kSplatCap = 0.10f;

    //! Once per rendered frame. True when scale() or capped() changed.
    bool frame(const Frame& f);

    //! Ignore everything until `nowS + forS`. Call it every frame while something
    //! other than the splats decides the frame rate (a load, a covered scene), and
    //! once after a resume. What was learned so far is kept.
    void pause(double nowS, double forS = 1.0);

    //! A new scene: keep the scale, measure afresh, try to raise soon.
    void reset();

    //! Start from a remembered state (then as reset()). A scale out of range is clamped.
    void restore(float scale, bool capped);

    //! False: never cap (the user fixed the cap by hand). Default true.
    void allowCap(bool on);

    float scale() const { return scaleOf(idx_); }
    bool capped() const { return idx_ == kCapIdx; }
    //! The last raise is still being tried out: not a state worth remembering.
    bool onTrial() const { return trial_; }
    //! The scale before the last change, and the mean interval that caused it.
    float previousScale() const { return scaleOf(prevIdx_); }
    double intervalMs() const { return intervalMs_; }

private:
    static constexpr int kStepsPerUnit = 20;  // steps of 0.05
    static constexpr int kMaxIdx = 20;        // 1.0
    static constexpr int kFloorIdx = 10;      // 0.5
    static constexpr int kCapIdx = 9;         // 0.5 and the cap
    static constexpr double kMinWaitS = 4.0;
    static constexpr double kMaxWaitS = 60.0;

    static float scaleOf(int idx) { return (float)(idx < kFloorIdx ? kFloorIdx : idx) / kStepsPerUnit; }
    bool evaluate(double ratio, double seconds);
    bool raise();
    void raiseFailed();
    bool moveTo(int idx);
    void clearWindow();

    bool capAllowed_ = true;
    int idx_ = kMaxIdx;
    int prevIdx_ = kMaxIdx;
    double intervalMs_ = 0.0;

    // The open window
    double lastS_ = -1.0;
    double pausedUntilS_ = -1.0;
    double sumMs_ = 0.0;
    int frames_ = 0;
    int settle_ = 0;           // frames still in flight at the previous scale
    bool lastWasLong_ = false;

    // Between windows
    int badWindows_ = 0;       // in a row
    double stableS_ = 0.0;     // time without a missing window at this scale

    // Raising
    double waitS_ = kMinWaitS;
    bool coarse_ = true;       // nothing has failed: raise by 0.10
    bool trial_ = false;       // the last raise is still on probation
    double trialS_ = 0.0;
    int trialFrom_ = kMaxIdx;
    bool raised_ = false;      // this scale was reached by a raise...
    double sinceRaiseS_ = 0.0; // ...this long ago
};
