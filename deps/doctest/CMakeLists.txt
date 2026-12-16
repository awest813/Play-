# doctest v2.5.3 (MIT), single-header release. See deps/VENDORED.md.
add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
