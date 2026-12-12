# displayxr::ui -- the responsive control kit shared by the DisplayXR viewers.
#
# Two targets, so the rules can be tested (and used) without a GPU:
#
#   displayxr::ui_layout  pure C++17, no dependency: theme tokens, size classes, dp and
#                         safe-area insets, the controls-as-data model, the layout with
#                         priority folding (top bar, dock, merged short bar, mini dock,
#                         sheets), auto-hide timing, the 2D/3D switch's wiring to
#                         dxr::ModeSwitch. Builds everywhere, incl. the Android NDK.
#   displayxr::ui         Dear ImGui (v1.91.5, fetched) + Vulkan: the ImGui HUD layer,
#                         icons, text fitting and the dark-glass style promoted from the
#                         media player, plus dxr::ui::Chrome, which draws the layout.
#                         Built when Vulkan headers are found (or on Android).
#
# Self-contained like common/browser: a host that only fetches this repo's sources takes
# it alone:
#
#     add_subdirectory(${displayxr_common_SOURCE_DIR}/common/ui
#                      ${CMAKE_BINARY_DIR}/dxr_ui EXCLUDE_FROM_ALL)
#     target_link_libraries(app PRIVATE displayxr::ui)
#
# Public includes are "dxr_ui/<file>.h" plus Dear ImGui's own ("imgui.h",
# "imgui_impl_vulkan.h"). The host must not compile Dear ImGui itself: it links the
# kit's (target displayxr_imgui). A host with its own ImGui build sets
# DXR_UI_IMGUI_TARGET to that target instead (same version, Vulkan backend).
#
# Options:
#   DXR_UI_IMGUI_SDL3   ON: the ImGui layer pumps SDL3 (the media player's desktop legs);
#                       the host provides SDL3::SDL3 and compiles imgui_impl_sdl3.
#   DXR_UI_IMGUI_DXRWIN ON: the ImGui layer takes displayxr::linux_window events.
cmake_minimum_required(VERSION 3.16)

if(TARGET displayxr_ui_layout)
    return()
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(displayxr_ui LANGUAGES C CXX)
endif()

set(DXR_UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
get_filename_component(DXR_UI_COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# ---------------------------------------------------------------- ui_layout
add_library(displayxr_ui_layout STATIC
    include/dxr_ui/auto_hide.h
    include/dxr_ui/glyph.h
    include/dxr_ui/layout.h
    include/dxr_ui/mode_switch_control.h
    include/dxr_ui/scale.h
    include/dxr_ui/size_class.h
    include/dxr_ui/theme.h
    src/layout.cpp
)
add_library(displayxr::ui_layout ALIAS displayxr_ui_layout)
target_include_directories(displayxr_ui_layout PUBLIC
    $<BUILD_INTERFACE:${DXR_UI_DIR}/include>
    $<INSTALL_INTERFACE:include>)
# mode_switch_control.h reaches displayxr-common's header-only mode_switch.h by a relative
# path, so the rest of common/ never lands on a host's include path.
target_compile_features(displayxr_ui_layout PUBLIC cxx_std_17)
set_target_properties(displayxr_ui_layout PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)

# ---------------------------------------------------------------- ui (ImGui + Vulkan)
option(DXR_UI_IMGUI_SDL3 "displayxr::ui: the ImGui layer pumps SDL3" OFF)
option(DXR_UI_IMGUI_DXRWIN "displayxr::ui: the ImGui layer takes displayxr::linux_window events" OFF)
set(DXR_UI_IMGUI_TARGET "" CACHE STRING "An existing Dear ImGui target to use instead of the kit's own")

set(_dxr_ui_vulkan "")
if(ANDROID)
    set(_dxr_ui_vulkan vulkan)  # the NDK's libvulkan.so; headers are in the sysroot
elseif(TARGET Vulkan::Headers)
    set(_dxr_ui_vulkan Vulkan::Headers)
elseif(TARGET Vulkan::Vulkan)
    set(_dxr_ui_vulkan Vulkan::Vulkan)
else()
    find_package(Vulkan QUIET)
    if(TARGET Vulkan::Headers)
        set(_dxr_ui_vulkan Vulkan::Headers)
    elseif(TARGET Vulkan::Vulkan)
        set(_dxr_ui_vulkan Vulkan::Vulkan)
    endif()
endif()

if(NOT _dxr_ui_vulkan)
    message(STATUS "displayxr::ui: no Vulkan headers found -- building displayxr::ui_layout only")
    return()
endif()

if(DXR_UI_IMGUI_TARGET)
    set(_dxr_ui_imgui ${DXR_UI_IMGUI_TARGET})
elseif(TARGET displayxr_imgui)
    set(_dxr_ui_imgui displayxr_imgui)
else()
    include(FetchContent)
    FetchContent_Declare(dxr_ui_imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        v1.91.5
        GIT_SHALLOW    TRUE)
    FetchContent_GetProperties(dxr_ui_imgui)
    if(NOT dxr_ui_imgui_POPULATED)
        FetchContent_Populate(dxr_ui_imgui)
    endif()
    add_library(displayxr_imgui STATIC
        ${dxr_ui_imgui_SOURCE_DIR}/imgui.cpp
        ${dxr_ui_imgui_SOURCE_DIR}/imgui_draw.cpp
        ${dxr_ui_imgui_SOURCE_DIR}/imgui_tables.cpp
        ${dxr_ui_imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${dxr_ui_imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    target_include_directories(displayxr_imgui PUBLIC
        ${dxr_ui_imgui_SOURCE_DIR} ${dxr_ui_imgui_SOURCE_DIR}/backends)
    target_link_libraries(displayxr_imgui PUBLIC ${_dxr_ui_vulkan})
    set_target_properties(displayxr_imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set(_dxr_ui_imgui displayxr_imgui)
    set(DXR_UI_IMGUI_SOURCE_DIR "${dxr_ui_imgui_SOURCE_DIR}" CACHE INTERNAL "Dear ImGui sources the kit built")
endif()

# The UI font (Inter SemiBold, OFL-1.1, fonts/inter/) compiled in as dxr_ui_font.h, the
# media player's cmake/UiFont.cmake recipe: no font file to ship.
set(_dxr_ui_font "${DXR_UI_DIR}/fonts/inter/Inter-SemiBold.ttf")
set(_dxr_ui_font_dir "${CMAKE_CURRENT_BINARY_DIR}/dxr_ui_font")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_dxr_ui_font}")
if(NOT EXISTS "${_dxr_ui_font_dir}/dxr_ui_font.h" OR "${_dxr_ui_font}" IS_NEWER_THAN "${_dxr_ui_font_dir}/dxr_ui_font.h")
    file(READ "${_dxr_ui_font}" _hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
    string(REPEAT "0x..," 32 _row)
    string(REGEX REPLACE "(${_row})" "\\1\n" _bytes "${_bytes}")
    file(CONFIGURE OUTPUT "${_dxr_ui_font_dir}/dxr_ui_font.h" @ONLY
         CONTENT "static const unsigned char kUiFontTtf[] = {\n${_bytes}};\n")
endif()

add_library(displayxr_ui STATIC
    include/dxr_ui/chrome.h
    include/dxr_ui/icons.h
    include/dxr_ui/imgui_layer.h
    include/dxr_ui/log.h
    include/dxr_ui/style.h
    include/dxr_ui/text.h
    include/dxr_ui/ui_scale.h
    src/chrome.cpp
    src/icons.cpp
    src/imgui_layer.cpp
    src/log.cpp
    src/style.cpp
    src/text.cpp
)
add_library(displayxr::ui ALIAS displayxr_ui)
target_include_directories(displayxr_ui PRIVATE "${_dxr_ui_font_dir}" "${DXR_UI_COMMON_DIR}")  # vk_frame_ring.h
target_link_libraries(displayxr_ui PUBLIC displayxr_ui_layout ${_dxr_ui_imgui} ${_dxr_ui_vulkan})
if(ANDROID)
    target_link_libraries(displayxr_ui PUBLIC log)
endif()
if(DXR_UI_IMGUI_SDL3)
    target_compile_definitions(displayxr_ui PUBLIC DXR_UI_IMGUI_SDL)
endif()
if(DXR_UI_IMGUI_DXRWIN)
    target_compile_definitions(displayxr_ui PUBLIC DXR_UI_IMGUI_DXRWIN)
endif()
set_target_properties(displayxr_ui PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
