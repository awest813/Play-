cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(VuTest)

if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

add_executable(VuTest
	AccurateAddTest.cpp
	AddTest.cpp
	BranchTest.cpp
	DynamicStallTest.cpp
	DynamicStallTest2.cpp
	CrossBlockStallTest.cpp
	DivFlagsTest.cpp
	EfuTest.cpp
	FdivEfuMixTest.cpp
	FlagsTest.cpp
	FlagsTest2.cpp
	FlagsTest3.cpp
	FlagsTest4.cpp
	IntBranchDelayTest.cpp
	IntBranchDelayTest2.cpp
	IntBranchDelayTest3.cpp
	Main.cpp
	MinMaxFlagsTest.cpp
	MinMaxTest.cpp
	StallTest.cpp
	StallTest2.cpp
	StallTest3.cpp
	StallTest4.cpp
	StallTest5.cpp
	StallTest6.cpp
	QpSyncTest.cpp
	StickyCarryTest.cpp
	TestVm.cpp
	TriAceTest.cpp
	VuAssembler.cpp

	AccurateAddTest.h
	AddTest.h
	BranchTest.h
	DynamicStallTest.h
	DynamicStallTest2.h
	CrossBlockStallTest.h
	DivFlagsTest.h
	EfuTest.h
	FdivEfuMixTest.h
	FlagsTest.h
	FlagsTest2.h
	FlagsTest3.h
	FlagsTest4.h
	IntBranchDelayTest.h
	IntBranchDelayTest2.h
	IntBranchDelayTest3.h
	MinMaxFlagsTest.h
	MinMaxTest.h
	StallTest.h
	StallTest2.h
	StallTest3.h
	StallTest4.h
	StallTest5.h
	StallTest6.h
	QpSyncTest.h
	StickyCarryTest.h
	Test.h
	TestVm.h
	TriAceTest.h
	VuAssembler.h
)
target_link_libraries(VuTest PlayCore)
if(EMSCRIPTEN)
	target_link_options(VuTest PRIVATE
		"--bind"
		"-sENVIRONMENT=node,worker"
		"-sALLOW_TABLE_GROWTH"
		"-sALLOW_MEMORY_GROWTH"
		"-sMAXIMUM_MEMORY=1073741824"
		"-sWASM_BIGINT"
		"-sEXIT_RUNTIME"
	)
endif()
add_test(NAME VuTest
	COMMAND VuTest
)
