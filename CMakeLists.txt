cmake_minimum_required(VERSION 3.15)

# macOS deployment target needs to be set before 'project' to work
if(APPLE AND NOT TARGET_IOS)
	set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum OS X deployment version")
endif()

project(Play)

include(GNUInstallDirs)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/PlaySanitizers.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/PlayFuzzing.cmake)

set(BUILD_PLAY ON CACHE BOOL "Build Play! Emulator")
set(BUILD_PSFPLAYER OFF CACHE BOOL "Build PsfPlayer")
set(BUILD_TESTS ON CACHE BOOL "Build Tests")
set(USE_AOT_CACHE OFF CACHE BOOL "Use AOT block cache")
set(BUILD_AOT_CACHE OFF CACHE BOOL "Build AOT block cache (for PsfPlayer only)")
set(BUILD_LIBRETRO_CORE OFF CACHE BOOL "Build Libretro Core")

set(PROJECT_NAME "Play!")
set(PROJECT_Version 0.30)

if(BUILD_TESTS)
	enable_testing()
endif()

find_package(Git)
if(GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git/")
	execute_process(COMMAND ${GIT_EXECUTABLE} describe --always
		WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
		RESULT_VARIABLE GIT_DESCRIBE_RESULT
		OUTPUT_VARIABLE GIT_TAG
		OUTPUT_STRIP_TRAILING_WHITESPACE
	)
	if(GIT_DESCRIBE_RESULT EQUAL 0)
		message("Building for ${GIT_TAG}.")
		set(PROJECT_Version ${GIT_TAG})
	else()
		message("Warning: Failed to obtain Git tag.")
	endif()
else()
	message("Warning: Not a git repo or git not found.")
endif()

add_definitions(-DPLAY_VERSION="${PROJECT_Version}")
set(PROJECT_LIBS)

include(PrecompiledHeader)

if(BUILD_LIBRETRO_CORE)
	if(NOT MSVC)
		add_compile_options($<$<NOT:$<COMPILE_LANGUAGE:Swift>>:-fPIC>)
	endif()
	add_subdirectory(Source/ui_libretro)
endif()

if(BUILD_PLAY)
	if(TARGET_PLATFORM_UNIX OR TARGET_PLATFORM_MACOS OR TARGET_PLATFORM_WIN32 OR USE_QT)
		add_subdirectory(Source/ui_qt/)
		add_subdirectory(tools/ElfView)
		add_subdirectory(tools/DiscChecker)
	endif(TARGET_PLATFORM_UNIX OR TARGET_PLATFORM_MACOS OR TARGET_PLATFORM_WIN32 OR USE_QT)

	if(NOT USE_QT)
		if(TARGET_PLATFORM_IOS)
			add_subdirectory(Source/ui_ios/)
		endif(TARGET_PLATFORM_IOS)

		if(TARGET_PLATFORM_ANDROID)
			add_subdirectory(Source/ui_android/)
		endif(TARGET_PLATFORM_ANDROID)

		if(TARGET_PLATFORM_JS)
			add_subdirectory(Source/ui_js)
			# These run in Node.js, to test the WebAssembly recompiler
			add_subdirectory(tools/VuTest/)
			add_subdirectory(tools/AutoTest/)
			add_subdirectory(tools/SpuTest/)
			add_subdirectory(tools/GsAreaTest/)
			add_subdirectory(tools/UnitTests/)
		endif(TARGET_PLATFORM_JS)
	endif()
endif(BUILD_PLAY)

if(BUILD_TESTS)
	if(NOT TARGET autotest)
		add_subdirectory(tools/AutoTest/)
	endif()
	add_subdirectory(tools/Benchmark/)
	add_subdirectory(tools/SyscallTrace/)
	# These use SDL, which this project has for desktop only
	if(NOT TARGET_PLATFORM_IOS AND NOT TARGET PlayUnitTests)
		add_subdirectory(tools/UnitTests/)
	endif()
	if(NOT TARGET GsAreaTest)
		add_subdirectory(tools/GsAreaTest/)
	endif()
	add_subdirectory(tools/McServTest/)
	if(NOT TARGET SpuTest)
		add_subdirectory(tools/SpuTest/)
	endif()
	if(NOT TARGET VuTest)
		add_subdirectory(tools/VuTest/)
	endif()
	add_subdirectory(deps/Framework/build_cmake/Tests)
	if(BUILD_LIBRETRO_CORE AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
		find_package(Vulkan)
		if(Vulkan_FOUND)
			add_subdirectory(tools/LibretroTest)
		endif()
	endif()

	if(TARGET ui_shared AND NOT (TARGET_PLATFORM_IOS OR TARGET_PLATFORM_ANDROID OR TARGET_PLATFORM_JS))
		add_subdirectory(Source/ui_shared/Tests)
	endif()

	# Phase 1: hosts use Play::CCore, not the machine's internals.
	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		add_test(NAME CoreBoundary
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/CheckCoreBoundary.py ${CMAKE_CURRENT_SOURCE_DIR}
		)
	endif()
endif()

if(BUILD_TESTS OR PLAY_BUILD_FUZZERS)
	add_subdirectory(tools/Fuzz)
endif()

add_subdirectory(tools/NamcoSys147NANDTools)

if(BUILD_PSFPLAYER)
	add_subdirectory(tools/PsfPlayer)
endif(BUILD_PSFPLAYER)
