include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
)

# Prevent GoogleTest from overriding compiler/linker options on Windows.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

# Keep GoogleTest out of the SDK install (engine-roadmap.md: SDK boundary, shipped): it is
# a test-only dependency, not part of the published engine product.
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

# Shared by every test binary: the bench recorder and the allocation counter.
# The counter replaces the program's allocation functions, so only a binary
# whose tests read it links it.
add_library(test_allocation_counter STATIC support/AllocationCounter.cpp)
target_include_directories(test_allocation_counter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/support)
sencha_warnings(test_allocation_counter)

# In place of gtest_main: each test program gets a temp folder of its own.
add_library(test_main STATIC support/TestMain.cpp)
target_link_libraries(test_main PUBLIC GTest::gtest)
sencha_warnings(test_main)

file(GLOB_RECURSE CORE_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/core/*.cpp
)
foreach(_removed_ecs_test
    "/core/DataBatchTests.cpp$"
    "/core/InstanceRegistryTests.cpp$"
)
    list(FILTER CORE_TEST_SOURCES EXCLUDE REGEX "${_removed_ecs_test}")
endforeach()

file(GLOB_RECURSE MATH_GEOMETRY_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/math_geometry/*.cpp
)

file(GLOB_RECURSE ENGINE_FEATURE_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/engine_features/*.cpp
)

file(GLOB_RECURSE RUNTIME_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/*.cpp
)
# Reads glibc's heap totals, and only scripts/bench_replication.sh runs it.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(FILTER RUNTIME_TEST_SOURCES EXCLUDE REGEX "/EntityReplicationBench\\.cpp$")
endif()

if(NOT SENCHA_ENABLE_DEBUG_UI)
    list(FILTER RUNTIME_TEST_SOURCES EXCLUDE REGEX "/Debug(Overlay|Window)[A-Za-z]*Tests\\.cpp$")
endif()

file(GLOB_RECURSE ECS_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/ecs/*.cpp
)

file(GLOB_RECURSE JOBS_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/jobs/*.cpp
)

file(GLOB_RECURSE PHYSICS_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/physics/*.cpp
)

file(GLOB_RECURSE NAVIGATION_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/navigation/*.cpp
)

file(GLOB_RECURSE SPATIAL_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/spatial/*.cpp
)

file(GLOB_RECURSE BRUSH_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/brush/*.cpp
)

file(GLOB_RECURSE LEVEL_COOK_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/level_cook/*.cpp
)

file(GLOB_RECURSE LEVEL_AUTHORING_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/level_authoring/*.cpp
)

file(GLOB_RECURSE FRAMEWORK_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/framework/*.cpp
)

file(GLOB_RECURSE EDITOR_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/editor/*.cpp
)

file(GLOB_RECURSE NET_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/net/*.cpp
)

file(GLOB_RECURSE PARTICIPANT_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/participant/*.cpp
)

add_executable(core_tests ${CORE_TEST_SOURCES})
target_link_libraries(core_tests PRIVATE sencha::cook app_development_launch test_allocation_counter test_main)
# A test decodes what the texture cook encoded.
target_include_directories(core_tests SYSTEM PRIVATE
    $<TARGET_PROPERTY:sencha_cook_thirdparty,INTERFACE_INCLUDE_DIRECTORIES>)
# The component-codegen golden fixture is included by logical path.
target_include_directories(core_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# Committed content lives in the source tree, not beside the test binary.
target_compile_definitions(core_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
# Their own copy of what the engine keeps to itself: some link what only that build has.
if(SENCHA_ENABLE_RENDER_PROFILING)
    target_compile_definitions(core_tests PRIVATE SENCHA_ENABLE_RENDER_PROFILING)
endif()
get_target_property(_engine_component_index sencha_engine SENCHA_COMPONENT_INDEX)
target_compile_definitions(core_tests PRIVATE
    SENCHA_ENGINE_COMPONENT_INDEX="${_engine_component_index}")

add_executable(math_geometry_tests ${MATH_GEOMETRY_TEST_SOURCES})
target_link_libraries(math_geometry_tests PRIVATE sencha_engine test_main)

set(SENCHA_TEST_TARGETS core_tests math_geometry_tests)

if(RUNTIME_TEST_SOURCES)
    add_executable(runtime_tests ${RUNTIME_TEST_SOURCES})
    target_link_libraries(runtime_tests PRIVATE sencha::testing test_allocation_counter test_main)
    list(APPEND SENCHA_TEST_TARGETS runtime_tests)

    # A real loadable game module for the S2 boundary integration test. MODULE so
    # it is dlopen-only; hidden visibility — only SenchaCreateGameModule exported.
    add_library(test_game_module MODULE module/TestGameModule.cpp)
    target_include_directories(test_game_module PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(test_game_module PRIVATE sencha_engine)
    sencha_warnings(test_game_module)
    set_target_properties(test_game_module PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        PREFIX "")
    add_dependencies(runtime_tests test_game_module)
    target_compile_definitions(runtime_tests PRIVATE
        TEST_GAME_MODULE_PATH="$<TARGET_FILE:test_game_module>"
        TEST_ENGINE_LIB_PATH="$<TARGET_FILE:sencha_engine>")

    # GCC marks template statics unique, which pins a module in memory after
    # dlclose; without that this one really is unmapped.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_library(test_logging_module MODULE module/LoggingModule.cpp)
        target_link_libraries(test_logging_module PRIVATE sencha_engine)
        target_compile_options(test_logging_module PRIVATE -fno-gnu-unique)
        sencha_warnings(test_logging_module)
        set_target_properties(test_logging_module PROPERTIES
            CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON PREFIX "")
        add_dependencies(runtime_tests test_logging_module)
        target_compile_definitions(runtime_tests PRIVATE
            TEST_LOGGING_MODULE_PATH="$<TARGET_FILE:test_logging_module>")
    endif()
endif()

# Two-process hosting coverage runs the shipping host binary against the arena
# template's module -- the one whose point is a session -- so it needs both
# built and needs to know where they landed. Without them the cases skip rather
# than fail: a configuration that builds no arena has nothing to host.
if(TARGET runtime_tests AND TARGET app AND TARGET arena_game)
    add_dependencies(runtime_tests app arena_game)
    target_compile_definitions(runtime_tests PRIVATE
        TEST_APP_PATH="$<TARGET_FILE:app>"
        TEST_ARENA_MODULE_PATH="$<TARGET_FILE:arena_game>")
endif()
if(TARGET runtime_tests)
    # Committed content and fixture roots live in the source tree.
    target_compile_definitions(runtime_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
endif()

if(ENGINE_FEATURE_TEST_SOURCES)
    add_executable(engine_feature_tests ${ENGINE_FEATURE_TEST_SOURCES})
    target_link_libraries(engine_feature_tests PRIVATE sencha_engine test_main)
    list(APPEND SENCHA_TEST_TARGETS engine_feature_tests)
endif()

if(ECS_TEST_SOURCES)
    add_executable(ecs_tests ${ECS_TEST_SOURCES})
    target_link_libraries(ecs_tests PRIVATE sencha_engine test_main)
    list(APPEND SENCHA_TEST_TARGETS ecs_tests)
endif()

if(BRUSH_TEST_SOURCES AND TARGET level_authoring)
    # The brush geometry kernel is pure (math-only, no UI). Static-library
    # linking pulls only the objects these tests actually reference, so the
    # binary stays as lean as the hand-listed source set it replaced.
    add_executable(brush_tests ${BRUSH_TEST_SOURCES})
    target_include_directories(brush_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(brush_tests PRIVATE level_authoring test_main)
    list(APPEND SENCHA_TEST_TARGETS brush_tests)
endif()

if(JOBS_TEST_SOURCES)
    add_executable(jobs_tests ${JOBS_TEST_SOURCES})
    target_link_libraries(jobs_tests PRIVATE sencha_engine test_main)
    list(APPEND SENCHA_TEST_TARGETS jobs_tests)
endif()

# The Jolt backend is firewalled inside sencha_engine, so the tests see engine physics types and never a JPH header.
if(PHYSICS_TEST_SOURCES)
    add_executable(physics_tests ${PHYSICS_TEST_SOURCES})
    target_link_libraries(physics_tests PRIVATE sencha::cook test_main)
    list(APPEND SENCHA_TEST_TARGETS physics_tests)
endif()

# Recast and Detour are firewalled inside sencha_engine, so the tests exercise Sencha navigation types and never a
# backend header.
if(NAVIGATION_TEST_SOURCES)
    add_executable(navigation_tests ${NAVIGATION_TEST_SOURCES})
    target_link_libraries(navigation_tests PRIVATE sencha::cook test_main)
    list(APPEND SENCHA_TEST_TARGETS navigation_tests)
endif()

# Spatial queries: candidate evaluation and sight over real cooked navigation and
# a real physics scene, both reached through the engine only.
if(SPATIAL_TEST_SOURCES)
    add_executable(spatial_tests ${SPATIAL_TEST_SOURCES})
    target_link_libraries(spatial_tests PRIVATE sencha::cook test_main)
    list(APPEND SENCHA_TEST_TARGETS spatial_tests)
endif()

# Links no editor, so a level cook that comes to need one stops linking here.
if(LEVEL_COOK_TEST_SOURCES AND TARGET sencha_level)
    add_executable(level_cook_tests ${LEVEL_COOK_TEST_SOURCES})
    target_include_directories(level_cook_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/templates/arena/src
        ${CMAKE_SOURCE_DIR}/templates/arena)
    target_link_libraries(level_cook_tests PRIVATE sencha::level test_main)
    # The arena template's components are compiled here, so their metadata is
    # generated here, as the module generates it for itself. The arena's
    # vocabulary is the FPS's plus the turret, so this one list cooks both
    # templates' content -- which the cook fixtures below do.
    sencha_generate_component_metadata(level_cook_tests
        REGISTRATION
        INCLUDE_ROOT ${CMAKE_SOURCE_DIR}/templates/arena
        HEADERS ${CMAKE_SOURCE_DIR}/templates/arena/src/ArenaScoreboard.h
                ${CMAKE_SOURCE_DIR}/templates/arena/samples/turret/TurretMount.h)
    # The shipped prefabs are content under test: a case reads them from the
    # checkout rather than restating them.
    target_compile_definitions(level_cook_tests PRIVATE
        SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    list(APPEND SENCHA_TEST_TARGETS level_cook_tests)
endif()

# The editor's commands, selection and view over a level.
if(LEVEL_AUTHORING_TEST_SOURCES AND TARGET level_authoring)
    add_executable(level_authoring_tests ${LEVEL_AUTHORING_TEST_SOURCES})
    target_link_libraries(level_authoring_tests PRIVATE level_authoring test_main)
    target_compile_definitions(level_authoring_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    list(APPEND SENCHA_TEST_TARGETS level_authoring_tests)
endif()

if(FRAMEWORK_TEST_SOURCES)
    # The templates' GUI-free systems and the examples' schedule composition
    # are linked directly (the brush_tests and editor_tests discipline), so a
    # bad After edge fails under ctest instead of only on a Debug boot.
    #
    add_executable(framework_tests
        ${FRAMEWORK_TEST_SOURCES}
        ${CMAKE_SOURCE_DIR}/templates/horror/src/TankSteeringSystem.cpp
        ${CMAKE_SOURCE_DIR}/example/CubeDemo/CubeDemoSystems.cpp
        ${CMAKE_SOURCE_DIR}/example/CubeDemo/CubeDemoScene.cpp
        ${CMAKE_SOURCE_DIR}/example/CubeDemo/FreeCamera.cpp)
    target_include_directories(framework_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support
        ${CMAKE_SOURCE_DIR}/templates/horror/src)
    target_link_libraries(framework_tests PRIVATE sencha_engine test_main)
    # The template's shipped gameplay data lives in the source tree, so the
    # authored assets can be validated against the schemas that load them.
    target_compile_definitions(framework_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    list(APPEND SENCHA_TEST_TARGETS framework_tests)
endif()

# Editor headless tests. Editor code that is GUI/Vulkan-free (the pure gizmo and
# selection math) is compiled and tested directly, linking only the engine for
# its math headers -- the brush_tests discipline. GUI-coupled editor code (ImGui,
# render passes) is out of scope for headless tests by construction.
if(EDITOR_TEST_SOURCES AND TARGET level_authoring)
    add_executable(editor_process_probe editor_process/ProcessProbe.cpp)
    sencha_warnings(editor_process_probe)
    # Every editor tree arrives as a library. Static linking pulls only the
    # objects a test references, so a test of a document set or a file operation
    # does not drag in the panels beside it; including a shell-only header (a
    # panel) without compiling it is what the libraries' include paths allow.
    add_executable(editor_tests ${EDITOR_TEST_SOURCES})
    # The previewer's tests open the shipped documents from the source tree
    # with their sidecars.
    target_link_libraries(editor_tests PRIVATE
        level_authoring ui_preview_authoring animation_authoring ability_authoring particle_authoring
        material_editor data_editor ability_editor logic_editor decision_editor project_browser sencha::testing test_main)
    target_include_directories(editor_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_compile_definitions(editor_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    target_compile_definitions(editor_tests PRIVATE
        TEST_PROCESS_PROBE_PATH="$<TARGET_FILE:editor_process_probe>")
    add_dependencies(editor_tests editor_process_probe)
    list(APPEND SENCHA_TEST_TARGETS editor_tests)
endif()

# The headless operations host end to end: a fixture level in, one line of JSON
# per script line out, and no answer an error.
if(TARGET kyusu_batch)
    add_test(NAME kyusu_batch.AnswersAFixtureLevel
        COMMAND kyusu_batch
            --level "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/assets/levels/box.sscene"
            --script "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/operations/level_queries.txt")
    set_tests_properties(kyusu_batch.AnswersAFixtureLevel PROPERTIES
        PASS_REGULAR_EXPRESSION "\"operation\":\"query.near\",\"status\":\"ok\""
        FAIL_REGULAR_EXPRESSION "\"status\":\"error\"")
    # A world opens at its start zone, whatever anyone last focused.
    add_test(NAME kyusu_batch.OpensAWorldAtItsStartZone
        COMMAND kyusu_batch
            --project "${CMAKE_SOURCE_DIR}/templates/fps/project.senchaproj"
            --world "${CMAKE_SOURCE_DIR}/templates/fps/assets/traversal3.sworld"
            --script "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/operations/level_queries.txt")
    set_tests_properties(kyusu_batch.OpensAWorldAtItsStartZone PROPERTIES
        PASS_REGULAR_EXPRESSION "\"document\":\"asset://levels/zone_1.sscene\""
        FAIL_REGULAR_EXPRESSION "\"status\":\"error\"")
    # One run writes a proposal file; a second opens it into a draft and accepts it.
    add_test(NAME kyusu_batch.WritesAProposal
        COMMAND kyusu_batch
            --project "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/project.senchaproj"
            --level "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/assets/levels/box.sscene"
            --script "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/operations/propose_rename.txt"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(kyusu_batch.WritesAProposal PROPERTIES
        FIXTURES_SETUP kyusu_batch_proposal
        PASS_REGULAR_EXPRESSION "\"operation\":\"draft.save\",\"status\":\"ok\""
        FAIL_REGULAR_EXPRESSION "\"status\":\"(error|refused)\"")
    add_test(NAME kyusu_batch.AcceptsAProposal
        COMMAND kyusu_batch
            --project "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/project.senchaproj"
            --level "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/assets/levels/box.sscene"
            --script "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/operations/accept_proposal.txt"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    # The skill an agent reads its vocabulary from is generated from the registry.
    add_test(NAME kyusu_batch.SkillReferenceIsCurrent
        COMMAND "${CMAKE_COMMAND}"
            -DBATCH=$<TARGET_FILE:kyusu_batch>
            -DEXPECTED=${CMAKE_SOURCE_DIR}/.claude/skills/kyusu-level/reference.md
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckOperationReference.cmake")
    set_tests_properties(kyusu_batch.AcceptsAProposal PROPERTIES
        FIXTURES_REQUIRED kyusu_batch_proposal
        PASS_REGULAR_EXPRESSION "\"operation\":\"entity.describe\",\"status\":\"ok\""
        FAIL_REGULAR_EXPRESSION "\"status\":\"(error|refused)\"")
    add_test(NAME kyusu_batch.UpgradesAndChecksAProjectsScenes
        COMMAND "${CMAKE_COMMAND}"
            -DBATCH=$<TARGET_FILE:kyusu_batch>
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/scene_upgrade_project
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckSceneUpgrade.cmake")
    add_test(NAME kyusu_batch.ChecksTheRehearsalsAProjectKeeps
        COMMAND "${CMAKE_COMMAND}"
            -DBATCH=$<TARGET_FILE:kyusu_batch>
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/rehearsal_project
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckRehearsals.cmake")
    if(TARGET fps_game)
        add_test(NAME kyusu_batch.CooksAProjectWithItsGameModule
            COMMAND "${CMAKE_COMMAND}"
                -DBATCH=$<TARGET_FILE:kyusu_batch>
                -DMODULE=$<TARGET_FILE:fps_game>
                -DPROJECT=${CMAKE_SOURCE_DIR}/templates/fps
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cook_project
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckProjectCook.cmake")
    endif()
endif()

# The transport, protocol, and channel layers. Their own target because they
# need no world, no graphics, and no content: the fuzz and impairment suites run
# in a fraction of a second and are the ones worth running on every change.
if(NET_TEST_SOURCES)
    add_executable(net_tests ${NET_TEST_SOURCES})
    target_link_libraries(net_tests PRIVATE sencha_engine test_main)
    list(APPEND SENCHA_TEST_TARGETS net_tests)
endif()

# The renderer's only pixel-level coverage: renders scenes through the shipped
# host and compares against committed reference images. Its own target because
# it is the one suite that needs a GPU and a display, and because it drives a
# separate process rather than linking what it tests. It skips, rather than
# fails, where it cannot run.
file(GLOB_RECURSE RENDER_GOLDEN_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/render_golden/*.cpp
)
if(RENDER_GOLDEN_TEST_SOURCES)
    # The host it renders in: a game module that places a camera and nothing
    # else. A fixture, not an example, so it lives beside the tests that use it.
    add_subdirectory(fixtures/render_host)
    add_executable(render_golden_tests ${RENDER_GOLDEN_TEST_SOURCES})
    target_link_libraries(render_golden_tests PRIVATE sencha_engine volk::volk test_main)
    target_include_directories(render_golden_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_compile_definitions(render_golden_tests PRIVATE
        SENCHA_GOLDEN_APP="$<TARGET_FILE:app>"
        SENCHA_GOLDEN_MODULE="$<TARGET_FILE:render_host>"
        SENCHA_GOLDEN_CONTENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content"
        SENCHA_GOLDEN_REFERENCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/render_golden/references"
        SENCHA_GOLDEN_COOK="$<TARGET_FILE:level_cook_tests>"
        SENCHA_GOLDEN_EDITOR="$<TARGET_FILE:kyusu>")
    # The host, its game module, and the cook have to exist before a
    # scene renders; the test cooks its own fixtures.
    add_dependencies(render_golden_tests app render_host level_cook_tests kyusu)
    list(APPEND SENCHA_TEST_TARGETS render_golden_tests)
endif()

# A shader that takes the depth convention from several includes has to compile: building
# this is the check, there is nothing to run.
sencha_compile_shader(
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shaders/depth_includes.vert.glsl"
    STAGE vert
    INCLUDE_DIRS "${SENCHA_SHADER_INCLUDE_DIR}"
    OUTPUT_SPV _depth_includes_spv
)
add_custom_target(shader_include_check ALL DEPENDS "${_depth_includes_spv}")

# Several windows through one renderer, against a real device. Like the golden
# images it needs a display, and skips where there is none.
file(GLOB_RECURSE PRESENTATION_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/presentation/*.cpp
)
if(PRESENTATION_TEST_SOURCES)
    add_executable(presentation_tests ${PRESENTATION_TEST_SOURCES})
    target_link_libraries(presentation_tests PRIVATE sencha_engine volk::volk test_main)
    target_include_directories(presentation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support
                               ${CMAKE_BINARY_DIR}/engine/generated)
    list(APPEND SENCHA_TEST_TARGETS presentation_tests)
endif()

# Per-template composition proofs. Each template's cases load its built module
# through the real module path and run the engine headless against its content;
# a template that is not in SENCHA_BUILD_TEMPLATES has its cases skip.
file(GLOB TEMPLATE_TEST_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/*.cpp
)
if(TEMPLATE_TEST_SOURCES AND TARGET level_cook_tests)
    # The arena's authored score API is compiled here as well as into its
    # module, so a case can hold the generated contract against the one
    # content was authored for -- something a hidden-visibility module cannot
    # be asked.
    add_executable(template_tests ${TEMPLATE_TEST_SOURCES}
        ${CMAKE_SOURCE_DIR}/templates/arena/src/ArenaScore.cpp)
    target_link_libraries(template_tests PRIVATE sencha_engine test_main)
    target_compile_definitions(template_tests PRIVATE SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    target_include_directories(template_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/templates/arena/src
        ${CMAKE_SOURCE_DIR}/templates/arena)
    sencha_generate_component_metadata(template_tests
        REGISTRATION
        INCLUDE_ROOT ${CMAKE_SOURCE_DIR}/templates/arena
        HEADERS ${CMAKE_SOURCE_DIR}/templates/arena/src/ArenaScoreboard.h
        API_HEADERS ${CMAKE_SOURCE_DIR}/templates/arena/src/ArenaScore.h)
    foreach(_template IN LISTS SENCHA_BUILD_TEMPLATES)
        if(TARGET ${_template}_game)
            string(TOUPPER "${_template}" _upper)
            add_dependencies(template_tests ${_template}_game)
            target_compile_definitions(template_tests PRIVATE
                TEST_${_upper}_MODULE_PATH="$<TARGET_FILE:${_template}_game>")
        endif()
    endforeach()
    list(APPEND SENCHA_TEST_TARGETS template_tests)
    # Each template's content, cooked so its case can load it. The arena's is
    # cooked by the TemplateHostMap fixture below, which the two-process tests
    # share.
    if(TARGET fps_game)
        add_test(NAME CookFpsTemplateContent
            COMMAND level_cook_tests --gtest_filter=CookLevel.Generate)
        set_tests_properties(CookFpsTemplateContent PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_LEVEL=${CMAKE_SOURCE_DIR}/templates/fps/assets/levels/room_2.sscene,${CMAKE_SOURCE_DIR}/templates/fps/assets/levels/bumper.sscene,${CMAKE_SOURCE_DIR}/templates/fps/assets/levels/nav_corner.sscene,${CMAKE_SOURCE_DIR}/templates/fps/assets/prefabs/player_pawn.sscene,${CMAKE_SOURCE_DIR}/templates/fps/assets/prefabs/bolt.sscene;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        add_test(NAME CookFpsTemplateWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsTemplateWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/traversal3.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        # The same zones with overlapping bounds, so a test can tell a zone the
        # bounds pick from the one a body's focus stands in.
        add_test(NAME CookFpsTemplateOverlapWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsTemplateOverlapWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/traversal3_overlap.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        # The spatial portal demo (docs/renderer/linked-views.md, "Demo").
        add_test(NAME CookFpsPortalDemoWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsPortalDemoWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/portal_demo.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        # Openings in a floor and a ceiling (docs/zone/links.md, "Openings in a floor").
        add_test(NAME CookFpsFloorOpeningWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsFloorOpeningWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/floor_opening.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        # A drop through a floor that flies out of a wall (docs/zone/links.md, "Crossing upright").
        add_test(NAME CookFpsMomentumWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsMomentumWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/momentum.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
        # A doorway onto a wall and one back to the floor (docs/zone/links.md, "Carrying gravity").
        add_test(NAME CookFpsCarriedDoorwayWorld
            COMMAND level_cook_tests --gtest_filter=CookWorld.Generate)
        set_tests_properties(CookFpsCarriedDoorwayWorld PROPERTIES
            FIXTURES_SETUP TemplateContent
            RESOURCE_LOCK FpsTemplateCook
            ENVIRONMENT
                "SENCHA_COOK_WORLD=${CMAKE_SOURCE_DIR}/templates/fps/assets/carried_doorway.sworld;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/fps/assets")
    endif()
    # The fps content as a shipped game has it: a package for each group.
    if(TARGET fps_game)
        set(_fps_packages "${CMAKE_CURRENT_BINARY_DIR}/packages/fps")
        target_compile_definitions(template_tests PRIVATE TEST_FPS_PACKAGES="${_fps_packages}")
        foreach(_group shared client)
            add_test(NAME PackageFpsTemplate_${_group}
                COMMAND sencha package "${CMAKE_SOURCE_DIR}/templates/fps/assets" "${_fps_packages}/${_group}.spak"
                        --project "${CMAKE_SOURCE_DIR}/templates/fps/project.senchaproj" --group ${_group})
            set_tests_properties(PackageFpsTemplate_${_group} PROPERTIES
                FIXTURES_SETUP "TemplateContent;ShippedPackages_fps"
                RESOURCE_LOCK FpsTemplateCook
                DEPENDS "CookFpsTemplateContent;CookFpsTemplateWorld;CookFpsTemplateOverlapWorld;CookFpsPortalDemoWorld;CookFpsFloorOpeningWorld;CookFpsMomentumWorld;CookFpsCarriedDoorwayWorld")
        endforeach()
    endif()
    foreach(_template platformer horror)
        if(TARGET ${_template}_game)
            add_test(NAME Cook${_template}TemplateContent
                COMMAND level_cook_tests --gtest_filter=CookLevel.Generate)
            set_tests_properties(Cook${_template}TemplateContent PROPERTIES
                FIXTURES_SETUP TemplateContent
                ENVIRONMENT
                    "SENCHA_COOK_LEVEL=${CMAKE_SOURCE_DIR}/templates/${_template}/assets/levels/${_template}_room.sscene,${CMAKE_SOURCE_DIR}/templates/${_template}/assets/prefabs/${_template}_pawn.sscene;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/${_template}/assets")
        endif()
    endforeach()
    if(TARGET blank_game)
        add_test(NAME CookBlankTemplateContent
            COMMAND level_cook_tests --gtest_filter=CookLevel.Generate)
        set_tests_properties(CookBlankTemplateContent PROPERTIES
            FIXTURES_SETUP TemplateContent
            ENVIRONMENT
                "SENCHA_COOK_LEVEL=${CMAKE_SOURCE_DIR}/templates/blank/assets/levels/empty.sscene;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/blank/assets")
    endif()
endif()

if(PARTICIPANT_TEST_SOURCES)
    add_executable(participant_tests ${PARTICIPANT_TEST_SOURCES})
    target_link_libraries(participant_tests PRIVATE sencha_engine test_main)
    target_compile_definitions(participant_tests PRIVATE
        SENCHA_REPO_ROOT="${CMAKE_SOURCE_DIR}")
    list(APPEND SENCHA_TEST_TARGETS participant_tests)
endif()

# Held to the same warning set and code page as the code under test, applied over
# the accumulated list so a test executable added above cannot miss them.
foreach(sencha_test_target IN LISTS SENCHA_TEST_TARGETS)
    sencha_warnings(${sencha_test_target})
    sencha_utf8_code_page(${sencha_test_target})
endforeach()

if(WIN32)
    set(_programs "")
    foreach(_program app kyusu kyusu_batch kyusu_client CubeDemo sencha sencha-export-table blank_game_program)
        if(TARGET ${_program})
            list(APPEND _programs "$<TARGET_FILE:${_program}>")
        endif()
    endforeach()
    add_test(NAME programs_read_text_as_utf8
        COMMAND ${CMAKE_COMMAND} "-DPROGRAMS=${_programs}"
                -P ${CMAKE_SOURCE_DIR}/cmake/CheckUtf8CodePage.cmake)
endif()

# Any of them may boot an engine, which mounts the engine's own content.
foreach(_test_program IN LISTS SENCHA_TEST_TARGETS)
    add_dependencies(${_test_program} sencha_shipped_content)
endforeach()
add_custom_target(engine_tests DEPENDS ${SENCHA_TEST_TARGETS})

add_test(NAME sencha.MirrorsAFolder
    COMMAND ${CMAKE_COMMAND} "-DSCRIPT=${CMAKE_SOURCE_DIR}/cmake/MirrorFolder.cmake"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/mirror" -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckMirrorFolder.cmake)
if(TARGET sencha)
    add_test(NAME sencha.CooksAndPackages
        COMMAND ${CMAKE_COMMAND} "-DSENCHA=$<TARGET_FILE:sencha>" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/sencha_tool"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckContentTool.cmake)
endif()

include(GoogleTest)
gtest_discover_tests(core_tests
    DISCOVERY_TIMEOUT 30
)

gtest_discover_tests(math_geometry_tests
    DISCOVERY_TIMEOUT 30
)

if(TARGET net_tests)
    gtest_discover_tests(net_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET participant_tests)
    gtest_discover_tests(participant_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET render_golden_tests)
    # Longer discovery and run: each case launches the host and renders a scene.
    gtest_discover_tests(render_golden_tests
        DISCOVERY_TIMEOUT 60
        PROPERTIES LABELS gpu
    )
endif()

if(TARGET presentation_tests)
    gtest_discover_tests(presentation_tests
        PROPERTIES LABELS gpu
    )
endif()

if(TARGET engine_feature_tests)
    gtest_discover_tests(engine_feature_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

# The map the two-process hosting cases load is cooked output. A checkout
# carries the authored level and not the cook of it, and no build step produces
# one, so that coverage only ever ran where an earlier local cook happened to
# have left a scene behind -- and reported success everywhere it had not.
#
# Cooked by the level-cook test binary rather than from inside runtime_tests: a
# runtime test binary must not link the authored level or its cook.
set(SENCHA_HOST_MAP_FIXTURE "")
if(TARGET runtime_tests AND TARGET app AND TARGET arena_game
   AND TARGET level_cook_tests)
    set(SENCHA_HOST_MAP_FIXTURE TemplateHostMap)
    add_test(NAME CookTemplateHostMap
        COMMAND level_cook_tests --gtest_filter=CookLevel.Generate)
    set_tests_properties(CookTemplateHostMap PROPERTIES
        FIXTURES_SETUP ${SENCHA_HOST_MAP_FIXTURE}
        ENVIRONMENT
            "SENCHA_COOK_LEVEL=${CMAKE_SOURCE_DIR}/templates/arena/assets/levels/arena_room.sscene,${CMAKE_SOURCE_DIR}/templates/arena/assets/prefabs/player_pawn.sscene,${CMAKE_SOURCE_DIR}/templates/arena/assets/prefabs/turret.sscene;SENCHA_COOK_ROOT=${CMAKE_SOURCE_DIR}/templates/arena/assets")
    # Engine-owned fixture content, cooked into its own root: a scene with no
    # game components and no gameplay vocabulary, so a test game that registers
    # nothing can load it. The template's levels cannot serve that purpose --
    # they name the template's components by design.
    add_test(NAME CookEngineFixtureContent
        COMMAND level_cook_tests --gtest_filter=CookLevel.Generate)
    set_tests_properties(CookEngineFixtureContent PROPERTIES
        FIXTURES_SETUP ${SENCHA_HOST_MAP_FIXTURE}
        ENVIRONMENT
            "SENCHA_COOK_LEVEL=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/assets/levels/box.sscene;SENCHA_COOK_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/content/assets")
    # Tells the cases apart: with the fixture wired a missing scene is a
    # failure, and without it they have no way to get one and skip instead.
    target_compile_definitions(runtime_tests PRIVATE SENCHA_TEST_HOST_MAP_COOKED=1)
    if(TEST CookFpsTemplateContent)
        set_property(TEST CookFpsTemplateContent APPEND PROPERTY
            FIXTURES_SETUP ${SENCHA_HOST_MAP_FIXTURE})
    endif()
endif()

# Each template as a player has it: its own program, started from packages.
if(TARGET sencha AND TARGET level_cook_tests AND NOT CMAKE_CROSSCOMPILING)
    foreach(_template IN LISTS SENCHA_BUILD_TEMPLATES)
        set(_project "${CMAKE_SOURCE_DIR}/templates/${_template}")
        set(_packages "${CMAKE_CURRENT_BINARY_DIR}/packages/${_template}/shared.spak")
        set(_package_build a-build)
        if(_template STREQUAL "fps")
            list(APPEND _packages "${CMAKE_CURRENT_BINARY_DIR}/packages/fps/client.spak")
            set(_package_build "")
        else()
            add_test(NAME PackageTemplate_${_template}
                COMMAND sencha package "${_project}/assets" "${_packages}" --build ${_package_build})
            set_tests_properties(PackageTemplate_${_template} PROPERTIES
                FIXTURES_REQUIRED "TemplateContent;${SENCHA_HOST_MAP_FIXTURE}"
                FIXTURES_SETUP ShippedPackages_${_template})
        endif()
        add_test(NAME ShippedGame.${_template}
            COMMAND ${CMAKE_COMMAND} "-DBUILD=${CMAKE_BINARY_DIR}" -DCONFIG=$<CONFIG>
                    "-DPROJECT=${_project}/project.senchaproj"
                    "-DENGINE=${SENCHA_SHIPPED_FOLDER}/engine.spak" "-DPACKAGES=${_packages}"
                    "-DBUILD_ID=${SENCHA_BUILD_ID}" "-DPACKAGE_BUILD=${_package_build}" -DSYMBOLS=${SENCHA_SEPARATE_SYMBOLS}
                    "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/shipped/${_template}"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckShippedGame.cmake)
        set_tests_properties(ShippedGame.${_template} PROPERTIES
            FIXTURES_REQUIRED "TemplateContent;ShippedPackages_${_template}")
    endforeach()

    # And as its programmer has it, where it was built.
    if(TARGET fps_game_program)
        add_test(NAME GameProgram.RunsWhereItIsBuilt
            COMMAND fps_game_program --headless --settings none --saves none --logs none
                    +map levels/room_2 +set app.exit_after_frames 120)
        set_tests_properties(GameProgram.RunsWhereItIsBuilt PROPERTIES
            FIXTURES_REQUIRED TemplateContent
            PASS_REGULAR_EXPRESSION "this is Sencha FPS Template 0.1.0.*loading 'levels/room_2'"
            FAIL_REGULAR_EXPRESSION "\\[ERROR\\]")
    endif()
endif()

# The fixture requirement lands on every runtime case rather than only the
# hosting ones: gtest_discover_tests names tests at build time, so a property
# set here cannot pick out a suite. The cost is that a cook failure leaves the
# rest of this target unrun -- loud, and pointing at the right thing.
if(TARGET runtime_tests)
    if(SENCHA_HOST_MAP_FIXTURE)
        gtest_discover_tests(runtime_tests
            DISCOVERY_TIMEOUT 30
            PROPERTIES FIXTURES_REQUIRED ${SENCHA_HOST_MAP_FIXTURE}
        )
    else()
        gtest_discover_tests(runtime_tests
            DISCOVERY_TIMEOUT 30
        )
    endif()
endif()

if(TARGET ecs_tests)
    gtest_discover_tests(ecs_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET jobs_tests)
    gtest_discover_tests(jobs_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET physics_tests)
    gtest_discover_tests(physics_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET navigation_tests)
    gtest_discover_tests(navigation_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET spatial_tests)
    gtest_discover_tests(spatial_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET brush_tests)
    gtest_discover_tests(brush_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET editor_tests)
    gtest_discover_tests(editor_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET level_cook_tests)
    gtest_discover_tests(level_cook_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET level_authoring_tests)
    gtest_discover_tests(level_authoring_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

if(TARGET template_tests)
    # Every case needs its template's content cooked, by one fixture name:
    # Visual Studio's discovery step breaks on a list of them.
    if(SENCHA_HOST_MAP_FIXTURE)
        set_property(TEST CookTemplateHostMap CookEngineFixtureContent APPEND PROPERTY
            FIXTURES_SETUP TemplateContent)
    endif()
    gtest_discover_tests(template_tests
        DISCOVERY_TIMEOUT 30
        PROPERTIES FIXTURES_REQUIRED TemplateContent
    )
endif()

if(TARGET framework_tests)
    gtest_discover_tests(framework_tests
        DISCOVERY_TIMEOUT 30
    )
endif()

# Static dependency-direction guard for the mesh-edit subsystem. Not a gtest —
# a source scan run as a ctest so `ctest` fails if the layering regresses.
if(NOT WIN32)
    add_test(
        NAME meshedit_dependency_directions
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_meshedit_deps.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME module_abi_hash
        COMMAND "${CMAKE_COMMAND}"
            -DSCRIPT=${CMAKE_SOURCE_DIR}/cmake/HashModuleAbi.cmake
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/module_abi_hash
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckModuleAbiHash.cmake"
    )
    add_test(
        NAME module_abi_surface
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_module_abi.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME ui_color_discipline
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_ui_colors.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME ui_color_discipline_catches_literals
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/test_check_ui_colors.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME editor_layering_directions
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_editor_layering.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME asset_layering_directions
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_asset_layering.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME engine_layering_directions
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_engine_layering.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME declared_vocabulary
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_declared_vocabulary.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME component_codegen
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_component_codegen.sh
                $<TARGET_FILE:sencha::component-codegen>
                ${CMAKE_SOURCE_DIR}
                ${CMAKE_BINARY_DIR}/engine/generated-public
                ${CMAKE_CXX_COMPILER}
                ${CMAKE_COMMAND}
                ${CMAKE_GENERATOR}
                ${CMAKE_MAKE_PROGRAM}
    )
    find_program(SENCHA_CLANG_EXECUTABLE clang)
    if(SENCHA_CLANG_EXECUTABLE)
        add_test(
            NAME export_table
            COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_export_table.sh
                    $<TARGET_FILE:sencha-export-table>
                    ${SENCHA_CLANG_EXECUTABLE}
        )
    endif()
    add_test(
        NAME component_index_validation
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_component_index.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME component_header_discipline
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_component_headers.sh ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME gameplay_input_discipline
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_gameplay_input.sh ${CMAKE_SOURCE_DIR}
    )
    # Ran only in the CI workflow until now, so a local `ctest` never saw a
    # portability regression. It reads source and needs no build.
    add_test(
        NAME render_portability
        COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_render_portability.sh ${CMAKE_SOURCE_DIR}
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(
            NAME vulkan_linkage
            COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_vulkan_linkage.sh
                    $<TARGET_FILE:sencha_engine> $<TARGET_FILE:app> $<TARGET_FILE:kyusu>
        )
        add_test(
            NAME engine_hides_zstd
            COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_engine_hides_zstd.sh $<TARGET_FILE:sencha_engine>
        )
        add_test(
            NAME engine_holds_no_cook
            COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_engine_holds_no_cook.sh
                    $<TARGET_FILE:sencha_engine> $<TARGET_FILE:sencha_cook>
        )
        if(TARGET sencha_level)
            add_test(
                NAME engine_holds_no_level
                COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_engine_holds_no_cook.sh
                        $<TARGET_FILE:sencha_engine> $<TARGET_FILE:sencha_level>
            )
            add_test(
                NAME level_opens_no_window
                COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check_level_opens_no_window.sh
                        $<TARGET_FILE:sencha_level> $<TARGET_FILE:sencha_cook>
            )
        endif()
    endif()
    # lizard is a pip package, not a build dependency. Without it the ratchet
    # reports SKIPPED, never passed; CI installs a pinned copy.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    find_program(SENCHA_LIZARD_EXECUTABLE lizard)
    if(Python3_Interpreter_FOUND)
        add_test(
            NAME complexity_ratchet
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/check_complexity.py check
                    --root ${CMAKE_SOURCE_DIR} --lizard ${SENCHA_LIZARD_EXECUTABLE}
        )
        set_tests_properties(complexity_ratchet PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
