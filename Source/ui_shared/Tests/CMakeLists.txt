# Tests of what the frontends share. Built where ui_shared is.
if(NOT TARGET doctest)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/doctest/
		${CMAKE_CURRENT_BINARY_DIR}/doctest
	)
endif()

add_executable(UiSharedTests
	CompatibilityReportTests.cpp
	LibraryTests.cpp
	Main.cpp
	SettingsSchemaTests.cpp
)
target_link_libraries(UiSharedTests ui_shared doctest)
target_include_directories(UiSharedTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)

add_test(NAME UiSharedTests COMMAND UiSharedTests)
