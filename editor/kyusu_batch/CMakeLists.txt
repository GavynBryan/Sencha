# kyusu_batch: the editor's operations without a window. Opens a level, runs a
# script of operations from a file or stdin, and answers each with one line of
# JSON (docs/plans/level-spatial-model.md, section 4.7). It also cooks a project
# (docs/editor/level-design.md, "Cooking from the command line") upgrades and
# checks its scene sources (docs/editor/scene-composition.md), and checks the
# rehearsals it keeps (docs/editor/kairo-workspace.md, "Rehearsing").
add_executable(kyusu_batch src/main.cpp src/ProjectSceneUpgrade.cpp)
target_link_libraries(kyusu_batch PRIVATE level_authoring logic_editor)
sencha_warnings(kyusu_batch)
sencha_utf8_code_page(kyusu_batch)
add_dependencies(kyusu_batch sencha_shipped_content)

set_target_properties(kyusu_batch PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
install(TARGETS kyusu_batch RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
