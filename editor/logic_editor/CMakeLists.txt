file(GLOB_RECURSE LOGIC_EDITOR_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE LOGIC_EDITOR_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# The Kairo workspace, and what a logic graph adds to its sheet, linked by the application that hosts it.
add_library(logic_editor STATIC
    ${LOGIC_EDITOR_SOURCES}
    ${LOGIC_EDITOR_HEADERS}
)

target_link_libraries(logic_editor PUBLIC editor_common)
sencha_warnings(logic_editor)
target_include_directories(logic_editor PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
