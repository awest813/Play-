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
if(NOT TARGET audio_queue)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/sound/AudioQueue
		${CMAKE_CURRENT_BINARY_DIR}/AudioQueue
	)
endif()
if(NOT TARGET sh_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/sound/SH_SDL3
		${CMAKE_CURRENT_BINARY_DIR}/SH_SDL3
	)
endif()
if(NOT TARGET input_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/input/InputProviderSDL3
		${CMAKE_CURRENT_BINARY_DIR}/InputProviderSDL3
	)
endif()

# Unit tests for core code, written with doctest. Add a .cpp file per area.
add_executable(PlayUnitTests
	ArcadeDefinitionTests.cpp
	AudioQueueTests.cpp
	CdvdDriveModelTests.cpp
	CoreTests.cpp
	EventSchedulerTests.cpp
	FpuCompareInputsTests.cpp
	GamepadTests.cpp
	GifTests.cpp
	IopKernelTests.cpp
	IpuTests.cpp
	TimerDeadlineTests.cpp
	VuMacroTests.cpp
	McServTests.cpp
	PadViewTests.cpp
	BiosImageTests.cpp
	LleBiosTests.cpp
	SdlAudioTests.cpp
	SettingsTests.cpp
	SmcTests.cpp
	Main.cpp
	PresentationViewportTests.cpp
	Ps2FloatTests.cpp
	SaveStateTests.cpp
	StateManifestTests.cpp
	StringFormatTests.cpp
	TestEnvironment.h
)
target_link_libraries(PlayUnitTests input_sdl3 sh_sdl3 PlayCore audio_queue doctest)
target_include_directories(PlayUnitTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Framework/include)
target_compile_definitions(PlayUnitTests PRIVATE PLAY_TEST_BENCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench"
	PLAY_TEST_STATES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/states"
	PLAY_TEST_AUTOTESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ps2autotests/tests"
	PLAY_TEST_IPU_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ipu"
	PLAY_TEST_ARCADEDEFS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../arcadedefs")

add_test(NAME PlayUnitTests COMMAND PlayUnitTests)
