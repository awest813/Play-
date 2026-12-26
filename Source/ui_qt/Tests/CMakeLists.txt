cmake_minimum_required(VERSION 3.18)

project(PlayQtTests)

if(Qt6_FOUND)
	find_package(Qt6 REQUIRED COMPONENTS Test)
else()
	find_package(Qt5 REQUIRED COMPONENTS Test)
endif()

if(NOT TARGET doctest)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/doctest/
		${CMAKE_CURRENT_BINARY_DIR}/doctest
	)
endif()

add_executable(PlayQtTests
	DialogTests.cpp
	LibraryTests.cpp
	Main.cpp
	SessionTests.cpp
	TestApp.h
)
target_link_libraries(PlayQtTests play_qt doctest Qt::Test)
target_include_directories(PlayQtTests PRIVATE ../../../tools/UnitTests)
target_compile_definitions(PlayQtTests PRIVATE PLAY_TEST_BENCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/bench")

add_test(NAME PlayQtTests COMMAND PlayQtTests)
# No display, sound or game controllers
set_tests_properties(PlayQtTests PROPERTIES
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SDL_AUDIO_DRIVER=dummy"
)
