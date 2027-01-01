# The host the golden-image tests and the renderer A/B bench render in: a game
# module that places a camera and the goldens' figures. It lives under test/ because
# tests are its only consumers -- it is a fixture, not an example to copy.
set(_render_host_shader_headers)
function(render_host_shader source var)
    sencha_compile_shader(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/${source}" STAGE frag
                          INCLUDE_DIRS "${SENCHA_SHADER_INCLUDE_DIR}" OUTPUT_SPV _spv)
    sencha_embed_spirv(SOURCE_SPV "${_spv}" VAR_NAME ${var} OUT_HEADER _header)
    set(_render_host_shader_headers ${_render_host_shader_headers} "${_header}" PARENT_SCOPE)
endfunction()
render_host_shader(golden_displace.frag.glsl kGoldenDisplaceFragSpv)
render_host_shader(golden_params_emit.frag.glsl kGoldenParamsEmitFragSpv)

add_library(render_host MODULE RenderHostGame.cpp DecalFigure.cpp MarkFigure.cpp StillShot.cpp ${_render_host_shader_headers})
target_link_libraries(render_host PRIVATE engine)
target_include_directories(render_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
sencha_warnings(render_host)
# The fixture project (test/fixtures/content/project.senchaproj) names it game.so.
set_target_properties(render_host PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    PREFIX ""
    OUTPUT_NAME "game")
