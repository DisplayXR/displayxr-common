# displayxr::browser contract tests: the library (sources, folders, kinds, sort),
# the layout rules, touch scrolling, the thumbnail slot cache, and the drawing
# seam (GridView: visible tiles, hit testing, scroll) with the thumbnail feeder, and
# the 3D grid's pure maths (grid_3d.h).
# They need only displayxr::browser (no OpenXR, no UI library, no GPU), so the
# top level adds them whatever DISPLAYXR_BUILD_MATH_OPENXR says.
foreach(_browser_test
        browser_library_test
        browser_layout_test
        browser_touch_scroller_test
        browser_thumbnail_cache_test
        browser_grid_view_test
        browser_grid_3d_test)
    add_executable(${_browser_test} ${_browser_test}.cpp)
    target_link_libraries(${_browser_test} PRIVATE displayxr::browser)
    set_target_properties(${_browser_test} PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME displayxr_${_browser_test} COMMAND ${_browser_test})
endforeach()
