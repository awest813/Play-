cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(SpuTest)

if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

add_executable(SpuTest
	DmaTest.cpp
	KeyOnOffTest.cpp
	Main.cpp
	MultiCoreIrqTest.cpp
	OutputIrqTest.cpp
	RegisterTest.cpp
	SampleCacheTest.cpp
	SetRepeatTest.cpp
	SetRepeatTest2.cpp
	SimpleIrqTest.cpp
	SweepTest.cpp
	Test.cpp

	DmaTest.h
	MultiCoreIrqTest.h
	OutputIrqTest.h
	RegisterTest.h
	SampleCacheTest.h
	KeyOnOffTest.h
	SetRepeatTest.h
	SetRepeatTest2.h
	SimpleIrqTest.h
	SweepTest.h
	Test.h
)

target_link_libraries(SpuTest PlayCore)
if(EMSCRIPTEN)
	# Runs in Node.js, off its main thread, which can't wait for others
	target_link_options(SpuTest PRIVATE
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
add_test(NAME SpuTest
	COMMAND SpuTest
)