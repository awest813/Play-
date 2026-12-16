# toml++ v3.5.1 (MIT), single-header release. See deps/VENDORED.md.
add_library(tomlplusplus INTERFACE)
target_include_directories(tomlplusplus SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
# Errors are reported through toml::parse_result rather than exceptions, so the
# same code works where exceptions are off.
target_compile_definitions(tomlplusplus INTERFACE TOML_EXCEPTIONS=0)
