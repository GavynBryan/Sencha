# What the command line asks for, on its own so the tests can link it without a main().
add_library(app_development_launch STATIC DevelopmentLaunch.cpp)
target_include_directories(app_development_launch PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(app_development_launch PUBLIC engine)
sencha_warnings(app_development_launch)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE app_development_launch)
# Built with the cook, app is the development host and reloads edited `.sdata`.
if(TARGET sencha::cook)
    target_link_libraries(app PRIVATE sencha::cook)
    target_compile_definitions(app PRIVATE SENCHA_APP_RELOADS_SOURCES)
endif()
sencha_warnings(app)
sencha_utf8_code_page(app)
sencha_build_id(app "${CMAKE_SOURCE_DIR}")
add_dependencies(app sencha_shipped_content)

# Install the runtime host into the SDK (engine-roadmap.md: SDK boundary, shipped). RPATH
# $ORIGIN/../lib so the installed app finds libsencha_engine.so beside it without
# LD_LIBRARY_PATH; this is the bin/ + lib/ install layout.
set_target_properties(app PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
install(TARGETS app RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
