cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(SyscallTrace)
if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

add_executable(playtrace
	Main.cpp
)
target_link_libraries(playtrace PlayCore)

# Two runs give the same trace, and the diff script finds a changed call.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
	set(TESTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ps2autotests/tests)
	add_test(NAME SyscallTrace
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/SelfTest.py $<TARGET_FILE:playtrace>
			${TESTS_DIR}/kernel/ee/thread/sleep.elf
			${TESTS_DIR}/kernel/iop/messagebox/receive.irx
	)
endif()
