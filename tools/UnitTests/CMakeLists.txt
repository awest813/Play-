cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(UnitTests)
if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()
if(NOT TARGET doctest)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../deps/doctest/
		${CMAKE_CURRENT_BINARY_DIR}/doctest
	)
endif()

# Unit tests for core code, written with doctest. Add a .cpp file per area.
add_executable(PlayUnitTests
	Main.cpp
	StringFormatTests.cpp
)
target_link_libraries(PlayUnitTests PlayCore doctest)
target_include_directories(PlayUnitTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Framework/include)

add_test(NAME PlayUnitTests COMMAND PlayUnitTests)
