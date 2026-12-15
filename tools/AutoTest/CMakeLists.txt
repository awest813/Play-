cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(AutoTest)
if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

if(TARGET_PLATFORM_WIN32)
	if(NOT TARGET gsh_opengl_win32)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/../../Source/gs/GSH_OpenGLWin32
			${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_OpenGLWin32
		)
	endif()
	list(APPEND AUTOTEST_PROJECT_LIBS gsh_opengl_win32)

	if(NOT TARGET gsh_d3d9)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/../../Source/gs/GSH_Direct3D9
			${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_Direct3D9
		)
	endif()
	list(APPEND AUTOTEST_PROJECT_LIBS gsh_d3d9)
endif()

add_executable(autotest
	GoldenRecord.cpp
	GoldenRecord.h
	JUnitTestReportWriter.cpp
	Main.cpp
	TraceRecorder.cpp
	TraceRecorder.h
)
target_link_libraries(autotest PlayCore ${AUTOTEST_PROJECT_LIBS})

# Runs the ps2autotests corpus and compares every test with its golden record.
# To accept a change in behaviour, regenerate the records (see tests/README.md).
# The records were made on x86-64 Linux, so the test is only on there by default.
# Other platforms may differ, for example in floating-point results. Turn the
# option on to check a platform, and add it to the default once it matches.
set(AUTOTEST_CORPUS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/ps2autotests/tests)
set(AUTOTEST_GOLDENS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/goldens/ps2autotests)
set(AUTOTEST_GOLDENS_DEFAULT OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
	set(AUTOTEST_GOLDENS_DEFAULT ON)
endif()
option(PLAY_TEST_GOLDENS "Add the AutoTestGoldens test (golden records of the ps2autotests corpus)" ${AUTOTEST_GOLDENS_DEFAULT})
if(PLAY_TEST_GOLDENS AND EXISTS ${AUTOTEST_CORPUS_DIR})
	add_test(NAME AutoTestGoldens
		COMMAND autotest
			--outdir ${CMAKE_CURRENT_BINARY_DIR}/results
			--goldens ${AUTOTEST_GOLDENS_DIR}
			${AUTOTEST_CORPUS_DIR}
	)
endif()
