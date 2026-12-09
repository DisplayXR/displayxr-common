// Copyright 2026, DisplayXR contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Smoke test for displayxr::common (epic #396 W4).
 *
 * Runs on the bare CI runners (no GPU, no OpenXR runtime): exercises the pure
 * helpers (capture filename numbering, mip-chain generation), instantiates the
 * platform structs so the full header chain (incl. the DisplayXR extension
 * headers) compiles, and — by linking at all — proves the target's link
 * closure (d3d11/d2d1/dwrite on Windows, the AppKit/CoreText frameworks on
 * macOS) and the STB single-implementation-per-platform invariant.
 */

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

#include "atlas_capture.h"
#include "auto_fit.h"
#include "auto_fit_canvas.h"
#include "clip_policy.h"
#include "clear_policy.h"
#include "color_policy.h"
#include "gl_clear.h"
#include "content_bounds.h"
#include "content_mask.h"
#include "dxr_view_math.h"
#include "mip_chain.h"
#include "mode_switch.h"
#include "mode_table.h"
#include "rig_mode.h"
#include "view_params.h"
#include "xr_window_space_hud.h"

#ifdef _WIN32
#include "d3d11_renderer.h"
#include "hud_renderer.h"
#include "input_handler.h"
#include "text_overlay.h"
#include "window_manager.h"
#include "xr_session_common.h"
#endif

#ifdef __APPLE__
#include "hud_renderer_macos.h"
#include "stb_image.h"
#include "stb_image_write.h"
#endif

// The API-typed clear wrappers need their SDK headers, which a bare CI runner
// may not have. Compile-check them opportunistically — when the SDK IS present
// this proves the header chain, and when it is not the pure rule in
// clear_policy.h (which carries all the logic) is still fully tested below.
#if defined(__has_include)
#if __has_include(<vulkan/vulkan.h>)
#include "vk_clear.h"
#define DXR_SMOKE_HAS_VK_CLEAR 1
#endif
#ifdef _WIN32
#if __has_include(<d3d12.h>)
#include "d3d12_clear.h"
#define DXR_SMOKE_HAS_D3D12_CLEAR 1
#endif
#endif
#endif

static int g_failures = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

static void test_capture_numbering()
{
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "displayxr_common_smoke";
    fs::remove_all(dir);
    fs::create_directories(dir);

    // Empty dir → first capture is 1.
    CHECK(dxr_capture::NextCaptureNum(dir.string(), "smoke", 2, 1) == 1,
          "NextCaptureNum on empty dir should be 1");

    // Plant legacy-readback-style names; numbering is per (cols×rows).
    std::ofstream(dir / "smoke-3_2x1.png") << "x";
    std::ofstream(dir / "smoke-7_4x2.png") << "x";
    CHECK(dxr_capture::NextCaptureNum(dir.string(), "smoke", 2, 1) == 4,
          "NextCaptureNum should be max(N)+1 for matching cols x rows");
    CHECK(dxr_capture::NextCaptureNum(dir.string(), "smoke", 4, 2) == 8,
          "NextCaptureNum should track the 4x2 namespace separately");

    // The runtime-owned path (#425 naming): prefix numbers against
    // "<stem>-<N>_atlas_<viewCount>_<cols>x<rows>.png" and returns
    // "<dir>/<stem>-<N>" — no "_atlas", no extension.
    std::string prefix = dxr_capture::MakeCaptureAtlasPrefix("smoke", 2, 1);
    CHECK(!prefix.empty(), "MakeCaptureAtlasPrefix should not be empty");
    CHECK(prefix.find("_atlas") == std::string::npos,
          "MakeCaptureAtlasPrefix must not contain the runtime-owned _atlas token");
    CHECK(prefix.find("smoke-") != std::string::npos,
          "MakeCaptureAtlasPrefix should contain '<stem>-<N>'");

    fs::remove_all(dir);
}

static void test_mip_chain()
{
    // 4x4 solid mid-gray → 3 levels (4x4, 2x2, 1x1), box filter preserves value.
    std::vector<unsigned char> src(4 * 4 * 4, 128);
    auto mips = dxr_mip::GenerateMipChainRGBA8(src.data(), 4, 4);
    CHECK(mips.size() == 3, "4x4 source should yield 3 mip levels");
    if (mips.size() == 3) {
        CHECK(mips[2].width == 1 && mips[2].height == 1, "last mip should be 1x1");
        CHECK(mips[2].pixels[0] == 128, "box filter of a solid image preserves the value");
    }
}

// Load-time auto-fit (auto_fit.h). Pure, deterministic.
static void test_auto_fit()
{
	const float EPS = 1e-5f;
	auto near_eq = [&](float a, float b) { return a > b - EPS && a < b + EPS; };

	// Tall asset in a landscape viewport: height binds. vh = H / fill.
	CHECK(near_eq(dxr::AutoFitVHeight(0.5f, 1.8f, 1920.0f, 1080.0f), 1.8f / 0.8f),
	      "tall asset in landscape viewport must be height-bound");

	// Wide asset in a portrait viewport: width binds. vh = W / (fill * aspect).
	// aspect = 600/800 = 0.75 -> vh = 1.2 / (0.8 * 0.75) = 2.0.
	CHECK(near_eq(dxr::AutoFitVHeight(1.2f, 0.6f, 600.0f, 800.0f), 2.0f),
	      "wide asset in portrait viewport must be width-bound");

	// Exactly viewport-shaped asset: both axes land on fill together.
	CHECK(near_eq(dxr::AutoFitVHeight(1.6f, 0.9f, 1600.0f, 900.0f), 0.9f / 0.8f),
	      "viewport-shaped asset: width and height constraints coincide");

	// The result must always satisfy BOTH caps: rendered fractions <= fill.
	{
		const float vh = dxr::AutoFitVHeight(0.944f, 1.7f, 600.0f, 789.0f);
		const float aspect = 600.0f / 789.0f;
		CHECK(1.7f / vh <= 0.8f + EPS, "height fraction must not exceed fill");
		CHECK(0.944f / (vh * aspect) <= 0.8f + EPS, "width fraction must not exceed fill");
	}

	// Unknown viewport (0 x 0) degrades to the height-only fit.
	CHECK(near_eq(dxr::AutoFitVHeight(9.0f, 1.0f, 0.0f, 0.0f), 1.0f / 0.8f),
	      "unknown viewport must fall back to height-only fit");

	// Non-positive height or fill -> 0 (caller's fallback guard takes over).
	CHECK(dxr::AutoFitVHeight(1.0f, 0.0f, 100.0f, 100.0f) == 0.0f,
	      "zero extent height must return 0");
	CHECK(dxr::AutoFitVHeight(1.0f, 1.0f, 100.0f, 100.0f, 0.0f) == 0.0f,
	      "zero fill must return 0");

	// Custom fill fraction respected.
	CHECK(near_eq(dxr::AutoFitVHeight(0.5f, 1.0f, 1000.0f, 1000.0f, 0.5f), 2.0f),
	      "custom fill fraction must scale the fit");
}

// PanelPixelsFromView: panel = view_px / view_scale, pinned to numbers
// measured on real 3D-display hardware (2026-08-24). That panel is 2560x1600
// and its 3D mode is 2x1 tiles at scale 0.750x0.750, giving a 1920x1200
// per-view recommended rect -- the configuration that motivated this helper,
// because 0.750 != 1/2 so the tile grid does not cancel the view scale.
static void test_panel_px_from_view()
{
	// NOTE the fabs form. The `a > b - EPS && a < b + EPS` idiom used by
	// test_auto_fit above works only for small magnitudes: these values are
	// pixel counts, and in float32 the spacing at 2560 is ~2.4e-4, so
	// `2560.0f - 1e-4f` rounds straight back to 2560.0f and the strict `>`
	// then compares 2560 > 2560 and fails on an EXACT match.
	constexpr float EPS = 1e-3f;
	auto near_eq = [&](float a, float b) { return std::fabs(a - b) <= EPS; };
	float w = 0.0f, h = 0.0f;

	// The case that motivated this helper.
	CHECK(dxr::PanelPixelsFromView(1920u, 1200u, 0.75f, 0.75f, w, h),
	      "PanelPixelsFromView accepts the 2x1 @ 0.75 mode");
	CHECK(near_eq(w, 2560.0f) && near_eq(h, 1600.0f),
	      "1920x1200 @ 0.75 -> the real 2560x1600 panel");
	// ... and the aspect the fit rule actually consumes.
	CHECK(near_eq(w / h, 1.6f), "panel aspect is 1.600, not the atlas' 3.200");

	// The tile reconstruction this replaces would have produced 3840x1200.
	// Prove the two really do disagree, so a regression cannot pass silently.
	CHECK(!near_eq(w, 1920.0f * 2.0f),
	      "panel width is NOT per-view width x tile columns");

	// An isotropically-scaled 2D mode (1x1, scale 1.0) is the identity case.
	CHECK(dxr::PanelPixelsFromView(2560u, 1600u, 1.0f, 1.0f, w, h) &&
	          near_eq(w, 2560.0f) && near_eq(h, 1600.0f),
	      "scale 1.0 returns the view rect unchanged");

	// Anamorphic tiling (the shape the old reconstruction assumed) also works.
	CHECK(dxr::PanelPixelsFromView(1920u, 2160u, 0.5f, 1.0f, w, h) &&
	          near_eq(w, 3840.0f) && near_eq(h, 2160.0f),
	      "0.5x1.0 anamorphic mode recovers the panel too");

	// Degenerate inputs leave the caller's fallback untouched.
	w = 111.0f;
	h = 222.0f;
	CHECK(!dxr::PanelPixelsFromView(0u, 1200u, 0.75f, 0.75f, w, h) &&
	          near_eq(w, 111.0f) && near_eq(h, 222.0f),
	      "zero view width is rejected without touching the outputs");
	CHECK(!dxr::PanelPixelsFromView(1920u, 1200u, 0.0f, 0.75f, w, h) &&
	          near_eq(w, 111.0f) && near_eq(h, 222.0f),
	      "zero view scale is rejected without touching the outputs");

	// End-to-end: the same asset fits differently under the two viewports.
	// A wide asset (2.0 x 1.0) is width-bound on the real panel and would be
	// wrongly height-bound under the atlas aspect -- the user-visible bug.
	const float vhPanel = dxr::AutoFitVHeight(2.0f, 1.0f, 2560.0f, 1600.0f);
	const float vhAtlas = dxr::AutoFitVHeight(2.0f, 1.0f, 3840.0f, 1200.0f);
	CHECK(vhPanel > vhAtlas,
	      "the atlas aspect under-fits a wide asset (the regression guard)");
	CHECK(near_eq(vhPanel, 2.0f / (0.8f * 1.6f)), "panel fit is width-bound");
	CHECK(near_eq(vhAtlas, 1.0f / 0.8f), "atlas fit collapses to height-only");
}

// FitTransition: the viewport-change refit animation.
static void test_fit_transition()
{
	constexpr float EPS = 1e-3f;
	auto near_eq = [&](float a, float b) { return std::fabs(a - b) <= EPS; };

	// Real numbers from a tablet rotation: portrait base 3.67 -> landscape 1.89.
	dxr::FitTransition f;
	CHECK(!f.active(), "a fresh transition is landed, not running");

	float v = -1.0f;
	f.start(3.67f, 1.89f, 0.2f);
	CHECK(f.active(), "start() arms the transition");
	CHECK(near_eq(f.value(), 3.67f), "t=0 sits exactly on the origin");

	CHECK(f.update(0.1f, &v), "half the duration is still running");
	CHECK(near_eq(v, 2.78f), "SmoothStep is symmetric: halfway is the midpoint");

	CHECK(f.update(0.1f, &v), "the landing tick still reports work done");
	CHECK(near_eq(v, 1.89f), "lands exactly on the target");
	CHECK(!f.active() && !f.update(0.1f, &v), "landed, and stays landed");

	// Retarget mid-flight must not snap back to the original origin -- the
	// two-step-settle case a rotation actually produces.
	f.start(3.67f, 1.89f, 0.2f);
	f.update(0.1f, &v);
	const float mid = v;
	f.start(mid, 3.67f, 0.2f);
	CHECK(near_eq(f.value(), mid), "retarget resumes from where it was");
	CHECK(near_eq(f.target(), 3.67f), "retarget adopts the new target");

	// A zero duration is an immediate, valid move rather than a divide-by-zero.
	f.start(1.0f, 2.0f, 0.0f);
	CHECK(!f.active() && near_eq(f.value(), 2.0f),
	      "zero duration lands immediately");

	// The curve matches RigTransition's SmoothStep at the ends and the middle.
	CHECK(near_eq(dxr::FitTransition::curve(0.0f), 0.0f) &&
	          near_eq(dxr::FitTransition::curve(1.0f), 1.0f) &&
	          near_eq(dxr::FitTransition::curve(0.5f), 0.5f),
	      "SmoothStep endpoints and midpoint");
}

// AutoFitCanvas + the aspect gate: the desktop viewport source. Pinned to the
// gaussian-splat numbers that exposed the bug -- a 1280x720 window creation
// size standing in for a square shell tile.
static void test_auto_fit_canvas()
{
	constexpr float EPS = 1e-3f;
	auto near_eq = [&](float a, float b) { return std::fabs(a - b) <= EPS; };

	// The gate. A never-fitted aspect must always count as changed: that is
	// what lands the bootstrap fit when the first canvas finally arrives,
	// with no separate "pending" flag.
	CHECK(dxr::AutoFitAspectChanged(0.0f, 1.0f), "unfitted aspect always refits");
	CHECK(dxr::AutoFitAspectChanged(-1.0f, 1.0f), "negative fitted aspect refits");
	CHECK(!dxr::AutoFitAspectChanged(1.0f, 0.0f), "a degenerate live aspect never refits");
	CHECK(!dxr::AutoFitAspectChanged(1.778f, 1.778f), "an unchanged aspect does not refit");
	CHECK(!dxr::AutoFitAspectChanged(1.778f, 1.7785f),
	      "a resize that keeps proportions does not refit");
	CHECK(dxr::AutoFitAspectChanged(1.778f, 1.0f), "16:9 -> square refits");

	dxr::AutoFitCanvas canvas;
	CHECK(!canvas.Valid() && canvas.Aspect() == 0.0f, "a fresh canvas has not arrived");

	// Before the first locate: the fallback (the app's own client rect) is
	// used, and reported as NOT the runtime canvas.
	float w = 0.0f, h = 0.0f;
	CHECK(!canvas.Viewport(1280.0f, 720.0f, w, h) && near_eq(w, 1280.0f) && near_eq(h, 720.0f),
	      "no canvas yet -> caller's fallback");

	// An empty publish (a locate that resolved no canvas) must not register.
	CHECK(!canvas.PublishFromRaw(0.0f, 0.0f, 0, 0), "an empty raw channel is rejected");
	CHECK(!canvas.Valid(), "a rejected publish leaves the canvas unarrived");

	// Pixels-only (a runtime that filled the rect but not the meters).
	CHECK(canvas.PublishFromRaw(0.0f, 0.0f, 1080, 1080), "pixels accepted when meters are absent");
	CHECK(canvas.Viewport(1280.0f, 720.0f, w, h) && near_eq(w, 1080.0f) && near_eq(h, 1080.0f),
	      "the runtime canvas overrides the fallback");
	CHECK(near_eq(canvas.Aspect(), 1.0f), "square tile reports aspect 1");

	// Meters win over pixels: they are what the rig's m2v divides by.
	CHECK(canvas.PublishFromRaw(0.2f, 0.1f, 1080, 1080), "meters accepted");
	CHECK(near_eq(canvas.Aspect(), 2.0f), "meters win over pixels");

	// A later empty publish must not clobber a good canvas.
	CHECK(!canvas.PublishFromRaw(0.0f, 0.0f, 0, 0), "empty publish still rejected");
	CHECK(near_eq(canvas.Aspect(), 2.0f), "the good canvas survives an empty publish");

	// The regression this exists for, end to end: the butterfly scene fitted
	// against the window creation size vs the square tile it actually renders
	// in. 15% is the difference between framed and overflowing the sides.
	const float vhWindow = dxr::AutoFitVHeight(2.010f, 1.741f, 1280.0f, 720.0f, 0.88f);
	const float vhTile = dxr::AutoFitVHeight(2.010f, 1.741f, 1080.0f, 1080.0f, 0.88f);
	CHECK(near_eq(vhWindow, 1.741f / 0.88f), "the window aspect fits by height");
	CHECK(near_eq(vhTile, 2.010f / 0.88f), "the square tile fits by width");
	CHECK(vhTile > vhWindow * 1.1f, "fitting the wrong viewport oversizes by >10%");
}

static void test_view_params_defaults()
{
    ViewParams vp;
    CHECK(vp.ipdFactor > 0.0f, "ViewParams ipdFactor default should be positive");
}

static void test_window_space_hud_types()
{
    XrHudSwapchain sc;
    CHECK(sc.swapchain == XR_NULL_HANDLE, "XrHudSwapchain default should be null");
    XrCompositionLayerWindowSpaceDXR layer = {};
    layer.type = (XrStructureType)XR_TYPE_COMPOSITION_LAYER_WINDOW_SPACE_DXR;
    CHECK(layer.width == 0.0f, "window-space layer zero-init");
}

// A rendering-mode entry for the mode-table tests (the Windows-only session
// tests and the cross-platform dxr::ModeTable tests below both use it).
static XrDisplayRenderingModeInfoDXR make_mode(uint32_t idx, const char* name, uint32_t views, bool hw3d,
                                               uint32_t cols, uint32_t rows, float sx, float sy,
                                               bool active, bool requestable = true)
{
    XrDisplayRenderingModeInfoDXR m;
    std::memset(&m, 0, sizeof(m));
    m.type = XR_TYPE_DISPLAY_RENDERING_MODE_INFO_DXR;
    m.modeIndex = idx;
    std::snprintf(m.modeName, sizeof(m.modeName), "%s", name);
    m.viewCount = views;
    m.hardwareDisplay3D = hw3d ? XR_TRUE : XR_FALSE;
    m.tileColumns = cols;
    m.tileRows = rows;
    m.viewScaleX = sx;
    m.viewScaleY = sy;
    m.isActive = active ? XR_TRUE : XR_FALSE;
    m.isRequestable = requestable ? XR_TRUE : XR_FALSE;
    return m;
}

#ifdef _WIN32
static void test_input_state_defaults()
{
    InputState in;
    CHECK(in.hudToggleRequiresShift == true,
          "hudToggleRequiresShift must default true (runtime test-app behavior)");
    CHECK(in.absoluteRenderingModeRequested == -1, "no absolute mode requested at init");
    CHECK(in.transparentBgToggleRequested == false, "no transparency toggle at init");
    CHECK(in.cycleClipRequested == false && in.playPauseRequested == false,
          "clip-playback one-shots clear at init");
    CHECK(in.filePickerRequestRequested == false, "file-picker one-shot clear at init");
}

static void test_session_manager_defaults()
{
    // Instantiating XrSessionManager compiles the whole extension-header chain
    // (XR_DXR_win32_window_binding / display_info / workspace_file_dialog /
    // atlas_capture / mcp_tools). NOTE: deliberately no call into
    // xr_session_common.obj — that TU references OpenXR *loader* symbols
    // (xrEndFrame, …) which the headers-only standalone build cannot link;
    // every real consumer links the loader. Compile coverage comes from the
    // library build itself.
    XrSessionManager xr;
    CHECK(xr.session == XR_NULL_HANDLE, "session null at init");
    CHECK(xr.filePickerInFlight == false && xr.filePickerHasResult == false,
          "file-picker state machine idle at init");
    CHECK(xr.spinSpeed == 0.5f, "MCP-settable spin speed defaults to 0.5");
}

// XrSessionApplyModeTable (inline, loader-free): the public renderingMode*
// arrays are filled from the table, each mode in the slot named by its
// modeIndex, and left alone while the table is empty.
static void test_session_apply_mode_table()
{
    XrSessionManager xr;
    xr.renderingModeCount = 3; // an app that filled the arrays itself
    xr.renderingModeViewCounts[2] = 4;
    XrSessionApplyModeTable(xr);
    CHECK(xr.renderingModeCount == 3 && xr.renderingModeViewCounts[2] == 4 && xr.currentModeIndex == 1,
          "empty table leaves app-filled arrays alone");

    const XrDisplayRenderingModeInfoDXR two[2] = {
        make_mode(1, "Lenticular", 2, true, 2, 1, 0.5f, 1.0f, false, true),
        make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, true, false),
    };
    xr.renderingModeTable.assign(two, 2);
    XrSessionApplyModeTable(xr);
    CHECK(xr.renderingModeCount == 2, "two-mode table -> count 2");
    CHECK(xr.renderingModeViewCounts[0] == 1 && xr.renderingModeViewCounts[1] == 2 &&
              xr.renderingModeViewCounts[2] == 0,
          "slots follow modeIndex (not position); stale slot 2 cleared");
    CHECK(std::strcmp(xr.renderingModeNames[1], "Lenticular") == 0 && xr.renderingModeDisplay3D[1] &&
              !xr.renderingModeDisplay3D[0] && xr.renderingModeTileColumns[1] == 2 &&
              xr.renderingModeScaleX[1] == 0.5f && xr.renderingModeIsRequestable[1] &&
              !xr.renderingModeIsRequestable[0],
          "per-mode fields copied into the modeIndex slot");
    CHECK(xr.currentModeIndex == 0, "currentModeIndex follows the active mode");
}

// XrSessionManager carries the v27 table-changed signal fields (the handler
// itself is in xr_session_common.cpp, which needs the loader).
static void test_session_table_changed_defaults()
{
    XrSessionManager xr;
    CHECK(xr.renderingModeTableGeneration == 0 && !xr.renderingModeTableChanged &&
              !xr.onRenderingModeTableChanged,
          "table-changed signal idle at init");
    // The refresh path the handler runs: a remapped slot 1 lands in the arrays.
    const XrDisplayRenderingModeInfoDXR before[2] = {
        make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
        make_mode(1, "Same as 2D", 1, false, 1, 1, 1.0f, 1.0f, true),
    };
    xr.renderingModeTable.assign(before, 2);
    XrSessionApplyModeTable(xr);
    CHECK(xr.renderingModeViewCounts[1] == 1 && xr.currentModeIndex == 1, "start: slot 1 = one view");
    const XrDisplayRenderingModeInfoDXR after[2] = {
        make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
        make_mode(1, "Anaglyph", 2, true, 2, 1, 0.5f, 0.5f, true),
    };
    CHECK(xr.renderingModeTable.assign(after, 2), "remap is a layout change");
    XrSessionApplyModeTable(xr);
    CHECK(xr.renderingModeViewCounts[1] == 2 && xr.renderingModeTileColumns[1] == 2 &&
              xr.renderingModeScaleX[1] == 0.5f && xr.renderingModeScaleY[1] == 0.5f &&
              std::strcmp(xr.renderingModeNames[1], "Anaglyph") == 0 && xr.currentModeIndex == 1,
          "arrays follow the remapped slot 1, index unchanged");
}

// HUD wording (text_overlay.cpp): two modes -> 2D / 3D; more -> per-mode text.
static void test_mode_hud_text()
{
    CHECK(FormatMode(0, true, "2D", 2, false, true) == L"Mode: 2D", "two-mode 2D text");
    CHECK(FormatMode(1, true, "Lenticular", 2, true, true) == L"Mode: 3D (Lenticular)", "two-mode 3D text");
    CHECK(FormatMode(1, true, nullptr, 2, true, true) == L"Mode: 3D", "two-mode 3D text, no name");
    CHECK(FormatMode(1, true, "Lenticular", 2, true, false) == L"Mode: 3D (Lenticular) [locked by workspace]",
          "two-mode lock suffix kept");
    CHECK(FormatMode(3, true, "Lenticular", 6, true, true) == L"Mode: Lenticular (3D) [1-6]",
          "multi-mode text unchanged");
    CHECK(FormatMode(0, true, "2D", 6, false, false) == L"Mode: 2D (2D) [1-6] [locked by workspace]",
          "multi-mode lock text unchanged");
    CHECK(FormatMode(1, false, "x", 2, true, true) == L"Mode: Weaved", "no mode requests: unchanged");

    const std::wstring h2 = FormatHelpText(true, false, 2);
    CHECK(h2.find(L"V=2D/3D") != std::wstring::npos && h2.find(L"=Output") == std::wstring::npos,
          "two-mode help: V=2D/3D, no digit range");
    const std::wstring h6 = FormatHelpText(true, false, 6);
    CHECK(h6.find(L"V=Mode") != std::wstring::npos && h6.find(L"1-6=Output") != std::wstring::npos,
          "multi-mode help unchanged");
    CHECK(FormatHelpText(false, false, 2).find(L"V=Mode") != std::wstring::npos,
          "no mode requests: help unchanged");
}

// EndFrame / EndFrameWithWindowSpaceLayers `frameEndNext` (content_bounds.h's
// dxr::ChainContentBounds is the first user — see xr_session_common.h). This
// is a HEADER-ONLY compile check, deliberately not a call or a runtime
// function-pointer read: both functions are defined in xr_session_common.cpp,
// which calls xrEndFrame — an OpenXR *loader* symbol this headers-only
// standalone build does not link (see the NOTE in
// test_session_manager_defaults() above; actually taking &EndFrame would pull
// that .obj out of the static-lib archive and fail to link here). `decltype`
// is an unevaluated context — it type-checks the declaration without
// generating any reference to the symbol — so this proves at compile time
// that `frameEndNext` was added as a trailing `const void*` default argument
// to both signatures, without requiring the loader.
static void test_endframe_frame_end_next_signature()
{
    using EndFrameFn = bool (*)(XrSessionManager&, XrTime,
                                 const XrCompositionLayerProjectionView*,
                                 uint32_t, XrCompositionLayerFlags,
                                 const void*, const void*);
    static_assert(std::is_same<decltype(&EndFrame), EndFrameFn>::value,
                  "EndFrame must end with frameEndNext (const void*), chained onto "
                  "XrFrameEndInfo::next");

    using EndFrameWindowSpaceFn = bool (*)(
        XrSessionManager&, XrTime, const XrCompositionLayerProjectionView*,
        float, float, float, float, float, uint32_t,
        const void*, uint32_t,
        int32_t, int32_t, int32_t, int32_t,
        bool, XrCompositionLayerFlags, const void*,
        const XrCompositionLayerBaseHeader* const*, uint32_t,
        const void*);
    static_assert(std::is_same<decltype(&EndFrameWithWindowSpaceLayers), EndFrameWindowSpaceFn>::value,
                  "EndFrameWithWindowSpaceLayers must end with frameEndNext (const void*), "
                  "chained onto XrFrameEndInfo::next");
}

static void test_win32_link_closure()
{
    // Function-POINTER references (no calls — the runners have no GPU/session):
    // each pulls its TU out of the static lib, forcing the d3d11 / dxgi /
    // d3dcompiler / d2d1 / dwrite link closure and the user32/gdi32 Win32
    // surface to resolve at link time. volatile defeats "always non-null"
    // constant folding / warnings.
    volatile auto pD3D = &InitializeD3D11;          // d3d11_renderer → d3d11/dxgi/d3dcompiler
    volatile auto pHud = &RenderButtonStandalone;   // hud_renderer → text_overlay
    volatile auto pTxt = &InitializeTextOverlay;    // text_overlay → d2d1/dwrite
    volatile auto pIn  = &UpdateInputState;         // input_handler → user32
    volatile auto pWin = &CreateAppWindow;          // window_manager → user32/gdi32
    CHECK(pD3D && pHud && pTxt && pIn && pWin, "Win32 scaffolding TUs linked");
}
#endif

#ifdef __APPLE__
static void test_macos_hud_rasterize()
{
    // CPU CoreText rasterization — runner-safe, no GPU.
    HudRendererMacOS hud;
    if (!InitializeHudRenderer(hud, 256, 128)) {
        CHECK(false, "InitializeHudRenderer (macOS) failed");
        return;
    }
    uint32_t pitch = 0;
    const void* px = RenderHudAndMap(hud, &pitch,
        L"Session: SMOKE", L"Mode: 3D", L"60 fps", L"", L"");
    CHECK(px != nullptr && pitch >= 256 * 4, "macOS HUD rasterization produced pixels");
    UnmapHud(hud);
    CleanupHudRenderer(hud);
}

static void test_stb_symbols_link()
{
    // Pull both STB implementation TUs out of the static lib: the lib must own
    // exactly one read- and one write-implementation on Apple (duplicate-symbol
    // canary for stb_image_impl_macos.cpp + atlas_capture_macos.mm).
    int w = 0, h = 0, comp = 0;
    unsigned char bogus[4] = {0, 1, 2, 3};
    stbi_uc* img = stbi_load_from_memory(bogus, 4, &w, &h, &comp, 4);
    CHECK(img == nullptr, "bogus buffer must not decode");
    CHECK(stbi_failure_reason() != nullptr, "stb_image failure reason wired");
    volatile auto pWrite = &stbi_write_png;
    CHECK(pWrite != nullptr, "stb_image_write linked");
}
#endif

// dxr::ModeTable (mode_table.h): the rendering-mode list by meaning, for the
// two-mode contract (runtime #2766) AND older multi-mode runtimes. Pure; the
// enumerate is injected.

// A fake xrEnumerateDisplayRenderingModesDXR over a vector (two-call idiom).
struct FakeModeEnum
{
    std::vector<XrDisplayRenderingModeInfoDXR> modes;
    XrResult fail = XR_SUCCESS; // returned by every call when not XR_SUCCESS
    int calls = 0;
    int growOnce = 0;           // >0: the fill call grows the list once and reports SIZE_INSUFFICIENT
    XrResult operator()(uint32_t cap, uint32_t* count, XrDisplayRenderingModeInfoDXR* out)
    {
        calls++;
        if (fail != XR_SUCCESS) return fail;
        if (cap != 0 && growOnce > 0) {
            growOnce = 0;
            modes.push_back(make_mode(9, "late", 2, true, 2, 1, 0.5f, 1.0f, false));
            *count = (uint32_t)modes.size();
            return XR_ERROR_SIZE_INSUFFICIENT;
        }
        *count = (uint32_t)modes.size();
        if (cap == 0) return XR_SUCCESS;
        if (cap < modes.size()) return XR_ERROR_SIZE_INSUFFICIENT;
        for (size_t i = 0; i < modes.size(); i++) {
            CHECK(out[i].type == XR_TYPE_DISPLAY_RENDERING_MODE_INFO_DXR, "fill call must pre-set type");
            out[i] = modes[i];
        }
        return XR_SUCCESS;
    }
};

static void test_mode_table()
{
    // --- Two-mode table (the new contract): 0 = 2D, 1 = 3D. ---
    {
        FakeModeEnum fe;
        fe.modes = {make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
                    make_mode(1, "Lenticular", 2, true, 2, 1, 0.5f, 1.0f, true)};
        dxr::ModeTable t;
        CHECK(t.empty() && t.flat() == nullptr && t.stereo() == nullptr && t.active() == nullptr,
              "fresh table is empty with no lookups");
        CHECK(t.refresh(std::ref(fe)) && t.lastRefreshOk(), "first refresh reports a change");
        CHECK(fe.calls == 2, "two-call idiom: exactly two calls");
        CHECK(t.size() == 2 && t.isTwoMode(), "two-mode table");
        CHECK(t.flat() && t.flat()->modeIndex == 0, "two-mode flat() = mode 0");
        CHECK(t.stereo() && t.stereo()->modeIndex == 1, "two-mode stereo() = mode 1");
        CHECK(t.active() && t.active()->modeIndex == 1, "active() follows isActive");
        CHECK(std::strcmp(t.find(1)->modeName, "Lenticular") == 0 && t.find(1)->next == nullptr,
              "find() by modeIndex, copy has next cleared");
        CHECK(t.find(2) == nullptr, "find() of a missing index is null");
        CHECK(t.cycleTarget(1) == 0 && t.cycleTarget(0) == 1, "V toggles 3D<->2D");
        CHECK(t.digitTarget(0) == 0 && t.digitTarget(1) == 1, "0 = flat, 1 = stereo");
        for (int d = 2; d <= 8; d++) CHECK(t.digitTarget(d) == -1, "digits 2-8 are inert with two modes");
        CHECK(!t.refresh(std::ref(fe)), "unchanged re-read reports no change");

        // Only the active flag moved (an ordinary switch): not a layout change.
        fe.modes[0].isActive = XR_TRUE;
        fe.modes[1].isActive = XR_FALSE;
        CHECK(!t.refresh(std::ref(fe)), "active flag change alone is not a layout change");
        CHECK(t.active()->modeIndex == 0, "active() refreshed");
        CHECK(t.stereo()->modeIndex == 1, "stereo() from 2D = the 3D mode");

        // Locked by a workspace: nothing requestable -> fallbacks still resolve.
        for (auto& m : fe.modes) m.isRequestable = XR_FALSE;
        t.refresh(std::ref(fe));
        CHECK(t.flatModeIndex() == 0 && t.stereoModeIndex() == 1, "non-requestable table still resolves");
    }

    // --- Six-mode table (an older runtime). ---
    {
        const XrDisplayRenderingModeInfoDXR six[6] = {
            make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
            make_mode(1, "SBS", 2, false, 2, 1, 0.5f, 1.0f, false),
            make_mode(2, "Anaglyph", 2, false, 2, 1, 0.5f, 1.0f, false),
            make_mode(3, "Lenticular", 2, true, 2, 1, 0.5f, 1.0f, false),
            make_mode(4, "Quad", 4, true, 2, 2, 0.5f, 0.5f, true),
            make_mode(5, "Blend", 2, false, 2, 1, 0.5f, 1.0f, false),
        };
        dxr::ModeTable t;
        CHECK(t.assign(six, 6), "assign reports a change from empty");
        CHECK(t.size() == 6 && !t.isTwoMode(), "six-mode table is not two-mode");
        CHECK(t.flatModeIndex() == 0, "six-mode flat() = mode 0");
        CHECK(t.stereoModeIndex() == 4, "stereo() = the ACTIVE 3D mode (Quad)");
        CHECK(t.cycleTarget(4) == 5 && t.cycleTarget(5) == 0, "V cycles in runtime order, wrapping");
        for (int d = 1; d <= 5; d++) CHECK(t.digitTarget(d) == d, "digits 1-5 address their mode");
        CHECK(t.digitTarget(6) == -1 && t.digitTarget(8) == -1, "digits past the table are inert");

        // Active mode is 2D: stereo() prefers the first requestable hw-3D mode,
        // not the first 2-view one.
        XrDisplayRenderingModeInfoDXR six2[6];
        std::memcpy(six2, six, sizeof(six));
        six2[4].isActive = XR_FALSE;
        six2[0].isActive = XR_TRUE;
        CHECK(!t.assign(six2, 6), "flag-only change: no layout change");
        CHECK(t.stereoModeIndex() == 3, "stereo() = first requestable hardware-3D mode");
        // No hardware-3D mode at all: first mode with >= 2 views.
        for (auto& m : six2) m.hardwareDisplay3D = XR_FALSE;
        t.assign(six2, 6);
        CHECK(t.stereoModeIndex() == 1, "stereo() fallback = first mode with viewCount >= 2");
    }

    // --- Late / empty table. ---
    {
        FakeModeEnum fe;
        dxr::ModeTable t;
        CHECK(!t.refresh(std::ref(fe)) && t.lastRefreshOk() && t.empty(), "empty enumerate: ok, empty, no change");
        CHECK(fe.calls == 1, "empty enumerate stops after the count call");
        CHECK(t.flatModeIndex() == 0 && t.stereoModeIndex() == -1, "empty table: flat 0, no stereo");
        CHECK(t.cycleTarget(0) == -1 && t.digitTarget(0) == -1 && t.digitTarget(1) == -1,
              "empty table: keys are inert");
        CHECK(!t.refresh(nullptr, XR_NULL_HANDLE), "null pfn: no change");

        // The modes arrive later.
        fe.modes = {make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, true),
                    make_mode(1, "3D", 2, true, 2, 1, 0.5f, 1.0f, false)};
        CHECK(t.refresh(std::ref(fe)) && t.isTwoMode(), "late table: change reported");

        // A failing enumerate keeps the previous table.
        fe.fail = XR_ERROR_SESSION_LOST;
        CHECK(!t.refresh(std::ref(fe)) && !t.lastRefreshOk() && t.size() == 2,
              "failed enumerate keeps the old table");
        fe.fail = XR_SUCCESS;

        // Count grows between the calls: retried, new entry picked up.
        fe.growOnce = 1;
        CHECK(t.refresh(std::ref(fe)) && t.size() == 3 && t.find(9) != nullptr,
              "SIZE_INSUFFICIENT is retried and the grown table read");
    }

    // --- modeIndex != position. ---
    {
        const XrDisplayRenderingModeInfoDXR odd[2] = {
            make_mode(7, "3D", 2, true, 2, 1, 0.5f, 1.0f, true),
            make_mode(3, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
        };
        dxr::ModeTable t;
        t.assign(odd, 2);
        CHECK(t.flatModeIndex() == 3 && t.stereoModeIndex() == 7, "lookups return modeIndex, not position");
        CHECK(t.find(7) == &t.modes()[0] && t.find(0) == nullptr, "find() matches modeIndex");
        CHECK(t.cycleTarget(7) == 3 && t.cycleTarget(3) == 7, "toggle by modeIndex");
        CHECK(t.digitTarget(0) == 3 && t.digitTarget(1) == 7, "0/1 resolve by meaning");

        // No flat mode and no modeIndex 0: flat() is null, the index falls back to 0.
        XrDisplayRenderingModeInfoDXR only3d = make_mode(5, "3D", 2, true, 2, 1, 0.5f, 1.0f, true);
        t.assign(&only3d, 1);
        CHECK(t.flat() == nullptr && t.flatModeIndex() == 0, "flat() fallback = modeIndex 0 (absent here)");
    }

    // --- refresh detects a changed scale at the same index. ---
    {
        FakeModeEnum fe;
        fe.modes = {make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
                    make_mode(1, "3D", 2, true, 2, 1, 0.5f, 1.0f, true)};
        dxr::ModeTable t;
        t.refresh(std::ref(fe));
        fe.modes[1].viewScaleX = 0.25f;
        CHECK(t.refresh(std::ref(fe)), "changed viewScaleX at the same index is a change");
        CHECK(t.find(1)->viewScaleX == 0.25f, "new scale stored");
        fe.modes[1].tileRows = 2;
        CHECK(t.refresh(std::ref(fe)), "changed tileRows is a change");
        fe.modes[1].viewCount = 4;
        CHECK(t.refresh(std::ref(fe)), "changed viewCount is a change");
        fe.modes[1].modeIndex = 2;
        CHECK(t.refresh(std::ref(fe)), "a modeIndex that vanished is a change");
        fe.modes.push_back(make_mode(3, "3D-b", 2, true, 2, 1, 0.5f, 1.0f, false));
        CHECK(t.refresh(std::ref(fe)) && !t.isTwoMode(), "count change is a change");
    }
}

// display_info v27 (runtime ADR-066 C1): the table changes under a running
// session (slot 1 remapped to another declared entry), the index does not.
static void test_mode_table_changed_event()
{
    // The event type / struct are available whatever header the consumer pins.
    CHECK((int64_t)XR_TYPE_EVENT_DATA_RENDERING_MODE_TABLE_CHANGED_DXR == 1004999451,
          "table-changed event type value");
    CHECK(XR_RENDERING_MODE_TABLE_CHANGE_RECREATE_SWAPCHAINS_BIT_DXR == 1, "recreate bit value");

    XrEventDataBuffer buf;
    std::memset(&buf, 0, sizeof(buf));
    auto* e = reinterpret_cast<XrEventDataRenderingModeTableChangedDXR*>(&buf);
    e->type = XR_TYPE_EVENT_DATA_RENDERING_MODE_TABLE_CHANGED_DXR;
    e->activeModeIndex = 1;
    e->flags = 0;
    dxr::RenderingModeTableChange c;
    CHECK(dxr::DecodeRenderingModeTableChanged((const XrEventDataBaseHeader*)&buf, &c), "decodes its own type");
    CHECK(c.activeModeIndex == 1 && !c.recreateSwapchains, "index carried, no recreate");
    e->flags = 0xF0ull; // unknown bits only
    CHECK(dxr::DecodeRenderingModeTableChanged((const XrEventDataBaseHeader*)&buf, &c) && !c.recreateSwapchains,
          "unknown flag bits are ignored");
    e->flags = 0xF1ull;
    CHECK(dxr::DecodeRenderingModeTableChanged((const XrEventDataBaseHeader*)&buf, &c) && c.recreateSwapchains,
          "recreate bit decoded among unknown bits");
    buf.type = XR_TYPE_EVENT_DATA_RENDERING_MODE_CHANGED_DXR;
    dxr::RenderingModeTableChange untouched;
    untouched.activeModeIndex = 7;
    CHECK(!dxr::DecodeRenderingModeTableChanged((const XrEventDataBaseHeader*)&buf, &untouched) &&
              untouched.activeModeIndex == 7,
          "another event type is not decoded and leaves out alone");
    CHECK(!dxr::DecodeRenderingModeTableChanged(nullptr, &c), "null event");

    // Slot 1 = "Same as 2D" (one view, scale 1, not hardware 3D), then remapped
    // to an anaglyph-like entry, then a top-bottom one. Positional lookups.
    FakeModeEnum fe;
    fe.modes = {make_mode(0, "2D", 1, false, 1, 1, 1.0f, 1.0f, false),
                make_mode(1, "Same as 2D", 1, false, 1, 1, 1.0f, 1.0f, true)};
    dxr::ModeTable t;
    t.refresh(std::ref(fe));
    CHECK(t.isPositional(), "two slots 0/1 -> positional");
    CHECK(t.flatModeIndex() == 0 && t.stereoModeIndex() == 1, "passthrough slot 1 is the 3D mode by position");
    CHECK(t.cycleTarget(0) == 1 && t.cycleTarget(1) == 0, "V toggles by index with a passthrough slot 1");
    CHECK(t.digitTarget(1) == 1, "1 = slot 1");

    fe.modes[1] = make_mode(1, "Anaglyph", 2, true, 2, 1, 0.5f, 0.5f, true);
    CHECK(t.refresh(std::ref(fe)), "remap to a 2-view entry is a layout change");
    CHECK(t.find(1)->viewCount == 2 && t.find(1)->tileColumns == 2 && t.find(1)->viewScaleX == 0.5f,
          "the new entry is read");
    CHECK(t.stereoModeIndex() == 1 && t.active()->modeIndex == 1, "index unchanged");

    // Worst case + fits: 1920x1080 panel.
    uint32_t w = 0, h = 0;
    CHECK(t.worstCaseAtlas(1920, 1080, false, &w, &h) && w == 1920 && h == 1080,
          "2D + anaglyph: worst atlas = the panel");
    CHECK(t.fits(1920, 1080, 1920, 1080), "panel-sized swapchain fits");
    CHECK(t.worstCaseAtlas(1920, 1080, true, &w, &h) && w == 1920 && h == 1080, "layered: largest tile");
    fe.modes[1] = make_mode(1, "Cropped SBS", 2, true, 1, 2, 0.5f, 0.5f, true);
    CHECK(t.refresh(std::ref(fe)), "remap to top-bottom is a layout change");
    CHECK(t.worstCaseAtlas(1920, 1080, false, &w, &h) && w == 1920 && h == 1080, "top-bottom fits the panel");
    // An entry wider than the panel (2 full-width tiles) does not fit.
    fe.modes[1] = make_mode(1, "Wide", 2, true, 2, 1, 1.0f, 1.0f, true);
    t.refresh(std::ref(fe));
    CHECK(t.worstCaseAtlas(1920, 1080, false, &w, &h) && w == 3840 && h == 1080, "wide entry needs 2x width");
    CHECK(!t.fits(1920, 1080, 1920, 1080), "a panel-sized swapchain does not fit the wide entry");
    CHECK(t.fits(1920, 1080, 1920, 1080, 2), "layered x2 fits it (one view per slice)");
    fe.modes[1] = make_mode(1, "Quad", 4, true, 2, 2, 0.5f, 0.5f, true);
    t.refresh(std::ref(fe));
    CHECK(t.fits(1920, 1080, 1920, 1080) && !t.fits(1920, 1080, 1920, 1080, 2),
          "4 views: tiled fits, a 2-slice array does not");
    CHECK(t.fits(0, 0, 1, 1), "unknown display size fits trivially");
    dxr::ModeTable empty;
    CHECK(!empty.worstCaseAtlas(1920, 1080, false, &w, &h) && empty.fits(1920, 1080, 1, 1),
          "empty table: no worst case, fits trivially");
}

// Smooth 2D<->3D mode-switch sequencer (mode_switch.h). Pure, deterministic.
// display_info v28: the swapchain is sized at the runtime's worst case when it
// states one, and from the session screen's modes otherwise.
static void test_size_from_worst_case()
{
    XrDisplayRenderingWorstCaseDXR wc = {XR_TYPE_DISPLAY_RENDERING_WORST_CASE_DXR};
    uint32_t w = 0, h = 0;
    dxr::SizeFromWorstCase(wc, false, 2880, 1800, &w, &h);
    CHECK(w == 2880 && h == 1800, "no statement (older runtime): the computed size stands");
    wc.maxAtlasWidthPixels = 3840;
    wc.maxAtlasHeightPixels = 2160;
    wc.maxViewWidthPixels = 3840;
    wc.maxViewHeightPixels = 2160;
    dxr::SizeFromWorstCase(wc, false, 2880, 1800, &w, &h);
    CHECK(w == 3840 && h == 2160, "a larger screen elsewhere: the worst case wins (tiled)");
    dxr::SizeFromWorstCase(wc, true, 1440, 1800, &w, &h);
    CHECK(w == 3840 && h == 2160, "layered: the per-view worst case");
    dxr::SizeFromWorstCase(wc, false, 5120, 1440, &w, &h);
    CHECK(w == 5120 && h == 2160, "per-dimension maximum of the two");
    CHECK(XR_TYPE_DISPLAY_RENDERING_WORST_CASE_DXR == (XrStructureType)1004999452, "v28 type value");
}

static void test_mode_switch()
{
    const float DT = 0.06f; // 3 frames spans the default 0.18 s ramp.

    // --- 3D -> 2D: ramp disparity to 0 FIRST, then fire on landing. ---
    {
        dxr::ModeSwitch ms;
        ms.configure(0.18f, dxr::ModeSwitchEasing::SmoothStep);
        ms.request(/*targetMode*/ 0, /*targetVC*/ 1, /*curMode*/ 1, /*curVC*/ 2,
                   /*curIpd*/ 1.0f, /*steadyIpd*/ 1.0f);
        CHECK(ms.active(), "3D->2D should be active after request");

        float ipd = 1.0f, prev = 2.0f;
        bool fired = false;
        uint32_t firedMode = 999, fireCount = 0;
        for (int i = 0; i < 4; i++) {
            bool fire = false;
            uint32_t mode = 999;
            ms.update(DT, &ipd, &fire, &mode);
            CHECK(ipd <= prev + 1e-4f, "3D->2D disparity must be monotonically non-increasing");
            prev = ipd;
            if (fire) { fired = true; firedMode = mode; fireCount++; }
        }
        CHECK(fired && firedMode == 0, "3D->2D must fire the 2D mode exactly once, on landing");
        CHECK(fireCount == 1, "3D->2D fire must be edge (one frame only)");
        CHECK(ipd < 1e-3f, "3D->2D must land at zero disparity");
        CHECK(!ms.active(), "3D->2D should be idle after landing");
    }

    // --- 2D -> 3D: fire IMMEDIATELY (flat first frame), then ramp up. ---
    {
        dxr::ModeSwitch ms;
        ms.configure(0.18f);
        ms.request(/*target*/ 1, /*tVC*/ 2, /*curMode*/ 0, /*curVC*/ 1,
                   /*curIpd*/ 0.0f, /*steady*/ 1.0f);

        float ipd = -1.0f, prev = -1.0f;
        uint32_t fireCount = 0, firedMode = 999;
        int fireFrame = -1;
        for (int i = 0; i < 4; i++) {
            bool fire = false;
            uint32_t mode = 999;
            ms.update(DT, &ipd, &fire, &mode);
            if (fire) { fireCount++; firedMode = mode; if (fireFrame < 0) fireFrame = i; }
            CHECK(ipd >= prev - 1e-4f, "2D->3D disparity must be monotonically non-decreasing");
            prev = ipd;
        }
        CHECK(fireCount == 1 && fireFrame == 0, "2D->3D must fire once, on the FIRST frame");
        CHECK(firedMode == 1, "2D->3D must fire the requested 3D mode");
        CHECK(ipd > 0.99f, "2D->3D must ramp up to the steady disparity");
        CHECK(!ms.active(), "2D->3D should be idle after landing");
    }

    // --- Interruption: reverse a NOT-YET-FIRED ->2D back to 3D. Must never
    //     fire a mode switch and must restore steady disparity. ---
    {
        dxr::ModeSwitch ms;
        ms.configure(0.18f);
        ms.request(0, 1, 1, 2, 1.0f, 1.0f); // start 3D->2D

        float ipd = 1.0f;
        bool everFired = false;
        // Advance partway (not enough to land/fire).
        for (int i = 0; i < 2; i++) {
            bool fire = false;
            ms.update(DT, &ipd, &fire, nullptr);
            if (fire) everFired = true;
        }
        CHECK(!everFired && ipd > 0.0f && ipd < 1.0f, "mid ramp-down: not fired, partially flat");

        // Runtime is still in 3D (the 2D switch never fired) → reverse to 3D.
        ms.request(/*target*/ 1, /*tVC*/ 2, /*curMode*/ 1, /*curVC*/ 2, ipd, 1.0f);
        for (int i = 0; i < 4; i++) {
            bool fire = false;
            ms.update(DT, &ipd, &fire, nullptr);
            if (fire) everFired = true;
        }
        CHECK(!everFired, "reversing an un-fired ->2D must NEVER issue a mode switch");
        CHECK(ipd > 0.99f, "reversal must restore steady disparity");
        CHECK(!ms.active(), "reversal should settle to idle");
    }

    // --- Instant (duration 0): fire + reach endpoint on the first update. ---
    {
        dxr::ModeSwitch ms;
        ms.configure(0.0f);
        ms.request(1, 2, 0, 1, 0.0f, 1.0f); // 2D->3D instant
        float ipd = -1.0f;
        bool fire = false;
        uint32_t mode = 999;
        ms.update(0.016f, &ipd, &fire, &mode);
        CHECK(fire && mode == 1 && ipd > 0.99f && !ms.active(),
              "instant 2D->3D must fire and reach steady in one frame");

        ms.request(0, 1, 1, 2, 1.0f, 1.0f); // 3D->2D instant
        ms.update(0.016f, &ipd, &fire, &mode);
        CHECK(fire && mode == 0 && ipd < 1e-3f && !ms.active(),
              "instant 3D->2D must fire and flatten in one frame");
    }

    // --- Same-dimensionality 3D->3D (real mode change): fire once, no flatten. ---
    {
        dxr::ModeSwitch ms;
        ms.configure(0.18f);
        ms.request(/*target*/ 2, /*tVC*/ 2, /*curMode*/ 1, /*curVC*/ 2, 1.0f, 1.0f);
        float ipd = 0.0f;
        uint32_t fireCount = 0, firedMode = 999;
        for (int i = 0; i < 4; i++) {
            bool fire = false;
            uint32_t mode = 999;
            ms.update(DT, &ipd, &fire, &mode);
            if (fire) { fireCount++; firedMode = mode; }
            CHECK(ipd > 0.99f, "3D->3D must keep full disparity throughout (no flatten)");
        }
        CHECK(fireCount == 1 && firedMode == 2, "3D->3D must fire the new mode once");
    }

    // --- step(): the one-call per-frame glue every platform uses. ---
    {
        CHECK(dxr::ModeSwitch::cycleTarget(1, 3) == 2 && dxr::ModeSwitch::cycleTarget(2, 3) == 0 &&
                  dxr::ModeSwitch::cycleTarget(0, 0) == -1,
              "cycleTarget must wrap and reject an empty mode list");

        // Modes: 0 = 2D (1 view), 1 = stereo (2 views), 2 = quad (4 views).
        const uint32_t vcs[3] = {1, 2, 4};
        const float steady = 0.8f; // user-tuned, NOT 1.0
        dxr::ModeSwitch ms;        // no configure(): defaults must be the shared ramp
        uint32_t current = 1;

        // The FIRST request of a fresh sequencer being 3D->2D must ramp from the
        // on-screen steady disparity (the 4307382 first-press snap regression).
        {
            dxr::ModeSwitch fresh;
            dxr::ModeSwitchFrame g = fresh.step(DT, 0, 3, vcs, 1, steady);
            CHECK(!g.fire && g.ipd > 0.1f, "fresh 3D->2D must not snap flat on the first frame");
        }

        // Idle: steady verbatim, never fires.
        dxr::ModeSwitchFrame f = ms.step(DT, -1, 3, vcs, current, steady);
        CHECK(!f.fire && f.ipd == steady && !ms.active(), "idle step: steady ipd, no fire");

        // V from stereo -> mode 2 (3D->3D): fires at once, keeps steady disparity.
        f = ms.step(DT, dxr::ModeSwitch::cycleTarget(current, 3), 3, vcs, current, steady);
        CHECK(f.fire && f.mode == 2 && f.ipd > steady - 1e-4f, "3D->3D step fires immediately");
        current = 2; // the runtime's RenderingModeChanged event
        while (ms.active()) ms.step(DT, -1, 3, vcs, current, steady);

        // 0 (absolute) from quad -> 2D: the FIRST frame after the request must
        // still carry nearly full disparity (a ramp, not a snap), and the fire
        // comes only on landing at zero.
        f = ms.step(DT, 0, 3, vcs, current, steady);
        CHECK(!f.fire && f.ipd > 0.0f && f.ipd < steady, "3D->2D step: first frame is mid-ramp, not fired");
        int frames = 1;
        uint32_t fires = 0;
        while (ms.active() && frames < 20) {
            f = ms.step(DT, -1, 3, vcs, current, steady);
            frames++;
            if (f.fire) { fires++; CHECK(f.mode == 0 && f.ipd < 1e-3f, "3D->2D fires mode 0 at zero disparity"); }
        }
        CHECK(fires == 1 && frames >= 3 && frames <= 4, "default ramp = 0.18 s ~ 3 frames at DT, one fire");
        current = 0;

        // Out-of-range request is ignored.
        f = ms.step(DT, 7, 3, vcs, current, steady);
        CHECK(!f.fire && !ms.active(), "out-of-range request must be ignored");

        // A request for the mode the runtime is already in never fires.
        f = ms.step(DT, 0, 3, vcs, current, steady);
        CHECK(!f.fire, "request for the current mode must not fire");
        while (ms.active()) ms.step(DT, -1, 3, vcs, current, steady);

        // Null view counts: every mode reads as 1 view -> same-dim, fires now.
        f = ms.step(DT, 1, 3, nullptr, current, steady);
        CHECK(f.fire && f.mode == 1, "null view-count table must still route the request");
    }
}

// Off-axis projection self-test: display-rig math, plus display<->camera rig
// equivalence (frustum + view matrix match at any perspective, round-trip
// identity). Pure, GPU-free.
static void test_rig_math()
{
    CHECK(dxr_display3d_selftest() == 0, "dxr_display3d_selftest (incl. rig equivalence) reported failures");
}

// dxr::RigAdjustConvergence (rig_mode.h): reconverging the camera rig keeps its
// gain f = m2v * invd * N (XR_DXR_view_rig §3) and so its depth; with m2v fixed,
// f fell as 1/convergence (DisplayXR/displayxr-unity#496).
static void test_rig_reconverge()
{
    const float EPS = 1e-4f;
    auto near_rel = [&](float a, float b) { return std::fabs(a - b) <= EPS * std::fmax(1.0f, std::fabs(b)); };
    const float H = 0.194f, N = 0.6f;
    dxr_rig_display_info info = {H, 16.0f / 9.0f, N};

    ViewParams vp;
    vp.virtualDisplayHeight = 0.5f;
    bool cameraMode = false;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    const float quat[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    dxr::RigToggleMode(vp, cameraMode, pos, quat, H * 16.0f / 9.0f, H, N, H);
    CHECK(cameraMode, "toggle should enter camera mode");

    auto gain = [&]() {
        dxr_camera_rig cam = {};
        cam.ipd_factor = vp.ipdFactor;
        cam.m2v = vp.cameraM2v;
        cam.inv_convergence_distance = vp.invConvergenceDistance;
        return dxr_rig_comfort_factor(&cam, &info);
    };
    const float f0 = gain();
    const float m0 = vp.cameraM2v, inv0 = vp.invConvergenceDistance;

    dxr::RigAdjustConvergence(vp, 0.25f); // convergence 4x farther
    CHECK(near_rel(vp.invConvergenceDistance, inv0 * 0.25f), "invd scales by factor");
    CHECK(near_rel(vp.cameraM2v, m0 * 4.0f), "m2v scales by old/new invd");
    CHECK(near_rel(gain(), f0), "gain f = ipd*m2v*invd*N is unchanged after reconverging");

    dxr::RigAdjustConvergence(vp, 1.0e-3f); // clamped at 0.1 diopters
    CHECK(near_rel(vp.invConvergenceDistance, 0.1f), "invd clamps at 0.1");
    CHECK(near_rel(gain(), f0), "gain is unchanged when the clamp binds");

    dxr::RigAdjustConvergence(vp, 1.0e3f); // clamped at 10 diopters
    CHECK(near_rel(vp.invConvergenceDistance, 10.0f), "invd clamps at 10");
    CHECK(near_rel(gain(), f0), "gain is unchanged at the near clamp");

    // Back to the display rig: the converter carries f into the display ipd, so a
    // reconverged camera rig toggles to the same depth it was toggled in with.
    dxr::RigToggleMode(vp, cameraMode, pos, quat, H * 16.0f / 9.0f, H, N, H);
    CHECK(!cameraMode, "toggle should return to display mode");
    CHECK(near_rel(vp.ipdFactor, f0), "display ipd after the round trip equals the camera gain");
}

// dxr::ResolveClipPlanes / ChainRearDepthBudget / RearDepthBudgetStateName
// (clip_policy.h, #38). Pure, deterministic; the math mirrors
// dxr_display3d_compute_view's ZDP-relative near/far derivation.
static void test_clip_policy()
{
    const float EPS = 1e-4f;
    auto near_eq = [&](float a, float b) { return a > b - EPS && a < b + EPS; };

    const float ez = 0.65f;
    const float vH = 0.3f;

    // No budget (older runtime / extension not enabled): transparent +
    // standalone reproduces today's hard ZDP clip bit-for-bit.
    {
        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(ez, vH, nullptr, /*transparent=*/true, /*standalone=*/true);
        CHECK(near_eq(clip.farOffsetVH, 0.0f), "no budget + transparent + standalone -> farOffsetVH 0");
        CHECK(near_eq(clip.near_z, ez - vH), "near_z = ez - vH");
        CHECK(near_eq(clip.far_z, ez), "far_z = ez when farOffsetVH is 0");
        CHECK(near_eq(clip.clipFar, clip.far_z), "clipFar must equal far_z when clipping");
    }

    // No budget, but NOT (transparent && standalone): unrestricted, no cull.
    {
        dxr::ClipPlanes clipOpaque = dxr::ResolveClipPlanes(ez, vH, nullptr, /*transparent=*/false, /*standalone=*/true);
        CHECK(near_eq(clipOpaque.farOffsetVH, 1000.0f), "opaque session -> unrestricted farOffsetVH");
        CHECK(clipOpaque.clipFar == 0.0f, "opaque session must never cull");

        dxr::ClipPlanes clipWorkspace = dxr::ResolveClipPlanes(ez, vH, nullptr, /*transparent=*/true, /*standalone=*/false);
        CHECK(near_eq(clipWorkspace.farOffsetVH, 1000.0f), "under-workspace session -> unrestricted farOffsetVH");
        CHECK(clipWorkspace.clipFar == 0.0f, "under-workspace session must never cull");
    }

    // A budget overrides the fallback rule outright, including for a
    // standalone transparent session (the runtime decided it can open up).
    {
        XrRearDepthBudgetDXR budget{};
        budget.type = (XrStructureType)XR_TYPE_REAR_DEPTH_BUDGET_DXR;
        budget.farOffsetVH = 4.0f;
        budget.state = XR_REAR_DEPTH_BUDGET_STATE_OPEN_DXR;

        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(ez, vH, &budget, /*transparent=*/true, /*standalone=*/true);
        CHECK(near_eq(clip.farOffsetVH, 4.0f), "budget's farOffsetVH must be used as-is (no smoothing)");
        CHECK(near_eq(clip.far_z, ez + 4.0f * vH), "far_z = ez + farOffsetVH * vH");
        CHECK(clip.clipFar != 0.0f, "still clips (farOffsetVH < 1000) while the budget is finite");
    }

    // farOffsetVH >= 1000 (unrestricted) must disable the hard clip even with
    // a budget present.
    {
        XrRearDepthBudgetDXR budget{};
        budget.type = (XrStructureType)XR_TYPE_REAR_DEPTH_BUDGET_DXR;
        budget.farOffsetVH = 1000.0f;
        budget.state = XR_REAR_DEPTH_BUDGET_STATE_UNRESTRICTED_WORKSPACE_DXR;

        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(ez, vH, &budget, /*transparent=*/true, /*standalone=*/false);
        CHECK(clip.clipFar == 0.0f, "farOffsetVH >= 1000 must never cull");
    }

    // The runtime's session-level transparent flag is set at xrCreateSession and
    // cannot follow a per-frame Ctrl+T toggle, so a budget of 0 (busy desktop)
    // can arrive while the app is drawing OPAQUE. The app's own `transparent`
    // must win: an opaque frame is never clipped, whatever the budget says.
    {
        XrRearDepthBudgetDXR budget{};
        budget.type = (XrStructureType)XR_TYPE_REAR_DEPTH_BUDGET_DXR;
        budget.farOffsetVH = 0.0f;
        budget.state = XR_REAR_DEPTH_BUDGET_STATE_CLIPPED_BUSY_BACKGROUND_DXR;

        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(ez, vH, &budget, /*transparent=*/false, /*standalone=*/true);
        CHECK(near_eq(clip.farOffsetVH, 1000.0f), "opaque frame ignores a clipping budget -> unrestricted");
        CHECK(near_eq(clip.far_z, ez + 1000.0f * vH), "opaque frame keeps the unrestricted far plane");
        CHECK(clip.clipFar == 0.0f, "opaque frame must never cull, even with a budget of 0");
    }

    // Near-degenerate eye distance: clipFar must not fire at/behind the near
    // plane (the demos' existing ez > 0.2 guard), even while clipping is
    // otherwise active.
    {
        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(/*ez=*/0.1f, vH, nullptr, /*transparent=*/true, /*standalone=*/true);
        CHECK(clip.clipFar == 0.0f, "clipFar must not fire when ez <= 0.2");
        CHECK(clip.near_z >= 1.0e-4f, "near_z must stay positive");
    }

    // Degenerate near/far ordering never inverts: far_z is always > near_z.
    {
        dxr::ClipPlanes clip = dxr::ResolveClipPlanes(/*ez=*/1.0e-5f, /*vH=*/1.0f, nullptr, false, false);
        CHECK(clip.far_z > clip.near_z, "far_z must stay strictly past near_z even at a degenerate eye distance");
    }

    // ChainRearDepthBudget: links onto XrViewState::next, preserves an
    // existing chain, and stamps the correct type.
    {
        int sentinelChain = 0;
        XrViewState vs{XR_TYPE_VIEW_STATE, &sentinelChain, 0};
        XrRearDepthBudgetDXR out;
        CHECK(dxr::ChainRearDepthBudget(vs, out), "ChainRearDepthBudget must succeed");
        CHECK(out.type == XR_TYPE_REAR_DEPTH_BUDGET_DXR, "chained struct must carry the extension's type");
        CHECK(vs.next == &out, "XrViewState::next must point at the chained struct");
        CHECK(out.next == &sentinelChain, "the chained struct must preserve the prior chain");
    }

    // RearDepthBudgetStateName: every enumerator gets a distinct, non-null name.
    {
        CHECK(std::string(dxr::RearDepthBudgetStateName(XR_REAR_DEPTH_BUDGET_STATE_UNRESTRICTED_OPAQUE_DXR)) ==
                  "UnrestrictedOpaque",
              "state name: UnrestrictedOpaque");
        CHECK(std::string(dxr::RearDepthBudgetStateName(XR_REAR_DEPTH_BUDGET_STATE_OPEN_DXR)) == "Open",
              "state name: Open");
        CHECK(std::string(dxr::RearDepthBudgetStateName(XR_REAR_DEPTH_BUDGET_STATE_FORCED_DXR)) == "Forced",
              "state name: Forced");
        CHECK(std::string(dxr::RearDepthBudgetStateName(XR_REAR_DEPTH_BUDGET_STATE_MAX_ENUM_DXR)) == "Unknown",
              "state name: unrecognized value falls back to Unknown");
    }
}

// dxr::ProjectAabbToCanvasBounds / ChainContentBounds (content_bounds.h,
// XR_DXR_depth_budget v2, rear-depth-budget brief §5.1). Pure, deterministic.
//
// Both eyes below share one symmetric perspective projection with fovy=90deg
// (cot(45deg)=1) and aspect=1, near=0.1/far=100 -- chosen so the projection's
// column-major entries are m[0]=m[5]=1, m[10]=(f+n)/(n-f), m[11]=-1,
// m[14]=2fn/(n-f), everything else 0, and every corner's projected w reduces
// to exactly -z. That makes the expected canvas rect hand-computable in exact
// fractions (see the comments at each call site) rather than needing a matrix
// library in the test itself.
static void test_content_bounds()
{
    const float EPS = 1e-3f;
    auto near_eq = [&](float a, float b) { return std::fabs(a - b) <= EPS; };

    // Shared symmetric perspective projection (see banner comment above).
    // m[11] = -1 makes projected w == -z for any point with w_in == 1.
    float eye1[16] = {0};
    eye1[0] = 1.0f;
    eye1[5] = 1.0f;
    eye1[10] = (100.0f + 0.1f) / (0.1f - 100.0f);
    eye1[11] = -1.0f;
    eye1[14] = (2.0f * 0.1f * 100.0f) / (0.1f - 100.0f);

    // A unit cube in front of the camera, x/y in [-0.5,0.5], z in [-2.5,-1.5]
    // (camera looks down -Z, so this is "1 to 2.5 units in front").
    const float aabbMin[3] = {-0.5f, -0.5f, -2.5f};
    const float aabbMax[3] = {0.5f, 0.5f, -1.5f};

    // --- Single eye: hand-computed centred rect. ---
    // Near corners (z=-1.5, w=1.5) dominate: ndcX = +-0.5/1.5 = +-1/3, same
    // for ndcY. u = (ndcX+1)/2 -> [1/3, 2/3]; v = (1-ndcY)/2 -> [1/3, 2/3]
    // (v DOWN, but the cube is symmetric in y so the range is the same).
    {
        const float* eyes[1] = {eye1};
        XrRect2Df rect{};
        bool ok = dxr::ProjectAabbToCanvasBounds(aabbMin, aabbMax, eyes, 1, &rect);
        CHECK(ok, "single-eye projection of an in-frustum cube must succeed");
        CHECK(near_eq(rect.offset.x, 1.0f / 3.0f), "single-eye offset.x == 1/3");
        CHECK(near_eq(rect.offset.y, 1.0f / 3.0f), "single-eye offset.y == 1/3");
        CHECK(near_eq(rect.extent.width, 1.0f / 3.0f), "single-eye extent.width == 1/3");
        CHECK(near_eq(rect.extent.height, 1.0f / 3.0f), "single-eye extent.height == 1/3");
    }

    // --- Two eyes, second offset in X (an off-axis/Kooima-style lens shift,
    //     m[12] += -0.4): union must be strictly WIDER than either eye alone.
    //     Hand-computed union: ndcX in [-0.6, 1/3] -> u in [0.2, 2/3];
    //     eye2 never touches Y, so the v range is unchanged.
    {
        float eye2[16];
        std::memcpy(eye2, eye1, sizeof(eye2));
        eye2[12] = -0.4f;

        const float* eyes[2] = {eye1, eye2};
        XrRect2Df rect{};
        bool ok = dxr::ProjectAabbToCanvasBounds(aabbMin, aabbMax, eyes, 2, &rect);
        CHECK(ok, "two-eye projection of an in-frustum cube must succeed");
        CHECK(near_eq(rect.offset.x, 0.2f), "union offset.x == 0.2 (widened left)");
        CHECK(near_eq(rect.extent.width, 2.0f / 3.0f - 0.2f), "union extent.width matches hand calc");
        CHECK(rect.extent.width > 1.0f / 3.0f + EPS,
              "union of two eyes must be strictly wider than a single eye");
        CHECK(near_eq(rect.offset.y, 1.0f / 3.0f) && near_eq(rect.extent.height, 1.0f / 3.0f),
              "the Y range is untouched by an X-only eye offset");
    }

    // --- A corner behind the eye (w <= 0): must fail closed to the whole
    //     canvas, not a partial/garbage rect. ---
    {
        const float behindMin[3] = {-0.5f, -0.5f, -1.0f};
        const float behindMax[3] = {0.5f, 0.5f, 0.5f}; // z=+0.5 is behind the camera
        const float* eyes[1] = {eye1};
        XrRect2Df rect{};
        rect.offset.x = 42.0f; // sentinel: must be overwritten even on failure
        bool ok = dxr::ProjectAabbToCanvasBounds(behindMin, behindMax, eyes, 1, &rect);
        CHECK(!ok, "a corner behind the eye must return false");
        CHECK(near_eq(rect.offset.x, 0.0f) && near_eq(rect.offset.y, 0.0f) &&
                  near_eq(rect.extent.width, 1.0f) && near_eq(rect.extent.height, 1.0f),
              "failure must write the whole canvas, not leave garbage");
    }

    // --- Clamping: a box far wider than the frustum clamps to the full
    //     canvas but still reports success (every corner has w > 0). ---
    {
        const float wideMin[3] = {-10.0f, -10.0f, -2.5f};
        const float wideMax[3] = {10.0f, 10.0f, -1.5f};
        const float* eyes[1] = {eye1};
        XrRect2Df rect{};
        bool ok = dxr::ProjectAabbToCanvasBounds(wideMin, wideMax, eyes, 1, &rect);
        CHECK(ok, "an out-of-frustum-but-in-front box still succeeds (clamped, not failed)");
        CHECK(near_eq(rect.offset.x, 0.0f) && near_eq(rect.offset.y, 0.0f) &&
                  near_eq(rect.extent.width, 1.0f) && near_eq(rect.extent.height, 1.0f),
              "an oversized box clamps to the whole canvas");
    }

    // --- Degenerate/null input: fails closed to the whole canvas too. ---
    {
        XrRect2Df rect{};
        CHECK(!dxr::ProjectAabbToCanvasBounds(aabbMin, aabbMax, nullptr, 0, &rect),
              "zero eyeCount / null viewProj must fail");
        CHECK(near_eq(rect.extent.width, 1.0f) && near_eq(rect.extent.height, 1.0f),
              "degenerate input still writes the whole canvas");
    }

    // --- ChainContentBounds: links onto XrFrameEndInfo::next, preserves an
    //     existing chain, and copies bounds + margin verbatim. ---
    {
        int sentinelChain = 0;
        XrFrameEndInfo fei{XR_TYPE_FRAME_END_INFO, &sentinelChain, 0, XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, nullptr};
        XrRect2Df bounds{};
        bounds.offset.x = 0.25f;
        bounds.offset.y = 0.1f;
        bounds.extent.width = 0.5f;
        bounds.extent.height = 0.6f;

        XrContentBoundsDXR out;
        CHECK(dxr::ChainContentBounds(fei, out, bounds, 0.02f), "ChainContentBounds must succeed");
        CHECK(out.type == (XrStructureType)XR_TYPE_CONTENT_BOUNDS_DXR,
              "chained struct must carry the extension's type");
        CHECK(fei.next == &out, "XrFrameEndInfo::next must point at the chained struct");
        CHECK(out.next == &sentinelChain, "the chained struct must preserve the prior chain");
        CHECK(near_eq(out.bounds.offset.x, 0.25f) && near_eq(out.bounds.offset.y, 0.1f) &&
                  near_eq(out.bounds.extent.width, 0.5f) && near_eq(out.bounds.extent.height, 0.6f),
              "bounds must be copied verbatim");
        CHECK(near_eq(out.marginNormalized, 0.02f), "marginNormalized must be copied verbatim");
    }

    // --- RebaseZoneBoundsToWindow: a 3D zone occupying the bottom half of a
    //     100x200 window (zoneRectPx = {0,100} / {100,100}). ---
    {
        XrRect2Di zoneRectPx{};
        zoneRectPx.offset.x = 0;
        zoneRectPx.offset.y = 100;
        zoneRectPx.extent.width = 100;
        zoneRectPx.extent.height = 100;

        // zone-normalised {0.25,0.5 / 0.5,0.5} -> window {0.25,0.75 / 0.5,0.25}.
        {
            XrRect2Df zoneNorm{};
            zoneNorm.offset.x = 0.25f;
            zoneNorm.offset.y = 0.5f;
            zoneNorm.extent.width = 0.5f;
            zoneNorm.extent.height = 0.5f;

            XrRect2Df rect{};
            bool ok = dxr::RebaseZoneBoundsToWindow(zoneNorm, zoneRectPx, 100, 200, &rect);
            CHECK(ok, "RebaseZoneBoundsToWindow must succeed for a well-formed zone");
            CHECK(near_eq(rect.offset.x, 0.25f), "rebased offset.x == 0.25");
            CHECK(near_eq(rect.offset.y, 0.75f), "rebased offset.y == 0.75 (bottom-half zone)");
            CHECK(near_eq(rect.extent.width, 0.5f), "rebased extent.width == 0.5");
            CHECK(near_eq(rect.extent.height, 0.25f), "rebased extent.height == 0.25 (half of the zone's half)");
        }

        // v0 = -0.2 clamps to 0 BEFORE rebase: the result must land exactly
        // on the zone's own top edge (window y=0.5), never above it.
        {
            XrRect2Df zoneNorm{};
            zoneNorm.offset.x = 0.25f;
            zoneNorm.offset.y = -0.2f;
            zoneNorm.extent.width = 0.5f;
            zoneNorm.extent.height = 0.7f; // spans [-0.2, 0.5] pre-clamp

            XrRect2Df rect{};
            bool ok = dxr::RebaseZoneBoundsToWindow(zoneNorm, zoneRectPx, 100, 200, &rect);
            CHECK(ok, "RebaseZoneBoundsToWindow must succeed with an out-of-range-but-clampable input");
            CHECK(near_eq(rect.offset.y, 0.5f),
                  "a v0 below 0 must clamp to the zone's own top edge, never reach above it");
            CHECK(near_eq(rect.offset.y + rect.extent.height, 0.75f),
                  "the clamped rect's bottom edge is unaffected");
        }

        // Degenerate zone (zero-area zoneRectPx) -> whole window, false.
        {
            XrRect2Di degenerateZone{};
            degenerateZone.offset.x = 0;
            degenerateZone.offset.y = 100;
            degenerateZone.extent.width = 0;
            degenerateZone.extent.height = 100;

            XrRect2Df zoneNorm{};
            zoneNorm.offset.x = 0.25f;
            zoneNorm.offset.y = 0.5f;
            zoneNorm.extent.width = 0.5f;
            zoneNorm.extent.height = 0.5f;

            XrRect2Df rect{};
            rect.offset.x = 42.0f; // sentinel: must be overwritten
            bool ok = dxr::RebaseZoneBoundsToWindow(zoneNorm, degenerateZone, 100, 200, &rect);
            CHECK(!ok, "a zero-area zoneRectPx must return false");
            CHECK(near_eq(rect.offset.x, 0.0f) && near_eq(rect.offset.y, 0.0f) &&
                      near_eq(rect.extent.width, 1.0f) && near_eq(rect.extent.height, 1.0f),
                  "degenerate zone rebase writes the whole window, not garbage");
        }

        // Degenerate window dims -> whole window, false.
        {
            XrRect2Df zoneNorm{};
            zoneNorm.extent.width = 0.5f;
            zoneNorm.extent.height = 0.5f;
            XrRect2Df rect{};
            bool ok = dxr::RebaseZoneBoundsToWindow(zoneNorm, zoneRectPx, 0, 200, &rect);
            CHECK(!ok, "a zero window width must return false");
            CHECK(near_eq(rect.extent.width, 1.0f) && near_eq(rect.extent.height, 1.0f),
                  "zero-window-dim rebase writes the whole window");
        }
    }

    // --- ProjectAabbToWindowBounds: one-call variant must equal
    //     project-then-rebase performed manually with the same inputs. ---
    {
        XrRect2Di zoneRectPx{};
        zoneRectPx.offset.x = 0;
        zoneRectPx.offset.y = 100;
        zoneRectPx.extent.width = 100;
        zoneRectPx.extent.height = 100;

        const float* eyes[1] = {eye1};

        XrRect2Df projected{};
        bool projectedOk = dxr::ProjectAabbToCanvasBounds(aabbMin, aabbMax, eyes, 1, &projected);
        XrRect2Df expected{};
        bool expectedOk = dxr::RebaseZoneBoundsToWindow(projected, zoneRectPx, 100, 200, &expected);

        XrRect2Df combined{};
        bool combinedOk =
            dxr::ProjectAabbToWindowBounds(aabbMin, aabbMax, eyes, 1, zoneRectPx, 100, 200, &combined);

        CHECK(projectedOk && expectedOk, "manual project-then-rebase reference path must succeed");
        CHECK(combinedOk == expectedOk, "ProjectAabbToWindowBounds success must match the manual two-step path");
        CHECK(near_eq(combined.offset.x, expected.offset.x) && near_eq(combined.offset.y, expected.offset.y) &&
                  near_eq(combined.extent.width, expected.extent.width) &&
                  near_eq(combined.extent.height, expected.extent.height),
              "ProjectAabbToWindowBounds must equal project-then-rebase performed manually");
    }

    // --- ProjectAabbToWindowBounds: zoneRectPx with <= 0 extent means "the
    //     zone is the whole window" -> no rebase, output is the raw
    //     projected rect. ---
    {
        XrRect2Di wholeWindowZone{}; // extent defaults to {0,0}
        const float* eyes[1] = {eye1};

        XrRect2Df projected{};
        bool projectedOk = dxr::ProjectAabbToCanvasBounds(aabbMin, aabbMax, eyes, 1, &projected);

        XrRect2Df rect{};
        bool ok = dxr::ProjectAabbToWindowBounds(aabbMin, aabbMax, eyes, 1, wholeWindowZone, 100, 200, &rect);
        CHECK(ok == projectedOk, "a zero-extent zoneRectPx must skip the rebase, not fail it");
        CHECK(near_eq(rect.offset.x, projected.offset.x) && near_eq(rect.offset.y, projected.offset.y) &&
                  near_eq(rect.extent.width, projected.extent.width) &&
                  near_eq(rect.extent.height, projected.extent.height),
              "a zero-extent zoneRectPx must pass the projected rect through unchanged");
    }
}

// ---------------------------------------------------------------------------
// XR_DXR_depth_budget v3 — content-MASK helpers (content_mask.h).
//
// The mask is the silhouette ROI the runtime measures the background inside,
// so the properties that matter are (a) ANY-coverage: a cell containing even
// one covered source pixel is marked, never dropped, and (b) placement: a
// zoned app's coverage lands in its zone's part of the WINDOW grid and leaves
// the rest at 0. Both are tested against hand-computed grids, not round-trips.
// ---------------------------------------------------------------------------
static void test_content_mask()
{
    // --- 16x16 coverage, one 4x4 blob at [4,8) x [4,8) -> 4x4 grid marks
    //     EXACTLY cell (1,1). A blob that exactly fills a cell must not smear
    //     into its neighbours (the reason the resample uses exact integer
    //     arithmetic rather than floats + ceil). ---
    {
        std::vector<uint8_t> cov(16 * 16, 0);
        for (uint32_t y = 4; y < 8; ++y) {
            for (uint32_t x = 4; x < 8; ++x) {
                cov[y * 16 + x] = 1;
            }
        }

        std::vector<uint8_t> cells;
        bool ok = dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, nullptr, 4, 4, cells);
        CHECK(ok, "ContentMaskFromCoverage must succeed on well-formed input");
        CHECK(cells.size() == 16, "out must be resized to outW*outH");
        for (uint32_t cy = 0; cy < 4; ++cy) {
            for (uint32_t cx = 0; cx < 4; ++cx) {
                const bool expected = (cx == 1 && cy == 1);
                const bool got = cells[cy * 4 + cx] != 0;
                CHECK(got == expected, "a cell-aligned blob marks exactly its own cell");
                if (got) {
                    CHECK(cells[cy * 4 + cx] == 255, "marked cells must be 255, not the source value");
                }
            }
        }
        CHECK(dxr::ContentMaskCoverageCells(cells) == 1, "exactly one cell covered");
    }

    // --- ANY-coverage: a SINGLE covered source pixel marks its whole cell. ---
    {
        std::vector<uint8_t> cov(16 * 16, 0);
        cov[0 * 16 + 13] = 1; // one pixel, in cell (3,0)

        std::vector<uint8_t> cells;
        bool ok = dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, nullptr, 4, 4, cells);
        CHECK(ok, "single-pixel coverage is valid input");
        CHECK(cells[0 * 4 + 3] != 0, "a single covered pixel must mark its cell (max filter)");
        CHECK(dxr::ContentMaskCoverageCells(cells) == 1,
              "a single covered pixel must mark ONE cell, not a neighbourhood");
    }

    // --- A source COARSER than the grid must fill every cell it overlaps
    //     (up-sampling side of the any-coverage rule). 2x2 coverage, one
    //     covered sample -> a 4x4 grid quadrant. ---
    {
        std::vector<uint8_t> cov(2 * 2, 0);
        cov[0] = 1; // top-left sample
        std::vector<uint8_t> cells;
        bool ok = dxr::ContentMaskFromCoverage(cov.data(), 2, 2, 2, 16, 16, nullptr, 4, 4, cells);
        CHECK(ok, "a coverage coarser than the grid is valid input");
        CHECK(dxr::ContentMaskCoverageCells(cells) == 4,
              "one sample of a 2x2 coverage must fill the whole 2x2 cell quadrant");
        CHECK(cells[0] != 0 && cells[1] != 0 && cells[4] != 0 && cells[5] != 0,
              "the filled quadrant is the top-left one");
    }

    // --- Stride > width: the source rows are read at srcStride, not srcW. ---
    {
        const uint32_t stride = 20;
        std::vector<uint8_t> cov(stride * 16, 0);
        for (uint32_t y = 4; y < 8; ++y) {
            for (uint32_t x = 4; x < 8; ++x) {
                cov[y * stride + x] = 1;
            }
            cov[y * stride + 18] = 1; // padding bytes past srcW must be IGNORED
        }
        std::vector<uint8_t> cells;
        bool ok =
            dxr::ContentMaskFromCoverage(cov.data(), 16, 16, stride, 16, 16, nullptr, 4, 4, cells);
        CHECK(ok, "srcStride > srcW must be honoured");
        CHECK(dxr::ContentMaskCoverageCells(cells) == 1,
              "row padding beyond srcW must not contribute coverage");
        CHECK(cells[1 * 4 + 1] != 0, "the blob is still cell (1,1) with a padded stride");
    }

    // --- Zoned placement: an 8x8 coverage placed in the BOTTOM HALF of a
    //     16x16 window ({0,8}/{16,8}) -> the top half of the grid stays 0. ---
    {
        std::vector<uint8_t> cov(8 * 8, 1); // fully covered zone

        XrRect2Di zone{};
        zone.offset.x = 0;
        zone.offset.y = 8;
        zone.extent.width = 16;
        zone.extent.height = 8;

        std::vector<uint8_t> cells;
        bool ok = dxr::ContentMaskFromCoverage(cov.data(), 8, 8, 8, 16, 16, &zone, 4, 4, cells);
        CHECK(ok, "zoned placement must succeed");
        for (uint32_t cx = 0; cx < 4; ++cx) {
            CHECK(cells[0 * 4 + cx] == 0, "grid row 0 (above the zone) must stay 0");
            CHECK(cells[1 * 4 + cx] == 0, "grid row 1 (above the zone) must stay 0");
            CHECK(cells[2 * 4 + cx] != 0, "grid row 2 is inside the zone");
            CHECK(cells[3 * 4 + cx] != 0, "grid row 3 is inside the zone");
        }
        CHECK(dxr::ContentMaskCoverageCells(cells) == 8, "exactly the bottom half is covered");
    }

    // --- A zone rect partly off the window: the off-window part is dropped,
    //     never wrapped or clamped into the visible cells' neighbours. ---
    {
        std::vector<uint8_t> cov(8 * 8, 1);
        XrRect2Di zone{};
        zone.offset.x = -8; // left half of the zone is off-screen
        zone.offset.y = 0;
        zone.extent.width = 16;
        zone.extent.height = 16;

        std::vector<uint8_t> cells;
        bool ok = dxr::ContentMaskFromCoverage(cov.data(), 8, 8, 8, 16, 16, &zone, 4, 4, cells);
        CHECK(ok, "a partly-off-window zone is valid input");
        for (uint32_t cy = 0; cy < 4; ++cy) {
            CHECK(cells[cy * 4 + 0] != 0 && cells[cy * 4 + 1] != 0,
                  "the on-window left columns are covered");
            CHECK(cells[cy * 4 + 2] == 0 && cells[cy * 4 + 3] == 0,
                  "columns past the zone's right edge stay 0");
        }
    }

    // --- Union of two masks (per-cell OR), and the size-mismatch no-op. ---
    {
        std::vector<uint8_t> a(16, 0), b(16, 0);
        a[0] = 255;
        a[5] = 255;
        b[5] = 255;
        b[9] = 1; // a non-canonical "covered" value must normalise to 255

        dxr::ContentMaskUnion(a, b);
        CHECK(dxr::ContentMaskCoverageCells(a) == 3, "union covers cells 0, 5 and 9");
        CHECK(a[0] == 255 && a[5] == 255 && a[9] == 255, "union normalises covered cells to 255");
        CHECK(a[1] == 0, "union must not set cells neither input covered");

        // NB: not named `small` — <windows.h> (rpcndr.h) #defines that to `char`.
        std::vector<uint8_t> mismatched(4, 255);
        std::vector<uint8_t> before = a;
        dxr::ContentMaskUnion(a, mismatched);
        CHECK(a == before, "a size mismatch must be a no-op, never a partial union");
    }

    // --- Coverage count. ---
    {
        std::vector<uint8_t> cells(10, 0);
        CHECK(dxr::ContentMaskCoverageCells(cells) == 0, "an all-zero mask counts 0 cells");
        cells[3] = 1;
        cells[7] = 255;
        CHECK(dxr::ContentMaskCoverageCells(cells) == 2, "any nonzero value counts as covered");
    }

    // --- ChainContentMask: links onto XrFrameEndInfo::next, preserves an
    //     existing chain, and describes the grid verbatim. ---
    {
        int sentinelChain = 0;
        XrFrameEndInfo fei{XR_TYPE_FRAME_END_INFO, &sentinelChain, 0,
                           XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, nullptr};
        std::vector<uint8_t> cells(8 * 4, 0);
        cells[3] = 255;

        XrContentMaskDXR mask;
        CHECK(dxr::ChainContentMask(fei, mask, cells, 8, 4, 0.03f), "ChainContentMask must succeed");
        CHECK(mask.type == (XrStructureType)XR_TYPE_CONTENT_MASK_DXR,
              "chained struct must carry the extension's type");
        CHECK(fei.next == &mask, "XrFrameEndInfo::next must point at the chained struct");
        CHECK(mask.next == &sentinelChain, "the chained struct must preserve the prior chain");
        CHECK(mask.width == 8 && mask.height == 4, "grid dims copied verbatim");
        CHECK(mask.strideBytes == 8, "tightly-packed rows: strideBytes == width");
        CHECK(mask.cells == cells.data(), "cells must point at the caller's buffer, not a copy");
        CHECK(std::fabs(mask.marginNormalized - 0.03f) <= 1e-6f, "margin copied verbatim");
    }

    // --- Chained AFTER ChainContentBounds (mask first, then bounds): both
    //     structs stay reachable from fei.next, and the original chain tail
    //     survives underneath. ---
    {
        int sentinelChain = 0;
        XrFrameEndInfo fei{XR_TYPE_FRAME_END_INFO, &sentinelChain, 0,
                           XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, nullptr};
        std::vector<uint8_t> cells(4 * 4, 255);

        XrContentMaskDXR mask;
        CHECK(dxr::ChainContentMask(fei, mask, cells, 4, 4), "mask chains first");
        XrRect2Df bounds{};
        bounds.extent.width = 0.5f;
        bounds.extent.height = 0.5f;
        XrContentBoundsDXR cb;
        CHECK(dxr::ChainContentBounds(fei, cb, bounds), "bounds chains second");

        // Walk the chain and prove both are on it, above the pre-existing tail.
        bool sawMask = false, sawBounds = false, sawTail = false;
        const void* p = fei.next;
        for (int hops = 0; p != nullptr && hops < 8; ++hops) {
            if (p == &mask) {
                sawMask = true;
                p = mask.next;
            } else if (p == &cb) {
                sawBounds = true;
                p = cb.next;
            } else {
                sawTail = (p == &sentinelChain);
                break;
            }
        }
        CHECK(sawBounds, "the bounds struct must be reachable from fei.next");
        CHECK(sawMask, "the mask struct must be reachable from fei.next");
        CHECK(sawTail, "the pre-existing chain tail must survive both chain calls");
        CHECK(fei.next == &cb, "the last-chained struct is the head");
    }

    // --- ChainContentMask rejects a grid it cannot describe, WITHOUT
    //     touching fei (a half-chained frame would be worse than none). ---
    {
        int sentinelChain = 0;
        XrFrameEndInfo fei{XR_TYPE_FRAME_END_INFO, &sentinelChain, 0,
                           XR_ENVIRONMENT_BLEND_MODE_OPAQUE, 0, nullptr};
        std::vector<uint8_t> cells(4 * 4, 255);
        XrContentMaskDXR mask;

        CHECK(!dxr::ChainContentMask(fei, mask, cells, 8, 8),
              "a cells buffer shorter than width*height must be refused");
        CHECK(!dxr::ChainContentMask(fei, mask, cells, 0, 4), "a zero grid dimension is refused");
        CHECK(!dxr::ChainContentMask(fei, mask, cells, 513, 1),
              "a grid past the extension's 512-cell ceiling is refused");
        CHECK(fei.next == &sentinelChain, "a refused chain must leave XrFrameEndInfo untouched");
    }

    // --- Degenerate input -> false, and `out` left all-zero. ---
    {
        std::vector<uint8_t> cov(16 * 16, 1);
        std::vector<uint8_t> cells;

        auto allZero = [](const std::vector<uint8_t>& v) {
            for (size_t i = 0; i < v.size(); ++i) {
                if (v[i] != 0) return false;
            }
            return true;
        };

        cells.assign(4, 200); // sentinel: must be overwritten/cleared
        CHECK(!dxr::ContentMaskFromCoverage(nullptr, 16, 16, 16, 16, 16, nullptr, 4, 4, cells),
              "a null source must fail");
        CHECK(cells.size() == 16 && allZero(cells), "failure leaves a sized, all-zero grid");

        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 0, 16, 16, 16, 16, nullptr, 4, 4, cells),
              "a zero source width must fail");
        CHECK(allZero(cells), "zero-srcW failure leaves an all-zero grid");

        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 8, 16, 16, nullptr, 4, 4, cells),
              "srcStride < srcW must fail");
        CHECK(allZero(cells), "bad-stride failure leaves an all-zero grid");

        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 0, 16, nullptr, 4, 4, cells),
              "a zero window width must fail");
        CHECK(allZero(cells), "zero-window failure leaves an all-zero grid");

        cells.assign(4, 200);
        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, nullptr, 0, 4, cells),
              "a zero grid dimension must fail");
        CHECK(cells.empty(), "an unusable grid dimension clears out rather than sizing it");

        cells.assign(4, 200);
        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, nullptr, 4, 513, cells),
              "a grid past the 512-cell ceiling must fail");
        CHECK(cells.empty(), "an out-of-range grid dimension clears out rather than sizing it");

        XrRect2Di badZone{};
        badZone.extent.width = 0;
        badZone.extent.height = 8;
        CHECK(!dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, &badZone, 4, 4, cells),
              "a zero-extent srcRectPx must fail");
        CHECK(cells.size() == 16 && allZero(cells), "bad-zone failure leaves a sized, all-zero grid");
    }

    // --- A valid but fully-UNCOVERED source is not a failure: it returns true
    //     with an all-zero grid, which the caller detects via the cell count
    //     (the runtime reads an all-zero mask as absent). ---
    {
        std::vector<uint8_t> cov(16 * 16, 0);
        std::vector<uint8_t> cells;
        CHECK(dxr::ContentMaskFromCoverage(cov.data(), 16, 16, 16, 16, 16, nullptr, 4, 4, cells),
              "an empty-but-valid coverage is not degenerate input");
        CHECK(dxr::ContentMaskCoverageCells(cells) == 0,
              "an empty coverage yields a zero-cell mask the caller can skip chaining");
    }
}

// ---------------------------------------------------------------------------
// ADR-021 / #1589 — the color-swapchain selection rule.
//
// The property under test is the one the whole migration rests on: with the env
// unset the chooser must land on the `_SRGB` SIBLING of the runtime's preferred
// format (so channel order is preserved), must fall back to formats[0] when the
// runtime advertises no `_SRGB` format at all, and `=unorm` must still reach the
// plain UNORM format so the A/B leg exists.
// ---------------------------------------------------------------------------
// ── clear_policy.h (runtime #1647) ──────────────────────────────────────────
//
// The rule under test: what space a clear value handed to a given target must
// be in. Three things are worth more than row count here —
//   1. the CROSS-API negatives, because the one defect this file exists to
//      prevent is reusing color_policy.h's union table on a target format;
//   2. the 8-bit value pinning, so the test reads as the bug report it came
//      from rather than as arithmetic;
//   3. alpha, with a value that would actually move if it were converted.

//! 8-bit code the panel would show for a scene-linear value the hardware encodes.
static int encoded_u8(float sceneLinear)
{
    return (int)std::lround(dxr::SceneLinearToDisplayReferred(sceneLinear) * 255.0f);
}

static void test_clear_policy()
{
    using dxr::ClearValueSpace;

    // --- Vulkan table (values verified against vulkan_core.h). ---
    CHECK(dxr::VulkanClearValueSpace(43) == ClearValueSpace::SceneLinear,
          "VK_FORMAT_R8G8B8A8_SRGB encodes on write -> clear must be scene-linear");
    CHECK(dxr::VulkanClearValueSpace(50) == ClearValueSpace::SceneLinear,
          "VK_FORMAT_B8G8R8A8_SRGB encodes on write");
    CHECK(dxr::VulkanClearValueSpace(57) == ClearValueSpace::SceneLinear,
          "VK_FORMAT_A8B8G8R8_SRGB_PACK32 encodes on write");
    CHECK(dxr::VulkanClearValueSpace(15) == ClearValueSpace::SceneLinear &&
              dxr::VulkanClearValueSpace(22) == ClearValueSpace::SceneLinear &&
              dxr::VulkanClearValueSpace(29) == ClearValueSpace::SceneLinear &&
              dxr::VulkanClearValueSpace(36) == ClearValueSpace::SceneLinear,
          "the 1/2/3-channel VK sRGB codes encode too");
    CHECK(dxr::VulkanClearValueSpace(37) == ClearValueSpace::DisplayReferred,
          "VK_FORMAT_R8G8B8A8_UNORM stores verbatim -> clear stays display-referred");
    CHECK(dxr::VulkanClearValueSpace(44) == ClearValueSpace::DisplayReferred &&
              dxr::VulkanClearValueSpace(51) == ClearValueSpace::DisplayReferred,
          "VK BGRA8 / A8B8G8R8_PACK32 UNORM store verbatim");

    // --- DXGI table (values verified against dxgiformat.h). ---
    CHECK(dxr::DxgiClearValueSpace(29) == ClearValueSpace::SceneLinear &&
              dxr::DxgiClearValueSpace(91) == ClearValueSpace::SceneLinear &&
              dxr::DxgiClearValueSpace(93) == ClearValueSpace::SceneLinear,
          "the three DXGI _UNORM_SRGB codes encode on write");
    CHECK(dxr::DxgiClearValueSpace(28) == ClearValueSpace::DisplayReferred &&
              dxr::DxgiClearValueSpace(87) == ClearValueSpace::DisplayReferred &&
              dxr::DxgiClearValueSpace(88) == ClearValueSpace::DisplayReferred,
          "the DXGI 8-bit UNORM codes store verbatim");
    // The runtime hands out TYPELESS swapchain textures and the VIEW arms the
    // encode, so a resource format cannot answer. Unknown is the honest answer
    // and it is what makes "pass the RTV's format, not the texture's" enforceable.
    CHECK(dxr::DxgiClearValueSpace(27) == ClearValueSpace::Unknown &&
              dxr::DxgiClearValueSpace(90) == ClearValueSpace::Unknown &&
              dxr::DxgiClearValueSpace(92) == ClearValueSpace::Unknown,
          "DXGI _TYPELESS codes are Unknown — the view decides, not the resource");

    // --- Metal table (values verified against MTLPixelFormat.h). ---
    CHECK(dxr::MetalClearValueSpace(71) == ClearValueSpace::SceneLinear &&
              dxr::MetalClearValueSpace(81) == ClearValueSpace::SceneLinear &&
              dxr::MetalClearValueSpace(11) == ClearValueSpace::SceneLinear &&
              dxr::MetalClearValueSpace(31) == ClearValueSpace::SceneLinear,
          "the Metal *Unorm_sRGB codes encode on write");
    CHECK(dxr::MetalClearValueSpace(70) == ClearValueSpace::DisplayReferred &&
              dxr::MetalClearValueSpace(80) == ClearValueSpace::DisplayReferred &&
              dxr::MetalClearValueSpace(10) == ClearValueSpace::DisplayReferred &&
              dxr::MetalClearValueSpace(30) == ClearValueSpace::DisplayReferred,
          "the Metal *Unorm codes store verbatim");

    // --- THE CROSS-API NEGATIVES. ---
    //
    // color_policy.h's IsSrgbColorFormat() is a UNION of every API's codes. It
    // is right where it is used (a session enumerates one API's codes) and
    // WRONG as a per-target predicate, because the codes collide. Each pair
    // below is one place a shared table would silently mis-convert a clear;
    // together they are the reason these predicates are API-scoped, and they
    // are what fails if anyone "simplifies" them back into one table.
    CHECK(dxr::IsSrgbColorFormat(91) && dxr::VulkanClearValueSpace(91) != ClearValueSpace::SceneLinear,
          "91: DXGI B8G8R8A8_UNORM_SRGB, but VK_FORMAT_R16G16B16A16_UNORM — must not convert as VK");
    CHECK(dxr::DxgiClearValueSpace(91) == ClearValueSpace::SceneLinear,
          "91 as DXGI really is sRGB — the collision is real, not a typo in the table");
    CHECK(dxr::IsSrgbColorFormat(71) && dxr::VulkanClearValueSpace(71) != ClearValueSpace::SceneLinear,
          "71: Metal RGBA8Unorm_sRGB, but VK_FORMAT_R16_SNORM — must not convert as VK");
    CHECK(dxr::MetalClearValueSpace(71) == ClearValueSpace::SceneLinear,
          "71 as Metal really is sRGB");
    CHECK(dxr::IsSrgbColorFormat(81) && dxr::VulkanClearValueSpace(81) != ClearValueSpace::SceneLinear,
          "81: Metal BGRA8Unorm_sRGB, but VK_FORMAT_R16G16_UINT — must not convert as VK");
    CHECK(dxr::IsUnormColorFormat(87) && dxr::VulkanClearValueSpace(87) == ClearValueSpace::Unknown,
          "87: DXGI B8G8R8A8_UNORM, but VK_FORMAT_R16G16B16_SSCALED — not a VK clear target");
    CHECK(dxr::IsUnormColorFormat(28) && dxr::VulkanClearValueSpace(28) == ClearValueSpace::Unknown,
          "28: DXGI R8G8B8A8_UNORM, but VK_FORMAT_R8G8B8_SINT — not a VK clear target");
    // The one code that collides harmlessly, pinned so nobody "fixes" it.
    CHECK(dxr::VulkanClearValueSpace(29) == ClearValueSpace::SceneLinear &&
              dxr::DxgiClearValueSpace(29) == ClearValueSpace::SceneLinear,
          "29 is sRGB under BOTH (VK R8G8B8_SRGB / DXGI R8G8B8A8_UNORM_SRGB) — a benign collision");
    // Metal 70/80 vs VK 70/80: VK_FORMAT_R16_UNORM / R16G16_SSCALED.
    CHECK(dxr::VulkanClearValueSpace(70) == ClearValueSpace::Unknown &&
              dxr::VulkanClearValueSpace(80) == ClearValueSpace::Unknown,
          "Metal's UNORM codes are not VK 8-bit codes");

    // --- Non-8-bit and unrecognised codes decline to guess. ---
    CHECK(dxr::VulkanClearValueSpace(97) == ClearValueSpace::Unknown,
          "VK_FORMAT_R16G16B16A16_SFLOAT: applies no transfer function, but what its CONTENT "
          "is in is the caller's call — say Unknown rather than answer DisplayReferred");
    CHECK(dxr::VulkanClearValueSpace(0) == ClearValueSpace::Unknown &&
              dxr::DxgiClearValueSpace(12345) == ClearValueSpace::Unknown &&
              dxr::MetalClearValueSpace(-1) == ClearValueSpace::Unknown,
          "unrecognised codes are Unknown on every API");

    // --- THE BUG REPORT, AS A TEST. ---
    //
    // A navy background authored 13,13,64 and written UNCONVERTED into an
    // `_SRGB` target measured 63,63,137 on a panel (#1644). Both directions:
    // the unconverted write reproduces the regression, and the helper's
    // conversion round-trips back to the authored bytes.
    {
        const float navy[4] = {13.0f / 255.0f, 13.0f / 255.0f, 64.0f / 255.0f, 1.0f};

        // Unconverted into an _SRGB target: the hardware encodes on write.
        // 13 lands at 63.8 — a truncating reader sees 63, a rounding one 64;
        // the reported 63 is reproduced either way. 64 -> 137 is exact.
        const int rBad = encoded_u8(navy[0]);
        const int bBad = encoded_u8(navy[2]);
        CHECK(rBad >= 63 && rBad <= 64, "authored 13 written raw into _SRGB reads back as 63-64");
        CHECK(bBad == 137, "authored 64 written raw into _SRGB reads back as exactly 137");

        // With the helper: convert first, let the target encode, get the
        // authored bytes back. This is the whole point of the change.
        float fixed[4];
        const ClearValueSpace applied =
            dxr::ApplyClearValueSpace(ClearValueSpace::SceneLinear, navy, fixed);
        CHECK(applied == ClearValueSpace::SceneLinear, "ApplyClearValueSpace reports what it did");
        CHECK(encoded_u8(fixed[0]) == 13, "13 -> scene-linear -> encoded on write -> 13");
        CHECK(encoded_u8(fixed[1]) == 13, "13 -> scene-linear -> encoded on write -> 13");
        CHECK(encoded_u8(fixed[2]) == 64, "64 -> scene-linear -> encoded on write -> 64");
        CHECK(fixed[0] < navy[0], "the converted clear really is darker before the encode");

        // On a verbatim target the SAME authored value must pass through
        // untouched — this is the case the old process-wide flag got wrong,
        // darkening a UNORM target it was handed.
        float verbatim[4];
        dxr::ApplyClearValueSpace(ClearValueSpace::DisplayReferred, navy, verbatim);
        CHECK(verbatim[0] == navy[0] && verbatim[1] == navy[1] && verbatim[2] == navy[2],
              "a display-referred target gets the authored value unchanged");
    }

    // --- Alpha is never converted, with a value that WOULD move. ---
    {
        const float half[4] = {0.5f, 0.5f, 0.5f, 0.5f};
        float out[4];
        dxr::ApplyClearValueSpace(ClearValueSpace::SceneLinear, half, out);
        CHECK(std::fabs(out[3] - 0.5f) < 1e-6f, "alpha is linear in both spaces — never converted");
        CHECK(std::fabs(out[0] - 0.5f) > 0.05f, "...and RGB at the same value DID move");
    }

    // --- Unknown copies through unconverted, and says so. ---
    {
        const float in[4] = {0.05f, 0.05f, 0.25f, 1.0f};
        float out[4] = {9, 9, 9, 9};
        const ClearValueSpace applied = dxr::ApplyClearValueSpace(ClearValueSpace::Unknown, in, out);
        CHECK(applied == ClearValueSpace::Unknown, "Unknown is returned, not silently swallowed");
        CHECK(out[0] == in[0] && out[1] == in[1] && out[2] == in[2] && out[3] == in[3],
              "Unknown reproduces today's shipped bytes exactly — never a new regression");
    }

    // --- Output may alias input (call sites clear in place). ---
    {
        float c[4] = {0.5f, 0.25f, 0.125f, 1.0f};
        const float before0 = c[0];
        dxr::ApplyClearValueSpace(ClearValueSpace::SceneLinear, c, c);
        CHECK(c[0] < before0 && c[3] == 1.0f, "in-place conversion is safe");
    }

    // --- The OpenGL truth table: format alone is NOT the answer. ---
    {
        auto st = [](int encoding, bool toggle, bool queryable) {
            dxr::GlDrawBufferState s;
            s.colorEncoding = encoding;
            s.framebufferSrgbEnabled = toggle;
            s.srgbQueryable = queryable;
            return s;
        };
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlSrgb, true, true)) == ClearValueSpace::SceneLinear,
              "GL: sRGB attachment + GL_FRAMEBUFFER_SRGB enabled -> encodes on write");
        // The case the in-tree GL apps are actually in today: an _SRGB
        // swapchain with the toggle never enabled, so nothing encodes and the
        // authored bytes are correct. A format-only rule would convert here
        // and darken them.
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlSrgb, false, true)) == ClearValueSpace::DisplayReferred,
              "GL: sRGB attachment with the toggle OFF encodes nothing");
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlLinear, true, true)) == ClearValueSpace::DisplayReferred,
              "GL: GL_LINEAR means NO encoding applied, whatever the toggle says");
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlLinear, false, true)) == ClearValueSpace::DisplayReferred,
              "GL: plain attachment, toggle off");
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlSrgb, true, false)) == ClearValueSpace::Unknown,
              "GL: no queryable sRGB write control (GLES 2 / pre-3.0) -> Unknown, never a guess");
        CHECK(dxr::GlClearValueSpace(st(dxr::kGlColorEncodingUnknown, true, true)) ==
                  ClearValueSpace::Unknown,
              "GL: the encoding query failed -> Unknown");
        CHECK(dxr::GlClearValueSpace(dxr::GlDrawBufferState{}) == ClearValueSpace::Unknown,
              "GL: a default-constructed state is Unknown, so a missed query cannot read as UNORM");
        // A null entry point must not be called, and must degrade to Unknown.
        CHECK(dxr::GlClearValueSpace(dxr::GlQueryDrawBufferState(nullptr, nullptr)) ==
                  ClearValueSpace::Unknown,
              "GL: no entry points (no loader / no context) -> Unknown, no GL call issued");
    }

    // --- The one-shot warning really is one-shot. ---
    CHECK(dxr::ReportUnknownClearTarget("smoke-test", 424242),
          "an unclassified target warns the first time");
    CHECK(!dxr::ReportUnknownClearTarget("smoke-test", 424242),
          "...and never again — a clear runs per view per frame");
    CHECK(dxr::ReportUnknownClearTarget("smoke-test-other", 424242),
          "de-duplication is per (api, code), not per code");

    CHECK(std::strcmp(dxr::ClearValueSpaceName(ClearValueSpace::SceneLinear), "scene-linear") == 0,
          "ClearValueSpaceName is usable in a log line");
}

static void test_color_policy()
{
    using dxr::ColorEncodingPreference;

    // --- Format classification and the sibling map. ---
    CHECK(dxr::IsSrgbColorFormat(29), "DXGI R8G8B8A8_UNORM_SRGB is sRGB");
    CHECK(dxr::IsSrgbColorFormat(91), "DXGI B8G8R8A8_UNORM_SRGB is sRGB");
    CHECK(dxr::IsSrgbColorFormat(43) && dxr::IsSrgbColorFormat(50), "VK sRGB codes");
    CHECK(dxr::IsSrgbColorFormat(0x8C43), "GL_SRGB8_ALPHA8 is sRGB");
    CHECK(!dxr::IsSrgbColorFormat(28) && !dxr::IsSrgbColorFormat(87), "DXGI UNORM codes are not sRGB");
    CHECK(dxr::IsUnormColorFormat(28) && dxr::IsUnormColorFormat(0x8058), "UNORM codes classify");

    // IsSrgbColorFormat() is the rule a Vulkan consumer applies to pick its
    // INTERNAL color-target format when it blits into the swapchain (the
    // pair (internal, swapchain) is what encodes, or does not). So the four
    // VK codes in play, both ways, plus one DXGI / GL / Metal pair each way.
    CHECK(dxr::IsSrgbColorFormat(43), "VK_FORMAT_R8G8B8A8_SRGB is sRGB");
    CHECK(dxr::IsSrgbColorFormat(50), "VK_FORMAT_B8G8R8A8_SRGB is sRGB");
    CHECK(dxr::IsSrgbColorFormat(57), "VK_FORMAT_A8B8G8R8_SRGB_PACK32 is sRGB");
    CHECK(!dxr::IsSrgbColorFormat(37), "VK_FORMAT_R8G8B8A8_UNORM is not sRGB");
    CHECK(!dxr::IsSrgbColorFormat(44), "VK_FORMAT_B8G8R8A8_UNORM is not sRGB");
    CHECK(!dxr::IsSrgbColorFormat(51), "VK_FORMAT_A8B8G8R8_UNORM_PACK32 is not sRGB");
    CHECK(dxr::IsSrgbColorFormat(29) && !dxr::IsSrgbColorFormat(28), "DXGI R8G8B8A8 both ways");
    CHECK(dxr::IsSrgbColorFormat(0x8C43) && !dxr::IsSrgbColorFormat(0x8058), "GL RGBA8 both ways");
    CHECK(dxr::IsSrgbColorFormat(71) && !dxr::IsSrgbColorFormat(70), "Metal RGBA8Unorm both ways");
    CHECK(!dxr::IsSrgbColorFormat(0) && !dxr::IsSrgbColorFormat(12345),
          "an unknown format is not sRGB — the blit pairing rule then picks UNORM");
    // The pairing rule itself, as a Vulkan consumer would write it.
    {
        auto internalFormat = [](int64_t swapchainFormat) {
            return dxr::IsSrgbColorFormat(swapchainFormat) ? 43 /* VK R8G8B8A8_SRGB */
                                                           : 37 /* VK R8G8B8A8_UNORM */;
        };
        CHECK(internalFormat(43) == 43 && internalFormat(50) == 43,
              "an sRGB swapchain takes an sRGB internal target (identity round-trip)");
        CHECK(internalFormat(37) == 37 && internalFormat(44) == 37,
              "a UNORM swapchain takes a UNORM internal target (raw byte copy)");
    }
    CHECK(dxr::SrgbSiblingOf(28) == 29 && dxr::SrgbSiblingOf(87) == 91, "DXGI siblings");
    CHECK(dxr::SrgbSiblingOf(37) == 43 && dxr::SrgbSiblingOf(44) == 50, "VK siblings");
    CHECK(dxr::SrgbSiblingOf(0x8058) == 0x8C43, "GL sibling");
    CHECK(dxr::SrgbSiblingOf(12345) == 0, "an unknown format has no sibling");
    CHECK(dxr::UnormSiblingOf(91) == 87, "the sibling map is symmetric");

    // --- Env parsing. ---
    CHECK(dxr::ColorEncodingPreferenceFromEnv(nullptr) == ColorEncodingPreference::HonestSrgb,
          "unset means honest sRGB — the new default");
    CHECK(dxr::ColorEncodingPreferenceFromEnv("") == ColorEncodingPreference::HonestSrgb,
          "empty means honest sRGB");
    CHECK(dxr::ColorEncodingPreferenceFromEnv("SRGB") == ColorEncodingPreference::ForceSrgb,
          "srgb is case-insensitive");
    CHECK(dxr::ColorEncodingPreferenceFromEnv("Unorm") == ColorEncodingPreference::ForceUnorm,
          "unorm is case-insensitive");
    CHECK(dxr::ColorEncodingPreferenceFromEnv("nonsense") == ColorEncodingPreference::HonestSrgb,
          "an unrecognised value falls back to the default, never to UNORM");

    // --- The default: the sibling of formats[0], not merely 'some sRGB'. ---
    {
        // A BGRA-preferring runtime (what the D3D11 compositor advertises).
        const std::vector<int64_t> formats = {87, 28, 91, 29};
        dxr::ColorFormatChoice c =
            dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::HonestSrgb);
        CHECK(c.format == 91, "default takes B8G8R8A8_UNORM_SRGB — formats[0]'s own sibling");
        CHECK(c.isSrgb && !c.fellBack, "a satisfied default is not a fallback");

        c = dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::ForceUnorm);
        CHECK(c.format == 87 && !c.isSrgb && !c.fellBack,
              "=unorm keeps the runtime's preferred UNORM format (the A/B leg)");

        c = dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::ForceSrgb);
        CHECK(c.format == 91, "=srgb agrees with the default when both can be satisfied");
    }

    // --- formats[0] already sRGB: taken as-is, no re-derivation. ---
    {
        const std::vector<int64_t> formats = {29, 28};
        dxr::ColorFormatChoice c =
            dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::HonestSrgb);
        CHECK(c.format == 29 && c.isSrgb, "an already-sRGB formats[0] is kept");
        c = dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::ForceUnorm);
        CHECK(c.format == 28 && !c.isSrgb, "=unorm still finds the UNORM sibling");
    }

    // --- No sibling advertised, but another sRGB format is. ---
    {
        const std::vector<int64_t> formats = {87, 29};
        dxr::ColorFormatChoice c =
            dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::HonestSrgb);
        CHECK(c.format == 29 && c.isSrgb && !c.fellBack,
              "with no sibling, the first advertised sRGB format is taken");
    }

    // --- No sRGB format at all: exactly today's behaviour, flagged. ---
    {
        const std::vector<int64_t> formats = {87, 28};
        dxr::ColorFormatChoice c =
            dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::HonestSrgb);
        CHECK(c.format == 87, "no sRGB advertised -> formats[0], byte-for-byte as before");
        CHECK(!c.isSrgb && c.fellBack, "and the fallback is reported so the caller can warn");
    }

    // --- Empty list: no crash, no format. ---
    {
        const std::vector<int64_t> formats;
        dxr::ColorFormatChoice c =
            dxr::ChooseColorSwapchainFormat(formats, ColorEncodingPreference::HonestSrgb);
        CHECK(c.format == 0, "an empty format list yields 0, not formats[0]");
    }

    // --- The transfer functions round-trip, and match the #1589 oracle values. ---
    {
        CHECK(std::fabs(dxr::SceneLinearToDisplayReferred(0.0f)) < 1e-6f, "0 -> 0");
        CHECK(std::fabs(dxr::SceneLinearToDisplayReferred(1.0f) - 1.0f) < 1e-6f, "1 -> 1");
        // #1589 §5.1: L=0.5 -> 188/255, L=0.2 -> 124/255.
        CHECK(std::lround(dxr::SceneLinearToDisplayReferred(0.5f) * 255.0f) == 188,
              "sRGB OETF(0.5) == 188/255");
        CHECK(std::lround(dxr::SceneLinearToDisplayReferred(0.2f) * 255.0f) == 124,
              "sRGB OETF(0.2) == 124/255");
        for (float v = 0.0f; v <= 1.0f; v += 0.05f) {
            float rt = dxr::SceneLinearToDisplayReferred(dxr::DisplayReferredToSceneLinear(v));
            CHECK(std::fabs(rt - v) < 1e-4f, "decode then encode is the identity");
        }
    }

    // --- The renderer's scene-linear decision follows the noted format. ---
    {
        // DXR_TRUE_LINEAR is an explicit override, so these assertions only
        // hold when it is absent from the harness's own environment.
        const char* forced = std::getenv("DXR_TRUE_LINEAR");
        const bool overridden = forced != nullptr && *forced != '\0';

        // Before any note: nothing is known, so no gratuitous linearisation.
        CHECK(!dxr::ColorSwapchainIsSrgb(), "no format noted yet");
        if (!overridden) {
            CHECK(!dxr::RenderSceneLinear(),
                  "with no format and no override, shaders write authored bytes");
        }

        // Sticky: the projection swapchain is the authority.
        dxr::NoteColorSwapchainFormat(91);
        CHECK(dxr::ColorSwapchainIsSrgb(), "an _SRGB swapchain was noted");
        if (!overridden) {
            CHECK(dxr::RenderSceneLinear(),
                  "an _SRGB swapchain drives DXR_LINEARIZE on, with no env var");
        }
        dxr::NoteColorSwapchainFormat(28);
        CHECK(dxr::ColorSwapchainIsSrgb(), "a later quad/zone swapchain must not overwrite the first note");
    }
}

// ADR-044 §7 / INV-4.6: window-space (HUD / toast / Local2D) swapchains carry
// display-referred R8G8B8A8 bytes moved in by a raw copy, so the honest format
// is the R8G8B8A8 `_SRGB` sibling — and the family must never follow
// formats[0]'s channel order (the copy is family-bound).
static void test_window_space_format_policy()
{
    using dxr::ColorEncodingPreference;
    const ColorEncodingPreference kDefault = ColorEncodingPreference::HonestSrgb;

    // The four lists the runtime actually advertises (ADR-044 §1), in order.
    const std::vector<int64_t> d3d = {28, 29, 87, 91, 10, 11};           // D3D11 / D3D12
    const std::vector<int64_t> vk = {44, 50, 37, 43, 97, 91, 64};        // vk_native
    const std::vector<int64_t> gl = {0x8058, 0x8C43, 0x881A, 0x8814};    // GL
    const std::vector<int64_t> mtl = {70, 71, 80, 81, 115, 90};          // Metal

    dxr::ColorFormatChoice c = dxr::ChooseWindowSpaceSwapchainFormat(d3d, kDefault);
    CHECK(c.format == 29 && c.isSrgb && !c.fellBack, "D3D window-space -> R8G8B8A8_UNORM_SRGB (29)");
    c = dxr::ChooseWindowSpaceSwapchainFormat(vk, kDefault);
    CHECK(c.format == 43 && c.isSrgb && !c.fellBack,
          "VK window-space -> R8G8B8A8_SRGB (43), NOT formats[0]'s BGRA sibling (50)");
    c = dxr::ChooseWindowSpaceSwapchainFormat(gl, kDefault);
    CHECK(c.format == 0x8C43 && c.isSrgb, "GL window-space -> GL_SRGB8_ALPHA8");
    c = dxr::ChooseWindowSpaceSwapchainFormat(mtl, kDefault);
    CHECK(c.format == 71 && c.isSrgb, "Metal window-space -> RGBA8Unorm_sRGB (71)");

    // Same typeless family both ways: the raw copy the HUD path relies on
    // stays legal (28 <-> 29, 37 <-> 43, RGBA8 <-> SRGB8_ALPHA8, 70 <-> 71).
    CHECK(dxr::UnormSiblingOf(29) == 28 && dxr::UnormSiblingOf(43) == 37 &&
              dxr::UnormSiblingOf(0x8C43) == 0x8058 && dxr::UnormSiblingOf(71) == 70,
          "every window-space sRGB pick is the R8G8B8A8 UNORM code's own sibling");

    // =srgb agrees with the default; =unorm is exactly the pre-v2.27.0 choice.
    c = dxr::ChooseWindowSpaceSwapchainFormat(vk, ColorEncodingPreference::ForceSrgb);
    CHECK(c.format == 43, "=srgb agrees with the default");
    c = dxr::ChooseWindowSpaceSwapchainFormat(d3d, ColorEncodingPreference::ForceUnorm);
    CHECK(c.format == 28 && !c.isSrgb && !c.fellBack, "=unorm -> DXGI R8G8B8A8_UNORM (old behaviour)");
    c = dxr::ChooseWindowSpaceSwapchainFormat(vk, ColorEncodingPreference::ForceUnorm);
    CHECK(c.format == 37 && !c.isSrgb, "=unorm -> VK R8G8B8A8_UNORM, not formats[0] (44)");
    c = dxr::ChooseWindowSpaceSwapchainFormat(gl, ColorEncodingPreference::ForceUnorm);
    CHECK(c.format == 0x8058, "=unorm -> GL_RGBA8");
    c = dxr::ChooseWindowSpaceSwapchainFormat(mtl, ColorEncodingPreference::ForceUnorm);
    CHECK(c.format == 70, "=unorm -> Metal RGBA8Unorm");

    // A runtime without the sibling: the UNORM code, flagged so the caller warns.
    c = dxr::ChooseWindowSpaceSwapchainFormat({87, 28}, kDefault);
    CHECK(c.format == 28 && !c.isSrgb && c.fellBack, "no 29 advertised -> 28, reported as a fallback");

    // The sRGB code alone is not enough: it must come WITH its UNORM sibling,
    // so a colliding code from another API (VK_FORMAT_R8G8B8_SRGB = 29) is
    // never mistaken for DXGI R8G8B8A8_UNORM_SRGB.
    c = dxr::ChooseWindowSpaceSwapchainFormat({44, 50, 37, 29}, kDefault);
    CHECK(c.format == 37 && c.fellBack, "a lone colliding 29 on a VK list is not taken");

    // Nothing in the family: formats[0], flagged. Empty: 0.
    c = dxr::ChooseWindowSpaceSwapchainFormat({87, 91}, kDefault);
    CHECK(c.format == 87 && c.fellBack, "no R8G8B8A8 at all -> formats[0], flagged");
    c = dxr::ChooseWindowSpaceSwapchainFormat({}, kDefault);
    CHECK(c.format == 0, "an empty list yields 0");

    // Choosing a window-space format must not touch the projection note that
    // drives RenderSceneLinear() (the chooser is pure).
    const bool before = dxr::ColorSwapchainIsSrgb();
    (void)dxr::ChooseWindowSpaceSwapchainFormat(d3d, kDefault);
    CHECK(dxr::ColorSwapchainIsSrgb() == before, "window-space choice leaves the projection note alone");
}

int main()
{
    test_capture_numbering();
    test_mip_chain();
    test_auto_fit();
    test_panel_px_from_view();
    test_fit_transition();
    test_auto_fit_canvas();
    test_view_params_defaults();
    test_window_space_hud_types();
    test_mode_switch();
    test_mode_table();
    test_mode_table_changed_event();
    test_size_from_worst_case();
    test_rig_math();
    test_rig_reconverge();
    test_clip_policy();
    test_content_bounds();
    test_content_mask();
    test_color_policy();
    test_window_space_format_policy();
    test_clear_policy();
#ifdef _WIN32
    test_input_state_defaults();
    test_session_manager_defaults();
    test_session_apply_mode_table();
    test_session_table_changed_defaults();
    test_mode_hud_text();
    test_endframe_frame_end_next_signature();
#endif
#ifdef __APPLE__
    test_macos_hud_rasterize();
    test_stb_symbols_link();
#endif

    if (g_failures != 0) {
        std::fprintf(stderr, "displayxr_common_smoke: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("displayxr_common_smoke: all checks passed\n");
    return 0;
}
