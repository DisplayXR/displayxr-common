# dxr::AutoRenderScale against simulated devices (auto_render_scale_cases.json, shared
# with ports to other languages; README.md has the format). Needs only
# displayxr::auto_render_scale, so the top level adds it whatever
# DISPLAYXR_BUILD_MATH_OPENXR says.
add_executable(auto_render_scale_test auto_render_scale_test.cpp)
target_link_libraries(auto_render_scale_test PRIVATE displayxr::auto_render_scale)
target_compile_definitions(auto_render_scale_test PRIVATE
    DXR_AUTO_RENDER_SCALE_CASES="${CMAKE_CURRENT_SOURCE_DIR}/auto_render_scale_cases.json")
set_target_properties(auto_render_scale_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_auto_render_scale_test COMMAND auto_render_scale_test)

# Without judgeLowering it has to behave exactly like the controller it comes from.
add_executable(auto_render_scale_reference_test auto_render_scale_reference_test.cpp gs_adaptive_scale.cpp)
target_link_libraries(auto_render_scale_reference_test PRIVATE displayxr::auto_render_scale)
set_target_properties(auto_render_scale_reference_test PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME displayxr_auto_render_scale_reference_test COMMAND auto_render_scale_reference_test)
