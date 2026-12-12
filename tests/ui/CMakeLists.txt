# displayxr::ui_layout contract tests: the viewer kit's layout laid out headless at the
# proposal's widths (360, 600, 900, 1280, 1920 dp) and short heights, desktop and
# touch, with and without insets -- no overlaps, nothing outside the safe area, minimum
# sizes, every control reachable -- plus size classes, auto-hide, sheets, the mini dock
# and the 2D/3D switch's wiring. No ImGui, no GPU: runs on every runner.
#
# DXR_UI_LAYOUT_SVG_DIR=<dir> also writes each layout as an SVG (a picture to compare
# with the mockups).
add_executable(ui_layout_test ui_layout_test.cpp)
target_link_libraries(ui_layout_test PRIVATE displayxr::ui_layout)
set_target_properties(ui_layout_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_ui_layout_test COMMAND ui_layout_test)
