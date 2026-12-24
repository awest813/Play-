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

add_executable(autotest
	GoldenRecord.cpp
	GoldenRecord.h
	JUnitTestReportWriter.cpp
	Main.cpp
	TraceRecorder.cpp
	TraceRecorder.h
)
target_link_libraries(autotest PlayCore)
if(EMSCRIPTEN)
	# Runs in Node.js, off its main thread, which can't wait for others
	target_link_options(autotest PRIVATE
		"--bind"
		"-sENVIRONMENT=node,worker"
		"-sNODERAWFS"
		"-sPROXY_TO_PTHREAD"
		"-sALLOW_TABLE_GROWTH"
		"-sALLOW_MEMORY_GROWTH"
		"-sINITIAL_MEMORY=268435456"
		"-sMAXIMUM_MEMORY=1073741824"
		"-sWASM_BIGINT"
		"-sEXIT_RUNTIME"
	)
endif()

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
