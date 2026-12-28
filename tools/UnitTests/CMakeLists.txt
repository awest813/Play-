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
if(NOT EMSCRIPTEN AND NOT TARGET sh_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/sound/SH_SDL3
		${CMAKE_CURRENT_BINARY_DIR}/SH_SDL3
	)
endif()
if(NOT EMSCRIPTEN AND NOT TARGET input_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/input/InputProviderSDL3
		${CMAKE_CURRENT_BINARY_DIR}/InputProviderSDL3
	)
endif()

# Unit tests for core code, written with doctest. Add a .cpp file per area.
add_executable(PlayUnitTests
	ArcadeDefinitionTests.cpp
	AudioQueueTests.cpp
	CardSavesTests.cpp
	CdvdDriveModelTests.cpp
	CodeMemoryPoolTests.cpp
	ConsoleHardwareTests.cpp
	CoreTests.cpp
	EventSchedulerTests.cpp
	FpuCompareInputsTests.cpp
	GifTests.cpp
	GsMipmapTests.cpp
	GsPixelFormatsTests.cpp
	GsTextureCacheTests.cpp
	IomanTests.cpp
	IopKernelTests.cpp
	IopModuleListTests.cpp
	IopStorageTests.cpp
	IpuTests.cpp
	TimerDeadlineTests.cpp
	VuMacroTests.cpp
	McServTests.cpp
	MultitapTests.cpp
	MemoryProxyTests.cpp
	OpticalMediaTests.cpp
	PadViewTests.cpp
	RawMemoryCardTests.cpp
	ReadAheadStreamTests.cpp
	BiosImageTests.cpp
	LleBiosTests.cpp
	SettingsTests.cpp
	SmcTests.cpp
	Main.cpp
	PresentationViewportTests.cpp
	Ps2FloatTests.cpp
	SaveStateTests.cpp
	StateManifestTests.cpp
	SparseImage.h
	StringFormatTests.cpp
	TestEnvironment.h
	TestMachine.h
)
target_link_libraries(PlayUnitTests PlayCore audio_queue doctest)
if(EMSCRIPTEN)
	# Runs in Node.js, off its main thread, which can't wait for others
	target_link_options(PlayUnitTests PRIVATE
		"--bind"
		"-sENVIRONMENT=node,worker"
		"-sNODERAWFS"
		"-sPROXY_TO_PTHREAD"
		"-sALLOW_TABLE_GROWTH"
		"-sALLOW_MEMORY_GROWTH"
		"-sINITIAL_MEMORY=268435456"
		"-sMAXIMUM_MEMORY=2147483648"
		"-sWASM_BIGINT"
		"-sEXIT_RUNTIME"
	)
else()
	target_sources(PlayUnitTests PRIVATE GamepadTests.cpp SdlAudioTests.cpp)
	target_link_libraries(PlayUnitTests input_sdl3 sh_sdl3)
endif()
target_include_directories(PlayUnitTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Framework/include)
target_compile_definitions(PlayUnitTests PRIVATE PLAY_TEST_BENCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench"
	PLAY_TEST_STATES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/states"
	PLAY_TEST_AUTOTESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ps2autotests/tests"
	PLAY_TEST_IPU_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ipu"
	PLAY_TEST_ARCADEDEFS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../arcadedefs")

add_test(NAME PlayUnitTests COMMAND PlayUnitTests)
