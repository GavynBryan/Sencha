# Kyusu, the Sencha editor: the application entry point over the workspace
# libraries.
add_executable(kyusu
    src/main.cpp
    src/app/KyusuApp.cpp
    src/app/ProjectSession.cpp
    src/app/SynthesizedInput.cpp
    src/app/WorkspaceKinds.cpp
)

target_link_libraries(kyusu PRIVATE level_editor material_editor data_editor animation_editor ability_editor logic_editor decision_editor particle_editor ui_preview project_browser)
sencha_warnings(kyusu)
sencha_utf8_code_page(kyusu)
add_dependencies(kyusu sencha_shipped_content)
target_include_directories(kyusu PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

sencha_program_resources(kyusu NAME "Kyusu" VERSION "${PROJECT_VERSION}"
    ICON "${CMAKE_CURRENT_SOURCE_DIR}/../branding/kyusu.ico")

# Install into the SDK (engine-roadmap.md: SDK boundary, shipped). RPATH matches the
# app's bin/ + lib/ layout.
set_target_properties(kyusu PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
install(TARGETS kyusu RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
