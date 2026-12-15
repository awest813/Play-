# Opt-in libFuzzer builds of the parser fuzz targets in tools/Fuzz.
#
# With PLAY_BUILD_FUZZERS=ON (Clang only), every target is compiled with
# libFuzzer's coverage instrumentation and the fuzz_* executables are real
# fuzzers. The "fuzz" preset in CMakePresets.json sets this up with ASan and
# UBSan. Without it, the fuzz_* executables are built with a plain main() that
# replays the saved corpus, which CTest runs as regression tests.

option(PLAY_BUILD_FUZZERS "Build the tools/Fuzz targets as libFuzzer fuzzers (Clang only)" OFF)

if(NOT PLAY_BUILD_FUZZERS)
	return()
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	message(FATAL_ERROR "PLAY_BUILD_FUZZERS needs Clang, which provides libFuzzer.")
endif()

# Instrument everything, so the fuzzer can see which parser branches an input reaches.
add_compile_options(-fsanitize=fuzzer-no-link)
message(STATUS "Building libFuzzer fuzz targets")
