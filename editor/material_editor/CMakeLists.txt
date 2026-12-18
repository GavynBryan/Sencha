file(GLOB_RECURSE MATERIAL_EDITOR_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE MATERIAL_EDITOR_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# Preview shader pipeline: each entry is source|stage|embedded-variable. The
# generated headers land in ${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/.
# Mesh/material rendering itself goes through the engine's MeshForwardPass;
# these cover only the editor-side backdrop.
set(MATERIAL_EDITOR_SHADERS
    "preview_backdrop.vert.glsl|vert|kPreviewBackdropVertSpv"
    "preview_backdrop.frag.glsl|frag|kPreviewBackdropFragSpv"
)

set(MATERIAL_EDITOR_GENERATED_HEADERS "")
foreach(_entry IN LISTS MATERIAL_EDITOR_SHADERS)
    string(REPLACE "|" ";" _entry "${_entry}")
    list(GET _entry 0 _file)
    list(GET _entry 1 _stage)
    list(GET _entry 2 _var)
    sencha_compile_shader(
        SOURCE     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_file}"
        STAGE      "${_stage}"
        INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/engine/shaders"
        OUTPUT_SPV _spv
    )
    sencha_embed_spirv(
        SOURCE_SPV "${_spv}"
        VAR_NAME   "${_var}"
        OUT_HEADER _header
    )
    list(APPEND MATERIAL_EDITOR_GENERATED_HEADERS "${_header}")
endforeach()

# The materials workspace, linked by the application that hosts it.
add_library(material_editor STATIC
    ${MATERIAL_EDITOR_SOURCES}
    ${MATERIAL_EDITOR_HEADERS}
    ${MATERIAL_EDITOR_GENERATED_HEADERS}
)

target_link_libraries(material_editor PUBLIC editor_common)
sencha_warnings(material_editor)
target_include_directories(material_editor
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
