cmake_minimum_required(VERSION 3.21)

# VERSION tracks the NEXT git tag. The tags are the version of record (consumers
# pin GIT_TAG, nothing reads this field) — it had drifted to 0.4.0 against v2.13.0.
project(displayxr_common
    VERSION 2.41.0
    DESCRIPTION "Shared off-axis Kooima projection math + C++ app scaffolding for DisplayXR 3D displays"
    LANGUAGES C CXX)

# Objective-C++ for the macOS scaffolding sources (.mm). Safe if the consumer
# already enabled it; required for the standalone (CI) build on Apple.
if(APPLE)
    enable_language(OBJCXX)
endif()

option(DISPLAYXR_COMMON_BUILD_TESTS "Build the displayxr-common selftest harness" ON)

# #396 W7: lets a consumer take ONLY the type-neutral math core (and the
# optional xrt wrapper below) with ZERO OpenXR provisioning — the DisplayXR
# runtime's core build sets this OFF so FetchContent-ing this project pulls
# no OpenXR-SDK headers and no displayxr-extensions fetch. Defaults preserve
# existing consumer behavior (app consumers keep math + common as before).
option(DISPLAYXR_BUILD_MATH_OPENXR "Build the OpenXR-typed displayxr::math wrapper (+ displayxr::common)" ON)

# Directory containing xrt/xrt_defines.h (the DisplayXR runtime's
# src/xrt/include). When set, the xrt-typed FOV-only wrapper target
# displayxr::math_xrt is built — mirrors the DISPLAYXR_EXTENSIONS_INCLUDE_DIR
# mechanism below. Standalone builds (this repo's CI) leave it empty; the
# runtime CI compiles the wrapper on every PR.
set(DISPLAYXR_XRT_INCLUDE_DIR "" CACHE PATH
    "Directory containing xrt/xrt_defines.h — enables displayxr::math_xrt")

include(FetchContent)

# ---------------------------------------------------------------------------
# displayxr::math_core — the type-neutral math core (#396 W7)
#
# THE implementation of the Kooima display-centric + camera-centric rig math,
# on its own dxr_* POD types. Zero dependencies (no OpenXR, no xrt). Both
# typed wrappers (displayxr::math below, displayxr::math_xrt) are pure
# pointer-casts over this target — which is exactly what makes the runtime's
# render-ready output and an app's computed-from-raw output the same function
# by construction (XR_DXR_view_rig equivalence guarantee).
# ---------------------------------------------------------------------------
add_library(displayxr_math_core STATIC
    include/dxr_view_math.c
)
add_library(displayxr::math_core ALIAS displayxr_math_core)
target_include_directories(displayxr_math_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
set_target_properties(displayxr_math_core PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# displayxr::csd — client-side window chrome (displayxr-common#52)
#
# THE header-bar painter for weaving desktop windows: metrics, hit testing,
# interaction state and a premultiplied RGBA raster with GNOME's rounded top
# corners. Knows no window system (the X11 / Wayland glue stays with the app /
# helper that owns the window) and needs no OpenXR, so it sits outside the
# DISPLAYXR_BUILD_MATH_OPENXR gate. Its own target — not part of
# displayxr::common — so a consumer pinned to an older displayxr::common can
# still take just this.
# ---------------------------------------------------------------------------
add_library(displayxr_csd STATIC
    common/csd_titlebar.cpp
    common/csd_titlebar.h
    common/stb_truetype.h
)
add_library(displayxr::csd ALIAS displayxr_csd)
target_include_directories(displayxr_csd PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common>
    $<INSTALL_INTERFACE:common>
)
set_target_properties(displayxr_csd PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
)

# ---------------------------------------------------------------------------
# displayxr::browser — the content browser shared by the DisplayXR viewers
#
# THE grid of items a viewer opens files from (the media player's gallery, the
# model viewer's samples, a splat picker, the shell's file picker): the item
# type, the content-provider interface, the library that sorts items into
# sources and folders, the grid layout, touch scrolling with fling, and the
# thumbnail slot cache + feeder. Moved from the media player's src/browser/.
#
# It draws nothing: GridView says which tiles are on screen and where, and the
# host paints them with its own UI (Dear ImGui, Vulkan, Direct2D) and uploads
# thumbnails into its own textures. So: no UI library, no graphics API, no
# OpenXR, no file I/O (content comes through the provider) — portable C++17
# for Windows, macOS, Linux and the Android NDK, outside the
# DISPLAYXR_BUILD_MATH_OPENXR gate like displayxr::csd. Public includes are
# "dxr_browser/<file>.h" only.
# ---------------------------------------------------------------------------
# The target lives in common/browser/CMakeLists.txt so a source-only host can
# add_subdirectory() it alone (see that file).
add_subdirectory(common/browser)

# ---------------------------------------------------------------------------
# displayxr::ui_layout + displayxr::ui -- the responsive control kit shared by the
# DisplayXR viewers (top bar, dock with priority folding into More, sheets, help,
# the 2D/3D switch, auto-hide), sized in dp. ui_layout is pure C++17 (tested headless);
# ui adds Dear ImGui + Vulkan and is built when Vulkan headers are found. Outside the
# OpenXR gate like displayxr::browser. See common/ui/CMakeLists.txt and the README.
# ---------------------------------------------------------------------------
add_subdirectory(common/ui)

# ---------------------------------------------------------------------------
# displayxr::auto_render_scale — dxr::AutoRenderScale, the automatic render scale
#
# Lowers the scale the views render at until the frames arrive in time, and
# carefully raises it again. Pure C++17 (no OpenXR, no graphics API, no platform),
# so it sits outside the OpenXR gate and builds for every platform incl. Android;
# displayxr::common links it too. A source-only host compiles the one .cpp.
# ---------------------------------------------------------------------------
add_library(displayxr_auto_render_scale STATIC
    common/auto_render_scale.cpp
    common/auto_render_scale.h
)
add_library(displayxr::auto_render_scale ALIAS displayxr_auto_render_scale)
target_include_directories(displayxr_auto_render_scale PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common>
    $<INSTALL_INTERFACE:common>
)
set_target_properties(displayxr_auto_render_scale PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
)

# ---------------------------------------------------------------------------
# displayxr::math_xrt — xrt-typed FOV-only wrapper for the DisplayXR runtime
# (#396 W7). Built only when the consumer provides the xrt core headers.
# ---------------------------------------------------------------------------
if(DISPLAYXR_XRT_INCLUDE_DIR)
    add_library(displayxr_math_xrt STATIC
        include/displayxr_math_xrt.c
    )
    add_library(displayxr::math_xrt ALIAS displayxr_math_xrt)
    target_include_directories(displayxr_math_xrt PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
        "${DISPLAYXR_XRT_INCLUDE_DIR}"
    )
    target_link_libraries(displayxr_math_xrt PUBLIC displayxr::math_core)
    set_target_properties(displayxr_math_xrt PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
endif()

if(DISPLAYXR_BUILD_MATH_OPENXR)

# ---------------------------------------------------------------------------
# OpenXR headers
#
# displayxr::math (the app-side FOV+matrix layer) is typed in OpenXR types
# (XrVector3f / XrQuaternionf / XrFovf / XrPosef). It needs only the *headers*,
# not the loader, so pull OpenXR-SDK with the loader / layers / tests disabled
# and link its header-only interface target. Every real consumer (runtime test
# apps, demos, Unreal, Unity) already builds against OpenXR, so this avoids the
# type-redefinition that a vendored copy of those structs would risk.
#
# (The math itself no longer needs OpenXR: it lives in the type-neutral
# core above. This whole block provisions headers for the Xr-typed WRAPPER
# and displayxr::common only, hence the DISPLAYXR_BUILD_MATH_OPENXR gate.)
# ---------------------------------------------------------------------------
# OpenXR headers for the Xr* types. Three cases, in priority order:
#
#  1. The consumer already provides an OpenXR target (OpenXR::headers or
#     OpenXR::openxr_loader) — reuse it.
#  2. Nothing yet, AND the consumer find_package(OpenXR)s LATER (e.g. a demo
#     whose apps set up OpenXR in subdirectories after add_subdirectory(common)).
#     We must NOT create OpenXR::* targets here: OpenXR-SDK's export set defines
#     OpenXR::headers, and the consumer's later find_package then fails with
#     "some (but not all) targets in this export set were already defined". So
#     we POPULATE the SDK source (its openxr.h is committed) WITHOUT running its
#     CMake, and expose the include dir via a privately-named interface target.
#  3. The truly standalone build (this repo's own CI selftest) also lands in (2)
#     and just uses the populated headers.
if(TARGET OpenXR::headers)
    set(DISPLAYXR_MATH_OPENXR OpenXR::headers)
elseif(TARGET OpenXR::openxr_loader)
    set(DISPLAYXR_MATH_OPENXR OpenXR::openxr_loader)
else()
    FetchContent_Declare(
        openxr_sdk_headers
        GIT_REPOSITORY https://github.com/KhronosGroup/OpenXR-SDK.git
        GIT_TAG release-1.1.43
        GIT_SHALLOW TRUE
    )
    FetchContent_GetProperties(openxr_sdk_headers)
    if(NOT openxr_sdk_headers_POPULATED)
        FetchContent_Populate(openxr_sdk_headers)
    endif()
    add_library(displayxr_openxr_headers INTERFACE)
    target_include_directories(displayxr_openxr_headers INTERFACE
        "${openxr_sdk_headers_SOURCE_DIR}/include")
    set(DISPLAYXR_MATH_OPENXR displayxr_openxr_headers)
endif()

# ---------------------------------------------------------------------------
# displayxr::math — pure-C Kooima off-axis projection (FOV + matrices)
#
# OpenXR-typed wrapper over displayxr::math_core (#396 W7) — the .c members
# are pure pointer-casts; the math itself lives in dxr_view_math.c:
#   display3d_view.{c,h}   display-centric rig + projection + center-view + selftest
#   camera3d_view.{c,h}    camera-centric rig
#   projection_depth.h     GL [-1,1] -> [0,1] clip-depth remap for D3D/VK/Metal
#
# NOTE: dxr_math.h is intentionally NOT here — it is a Windows-only
# (DirectXMath, C++) Leia SDK reference example, not portable math; it stays
# app-local.
# ---------------------------------------------------------------------------
add_library(displayxr_math STATIC
    include/display3d_view.c
    include/camera3d_view.c
)
add_library(displayxr::math ALIAS displayxr_math)

target_include_directories(displayxr_math PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(displayxr_math PUBLIC displayxr_math_core ${DISPLAYXR_MATH_OPENXR})
set_target_properties(displayxr_math PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# DisplayXR OpenXR extension headers (XR_DXR_display_info.h,
# XR_DXR_win32_window_binding.h, XR_DXR_workspace_file_dialog.h,
# XR_DXR_atlas_capture.h, XR_DXR_mcp_tools.h, …) — needed by
# xr_session_common / xr_window_space_hud in displayxr::common. These are NOT
# in the Khronos OpenXR-SDK; their source of truth is the runtime's
# src/external/openxr_includes, auto-published to
# github.com/DisplayXR/displayxr-extensions. Mirrors the OpenXR guard above,
# in priority order:
#
#  1. The consumer sets DISPLAYXR_EXTENSIONS_INCLUDE_DIR (the directory
#     CONTAINING openxr/XR_EXT_*.h) before bringing in this project —
#     preferred: the lib then compiles against the consumer's exact header
#     snapshot, and when that dir also carries the full Khronos set (it does
#     for every current consumer) it wins the include order over any fetched
#     SDK copy, so lib TUs and app TUs see the SAME openxr.h.
#  2. Standalone (this repo's own CI): fetch displayxr-extensions at a pinned
#     commit (the repo is untagged). Privately-named interface target — never
#     creates OpenXR::* names, same reasoning as the guard above.
# ---------------------------------------------------------------------------
if(DISPLAYXR_EXTENSIONS_INCLUDE_DIR)
    add_library(displayxr_ext_headers INTERFACE)
    target_include_directories(displayxr_ext_headers INTERFACE
        "${DISPLAYXR_EXTENSIONS_INCLUDE_DIR}")
else()
    FetchContent_Declare(
        displayxr_extensions_headers
        GIT_REPOSITORY https://github.com/DisplayXR/displayxr-extensions.git
        # displayxr-extensions@main 2026-09-21. Carries XR_DXR_display_info.h
        # SPEC_VERSION 21 (so the XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MULTIVIEW_DXR
        # enumerator common/dxr_view_config.h prefers, runtime #1486) and
        # XR_DXR_wayland_surface_binding.h SPEC_VERSION 2 (the surface-geometry
        # struct + transparentBackgroundEnabled that displayxr::linux_window
        # chains; the previous pin had spec 1).
        # Bumped 2026-10-11 to displayxr-extensions@main (runtime c4a9d06b5):
        # XR_DXR_cursor_depth.h SPEC_VERSION 5 (the runtime-drawn cursor's
        # XrCursorDepthDrawInfoDXR / XrCursorDepthDrawStateDXR), which
        # common/cursor_depth.h needs.
        # Bumped 2026-10-12 to displayxr-extensions@main (runtime 1d7fd8b2a):
        # XR_DXR_cursor_depth.h SPEC_VERSION 7 (XR_CURSOR_DEPTH_SOURCE_MEASURED_DISPARITY_DXR,
        # ADR-046 Amendment 3), which CursorDepth::useMeasuredDisparity() sends.
        # Bumped 2026-11-24 to displayxr-extensions@main d34dbbac (runtime
        # 652db75e3): XR_DXR_display_info.h SPEC_VERSION 28 — the v27
        # XrEventDataRenderingModeTableChangedDXR (ADR-066 C1) and the v28
        # XrDisplayRenderingWorstCaseDXR (ADR-047 Amendment 10) that
        # common/mode_table.h and xr_session_common use. mode_table.h keeps
        # local fallbacks for consumers that vendor an older header.
        GIT_TAG d34dbbacfd0eaeac9f361e0961b16cec532096c5
    )
    FetchContent_GetProperties(displayxr_extensions_headers)
    if(NOT displayxr_extensions_headers_POPULATED)
        FetchContent_Populate(displayxr_extensions_headers)
    endif()
    add_library(displayxr_ext_headers INTERFACE)
    target_include_directories(displayxr_ext_headers INTERFACE
        "${displayxr_extensions_headers_SOURCE_DIR}/include")
endif()

# ---------------------------------------------------------------------------
# displayxr::common — C++17 app scaffolding (epic #396 W4, re-scoped #393)
#
# The shared application plumbing that was copy-vendored (and drifting) across
# the runtime's test_apps/common and both standalone demos: logging, Win32
# input + window management, OpenXR session/swapchain/frame lifecycle, D2D /
# DirectWrite text + HUD, the D3D11 reference renderer, window-space-layer UI
# helpers, the thin app-side atlas-capture helper (filename numbering + flash
# overlay; the GPU readback itself is the runtime's xrCaptureAtlasDXR), and
# the vendored stb image headers (this lib owns exactly one read- and one
# write-implementation TU per platform — consumers must not define
# STB_IMAGE_IMPLEMENTATION / STB_IMAGE_WRITE_IMPLEMENTATION themselves).
#
# Single target, platform-gated sources: Windows apps get the full stack;
# Apple consumers get the cross-platform subset + the macOS HUD / capture
# helpers. Linked by C++ APPS only — engines (Unity/Unreal) link just
# displayxr::math.
#
# Divergence policy (epic #396): parameterize/inject at the call site
# (e.g. InputState::hudToggleRequiresShift, EndFrame's projectionLayerFlags),
# never #ifdef APP in here.
#
# NOTE: dxr_math.h stays app-local (see the math note above).
# ---------------------------------------------------------------------------
set(DISPLAYXR_COMMON_SOURCES
    common/atlas_capture.h
    common/view_params.h
    common/input_state.h  # platform-neutral InputState (input_handler.h includes it)
    common/mode_keys.h    # header-only 2D/3D keys: Ctrl+Shift+3/2/1 (bare V / 0 / 1 retired)
    common/gamepad_actions.cpp       # OpenXR actions on /user/gamepad -> InputState (every platform)
    common/gamepad_actions_apply.cpp # its pure sample -> InputState mapping
    common/gamepad_actions.h
    common/mip_chain.h
    common/color_policy.cpp # ADR-021/#1589 color-swapchain format rule (device-free)
    common/color_policy.h
    common/clear_policy.h   # header-only: per-API, per-TARGET display-referred clear rule (#1647)
    common/vk_clear.h       # header-only: VkClearColorValue/VkClearValue wrappers (#1647)
    common/gl_clear.h       # header-only: GL_FRAMEBUFFER_SRGB-aware clear rule, no GL header (#1647)
    common/xr_window_space_hud.cpp
    common/xr_window_space_hud.h
    common/rig_mode.cpp   # platform-neutral display<->camera rig toggle + reset
    common/rig_mode.h
    common/rig_transition.cpp # platform-neutral convert-then-lerp rig transition
    common/rig_transition.h
    common/mode_switch.h  # header-only smooth 2D<->3D mode-switch sequencer (every platform; also via displayxr::rules)
    common/mode_table.h   # header-only dxr::ModeTable: rendering modes by meaning (flat/stereo), two-mode contract (runtime #2766)
    common/toast.cpp      # platform-neutral transient confirmation-message state
    common/toast.h
    common/recenter_control.h # header-only per-axis dynamic-recenter pin state
    common/auto_fit.h     # header-only load-time asset auto-fit (bbox+viewport -> vHeight)
    common/auto_fit_canvas.h # header-only runtime-canvas viewport source + aspect gate
    common/headset_view.h # header-only: a display-rig app's views on a VR headset's own runtime
    common/robust_frame.h # header-only area-weighted robust framing (pivot, ZDP, trimmed extent)
    common/frame_stage_timer.h # header-only env-gated per-stage frame timing (#837)
    common/vk_overlay_kit.h   # header-only VK cached-layer-upload + pipelined-readback kit (#837)
    common/vk_frame_ring.h    # header-only VK frame ring: N in flight, one submit/frame (Adreno DVFS)
    common/vk_clickthrough_region.h # header-only coverage->SetWindowRgn punch-through (#833, Win32)
    common/win_window_drag.h  # header-only RMB window-drag for borderless overlays (Win32)
    common/launch_args.h      # header-only viewer launch contract: CLI flags + displayxr-view: URL
    common/url_fetch.cpp      # asset download to a per-user cache (WinHTTP on Windows, dlopen'd libcurl on Linux; pure helpers everywhere)
    common/url_fetch.h
    common/view_protocol.h    # header-only displayxr-view: registration / sibling forward / single instance (Win32)
    common/zone_default.cpp # zones-by-default: one full-window XrDisplayZoneDXR
    common/zone_default.h
    common/clip_policy.h  # header-only: near/far/clipFar from XrRearDepthBudgetDXR (#38)
    common/content_bounds.h # header-only: ProjectAabbToCanvasBounds + ChainContentBounds (XR_DXR_depth_budget v2)
    common/content_mask.h # header-only: ContentMaskFromCoverage + ChainContentMask (XR_DXR_depth_budget v3)
    common/dxr_view_config.h # header-only: DxrSelectViewConfigType() PRIMARY_MULTIVIEW_DXR opt-in (runtime #1486)
    common/cursor_depth.h   # header-only core: dxr::CursorDepth, XR_DXR_cursor_depth v5 (ADR-046 Amendment 2)
    common/gltf_accessor.h  # header-only validated glTF accessor reader (template over tinygltf-shaped models)
)
if(WIN32)
    list(APPEND DISPLAYXR_COMMON_SOURCES
        common/logging.cpp
        common/logging.h
        common/input_handler.cpp
        common/input_handler.h
        common/window_manager.cpp
        common/window_manager.h
        common/xr_session_common.cpp
        common/xr_session_common.h
        common/atlas_capture.cpp
        common/optimus_dgpu_hint.c
        common/d3d11_renderer.cpp
        common/d3d11_renderer.h
        common/d3d12_clear.h  # header-only: D3D12 clear wrapper — the RTV format must be passed (#1647)
        common/text_overlay.cpp
        common/text_overlay.h
        common/hud_renderer.cpp
        common/hud_renderer.h
        common/cursor_depth_win32.cpp # dxr::cursorPlatformWin32 (pointer + WM_SETCURSOR hide)
    )
elseif(APPLE)
    list(APPEND DISPLAYXR_COMMON_SOURCES
        common/atlas_capture_macos.mm
        common/hud_renderer_macos.mm
        common/hud_renderer_macos.h
        common/stb_image_impl_macos.cpp
        common/cursor_depth_macos.mm # dxr::cursorPlatformCocoa (pointer + NSCursor hide)
    )
endif()

# ── Header-only, platform-neutral rules ──────────────────────────────────────
# displayxr_common_lib is STATIC and carries Win32/AppKit sources, so it cannot
# be consumed from an Android build at all. That is exactly why the shared
# load-time fit rule (common/auto_fit.h) ended up hand-inlined in three Android
# legs -- and why two of those copies drifted into reconstructing the viewport
# from the tile grid, which reports the ATLAS rather than the panel.
#
# This INTERFACE target exposes the header-only rules to ANY platform without
# dragging in a single compiled source. Consume it with:
#
#     FetchContent_MakeAvailable(displayxr_common)
#     target_link_libraries(<app> PRIVATE displayxr::rules)
#
# Keep it header-only: anything added here must compile on Windows, macOS,
# Linux AND Android with no platform sources and no external dependencies.
#
# common/mode_switch.h (dxr::ModeSwitch) is the same story for 2D<->3D
# transitions: every leg must ease a rendering-mode switch the same way, and
# before it went header-only the macOS / Linux legs hand-copied the per-frame
# glue that only Windows' XrSessionUpdateModeSwitch had. It needs nothing at all
# (no OpenXR, no platform headers).
#
# common/dxr_view_config.h is the same story for the view CONFIGURATION: the
# PRIMARY_MULTIVIEW_DXR opt-in (runtime #1486) has to be applied by every leg,
# and the non-Windows legs cannot reach XrSessionManager. It needs OpenXR on
# the include path (<openxr/openxr.h>, and ideally the consumer's
# XR_DXR_display_info.h) — which every leg that calls OpenXR already has — so
# this target still adds no dependency of its own.
#
# common/mode_table.h (dxr::ModeTable) is the same story for the mode LIST:
# every leg enumerated xrEnumerateDisplayRenderingModesDXR with its own copy of
# the same loop. The table answers "which mode is 2D / which is 3D" for the
# two-mode contract (runtime #2766) and still works against an older runtime
# reporting more modes. Like dxr_view_config.h it needs <openxr/openxr.h> and
# <openxr/XR_DXR_display_info.h> on the include path and adds nothing here.
#
# common/vk_frame_ring.h (and vk_overlay_kit.h) are reachable through this
# target too — the Android Vulkan legs are exactly the consumers that need the
# frame ring most (Adreno DVFS, modelviewer #170). They need <vulkan/vulkan.h>
# on the include path and the consumer's existing Vulkan link; nothing is added
# here.
#
# common/cursor_depth.h (dxr::CursorDepth) likewise: its core is header-only
# and needs only <openxr/XR_DXR_cursor_depth.h> (SPEC_VERSION >= 5), so an
# Android leg gets the footprint rays + struct chaining through this target
# and drives it with setPointerUV(). Its Win32 / Cocoa window adapters are
# compiled into displayxr::common; the X11 one is header-only
# (cursor_depth_x11.h) because this library does not link libX11.
add_library(displayxr_rules INTERFACE)
add_library(displayxr::rules ALIAS displayxr_rules)
target_include_directories(displayxr_rules INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common>
    $<INSTALL_INTERFACE:common>
)

add_library(displayxr_common_lib STATIC ${DISPLAYXR_COMMON_SOURCES})
add_library(displayxr::common ALIAS displayxr_common_lib)

target_include_directories(displayxr_common_lib PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/common>
    $<INSTALL_INTERFACE:common>
)
# displayxr_ext_headers BEFORE ${DISPLAYXR_MATH_OPENXR}: when the consumer's
# extensions dir also carries the Khronos set, it must win the include order.
target_link_libraries(displayxr_common_lib PUBLIC
    displayxr::math
    displayxr::rules
    displayxr::auto_render_scale
    displayxr_ext_headers
    ${DISPLAYXR_MATH_OPENXR}
)
set_target_properties(displayxr_common_lib PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)

if(WIN32)
    target_link_libraries(displayxr_common_lib PUBLIC
        d3d11 dxgi d3dcompiler d2d1 dwrite
        winhttp bcrypt shell32) # url_fetch.cpp (WinHTTP + CNG SHA-1), launch_args.h (CommandLineToArgvW)
    # Hybrid-GPU dGPU hint: optimus_dgpu_hint.c defines NvOptimusEnablement /
    # AmdPowerXpressRequestHighPerformance, but a static-library member with no
    # referenced symbols would be discarded — force-include it into every
    # consumer executable via an INTERFACE link option.
    if(MSVC)
        target_link_options(displayxr_common_lib INTERFACE
            "/INCLUDE:NvOptimusEnablement")
    else()
        target_link_options(displayxr_common_lib INTERFACE
            "-Wl,--undefined=NvOptimusEnablement")
    endif()
elseif(APPLE)
    target_link_libraries(displayxr_common_lib PUBLIC
        "-framework AppKit"
        "-framework CoreGraphics"
        "-framework CoreText"
        "-framework Foundation"
        "-framework QuartzCore"
    )
endif()

# ---------------------------------------------------------------------------
# displayxr::linux_window — THE desktop-Linux app window (X11 or native
# Wayland in one binary, chosen by capability at startup). Desktop Linux only
# (CMAKE_SYSTEM_NAME is "Android" on Android). Needs the OpenXR + DisplayXR
# extension headers resolved above, hence inside this gate. See
# common/linux/dxr_linux_window.{h,cmake}.
# ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # url_fetch.cpp dlopens libcurl (no link-time dependency; see url_fetch.h).
    target_link_libraries(displayxr_common_lib PUBLIC ${CMAKE_DL_LIBS})
    include(common/linux/dxr_linux_window.cmake)
endif()

# Workspace-app manifest helper (displayxr_install_manifest()). Function
# definitions are global once this include runs, so any consumer that
# FetchContent_MakeAvailable's this project can call it directly.
include(common/displayxr_manifest.cmake)

endif() # DISPLAYXR_BUILD_MATH_OPENXR

# These contract tests need only their own library (no OpenXR), so they are not
# gated on DISPLAYXR_BUILD_MATH_OPENXR.
if(DISPLAYXR_COMMON_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/auto_render_scale)
    add_subdirectory(tests/browser)
    add_subdirectory(tests/ui)
endif()

# The selftest harness exercises the OpenXR-typed wrapper (and through it the
# core), so it needs the full math target.
if(DISPLAYXR_COMMON_BUILD_TESTS AND DISPLAYXR_BUILD_MATH_OPENXR)
    enable_testing()
    add_subdirectory(tests)
endif()
