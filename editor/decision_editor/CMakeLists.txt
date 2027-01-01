file(GLOB_RECURSE DECISION_EDITOR_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

file(GLOB_RECURSE DECISION_EDITOR_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# The Behavior workspace and its situation lab, linked by the application that hosts it.
add_library(decision_editor STATIC
    ${DECISION_EDITOR_SOURCES}
    ${DECISION_EDITOR_HEADERS}
)

target_link_libraries(decision_editor PUBLIC editor_common)
sencha_warnings(decision_editor)
target_include_directories(decision_editor PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
