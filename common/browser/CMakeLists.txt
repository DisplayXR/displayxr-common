# displayxr::browser — the content browser shared by the DisplayXR viewers.
#
# Self-contained on purpose: pure C++17, no dependency, no option of the
# displayxr-common project. A host that only fetches this repo's sources (an
# Android leg that never runs the top-level CMake) takes the target alone:
#
#     add_subdirectory(${displayxr_common_SOURCE_DIR}/common/browser
#                      ${CMAKE_BINARY_DIR}/dxr_browser EXCLUDE_FROM_ALL)
#     target_link_libraries(app PRIVATE displayxr::browser)
#
# The public include root holds ONLY dxr_browser/, so linking the target adds
# no other displayxr-common header to the host's path, and the prefix cannot
# collide with a host's own browser/ folder:
#
#     #include "dxr_browser/grid_view.h"
cmake_minimum_required(VERSION 3.16)

if(TARGET displayxr_browser)
    return()
endif()

# Standalone (cmake -S common/browser): a project of its own. As a
# subdirectory of displayxr-common or of a host: the caller's project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(displayxr_browser LANGUAGES CXX)
endif()

add_library(displayxr_browser STATIC
    include/dxr_browser/browser.h
    include/dxr_browser/grid_3d.h
    include/dxr_browser/grid_view.h
    include/dxr_browser/item.h
    include/dxr_browser/layout.h
    include/dxr_browser/library.h
    include/dxr_browser/provider.h
    include/dxr_browser/thumbnail_cache.h
    include/dxr_browser/thumbnail_feeder.h
    include/dxr_browser/touch_scroller.h
    src/grid_3d.cpp
    src/grid_view.cpp
    src/layout.cpp
    src/library.cpp
    src/thumbnail_cache.cpp
    src/thumbnail_feeder.cpp
    src/touch_scroller.cpp
)
add_library(displayxr::browser ALIAS displayxr_browser)
target_include_directories(displayxr_browser PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(displayxr_browser PUBLIC cxx_std_17)
set_target_properties(displayxr_browser PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
)
