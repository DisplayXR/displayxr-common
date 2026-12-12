// SPDX-License-Identifier: Apache-2.0
//
// ImGuiLayer (M4) — renders a Dear ImGui transport bar into the window-space HUD
// swapchain. The runtime composites that HUD image into both eyes with a small
// disparity, so the 2D UI gains "subtle 3D" parallax for free (PRD §9) — no per-eye
// double-draw here. Owns the ImGui-specific Vulkan objects (render pass, per-image
// framebuffers, descriptor pool, a command buffer + fence); the device/queue/images
// are borrowed from XrSession.
//
// Built with DXR_UI_NO_IMGUI, Init() returns false and the caller falls back to its own
// HUD.
//
// Promoted from the media player (src/ui/ImGuiLayer.h at d10a520) into displayxr::ui:
// the namespace is dxr::ui, the build switches DXR_UI_IMGUI_SDL / DXR_UI_IMGUI_DXRWIN
// (were MEDIAPLAYER_IMGUI_*), logging goes through dxr_ui/log.h, and SetDpScale() adds
// the kit's dp type scale (style.h KitText).
//
// PLATFORM SPLIT. The render side is platform-neutral — it targets whatever VkImages
// the caller hands it. Only the *input/timing* side differs:
//   DXR_UI_IMGUI_SDL defined  -> desktop Windows / macOS: imgui_impl_sdl3 pumps
//                                     input and dt (plus a Win32 WM_MOUSEMOVE subclass,
//                                     see the .cpp)
//   DXR_UI_IMGUI_DXRWIN       -> desktop Linux: ProcessEvent() takes the window
//                                     helper's DxrWindowEvent (displayxr-common); dt is
//                                     measured internally, the cursor shape goes back
//                                     through MouseCursor()
//   not defined                    -> Android: no platform backend at all. The caller
//                                     feeds pointer events via PushPointer() and dt is
//                                     measured internally.
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <mutex>
#include <vector>

namespace dxr::ui {

class ImGuiLayer {
public:
    ImGuiLayer() = default;
    ~ImGuiLayer();

    ImGuiLayer(const ImGuiLayer&) = delete;
    ImGuiLayer& operator=(const ImGuiLayer&) = delete;

    // Bring up ImGui + the Vulkan backend targeting the HUD swapchain images.
    // `nativeWindow` is an `SDL_Window*` on desktop and nullptr on platforms without
    // a platform backend (Android) — it is only used to reach the Win32 HWND.
    // `framesInFlight` is the caller's frame-ring depth (dxr::VkFrameRing): ImGui's
    // Vulkan backend rotates its vertex/index buffers once per RenderToHud(), so it
    // needs at least that many sets or it rewrites a buffer a queued frame still reads.
    bool Init(void* nativeWindow, VkInstance instance, VkPhysicalDevice physicalDevice,
              VkDevice device, VkQueue queue, uint32_t queueFamily, VkFormat hudFormat,
              uint32_t hudWidth, uint32_t hudHeight, const std::vector<VkImage>& hudImages,
              uint32_t framesInFlight = 3);
    // A touch leg's ApplyMediaPlayerStyle metric scale. Set before Init, which applies
    // the style and rasterizes the font at UiFontPx(scale).
    void SetMetricScale(float scale) { metricScale_ = scale; }
    // Before Init: the HUD swapchain was created with XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT,
    // so an _SRGB HUD can be drawn through a UNORM view of its images (no staging copy).
    void SetMutableHud(bool on) { mutableHud_ = on; }
    // HUD pixels per dp (ui_scale.h g_pxPerDp): the kit's fonts are rasterized at it.
    // Before Init it only records it; after Init a change rebuilds the fonts.
    void SetDpScale(float pxPerDp);
    // HUD pixels per design unit (ui_scale.h). Before Init it only records the scale;
    // after Init a change rebuilds the font and the style at the new scale.
    void SetUiScale(float scale);
    // The system font scale (g_fontScale) changed: rebuild the fonts at it. Android only.
    void SetFontScale(float scale);
    void Shutdown();
    bool Ready() const { return ready_; }

    // Forward one window event to ImGui: an `SDL_Event*` on Windows / macOS, a
    // `DxrWindowEvent*` on desktop Linux. No-op where there is no platform backend.
    void ProcessEvent(const void* sdlEvent);

    // Platforms with no ImGui platform backend (Android) queue pointer events here.
    // Coordinates are in HUD pixels. THREAD-SAFE: this is called from the Android UI
    // thread while ImGui itself is driven from the render thread, so it only enqueues —
    // it must never touch ImGui state. BeginFrame() drains the queue.
    //   action: 0 = down, 1 = up, 2 = move
    void PushPointer(int action, float hudX, float hudY);

    // Re-target the layer at a new HUD image set (e.g. an orientation change resized
    // the tile). Keeps the ImGui context, style and font atlas; rebuilds only the
    // render pass, image views and framebuffers. The caller must have idled the device.
    bool RecreateTarget(VkFormat hudFormat, uint32_t hudWidth, uint32_t hudHeight,
                        const std::vector<VkImage>& hudImages);

    // Start an ImGui frame. The mouse is remapped from window points into HUD pixels
    // using the HUD placement rect (window fractions) so clicks land on the widgets.
    // After this returns, the caller issues ImGui widget calls, then RenderToHud().
    void BeginFrame(float winPointW, float winPointH,
                    float rectX, float rectY, float rectW, float rectH);

    // Record the built UI into hudImages[imageIndex] on `cmd` — the caller's FRAME
    // command buffer (dxr::VkFrameRing::current()), after the atlas pass. Records
    // only: no submit, no wait. The caller submits the frame once (endFrame) and only
    // THEN releases the HUD image, so the runtime never samples it early (INV-4.10).
    void RenderToHud(uint32_t imageIndex, VkCommandBuffer cmd);

    // True while the pointer is over an ImGui widget (so the app can ignore the click).
    bool WantCaptureMouse() const;

    // The pointer shape ImGui wants this frame (an ImGuiMouseCursor value).
    int MouseCursor() const;

    // While true, ImGui leaves the OS cursor alone (ImGuiConfigFlags_NoMouseCursorChange):
    // the SDL backend otherwise re-shows it every frame, which would undo the hide while
    // the runtime draws the depth cursor (XR_DXR_cursor_depth).
    void SetCursorLocked(bool locked);

    // Small RGBA8 textures for ImGui::Image (Media Player Pro's input thumbnails). The
    // pixels are display-referred bytes, like the rest of the UI. CreateTexture returns
    // -1 on failure; UpdateTexture copies w*h*4 bytes and records the upload into the next
    // RenderToHud (no submit of its own); TextureId is an ImTextureID, or nullptr until the
    // first upload has been recorded. Main (render) thread only.
    int CreateTexture(uint32_t w, uint32_t h);
    void UpdateTexture(int id, const uint8_t* rgba);
    void* TextureId(int id) const;

private:
    void RecordTextureUploads(VkCommandBuffer cmd);
    void DestroyTextures();

    // One user texture: the image ImGui samples + a ring of host-visible staging buffers
    // (an upload never rewrites a buffer a frame still in flight is copying from).
    static constexpr int kStagingRing = 4;
    struct UserTexture {
        uint32_t w = 0, h = 0;
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkBuffer staging[kStagingRing] = {};
        VkDeviceMemory stagingMem[kStagingRing] = {};
        void* mapped[kStagingRing] = {};
        int next = 0;          // next staging buffer to fill
        int pending = -1;      // staging buffer waiting to be recorded (-1 none)
        bool initialized = false;  // image has been through one upload (layout defined)
        void* descriptor = nullptr;  // VkDescriptorSet from ImGui_ImplVulkan_AddTexture
    };
    std::vector<UserTexture> textures_;
    VkSampler textureSampler_ = VK_NULL_HANDLE;

    // Build the render pass / views / framebuffers over `hudImages`. Shared by Init()
    // and RecreateTarget(); tears down any previous target first.
    bool CreateTargetObjects(VkFormat hudFormat, uint32_t hudWidth, uint32_t hudHeight,
                             const std::vector<VkImage>& hudImages);
    void DestroyTargetObjects();

    bool ready_ = false;
    float metricScale_ = 1.0f;
    void AddUiFont();
    void* nativeWindow_ = nullptr;  // borrowed SDL_Window*; used to fetch the live HWND (Win32)
    // Cursor in window points from SDL motion events — a fallback source. On Windows the
    // primary source is the raw WM_MOUSEMOVE position captured by the window-proc subclass
    // (see ImGuiLayer.cpp): for the hidden workspace HWND, both the SDL poll and SDL's own
    // motion events clamp/collapse to a window edge, while the forwarded WM_MOUSEMOVE lParam
    // is the correct content-space position. -1 until the first event arrives.
    // (Read only by the SDL / desktop-Linux backends: [[maybe_unused]] for the others.)
    [[maybe_unused]] float lastMouseX_ = -1.0f;
    [[maybe_unused]] float lastMouseY_ = -1.0f;
    // Remap context cached each BeginFrame so ProcessEvent can place the corrected cursor in
    // io.MousePos *before* a button event reaches ImGui — otherwise a click latches at the
    // stale SDL position (the press lands off the widget; it takes a second click once hover
    // has caught up). rectW_ <= 0 means "not yet valid".
    [[maybe_unused]] float remapRectX_ = 0.0f, remapRectY_ = 0.0f, remapRectW_ = 0.0f, remapRectH_ = 0.0f;
    [[maybe_unused]] float remapDivW_ = 0.0f, remapDivH_ = 0.0f;

    // Pointer queue for platforms with no ImGui platform backend. Drained in BeginFrame.
    struct PointerEvent { int action; float x, y; };
    std::mutex pointerMutex_;
    std::vector<PointerEvent> pointerQueue_;
    // Touch has no hover: after a release the last-pressed widget would stay hovered and
    // WantCaptureMouse() would stay true forever, swallowing every later tap on the
    // content. So the frame after a release we park the cursor off-screen.
    bool parkPointerNextFrame_ = false;
    double lastFrameSeconds_ = -1.0;  // internal dt source when there is no platform backend

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;  // offscreen staging allocation (#78)
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t hudWidth_ = 0;
    uint32_t hudHeight_ = 0;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    std::vector<VkImageView> imageViews_;
    std::vector<VkFramebuffer> framebuffers_;

    // --- Encoded-bytes staging for an _SRGB HUD swapchain (#78).
    //
    // ImGui is a display-referred renderer: its style colours and vertex colours are
    // encoded, and its alpha blending (AA edges, panel fills, the auto-hide fade) is
    // meant to happen in that encoded space — which is exactly what a UNORM attachment
    // does. Drawing it straight into an _SRGB view would blend in linear and change
    // every glyph edge. So when the HUD swapchain is _SRGB we render ImGui into an
    // offscreen image of the SAME channel order in UNORM (pixel-identical to the old
    // path), then vkCmdCopyImage it into the swapchain image: UNORM and _SRGB of the
    // same layout are in one Vulkan format-compatibility class, so a COPY moves the
    // bytes untouched — the matched transfer for encoded content. (A blit would
    // convert and double-apply.) On the UNORM path these stay null and ImGui renders
    // directly into the swapchain image, byte for byte as before.
    // A MUTABLE_FORMAT HUD skips the staging: a UNORM view of the swapchain image stores
    // the same bytes. On Adreno the copy cost 9-12 ms of CPU a frame at 2560x1600.
    bool mutableHud_ = false;
    VkImage stagingImage_ = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory_ = VK_NULL_HANDLE;
    VkImageView stagingView_ = VK_NULL_HANDLE;
    std::vector<VkImage> hudImages_;  // borrowed; copy destinations when staging is on
};

} // namespace dxr::ui
