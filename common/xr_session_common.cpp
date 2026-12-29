// Copyright 2025, The DisplayXR Project and its contributors
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Common OpenXR session management - shared implementations
 */

#include "xr_session_common.h"
#include "color_policy.h" // the one place the sRGB-vs-UNORM decision is made
#include "display3d_view.h"
#include "headset_view.h" // HeadsetAtlasSize
#include "input_handler.h" // InputState — consumed by XrSessionUpdateModeSwitch
#include "logging.h"
#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdlib>
// #include <chrono>  // [Commented out — was only used for convergence plane logging throttle]

using namespace DirectX;

// ADR-021 / #1589. DEFAULT = honest sRGB: with DXR_SWAPCHAIN_ENCODING unset we
// now ask for the `_SRGB` sibling of the runtime's preferred format whenever the
// runtime advertises one, and the renderer emits scene-linear so the swapchain's
// own RTV encodes on write. The bytes reaching the runtime are IDENTICAL to the
// old encoded-into-UNORM default — but they are now *declared* correctly, which
// is what makes the app correct on today's pass-through runtime AND on the
// format-honest runtime (#1589), where a UNORM swapchain will mean "linear".
//
//   DXR_SWAPCHAIN_ENCODING=srgb  → force an advertised *_SRGB format (same as
//       the default; kept so the matrix can name the cell explicitly).
//   DXR_SWAPCHAIN_ENCODING=unorm → force a plain UNORM format. The A/B escape
//       hatch and the old default: the app writes its bytes raw
//       (encoded-into-UNORM), or — with DXR_TRUE_LINEAR=1 — linear radiance
//       into UNORM, the matrix's true-linear cell.
//   unset → honest sRGB, falling back to formats[0] when the runtime advertises
//       no *_SRGB format at all (then the bytes stay exactly as before).
//
// The rule itself lives in color_policy.{h,cpp} so it is device-free,
// platform-neutral and unit-tested; this wrapper owns only the log line and the
// hand-off to the renderer via dxr::NoteColorSwapchainFormat().
static int64_t
SelectColorSwapchainFormat(const std::vector<int64_t>& formats, const char* what)
{
    const char* enc = getenv("DXR_SWAPCHAIN_ENCODING");
    const dxr::ColorEncodingPreference pref = dxr::ColorEncodingPreferenceFromEnv(enc);
    const dxr::ColorFormatChoice choice = dxr::ChooseColorSwapchainFormat(formats, pref);

    if (enc != nullptr && *enc != '\0' && pref == dxr::ColorEncodingPreference::HonestSrgb) {
        LOG_WARN("DXR_SWAPCHAIN_ENCODING='%s' unrecognized (use srgb|unorm); using the default (honest sRGB)", enc);
    }
    if (choice.format == 0) {
        LOG_ERROR("%s: the runtime advertised no swapchain formats", what);
        return 0;
    }
    if (choice.fellBack) {
        if (pref == dxr::ColorEncodingPreference::ForceUnorm) {
            LOG_WARN("%s: DXR_SWAPCHAIN_ENCODING=unorm but no known UNORM format advertised; using formats[0] %lld (0x%llX)",
                     what, choice.format, choice.format);
        } else {
            // Not a failure — an older/minimal runtime simply has no sRGB
            // sibling to offer. Bytes stay exactly as they were.
            LOG_WARN("%s: no *_SRGB format advertised — falling back to formats[0] %lld (0x%llX); "
                     "the app keeps writing display-referred bytes into a non-sRGB swapchain",
                     what, choice.format, choice.format);
        }
    } else {
        LOG_INFO("%s: selected %s format %lld (0x%llX)%s",
                 what, choice.isSrgb ? "honest _SRGB" : "UNORM",
                 choice.format, choice.format,
                 pref == dxr::ColorEncodingPreference::HonestSrgb ? " (default)" : " (DXR_SWAPCHAIN_ENCODING)");
    }
    // First non-zero note wins — the projection swapchain is the authority for
    // whether the app's shaders must emit scene-linear (dxr::RenderSceneLinear).
    dxr::NoteColorSwapchainFormat(choice.format);
    return choice.format;
}

// Pick the environment blend mode to submit at xrEndFrame.
//
// DisplayXR advertises both OPAQUE and ALPHA_BLEND through
// xrEnumerateEnvironmentBlendModes when the runtime can deliver alpha-correct
// output (standalone via XR_DXR_win32_window_binding.transparentBackgroundEnabled
// on D3D11/D3D12/VK, or workspace via the projection-layer source-alpha bit).
// Apps that want their alpha honored should submit ALPHA_BLEND; apps that
// don't (or runtimes that only advertise OPAQUE) get OPAQUE.
//
// Lazy: enumerates once on first call, caches on the session-manager struct.
static XrEnvironmentBlendMode SelectEnvBlendMode(XrSessionManager& xr) {
    static const bool transparency_wanted = []() {
        const char *e = getenv("DISPLAYXR_TRANSPARENT_BG");
        return e != nullptr && *e != '\0' && *e != '0';
    }();
    if (!transparency_wanted) {
        return XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    }
    if (xr.envBlendModeCount == 0 && xr.instance != XR_NULL_HANDLE && xr.systemId != XR_NULL_SYSTEM_ID) {
        uint32_t count = 0;
        XrResult r = xrEnumerateEnvironmentBlendModes(
            xr.instance, xr.systemId, xr.viewConfigType,
            (uint32_t)(sizeof(xr.envBlendModes) / sizeof(xr.envBlendModes[0])),
            &count, xr.envBlendModes);
        if (XR_SUCCEEDED(r)) {
            xr.envBlendModeCount = count;
            for (uint32_t i = 0; i < count; i++) {
                if (xr.envBlendModes[i] == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) {
                    xr.runtimeSupportsAlphaBlend = true;
                    LOG_INFO("Runtime advertises XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND — submitting it at xrEndFrame");
                    break;
                }
            }
            if (!xr.runtimeSupportsAlphaBlend) {
                LOG_WARN("DISPLAYXR_TRANSPARENT_BG=1 but runtime does not advertise ALPHA_BLEND — submitting OPAQUE");
            }
        }
    }
    return xr.runtimeSupportsAlphaBlend ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND
                                        : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
}

// Helper macro for XR error checking with logging
#define XR_CHECK(call) \
    do { \
        XrResult result = (call); \
        if (XR_FAILED(result)) { \
            LogXrResult(#call, result); \
            return false; \
        } \
    } while (0)

#define XR_CHECK_LOG(call) \
    do { \
        XrResult result = (call); \
        LogXrResult(#call, result); \
        if (XR_FAILED(result)) { \
            return false; \
        } \
    } while (0)

static XMMATRIX XrPoseToViewMatrix(const XrPosef& pose) {
    // Convert XR pose to view matrix
    XMVECTOR orientation = XMVectorSet(pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w);
    XMVECTOR position = XMVectorSet(pose.position.x, pose.position.y, pose.position.z, 1.0f);

    // Create rotation matrix from quaternion and invert for view
    XMMATRIX rotation = XMMatrixRotationQuaternion(orientation);
    rotation = XMMatrixTranspose(rotation); // Invert rotation

    // Create translation and apply inverted rotation
    XMMATRIX translation = XMMatrixTranslation(-pose.position.x, -pose.position.y, -pose.position.z);

    return translation * rotation;
}

static XMMATRIX XrFovToProjectionMatrix(const XrFovf& fov, float nearZ, float farZ) {
    // Create asymmetric projection matrix from FOV angles
    float left = nearZ * tanf(fov.angleLeft);
    float right = nearZ * tanf(fov.angleRight);
    float top = nearZ * tanf(fov.angleUp);
    float bottom = nearZ * tanf(fov.angleDown);

    float width = right - left;
    float height = top - bottom;

    XMMATRIX proj = XMMatrixIdentity();
    proj.r[0] = XMVectorSet(2.0f * nearZ / width, 0, 0, 0);
    proj.r[1] = XMVectorSet(0, 2.0f * nearZ / height, 0, 0);
    proj.r[2] = XMVectorSet((right + left) / width, (top + bottom) / height, -(farZ + nearZ) / (farZ - nearZ), -1);
    proj.r[3] = XMVectorSet(0, 0, -2.0f * farZ * nearZ / (farZ - nearZ), 0);

    return proj;
}

XMMATRIX ComputeKooimaProjection(
    const XrVector3f& eyePos,
    float screenWidthM, float screenHeightM,
    float nearZ, float farZ)
{
    // Delegate to canonical display3d_view library (column-major output).
    // The old code stored columns in XMMATRIX r[] (OpenGL convention),
    // so we load column-major directly: r[i] = column i.
    float m[16];
    display3d_compute_projection(eyePos, screenWidthM, screenHeightM, nearZ, farZ, m);

    XMMATRIX proj;
    proj.r[0] = XMVectorSet(m[0],  m[1],  m[2],  m[3]);
    proj.r[1] = XMVectorSet(m[4],  m[5],  m[6],  m[7]);
    proj.r[2] = XMVectorSet(m[8],  m[9],  m[10], m[11]);
    proj.r[3] = XMVectorSet(m[12], m[13], m[14], m[15]);

    return proj;
}

XrFovf ComputeKooimaFov(
    const XrVector3f& eyePos,
    float screenWidthM, float screenHeightM)
{
    return display3d_compute_fov(eyePos, screenWidthM, screenHeightM);
}

bool CreateSpaces(XrSessionManager& xr, XrReferenceSpaceType worldSpaceType) {
    LOG_INFO("Creating reference spaces...");

    // Create the app's world reference space (LOCAL by default; STAGE for
    // legacy-style apps that author content at standing height - see the
    // header). Stored in xr.localSpace whichever type it is.
    const char* worldName = worldSpaceType == XR_REFERENCE_SPACE_TYPE_STAGE ? "STAGE"
                          : worldSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL ? "LOCAL"
                          : "reference";
    LOG_INFO("Creating %s reference space (app world)...", worldName);
    XrReferenceSpaceCreateInfo localSpaceInfo = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    localSpaceInfo.referenceSpaceType = worldSpaceType;
    localSpaceInfo.poseInReferenceSpace.orientation = {0, 0, 0, 1};
    localSpaceInfo.poseInReferenceSpace.position = {0, 0, 0};

    XR_CHECK_LOG(xrCreateReferenceSpace(xr.session, &localSpaceInfo, &xr.localSpace));
    LOG_INFO("%s space created (xr.localSpace): 0x%p", worldName, (void*)xr.localSpace);

    // Create VIEW reference space
    LOG_INFO("Creating VIEW reference space...");
    XrReferenceSpaceCreateInfo viewSpaceInfo = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    viewSpaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    viewSpaceInfo.poseInReferenceSpace.orientation = {0, 0, 0, 1};
    viewSpaceInfo.poseInReferenceSpace.position = {0, 0, 0};

    XR_CHECK_LOG(xrCreateReferenceSpace(xr.session, &viewSpaceInfo, &xr.viewSpace));
    LOG_INFO("VIEW space created: 0x%p", (void*)xr.viewSpace);

    LOG_INFO("Reference spaces created successfully");
    return true;
}

bool CreateSwapchain(XrSessionManager& xr, uint32_t arraySize) {
    if (arraySize < 1) arraySize = 1;
    const bool layered = arraySize > 1;
    LOG_INFO("Creating single swapchain (%s, arraySize=%u)...",
             layered ? "LAYERED/array" : "tiled", arraySize);

    // Query supported swapchain formats
    LOG_INFO("Enumerating swapchain formats...");
    uint32_t formatCount = 0;
    XR_CHECK_LOG(xrEnumerateSwapchainFormats(xr.session, 0, &formatCount, nullptr));
    LOG_INFO("Found %u swapchain formats", formatCount);

    std::vector<int64_t> formats(formatCount);
    XR_CHECK(xrEnumerateSwapchainFormats(xr.session, formatCount, &formatCount, formats.data()));

    // Log available formats
    LOG_INFO("Available swapchain formats:");
    for (uint32_t i = 0; i < formatCount; i++) {
        LOG_DEBUG("  Format[%u]: %lld (0x%llX)", i, formats[i], formats[i]);
    }

    // ADR-021 / #1589: honest sRGB by default; DXR_SWAPCHAIN_ENCODING=unorm to A/B.
    int64_t selectedFormat = SelectColorSwapchainFormat(formats, "Color swapchain");
    if (selectedFormat == 0) {
        return false;
    }

    const auto& view = xr.configViews[0];

    // Size the swapchain at init from the largest atlas any rendering mode
    // could produce when the app is running full-screen — atlas dims per mode
    // are (cols × scaleX × displayPixelW) × (rows × scaleY × displayPixelH).
    // For sim_display and Leia SR this collapses to the panel resolution
    // (max(cols × scaleX) ≤ 1 across all their advertised modes). The atlas
    // the app actually writes per frame is smaller — driven by the live
    // window size — but the swapchain has to accommodate full-screen so the
    // app can resize / fullscreen at any time without reallocating. Falls
    // back to recommended × (2,1) if display info is unavailable.
    //
    // display_info v27 (ADR-066 C1): the enumerate shows two slots, not the
    // display driver's full declared list, and slot 1 can be remapped live to
    // another entry (XrEventDataRenderingModeTableChangedDXR). The runtime
    // sizes its own envelope over the full list, but v27 exposes no
    // app-visible worst case: recommendedImageRect is the panel x the
    // SMALLEST scale over the list, maxImageRect is max(compositor per-view
    // max, panel). So the floor below (the panel itself) is what covers a
    // later-selected entry; any entry with tileColumns x viewScaleX > 1 (or
    // rows x scaleY > 1) outside the start-up slots would not fit. PollEvents
    // re-checks on every table change and WARNs (renderingModeTable.fits).
    // Worst-case sizing across all rendering modes. TILED: the largest atlas
    // (cols·scaleX·displayW × rows·scaleY·displayH) — one image holding all
    // views. LAYERED: the largest single per-view tile (scaleX·displayW ×
    // scaleY·displayH) — the atlas is expressed as array slices instead, so the
    // image is one view wide, not `cols` wide.
    uint32_t width, height;
    if (xr.displayPixelWidth > 0 && xr.displayPixelHeight > 0) {
        width = layered ? 0 : xr.displayPixelWidth;
        height = layered ? 0 : xr.displayPixelHeight;
        if (xr.renderingModeCount > 0) {
            uint32_t maxW = 0, maxH = 0;
            for (uint32_t i = 0; i < xr.renderingModeCount; i++) {
                const double cols = layered ? 1.0 : (double)xr.renderingModeTileColumns[i];
                const double rows = layered ? 1.0 : (double)xr.renderingModeTileRows[i];
                uint32_t aw = (uint32_t)(cols * xr.renderingModeScaleX[i] * (double)xr.displayPixelWidth);
                uint32_t ah = (uint32_t)(rows * xr.renderingModeScaleY[i] * (double)xr.displayPixelHeight);
                if (aw > maxW) maxW = aw;
                if (ah > maxH) maxH = ah;
            }
            if (maxW > width)  width  = maxW;
            if (maxH > height) height = maxH;
        }
        // LAYERED with no per-mode info: fall back to a single recommended view.
        if (width == 0)  width  = view.recommendedImageRectWidth;
        if (height == 0) height = view.recommendedImageRectHeight;
        // display_info v28 (ADR-047 Amendment 10): the table follows the
        // window to other screens and other 3D modes, so the session screen's
        // modes are not the worst case any more. Size at least at the worst
        // case the runtime states (an older runtime leaves it zero).
        if (xr.hasDisplayInfoExt && xr.instance != XR_NULL_HANDLE && xr.systemId != XR_NULL_SYSTEM_ID) {
            XrDisplayRenderingWorstCaseDXR wc = {XR_TYPE_DISPLAY_RENDERING_WORST_CASE_DXR};
            XrSystemProperties props = {XR_TYPE_SYSTEM_PROPERTIES};
            props.next = &wc;
            if (XR_SUCCEEDED(xrGetSystemProperties(xr.instance, xr.systemId, &props)) &&
                wc.maxAtlasWidthPixels > 0 && wc.maxAtlasHeightPixels > 0) {
                xr.worstAtlasWidth = wc.maxAtlasWidthPixels;
                xr.worstAtlasHeight = wc.maxAtlasHeightPixels;
                xr.worstViewWidth = wc.maxViewWidthPixels;
                xr.worstViewHeight = wc.maxViewHeightPixels;
                const uint32_t was_w = width, was_h = height;
                dxr::SizeFromWorstCase(wc, layered, width, height, &width, &height);
                LOG_INFO("Runtime worst case (display_info v28): atlas %ux%u, view %ux%u, %u views -> "
                         "swapchain %ux%u (from the session screen's modes: %ux%u)",
                         wc.maxAtlasWidthPixels, wc.maxAtlasHeightPixels, wc.maxViewWidthPixels,
                         wc.maxViewHeightPixels, wc.maxViewCount, width, height, was_w, was_h);
            }
        }
        LOG_INFO("Swapchain at max-%s %ux%u (display %ux%u, %u modes, arraySize=%u)",
                 layered ? "view" : "atlas", width, height,
                 xr.displayPixelWidth, xr.displayPixelHeight, xr.renderingModeCount, arraySize);
    } else {
        // Another vendor's runtime, a VR headset's for example. Its recommended pair
        // of views can be wider than the largest swapchain it allows.
        XrSystemProperties sysProps = {XR_TYPE_SYSTEM_PROPERTIES};
        uint32_t maxW = 0, maxH = 0;
        if (XR_SUCCEEDED(xrGetSystemProperties(xr.instance, xr.systemId, &sysProps))) {
            maxW = sysProps.graphicsProperties.maxSwapchainImageWidth;
            maxH = sysProps.graphicsProperties.maxSwapchainImageHeight;
        }
        const dxr::HeadsetAtlas atlas = dxr::HeadsetAtlasSize(view, layered ? 1u : 2u, maxW, maxH);
        width = atlas.width;
        height = atlas.height;
        LOG_INFO("Swapchain at recommended %ux%u (no display info, arraySize=%u)",
                 width, height, arraySize);
    }

    XrSwapchainCreateInfo swapchainInfo = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    // TRANSFER_DST because a consumer is allowed to *blit* into the swapchain
    // image instead of rendering into it directly, and every Vulkan consumer
    // does exactly that: it renders its scene into an internal image and ends
    // the frame with vkCmdBlitImage into the acquired swapchain image. The
    // runtime maps these bits 1:1 onto VkImageUsageFlags and adds only
    // SAMPLED + TRANSFER_SRC of its own, so without this bit the image has no
    // VK_IMAGE_USAGE_TRANSFER_DST_BIT and the validation layer fires
    // VUID-vkCmdBlitImage-dstImage-00224 (plus
    // VUID-VkImageMemoryBarrier-oldLayout-01213 for the TRANSFER_DST_OPTIMAL
    // transition) on every frame. Real drivers tolerate it; strict ones
    // (Mesa lavapipe) do not.
    //
    // Not gated on the graphics API, because the bit is a no-op everywhere
    // else: D3D11 builds its BindFlags from COLOR/DEPTH/SAMPLED/UNORDERED only
    // (any D3D11 texture is already a valid CopyResource destination — there
    // is no bind flag for it), D3D12's resource flags ignore it and its app
    // resource state is RENDER_TARGET whenever COLOR is set, and the runtime's
    // own swapchains already ask for exactly COLOR|TRANSFER_DST|SAMPLED.
    swapchainInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                               XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    swapchainInfo.format = selectedFormat;
    // The apps draw into this image, or blit into it, as a single-sample one.
    // DisplayXR recommends 1; another runtime may recommend more.
    swapchainInfo.sampleCount = xr.hasDisplayInfoExt ? view.recommendedSwapchainSampleCount : 1;
    swapchainInfo.width = width;
    swapchainInfo.height = height;
    swapchainInfo.faceCount = 1;
    swapchainInfo.arraySize = arraySize;
    swapchainInfo.mipCount = 1;

    LOG_INFO("  Size: %ux%u (max %ux%u), samples: %u, arraySize: %u",
             swapchainInfo.width, swapchainInfo.height,
             view.maxImageRectWidth, view.maxImageRectHeight,
             swapchainInfo.sampleCount, swapchainInfo.arraySize);

    XR_CHECK_LOG(xrCreateSwapchain(xr.session, &swapchainInfo, &xr.swapchain.swapchain));
    LOG_INFO("  Swapchain created: 0x%p", (void*)xr.swapchain.swapchain);

    xr.swapchain.format = selectedFormat;
    xr.swapchain.width = swapchainInfo.width;
    xr.swapchain.height = swapchainInfo.height;
    xr.swapchain.arraySize = arraySize;

    // Count swapchain images (API-specific enumeration is done by each app)
    uint32_t imageCount = 0;
    XR_CHECK(xrEnumerateSwapchainImages(xr.swapchain.swapchain, 0, &imageCount, nullptr));
    xr.swapchain.imageCount = imageCount;

    LOG_INFO("  Got %u swapchain images", imageCount);

    LOG_INFO("Swapchain created successfully: %ux%u", width, height);
    return true;
}

bool CreateQuadLayerSwapchain(XrSessionManager& xr, uint32_t width, uint32_t height) {
    LOG_INFO("Creating quad layer swapchain for UI overlay (%ux%u)...", width, height);

    // Query supported swapchain formats
    uint32_t formatCount = 0;
    XR_CHECK(xrEnumerateSwapchainFormats(xr.session, 0, &formatCount, nullptr));

    std::vector<int64_t> formats(formatCount);
    XR_CHECK(xrEnumerateSwapchainFormats(xr.session, formatCount, &formatCount, formats.data()));

    // ADR-021 / #1589: same rule as the projection swapchain, so both layers
    // carry the same encoding and the renderer's one scene-linear decision is
    // right for both.
    int64_t selectedFormat = SelectColorSwapchainFormat(formats, "Quad swapchain");
    if (selectedFormat == 0) {
        return false;
    }

    XrSwapchainCreateInfo swapchainInfo = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    // TRANSFER_DST for the same reason as the projection swapchain above: a
    // quad-layer producer may blit or copy its UI image in rather than render
    // into the acquired image, and the runtime adds no TRANSFER_DST of its own.
    swapchainInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                               XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    swapchainInfo.format = selectedFormat;
    swapchainInfo.sampleCount = 1;
    swapchainInfo.width = width;
    swapchainInfo.height = height;
    swapchainInfo.faceCount = 1;
    swapchainInfo.arraySize = 1;
    swapchainInfo.mipCount = 1;

    XR_CHECK_LOG(xrCreateSwapchain(xr.session, &swapchainInfo, &xr.quadSwapchain.swapchain));
    LOG_INFO("Quad swapchain created: 0x%p", (void*)xr.quadSwapchain.swapchain);

    xr.quadSwapchain.format = selectedFormat;
    xr.quadSwapchain.width = width;
    xr.quadSwapchain.height = height;

    // Count swapchain images (API-specific enumeration is done by each app)
    uint32_t imageCount = 0;
    XR_CHECK(xrEnumerateSwapchainImages(xr.quadSwapchain.swapchain, 0, &imageCount, nullptr));
    xr.quadSwapchain.imageCount = imageCount;

    LOG_INFO("Got %u quad swapchain images", imageCount);
    xr.hasQuadLayer = true;

    return true;
}

bool AcquireQuadSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex) {
    if (!xr.hasQuadLayer) return false;

    XrSwapchainImageAcquireInfo acquireInfo = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrResult result = xrAcquireSwapchainImage(xr.quadSwapchain.swapchain, &acquireInfo, &imageIndex);
    if (XR_FAILED(result)) return false;

    XrSwapchainImageWaitInfo waitInfo = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waitInfo.timeout = XR_INFINITE_DURATION;
    result = xrWaitSwapchainImage(xr.quadSwapchain.swapchain, &waitInfo);
    if (XR_FAILED(result)) return false;

    return true;
}

bool ReleaseQuadSwapchainImage(XrSessionManager& xr) {
    if (!xr.hasQuadLayer) return false;

    XrSwapchainImageReleaseInfo releaseInfo = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    return XR_SUCCEEDED(xrReleaseSwapchainImage(xr.quadSwapchain.swapchain, &releaseInfo));
}

void XrSessionUpdateModeSwitch(XrSessionManager& xr, InputState& state, float dt) {
    // Windows convenience wrapper over the platform-neutral dxr::ModeSwitch::step()
    // (mode_switch.h) — the macOS / Linux / Android legs call step() directly with
    // the same arguments, so every platform eases a switch identically.
    if (!xr.modeSwitchConfigured) {
        xr.modeSwitch.configure(dxr::kModeSwitchDefaultDurationS, dxr::ModeSwitchEasing::SmoothStep);
        xr.modeSwitchConfigured = true;
    }

    // Funnel the V-cycle and the 0-8 absolute requests into one target. Absolute
    // wins if both fired the same frame. Clear the flags as we consume them.
    //
    // With a filled table the requests resolve by meaning (two modes: V toggles
    // flat()<->stereo(), 0 = flat(), 1 = stereo(); more modes: the historical
    // cycle / per-index digits). Without one (an app that fills the arrays
    // itself and has not seen a mode-changed event yet) the original
    // array-count rules apply unchanged.
    const dxr::ModeTable& table = xr.renderingModeTable;
    if (!table.empty()) {
        state.renderingModeCount = xr.renderingModeCount;
    }
    int32_t target = -1;
    if (state.cycleRenderingModeRequested) {
        state.cycleRenderingModeRequested = false;
        target = !table.empty() ? table.cycleTarget(xr.currentModeIndex)
                                : dxr::ModeSwitch::cycleTarget(xr.currentModeIndex, xr.renderingModeCount);
    }
    if (state.absoluteRenderingModeRequested >= 0) {
        int32_t a = state.absoluteRenderingModeRequested;
        state.absoluteRenderingModeRequested = -1;
        if (!table.empty()) {
            const int32_t t = table.digitTarget(a);
            if (t >= 0) target = t;
        } else if ((uint32_t)a < xr.renderingModeCount) {
            target = a;
        }
    }
    // ModeSwitch indexes the per-mode arrays by mode index; a modeIndex past
    // the public arrays (never seen on a real runtime) cannot be eased.
    if (target >= 0 && (uint32_t)target >= xr.renderingModeCount) target = -1;
    const bool canRequest = xr.session != XR_NULL_HANDLE && xr.pfnRequestDisplayRenderingModeEXT != nullptr;

    const dxr::ModeSwitchFrame f = xr.modeSwitch.step(
        dt, canRequest ? target : -1, xr.renderingModeCount, xr.renderingModeViewCounts,
        xr.currentModeIndex, state.viewParams.steadyIpdFactor, state.viewParams.steadyParallaxFactor);
    state.viewParams.ipdFactor = f.ipd;           // the rig render values this frame; the
    state.viewParams.parallaxFactor = f.parallax; // steady* twins keep the user's setting
    if (f.fire && canRequest) {
        xr.pfnRequestDisplayRenderingModeEXT(xr.session, f.mode);
    }
}

bool XrSessionRefreshRenderingModes(XrSessionManager& xr) {
    if (xr.pfnEnumerateDisplayRenderingModesEXT == nullptr || xr.session == XR_NULL_HANDLE) {
        return false;
    }
    const bool changed = xr.renderingModeTable.refresh(xr.pfnEnumerateDisplayRenderingModesEXT, xr.session);
    if (!xr.renderingModeTable.lastRefreshOk()) {
        LOG_WARN("xrEnumerateDisplayRenderingModesDXR failed; keeping the previous mode table");
        return false;
    }
    XrSessionApplyModeTable(xr);
    if (changed) {
        LOG_INFO("Display rendering modes (%u%s):", (uint32_t)xr.renderingModeTable.size(),
                 xr.renderingModeTable.isTwoMode() ? ", 2D/3D" : "");
        for (const XrDisplayRenderingModeInfoDXR& m : xr.renderingModeTable.modes()) {
            LOG_INFO("  [%u] %s (views=%u, tiles=%ux%u, scale=%.2fx%.2f, 3D=%d, active=%d, requestable=%d)",
                     m.modeIndex, m.modeName, m.viewCount, m.tileColumns, m.tileRows, m.viewScaleX,
                     m.viewScaleY, m.hardwareDisplay3D ? 1 : 0, m.isActive ? 1 : 0, m.isRequestable ? 1 : 0);
            if (m.modeIndex >= 8) {
                LOG_WARN("  mode index %u is past the renderingMode* arrays (0-7); it is kept in "
                         "renderingModeTable only", m.modeIndex);
            }
        }
    }
    return changed;
}

void XrSessionHandleRenderingModeTableChanged(XrSessionManager& xr, const dxr::RenderingModeTableChange& change) {
    LOG_INFO("Rendering mode table changed (active mode %u, recreate=%d): re-reading the table",
             change.activeModeIndex, change.recreateSwapchains ? 1 : 0);
    XrSessionRefreshRenderingModes(xr);
    // The event's index is authoritative (the table change does not move it;
    // a coincident floor to 2D arrives as a mode-changed event first).
    xr.currentModeIndex = change.activeModeIndex;
    if (change.activeModeIndex < 8 && change.activeModeIndex < xr.renderingModeCount) {
        LOG_INFO("  active mode %u is now '%s' (views=%u, tiles=%ux%u, scale=%.2fx%.2f)",
                 change.activeModeIndex, xr.renderingModeNames[change.activeModeIndex],
                 xr.renderingModeViewCounts[change.activeModeIndex],
                 xr.renderingModeTileColumns[change.activeModeIndex],
                 xr.renderingModeTileRows[change.activeModeIndex],
                 xr.renderingModeScaleX[change.activeModeIndex],
                 xr.renderingModeScaleY[change.activeModeIndex]);
    }
    xr.renderingModeTableGeneration++;
    xr.renderingModeTableChanged = true;
    if (change.recreateSwapchains && !xr.renderingModeRecreateWarned) {
        xr.renderingModeRecreateWarned = true;
        LOG_WARN("Rendering mode table change asks for swapchain recreation "
                 "(RECREATE_SWAPCHAINS bit); not implemented in this helper — "
                 "the old swapchain is kept and the runtime resamples");
    }
    // Sized at the runtime's v28 worst case: every table it can send fits by
    // construction (a window on a larger screen is clamped by the runtime).
    const bool sized_at_worst =
        xr.worstAtlasWidth > 0 && xr.swapchain.width >= (xr.swapchain.arraySize > 1 ? xr.worstViewWidth
                                                                                     : xr.worstAtlasWidth) &&
        xr.swapchain.height >= (xr.swapchain.arraySize > 1 ? xr.worstViewHeight : xr.worstAtlasHeight);
    if (xr.swapchain.swapchain != XR_NULL_HANDLE && !xr.renderingModeFitWarned && !sized_at_worst &&
        !xr.renderingModeTable.fits(xr.displayPixelWidth, xr.displayPixelHeight, xr.swapchain.width,
                                    xr.swapchain.height, xr.swapchain.arraySize)) {
        xr.renderingModeFitWarned = true;
        uint32_t needW = 0, needH = 0;
        xr.renderingModeTable.worstCaseAtlas(xr.displayPixelWidth, xr.displayPixelHeight,
                                             xr.swapchain.arraySize > 1, &needW, &needH);
        LOG_WARN("Rendering mode table now needs %ux%u full-screen (arraySize %u), larger than the "
                 "%ux%u swapchain allocated at start; tiles must be clamped to the swapchain "
                 "(this runtime states no worst case: display_info < v28)",
                 needW, needH, xr.swapchain.arraySize, xr.swapchain.width, xr.swapchain.height);
    }
    if (xr.onRenderingModeTableChanged) {
        xr.onRenderingModeTableChanged(xr, change.recreateSwapchains);
    }
}

bool PollEvents(XrSessionManager& xr) {
    XrEventDataBuffer event = {XR_TYPE_EVENT_DATA_BUFFER};

    while (xrPollEvent(xr.instance, &event) == XR_SUCCESS) {
        switch (event.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            auto* stateEvent = (XrEventDataSessionStateChanged*)&event;
            XrSessionState oldState = xr.sessionState;
            xr.sessionState = stateEvent->state;

            LOG_INFO("Session state changed: %s -> %s",
                GetSessionStateString(oldState),
                GetSessionStateString(xr.sessionState));

            switch (xr.sessionState) {
            case XR_SESSION_STATE_READY: {
                // Begin session
                LOG_INFO("Session READY - calling xrBeginSession...");
                XrSessionBeginInfo beginInfo = {XR_TYPE_SESSION_BEGIN_INFO};
                beginInfo.primaryViewConfigurationType = xr.viewConfigType;
                XrResult result = xrBeginSession(xr.session, &beginInfo);
                LogXrResult("xrBeginSession", result);
                if (XR_SUCCEEDED(result)) {
                    xr.sessionRunning = true;
                    LOG_INFO("Session is now running");
                }
                break;
            }
            case XR_SESSION_STATE_STOPPING:
                LOG_INFO("Session STOPPING - calling xrEndSession...");
                xrEndSession(xr.session);
                xr.sessionRunning = false;
                LOG_INFO("Session stopped");
                break;
            case XR_SESSION_STATE_EXITING:
                LOG_INFO("Session EXITING - requesting exit");
                xr.exitRequested = true;
                break;
            case XR_SESSION_STATE_LOSS_PENDING:
                LOG_WARN("Session LOSS_PENDING - requesting exit");
                xr.exitRequested = true;
                break;
            default:
                break;
            }
            break;
        }
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
            LOG_WARN("Instance loss pending - requesting exit");
            xr.exitRequested = true;
            break;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
            auto* spaceEvent = (XrEventDataReferenceSpaceChangePending*)&event;
            LOG_INFO("Reference space %d changes (the viewer recentered)", (int)spaceEvent->referenceSpaceType);
            if (spaceEvent->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                xr.localSpaceChangeTime = spaceEvent->changeTime;
            break;
        }
        case (XrStructureType)XR_TYPE_EVENT_DATA_RENDERING_MODE_CHANGED_DXR: {
            auto* modeEvent = (XrEventDataRenderingModeChangedDXR*)&event;
            LOG_INFO("Rendering mode changed: %u -> %u",
                modeEvent->previousModeIndex, modeEvent->currentModeIndex);
            xr.currentModeIndex = modeEvent->currentModeIndex;
            // Re-read the table: under the two-mode contract the 3D mode's
            // layout (view count / tiles / scale) can differ from what was
            // enumerated at start-up. The event's index stays authoritative.
            // Swapchain recreation on a layout change is the app's call.
            if (xr.pfnEnumerateDisplayRenderingModesEXT != nullptr && xr.session != XR_NULL_HANDLE) {
                if (XrSessionRefreshRenderingModes(xr)) {
                    LOG_WARN("Rendering mode table changed on mode switch (%u modes); the "
                             "swapchain is NOT recreated by this helper",
                             (uint32_t)xr.renderingModeTable.size());
                }
                xr.currentModeIndex = modeEvent->currentModeIndex;
            }
            break;
        }
        case (XrStructureType)XR_TYPE_EVENT_DATA_RENDERING_MODE_TABLE_CHANGED_DXR: {
            // display_info v27: the table changed, the active index did not.
            // Unknown flag bits are ignored by the decoder.
            dxr::RenderingModeTableChange change;
            if (dxr::DecodeRenderingModeTableChanged((const XrEventDataBaseHeader*)&event, &change)) {
                XrSessionHandleRenderingModeTableChanged(xr, change);
            }
            break;
        }
        case (XrStructureType)XR_TYPE_EVENT_DATA_EYE_TRACKING_STATE_CHANGED_DXR: {
            // Edge-triggered tracking loss/recovery (#441 v14). The HUD state
            // refreshes per-frame from the XrViewEyeTrackingStateDXR chain in
            // LocateViews; this handler exists so every manual test session
            // logs the edges, and as the reference for the MANUAL-mode
            // pattern (react here instead of polling isTracking).
            auto* etEvent = (XrEventDataEyeTrackingStateChangedDXR*)&event;
            LOG_INFO("Eye tracking state changed: isTracking=%s mode=%u",
                etEvent->isTracking == XR_TRUE ? "YES" : "NO",
                (uint32_t)etEvent->activeMode);
            xr.isEyeTracking = (etEvent->isTracking == XR_TRUE);
            xr.activeEyeTrackingMode = (uint32_t)etEvent->activeMode;
            break;
        }
        case (XrStructureType)XR_TYPE_EVENT_DATA_FILE_PICKER_COMPLETE_DXR: {
            // #228 Tier 1: spatial file picker delivered a result. Store on
            // the session manager; the main loop consumes filePickerHasResult
            // and routes the path (apps without a file-open path just see the
            // log line — the state is inert until someone reads it).
            auto* pickEvent = (XrEventDataFilePickerCompleteDXR*)&event;
            if (pickEvent->requestId == xr.filePickerRequestId) {
                xr.filePickerLastResult = pickEvent->result;
                strncpy(xr.filePickerLastPath, pickEvent->path, sizeof(xr.filePickerLastPath) - 1);
                xr.filePickerLastPath[sizeof(xr.filePickerLastPath) - 1] = '\0';
                xr.filePickerInFlight = false;
                xr.filePickerHasResult = true;
                LOG_INFO("[#228] File picker complete: requestId=%llu result=%d path=\"%s\"",
                    (unsigned long long)pickEvent->requestId,
                    (int)pickEvent->result,
                    pickEvent->path);
            } else {
                LOG_WARN("[#228] Ignoring file picker event for stale requestId=%llu (current=%llu)",
                    (unsigned long long)pickEvent->requestId,
                    (unsigned long long)xr.filePickerRequestId);
            }
            break;
        }
        case (XrStructureType)XR_TYPE_EVENT_DATA_MCP_TOOL_CALL_DXR: {
            // An agent invoked one of our XR_DXR_mcp_tools tools (#457). Fetch
            // the JSON args (two-call idiom; argsSize is the required
            // capacity), act on app state — we're on the main loop, so no
            // locking — and answer. An unanswered call fails to the agent
            // after ~5 s. Only apps that registered tools in their
            // CreateSession ever receive this event.
            auto* call = (XrEventDataMCPToolCallDXR*)&event;
            char args[512] = {0};
            uint32_t needed = 0;
            if (xr.pfnGetMCPToolCallArgsEXT != nullptr) {
                xr.pfnGetMCPToolCallArgsEXT(xr.session, call->callId, sizeof(args), &needed, args);
            }

            // An app that registered its own tools handles the call itself; the
            // built-in cube handler below is only the fallback when no handler is
            // set (#72 follow-up — apps no longer fork PollEvents to swap this).
            if (xr.mcpToolHandler) {
                bool success = true;
                std::string out = xr.mcpToolHandler(call->toolName, args, success);
                if (xr.pfnSubmitMCPToolResultEXT != nullptr) {
                    xr.pfnSubmitMCPToolResultEXT(xr.session, call->callId,
                                                 success ? XR_TRUE : XR_FALSE, out.c_str());
                }
                break;
            }

            char result[256];
            XrBool32 ok = XR_TRUE;
            if (strcmp(call->toolName, "set_spin") == 0) {
                // Test apps stay dependency-free: hand-scan the one expected
                // numeric key instead of pulling in a JSON parser.
                const char* key = strstr(args, "\"speed_rad_per_sec\"");
                const char* colon = key != nullptr ? strchr(key, ':') : nullptr;
                if (colon != nullptr) {
                    float speed = strtof(colon + 1, nullptr);
                    if (speed < 0.f) speed = 0.f;
                    if (speed > 10.f) speed = 10.f;
                    xr.spinSpeed = speed;
                    snprintf(result, sizeof(result), "{\"spin_speed_rad_per_sec\":%.3f}", xr.spinSpeed);
                } else {
                    ok = XR_FALSE;
                    snprintf(result, sizeof(result), "{\"error\":\"missing speed_rad_per_sec\"}");
                }
            } else if (strcmp(call->toolName, "get_status") == 0) {
                snprintf(result, sizeof(result),
                    "{\"spin_speed_rad_per_sec\":%.3f,\"session_running\":%s,"
                    "\"rendering_mode_index\":%u}",
                    xr.spinSpeed, xr.sessionRunning ? "true" : "false", xr.currentModeIndex);
            } else {
                ok = XR_FALSE;
                snprintf(result, sizeof(result), "{\"error\":\"unhandled tool\"}");
            }
            if (xr.pfnSubmitMCPToolResultEXT != nullptr) {
                xr.pfnSubmitMCPToolResultEXT(xr.session, call->callId, ok, result);
            }
            break;
        }
        default:
            LOG_DEBUG("Received event type: %d", event.type);
            break;
        }

        event = {XR_TYPE_EVENT_DATA_BUFFER};
    }

    return true;
}

bool BeginFrame(XrSessionManager& xr, XrFrameState& frameState) {
    frameState = {XR_TYPE_FRAME_STATE};

    XrFrameWaitInfo waitInfo = {XR_TYPE_FRAME_WAIT_INFO};
    XrResult result = xrWaitFrame(xr.session, &waitInfo, &frameState);
    if (XR_FAILED(result)) {
        LOG_WARN("[BeginFrame] xrWaitFrame FAILED: %d - requesting exit", result);
        xr.exitRequested = true;
        return false;
    }
    xr.predictedDisplayTime = frameState.predictedDisplayTime;
    xr.predictedDisplayPeriod = frameState.predictedDisplayPeriod;

    XrFrameBeginInfo beginInfo = {XR_TYPE_FRAME_BEGIN_INFO};
    result = xrBeginFrame(xr.session, &beginInfo);
    if (XR_FAILED(result)) {
        LOG_WARN("[BeginFrame] xrBeginFrame FAILED: %d", result);
        return false;
    }
    return true;
}

bool LocateViews(
    XrSessionManager& xr,
    XrTime displayTime,
    float playerPosX,
    float playerPosY,
    float playerPosZ,
    float playerYaw,
    float playerPitch,
    const ViewParams& viewParams
) {
    XrViewLocateInfo locateInfo = {XR_TYPE_VIEW_LOCATE_INFO};
    locateInfo.viewConfigurationType = xr.viewConfigType;
    locateInfo.displayTime = displayTime;
    locateInfo.space = xr.localSpace;

    XrViewState viewState = {XR_TYPE_VIEW_STATE};

    // Chain eye tracking state (v6) — runtime fills if extension enabled
    XrViewEyeTrackingStateDXR eyeTrackingState = {(XrStructureType)XR_TYPE_VIEW_EYE_TRACKING_STATE_DXR};
    viewState.next = &eyeTrackingState;

    uint32_t viewCount = 8;
    XrView views[8];
    for (uint32_t i = 0; i < 8; i++) {
        views[i] = {XR_TYPE_VIEW};
    }

    XrResult result = xrLocateViews(xr.session, &locateInfo, &viewState, 8, &viewCount, views);
    xr.viewCount = viewCount;
    if (XR_FAILED(result)) return false;

    // Check if views are valid
    if ((viewState.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) == 0 ||
        (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) == 0) {
        return false;
    }

    // Apply view eye factors (IPD + parallax) before player transform.
    // This modifies eye positions in display space according to view params.
    XrVector3f nominalViewer = {xr.nominalViewerX, xr.nominalViewerY, xr.nominalViewerZ};
    XrVector3f rawPositions[8], processedPositions[8];
    for (uint32_t i = 0; i < viewCount; i++)
        rawPositions[i] = views[i].pose.position;
    display3d_apply_eye_factors_n(
        rawPositions, viewCount,
        &nominalViewer, viewParams.ipdFactor, viewParams.parallaxFactor,
        processedPositions);
    for (uint32_t i = 0; i < viewCount; i++)
        views[i].pose.position = processedPositions[i];

    // Apply player transform to XR poses (production-engine locomotion pattern).
    // The reference space stays fixed at the physical tracking origin. We apply the
    // player's virtual position/orientation to every pose from OpenXR, so all
    // subsystems (rendering, eye tracking, future controllers) see consistent
    // world-space coordinates. This matches how Unity/Unreal handle XR locomotion.
    XMVECTOR playerOri = XMQuaternionRotationRollPitchYaw(playerPitch, playerYaw, 0);
    XMVECTOR playerPos = XMVectorSet(playerPosX, playerPosY, playerPosZ, 0.0f);

    // Compute meters-to-virtual conversion factor (must match Kooima projection scaling)
    float m2v = 1.0f;
    if (viewParams.virtualDisplayHeight > 0.0f && xr.displayHeightM > 0.0f)
        m2v = viewParams.virtualDisplayHeight / xr.displayHeightM;

    for (uint32_t i = 0; i < viewCount; i++) {
        // Store raw eye position for HUD display
        xr.eyePositions[i][0] = views[i].pose.position.x;
        xr.eyePositions[i][1] = views[i].pose.position.y;
        xr.eyePositions[i][2] = views[i].pose.position.z;

        // Transform position: worldPos = playerOrientation * (localPos * p * m2v / s) + playerPosition
        // perspectiveFactor, m2v, and scaleFactor all scale the eye position in display space.
        // This must match the Kooima eye scaling so display-plane content stays fixed.
        XMVECTOR localPos = XMVectorSet(
            views[i].pose.position.x, views[i].pose.position.y,
            views[i].pose.position.z, 0.0f);
        localPos = localPos * viewParams.perspectiveFactor * m2v / viewParams.scaleFactor;
        XMVECTOR worldPos = XMVector3Rotate(localPos, playerOri) + playerPos;

        // Transform orientation: worldOri = playerOrientation * localOrientation
        XMVECTOR localOri = XMVectorSet(
            views[i].pose.orientation.x, views[i].pose.orientation.y,
            views[i].pose.orientation.z, views[i].pose.orientation.w);
        XMVECTOR worldOri = XMQuaternionMultiply(localOri, playerOri);

        // Write back transformed pose
        XMFLOAT3 pos3;
        XMStoreFloat3(&pos3, worldPos);
        views[i].pose.position = {pos3.x, pos3.y, pos3.z};

        XMFLOAT4 ori4;
        XMStoreFloat4(&ori4, worldOri);
        views[i].pose.orientation = {ori4.x, ori4.y, ori4.z, ori4.w};
    }

    // Convert transformed poses to view/projection matrices (N-view)
    for (uint32_t i = 0; i < viewCount; i++) {
        xr.viewMatrices[i] = XrPoseToViewMatrix(views[i].pose);
        xr.projMatrices[i] = XrFovToProjectionMatrix(views[i].fov, 0.01f, 100.0f);
    }

    xr.isEyeTracking = (eyeTrackingState.isTracking == XR_TRUE);
    xr.activeEyeTrackingMode = (uint32_t)eyeTrackingState.activeMode;
    xr.eyeTrackingActive = xr.isEyeTracking;  // backward compat for HUD

    return true;
}

bool AcquireSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex) {
    XrSwapchainImageAcquireInfo acquireInfo = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrResult result = xrAcquireSwapchainImage(xr.swapchain.swapchain, &acquireInfo, &imageIndex);
    if (XR_FAILED(result)) {
        LOG_WARN("[Swapchain] xrAcquireSwapchainImage FAILED: %d", result);
        return false;
    }
    XrSwapchainImageWaitInfo waitInfo = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waitInfo.timeout = XR_INFINITE_DURATION;
    result = xrWaitSwapchainImage(xr.swapchain.swapchain, &waitInfo);
    if (XR_FAILED(result)) {
        LOG_WARN("[Swapchain] xrWaitSwapchainImage FAILED: %d", result);
        // Release the acquired image to avoid deadlocking the swapchain
        XrSwapchainImageReleaseInfo releaseInfo = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(xr.swapchain.swapchain, &releaseInfo);
        return false;
    }
    return true;
}

bool ReleaseSwapchainImage(XrSessionManager& xr) {
    XrSwapchainImageReleaseInfo releaseInfo = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    return XR_SUCCEEDED(xrReleaseSwapchainImage(xr.swapchain.swapchain, &releaseInfo));
}

bool EndFrame(XrSessionManager& xr, XrTime displayTime, const XrCompositionLayerProjectionView* views,
              uint32_t viewCount, XrCompositionLayerFlags projectionLayerFlags,
              const void* projectionNext, const void* frameEndNext) {
    XrCompositionLayerProjection projectionLayer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projectionLayer.next = projectionNext;
    projectionLayer.space = xr.localSpace;
    projectionLayer.layerFlags = projectionLayerFlags;
    projectionLayer.viewCount = viewCount;
    projectionLayer.views = views;

    const XrCompositionLayerBaseHeader* layers[] = {
        (XrCompositionLayerBaseHeader*)&projectionLayer
    };

    XrFrameEndInfo endInfo = {XR_TYPE_FRAME_END_INFO};
    endInfo.next = frameEndNext;
    endInfo.displayTime = displayTime;
    endInfo.environmentBlendMode = SelectEnvBlendMode(xr);
    endInfo.layerCount = 1;
    endInfo.layers = layers;

    XrResult result = xrEndFrame(xr.session, &endInfo);
    if (XR_FAILED(result)) {
        // A rejected frame leaves the compositor presenting the previous
        // atlas — make that loud (throttled) instead of silent (#433).
        static int endFrameFailLog = 0;
        if (endFrameFailLog < 10 || endFrameFailLog % 300 == 0) {
            LOG_WARN("[Frame] xrEndFrame FAILED: %d (view[0] rect=(%d,%d %dx%d))",
                     result,
                     viewCount > 0 ? views[0].subImage.imageRect.offset.x : 0,
                     viewCount > 0 ? views[0].subImage.imageRect.offset.y : 0,
                     viewCount > 0 ? views[0].subImage.imageRect.extent.width : 0,
                     viewCount > 0 ? views[0].subImage.imageRect.extent.height : 0);
        }
        endFrameFailLog++;
    }
    return XR_SUCCEEDED(result);
}

bool CreateWindowSpaceSwapchain(XrSessionManager& xr, SwapchainInfo& out,
                                uint32_t width, uint32_t height) {
    LOG_INFO("Creating window-space swapchain (%ux%u)...", width, height);

    // Query supported swapchain formats
    uint32_t formatCount = 0;
    XR_CHECK(xrEnumerateSwapchainFormats(xr.session, 0, &formatCount, nullptr));

    std::vector<int64_t> formats(formatCount);
    XR_CHECK(xrEnumerateSwapchainFormats(xr.session, formatCount, &formatCount, formats.data()));

    // ADR-044 §7 / INV-4.6: the R8G8B8A8 `_SRGB` sibling by default.
    // Window-space layers carry DISPLAY-REFERRED (sRGB-encoded) bytes —
    // HudRenderer rasterizes them with D2D/DirectWrite into a private
    // R8G8B8A8_UNORM texture and the app moves them into this image. On a
    // format-honest runtime a UNORM swapchain is read as LINEAR and encoded
    // again (washed out), so the honest declaration is `_SRGB`.
    //
    // The family stays R8G8B8A8 (never formats[0]'s channel order): DXGI
    // 28 -> 29 is the same R8G8B8A8_TYPELESS family the runtime allocates, so
    // D3D12 CopyTextureRegion / D3D11 CopyResource / UpdateSubresource,
    // vkCmdCopyBufferToImage and glTexSubImage2D all stay legal and BYTE-EXACT.
    // What changes is anything that RENDERS, BLITS or CLEARS into the image —
    // that now encodes on write. Move the bytes with a raw copy only; see
    // README "Window-space swapchains". DXR_SWAPCHAIN_ENCODING=unorm restores
    // the R8G8B8A8_UNORM choice (same switch as the projection swapchain).
    const dxr::ColorEncodingPreference pref = dxr::ColorEncodingPreferenceFromEnvironment();
    const dxr::ColorFormatChoice choice = dxr::ChooseWindowSpaceSwapchainFormat(formats, pref);
    if (choice.format == 0) {
        LOG_ERROR("Window-space swapchain: the runtime advertised no swapchain formats");
        return false;
    }
    const int64_t selectedFormat = choice.format;
    if (choice.fellBack) {
        LOG_WARN("Window-space swapchain: no R8G8B8A8 %s pair advertised — using %lld (0x%llX); "
                 "display-referred bytes in a non-sRGB swapchain wash out on a format-honest runtime",
                 pref == dxr::ColorEncodingPreference::ForceUnorm ? "UNORM" : "_SRGB/UNORM",
                 selectedFormat, selectedFormat);
    } else {
        LOG_INFO("Selected window-space swapchain format: %s %lld (0x%llX)%s",
                 choice.isSrgb ? "honest _SRGB" : "UNORM", selectedFormat, selectedFormat,
                 pref == dxr::ColorEncodingPreference::HonestSrgb ? " (default)" : " (DXR_SWAPCHAIN_ENCODING)");
    }

    XrSwapchainCreateInfo swapchainInfo = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    swapchainInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                               XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    swapchainInfo.format = selectedFormat;
    swapchainInfo.sampleCount = 1;
    swapchainInfo.width = width;
    swapchainInfo.height = height;
    swapchainInfo.faceCount = 1;
    swapchainInfo.arraySize = 1;
    swapchainInfo.mipCount = 1;

    XR_CHECK_LOG(xrCreateSwapchain(xr.session, &swapchainInfo, &out.swapchain));
    LOG_INFO("Window-space swapchain created: 0x%p", (void*)out.swapchain);

    out.format = selectedFormat;
    out.width = width;
    out.height = height;

    // Count swapchain images (API-specific enumeration is done by each app)
    uint32_t imageCount = 0;
    XR_CHECK(xrEnumerateSwapchainImages(out.swapchain, 0, &imageCount, nullptr));
    out.imageCount = imageCount;

    LOG_INFO("Got %u window-space swapchain images", imageCount);
    return true;
}

bool CreateHudSwapchain(XrSessionManager& xr, uint32_t width, uint32_t height) {
    if (!CreateWindowSpaceSwapchain(xr, xr.hudSwapchain, width, height)) return false;
    xr.hasHudSwapchain = true;
    return true;
}

bool AcquireWindowSpaceImage(SwapchainInfo& sc, uint32_t& imageIndex) {
    XrSwapchainImageAcquireInfo acquireInfo = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (XR_FAILED(xrAcquireSwapchainImage(sc.swapchain, &acquireInfo, &imageIndex))) return false;

    XrSwapchainImageWaitInfo waitInfo = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waitInfo.timeout = XR_INFINITE_DURATION;
    return XR_SUCCEEDED(xrWaitSwapchainImage(sc.swapchain, &waitInfo));
}

bool ReleaseWindowSpaceImage(SwapchainInfo& sc) {
    XrSwapchainImageReleaseInfo releaseInfo = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    return XR_SUCCEEDED(xrReleaseSwapchainImage(sc.swapchain, &releaseInfo));
}

bool AcquireHudSwapchainImage(XrSessionManager& xr, uint32_t& imageIndex) {
    if (!xr.hasHudSwapchain) return false;
    return AcquireWindowSpaceImage(xr.hudSwapchain, imageIndex);
}

bool ReleaseHudSwapchainImage(XrSessionManager& xr) {
    if (!xr.hasHudSwapchain) return false;
    return ReleaseWindowSpaceImage(xr.hudSwapchain);
}

bool EndFrameWithWindowSpaceLayers(
    XrSessionManager& xr,
    XrTime displayTime,
    const XrCompositionLayerProjectionView* projViews,
    float hudX, float hudY, float hudWidth, float hudHeight,
    float hudDisparity,
    uint32_t viewCount,
    const void* uiLayers, uint32_t uiLayerCount,
    int32_t srcX, int32_t srcY,
    int32_t srcW, int32_t srcH,
    bool submitHud,
    XrCompositionLayerFlags projectionLayerFlags,
    const void* projectionNext,
    const XrCompositionLayerBaseHeader* const* extraLayers,
    uint32_t extraLayerCount,
    const void* frameEndNext
) {
    XrCompositionLayerProjection projectionLayer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projectionLayer.next = projectionNext;
    projectionLayer.space = xr.localSpace;
    projectionLayer.layerFlags = projectionLayerFlags;
    projectionLayer.viewCount = viewCount;
    projectionLayer.views = projViews;

    if (srcW < 0) srcW = (int32_t)xr.hudSwapchain.width;
    if (srcH < 0) srcH = (int32_t)xr.hudSwapchain.height;

    // Window-space HUD layer
    XrCompositionLayerWindowSpaceDXR hudLayer = {};
    hudLayer.type = (XrStructureType)XR_TYPE_COMPOSITION_LAYER_WINDOW_SPACE_DXR;
    hudLayer.next = nullptr;
    hudLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    hudLayer.subImage.swapchain = xr.hudSwapchain.swapchain;
    hudLayer.subImage.imageRect.offset = {srcX, srcY};
    hudLayer.subImage.imageRect.extent = {srcW, srcH};
    hudLayer.subImage.imageArrayIndex = 0;
    hudLayer.x = hudX;
    hudLayer.y = hudY;
    hudLayer.width = hudWidth;
    hudLayer.height = hudHeight;
    hudLayer.disparity = hudDisparity;

    // projection, [HUD], then each caller-built window-space UI layer on top.
    const XrCompositionLayerWindowSpaceDXR* ui =
        reinterpret_cast<const XrCompositionLayerWindowSpaceDXR*>(uiLayers);
    std::vector<const XrCompositionLayerBaseHeader*> layers;
    layers.reserve(2 + uiLayerCount);
    layers.push_back((const XrCompositionLayerBaseHeader*)&projectionLayer);
    // `submitHud` lets the caller drop the primary HUD layer entirely on frames
    // where it's hidden (true toggle, one fewer composited layer) — the caller
    // must then also skip acquiring/releasing the HUD swapchain image that frame.
    if (xr.hasHudSwapchain && submitHud)
        layers.push_back((const XrCompositionLayerBaseHeader*)&hudLayer);
    for (uint32_t i = 0; i < uiLayerCount; ++i)
        layers.push_back((const XrCompositionLayerBaseHeader*)&ui[i]);
    // Caller-built layers of ANY composition type (e.g. an
    // XrCompositionLayerLocal2DDXR toast on a zones frame), appended last =
    // composited on top. An array of pointers, not structs, so heterogeneous
    // layer types can ride one submission.
    for (uint32_t i = 0; i < extraLayerCount; ++i)
        if (extraLayers[i] != nullptr) layers.push_back(extraLayers[i]);

    XrFrameEndInfo endInfo = {XR_TYPE_FRAME_END_INFO};
    endInfo.next = frameEndNext;
    endInfo.displayTime = displayTime;
    endInfo.environmentBlendMode = SelectEnvBlendMode(xr);
    endInfo.layerCount = (uint32_t)layers.size();
    endInfo.layers = layers.data();

    XrResult result = xrEndFrame(xr.session, &endInfo);
    if (XR_FAILED(result)) {
        // A rejected frame leaves the compositor presenting the previous
        // atlas — make that loud (throttled) instead of silent (#433).
        static int endFrameFailLog = 0;
        if (endFrameFailLog < 10 || endFrameFailLog % 300 == 0) {
            LOG_WARN("[Frame] xrEndFrame (HUD) FAILED: %d (view[0] rect=(%d,%d %dx%d))",
                     result,
                     viewCount > 0 ? projViews[0].subImage.imageRect.offset.x : 0,
                     viewCount > 0 ? projViews[0].subImage.imageRect.offset.y : 0,
                     viewCount > 0 ? projViews[0].subImage.imageRect.extent.width : 0,
                     viewCount > 0 ? projViews[0].subImage.imageRect.extent.height : 0);
        }
        endFrameFailLog++;
    }
    return XR_SUCCEEDED(result);
}

bool EndFrameWithWindowSpaceHud(
    XrSessionManager& xr,
    XrTime displayTime,
    const XrCompositionLayerProjectionView* projViews,
    float hudX, float hudY, float hudWidth, float hudHeight,
    float hudDisparity,
    uint32_t viewCount,
    int32_t srcX, int32_t srcY,
    int32_t srcW, int32_t srcH,
    XrCompositionLayerFlags projectionLayerFlags
) {
    return EndFrameWithWindowSpaceLayers(xr, displayTime, projViews,
        hudX, hudY, hudWidth, hudHeight, hudDisparity, viewCount,
        nullptr, 0, srcX, srcY, srcW, srcH,
        /*submitHud=*/true, projectionLayerFlags);
}

// [Commented out — will be reused for 3D-positioned HUD later]
#if 0
ConvergencePlane LocateConvergencePlane(const XrView views[2]) {
    // Throttled logging: log every ~5 seconds
    static auto lastLogTime = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    auto now = std::chrono::steady_clock::now();
    bool shouldLog = std::chrono::duration_cast<std::chrono::seconds>(now - lastLogTime).count() >= 5;

    ConvergencePlane result = {};
    result.valid = false;

    // FOV tan angles (positive magnitudes) for each eye
    // Left eye = views[0], Right eye = views[1]
    float u0 = tanf(views[0].fov.angleUp);
    float d0 = -tanf(views[0].fov.angleDown);   // positive magnitude
    float r0 = tanf(views[0].fov.angleRight);
    float l0 = -tanf(views[0].fov.angleLeft);    // positive magnitude

    float u1 = tanf(views[1].fov.angleUp);
    float d1 = -tanf(views[1].fov.angleDown);
    float r1 = tanf(views[1].fov.angleRight);
    float l1 = -tanf(views[1].fov.angleLeft);

    if (shouldLog) {
        LOG_WARN("[ConvPlane] FOV L eye: up=%.4f down=%.4f right=%.4f left=%.4f (rad)",
            views[0].fov.angleUp, views[0].fov.angleDown, views[0].fov.angleRight, views[0].fov.angleLeft);
        LOG_WARN("[ConvPlane] FOV R eye: up=%.4f down=%.4f right=%.4f left=%.4f (rad)",
            views[1].fov.angleUp, views[1].fov.angleDown, views[1].fov.angleRight, views[1].fov.angleLeft);
        LOG_WARN("[ConvPlane] tan: u0=%.4f d0=%.4f r0=%.4f l0=%.4f | u1=%.4f d1=%.4f r1=%.4f l1=%.4f",
            u0, d0, r0, l0, u1, d1, r1, l1);
        LOG_WARN("[ConvPlane] L pos: (%.6f, %.6f, %.6f) R pos: (%.6f, %.6f, %.6f)",
            views[0].pose.position.x, views[0].pose.position.y, views[0].pose.position.z,
            views[1].pose.position.x, views[1].pose.position.y, views[1].pose.position.z);
    }

    // Camera-local frame: use the left eye orientation as the reference frame.
    // Transform both eye positions into this frame via inverse left eye quaternion.
    XMVECTOR leftQuat = XMVectorSet(
        views[0].pose.orientation.x, views[0].pose.orientation.y,
        views[0].pose.orientation.z, views[0].pose.orientation.w);
    XMVECTOR invLeftQuat = XMQuaternionInverse(leftQuat);

    // Eye midpoint in world space
    XMVECTOR leftPos = XMVectorSet(
        views[0].pose.position.x, views[0].pose.position.y,
        views[0].pose.position.z, 0.0f);
    XMVECTOR rightPos = XMVectorSet(
        views[1].pose.position.x, views[1].pose.position.y,
        views[1].pose.position.z, 0.0f);
    XMVECTOR midpoint = XMVectorScale(XMVectorAdd(leftPos, rightPos), 0.5f);

    // Transform eye positions into the left-eye-aligned local frame
    XMVECTOR localLeft = XMVector3Rotate(XMVectorSubtract(leftPos, midpoint), invLeftQuat);
    XMVECTOR localRight = XMVector3Rotate(XMVectorSubtract(rightPos, midpoint), invLeftQuat);

    XMFLOAT3 lp, rp;
    XMStoreFloat3(&lp, localLeft);
    XMStoreFloat3(&rp, localRight);

    float x0 = lp.x, y0 = lp.y, z0 = lp.z;
    float x1 = rp.x, y1 = rp.y, z1 = rp.z;

    if (shouldLog) {
        LOG_WARN("[ConvPlane] local L: (%.6f, %.6f, %.6f) local R: (%.6f, %.6f, %.6f)",
            x0, y0, z0, x1, y1, z1);
    }

    // Compute display center Z from frustum intersection
    // denomX = (r1 - l1) - (r0 - l0)  (difference in horizontal FOV widths)
    float denomX = (r1 - l1) - (r0 - l0);
    if (shouldLog) {
        LOG_WARN("[ConvPlane] (r0-l0)=%.6f (r1-l1)=%.6f denomX=%.6f",
            r0 - l0, r1 - l1, denomX);
    }
    if (fabsf(denomX) < 0.0001f) {
        if (shouldLog) {
            LOG_WARN("[ConvPlane] FAILED: denomX too small (%.6f) - symmetric/degenerate FOVs", denomX);
            lastLogTime = now;
        }
        return result;
    }

    float zd = (2.0f * (x1 - x0) + z1 * (r1 - l1) - z0 * (r0 - l0)) / denomX;
    float xd = x0 - (r0 - l0) * (zd - z0) / 2.0f;
    float yd = y0 - (u0 - d0) * (zd - z0) / 2.0f;

    // Display size
    float W = fabsf((z0 - zd) * (l0 + r0));
    float H = fabsf((z0 - zd) * (u0 + d0));

    if (shouldLog) {
        LOG_WARN("[ConvPlane] display center local: (%.4f, %.4f, %.4f) size: %.4f x %.4f m",
            xd, yd, zd, W, H);
    }

    if (W < 0.001f || H < 0.001f) {
        if (shouldLog) {
            LOG_WARN("[ConvPlane] FAILED: display too small W=%.6f H=%.6f", W, H);
            lastLogTime = now;
        }
        return result;
    }

    // Transform display center back to LOCAL (world) space
    XMVECTOR localCenter = XMVectorSet(xd, yd, zd, 0.0f);
    XMVECTOR worldCenter = XMVectorAdd(XMVector3Rotate(localCenter, leftQuat), midpoint);

    XMFLOAT3 wc;
    XMStoreFloat3(&wc, worldCenter);

    result.pose.position = {wc.x, wc.y, wc.z};
    // Orientation matches the left eye orientation (camera-aligned)
    result.pose.orientation = views[0].pose.orientation;
    result.width = W;
    result.height = H;
    result.valid = true;

    if (shouldLog) {
        LOG_WARN("[ConvPlane] SUCCESS: world pos (%.4f, %.4f, %.4f) size %.4f x %.4f m",
            wc.x, wc.y, wc.z, W, H);
        lastLogTime = now;
    }

    return result;
}

XrPosef ComputeHUDPose(
    const ConvergencePlane& plane,
    float coverageFraction,
    const XrView views[2],
    float& outWidth, float& outHeight
) {
    outWidth = coverageFraction * plane.width;
    outHeight = coverageFraction * plane.height;

    // HUD center in plane-local coords (plane center is origin):
    // Left edge of plane: -W/2, right edge: +W/2
    // Top edge of plane:  +H/2, bottom edge: -H/2
    // HUD is at top-left, so:
    //   x = -W/2 + hudWidth/2  = -0.5*W + 0.5*coverageFraction*W = W*(-0.5 + 0.5*cf)
    //   y = +H/2 - hudHeight/2 = +0.5*H - 0.5*coverageFraction*H = H*(+0.5 - 0.5*cf)
    //   z = 0 (on the plane)
    float localX = plane.width * (-0.5f + 0.5f * coverageFraction);
    float localY = plane.height * (0.5f - 0.5f * coverageFraction);
    float localZ = 0.0f;

    // Rotate local offset by the plane's orientation to get world offset
    XMVECTOR planeQuat = XMVectorSet(
        plane.pose.orientation.x, plane.pose.orientation.y,
        plane.pose.orientation.z, plane.pose.orientation.w);
    XMVECTOR localOffset = XMVectorSet(localX, localY, localZ, 0.0f);
    XMVECTOR worldOffset = XMVector3Rotate(localOffset, planeQuat);

    XMVECTOR planeCenter = XMVectorSet(
        plane.pose.position.x, plane.pose.position.y,
        plane.pose.position.z, 0.0f);
    XMVECTOR hudWorldCenter = XMVectorAdd(planeCenter, worldOffset);

    // Transform from LOCAL (world) space to VIEW space.
    // The DisplayXR state tracker silently drops LOCAL-space quad layers when
    // handle_space() fails to locate the head device. VIEW space always works
    // because it bypasses device locating. We compute the view-relative pose here.
    //
    // VIEW space origin = eye midpoint, orientation = left eye orientation.
    // viewRelativePos = invViewQuat * (worldPos - viewOrigin)
    XMVECTOR leftPos = XMVectorSet(
        views[0].pose.position.x, views[0].pose.position.y,
        views[0].pose.position.z, 0.0f);
    XMVECTOR rightPos = XMVectorSet(
        views[1].pose.position.x, views[1].pose.position.y,
        views[1].pose.position.z, 0.0f);
    XMVECTOR viewOrigin = XMVectorScale(XMVectorAdd(leftPos, rightPos), 0.5f);

    XMVECTOR viewQuat = XMVectorSet(
        views[0].pose.orientation.x, views[0].pose.orientation.y,
        views[0].pose.orientation.z, views[0].pose.orientation.w);
    XMVECTOR invViewQuat = XMQuaternionInverse(viewQuat);

    XMVECTOR viewRelPos = XMVector3Rotate(XMVectorSubtract(hudWorldCenter, viewOrigin), invViewQuat);

    XMFLOAT3 vr;
    XMStoreFloat3(&vr, viewRelPos);

    XrPosef hudPose;
    hudPose.position = {vr.x, vr.y, vr.z};
    hudPose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};  // Identity in VIEW space

    return hudPose;
}

bool EndFrameWithQuadLayer(
    XrSessionManager& xr,
    XrTime displayTime,
    const XrCompositionLayerProjectionView* projViews,
    const XrPosef& quadPose,
    float quadWidth, float quadHeight
) {
    XrCompositionLayerProjection projectionLayer = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    projectionLayer.space = xr.localSpace;
    projectionLayer.viewCount = 2;
    projectionLayer.views = projViews;

    // Quad layer for UI overlay - positioned in VIEW space (pose is view-relative)
    // We use VIEW space because DisplayXR's handle_space() silently drops LOCAL-space
    // quad layers when the head device relation flags are zero. The caller computes
    // the view-relative pose from the convergence plane each frame.
    XrCompositionLayerQuad quadLayer = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    quadLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    quadLayer.space = xr.viewSpace;  // VIEW space = always works in handle_space()
    quadLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quadLayer.subImage.swapchain = xr.quadSwapchain.swapchain;
    quadLayer.subImage.imageRect.offset = {0, 0};
    quadLayer.subImage.imageRect.extent = {
        (int32_t)xr.quadSwapchain.width,
        (int32_t)xr.quadSwapchain.height
    };
    quadLayer.subImage.imageArrayIndex = 0;

    // Position the quad at the computed pose (view-relative, in VIEW space)
    quadLayer.pose = quadPose;

    // Size of the quad in meters
    quadLayer.size = {quadWidth, quadHeight};

    // Submit both layers - projection first, then quad on top
    const XrCompositionLayerBaseHeader* layers[] = {
        (XrCompositionLayerBaseHeader*)&projectionLayer,
        (XrCompositionLayerBaseHeader*)&quadLayer
    };

    XrFrameEndInfo endInfo = {XR_TYPE_FRAME_END_INFO};
    endInfo.displayTime = displayTime;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = xr.hasQuadLayer ? 2 : 1;
    endInfo.layers = layers;

    return XR_SUCCEEDED(xrEndFrame(xr.session, &endInfo));
}
#endif // Commented out convergence plane / quad layer code

void CleanupOpenXR(XrSessionManager& xr) {
    LOG_INFO("Cleaning up OpenXR resources...");

    // Destroy HUD swapchain
    if (xr.hudSwapchain.swapchain != XR_NULL_HANDLE) {
        LOG_INFO("Destroying HUD swapchain...");
        xrDestroySwapchain(xr.hudSwapchain.swapchain);
        xr.hudSwapchain.swapchain = XR_NULL_HANDLE;
        xr.hasHudSwapchain = false;
    }

    // Destroy quad layer swapchain
    if (xr.quadSwapchain.swapchain != XR_NULL_HANDLE) {
        LOG_INFO("Destroying quad swapchain...");
        xrDestroySwapchain(xr.quadSwapchain.swapchain);
        xr.quadSwapchain.swapchain = XR_NULL_HANDLE;
        xr.hasQuadLayer = false;
    }

    if (xr.swapchain.swapchain != XR_NULL_HANDLE) {
        LOG_INFO("Destroying swapchain...");
        xrDestroySwapchain(xr.swapchain.swapchain);
        xr.swapchain.swapchain = XR_NULL_HANDLE;
    }

    if (xr.viewSpace != XR_NULL_HANDLE) {
        LOG_INFO("Destroying VIEW space...");
        xrDestroySpace(xr.viewSpace);
        xr.viewSpace = XR_NULL_HANDLE;
    }

    if (xr.localSpace != XR_NULL_HANDLE) {
        LOG_INFO("Destroying LOCAL space...");
        xrDestroySpace(xr.localSpace);
        xr.localSpace = XR_NULL_HANDLE;
    }

    if (xr.session != XR_NULL_HANDLE) {
        LOG_INFO("Destroying session...");
        xrDestroySession(xr.session);
        xr.session = XR_NULL_HANDLE;
    }

    if (xr.instance != XR_NULL_HANDLE) {
        LOG_INFO("Destroying instance...");
        xrDestroyInstance(xr.instance);
        xr.instance = XR_NULL_HANDLE;
    }

    LOG_INFO("OpenXR cleanup complete");
}

const char* GetSessionStateString(XrSessionState state) {
    switch (state) {
    case XR_SESSION_STATE_UNKNOWN: return "UNKNOWN";
    case XR_SESSION_STATE_IDLE: return "IDLE";
    case XR_SESSION_STATE_READY: return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED: return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE: return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED: return "FOCUSED";
    case XR_SESSION_STATE_STOPPING: return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING: return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING: return "EXITING";
    default: return "INVALID";
    }
}

void RequestExit(XrSessionManager& xr) {
    if (xr.session != XR_NULL_HANDLE && xr.sessionRunning) {
        xrRequestExitSession(xr.session);
    }
    xr.exitRequested = true;
}
