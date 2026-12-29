<picture>
  <source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/DisplayXR/displayxr-runtime/main/doc/displayxr_white.png" width="100">
  <source media="(prefers-color-scheme: light)" srcset="https://raw.githubusercontent.com/DisplayXR/displayxr-runtime/main/doc/displayxr.png" width="100">
  <img alt="DisplayXR" src="https://raw.githubusercontent.com/DisplayXR/displayxr-runtime/main/doc/displayxr.png" width="100">
</picture>

# displayxr-common

Shared native helper code for the [DisplayXR](https://github.com/DisplayXR/displayxr-runtime) ecosystem — the **canonical, versioned home** for the off-axis Kooima projection math and the C++ app scaffolding that were previously copy-vendored across the runtime test apps, the demos, and the Unreal/Unity plug-ins ([#396](https://github.com/DisplayXR/displayxr-runtime/issues/396)).

It exposes these CMake targets:

- **`displayxr::math`** — pure-C off-axis Kooima projection (display-centric + camera-centric rigs, FOV + matrices). Implements the [Kooima algorithm](http://csc.lsu.edu/~kooima/articles/genperspective/) — perspective-correct multiview 3D for physical displays with eye tracking. Linked by **everything**, including the Unity/Unreal engine plug-ins.
- **`displayxr::common`** — C++17 app scaffolding (depends on `displayxr::math`): logging, Win32 input + window management, gamepad actions on `/user/gamepad`, OpenXR session/swapchain/frame lifecycle, D2D/DirectWrite text + HUD rendering, the D3D11 reference renderer, window-space-layer UI helpers, the thin app-side atlas-capture helper, and the vendored stb image headers. Linked by **C++ apps only** (runtime test apps, standalone demos) — not by engines.
- **`displayxr::csd`** — client-side window chrome: the ONE header-bar painter for weaving desktop windows (metrics, hit testing, interaction state, and a premultiplied RGBA raster: a translucent dark material with 14 px rounded top corners, tunable through one `Style`). Window-system neutral and OpenXR-free; the X11 / Wayland glue stays with whoever owns the window. See [Client-side window chrome](#client-side-window-chrome-csd_titlebarh).
- **`displayxr::auto_render_scale`** — `dxr::AutoRenderScale`, the automatic render scale: lowers the scale the views render at until the frames arrive in time, and carefully raises it again. Content-neutral, pure C++17, every platform; also linked by `displayxr::common`. See [Automatic render scale](#automatic-render-scale-auto_render_scaleh).
- **`displayxr::browser`** — the content browser shared by the viewers (media player, model viewer, splat viewer, a shell file picker): the item type, the content-provider interface, the library that sorts items into sources and folders, the grid layout, touch scrolling with fling, and the thumbnail slot cache. It draws nothing: `GridView` says which tiles are on screen and where, and the host paints them with its own UI. No UI library, no graphics API, no OpenXR; builds for Windows, macOS, Linux and Android. See [Content browser](#content-browser-displayxrbrowser-commonbrowser).
- **`displayxr::ui`** — the responsive control kit shared by the viewers: theme tokens, size classes in dp, safe-area insets, a top bar and a dock with priority folding into More, sheets (a bottom sheet on touch, a popover on desktop), a help sheet the app fills, the 2D | 3D switch wired to `dxr::ModeSwitch`, tooltips that name the key, and auto-hide in 3D. Apps pass their controls as data and get presses back; the kit draws nothing app-specific. The layout half (`displayxr::ui_layout`) is pure C++17 and tested headless; the drawing half adds Dear ImGui + Vulkan. See [Viewer control kit](#viewer-control-kit-displayxrui-commonui).

## What It Does

Given a viewer's eye positions and a physical display's dimensions, this library computes **asymmetric frustum projection matrices** that produce geometrically correct 3D. Each eye gets a different frustum that accounts for its off-axis position relative to the display surface.

```
         Eye (tracked)
          \
           \  ← asymmetric frustum
            \
    ┌────────┴────────┐
    │  Physical Display │   ← known size in meters
    └─────────────────────┘
```

This is fundamentally different from symmetric projection (which assumes the viewer is centered) and is required for autostereoscopic/lenticular 3D displays.

## Two Pipelines

### Display-Centric (`display3d_view.*`)

The physical display is the reference frame. The library maps the display into your app's virtual world and computes view + projection matrices from each eye's position relative to the screen surface.

**Use when:** Your app has a concept of a "virtual display" — the screen is a window into a 3D world, and the viewer looks through it.

```c
Display3DTunables tunables = {
    .ipd_factor = 1.0f,              // full stereo separation
    .parallax_factor = 1.0f,         // full eye tracking
    .perspective_factor = 1.0f,      // 1:1 perspective
    .virtual_display_height = 0.5f   // display is 0.5 app-units tall
};

Display3DScreen screen = { .width_m = 0.344f, .height_m = 0.194f };

Display3DView views[2];
display3d_compute_views(
    eye_positions, 2,   // N eye positions from tracker
    &nominal_viewer,    // default viewer position
    &screen,            // physical display dimensions
    &tunables,
    &display_pose,      // display position/orientation in world
    near_offset,        // ZDP-anchored clip: near = ez - near_offset (in vH units)
    far_offset,         //                    far  = ez + far_offset (0 => far at ZDP)
    0,                  // vulkan_flip_y: 0 = clean +Y-up world frame; 1 = mirror for Vulkan render
    views               // output: view + projection matrices, resolved near_z/far_z, per eye
);
```

### Camera-Centric (`camera3d_view.*`)

The app defines a virtual camera (position, orientation, vFOV) and eye tracking produces per-eye asymmetric views around that camera. The convergence distance controls where left/right views overlap.

**Use when:** Your app has a traditional camera (FPS game, 3D viewer) and you want to add eye-tracked stereo without rethinking your rendering pipeline.

```c
Camera3DTunables tunables = {
    .ipd_factor = 1.0f,
    .parallax_factor = 1.0f,
    .inv_convergence_distance = 2.0f,  // converge at 0.5m
    .half_tan_vfov = 0.577f            // 60 degree vFOV
};

Camera3DView views[2];
camera3d_compute_views(
    eye_positions, 2,
    &nominal_viewer,
    &screen,
    &tunables,
    &camera_pose,       // camera position/orientation in world
    near, far,
    views
);
```

## Eye Factor Processing

Both pipelines share a common first stage that processes raw eye positions:

1. **IPD Factor** (`ipd_factor`, 0-1) — scales the inter-eye distance around the midpoint. 0 = mono (both eyes at center), 1 = full physical IPD.

2. **Parallax Factor** (`parallax_factor`, 0-1) — lerps the eye center toward the nominal (default) viewer position. 0 = no head tracking (fixed viewpoint), 1 = full tracking.

These factors are applied before the view/projection computation, allowing smooth transitions between mono/stereo and tracked/untracked modes.

## Files

| File | Description |
|------|-------------|
| `include/display3d_view.h` | Display-centric API — structs + declarations (incl. `display3d_compute_center_view`, `display3d_selftest`) |
| `include/display3d_view.c` | Display-centric implementation |
| `include/camera3d_view.h` | Camera-centric API — structs + declarations |
| `include/camera3d_view.c` | Camera-centric implementation |
| `include/projection_depth.h` | `convert_projection_gl_to_zero_to_one()` — remap the GL `[-1,1]` clip-depth to `[0,1]` for D3D/Vulkan/Metal consumers (GL needs none) |

> `leia_math.h` (a Windows-only, DirectXMath/C++ Leia SDK reference example) is intentionally **not** part of `displayxr::math` — it isn't portable pure-C math and stays app-local.

## `displayxr::common` — C++ app scaffolding

The `common/` directory is the lib's second target (epic #396 W4, re-scoped [#393](https://github.com/DisplayXR/displayxr-runtime/issues/393)): the application plumbing that was copy-vendored (and drifting) across the runtime's `test_apps/common/` and both standalone demos. **Single target, platform-gated sources** — Windows consumers get the full stack; Apple consumers get the cross-platform subset plus the macOS HUD/capture helpers.

| Component | Files | Platform |
|-----------|-------|----------|
| Logging (`%LOCALAPPDATA%\DisplayXR\<app>` file log) | `logging.{h,cpp}` | Windows |
| Win32 input (WASD/mouse/mode keys → request flags) | `input_handler.{h,cpp}` | Windows |
| Win32 window + monitor management | `window_manager.{h,cpp}` | Windows |
| OpenXR session/swapchain/frame lifecycle (`XrSessionManager`) | `xr_session_common.{h,cpp}` | Windows |
| D2D/DirectWrite text + buttons | `text_overlay.{h,cpp}` | Windows |
| CPU-readable HUD (side D3D11 device — usable from GL/VK/D3D12 apps too) | `hud_renderer.{h,cpp}` | Windows |
| CoreText/CoreGraphics HUD | `hud_renderer_macos.{h,mm}` | macOS |
| D3D11 reference renderer (cube/grid/textures, mip chains) | `d3d11_renderer.{h,cpp}`, `mip_chain.h` | Windows |
| Window-space-layer UI helpers (pure OpenXR) | `xr_window_space_hud.{h,cpp}` | both |
| App-side atlas-capture helper (filename numbering, flash overlay, `RequestRuntimeAtlasCapture`) | `atlas_capture.{h,cpp}`, `atlas_capture_macos.mm` | both |
| Color-swapchain format policy: the sRGB-vs-UNORM rule + the scene-linear decision it drives (ADR-021 / [#1589](https://github.com/DisplayXR/displayxr-runtime/issues/1589)) | `color_policy.{h,cpp}` | both |
| Display-referred **clear** policy: per-API, per-TARGET ([#1647](https://github.com/DisplayXR/displayxr-runtime/issues/1647)) — the rule, plus wrappers for Vulkan / D3D12 / GL / D3D11 | `clear_policy.h`, `vk_clear.h`, `d3d12_clear.h`, `gl_clear.h`, `d3d11_renderer.{h,cpp}` | both |
| View parameter struct | `view_params.h` | both |
| stb image (read+write headers + the **only** implementation TUs) | `stb_image*.h`, `stb_image_impl_macos.cpp` | both |
| dGPU hint (`NvOptimusEnablement`, force-included into consumer EXEs) | `optimus_dgpu_hint.c` | Windows |
| Workspace-manifest CMake helper (`displayxr_install_manifest()`) | `displayxr_manifest.cmake` | both |
| Viewer launch contract: `--transparent/--rect/--src/--vh/...` flags + the `displayxr-view:` URL, parsed and policy-checked (loopback-only http, no local files from a protocol launch) | `launch_args.h` | both (Win32 command-line entry) |
| Asset download to `%LOCALAPPDATA%\DisplayXR\<app>\cache\<sha1>.<ext>` (WinHTTP, size cap, no downgrade redirects, extension from path/Content-Type/magic) | `url_fetch.{h,cpp}` | Windows (pure helpers: both) |
| `displayxr-view:` protocol: per-user self-registration, sibling-viewer forward by `type=`, single-instance `WM_COPYDATA` hand-off | `view_protocol.h` | Windows |
| Rear-depth-budget clip policy: near/far/clipFar from `XrRearDepthBudgetDXR` (+ pre-extension fallback) | `clip_policy.h` | both |
| Content-bounds ROI for the rear-depth budget: project a world-space AABB to a canvas-normalised rect, rebase a zoned app's rect into window space, chain it as `XrContentBoundsDXR` | `content_bounds.h` | both |
| Content-MASK ROI for the rear-depth budget: any-coverage downsample of the app's own silhouette/alpha coverage onto the extension's cell grid (whole-window or zone-placed), union, cell count, chain it as `XrContentMaskDXR` | `content_mask.h` | both |
| **Smooth 2D↔3D transitions**: `dxr::ModeSwitch` — eases the stereo disparity around every rendering-mode switch and sequences the request (see [below](#smooth-2d3d-transitions-mode_switchh--every-app-every-platform)); `XrSessionUpdateModeSwitch()` is the Windows wrapper | `mode_switch.h` (header-only), `xr_session_common.{h,cpp}` | both (also `displayxr::rules`, so Linux/Android legs and engine ports get it) |
| **Rendering-mode table**: `dxr::ModeTable` — the enumerated modes looked up by meaning (`flat()` / `stereo()`), the two-mode contract's key policy, modeIndex kept as reported (see [below](#rendering-modes-one-2d-mode-one-3d-mode-mode_tableh)); `XrSessionRefreshRenderingModes()` is the Windows wrapper | `mode_table.h` (header-only), `xr_session_common.{h,cpp}` | both (also `displayxr::rules`; needs the OpenXR + `XR_DXR_display_info.h` headers) |
| View-configuration opt-in: `DxrSelectViewConfigType()` — begin the session with `PRIMARY_MULTIVIEW_DXR` when the runtime advertises it; `DxrAliasInactiveViews()` — submit every located view, aliasing the ones the active mode does not use (ADR-041) | `dxr_view_config.h` | both (also `displayxr::rules`, so Linux/Android legs get it) |
| Vulkan **frame ring**: N frames in flight (default 3), ONE `vkQueueSubmit` per frame, per-slot command buffer + fence + dynamic-offset UBO slice allocated once, tile barriers, deferred deletion, one named blocking escape hatch (`submitImmediate`) — see *Vulkan frame discipline* below | `vk_frame_ring.h` | all (also `displayxr::rules`, so Linux/Android legs get it; needs `<vulkan/vulkan.h>`) |
| Vulkan overlay kit: content-hash-gated layer uploads (`CachedLayerUploader`) + fence-pipelined readbacks (`PipelinedReadback`), each with ONE reused command buffer ([runtime#837](https://github.com/DisplayXR/displayxr-runtime/issues/837)) | `vk_overlay_kit.h` | all (needs `<vulkan/vulkan.h>`) |
| Depth-aware cursor (`XR_DXR_cursor_depth` v5, ADR-046 Amendment 2): `dxr::CursorDepth` — pointer -> canvas UV, footprint rays through last frame's views, nearest hit, struct chaining, OS cursor hidden exactly while the runtime draws; `dxr::cursorFootprintRays()` | `cursor_depth.h` (+ `cursor_depth_win32.cpp`, `cursor_depth_macos.mm`, header-only `cursor_depth_x11.h`) | core: all (also `displayxr::rules`); adapters: Win32, macOS, X11 |
| **Display-rig app on a VR headset** (the headset's own OpenXR runtime, no `XR_DXR_*` extension): the rig's display becomes a panel standing in the room (`PlaceHeadsetPanel`), and the located eyes map into the app's world through it (`HeadsetViewToRig`, inverse `RigPoseToHeadset`), so the app keeps its rig render path. Also near/far in room distances (`HeadsetClipPlanes`), the side-by-side size from the headset's recommendation (`HeadsetAtlasSize`) and the gate (`UseHeadsetViews`). Render with the mapped views, submit the located ones | `headset_view.h` (header-only) | all (also `displayxr::rules`) |
| **Robust load-time framing** of a mesh: `dxr::RobustFrameSampler` samples the surface uniformly by triangle AREA (65,536 fixed-seed samples) and returns the turn pivot (median x, box-centre y, median z), the zero-disparity depth (75th-percentile z, so ~25% of the surface is in front of the glass) and the 1st..99th-percentile extent; the subject turns about the pivot while a separate slide places the screen plane (the two are separate on purpose): `dxr::RobustScreenPlaneShiftForView()` measures the 5th..95th-percentile depth range along the current view axis on the first 2048 samples (`samplePoints()`) and puts a third of it in front of the glass at every orientation, `dxr::RobustScreenPlaneShift()` is the fixed rest-pose slide to the 75th percentile; and `dxr::RobustFitExtent()` caps the trim so the full box, measured about the pivot, never exceeds 90% of the viewport. A thin outlier (tail, antenna) no longer drags the scale, the pivot or the screen plane. Shared by the native model viewer and the web SDK's `addModel` ([modelviewer#192](https://github.com/DisplayXR/displayxr-demo-modelviewer/issues/192), [web#327](https://github.com/DisplayXR/displayxr-web/issues/327)); the header spells the sampling out exactly so a port frames identically. Feeds `AutoFitVHeight` (`auto_fit.h`) | `robust_frame.h` (header-only) | all (also `displayxr::rules`) |
| Validated glTF 2.0 accessor reader: `dxr::gltf::ReadFloats` (every componentType, normalized scaling, sparse, no-bufferView zeros), `ReadIndices` / `ReadJoints` (range-checked), `CheckAnimationSampler` — every index and byte range checked before a read, failures return `false` + a reason. Template over the model type (tinygltf member names), so common takes no tinygltf dependency | `gltf_accessor.h` (header-only) | all (also `displayxr::rules`) |

**Divergence policy:** behavior differences between consumers are parameterized at the call site (e.g. `InputState::hudToggleRequiresShift`, `EndFrame(..., projectionLayerFlags)`) — never `#ifdef APP` in the lib. Request-flag fields that only one app consumes (file picker, clip playback, transparency toggle) are fine: unconsumed flags are inert.

**stb ownership:** the lib owns exactly one `STB_IMAGE_IMPLEMENTATION` and one `STB_IMAGE_WRITE_IMPLEMENTATION` TU per platform (Windows: `d3d11_renderer.cpp` / `atlas_capture.cpp`; Apple: `stb_image_impl_macos.cpp` / `atlas_capture_macos.mm`). Consumers must not define them.

### Opting in to `PRIMARY_MULTIVIEW_DXR` (`dxr_view_config.h`)

**The runtime contract** (runtime [#1486](https://github.com/DisplayXR/displayxr-runtime/issues/1486) /
[#1500](https://github.com/DisplayXR/displayxr-runtime/pull/1500)): `XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO`
now means **exactly 2 views** — `xrEnumerateViewConfigurationViews` / `xrLocateViews` report 2, and an
`xrEndFrame` whose projection layer carries more is rejected with `XR_ERROR_VALIDATION_FAILURE`. The device's
MAX view count across rendering modes moved to a second view configuration,
`XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MULTIVIEW_DXR` (`XR_DXR_display_info.h`, `SPEC_VERSION` 19), which
`xrEnumerateViewConfigurations` advertises **only** when the instance enabled `XR_DXR_display_info`. It is
fixed for the instance lifetime (4 on `sim_display`, 2 on a stereo panel).

So **any** app whose per-frame view count comes from the active DXR rendering mode (the Ctrl+Shift+3 / 2 / 1 mode keys, or 2-8 on an older multi-mode runtime,
`xrEnumerateDisplayRenderingModesDXR`) or that sizes zone tiles from the reported view count must begin its
session with `PRIMARY_MULTIVIEW_DXR` — otherwise it goes black in `sim_display`'s Quad mode, which is always
enumerable on a dev box. An app hardcoded to 2 views stays on `PRIMARY_STEREO` and needs none of this.

**The opt-in is app-called, not automatic**: this lib never creates the instance, system or session, so it
cannot enable `XR_DXR_display_info` or pick the configuration on the app's behalf. One line in the app's
`InitializeOpenXR()`, after `xrGetSystem()` and **before** the first `xrEnumerateViewConfigurationViews()`:

```cpp
#include "dxr_view_config.h"

xr.viewConfigType = DxrSelectViewConfigType(xr.instance, xr.systemId);   // ← the opt-in
LOG_INFO("View configuration: %s", DxrViewConfigTypeName(xr.viewConfigType));
```

`XrSessionManager::viewConfigType` then threads that same value through every view-configuration-typed call the
lib makes on the app's behalf — `xrEnumerateEnvironmentBlendModes`, `XrSessionBeginInfo::primaryViewConfigurationType`,
`XrViewLocateInfo::viewConfigurationType` — so the one assignment is the whole Windows change. An app that
carries its own session code (the macOS / Linux / Android legs) takes the header from `displayxr::rules` and
assigns its own variable; `grep PRIMARY_STEREO` per leg and account for every hit — a struct default staying
`PRIMARY_STEREO` is the intended fallback initialiser, but a *typed call site* still naming it is a bug.

The probe is safe to call unconditionally: it enumerates once and returns `PRIMARY_STEREO` on every other path
(older runtime, extension not enabled, enumerate failure, null handles), so the same binary keeps working
against a pre-#1486 runtime. Locate into an `XRT_MAX_VIEWS` (8) wide buffer.

**Submit every located view (ADR-041, runtime [#1612](https://github.com/DisplayXR/displayxr-runtime/issues/1612)).**
Under `PRIMARY_MULTIVIEW_DXR` the located view count is fixed for the session; what changes per frame is how
many of those views the active rendering mode uses (1 in a 2D mode). Every `xrEndFrame` projection layer must
still carry **all** located views — a runtime enforcing ADR-041 rejects an under-submitted layer with
`XR_ERROR_VALIDATION_FAILURE`, and the panel keeps showing the last accepted (3D) frame. Render only the active
views, fill `projViews[0, active)`, then let the helper alias the rest onto view 0's subimage:

```cpp
uint32_t active = modeIs3D ? modeViewCount : 1;                 // what you rendered
DxrAliasInactiveViews(projViews, views, viewCountOutput, active); // views = xrLocateViews output
layer.viewCount = viewCountOutput;                               // NOT `active`
```

Each aliased view keeps its own located pose/fov; only the subimage is shared. The runtime ignores those
pixels. The call is a no-op when `active == 0` (nothing rendered — skip the layer instead) or
`active >= located`.

The type value comes from the consumer's `XR_DXR_display_info.h` when one is on the include path
(`__has_include`); a tree pinned to a pre-19 snapshot falls back to the fixed DXR author-ID value, so the header
compiles everywhere. `tests/view_config_test.c` + `view_config_test_cxx.cpp` pin that behaviour, and the aliasing contract (C11 and C++17,
GPU- and loader-free — they script a fake `xrEnumerateViewConfigurations`).

### Vulkan frame discipline (`vk_frame_ring.h`)

**The rule:** keep at least two frames in flight, make ONE `vkQueueSubmit` per frame (every tile/view of
the atlas in one command buffer, ordered by a barrier between tiles — not by a CPU wait), never wait the
fence of the frame you just submitted, and never allocate command buffers per frame. Submit **before**
`xrReleaseSwapchainImage` — the runtime composes on the same `VkQueue`.

**Why:** mobile GPU governors (Adreno's `msm-adreno-tz`) clock the GPU from its busy %. Submit → wait →
submit leaves it idle half the time, so it parks at ~1/3 clock (measured: 220 MHz, ~50 % busy, ~10 fps on
an Adreno 740), which makes each frame slower, which keeps it idle. `displayxr-demo-modelviewer` went
13 → 30 fps with a 3-deep ring (PR #170); `dxr::VkFrameRing` is the generic half of that fix.

```cpp
#include "vk_frame_ring.h"

dxr::VkFrameRing ring;                        // once
dxr::VkFrameRing::Config cfg;
cfg.perViewUboBytes = sizeof(ViewUbo);        // 0 = no UBO
cfg.maxViewsPerFrame = kMaxViews;
ring.init(device, physDevice, queue, queueFamily, cfg);

// per frame, after xrAcquire/WaitSwapchainImage:
VkCommandBuffer cmd = ring.beginFrame();      // waits only the fence from N frames ago
for (uint32_t i = 0; i < viewCount; ++i) {
    if (i > 0) dxr::VkFrameRing::tileBarrier(cmd);
    uint32_t dynOff;
    *static_cast<ViewUbo*>(ring.viewUbo(i, &dynOff)) = ...;   // slot-private slice
    // bind with dynOff (UNIFORM_BUFFER_DYNAMIC on ring.uboBuffer()), record tile i
}
ring.endFrame();                              // ONE submit, no wait
// xrReleaseSwapchainImage, xrEndFrame
```

Resources an in-flight frame may still read go through `ring.deferDestroy(fn)`; `ring.waitAll()` is for
resize/teardown; `ring.submitImmediate(record)` is the one sanctioned blocking submit (one-off uploads).
`DXR_VK_FRAMES_IN_FLIGHT=1..8` overrides the depth for A/B tests (`1` reproduces the anti-pattern);
Android has no usable environment, so pass `Config::framesInFlight` there. `tests/vk_frame_ring_test.cpp`
pins the ring arithmetic, env clamp, UBO slice alignment and deferred-deletion order GPU-free.

### Rendering modes: one 2D mode, one 3D mode (`mode_table.h`)

**The contract.** A display driver exposes exactly **two** rendering modes at run time: a flat 2D mode and a
3D mode ([runtime #2766](https://github.com/DisplayXR/displayxr-runtime/issues/2766)). Which *kind* of 3D
(interlaced, side-by-side, multi-view…) is a driver setting applied at start-up, not something an app picks
at run time, so the app's question is only "2D or 3D?". The keys follow:

| Key | Two modes | Older runtime reporting more modes |
|---|---|---|
| **V** | toggle 2D ↔ 3D | cycle to the next mode |
| **0** | the 2D mode | the 2D mode |
| **1** | the 3D mode | mode 1 |
| **2-8** | inert | that mode, if the runtime reports it |

and the HUD reads `Mode: 2D` / `Mode: 3D (<mode name>)` with `V=2D/3D` in the help line; with more modes it
keeps the per-mode `[1-N]` / `1-N=Output` text. **Apps built against this library keep working against an
older runtime** that still reports three to eight modes: nothing assumes the count is two.

**`dxr::ModeTable`** answers the 2D/3D question from `xrEnumerateDisplayRenderingModesDXR` (header-only, also
through `displayxr::rules`; needs `<openxr/openxr.h>` + `<openxr/XR_DXR_display_info.h>`). It runs the two-call
enumerate into a `std::vector` (no cap), keeps every mode's `modeIndex` exactly as reported (never assumed equal
to its position), and offers `flat()` (first requestable 1-view, non-3D mode; else mode 0), `stereo()` (the
active mode if it is 3D; else the first requestable 3D mode with ≥ 2 views; else the first mode with ≥ 2 views),
`active()`, `find(modeIndex)`, `isTwoMode()`, and the key policy above as `cycleTarget()` / `digitTarget()`.
`refresh()` returns true when the count, or any mode's view count, tile layout or scale, changed — re-read it on
every `XrEventDataRenderingModeChangedDXR`.

- **Windows** (`XrSessionManager` apps): call `XrSessionRefreshRenderingModes(xr)` once after `xrCreateSession`
  in place of the hand-written enumerate loop. It fills `xr.renderingModeTable` and the existing
  `renderingMode*` arrays (each mode in the slot named by its `modeIndex`) and syncs `currentModeIndex`;
  `PollEvents` re-reads it on every mode-changed event, and `XrSessionUpdateModeSwitch` resolves the toggle / 2D / 3D requests by
  meaning through it. The helpers do **not** recreate the swapchain when a layout changes. Apps that keep
  their own loop still work: until the table is filled every helper uses the arrays exactly as before.
- **Other legs:** keep one `dxr::ModeTable` per session and feed `table.cycleTarget(currentMode)` /
  `table.digitTarget(digit)` to `ModeSwitch::step()` below.

### The 2D/3D keys (`mode_keys.h`) — every app, every platform

DisplayXR's 2D/3D keys are **Ctrl+Shift+3 = toggle, Ctrl+Shift+2 = 2D, Ctrl+Shift+1 = 3D**, matched on the
physical top-row digit key (so every keyboard layout presses the same key; macOS uses Control, never
Command). Ctrl+Shift+4 is reserved for conversion. The bare **V / 0 / 1** keys are retired, because they
fired whenever someone typed in a DisplayXR window.

- **Windows:** `input_handler.cpp` does this for you, before its other keys.
- **Other legs:** decode your key event into a `dxr::ModeKeyEvent` (scancode digit, V, modifiers, repeat),
  call `dxr::ResolveModeKey()` before your bare-key handlers, then `dxr::ApplyModeKey()` on your `InputState`.
  Do not pass keys typed into a text field.
- **Legacy option:** a user whose chord setting is `"V"` keeps bare V as the toggle and gets no direct
  2D / 3D keys (`InputState::modeKeysBareV = true`).
- **For one release:** a bare V raises `InputState::modeKeyHintRequested`. Show `dxr::kModeChordHint`
  ("2D/3D is now Ctrl+Shift+3") in a toast and clear the flag.

### Smooth 2D↔3D transitions (`mode_switch.h`) — every app, every platform

**What the runtime does, and what it does not.** `xrRequestDisplayRenderingModeDXR(session, mode)` switches
the display in **one frame**: from the frame the new mode lands, the atlas recipe (view count, tile layout),
the display processor's weave-vs-flat choice and the switchable lens / backlight all follow that mode
(runtime ADR-028). The runtime does **not** ease the change, on any platform: the stereo disparity you see
is the *app's* content — the separation of the views it renders — and the app owns it. The runtime's only
transition aid is a one-frame guard (runtime #615) that keeps the first frame of a 2D→3D switch flat while
the display processor's eye set catches up. So an app that calls `xrRequestDisplayRenderingModeDXR` straight
from a key press **snaps** between full parallax and flat, on Windows, macOS, Linux and Android alike.

**What every app must do: route its mode requests through `dxr::ModeSwitch`.** It ramps the view rig's
`ipdFactor` (0 = both eyes at the centre = flat, `steady` = the user's full 3D) **and** its `parallaxFactor`
(0 = the eye centre at the rest pose, `steady` = the user's head tracking) together, over 0.18 s (SmoothStep,
wall-clock driven), and — the part hand-rolled versions get wrong — owns the **order** of ramp and request:

| Switch | Sequence | Why |
|---|---|---|
| 3D → 2D | ramp disparity **and** parallax to 0 **first**, request the 2D mode on the frame they land | 2D engages on content that is already flat and already seen from the rest pose: no jump at the cut |
| 2D → 3D | request the 3D mode **first** (its first frame is flat, at rest), then ramp both up to steady | the lens switches on flat content, depth and head tracking then grow in |
| 3D → 3D, 2D → 2D | request now, keep the disparity and parallax | nothing to flatten |
| toggle mashed mid-ramp | retarget from the values on screen; an un-fired 3D → 2D that is reversed ramps back up and **never** switches | no half-switched state |

**Why parallax, not just disparity (v2.41.0).** At `ipdFactor` 0 the two eyes meet at the *tracked* head
midpoint. 2D is framed for the nominal viewer: on tracked display hardware the display plug-in reports no
eyes in a 1-view mode, so the runtime renders 2D from the rest pose. An ipd-only ramp therefore ended with
the viewpoint jumping by the head's offset from nominal. `parallaxFactor` 0 lerps the eye centre to the rest
pose — `(0, 0, nominal z)` in canvas space — through the same shared eye-factor math on the display rig, the
camera rig and the app-side Kooima fallback (`dxr_display3d_apply_eye_factors_n`). While idle in 2D (and on
the frames between a fired 2D request and its mode-changed event) `f.parallax` is held at 0, and the runtime
applies the app's rig factors in 2D too. So the 2D eye is computed by the same function from the same
factors as the end of the glide: at parallax 0 the eye position the display reports (tracked, or the
runtime's untracked eye) drops out, and both land on the canvas-centred rest pose, windowed or full-screen.
Measured on macOS with a windowed app and a simulated head swaying ±150 mm: the last 3D frame of the glide and
the first 2D frame match with zero best-fit pixel shift.

It restores the app's **tuned** `ipdFactor` and `parallaxFactor`, not 1.0, and it is header-only and dependency-free (no OpenXR,
no platform headers), so the same file serves the native apps, the demos, the Android legs (through
`displayxr::rules`) and the engine ports.

**Wiring — one call per frame, before `xrLocateViews`:**

- **Windows** (`XrSessionManager` apps): `XrSessionUpdateModeSwitch(xr, inputState, dt)`. It consumes the
  mode request flags from `input_handler` (Ctrl+Shift+3 / 2 / 1, and 2-8 on an older runtime) (resolved through `xr.renderingModeTable` once it is filled, see
  above), writes `inputState.viewParams.ipdFactor` and `parallaxFactor` (the per-frame render values) from
  `steadyIpdFactor` / `steadyParallaxFactor` (the user's settings, which it never overwrites), and issues the
  request. Read both render values into the rig the app submits.
- **Every other leg** (macOS, Linux, Android, engines — they carry their own session code):

```cpp
#include "mode_switch.h"
#include "mode_table.h"
static dxr::ModeSwitch g_modeSwitch;               // defaults: 0.18 s SmoothStep, no configure() needed
// modeTable: a dxr::ModeTable refreshed after xrCreateSession and on every mode-changed event

int32_t want = -1;                                 // -1 = no request this frame
if (vPressed)     want = modeTable.cycleTarget(currentMode);   // 2D<->3D toggle with two modes
if (digitPressed) want = modeTable.digitTarget(digit);       // 0 = 2D, 1 = 3D; -1 = inert
if (!canRequest)  want = -1;                       // no session / no PFN yet: the ramp still advances
dxr::ModeSwitchFrame f = g_modeSwitch.step(dt, want, modeCount, modeViewCounts, currentMode,
                                           steadyIpd, steadyParallax);
rig.ipdFactor = f.ipd;                             // XrDisplayRigDXR / XrCameraRigDXR, THIS frame
rig.parallaxFactor = f.parallax;                   // ditto; never write these back into the steady values
if (f.fire)
    xrRequestDisplayRenderingModeDXR(session, f.mode);
```

The inputs: `modeViewCounts[i]` is `XrDisplayRenderingModeInfoDXR::viewCount` from
`xrEnumerateDisplayRenderingModesDXR` (1 = a 2D mode); `currentMode` is the mode the **runtime** reports — the
enumerate's `isActive`, then every `XrEventDataRenderingModeChangedDXR` — never `f.mode` (a denied or reverted
request must not desynchronise the app); `steadyIpd` is the user-tuned full-3D value (`ViewParams::steadyIpdFactor`
— edit *that* from the +/- keys, not `ipdFactor`, which is the ramp's output); `steadyParallax` is the same for
parallax (`ViewParams::steadyParallaxFactor`, edited by Ctrl+wheel and the gamepad's left trigger). An app that
computes its own Kooima instead of declaring an `XR_DXR_view_rig` passes `f.ipd` and `f.parallax` to the eye
factors (`display3d_apply_eye_factors_n`) before the projection. `step()`'s six-argument form (no
`steadyParallax`) still compiles; it reports `f.parallax` against a steady value of 1, and a caller that
ignores it keeps the old ipd-only ramp.

**Mode changes the app did not ask for are not eased.** A runtime-owned 2D/3D key in a `_hosted` / legacy app,
the workspace shell's mode key, or an agent's mode request reach the app only as `XrEventDataRenderingModeChangedDXR`
after the fact; the app updates `currentMode` and renders the new mode at steady disparity.

**Reference wiring:** the runtime's `cube_handle_*` test apps (Windows: `XrSessionUpdateModeSwitch`; macOS:
`step()`) and `displayxr-demo-modelviewer`'s Windows / macOS / Linux legs. `tests/common_smoke.cpp` pins the sequencing, the
interruption, the first-press case and `step()`'s request routing; `tests/mode_switch_test.cpp` pins the
parallax ramp (at 0 before the 2D fire, from 0 after the 3D fire, reversal, instant, the 2D hold).

### Color: honest sRGB by default (`color_policy.h`, ADR-021 / [#1589](https://github.com/DisplayXR/displayxr-runtime/issues/1589))

> **Behaviour change in `v2.15.0`.** Apps built against this lib now ask for an **`_SRGB`**
> color swapchain by default. **The bytes on screen do not change** — they are simply
> declared correctly. Set `DXR_SWAPCHAIN_ENCODING=unorm` to get the old format back.

An OpenXR runtime is entitled to read a `*_UNORM` color swapchain as holding **linear** data
and an `*_SRGB` one as holding **encoded** data. The DisplayXR runtime passes bytes through
today, but it is becoming format-honest ([#1589](https://github.com/DisplayXR/displayxr-runtime/issues/1589)) — at which point an app that writes
display-referred bytes into a UNORM swapchain washes out. An **honest `_SRGB` swapchain is
correct under both** runtimes (pass-through: the app's own `_SRGB` render target encodes;
format-honest: the runtime decodes on read and re-encodes on write — an identity round-trip),
so the app population migrates first and the runtime follows.

`SelectColorSwapchainFormat` (`xr_session_common.cpp`, over the pure rule in
`color_policy.cpp`) therefore picks, from `xrEnumerateSwapchainFormats`:

| `DXR_SWAPCHAIN_ENCODING` | Chosen format |
|---|---|
| *unset* (**default**) | `formats[0]` if it is already `_SRGB`; else the advertised **`_SRGB` sibling** of `formats[0]` (same channel order — a BGRA runtime stays BGRA); else the first advertised `_SRGB` code; else `formats[0]`, with one `WARN` line saying no `_SRGB` format exists |
| `srgb` | the same, but a miss is reported as a fallback |
| `unorm` | the first advertised plain-UNORM code (preferring `formats[0]`'s own sibling) — the A/B escape hatch and the pre-`v2.15.0` behaviour |

Choosing `_SRGB` is only half the change: an `_SRGB` render target **encodes on write**, so the
app must hand it **scene-linear** values or its authored colors get encoded twice. `dxr::RenderSceneLinear()`
is the single predicate for that, and it follows the format automatically:

- `DXR_TRUE_LINEAR` unset → true iff the created color swapchain is `_SRGB`.
- `DXR_TRUE_LINEAR=0|false|off|no` → forced off.
- `DXR_TRUE_LINEAR=`anything else → forced on. With `DXR_SWAPCHAIN_ENCODING=unorm` this is the
  ADR-021 matrix's **true-linear-into-UNORM** cell (linear radiance in a UNORM swapchain).

The D3D11 reference renderer implements that by compiling **both** pixel-shader variants in
`CreateResources()` (the device exists before `xrCreateSession`, so the format is not knowable
at compile time) and selecting per draw via `CubePixelShaderForTarget()` /
`GridPixelShaderForTarget()`. Two rules for app code:

- **Name the `_SRGB` format in the RTV desc.** The runtime hands out **TYPELESS** D3D11/D3D12
  swapchain textures, so the view is what arms the hardware encode. `CreateRenderTargetView(renderer, tex, (DXGI_FORMAT)xr.swapchain.format, &rtv)`
  already does the right thing; resolving down to the plain UNORM sibling silently disarms it.
- **Clear with `ClearRenderTargetViewDisplayReferred()`**, not `ClearRenderTargetView()`, whenever
  the clear color is an authored display-referred value. `ClearRenderTargetView` takes its value
  in the view's own space, so an `_SRGB` RTV encodes it and a `(0.05, 0.05, 0.25)` background
  would come out visibly brighter.

#### Clearing with an authored color, on any API (`clear_policy.h`, [#1647](https://github.com/DisplayXR/displayxr-runtime/issues/1647))

Every API takes a clear value in the attachment's **own** space, so the same trap exists
everywhere: a navy background authored `13,13,64` and written raw into an `_SRGB` target
measured `63,63,137` on a panel. The rule, once:

> The question is **what space the content written into this target is in**, and the target's
> format answers it **only when that target is the thing that encodes**. Where a later blit or
> resolve does the encoding, the caller must say.

So each wrapper has two entry points — derive from the target's format, or state the space:

| API | header | derive from | note |
|---|---|---|---|
| Vulkan | `vk_clear.h` | the attachment's `VkFormat` | covers `pClearValues`, `vkCmdClearColorImage`, `vkCmdClearAttachments`, dynamic rendering |
| Direct3D 12 | `d3d12_clear.h` | the `DXGI_FORMAT` **the RTV was created with** | a `D3D12_CPU_DESCRIPTOR_HANDLE` carries no format and cannot be queried back — unlike D3D11 |
| Direct3D 11 | `d3d11_renderer.h` | `rtv->GetDesc()` | see the behaviour-change note below |
| OpenGL | `gl_clear.h` | `GL_FRAMEBUFFER_SRGB` **and** the attachment's `..._COLOR_ENCODING` | the format alone is not the answer |
| Metal | `clear_policy.h` | `MetalClearValueSpace()` | predicate only — no Metal consumer enumerates for `_SRGB` yet |

```cpp
// Rendering straight into the swapchain image — the attachment encodes.
clears[0].color = dxr::VkDisplayReferredClearColor(colorFormat_, kBackground);

// Rendering into an internal UNORM image and blitting into an _SRGB swapchain:
// the attachment's format says "verbatim" but its CONTENT is scene-linear,
// because the blit does the encode. The format cannot express that; say it.
clears[0].color = dxr::VkDisplayReferredClearColor(
    swapchainIsSrgb_ ? dxr::ClearValueSpace::SceneLinear
                     : dxr::ClearValueSpace::DisplayReferred, kBackground);
```

Two things that are easy to get wrong:

- **Never pass a target format to `IsSrgbColorFormat()`.** That predicate is a *union* of every
  API's codes — correct for a swapchain-format list (a session enumerates one API), wrong for an
  arbitrary target, because the codes collide. `91` is `DXGI_FORMAT_B8G8R8A8_UNORM_SRGB` **and**
  `VK_FORMAT_R16G16B16A16_UNORM`; `71` is `MTLPixelFormatRGBA8Unorm_sRGB` **and**
  `VK_FORMAT_R16_SNORM`. Use the API-scoped predicate for the API you hold.
- **An unclassified format is cleared with the authored value and warned about once** — never
  converted on a guess. Not converting reproduces today's bytes exactly, so it can never be a new
  regression; guessing would darken silently.

**Behaviour change in D3D11.** `ClearRenderTargetViewDisplayReferred()` used to decide from the
process-wide `dxr::RenderSceneLinear()` flag and never looked at the view, so it *darkened* a
UNORM target it was handed. It now asks `rtv->GetDesc()`. Unchanged for a renderer that draws
straight into the swapchain — which every in-tree caller is, and which is why the old flag was
right in practice rather than merely lucky.

#### If you blit into the swapchain (Vulkan)

The two rules above are for the **render-into-the-swapchain** case, where the RTV does the
encode and you hand it linear. A Vulkan app usually does not do that: it renders into an
**internal color image** and ends the frame with `vkCmdBlitImage` (or `vkCmdCopyImage`) into
the acquired swapchain image. The encode then happens — or does not — inside the blit, and it
is decided by the **pair** of formats, because `vkCmdBlitImage` converts through each image's
own format:

(The blit itself is legal because `v2.16.0` adds `XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT` to the
projection and quad swapchains. The runtime maps the usage bits 1:1 onto `VkImageUsageFlags`
and adds only `SAMPLED` + `TRANSFER_SRC` of its own, so before that the image carried no
`VK_IMAGE_USAGE_TRANSFER_DST_BIT` and the validation layer fired
`VUID-vkCmdBlitImage-dstImage-00224` on every frame — tolerated by real drivers, rejected by
strict ones.)

| internal image | swapchain | what the blit does | result |
|---|---|---|---|
| `_SRGB` | `_SRGB` | decode → re-encode (identity) | ✅ correct |
| UNORM | UNORM | raw byte copy, no conversion | ✅ correct (display-referred throughout) |
| UNORM (display-referred) | `_SRGB` | encodes bytes that were already encoded | ❌ washed out |
| `_SRGB` | UNORM | decodes, never re-encodes | ❌ too dark |

So pick the internal format **from the swapchain format**, never as a constant:

```cpp
VkFormat internalFormat = dxr::IsSrgbColorFormat(xr.swapchain.format)
                              ? VK_FORMAT_R8G8B8A8_SRGB
                              : VK_FORMAT_R8G8B8A8_UNORM;
```

and keep `dxr::RenderSceneLinear()` as the shader-side predicate exactly as above — with an
`_SRGB` internal image the internal render target is what encodes, so the shaders still emit
scene-linear.

**Storage-image exception.** An `_SRGB` image cannot be a Vulkan storage image (no
`VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT`), so a compute pass that writes the color target cannot
simply take the `_SRGB` format. Create the image with `VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT` +
`VK_IMAGE_CREATE_EXTENDED_USAGE_BIT` and a `VkImageFormatListCreateInfo` carrying **both**
siblings, then make the storage view in the UNORM sibling and the sampled / attachment view in
the `_SRGB` one — the same recipe the runtime's Vulkan compositor uses for its own swapchain
images. The bytes are unchanged; only the view decides whether a read decodes.

#### Window-space swapchains: `_SRGB` by default too (`v2.27.0`, ADR-044 §7)

> **Behaviour change in `v2.27.0`.** `CreateWindowSpaceSwapchain` / `CreateHudSwapchain` (both
> overloads) now ask for the **R8G8B8A8 `_SRGB` sibling** — DXGI `29`, VK `43`,
> `GL_SRGB8_ALPHA8`, Metal `71` — instead of R8G8B8A8 UNORM. **An app that moves the HUD bytes in
> with a raw copy needs no change**, and its HUD/toast stops washing out on a format-honest
> runtime. `DXR_SWAPCHAIN_ENCODING=unorm` restores the old format (same switch as above, so one
> variable A/Bs projection and window-space together).

Window-space (HUD, toast, button, Local2D) layers carry **display-referred** R8G8B8A8 bytes: the
CPU rasterizers (`HudRenderer` = D2D/DirectWrite into a private `R8G8B8A8_UNORM` texture,
`HudRendererMacOS` = a `kCGColorSpaceSRGB` bitmap) write the authored sRGB values verbatim. The
runtime is format-honest on D3D11 ≥ v2.21.0, D3D12 ≥ v2.21.1, GL ≥ v2.21.2 and vk_native ≥
v2.21.7 ([ADR-044](https://github.com/DisplayXR/displayxr-runtime/blob/main/docs/adr/ADR-044-colour-contract-per-backend.md),
[INV-4.6](https://github.com/DisplayXR/displayxr-runtime/blob/main/docs/guides/displayxr-app-rules.md)):
a UNORM swapchain holds **linear** values and is sRGB-encoded on the way to the panel, so those
bytes in the old UNORM swapchain were **encoded twice** — the translucent black backdrop lifted to
grey, the text washed out. Declaring them `_SRGB` is correct on every backend, Metal included
(which is not yet format-honest and passes bytes through either way).

`dxr::ChooseWindowSpaceSwapchainFormat()` (`color_policy.h`, header-inline, so `displayxr::rules`
— i.e. the Android legs — can call it too) is the rule:

| `DXR_SWAPCHAIN_ENCODING` | Chosen format |
|---|---|
| *unset* (**default**) / `srgb` | the first R8G8B8A8 `_SRGB` code advertised **together with its UNORM sibling** (`29`/`28`, `43`/`37`, `0x8C43`/`0x8058`, `71`/`70`); else the R8G8B8A8 UNORM code with one `WARN`; else `formats[0]` |
| `unorm` | the R8G8B8A8 UNORM code — exactly the pre-`v2.27.0` choice |

Unlike the projection rule it **never follows `formats[0]`'s channel order** (a Vulkan runtime
lists BGRA first): the copy is family-bound. `28 → 29` is the same `R8G8B8A8_TYPELESS` family the
runtime allocates, so the copy stays legal and byte-exact. The pair requirement keeps a colliding
code from another API (`29` is also `VK_FORMAT_R8G8B8_SRGB`) from being taken.

**What the change means for the code that fills the image** — the bytes are already encoded, so
they must land **without conversion**:

| Method into the window-space image | On `_SRGB` | |
|---|---|---|
| D3D11 `UpdateSubresource` / `CopyResource` / `CopySubresourceRegion`; D3D12 `CopyTextureRegion` (upload buffer → image, footprint format = the swapchain format or its UNORM sibling) | raw copy | ✅ byte-exact |
| Vulkan `vkCmdCopyBufferToImage` (`dxr::CachedLayerUploader`) / `vkCmdCopyImage` | raw copy | ✅ byte-exact |
| GL `glTexSubImage2D` | raw upload (`GL_FRAMEBUFFER_SRGB` does not apply to uploads) | ✅ byte-exact |
| Metal `replaceRegion:` / blit-encoder `copyFromTexture:` | raw copy | ✅ byte-exact |
| D3D draw through an RTV created with the swapchain format (`29`), or D2D `CreateDxgiSurfaceRenderTarget` on the swapchain texture | encodes on write; **D2D cannot bind an `_SRGB` surface at all** | ❌ — draw into a private UNORM texture and copy, or create the RTV with the **UNORM** sibling (`28`) over the runtime's `R8G8B8A8_TYPELESS` texture |
| `vkCmdBlitImage` from a UNORM source | encodes on write | ❌ — blit into a UNORM-sibling scratch, then `vkCmdCopyImage` |
| GL draw / `glBlitFramebuffer` into the image with `GL_FRAMEBUFFER_SRGB` enabled | encodes on write | ❌ — disable `GL_FRAMEBUFFER_SRGB` for that pass and restore the app's state |
| Clear to transparent `(0,0,0,0)` | 0 encodes to 0 | ✅ |
| Clear to an authored, non-zero colour | the value is linear on an `_SRGB` target | ❌ — `ClearRenderTargetViewDisplayReferred()` / `dxr::VkDisplayReferredClearColor()` / `d3d12_clear.h` / `gl_clear.h` |

Inside this library every write into a window-space image is in the first rows: `HudRenderer`
clears and draws only its **private** UNORM texture (whose bytes are then read back), and the only
library code that touches a swapchain image is `CachedLayerUploader`'s `vkCmdCopyBufferToImage`.
The writes into the swapchain image live in the apps — audit them with the table above. **Metal**
is compile-checked by CI only; a macOS atlas check is owed before relying on the Metal row.

### The undock launch contract (`launch_args.h`, `url_fetch.h`, `view_protocol.h`)

A viewer that can float a 3D asset over the desktop (the model viewer, the splat viewer) is
started three ways - by a shell tile, by a web page through the OS protocol handler, or by a
native app "undocking" a part - and all three arrive as argv. These headers make every viewer
speak the same grammar and apply the same policy:

```
model_viewer.exe --transparent --rect=200,200,800,800 --vh=0.2 --src=https://host/x.glb
model_viewer.exe "displayxr-view://open?src=https%3A%2F%2Fhost%2Fx.glb&type=model&rect=200,200,800,800&vh=0.2&v=1"
```

- `dxr::ParseLaunchArgsFromCommandLine()` -> `LaunchArgs` (`ok()`, `errors`, `warnings`). The
  policy is keyed on `fromProtocol`: from a web page, `src` must be `https:` or loopback `http:`;
  `file:`/UNC/bare paths are refused (a native caller passes `--allow-local`, which a page cannot).
  A protocol launch is **transparent by default** (`transparent=0` opts out); on the CLI
  `--transparent` stays opt-in. `env=` carries the sender's lighting, `pose=YAW,PITCH[,ZOOM]` its
  opening orbit (SDK `setPose` convention) and `margin=` its fit fraction, so the undocked view
  opens looking like the tile it came from.
- `dxr::ForceInProcessRuntimeForUndock(args)` — call before `xrCreateInstance`. A protocol handler
  inherits the browser's environment, and the DisplayXR browser sets `XRT_FORCE_MODE=ipc` for
  itself; inherited, that makes the viewer an IPC client that is not the panel owner (flips to 2D
  whenever the browser holds the panel, no drag phase-snap). A protocol or `--transparent` launch
  pins `XRT_FORCE_MODE=native` and clears `DXR_IPC_FD` / `DISPLAYXR_WORKSPACE_SESSION`; a plain
  shell-tile launch is left alone. Pair it with `dxr::ReexecWithCleanRuntimeEnvIfNeeded(args)`
  (call first; exit if it returns true): an in-place override is not enough because the runtime
  DLL's dynamic CRT snapshots the environment at process start and its `getenv` wins, so a launch
  that inherited IPC routing re-launches itself once with a scrubbed block (`DXR_UNDOCK_REEXEC=1`
  guards the loop).
- `dxr::ClampRectIntoPanel()` is the `--rect` placement policy every viewer applies: nudge the
  rect INSIDE a runtime-confirmed panel (`XrDisplayDesktopInfoDXR::isPanelConfirmed`), keep its
  size, never snap it to the panel; an unconfirmed panel leaves the rect exactly where the caller
  measured it. On Linux the rect then goes to `DxrLinuxWindow::request_initial_rect()`.
- `dxr::FetchUrlToCache()` downloads on a worker thread into a SHA-1-named cache file and reports
  progress for the viewer's toast; a cache hit never touches the network. Windows: WinHTTP,
  cache in `%LOCALAPPDATA%\DisplayXR\<app>\cache`. Desktop Linux: libcurl loaded with `dlopen`
  (`libcurl.so.4`, else `libcurl-gnutls.so.4`) — not linked, because the t64 transition renamed
  its package and the viewers' `.deb`s allow no such dependency (they Recommend `curl`) — cache in
  `$XDG_CACHE_HOME/displayxr/<app>`. Same policy hook (`dxr::LaunchPolicyAllowsUrl` re-checks
  the final URL), cap and timeouts on both; `tests/url_fetch_test.cpp` runs the Linux one against
  a loopback server in CI.
- `dxr::EnsureViewProtocolRegistered()` writes `HKCU\Software\Classes\displayxr-view` on launch
  (the installers run elevated, so an HKCU write there lands in the wrong hive);
  `FindSiblingViewer()` + `LaunchViewerWithUrl()` forward a URL whose `type=` belongs to another
  viewer; `AcquireSingleInstanceOrForward()` hands a second launch to the running instance.

The security negatives in `tests/launch_args_test.cpp` are the contract.

### DisplayXR extension headers

`xr_session_common` / `xr_window_space_hud` need the DisplayXR OpenXR extension headers (`XR_DXR_display_info.h`, `XR_DXR_win32_window_binding.h`, `XR_DXR_workspace_file_dialog.h`, `XR_DXR_atlas_capture.h`, `XR_DXR_mcp_tools.h`, …), which are **not** in the Khronos SDK. Set `DISPLAYXR_EXTENSIONS_INCLUDE_DIR` (the directory **containing** `openxr/XR_EXT_*.h`) before bringing in this project:

- runtime test apps: `src/external/openxr_includes` (the source of truth)
- demos: their vendored `openxr_includes/` (keep it refreshed from [displayxr-extensions](https://github.com/DisplayXR/displayxr-extensions))

When unset (this repo's own CI), the build fetches `displayxr-extensions` at a pinned commit. When the consumer's dir also carries the full Khronos set (every current consumer's does), it wins the include order, so lib TUs and app TUs compile against the same `openxr.h`.

> **The pinned fallback is `displayxr-extensions@2e3e082` (2026-09-18), `XR_DXR_display_info.h`
> `SPEC_VERSION` 19** — the snapshot that carries `XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MULTIVIEW_DXR`
> (see the view-configuration opt-in above) as well as `XR_DXR_depth_budget.h`. A consumer that sets
> `DISPLAYXR_EXTENSIONS_INCLUDE_DIR` supplies its own snapshot instead, and an older one there is what
> `dxr_view_config.h`'s fallback covers. Bump the `GIT_TAG` in the `displayxr_extensions_headers`
> `FetchContent_Declare` whenever this repo starts using a newer extension header.

### Rear-depth-budget clip policy (`clip_policy.h`)

`dxr::ResolveClipPlanes()` is the one place that turns the runtime's advisory `XR_DXR_depth_budget`
rear-depth budget (see runtime PR [#1366](https://github.com/DisplayXR/displayxr-runtime/pull/1366)) —
or its absence, on an older runtime / an app that hasn't opted in — into an eye's near/far
clip planes and the shader/rasterizer far-cull value — replacing the hand-rolled "clip the far plane
at the ZDP when transparent and standalone" block every transparent demo used to carry. Pure,
stateless, and does no smoothing of its own (the runtime already time-ramps the budget so the clip
plane glides, not pops):

```cpp
XrRearDepthBudgetDXR budgetStorage;
dxr::ChainRearDepthBudget(viewState, budgetStorage);   // before xrLocateViews, once per XrViewState
xrLocateViews(session, &locateInfo, &viewState, viewCount, &viewCountOutput, views);
const XrRearDepthBudgetDXR* budget =
    (budgetStorage.type == XR_TYPE_REAR_DEPTH_BUDGET_DXR) ? &budgetStorage : nullptr;

dxr::ClipPlanes clip = dxr::ResolveClipPlanes(ez, vHeight, budget, transparent, standalone);
// clip.near_z / clip.far_z feed the projection matrix; clip.clipFar (0 = no cull) feeds
// the shader/rasterizer far-cull the transparent demos already carry.
```

`budget == nullptr` — no `XR_DXR_depth_budget` support, the app didn't enable it, or the chained
struct came back untouched — reproduces today's rule bit-for-bit: `farOffsetVH = (transparent &&
standalone) ? 0 : 1000`. `dxr::RearDepthBudgetStateName()` gives HUD/log code a human-readable name
for `budget->state`.

### Content-bounds ROI (`content_bounds.h`, `XR_DXR_depth_budget` v2)

The rear-depth-budget analysis defaults to looking at the whole canvas, which can needlessly
close the budget over busy pixels the app's own content never sits behind (a window's menu bar,
a taskbar). `XrContentBoundsDXR` (SPEC_VERSION 2, chained on `XrFrameEndInfo::next` in `xrEndFrame`)
lets the app narrow the runtime's analysis to where its content actually projects.
`dxr::ProjectAabbToCanvasBounds()` does the geometry — project a world-space content AABB through
each eye's column-major view-projection matrix, union over eyes, and express the result as a
canvas-normalised rect (origin top-left, v down, same convention as `clip_policy.h`'s canvas
coordinates) — and `dxr::ChainContentBounds()` attaches it to the frame:

```cpp
const float* viewProj[2] = { leftViewProjColMajor, rightViewProjColMajor }; // column-major 4x4 each
XrRect2Df bounds{};
dxr::ProjectAabbToCanvasBounds(contentAabbMin, contentAabbMax, viewProj, 2, &bounds);

XrContentBoundsDXR contentBounds;
dxr::ChainContentBounds(frameEndInfo, contentBounds, bounds); // before xrEndFrame
xrEndFrame(session, &frameEndInfo);
```

`ProjectAabbToCanvasBounds` fails closed: any projected corner with `w <= 0` (behind the eye)
returns false and writes the whole canvas ({0,0,1,1}) rather than a partial or garbage rect; an
oversized AABB that exceeds the frustum still succeeds, clamped to `[0,1]`. If the pinned
extensions header predates the v2 struct bump, `content_bounds.h` defines an ABI-identical local
`XrContentBoundsDXR` (guarded by `DXR_CONTENT_BOUNDS_LOCAL_DEF`) so this API is usable against an
older pin; it compiles out once the pin advances.

**Zoned apps must rebase before chaining.** `XrContentBoundsDXR::bounds` wants window-client-
normalised space (the frame of the display processor's background preview). `ProjectAabbToCanvasBounds`
normalises to whatever view-proj it was handed — for a window-filling app that already IS the
window, but for an `XR_DXR_display_zones` app (e.g. the avatar layout: a 3D zone in the bottom
band, a Local2D speech bubble stacked on top) a zone's own view-proj yields a rect normalised to
that ZONE. Chaining a zone-normalised rect unchanged makes the runtime's analysis region scale
onto the whole window and reach into the 2D band above it. `dxr::RebaseZoneBoundsToWindow()`
maps a zone-normalised rect into window-normalised space given the zone's own rect in window
client pixels (`zoneRectPx` — what the app chained in `XrDisplayZoneDXR`, or read back in
`XrViewDisplayRawDXR::canvasRectPx`); `dxr::ProjectAabbToWindowBounds()` does the projection and
the rebase in one call:

```cpp
// zoneRectPx: the 3D zone's rect in window client pixels (from XrDisplayZoneDXR /
// XrViewDisplayRawDXR::canvasRectPx); windowW/H: the app window's client size.
XrRect2Df bounds{};
dxr::ProjectAabbToWindowBounds(contentAabbMin, contentAabbMax, viewProj, 2,
                               zoneRectPx, windowW, windowH, &bounds);

XrContentBoundsDXR contentBounds;
dxr::ChainContentBounds(frameEndInfo, contentBounds, bounds); // before xrEndFrame
```

Both rebase helpers clamp the input to `[0,1]` in ZONE space first (animation bounds routinely
project outside their own frustum) before mapping through `zoneRectPx`, and clamp the mapped
result to `[0,1]` again on the way out; a zero/negative-area `zoneRectPx` means "the zone is the
whole window" and `ProjectAabbToWindowBounds` skips the rebase, passing the projected rect
through unchanged. A non-zoned app (single full-window view) can keep calling
`ProjectAabbToCanvasBounds` + `ChainContentBounds()` directly, as above.

**Wiring it through `EndFrame`/`EndFrameWithWindowSpaceLayers`.** Both helpers build their own
`XrFrameEndInfo` internally and call `xrEndFrame` themselves, so an app using them has no
`XrFrameEndInfo&` of its own to hand to `dxr::ChainContentBounds()` directly — which is exactly
why two demos ended up copy-vendoring the helper bodies locally just to add `endInfo.next = ...`.
Both now take an optional trailing `const void* frameEndNext = nullptr` that they write straight
to `XrFrameEndInfo::next` — a *different* chain from the existing `projectionNext` parameter,
which lands on `XrCompositionLayerProjection::next` instead. `XrContentBoundsDXR` is the first
user: chain it with `dxr::ChainContentBounds()` against a scratch `XrFrameEndInfo` (its `next` is
never read by `EndFrame`/`EndFrameWithWindowSpaceLayers` — only the `contentBounds` struct they
point at matters) and pass that struct's address as `frameEndNext`:

```cpp
XrFrameEndInfo scratch{}; // ChainContentBounds needs a fei.next to read/link; discarded here
XrContentBoundsDXR contentBounds;
dxr::ChainContentBounds(scratch, contentBounds, bounds);
EndFrame(xr, displayTime, views, viewCount, /*projectionLayerFlags=*/0,
         /*projectionNext=*/nullptr, /*frameEndNext=*/&contentBounds);
```

It is appended as the true *last* parameter of both functions (after `extraLayerCount` on
`EndFrameWithWindowSpaceLayers`, not next to `projectionNext`) so every pre-existing call site —
including ones passing later positional arguments — keeps compiling unchanged.

### Content mask (v3) (`content_mask.h`, `XR_DXR_depth_budget` v3)

A rect is still mostly background. A zone-clamped box around a character is roughly two-thirds
pixels the model never covers, and any horizontal structure sitting in that surplus closes the
clip for content that never overlapped it. `XrContentMaskDXR` (SPEC_VERSION 3, chained on
`XrFrameEndInfo::next` in `xrEndFrame`, beside or instead of `XrContentBoundsDXR`) replaces the
box with the **silhouette** — the union over all views of where the app's content actually lands,
as a small occupancy grid.

The app produces nothing new for this. A transparent app already derives exactly that artefact
every frame, from its own rendered alpha, to build its click-through window region.
`dxr::ContentMaskFromCoverage()` is an any-coverage (max-filter) downsample of that existing
coverage buffer onto the extension's cell grid; `dxr::ChainContentMask()` attaches it:

```cpp
// cov: 1 byte per pixel, nonzero = covered, row-major, top-left origin.
std::vector<uint8_t> cells;                      // must outlive xrEndFrame
dxr::ContentMaskFromCoverage(cov, covW, covH, /*srcStride=*/covW,
                             windowW, windowH, /*srcRectPx=*/nullptr,  // whole window
                             64, 64, cells);
if (dxr::ContentMaskCoverageCells(cells) != 0) {  // 0 => the runtime reads it as absent
    XrContentMaskDXR mask;
    dxr::ChainContentMask(frameEndInfo, mask, cells, 64, 64);
}
xrEndFrame(session, &frameEndInfo);
```

**Grid convention and sizing.** Row-major, top-left origin, window-client-normalised: cell
`(x, y)` covers `[x/width, (x+1)/width) x [y/height, (y+1)/height)` of the app window's *client*
rect — the same frame as `XrContentBoundsDXR::bounds` after `RebaseZoneBoundsToWindow()`. The
extension allows 1..512 cells per side; the recommendation is **256x256 maximum**, and in
practice **the app's own coverage buffer downsampled by 4-8x** (a 480x270 click-through raster
→ a 120x68 or 60x34 grid). Finer buys nothing: the runtime dilates the mask by its own disparity
band before measuring, which erases sub-cell detail, and every extra cell is bytes copied inside
`xrEndFrame`.

**Any-coverage, on purpose.** A cell is marked if *any* overlapping source pixel is covered — a
single covered pixel marks its cell. Erring outward is correct here: the runtime measures the
background only *inside* the mask, so a cell wrongly cleared hides a real conflict while a cell
wrongly set at worst measures a little extra background. The app does **not** dilate, does **not**
clamp to its 3D zones and does **not** smooth — the runtime does all three, and pre-dilating here
would compound with its band.

**Zoned apps** pass `srcRectPx` (the zone's rect in window client pixels) instead of `nullptr`:
the coverage is placed into the window grid at that rect and every cell outside stays 0, which is
exactly the "leave the rest of the window unmasked" contract. `dxr::ContentMaskUnion()` ORs two
same-dimension grids together for an app with more than one 3D zone, and
`dxr::ContentMaskCoverageCells()` counts occupied cells — check it before chaining, since the
runtime treats an all-zero mask as absent and falls back to the content bounds.

`ContentMaskFromCoverage` returns false only on **degenerate input** (null source, a zero
dimension, `srcStride < srcW`, a non-positive `srcRectPx` extent, or a grid outside 1..512),
leaving `out` all-zero. A valid but fully-uncovered source is *not* a failure — it returns true
with an all-zero grid. `ChainContentMask` refuses a grid it cannot describe (dims outside 1..512,
or a `cells` buffer shorter than `width * height`) without touching `XrFrameEndInfo`, so a frame
is never left half-chained. As with `content_bounds.h`, if the pinned extensions header predates
the v3 bump this header defines an ABI-identical local `XrContentMaskDXR` and
`XR_TYPE_CONTENT_MASK_DXR` (guarded by `DXR_CONTENT_MASK_LOCAL_DEF`); both compile out once the
pin advances, with no call-site changes.

**Feeding it from the click-through region (no second readback).** On Windows/Vulkan,
`dxr::ClickThroughRegion` (`vk_clickthrough_region.h`) already reads back the union-over-views
alpha coverage every frame. `ClickThroughRegion::coverage()` exposes that buffer read-only —
one byte per texel, nonzero = covered, tightly packed at `coverageWidth() x coverageHeight()` —
so the mask costs a downsample rather than a second alpha readback. It is the **raw,
un-dilated** coverage (the region needs the dilated one; the depth budget must not be
pre-dilated), it lags one `update()` call like everything on that pipelined readback, and it is
`nullptr` until the first region has been applied. Nothing about how the click-through region
itself is computed changed.

```cpp
if (const uint8_t* cov = punch.coverage()) {
    dxr::ContentMaskFromCoverage(cov, punch.coverageWidth(), punch.coverageHeight(),
                                 punch.coverageWidth(), winW, winH, nullptr, 64, 64, cells);
}
```

## Depth-aware cursor (`cursor_depth.h`, `XR_DXR_cursor_depth` v5)

The runtime **draws** the depth cursor (ADR-046 Amendment 2 §B): a stereo sprite lifted just in
front of whatever content pops out of the screen under the pointer, and nothing at all (the OS
cursor is the cursor) over content on or behind the glass. The app only owns the depth under the
pointer. `dxr::CursorDepth` does the rest of the bookkeeping:

```cpp
#include "cursor_depth.h"

dxr::CursorDepth cursor;                          // inert until enable()
cursor.enable(cursorDepthSpecVersion);            // extensionVersion if you enabled XR_DXR_cursor_depth, else 0
cursor.setWindowCocoa((__bridge void *)view);     // or setWindowWin32(hwnd), or
                                                  // setPlatform(dxr::cursorPlatformX11(dpy, win))
cursor.setRayCast([&](const dxr::CursorRay &r) -> std::optional<float> {
    return scene.raycast(r.origin, r.dir);        // t of the first hit, or std::nullopt
});

// every frame:
cursor.chain(locateInfo, viewState);              // pointer UV + hit test + struct chaining
xrLocateViews(session, &locateInfo, &viewState, n, &n, views.data());
cursor.afterLocate(views.data(), activeViewCount);// hides the OS cursor exactly while willDraw
```

- **Zero cost when not enabled:** `enable(0)` (or never calling it) leaves both struct chains
  untouched and never touches the OS cursor. Enabled, a frame allocates nothing.
- **Depth source:** `setRayCast` (ray -> nearest hit; the helper fires rays from the two outer
  views through the cursor's footprint and keeps the hit nearest the viewer), `setHitTest` (full
  control: you get the views, the UV and the ready-made rays), or `useDepthLayer(true)` (spec v2:
  the runtime reads the depth you submit with `XR_KHR_composition_layer_depth`).
  For stereo content with **no depth at all** (SBS / stereo video, stereo photos, camera pairs),
  `useMeasuredDisparity(true)` (spec v7, ADR-046 Amendment 3): the runtime block-matches a
  cursor-sized patch between the two outermost views you submit and lifts the cursor over the
  nearest *confident* disparity; flat or repetitive texture leaves the cursor on the glass (the OS
  cursor). The request is per frame, so turning it off costs nothing from the next frame. Below v7
  it is not sent (the ray cast / hit test, if set, is the fallback). In-process native compositors
  only; IPC/service and display-zones frames report no content.
- **Look:** `setSprite(swapchain, hotSpot, sizeMeters, aspect)`; the default (`XR_NULL_HANDLE`)
  is the runtime's own look, the OS cursor's shape or the classic arrow. The footprint follows
  the sprite: the arrow's is the tip plus a ring around its body, the same rule as the runtime
  and the web SDK (`cursorArrowFootprint`).
- **Options:** `setAnchor()`, `setMargin()` (spec v3), `setCursorHeight()` (footprint size,
  default 0.03 of the canvas height), `setWantPlacement(true)` for diagnostics.
- **App-drawn cursor** (v1-v4 style): `setDrawMode(DrawMode::App)`, then draw your sprite at
  `placement().pose` / `placement().height` while `appShouldDraw()`.
- **Never no cursor:** the OS cursor is hidden only while the runtime reports `willDraw`, so a
  backend that cannot draw yet (spec v5: Metal draws first) leaves the flat OS cursor.

**Platforms.** The core is header-only and platform-neutral (it ships in `displayxr::rules`, so
Android legs can use it). Window adapters:

| Window | Adapter | Pointer | OS-cursor hide |
|---|---|---|---|
| Win32 `HWND` | `setWindowWin32(hwnd)` (`cursor_depth_win32.cpp`) | `GetCursorPos` -> client rect | answers `WM_SETCURSOR`/`HTCLIENT` with `SetCursor(NULL)` via a chained window proc; client area only |
| Cocoa `NSView*` | `setWindowCocoa(view)` (`cursor_depth_macos.mm`) | `mouseLocationOutsideOfEventStream` -> view bounds | `NSCursor hide/unhide`, balanced, on the main thread |
| Xlib `(Display*, Window)` | `setPlatform(dxr::cursorPlatformX11(dpy, win))` (header-only `cursor_depth_x11.h`; the app links libX11) | `XQueryPointer` | an invisible pixmap cursor on the window |
| Anything else (Wayland, Android, `displayxr::linux_window`, a custom toolkit) | manual: `setPointerUV(u, v)` / `clearPointerUV()` + `onDepthCursorShownChanged(cb)` | yours | yours, e.g. `win.set_cursor(shown ? DxrCursor::Hidden : DxrCursor::Default)` |

`dxr::cursorFootprintRays(views, activeCount, uv, heightFrac)` is usable on its own for an app that
keeps its own chaining. Reference adoption: the runtime's
`test_apps/handle/cube_handle_metal_macos`.

## Client-side window chrome (`csd_titlebar.h`)

A windowed 3D app on Linux draws its own title bar. On X11 that is how the app
owns the drag, so each step goes through the display processor's lattice snap.
On Wayland it is the only option, because GNOME's mutter offers no
server-side decorations. `displayxr::csd` is the single implementation
([#52](https://github.com/DisplayXR/displayxr-common/issues/52)). It covers
what must look and behave the same everywhere:

- **Metrics.** A 58 px bar, 30 px round buttons, and a bold 22.5 px title (1.5x libadwaita's, for legibility at a distance from a 3D panel), ellipsised,
  all in logical px multiplied by the desktop scale. The height is rounded to
  an even number of device px.
- **`hitTest()`.** Drag, Minimize, Close, and the resize band along the bar's
  top edge and corners.
- **State.** Hover, pressed, focused, maximised (square corners, no resize
  band), and `DoubleClick` for maximise and restore.
- **`render(w)`.** A **premultiplied RGBA8** raster of a **translucent**
  bar. By default it is a dark tint at about 65 % opacity, so the desktop
  shows through. A 1 px lighter top rim and a soft shadow under the title and
  glyphs keep it legible over light and dark desktops. The top corners are
  rounded with an anti-aliased 14 logical px radius and have **alpha 0**
  outside it. `pack()` repacks the raster for any 32-bit channel layout: an
  X11 visual's masks, or the wl_shm ARGB8888 masks.
- **`Style`.** The look is one parameter set: metrics (title size, bar height, buttons, radius), opacity (focused and
  backdrop), tint, corner radius, rim, separator, text shadow and button
  fills. `setStyle()` retunes it without touching the raster code.

The window system stays with whoever owns the window:

| window system | glue | alpha at the corners |
|---|---|---|
| X11 | `displayxr::linux_window` (`common/linux/dxr_x11_chrome`): `XPutImage` into the top-level | real on a 32-bit ARGB visual under a compositing manager. On an opaque visual, call `setSurfaceHasAlpha(false)`: the bar is then painted opaque with square corners. |
| native Wayland | `displayxr::linux_window` (`common/linux/dxr_wl_chrome`): a `wl_subsurface` holding a `wl_shm` ARGB8888 buffer, with no opaque region | always real |

**The bar is outside the 3D viewport.** The window or surface bound to the
runtime must be the content rect only. Then the canvas, the Kooima projection,
the swapchain and the atlas all exclude the bar, and the weave never lands on a
chrome pixel. Only the chrome is translucent. The 3D content stays opaque and
weaves exactly as before, and neither the weave nor a display processor's
background capture ever sees the bar. The bottom corners belong to the woven
content and stay square.

```cmake
target_link_libraries(your_linux_app PRIVATE displayxr::csd)
```

The title font comes from `DXR_CSD_FONT`, then fontconfig's bold sans-serif,
then well-known paths. With no font, the bar is drawn without a title.

## Automatic render scale (`auto_render_scale.h`)

`dxr::AutoRenderScale` is fed the time and the display period once per rendered frame and answers with
the scale to render the views at, from 1 down to a floor (0.5 by default). It knows nothing about what is drawn.

```cpp
#include "auto_render_scale.h"

dxr::AutoRenderScaleConfig config;
config.floor = 0.5;
config.extraStep = true;                       // only if the app has one more way to save
dxr::AutoRenderScale autoScale(config);
autoScale.restore(saved.scale, saved.extraStep, saved.ageSeconds);   // optional

// every frame; also true at the first one, so the state it starts from needs no code of its own
if (autoScale.frame({nowSeconds, displayPeriodMs})) {
    const auto& c = autoScale.lastChange();    // scale, previous, extraStep, reason
    SetRenderScale(c.scale);
    SetCheaperEffect(c.extraStep);             // what the extra step does is the app's business
}
```

- Two measuring windows over 1.12x the period lower the scale, by more for a larger miss. A raise is a trial that is
  taken back when it misses frames, with a growing wait before the next.
- By default a miss always lowers, down to the floor (and the extra step). Where the number of pixels is not what makes
  the frames late, such as a display that delivers every second refresh, it ends there and stays there for nothing.
- `config.judgeLowering = true` tries to notice that and go back up. **Experimental, not for shipping defaults:** it has only
  been tested on simulated devices, and reviews kept finding devices on which it left frames missing that a lower scale
  would have saved. It stays off until there are measurements from real devices.
- Call `reset()` for new content (it keeps the scale), and `pause()` while something other than the drawing decides the
  frame rate: loads, a covered or backgrounded window, the first frames after a resume, a 2D/3D switch, a refresh-rate change.
- Call `loaded(now)` instead of `reset()` when content has just finished loading: frames can be slow for many seconds
  while the GPU speeds up, so for 30 s raises come sooner and nothing is remembered.
- Remember `stateToSave()`, and only while its `held` is true: the last state that was on time for 30 s, or the lowest one
  after 30 s there. `held` can become false again. Never save `scale()`, which can be a passing one.

The header has the exact rules. The tests are JSON cases that ports to other languages run too:
[`tests/auto_render_scale/`](tests/auto_render_scale/README.md).

## Content browser (`displayxr::browser`, `common/browser/`)

The grid a viewer opens files from. The media player's gallery
([displayxr-demo-mediaplayer#160](https://github.com/DisplayXR/displayxr-demo-mediaplayer/issues/160))
was the first one; the model viewer copied it for its Android samples
([displayxr-demo-modelviewer#212](https://github.com/DisplayXR/displayxr-demo-modelviewer/pull/212)).
This target is the one shared copy of the parts that are not about any one
kind of content. Headers are `dxr_browser/<file>.h` (under
`common/browser/include/`), sources under `common/browser/src/`:

| file | what it is |
|---|---|
| `item.h` | `Item`: id, name, title, opaque `uri`, `ItemKind` (Image, Video, Model, Splat, Other), host `tags`, date, size, folder, source bits |
| `provider.h` | `ContentProvider`: where items and thumbnails come from (permission, refresh, `TakeItems`, `WantThumbnails` / `TakeThumbnail`, `Open`, optional delete) |
| `library.h` | `Library`: items under declared sources (flat, folder tree, grouped by folder), a kind filter, sort orders, folder previews, breadcrumbs; "can the app open it" is the host's callback |
| `layout.h` | `GridLayout` (tiles in sections under optional headers) and the pure rules: columns by width, rail or drawer, date sections, desktop click selection, view prefs as text |
| `touch_scroller.h` | `TouchScroller`: drag past a slop, fling with exponential decay, tap, long press |
| `grid_view.h` | `GridView`: **the drawing seam** (below), plus `SetCentered()` for a grid narrower than its band and `Reset()` |
| `thumbnail_cache.h`, `thumbnail_feeder.h` | which item's thumbnail is in which of the host's texture slots (least recently drawn goes first, never one drawn this frame), and the per-frame loop that asks the provider and hands thumbnails to the host's upload |
| `grid_3d.h` | the 3D grid's pure maths: where a tile's second picture is (`PairPacking`, `OtherViewRegion`, `SecondViewKey`), the per-tile depth shift and the zoom that makes room for it (`TileDepth`, `DepthPolicy`, `TileShift`, `PairCrops`; `AuthoredDepth()` for a pair already converged), the flat border fade (`TileFade`, `FadeWeight`), the UI-rect to per-view quad and scissor (`ViewQuad`, `ViewScissor`, `ShowsSecond`), the frame the host's renderer draws (`Grid3DFrame`), and the rendering-mode borrow (`BrowserMode`, `ModeBorrow`) |

**The drawing seam.** The module computes and the host paints. Each frame
`GridView` takes the pointer in host pixels and returns the visible tiles as
rects (`VisibleTile`: grid position, x, y, w, h, pressed). The host draws each
one with whatever it has: Dear ImGui draw lists, Vulkan quads, Direct2D. It also
uploads thumbnails into its own textures through `ThumbnailFeeder`'s callback.
That is why the module needs no UI library, no graphics API, no OpenXR and no
file access (content comes through the provider, so Android's content URIs and
APK assets work the same as paths). The chrome around the grid (top bar,
sources rail, menus) stays the host's.

**The 3D grid** (`grid_3d.h`). With the panel in its 3D mode a tile can show a
pair of pictures: the first in the views that show the left image, the second
in the others (`ShowsSecond(view, cols)`; a 2x2 quad mode alternates by
column). The host keeps drawing its 2D UI as the flat chrome, transparent over
the tiles, and draws the tiles itself into its projection layer at the rects the
UI laid out that frame: it fills a `Grid3DFrame` (one `PairTile` per tile, the
clip, the background, the fade) and, per view, draws each tile's quad
(`ViewQuad`) inside the clip (`ViewScissor`), sampling the view's crop and
fading to the background over the border (`FadeWeight` is the shader's
reference), so a tile's edge sits at the display plane. A tile's depth is a
shift of the two crops (`PairCrops`): measured pairs go just behind the plane
(`DepthPolicy`), authored pairs stay as made (`AuthoredDepth()`). The shift is in
tile widths, so a tile keeps its proportions in depth at any size. In 2D the
host draws the first picture alone, as before. While the browser shows it
borrows a rendering mode (`ModeBorrow`: flat, or the 3D mode when the 3D grid
is on, `BrowserMode`) and hands back the app's own on close. `ViewPrefs::grid3D`
(`grid3d=on`) keeps the choice between launches. The media player's
`src/browser/StereoGrid.h` is where this came from; it keeps its own copy for
now.

What stays with an app: anything about one kind of content (the media player's
stereo classification and depth measurement, its slide gesture), platform
providers (the Windows shell, MediaStore), the GPU thumbnail atlas and the
renderer that draws the 3D grid.

**Taking it.** `common/browser/` has its own `CMakeLists.txt`: pure C++17, no
dependency, no displayxr-common option, so a host can take the target alone.
That suits a leg that only fetches this repo's sources (an Android build that
never runs the top-level CMake):

```cmake
FetchContent_Declare(displayxr_common
    GIT_REPOSITORY https://github.com/DisplayXR/displayxr-common.git
    GIT_TAG v2.39.0)
FetchContent_GetProperties(displayxr_common)
if(NOT displayxr_common_POPULATED)
    FetchContent_Populate(displayxr_common)     # sources only
endif()
add_subdirectory(${displayxr_common_SOURCE_DIR}/common/browser
                 ${CMAKE_BINARY_DIR}/dxr_browser EXCLUDE_FROM_ALL)
target_link_libraries(your_viewer PRIVATE displayxr::browser)
```

A host that already brings in the whole project (`FetchContent_MakeAvailable`)
gets the same `displayxr::browser`. Either way the target's public include root
holds only `dxr_browser/`, so linking it adds no other displayxr-common header
to the host's path, and the prefix cannot collide with a host's own `browser/`
folder.

**The long-press rule.** A press held still on a tile is a tap when released,
however long it was held, unless the host calls `GridView::TakeLongPress()`
while it is held; the call that returns true makes it a long press, and its
release is then no tap. A host with no long-press action never calls it.

A minimal host: one source, a captioned grid, tap to open. The draw calls are
the host's own.

```cpp
#include "dxr_browser/browser.h"
using namespace dxr::browser;

Library library;              // library.SetDefaultSource("Samples", true): one source, in provider order
GridView view;
ThumbnailFeeder feeder;       // feeder.Reset(16) once: the host has 16 texture slots
std::vector<size_t> shown;    // the items in grid order

void OnItems(ContentProvider& provider) {
    provider.Refresh();
    std::vector<Item> items;
    if (provider.TakeItems(items)) {
        library.SetItems(std::move(items));
        shown = library.Query(library.Sources()[0], ViewOptions{});
    }
}

void Frame(ContentProvider& provider, const Pointer& in, double now) {
    view.SetViewport(0, topBarH, winW, winH - topBarH);
    view.SetSlop(8 * dp);
    view.SetCentered(true);   // a few tiles sit in the middle, not at the left
    const int columns = GridColumns(winW / dp);
    const float tile = GridView::TileWidth(winW, columns, gutter);
    view.Build({shown.size()}, false, columns, tile, gutter, 0, tile + captionH);

    if (in.pressed) view.Press(in.x, in.y, now);
    if (in.moved) view.Move(in.x, in.y, now);
    size_t tapped;
    if (in.released && view.Release(now, tapped))
        provider.Open(library.Items()[shown[tapped]].id);
    if (in.wheel) view.Wheel(in.wheel);
    view.Update(now);

    std::vector<VisibleTile> tiles;
    view.Visible(tiles);
    feeder.NextFrame();
    const auto idOf = [&](size_t position, int64_t& id) {
        if (position >= shown.size()) return false;
        id = library.Items()[shown[position]].id;
        return true;
    };
    feeder.Pump(provider, tiles, idOf, 512, 4, [&](int slot, const Thumbnail& t) {
        return MyTextures.Upload(slot, t.rgba.data(), t.width, t.height);  // false: next frame
    });

    MyClip(0, topBarH, winW, winH - topBarH);
    for (const VisibleTile& t : tiles) {
        const Item& item = library.Items()[shown[t.position]];
        int slot;
        if (feeder.Use(item.id, slot)) MyDrawImage(slot, t.x, t.y, t.w, t.w);
        else MyDrawPlaceholder(item.kind, t.x, t.y, t.w, t.w);
        if (t.pressed) MyDrawHighlight(t.x, t.y, t.w, t.h);
        MyDrawText(item.Caption(), t.x, t.y + t.w, t.w, captionH);
    }
}
```

A provider over bundled files implements only `Refresh`, `TakeItems`,
`WantThumbnails`, `TakeThumbnail` and `Open`; access, delete and the rest have
defaults. When the browser shows again, `view.Reset()` puts the grid back at
the top with no press in progress. The contract tests are
`tests/browser/browser_*_test.cpp`; they need only this target, so they build
and run with `DISPLAYXR_BUILD_MATH_OPENXR=OFF` too.

## Viewer control kit (`displayxr::ui`, `common/ui/`)

The chrome every DisplayXR viewer draws around its content -- one design, sized in
density-independent pixels (dp), on Windows, macOS, Linux and Android. Promoted from
the media player's ImGui HUD (its ImGui layer, icons, text fitting and dark-glass
style) and extended with the responsive pieces.

**Two targets.**

| target | what | needs |
|---|---|---|
| `displayxr::ui_layout` | `theme.h` (colours, sizes, radii, type, breakpoints, timings), `size_class.h`, `scale.h` (`PxPerDp*`, `Insets`), `glyph.h`, `layout.h` (controls as data, `LayoutChrome`, `LayoutSheet`), `auto_hide.h`, `mode_switch_control.h` | C++17 only |
| `displayxr::ui` | `imgui_layer.h` (the ImGui HUD on Vulkan), `icons.h`, `text.h`, `style.h`, `ui_scale.h`, `chrome.h` (`dxr::ui::Chrome`: draws the layout, returns presses), `log.h` | Dear ImGui v1.91.5 (fetched; target `displayxr_imgui`) + Vulkan headers. Built only when Vulkan is found, or on Android |

**Size classes** (window width in dp): Compact < 600, Medium 600-1023, Expanded >= 1024;
a window under 480 dp tall is *short*. Touch targets are 48 dp; desktop buttons 40 dp
(44 in the dock).

**The dock follows the orientation.** In portrait (and square) it is the bottom bar; a
short portrait window merges the top bar and the dock into one bottom bar. In landscape
(width > height) it is a vertical **rail** on the right edge, vertically centred,
icon-only (labels become tooltips, drawn to its left), with the same priority folding
into a More at its foot and the same auto-hide; sheets and menus opened from it open to
its left. A short landscape window keeps an ordinary top bar plus the rail -- there is
no merged bar there, since the bottom band is free and the controls get their own
column. `ChromeSpec::dockPlacement` forces `Bottom` or `Rail`. `ChromeLayout::ContentArea()`
is the rect the bars leave (under the top bar, left of the rail / above the dock):
viewers frame their content in it.

**Controls as data.** An app describes each control -- `id`, `icon`, `label`, `keyHint`,
`priority` (1 never folds), `kind` (button, toggle, menu, the 2D/3D switch, a stepper),
state -- for the top bar and the dock, plus rows that only live in More. When a row does
not fit, labels go first (lowest priority first), then the lowest-priority controls fold
into More; Compact keeps at most four dock controls, Medium six. Each frame
`Chrome::Build` returns `Press{id, option}`s; `back` and `help` are reserved ids.

**The 2D | 3D switch** never changes the mode itself: `ModeRequestFor(press)` says To2D /
To3D, and the app raises the request its keys raise (`mode_keys.h`), so the change goes
through its `dxr::ModeSwitch`. Under a workspace controller the switch shows disabled.

**Auto-hide.** In 3D the chrome fades after 4 s without input and comes back on any
input; in 2D it never hides. A press while it is hidden only shows it.

**The setting chip.** `Chrome::ShowChip(icon, text)` (any thread) names a setting that just
changed ("Lighting · Studio", "3D on"): one pill at the top centre, just under the top
bar, fading in 150 ms, holding 1.2 s and fading out 300 ms (`chip.h`, timings in
`theme.h`). A new chip replaces the text in place and restarts the hold. It takes no
input and no focus, draws even while the rest of the chrome is auto-hidden (without
bringing it back), and with `SetReducedMotion(true)` shows and hides without fading.
`ChromeFrame::toast` shares the same slot. A viewer should not poke the chrome on a
keyboard shortcut: the chip is the feedback.

**Taking it.**

```cmake
add_subdirectory(${displayxr_common_SOURCE_DIR}/common/ui
                 ${CMAKE_BINARY_DIR}/dxr_ui EXCLUDE_FROM_ALL)
target_link_libraries(your_viewer PRIVATE displayxr::ui)
```

The host must not compile Dear ImGui itself; it uses the kit's (`imgui.h`,
`imgui_impl_vulkan.h` are on the public include path). `DXR_UI_IMGUI_SDL3` and
`DXR_UI_IMGUI_DXRWIN` select the media player's platform pumps.

**Tests.** `tests/ui/ui_layout_test.cpp` lays the chrome out at 360, 600, 900, 1280 and
1920 dp, at four heights (two of them short), at three densities, for desktop and
touch, with and without insets, and asserts no overlaps, nothing outside the safe
area, minimum sizes, every control reachable, and the per-class rules. Set
`DXR_UI_LAYOUT_SVG_DIR=<dir>` to get each layout as an SVG.

## Linux app window (`displayxr::linux_window`, `common/linux/`)

The one desktop-Linux window for DisplayXR apps: **X11 or native Wayland in a
single binary, chosen by capability at startup**. The runtime's Linux test apps
and every demo use it; never copy it into an app.

**Selection** (`DxrLinuxWindow::select`):

1. An explicit `--platform=x11|wayland|auto` (`parse_platform_args`; the old
   `--backend=` spelling is accepted) always wins.
2. `auto` **prefers native Wayland when the compositor is Wayland-ready**. The
   compositor must advertise `wp_fractional_scale_v1` + `wp_viewporter`, and
   the window-geometry GNOME Shell extension must own
   `org.displayxr.WindowGeometry` on the session bus. The case for
   native Wayland is correctness, not GPU cost: no XWayland copy or resample,
   no global-scale quantisation of window placement, and an exact 1:1 buffer
   mapping. A field report of 35% vs 60% GPU is unconfirmed. A controlled A/B
   on an integrated GPU showed no backend advantage; the app's own rendering
   dominates.
3. Otherwise **X11**: if `XOpenDisplay` succeeds (XWayland counts), it is used.
   This covers Ubuntu 22.04, whose GNOME 42 has no fractional-scale protocol,
   and sessions without the extension.
4. Native Wayland is also the fallback when no X server answers.

The verdict is logged on every `auto` run. The policy is one constant in
`dxr_linux_window.cpp` (`kAutoPrefersReadyWayland`).

On native Wayland the helper hands the compositor a drag lattice at each press
(`dxr_wl_placement`, needs `libdbus-1-dev` at build time). The compositor then
keeps the weave phase still while it drags the window. This needs the
extension version that serves the lattice.

Building that table asks the display processor about ~16k positions. With only
`set_snap_provider()` installed that is one call each, a service round trip
each for an IPC client. `set_snap_grid_provider()` lets the helper ask for them
as regular grids that it plans itself (`dxr_wl_lattice::plan_grids`): one call
at 100 % and 200 %, one per rounding residue at a fractional scale (150 %: 4).
The table is the same either way (`tests/linux_window_lattice_test.cpp`).

**Content drags on a secondary button** (`wayland_drag_button = 3`, the demos'
right-button drag). mutter ends its own move grab only on the release of button
1, so a right-button `xdg_toplevel.move` kept following the pointer after the
release. On mutter the helper therefore hands a secondary-button drag to the
window-geometry extension's pointer drag (placement capability 4), which ends
the moment the button is up; without that extension version the button does not
move the window (one WARN; the title bar still does). Button 1, and every
button on a compositor that ends a move grab on any release, still goes to
`xdg_toplevel.move`. The rules live in `dxr_drag.h`
(`tests/linux_window_drag_test.cpp`).

**The X11 drag** ends on its release, and also on the first motion or pointer
query that shows the drag button up, so a release that never reaches the window
cannot leave it glued to the pointer. Each step lands on the phase-correct
position nearest the drag line among every origin the snap offers within 7 px
(the same `along² + 9·across²` rule, capped at 6 px of lead or lag, that the
extension applies on Wayland), and a landing the window manager moved
re-anchors the lattice there: a window created at an odd position under
XWayland at 200 % otherwise asked for odd, unreachable positions for a whole
drag.

No environment variable (`WAYLAND_DISPLAY`, `XDG_SESSION_TYPE`, …) is read to
decide: the only questions are "does the connection succeed" and "what does the
server advertise". After `create()`, the live connection is re-verified and
logged (`connection_description()`), so what a run got is never inferred from
compile-time macros.

**API** (see `dxr_linux_window.h`):

| call | what |
|---|---|
| `select()` / `probe()` / `parse_platform_args()` | the rule above |
| `create(backend, DxrLinuxWindowDesc)` | size, title, panel rect (INV-1.3: a panel-sized window goes fullscreen on the panel), `transparent`, `x11_header_bar`, `x11_drag_button` / `wayland_drag_button`, `keep_above` |
| `request_initial_rect(x, y, w, h)` | call before `create()`: an app's `--rect`. The CONTENT opens at exactly that desktop device-px rect, windowed at any size. X11: created there and re-moved after the map (X root coordinates). Wayland: sized at the target output's scale, then placed through the window-geometry extension's `MoveWindow` once the first frame is presented (the runtime's device convention, `u_wayland_geom.h`); without the extension the compositor's placement stands. One `initial rect:` log line per outcome |
| `session_binding_chain(next)` | the `XR_DXR_xlib_window_binding` or `XR_DXR_wayland_surface_binding` (+ `XrWaylandSurfaceGeometryDXR`) struct to chain into `xrCreateSession`, with `transparentBackgroundEnabled` |
| `attach_session(instance, session)` | arms the per-frame Wayland geometry feed (`xrSetWaylandSurfaceGeometryDXR`) |
| `pump_events(on_event, &running)` | keys (X11 keysyms at level 0 on both backends, + modifiers, auto-repeat marked; a `KeyDown` also carries the UTF-8 `text` it types — printable characters only, never with Ctrl/Alt, so Enter / Backspace / Ctrl+K stay keysym-only), buttons, motion, scroll, focus, pointer-leave, content resizes and file `Drop`s (`paths`: decoded local paths for `file:` URIs, other URIs verbatim), all in content buffer px |
| `set_text_input(bool)` | full text entry: an XIM input context on X11 (`Xutf8LookupString`), libxkbcommon's compose table on Wayland — dead keys / Compose produce `text`. Off by default (no input context, no `XFilterEvent`: the key path is unchanged) |
| `set_cursor(DxrCursor)` | the pointer shape over the content (`Default`, `Pointer`, `Text`, `Move`, resize arrows, `Hidden`, ...): `wp_cursor_shape_v1` on Wayland, themed font cursors on X11. The header bar and resize edges keep their own shapes; the app's returns on re-entry |
| `current_size()` | content size in buffer px (the swapchain's space) |
| `toggle_fullscreen()` | F11 — also handled inside the pump |
| `set_input_region()` / `clear_input_region()` | click-through: XShape `ShapeInput` on X11, `wl_surface.set_input_region` on Wayland; the header bar is always kept clickable |
| `set_title()`, `set_keep_above()` | |
| `set_transparent_background()` | call from the transparency toggle (Ctrl+T): hides the header bar while the app draws transparent, on both backends, with the content rect unchanged (`desc.transparent_background` for a transparent start) |
| `set_decorated()` / `is_decorated()` | run-time decorations (an app's B key): the WM frame on X11 (WM-owned, unsnapped move while on), the client title bar on Wayland; `desc.wayland_title_bar = false` starts a Wayland window without it |
| `--frame-stats[=SECONDS]` / `DXR_FRAME_STATS` | periodic frame-time log (avg, p95, max, fps, platform, content buffer size), for like-for-like A/Bs without GPU tooling. `desc.width/height` are device pixels on both backends, so the same request gives the same buffer. |
| `set_snap_provider()` + `DxrWeaveSnap` | the drag's lattice snap through `xrWeaveSnapWindowRectDXR` |
| `set_snap_grid_provider()` + `DxrWeaveSnap::grid_callback` | optional: the Wayland drag lattice's probe as a few `xrWeaveSnapWindowGridDXR` calls (`XR_DXR_weave` spec 11) instead of one call per point; install it next to the per-point provider |

On native Wayland, fullscreen onto the panel output is requested only once the
surface is **mapped** (its first `wl_surface.enter`). mutter discards the output
of a `set_fullscreen` made before the first buffer and uses whatever monitor it
considers current. The surface's actual output is logged and compared with the
panel's (`MATCH` / `MISMATCH`).

**File drops** need nothing from the app either: the window accepts
`text/uri-list` on its content and reports one `Drop` event per drop. On
Wayland (`wl_data_device` v3, `dxr_wl_dnd`) the payload is read from its pipe
a little per pump, never blocking a frame, capped at 1 MiB and 3 s; on X11
(XDND v5, `dxr_x11_dnd`) it is the `XdndSelection`, read on `SelectionNotify`.
The parser and the pipe drain are pure and unit tested
(`tests/linux_window_input_test.cpp`); the X11 drop runs end to end against a
second client in `tests/linux_window_test.cpp`.

Capture exclusion needs nothing from the app: the display processor asks the
window-geometry extension to exclude every window of the process. On X11 the
helper sets `_NET_WM_PID` so the compositor can attribute the window to it.

```cmake
target_link_libraries(your_linux_app PRIVATE displayxr::linux_window)
```

Build dependencies: `libx11-dev` (required), plus the optional
`libxrandr-dev`, `libxext-dev` (XShape), `libwayland-dev` + `libwayland-bin`
(the Wayland leg; the protocol XML is vendored), `libxkbcommon-dev`, and
`libdbus-1-dev` (the Wayland drag lattice). The Wayland-ready probe loads
libdbus-1 at run time.

## Integration

Consume via CMake `FetchContent`, pinned to a tag — the same pattern the DisplayXR runtime uses for its other deps. Don't vendor a copy (that's exactly the drift this repo exists to kill).

```cmake
include(FetchContent)
# For displayxr::common only — the dir containing openxr/XR_EXT_*.h:
set(DISPLAYXR_EXTENSIONS_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/openxr_includes" CACHE PATH "")
FetchContent_Declare(
    displayxr_common
    GIT_REPOSITORY https://github.com/DisplayXR/displayxr-common.git
    GIT_TAG v0.3.0
)
FetchContent_MakeAvailable(displayxr_common)

target_link_libraries(your_engine_plugin PRIVATE displayxr::math)   # engines
target_link_libraries(your_app           PRIVATE displayxr::common) # C++ apps (math comes transitively)
```

For local co-development against a checkout, point CMake at it:
`-DFETCHCONTENT_SOURCE_DIR_DISPLAYXR_COMMON=../displayxr-common`.

**Dependency:** `displayxr::math` is typed in OpenXR types (`XrVector3f`/`XrPosef`/`XrFovf`), so it links `OpenXR::headers` (headers only — the build above fetches OpenXR-SDK with the loader disabled). Every real consumer already builds against OpenXR.

**Matrix convention:** output matrices are **column-major** with **OpenGL `[-1,1]` clip-depth**. DirectX callers transpose into row-major `XMMATRIX`; D3D/Vulkan/Metal callers also remap depth to `[0,1]` via `convert_projection_gl_to_zero_to_one()` (`include/projection_depth.h`) — applied to the per-view `projection_matrix`. GL needs no remap.

## N-View Multiview

Both APIs accept an array of N eye positions and produce N views. This works for stereo (2 views), quad (4 views), or any N-view light field display:

```c
XrVector3f eyes[4] = { ... };  // 4 eye positions from tracker
Display3DView views[4];
display3d_compute_views(eyes, 4, &nominal, &screen, &tunables, &pose, near_offset, far_offset, 0, views);
// views[0..3] each have their own view_matrix + projection_matrix
```

That is the *math* for N views. The OpenXR-level permission to submit N views is a separate, app-called
opt-in — see [Opting in to `PRIMARY_MULTIVIEW_DXR`](#opting-in-to-primary_multiview_dxr-dxr_view_configh):
under `PRIMARY_STEREO` the runtime accepts exactly 2.

## Documentation

- [Math Reference](docs-math-reference.md) — full pipeline derivation with diagrams
- [DisplayXR Runtime](https://github.com/DisplayXR/displayxr-runtime) — the OpenXR runtime that uses this library
- [Kooima's Original Paper](http://csc.lsu.edu/~kooima/articles/genperspective/) — the foundational algorithm

## Roadmap

Epic [#396](https://github.com/DisplayXR/displayxr-runtime/issues/396) status:

- **W2** (`v0.1.0`) ✅ — math-only first cut.
- **W3** (`v0.2.0`) ✅ — all 5 consumers (runtime test apps, both demos, Unreal, Unity) pin `displayxr::math` by tag; Layer 1 window/canvas resolve added.
- **W4** (`v0.3.0`) ✅ — `displayxr::common` C++ scaffolding target; the 3 C++ consumers migrate off their vendored `common/` copies.
- **W7** (`v0.4.0`) ✅ — **type-neutral core** (`displayxr::math_core`, own `dxr_*` POD types, zero OpenXR dep, `include/dxr_view_math.{h,c}`) now holds ALL the math; `displayxr::math` is a byte-compatible cast-wrapper over it (existing pins unaffected). New **`displayxr::math_xrt`** — the xrt-typed FOV-only wrapper the DisplayXR runtime links in place of its hand-synced `m_camera3d_view`/`m_display3d_view`/`m_multiview` ports (gated on `DISPLAYXR_XRT_INCLUDE_DIR`, the dir containing `xrt/xrt_defines.h`; set `DISPLAYXR_BUILD_MATH_OPENXR=OFF` to skip all OpenXR provisioning). Runtime render-ready output ≡ app-from-raw output **by construction** — the `XR_DXR_view_rig` equivalence guarantee.

## License

[ISC License](LICENSE) — same as the DisplayXR runtime.

## Source of truth

This repository is the **canonical home** for the shared math and scaffolding. The `display3d_view.*` / `camera3d_view.*` were reconciled from `displayxr-runtime`'s `test_apps/common/` (the most-advanced superset, with ZDP-anchored clip, `near_z/far_z` outputs, `vulkan_flip_y`, `center_view`, and `selftest`); `common/` was reconciled as the superset of the runtime test apps + both demos' forks (file-picker state machine and window-space-layer generics from the model-viewer fork, ADR-021/#441/#425/#457 features from the runtime). Both now lead: consumers pin a tag; changes land here first.
