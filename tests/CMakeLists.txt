add_executable(displayxr_math_selftest selftest.c)
target_link_libraries(displayxr_math_selftest PRIVATE displayxr::math)
set_target_properties(displayxr_math_selftest PROPERTIES C_STANDARD 11)

add_test(NAME displayxr_math_selftest COMMAND displayxr_math_selftest)

# displayxr::common smoke test (#396 W4): pure-helper checks + header-chain
# compile + link-closure proof. Runs GPU-free on the bare CI runners.
add_executable(displayxr_common_smoke common_smoke.cpp)
target_link_libraries(displayxr_common_smoke PRIVATE displayxr::common)
set_target_properties(displayxr_common_smoke PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_common_smoke COMMAND displayxr_common_smoke)

# Launch-contract tests (launch_args.h parser + policy, url_fetch.h pure
# helpers). Platform-neutral; the security negatives are the contract.
add_executable(displayxr_launch_args_test launch_args_test.cpp)
target_link_libraries(displayxr_launch_args_test PRIVATE displayxr::common)
set_target_properties(displayxr_launch_args_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_launch_args_test COMMAND displayxr_launch_args_test)

# The desktop-Linux fetcher (url_fetch.cpp, libcurl via dlopen). Live checks
# only with DXR_URL_FETCH_TEST_PORT set (CI starts url_fetch_server.py).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(displayxr_url_fetch_test url_fetch_test.cpp)
    target_link_libraries(displayxr_url_fetch_test PRIVATE displayxr::common)
    set_target_properties(displayxr_url_fetch_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_url_fetch_test COMMAND displayxr_url_fetch_test)
endif()

# dxr_view_config.h contract test (runtime #1486). Links displayxr::rules (the
# header-only, platform-neutral target the non-Windows legs consume) plus the
# header-only OpenXR / DisplayXR-extension include targets — NOT the loader:
# the C TU defines its own xrEnumerateViewConfigurations, which is what makes
# the probe loop testable on a bare CI runner. Two TUs on purpose: C11 + C++17.
add_executable(displayxr_view_config_test
    view_config_test.c
    view_config_test_cxx.cpp)
target_link_libraries(displayxr_view_config_test PRIVATE
    displayxr::rules
    displayxr_ext_headers
    ${DISPLAYXR_MATH_OPENXR})
set_target_properties(displayxr_view_config_test PROPERTIES
    C_STANDARD 11 C_STANDARD_REQUIRED ON
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_view_config_test COMMAND displayxr_view_config_test)

# robust_frame.h contract test (displayxr-demo-modelviewer#192,
# displayxr-web#327): area-weighted robust framing. Header-only, pure.
add_executable(displayxr_robust_frame_test robust_frame_test.cpp)
target_link_libraries(displayxr_robust_frame_test PRIVATE displayxr::rules)
set_target_properties(displayxr_robust_frame_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_robust_frame_test COMMAND displayxr_robust_frame_test)

# csd_titlebar contract test (displayxr-common#52): rounded-corner alpha, hit
# testing, packing, double-click. Window-system free, so it runs everywhere.
add_executable(displayxr_csd_test csd_test.cpp)
target_link_libraries(displayxr_csd_test PRIVATE displayxr::csd)
set_target_properties(displayxr_csd_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_csd_test COMMAND displayxr_csd_test)

# gltf_accessor.h contract test: every decode path and every rejection of the
# validated glTF accessor reader, driven by tinygltf-shaped structs over
# in-memory buffers (no tinygltf, no asset files). Header-only, so it links
# displayxr::rules only.
add_executable(displayxr_gltf_accessor_test gltf_accessor_test.cpp)
target_link_libraries(displayxr_gltf_accessor_test PRIVATE displayxr::rules)
set_target_properties(displayxr_gltf_accessor_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_gltf_accessor_test COMMAND displayxr_gltf_accessor_test)

# displayxr::linux_window contract test (desktop Linux only): the --platform
# parser and the capability-probe selection everywhere; with
# DXR_LW_TEST_X11=1 (CI: under xvfb-run) real X11 windows through create ->
# events -> fullscreen -> destroy.
if(TARGET displayxr::linux_window)
    add_executable(displayxr_linux_window_test linux_window_test.cpp)
    target_link_libraries(displayxr_linux_window_test PRIVATE displayxr::linux_window)
    set_target_properties(displayxr_linux_window_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_test COMMAND displayxr_linux_window_test)

    # Workspace input (dxr_workspace_input.h, pure): the routed input a content
    # app drains inside the DisplayXR workspace, as window events. Linked to the
    # window target only for its OpenXR include path; needs no display.
    add_executable(displayxr_linux_window_workspace_input_test linux_window_workspace_input_test.cpp)
    target_link_libraries(displayxr_linux_window_workspace_input_test PRIVATE displayxr::linux_window)
    target_include_directories(displayxr_linux_window_workspace_input_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux")
    set_target_properties(displayxr_linux_window_workspace_input_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_workspace_input_test COMMAND displayxr_linux_window_workspace_input_test)
endif()

# The Wayland drag lattice's table build at any output scale (pure; runs on
# every Linux leg, no display needed).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(displayxr_linux_window_lattice_test linux_window_lattice_test.cpp)
    target_include_directories(displayxr_linux_window_lattice_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux")
    set_target_properties(displayxr_linux_window_lattice_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_lattice_test COMMAND displayxr_linux_window_lattice_test)

    # This process's window out of the geometry publisher's payload
    # (dxr_wl_geom_json.h, pure): any key order, runtime#1928.
    add_executable(displayxr_linux_window_geom_json_test linux_window_geom_json_test.cpp)
    target_include_directories(displayxr_linux_window_geom_json_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux"
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux/xrt_aux")
    set_target_properties(displayxr_linux_window_geom_json_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_geom_json_test COMMAND displayxr_linux_window_geom_json_test)

    # The two Wayland scale factors (dxr_wl_scale.h, pure) in both of mutter's
    # layout modes: device px per SURFACE unit (sizing) and per STAGE px
    # (positions, the window-geometry extension's rects).
    add_executable(displayxr_linux_window_scale_test linux_window_scale_test.cpp)
    target_include_directories(displayxr_linux_window_scale_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux"
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux/xrt_aux")
    set_target_properties(displayxr_linux_window_scale_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_scale_test COMMAND displayxr_linux_window_scale_test)

    # The window-drag decisions (dxr_drag.h, pure): when an X11 / Wayland drag
    # starts and ends, and which phase-correct position an X11 drag step lands
    # on (over a model of XWayland at 200 %).
    add_executable(displayxr_linux_window_drag_test linux_window_drag_test.cpp)
    target_include_directories(displayxr_linux_window_drag_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux"
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux/xrt_aux/util")
    set_target_properties(displayxr_linux_window_drag_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_drag_test COMMAND displayxr_linux_window_drag_test)

    # Text input + file drops, the pure halves (dxr_input_text.h,
    # dxr_fd_drain.h): the text rule, UTF-8, the uri-list parser, and the
    # never-blocking pipe drain over a real pipe.
    add_executable(displayxr_linux_window_input_test linux_window_input_test.cpp)
    target_include_directories(displayxr_linux_window_input_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../common/linux")
    set_target_properties(displayxr_linux_window_input_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_linux_window_input_test COMMAND displayxr_linux_window_input_test)
endif()

# vk_frame_ring.h (frame-ring discipline, Adreno DVFS). The bare CI runners have
# no Vulkan SDK, so the test always runs the pure helpers (ring arithmetic,
# env clamp, UBO slice alignment, deferred-deletion order) via
# DXR_VK_FRAME_RING_PURE_ONLY, and additionally compile-checks the full
# VkFrameRing class (plus vk_overlay_kit.h) when Vulkan headers are found.
# GPU-free by design: nothing here creates a VkDevice.
add_executable(displayxr_vk_frame_ring_test vk_frame_ring_test.cpp)
target_link_libraries(displayxr_vk_frame_ring_test PRIVATE displayxr::rules)
find_package(Vulkan QUIET)
if(TARGET Vulkan::Headers)
    target_link_libraries(displayxr_vk_frame_ring_test PRIVATE Vulkan::Headers)
else()
    find_path(DXR_VULKAN_INCLUDE_DIR vulkan/vulkan.h
        HINTS "$ENV{VULKAN_SDK}/include" /opt/homebrew/include /usr/local/include)
    if(DXR_VULKAN_INCLUDE_DIR)
        target_include_directories(displayxr_vk_frame_ring_test PRIVATE "${DXR_VULKAN_INCLUDE_DIR}")
    endif()
endif()
set_target_properties(displayxr_vk_frame_ring_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

add_test(NAME displayxr_vk_frame_ring_test COMMAND displayxr_vk_frame_ring_test)

# dxr::CursorDepth contract test (XR_DXR_cursor_depth v5, ADR-046 Amendment 2):
# canvas UV, the footprint rule, footprint rays vs a Kooima pair, the struct
# chain order and the OS-cursor transitions. Header-only core, like the view
# config test: displayxr::rules + the header-only OpenXR / extension targets.
add_executable(displayxr_cursor_depth_test cursor_depth_test.cpp)
target_link_libraries(displayxr_cursor_depth_test PRIVATE
    displayxr::rules
    displayxr_ext_headers
    ${DISPLAYXR_MATH_OPENXR})
set_target_properties(displayxr_cursor_depth_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_cursor_depth_test COMMAND displayxr_cursor_depth_test)

# The Win32 adapter hooks and unhooks the window procedure from another thread
# while messages arrive: none may bypass the app (cursor_depth_win32.cpp).
if(WIN32)
    add_executable(displayxr_cursor_depth_win32_test cursor_depth_win32_test.cpp)
    target_link_libraries(displayxr_cursor_depth_win32_test PRIVATE displayxr::common)
    set_target_properties(displayxr_cursor_depth_win32_test PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_cursor_depth_win32_test COMMAND displayxr_cursor_depth_win32_test)
    set_tests_properties(displayxr_cursor_depth_win32_test PROPERTIES TIMEOUT 60)
endif()

# The header-only X11 adapter (cursor_depth_x11.h) compiles and links against
# Xlib wherever Xlib is installed (the Linux CI legs).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 QUIET)
    if(X11_FOUND)
        add_executable(displayxr_cursor_depth_x11_compile cursor_depth_x11_compile.cpp)
        target_link_libraries(displayxr_cursor_depth_x11_compile PRIVATE
            displayxr::rules
            displayxr_ext_headers
            ${DISPLAYXR_MATH_OPENXR}
            ${X11_LIBRARIES})
        target_include_directories(displayxr_cursor_depth_x11_compile PRIVATE ${X11_INCLUDE_DIR})
        set_target_properties(displayxr_cursor_depth_x11_compile PROPERTIES
            CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    endif()
endif()

# dxr::GamepadActionsApply contract (gamepad_actions.h): stick deadzone, rising
# edges, the trigger release latch, and on Windows the pad -> camera path in
# UpdateCameraMovement. Pure — the OpenXR-calling half is never linked in.
add_executable(displayxr_gamepad_actions_test gamepad_actions_test.cpp)
target_link_libraries(displayxr_gamepad_actions_test PRIVATE displayxr::common)
set_target_properties(displayxr_gamepad_actions_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_gamepad_actions_test COMMAND displayxr_gamepad_actions_test)

# The 2D/3D keys (mode_keys.h): Ctrl+Shift+3/2/1, bare V / 0 / 1 retired.
add_executable(displayxr_mode_keys_test mode_keys_test.cpp)
target_link_libraries(displayxr_mode_keys_test PRIVATE displayxr::common)
set_target_properties(displayxr_mode_keys_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_mode_keys_test COMMAND displayxr_mode_keys_test)

# The parallax half of the 2D/3D transition (mode_switch.h): the viewpoint
# glides to the rest pose before the 2D request fires, and back up after 3D.
add_executable(displayxr_mode_switch_test mode_switch_test.cpp)
target_link_libraries(displayxr_mode_switch_test PRIVATE displayxr::common)
set_target_properties(displayxr_mode_switch_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_mode_switch_test COMMAND displayxr_mode_switch_test)
