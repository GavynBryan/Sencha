# sencha: cooks a content root and packages it, for builds and scripts
# (docs/assets/pipeline.md, "The sencha tool").
add_executable(sencha main.cpp)
target_link_libraries(sencha PRIVATE sencha::level)
sencha_warnings(sencha)
sencha_utf8_code_page(sencha)
set_target_properties(sencha PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
install(TARGETS sencha RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
