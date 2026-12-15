# A standalone host tool: it links no engine code, because the engine's link
# runs it. Built on every platform so its test runs where Clang can write
# Windows objects; only MSVC links use it (docs/building.md).
add_executable(sencha-export-table ExportTable.cpp CoffExports.cpp)
target_compile_features(sencha-export-table PRIVATE cxx_std_20)
sencha_warnings(sencha-export-table)
sencha_utf8_code_page(sencha-export-table)
