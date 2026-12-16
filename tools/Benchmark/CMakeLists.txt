cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(Benchmark)
if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

add_executable(playbench
	Main.cpp
)
target_link_libraries(playbench PlayCore)

# Smoke test: every benchmark program boots and runs for a few frames.
# Real measurements are made with tools/Benchmark/RunBenchmarks.py.
set(BENCH_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench)
foreach(BENCH_NAME ee_int ee_fpu vu0_macro gif_path3 vu1_xform)
	add_test(NAME Bench_${BENCH_NAME}
		COMMAND playbench --warmup 2 --frames 10 --timeout 120 ${BENCH_DIR}/${BENCH_NAME}.elf
	)
endforeach()
