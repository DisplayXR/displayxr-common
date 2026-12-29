# Automatic render scale: shared test cases

`auto_render_scale_cases.json` describes simulated devices and what an automatic render
scale must do on them. The C++ test (`auto_render_scale_test.cpp`) runs it against
`dxr::AutoRenderScale` (`common/auto_render_scale.h`, which has the rules); a port in
another language runs the same file. The checks are about results and limits (where the
scale ends, how long that takes, how often it moves), not about the exact steps, so a port
may take other steps on the way.

`auto_render_scale_test [cases.json] [--trace]` prints every change with `--trace`.

## Rules a port must match

There are two modes, and every case says which one it is for (`judgeLowering` in its `config`).
The header has all the rules. These are easy to miss.

### The default (`judgeLowering` false)

It is the controller it comes from, step for step. `gs_adaptive_scale.{h,cpp}` is an unchanged copy of that one, for
the test only, and `auto_render_scale_reference_test.cpp` requires the same scale and extra step after every frame of
4000 random device histories. A port can do the same.

1. Two missing windows in a row lower the scale, whatever the last step gained. At the last step nothing more happens.
2. The raise step is 0.05 after a failed raise, and 0.10 again once the wait is back at its shortest. The wait is halved
   when the next raise starts after one that held. A raise also counts as failed when the scale is lowered within 60 s of it.
3. What to remember comes from the controller (stateToSave()): the last state that was on time for `rememberAfterS`
   (30 s) without a missing window or a change, or the last step after `rememberAfterS` there, on time or not. Until there
   is one, it is the state the controller started from, marked as not held.
4. loaded() is reset() plus a time of `afterLoadS` (30 s) that counts nothing towards remembering. In that
   time `afterLoadWaitS` (2 s) takes the place of `minWaitS` as the shortest wait before every raise, and a raise that
   fails doubles the wait but leaves the raise step at 0.10. When the time is over, the wait is counted from `minWaitS`
   again, with the same number of doublings. A reset() or restore() in that time does not end it. A loaded() within
   `afterLoadS` of the one before it extends the time that is not remembered, but not the time with the other raise rules:
   for the raises it is a reset().
5. `held` becomes false again when the scale has been below the remembered state for `rememberAfterS` in total since it held
   (not necessarily in one piece; the extra step counts as below), when the extra step is withdrawn and the state had it, and when
   an extra step is offered and the state was held only as the last step. It stays false until a state holds again.
6. The app is told about the starting state: the first frame() after the start or a restore() reports it.

### Experimental (`judgeLowering` true)

Not for shipping defaults: these rules have only ever seen simulated devices, and each review found some that they left
missing frames. A port does not need them. Rules 1 and the second half of 3 are replaced by:

1. Lowering does not pay when `stepsWithoutGain` (3) steps in a row, from the scale that should fit downward, gained less than
   `gainThreshold` (7 %) together, or all the steps down to the last one did.
2. "Not pixel-bound" ends when the frames have been on time for `onTimeS` (2 s) without a missing window: the
   limit is gone, and later misses are judged from scratch. From the second such verdict in a run on, it takes
   `onTimeAgainS` (10 s), doubled by each further one, up to `maxWaitS`. Only restore() starts that over.
   It also ends when a raise has held, because the accepted interval was measured at another scale, and at reset().
3. Lowering is tried again after misses have been accepted at one scale for `lowerAgainS` (30 s). The wait doubles every time, up
   to `retestMaxS`. The same verdict again does not count as a further one in rule 2.
4. In the `afterLoadS` after a load there is no verdict, no climb and no re-test.
5. The interval that is accepted is the longer of the one lowering started with and the one it ended with: the first
   can be a mixture of good and bad frames.
6. A miss counts as a new start (a new starting scale and interval) only after `onTimeS` on time. Until then it
   belongs to the lowering that is under way.
7. The way up after "not pixel-bound" is always the climb, also after a reset() or a restore(): steps of 0.10 (or the
   extra step off), one window at each. It does not end where lowering began, but at 1 or at a step that costs something.
   A step costs something when the interval gets so much longer than at the step before that going back down gains `gainThreshold`
   (7 %) or more, or when it is more than `climbBudget` (10 %) longer than where the way up began, in two windows in a row.
   Then the scale goes back to the last step that was kept. A re-test that goes on from there has only the rest of the budget:
   what was spent is kept as a factor of the interval, until new lowering, a held raise, reset(), loaded(), restore() or a
   change of allowExtraStep().
   The interval where the way up began is the mean of the last 8 windows there (or as many as there are), or that of the
   moment when it is longer by `gainThreshold`: then a slow spell is on. What was spent is the mean of 8 windows where the climb ended. Once some of it is spent, a step up gets up to 8 windows,
   not two; it ends earlier only when the interval is too long by another `gainThreshold`.
8. The re-test: wherever the scale rests below 1 (or with the extra step on) with frames still missing, a climb starts after
   `retestAfterS` (10 s). Its first step is judged by the mean of two windows (or as in 7, once part of the budget
   is spent). The wait doubles after every climb that a step has
   ended, up to `retestMaxS` (600 s), and the re-tests never stop.
9. Two re-tests that agree confirm a state. One agrees if its first step costs something, and still does (by the
   same two limits) against the first window after going back. reset(), loaded(), restore(), a change of allowExtraStep() and new lowering start the count
   over, and the wait too; new lowering only if the frames had been on time for `onTimeAgainS` in one piece.
10. A state that misses frames is remembered `rememberAfterS` after the last re-test, once it is confirmed. Until then a
   restored one is used, but `held` stays false, so it keeps its old age. When a later re-test finds that the step
   up costs nothing, `held` becomes false again.

On a device that is really too slow the cases allow for the re-tests (a range for the scale and the number of
changes), without prescribing its steps. Cases about one mechanism set `lowerAgainS` very high to keep rule 3 out.

## The file

`{ "schema": 1, "about": ..., "cases": [ ... ] }`. Unknown keys, an event or a check that says nothing, and an event after the end are errors. A case has:

| key | meaning |
|---|---|
| `name` | what the device is |
| `config` | optional; only what differs from the defaults below |
| `device` | the device at the start |
| `events` | optional; what happens, in any order |
| `checks` | what must hold; the case ends at the latest `t` / `to` in here |

**`config`** has the names and defaults of `dxr::AutoRenderScaleConfig`: `floor` 0.5, `startScale` 1,
`judgeLowering` false (the mode; every case gives it), `extraStep` false (the app has an extra step), `extraStepFirst` false, `targetRatio` 1.12,
`gainThreshold` 0.07, `stepsWithoutGain` 3, `worseBy` 0.2, `onTimeS` 2, `onTimeAgainS` 10, `lowerAgainS` 30, `retestAfterS` 10, `retestMaxS` 600, `climbBudget` 0.1, `rememberAfterS` 30,
`afterLoadS` 30, `afterLoadWaitS` 2, `minWaitS` 4, `maxWaitS` 60,
`minPeriodMs` 16.6, `stateExpiryS` 86400.

**`device`**

| key | default | meaning |
|---|---|---|
| `periodMs` | 1000 / 60 | the display period, also passed to the controller with every frame |
| `fixed` | 0 | the part of a frame's cost that no scale changes, in display periods |
| `pixels` | 1 | the cost of the pixels at scale 1, in display periods |
| `extraSaves` | 0 | the share of the pixel cost that the extra step takes away |
| `vsync` | `"buffered"` | `"buffered"`: whole periods with the right mean. `"whole"`: every frame waits for the next refresh. `"off"`: free-running |
| `pacing`, `jitter` | 1, 0 | the interval is multiplied by `pacing + jitter * sin(1.7 * clock)` |
| `ramp` | none | `{ "extra", "forS" }`: after a `load` event the pixels cost more, `1 + extra` times at first, falling in a straight line to 1 after `forS` seconds. Without a load it does nothing |
| `boost` | none | `{ "above", "forS", "cost" }`: while the scale is above `above`, a frame costs `cost` periods for the first `forS` seconds |

Costs are in display periods: an event that changes `periodMs` has to change the costs too
if the work is to stay the same.

The cost has one more input, `count` (0 to 1): the share of the content that is drawn. It is
not in the file. It belongs to the controller under test: one that also lowers the amount of
content puts its current value there. For `dxr::AutoRenderScale` it is always 1, and
its extra step is modelled by `extraSaves`.

**`events`**: each has a time `t` in seconds, and one or more of these, applied in this order.
With `"everyS": x, "times": n` the event happens n times, at `t + k * x` for k = 0 .. n - 1.

| key | meaning |
|---|---|
| `device` | changes the keys given; the others stay |
| `pause` | `{ "forS" }`: pause(clock, forS) |
| `reset` | `true`: reset(); `false` does nothing |
| `load` | `true`: loaded(clock) (`false` does nothing), and the device's `ramp` starts here (again) |
| `allowExtraStep` | true / false |
| `restore` | `{ "scale", "extraStep", "ageS" }` |
| `frames` | `{ "count", "intervalMs", "periodMs", "pauseS" }`: that many frames with this interval, whatever the device. `periodMs` (default: the device's) is what the controller is told; 0 = unknown. With `pauseS`, pause(clock, pauseS) before each one |

**`checks`** come in two kinds. Ranges are `[min, max]`, both included; scales have a tolerance of 0.0001.

- At a time: `t`, and any of `scale` (range), `extraStep`, `intervalMs` (range), `reason` (of the last change,
  including those made by restore(), reset() and allowExtraStep(false)), `remembered`: what the controller
  would save, `{ "scale": range, "extraStep", "held" }`, of which the last two are optional.
- Over a time: `from`, `to`, and any of `scale` (range of every frame's scale), `extraStep` (at every frame),
  `changes` (range: how many frames changed the scale or the extra step; the report of the starting state is not one), `reasons` (per reason: range of how many),
  `remembered` (`{ "scale": range }`, at every frame), `missing` (range: the share of the time in which frames are missed, 0 to 1.
  The frames are taken in blocks of at least 6 frames and at least 30 display periods; in a missing block the mean interval is above
  1.12 periods. A block that is not full at the end does not count).
  A frame counts if `from <= clock <= to`, with the clock and the state after that frame.

Reasons: `Start`, `Missed`, `RaiseTrial`, `RaiseFailed`, `NotPixelBound`, `Retest`, `Restored`, `Reset`, `ExtraStepOff`.

## The loop

All numbers are 64-bit floats. `clock`, `debt` and `boosted` start at 0, and there is no `loadedAt`
until the first `load` event sets it to the clock. Sort events and point checks by time (stable).

```
repeat:
    do everything that is due (time <= clock), in order of time;
        at the same time, checks come before events
        ("frames" events move the clock, which can make more things due)
    if clock >= end of the case: stop
    device frame:
        s = round(scale * 1000) / 1000                 // the same number in every language
        px = pixels * s * s * count                    // count: see above, 1 here
        if the extra step is on: px = px * (1 - extraSaves)
        if there is a ramp, and a loadedAt:
            px = px * (1 + ramp.extra * max(0, 1 - (clock - loadedAt) / ramp.forS))
        cost = fixed + px
        high = there is a boost, and s > boost.above
        if high and boosted < boost.forS: cost = boost.cost
        n = max(1, cost - 0.000001)                    // in display periods
        if vsync is "buffered":
            debt = debt + n                            // render time not yet shown
            n = floor(debt + 0.000000001)
            debt = debt - n
        if vsync is "whole": n = ceil(n)
        n = n * (pacing + jitter * sin(clock * 1.7))   // the clock before this frame
        interval = n * periodMs
        frame(interval, periodMs)
        boosted = high ? boosted + interval / 1000 : 0

frame(interval, period):
    clock = clock + interval / 1000
    changed = controller.frame(now = clock, periodMs = period)
```

`"buffered"` is a queue of finished frames: one that is over budget skips a refresh now and then, so
the intervals are whole periods and their mean is the cost. The C++ test also checks that an app
that only listens to frame() always has the right state, and has a few tests of its own for what depends on the exact steps.
