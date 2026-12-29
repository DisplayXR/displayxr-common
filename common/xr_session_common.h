// Copyright 2025, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Common OpenXR session management - shared struct and functions
 *
 * This header defines the XrSessionManager struct (superset of all fields)
 * and declares all shared OpenXR session functions used by all test apps.
 * Each app provides its own InitializeOpenXR() and CreateSession().
 *
 * This header is graphics-API-agnostic: it does NOT include any D3D11/D3D12/GL/VK
 * headers. Each app enumerates API-specific swapchain images in its own code
 * after calling CreateSwapchains().
 */

#pragma once

#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <unknwn.h>  // IUnknown - needed by openxr_platform.h MSFT extensions

// Only define platform — no graphics API here (apps define their own)
#define XR_USE_PLATFORM_WIN32
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/XR_DXR_win32_window_binding.h>
#include <openxr/XR_DXR_display_info.h>
#include <openxr/XR_DXR_workspace_file_dialog.h>
#include <openxr/XR_DXR_atlas_capture.h>
#include <openxr/XR_DXR_mcp_tools.h>
#include <DirectXMath.h>
#include <cstring>
#include <vector>
#include <string>
#include <functional>

#include "view_params.h"
#include "mode_switch.h"  // dxr::ModeSwitch — smooth 2D<->3D disparity sequencer
#include "mode_table.h"   // dxr::ModeTable — rendering modes by meaning (two-mode contract)

struct InputState; // fwd-decl: XrSessionUpdateModeSwitch consumes the input flags

// [Commented out — will be reused for 3D-positioned HUD later]
// struct ConvergencePlane {
//     XrPosef pose;    // center position + orientation in LOCAL space
//     float width;     // meters
//     float height;    // meters
//     bool valid;
// };

struct SwapchainInfo {
    XrSwapchain swapchain = XR_NULL_HANDLE;
    int64_t format = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t imageCount = 0;
    //! Array (layer) count. 1 = a normal tiled swapchain (the app packs views
    //! side-by-side by imageRect). >1 = a layered / single-pass-instanced
    //! swapchain sized per-view, with each view in array slice imageArrayIndex.
    uint32_t arraySize = 1;
};

struct XrSessionManager {
    // OpenXR handles
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId systemId = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace localSpace = XR_NULL_HANDLE;   //!< LOCAL space
    XrSpace viewSpace = XR_NULL_HANDLE;    //!< VIEW space: head-relative, moves with the viewer

    // Single swapchain at native display resolution.
    // Stereo: both eyes render SBS with viewport offsets.
    // Mono: full window resolution.
    SwapchainInfo swapchain;

    // Quad layer swapchain for UI overlay
    SwapchainInfo quadSwapchain;
    bool hasQuadLayer = false;

    // View configuration
    XrViewConfigurationType viewConfigType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    std::vector<XrViewConfigurationView> configViews;

    // Session state
    XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
    bool sessionRunning = false;
    bool exitRequested = false;
    //! The viewer recentered: from this display time on, LOCAL has a new origin.
    //! 0 = nothing pending. PollEvents sets it; an app that placed something in the
    //! room (headset_view.h's panel) places it again and clears it.
    XrTime localSpaceChangeTime = 0;

    // System name from xrGetSystemProperties (e.g. "Leia SR", "Sim 3D Display (SBS)")
    char systemName[XR_MAX_SYSTEM_NAME_SIZE] = {};

    // Extension support (used by ext app, ignored by non-ext app)
    bool hasWin32WindowBindingExt = false;
    bool hasDisplayInfoExt = false;
    // XR_DXR_workspace_file_dialog (#228 Tier 1 spatial file picker). When
    // the runtime + active workspace controller advertise this, an app can
    // route its file-open UI through xrRequestFilePickerDXR and let a spatial
    // picker appear in the workspace, falling back to GetOpenFileNameA
    // otherwise. PollEvents fills the filePicker* completion state below.
    bool hasFileDialogExt = false;
    // PFN resolved when XR_DXR_workspace_file_dialog is enabled. nullptr if
    // the runtime didn't expose the extension. #228 Tier 1.
    PFN_xrRequestFilePickerDXR pfnRequestFilePickerEXT = nullptr;
    bool filePickerInFlight = false;             //!< Set when xrRequestFilePickerDXR returned SUCCESS; cleared on event arrival.
    bool filePickerHasResult = false;            //!< Set by PollEvents when the completion event arrives; consumed + cleared by the main loop.
    XrAsyncRequestIdDXR filePickerRequestId = 0;
    XrFilePickerResultDXR filePickerLastResult = (XrFilePickerResultDXR)0;
    char filePickerLastPath[XR_MAX_FILE_PICKER_PATH_LENGTH_DXR] = {};

    // XR_DXR_atlas_capture (W6 of #396): the runtime owns the atlas readback,
    // so the app drops its per-API CaptureAtlasRegion* glue for one call.
    bool hasAtlasCaptureExt = false;
    PFN_xrCaptureAtlasDXR pfnCaptureAtlasEXT = nullptr;

    // XR_DXR_mcp_tools (#457): the app registers its own agent tools. Each app's
    // xr_session.cpp detects the extension, resolves these PFNs after
    // xrCreateSession, and declares its per-app appId (matching the manifest
    // `id`, INV-10.1); the shared PollEvents answers XrEventDataMCPToolCallDXR.
    // Inert when the extension / MCP capability is absent.
    bool hasMcpToolsExt = false;
    PFN_xrSetMCPAppInfoDXR pfnSetMCPAppInfoEXT = nullptr;
    PFN_xrRegisterMCPToolDXR pfnRegisterMCPToolEXT = nullptr;
    PFN_xrGetMCPToolCallArgsDXR pfnGetMCPToolCallArgsEXT = nullptr;
    PFN_xrSubmitMCPToolResultDXR pfnSubmitMCPToolResultEXT = nullptr;

    //! App-supplied MCP tool-call handler (#72 follow-up). When set, the shared
    //! PollEvents delegates every XrEventDataMCPToolCallDXR to it instead of the
    //! built-in cube handler — so an app with its own tools (media player, model
    //! viewer, splat viewer, …) no longer has to fork PollEvents just to swap the
    //! dispatch. Called on the main/render loop (no locking needed by the app for
    //! shared session state; the app owns any of its own state's locking).
    //!   toolName  — the invoked tool's name (matches what the app registered)
    //!   argsJson  — the call arguments as a JSON object string ("" if none)
    //!   success   — [out] set false to fail the call to the agent
    //!   returns   — the result payload as a JSON string (submitted verbatim)
    //! When null (the default), PollEvents uses the built-in set_spin/get_status
    //! handler so the cube reference app keeps working unchanged.
    using McpToolHandler = std::function<std::string(
        const std::string& toolName, const std::string& argsJson, bool& success)>;
    McpToolHandler mcpToolHandler;

    //! Cube spin speed in rad/s — historically hardcoded 0.5; now agent-settable
    //! via the built-in set_spin MCP tool (used only when mcpToolHandler is null).
    //! Apps pass it to their renderer's UpdateScene.
    float spinSpeed = 0.5f;

    // Display info from XR_DXR_display_info (static display properties)
    float recommendedViewScaleX = 1.0f;
    float recommendedViewScaleY = 1.0f;
    float displayWidthM = 0.0f;
    float displayHeightM = 0.0f;
    float nominalViewerX = 0.0f;
    float nominalViewerY = 0.0f;
    float nominalViewerZ = 0.5f;

    // Native display pixel dimensions (XR_DXR_display_info v5)
    uint32_t displayPixelWidth = 0;
    uint32_t displayPixelHeight = 0;

    // Display mode switching (XR_DXR_display_info v4)
    PFN_xrRequestDisplayModeDXR pfnRequestDisplayModeEXT = nullptr;

    // Eye tracking mode control (XR_DXR_display_info v6)
    uint32_t supportedEyeTrackingModes = 0;   // bitmask: MANAGED_BIT=1, MANUAL_BIT=2
    uint32_t defaultEyeTrackingMode = 0;      // 0=MANAGED, 1=MANUAL
    bool isEyeTracking = false;               // per-frame: true if eyes actively tracked
    uint32_t activeEyeTrackingMode = 0;       // per-frame: currently active mode
    PFN_xrRequestEyeTrackingModeDXR pfnRequestEyeTrackingModeEXT = nullptr;

    // Display rendering mode control (XR_DXR_display_info v7)
    PFN_xrRequestDisplayRenderingModeDXR pfnRequestDisplayRenderingModeEXT = nullptr;
    PFN_xrEnumerateDisplayRenderingModesDXR pfnEnumerateDisplayRenderingModesEXT = nullptr;

    // (Removed in ADR-031: the legacy surround / output-rect entry points
    // xrSetSharedTexture{OutputRect,Surround2D,Surround2DFence}EXT — regions are
    // now expressed via XR_DXR_display_zones; see displayxr-runtime ADR-031.)

    // Environment blend modes advertised by the runtime. Populated at session
    // create time via xrEnumerateEnvironmentBlendModes. Used to pick the
    // correct mode for xrEndFrame: ALPHA_BLEND when transparent_bg is desired
    // AND the runtime advertises it; OPAQUE otherwise.
    uint32_t envBlendModeCount = 0;
    XrEnvironmentBlendMode envBlendModes[4] = {};
    bool runtimeSupportsAlphaBlend = false;

    // Enumerated rendering mode info. `currentModeIndex` is initialized to
    // mode 1 as a fallback for runtimes that don't expose `isActive`; on
    // runtimes with XR_DXR_display_info v13+ the enumerate step replaces
    // this with the runtime-reported active mode (initial-mode-sync, #234).
    //
    // XrSessionRefreshRenderingModes() fills these arrays from
    // `renderingModeTable` (and PollEvents re-reads them on every
    // XrEventDataRenderingModeChangedDXR). Each mode lands in the slot named
    // by its modeIndex, so `renderingModeXxx[currentModeIndex]` is that mode;
    // renderingModeCount = highest modeIndex + 1 (== the mode count on every
    // runtime, whose indices are dense). The arrays hold modeIndex 0-7; the
    // table itself has no cap. Under the two-mode contract (runtime #2766)
    // only slots 0 and 1 are used.
    uint32_t currentModeIndex = 1;
    uint32_t renderingModeCount = 0;
    char renderingModeNames[8][XR_MAX_SYSTEM_NAME_SIZE] = {};
    uint32_t renderingModeViewCounts[8] = {};
    uint32_t renderingModeTileColumns[8] = {};
    uint32_t renderingModeTileRows[8] = {};
    float renderingModeScaleX[8] = {};
    float renderingModeScaleY[8] = {};
    bool renderingModeDisplay3D[8] = {};
    // v13: per-mode isRequestable flag. False for all modes when this
    // session is a non-controller workspace client (runtime drops requests).
    // Apps use this to gate mode-toggle UI ("Mode locked by workspace").
    bool renderingModeIsRequestable[8] = {};
    // The full table the arrays above are filled from (no cap, modeIndex kept
    // as reported). Empty until XrSessionRefreshRenderingModes() / the first
    // rendering-mode-changed event; while it is empty every helper here falls
    // back to the arrays alone, exactly as before the table existed.
    dxr::ModeTable renderingModeTable;

    // XR_DXR_display_info v27 (runtime ADR-066 C1): the table can change while
    // the active index does not (the user switched the screen's 3D mode, so
    // slot 1 now describes another entry: view count, tiles, view scale).
    // PollEvents handles XrEventDataRenderingModeTableChangedDXR by re-reading
    // the table into renderingModeTable + the renderingMode* arrays above and
    // re-asserting currentModeIndex from the event. An app that reads those
    // arrays every frame (view count, tile layout, per-view render size =
    // window x renderingModeScale*) follows with no extra code. An app that
    // caches anything derived from them re-derives it on one of:
    //  - renderingModeTableGeneration: bumped once per table-changed event;
    //  - renderingModeTableChanged: a latch PollEvents sets, the app clears;
    //  - onRenderingModeTableChanged: called from PollEvents after the
    //    refresh (main loop, no locking), with `recreateRequested` = the
    //    reserved RECREATE_SWAPCHAINS bit (never set by a v27 runtime; this
    //    helper does NOT recreate the swapchain, it logs one WARN).
    // The swapchain is NOT reallocated: v27 promises it is still large enough
    // (it was sized over the driver's full declared list). PollEvents checks
    // that against `swapchain` (renderingModeTable.fits) and WARNs once if the
    // new table needs more than was allocated.
    uint32_t renderingModeTableGeneration = 0;
    bool renderingModeTableChanged = false;
    std::function<void(XrSessionManager& xr, bool recreateRequested)> onRenderingModeTableChanged;
    bool renderingModeRecreateWarned = false; // the one WARN for the reserved bit
    bool renderingModeFitWarned = false;      // the one WARN for a too-small swapchain
    //! display_info v28: the runtime's worst-case statement (all zero = none
    //! stated, an older runtime). Read once in CreateSwapchain.
    uint32_t worstAtlasWidth = 0;
    uint32_t worstAtlasHeight = 0;
    uint32_t worstViewWidth = 0;
    uint32_t worstViewHeight = 0;

    // Smooth 2D<->3D disparity ramp on a mode switch. One sequencer per session;
    // driven by XrSessionUpdateModeSwitch() each frame. modeSwitchConfigured gates
    // the one-time configure() so the helper stays a single self-contained call.
    dxr::ModeSwitch modeSwitch;
    bool modeSwitchConfigured = false;

    // Window handle for session target (used by ext app, ignored by non-ext app)
    HWND windowHandle = nullptr;

    // HUD window-space layer swapchain
    SwapchainInfo hudSwapchain;
    bool hasHudSwapchain = false;

    // Per-view data (N-view: up to 8 views, matching XRT_MAX_VIEWS)
    uint32_t viewCount = 2;
    float eyePositions[8][3] = {};       // [view][x,y,z] — raw per-eye positions in display space
    DirectX::XMMATRIX viewMatrices[8];   // per-view view matrices from LocateViews
    DirectX::XMMATRIX projMatrices[8];   // per-view projection matrices from LocateViews
    bool eyeTrackingActive = false;

    // Frame timing
    XrTime predictedDisplayTime = 0;
    XrDuration predictedDisplayPeriod = 0;
};

// Create reference spaces.
//
// `worldSpaceType` is the reference space the app treats as its world - it
// becomes `xr.localSpace` (the name is historical; every caller passes it to
// xrLocateViews AND layer submission, F-4). The runtime honours it on both
// legs of xrLocateViews (runtime #1370), so the choice is about where the
// app authors its content:
//   - XR_REFERENCE_SPACE_TYPE_LOCAL (default): origin at the head's initial
//     pose - DisplayXR-aware apps, rig apps, anything authored around the
//     viewer. The correct, portable choice (INV F-4).
//   - XR_REFERENCE_SPACE_TYPE_STAGE: origin on the floor, the head standing
//     ~1.6 m above it - what a legacy VR title expects. The in-tree hosted
//     test cubes author their cube at y = 1.6 for exactly that reason and
//     pass STAGE; they mirror real legacy titles, not DXR apps.
bool CreateSpaces(XrSessionManager& xr,
                  XrReferenceSpaceType worldSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL);

// Create the app's projection swapchain.
//
// arraySize == 1 (default): a single TILED swapchain sized to the worst-case
// atlas across all rendering modes (the app packs its N views side-by-side and
// submits each with imageRect.offset; imageArrayIndex = 0). This is the layout
// native/tool apps use and the only one that can host view_count > 2 content.
//
// arraySize > 1: a LAYERED / single-pass-instanced swapchain sized to the
// worst-case PER-VIEW tile (not the atlas), with `arraySize` slices. The app
// renders view vi into array slice vi and submits it with imageArrayIndex = vi
// (imageRect covers the whole slice). This is the layout engine SPI/instanced
// stereo produces; it is capped at the engine's efficient multiview count
// (typically 2), so it only drives modes whose view_count <= arraySize.
//
// Ext apps (win32_window_binding): native display resolution from XR_DXR_display_info.
// Non-ext / unmodified apps: recommendedImageRectWidth*2 x recommendedImageRectHeight.
bool CreateSwapchain(XrSessionManager& xr, uint32_t arraySize = 1);

// Create quad layer swapchain for UI overlay
bool CreateQuadLayerSwapchain(XrSessionManager& xr, uint32_t width, uint32_t height);

// Acquire/release quad layer swapchain image
bool AcquireQuadSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex);
bool ReleaseQuadSwapchainImage(XrSessionManager& xr);

// Enumerate the session's rendering modes into xr.renderingModeTable and fill
// the renderingMode* arrays + currentModeIndex from it (the one copy of the
// loop every app used to carry). Call once after xrCreateSession; PollEvents
// calls it again on every XrEventDataRenderingModeChangedDXR. Needs
// xr.pfnEnumerateDisplayRenderingModesEXT and xr.session; a no-op returning
// false without them. Returns true when the count or any mode's view count,
// tile layout or scale changed (dxr::ModeTable::refresh). It does NOT
// recreate the swapchain.
bool XrSessionRefreshRenderingModes(XrSessionManager& xr);

// Handle a decoded XrEventDataRenderingModeTableChangedDXR (display_info v27):
// re-read the table (XrSessionRefreshRenderingModes), set currentModeIndex to
// the event's activeModeIndex, bump renderingModeTableGeneration, set the
// renderingModeTableChanged latch, check the swapchain still fits, and call
// onRenderingModeTableChanged. PollEvents calls it; an app with its own event
// loop can call it directly. Never recreates the swapchain.
void XrSessionHandleRenderingModeTableChanged(XrSessionManager& xr, const dxr::RenderingModeTableChange& change);

// Fill the renderingMode* arrays, renderingModeCount and (when the runtime
// flags one active) currentModeIndex from xr.renderingModeTable. Leaves them
// untouched while the table is empty. Inline (no OpenXR calls) so it stays
// usable — and testable — without the loader.
inline void XrSessionApplyModeTable(XrSessionManager& xr) {
    const dxr::ModeTable& t = xr.renderingModeTable;
    if (t.empty()) {
        return;
    }
    const uint32_t kSlots = 8;
    uint32_t count = 0;
    for (uint32_t i = 0; i < kSlots; i++) {
        xr.renderingModeNames[i][0] = '\0';
        xr.renderingModeViewCounts[i] = 0;
        xr.renderingModeTileColumns[i] = 0;
        xr.renderingModeTileRows[i] = 0;
        xr.renderingModeScaleX[i] = 0.0f;
        xr.renderingModeScaleY[i] = 0.0f;
        xr.renderingModeDisplay3D[i] = false;
        xr.renderingModeIsRequestable[i] = false;
    }
    for (const XrDisplayRenderingModeInfoDXR& m : t.modes()) {
        if (m.modeIndex >= kSlots) {
            continue; // beyond the public arrays; still in the table
        }
        const uint32_t s = m.modeIndex;
        std::memcpy(xr.renderingModeNames[s], m.modeName, XR_MAX_SYSTEM_NAME_SIZE);
        xr.renderingModeNames[s][XR_MAX_SYSTEM_NAME_SIZE - 1] = '\0';
        xr.renderingModeViewCounts[s] = m.viewCount;
        xr.renderingModeTileColumns[s] = m.tileColumns;
        xr.renderingModeTileRows[s] = m.tileRows;
        xr.renderingModeScaleX[s] = m.viewScaleX;
        xr.renderingModeScaleY[s] = m.viewScaleY;
        xr.renderingModeDisplay3D[s] = m.hardwareDisplay3D ? true : false;
        xr.renderingModeIsRequestable[s] = m.isRequestable ? true : false;
        if (s + 1 > count) {
            count = s + 1;
        }
    }
    xr.renderingModeCount = count;
    if (const XrDisplayRenderingModeInfoDXR* a = t.active()) {
        xr.currentModeIndex = a->modeIndex; // v13 initial-mode-sync
    }
}

// Consume the V/0-8 mode-switch requests and drive the smooth 2D<->3D disparity
// ramp for ONE frame. Replaces the hand-rolled "if (cycleRenderingModeRequested)
// pfnRequestDisplayRenderingModeEXT(...)" consume block: funnels both the cycle
// (V) and absolute (0-8) requests through xr.modeSwitch, writes the ramped value
// into state.viewParams.ipdFactor and the ramped viewpoint into
// state.viewParams.parallaxFactor (the rig render values), and issues the runtime
// request on the single frame the sequencer says to fire. The steady values come
// from state.viewParams.steadyIpdFactor / steadyParallaxFactor (the user-tuned
// targets, never overwritten here). dt is wall-clock seconds. Safe to call every
// frame; idle is a no-op beyond writing the steady values (parallax 0 in 2D).
//
// Once xr.renderingModeTable is filled the requests resolve by MEANING
// (dxr::ModeTable::cycleTarget / digitTarget): with two modes V toggles
// 2D<->3D, 0 asks for the 2D mode and 1 for the 3D mode; with more modes (an
// older runtime) V cycles and every digit addresses its mode index, as before.
// It also copies xr.renderingModeCount into state.renderingModeCount so the
// digit gating follows a re-read table.
void XrSessionUpdateModeSwitch(XrSessionManager& xr, InputState& state, float dt);

// Poll for OpenXR events and update session state
bool PollEvents(XrSessionManager& xr);

// Begin a frame - returns true if should render
bool BeginFrame(XrSessionManager& xr, XrFrameState& frameState);

// Get view poses for rendering.
// The player transform (position + yaw/pitch) is applied to all XR poses before building
// view matrices. This is the production-engine pattern for first-person locomotion:
// the reference space stays fixed at the tracking origin, and a player transform is
// applied to every pose from OpenXR (views, eye tracking, and future controller/hand poses).
// This matches how Unity/Unreal handle XR locomotion internally.
bool LocateViews(
    XrSessionManager& xr,
    XrTime displayTime,
    float playerPosX = 0.0f,
    float playerPosY = 0.0f,
    float playerPosZ = 0.0f,
    float playerYaw = 0.0f,
    float playerPitch = 0.0f,
    const ViewParams& viewParams = ViewParams{}
);

// Acquire swapchain image for rendering
bool AcquireSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex);

// Release swapchain image after rendering
bool ReleaseSwapchainImage(XrSessionManager& xr);

// Load column-major float[16] (OpenGL/Vulkan convention) into XMMATRIX.
// XMMATRIX stores rows; column-major m[0..3] = column 0 → becomes row 0.
static inline DirectX::XMMATRIX ColumnMajorToXMMatrix(const float m[16]) {
    DirectX::XMMATRIX out;
    out.r[0] = DirectX::XMVectorSet(m[0],  m[1],  m[2],  m[3]);
    out.r[1] = DirectX::XMVectorSet(m[4],  m[5],  m[6],  m[7]);
    out.r[2] = DirectX::XMVectorSet(m[8],  m[9],  m[10], m[11]);
    out.r[3] = DirectX::XMVectorSet(m[12], m[13], m[14], m[15]);
    return out;
}

// App-side Kooima asymmetric frustum projection (delegates to display3d_view library).
// Wraps display3d_compute_projection() into an XMMATRIX for DirectX apps.
DirectX::XMMATRIX ComputeKooimaProjection(
    const XrVector3f& eyePos,
    float screenWidthM, float screenHeightM,
    float nearZ, float farZ);

// Compute FOV angles (delegates to display3d_compute_fov()).
XrFovf ComputeKooimaFov(
    const XrVector3f& eyePos,
    float screenWidthM, float screenHeightM);

// End frame and submit layers (projection layer only)
// viewCount defaults to 2 (stereo); pass 1 for mono submission in 2D mode.
// projectionLayerFlags is OR-ed onto XrCompositionLayerProjection::layerFlags
// (e.g. XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT for transparent
// backgrounds).
// `projectionNext` is chained on XrCompositionLayerProjection::next — pass
// dxr::FullWindowZoneSubmitChain() (zone_default.h) to make this a zones frame.
// `frameEndNext` is a DIFFERENT chain: it is written straight to
// XrFrameEndInfo::next (the frame-level pNext, not the projection layer's).
// Its first user is `XrContentBoundsDXR` (XR_DXR_depth_budget v2) — build one
// with dxr::ChainContentBounds() (content_bounds.h) and pass its address here
// so the runtime can narrow its rear-depth-budget analysis to where the app's
// content actually projects, instead of the whole canvas. Appended as the
// LAST parameter (after `projectionNext`, despite the conceptual pairing)
// specifically so every pre-existing call site keeps compiling unchanged;
// this function assembles XrFrameEndInfo internally and previously left
// `next` untouched, so there is no other chain to preserve here.
bool EndFrame(XrSessionManager& xr, XrTime displayTime, const XrCompositionLayerProjectionView* views,
              uint32_t viewCount = 2, XrCompositionLayerFlags projectionLayerFlags = 0,
              const void* projectionNext = nullptr,
              const void* frameEndNext = nullptr);

// Create a HUD swapchain for window-space layer submission
bool CreateHudSwapchain(XrSessionManager& xr, uint32_t width, uint32_t height);

// Acquire/release HUD swapchain image
bool AcquireHudSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex);
bool ReleaseHudSwapchainImage(XrSessionManager& xr);

// Generic window-space swapchain helpers (the Hud* ones above are thin wrappers
// over these). Used for additional independent UI layers (e.g. a standalone
// button bar). Acquire/Release operate on the passed SwapchainInfo directly.
//
// Format (ADR-044 §7, v2.27.0+): the R8G8B8A8 `_SRGB` sibling by default —
// DXGI 29 / VK 43 / GL_SRGB8_ALPHA8 — falling back to R8G8B8A8_UNORM only when
// the sibling is not advertised; DXR_SWAPCHAIN_ENCODING=unorm forces UNORM.
// `out.format` says which. The image holds DISPLAY-REFERRED bytes, so fill it
// with a RAW copy (CopyResource / CopyTextureRegion / UpdateSubresource /
// vkCmdCopyBufferToImage / vkCmdCopyImage / glTexSubImage2D). A draw through an
// `_SRGB` RTV, a vkCmdBlitImage, or a clear to a non-transparent colour now
// encodes on write — see README "Window-space swapchains".
bool CreateWindowSpaceSwapchain(XrSessionManager& xr, SwapchainInfo& out,
                                uint32_t width, uint32_t height);
bool AcquireWindowSpaceImage(SwapchainInfo& sc, uint32_t& imageIndex);
bool ReleaseWindowSpaceImage(SwapchainInfo& sc);

// End frame with the projection layer, the window-space HUD layer, AND any
// number of extra pre-built window-space layers (each its own swapchain, placed
// independently via x/y/width/height/disparity). EndFrameWithWindowSpaceHud is
// the extraCount==0 case. `uiLayers` may alias the caller's stack array of
// XrCompositionLayerWindowSpaceDXR.
bool EndFrameWithWindowSpaceLayers(
    XrSessionManager& xr,
    XrTime displayTime,
    const XrCompositionLayerProjectionView* projViews,
    float hudX, float hudY, float hudWidth, float hudHeight,
    float hudDisparity,
    uint32_t viewCount,
    const void* uiLayers, uint32_t uiLayerCount,
    int32_t srcX = 0, int32_t srcY = 0,
    int32_t srcW = -1, int32_t srcH = -1,
    // When false, the primary HUD layer is NOT submitted (the caller must also
    // skip acquiring/releasing the HUD swapchain image that frame). Lets a
    // Tab-toggle make the HUD truly absent rather than transparent. Default
    // true preserves every existing caller's behavior.
    bool submitHud = true,
    XrCompositionLayerFlags projectionLayerFlags = 0,
    // Chained on XrCompositionLayerProjection::next — pass
    // dxr::FullWindowZoneSubmitChain() (zone_default.h) for a zones frame.
    const void* projectionNext = nullptr,
    // Caller-built layers of ANY composition type (pointers, so heterogeneous
    // types can mix — e.g. an XrCompositionLayerLocal2DDXR toast on a zones
    // frame). Appended after the window-space layers = composited on top.
    const XrCompositionLayerBaseHeader* const* extraLayers = nullptr,
    uint32_t extraLayerCount = 0,
    // Written straight to XrFrameEndInfo::next — a DIFFERENT chain from
    // `projectionNext` above (that one is XrCompositionLayerProjection::next).
    // Its first user is `XrContentBoundsDXR` (XR_DXR_depth_budget v2): build
    // one with dxr::ChainContentBounds() (content_bounds.h) and pass its
    // address here. Appended as the true LAST parameter — after `extraLayerCount`,
    // not next to `projectionNext` — purely so every pre-existing call site
    // (which already uses positional args out to extraLayerCount) keeps
    // compiling unchanged. This function assembles XrFrameEndInfo internally
    // and previously left `next` untouched, so there is no other chain to
    // preserve here.
    const void* frameEndNext = nullptr);

// End frame with both projection layer and window-space HUD layer.
// viewCount defaults to 2 (stereo); pass 1 for mono submission in 2D mode.
// `srcW`/`srcH` < 0 means "use the full HUD swapchain image"; pass a smaller
// rect to display only a sub-region of the texture (e.g. just a top button
// bar) — useful for shrinking the opaque footprint when the body text is
// hidden, since the vk_native compositor blits this layer without alpha
// blending.
bool EndFrameWithWindowSpaceHud(
    XrSessionManager& xr,
    XrTime displayTime,
    const XrCompositionLayerProjectionView* projViews,
    float hudX, float hudY, float hudWidth, float hudHeight,
    float hudDisparity,
    uint32_t viewCount = 2,
    int32_t srcX = 0, int32_t srcY = 0,
    int32_t srcW = -1, int32_t srcH = -1,
    XrCompositionLayerFlags projectionLayerFlags = 0
);

// [Commented out — will be reused for 3D-positioned HUD later]
// ConvergencePlane LocateConvergencePlane(const XrView views[2]);
// XrPosef ComputeHUDPose(
//     const ConvergencePlane& plane,
//     float coverageFraction,
//     const XrView views[2],
//     float& outWidth, float& outHeight);
// bool EndFrameWithQuadLayer(
//     XrSessionManager& xr,
//     XrTime displayTime,
//     const XrCompositionLayerProjectionView* projViews,
//     const XrPosef& quadPose,
//     float quadWidth, float quadHeight
// );

// Clean up OpenXR resources
void CleanupOpenXR(XrSessionManager& xr);

// Get session state as string for display
const char* GetSessionStateString(XrSessionState state);

// Request session exit
void RequestExit(XrSessionManager& xr);
