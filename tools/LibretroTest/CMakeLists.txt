cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(LibretroTest)

# A small libretro frontend that loads the core as others do, and draws with
# Vulkan. Skipped without a Vulkan device; the CI installs a software one.
find_package(Vulkan REQUIRED)

add_executable(LibretroTest Main.cpp)
target_include_directories(LibretroTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ui_libretro/ext)
target_link_libraries(LibretroTest Framework Vulkan::Vulkan ${CMAKE_DL_LIBS})
add_dependencies(LibretroTest play_libretro)

add_test(NAME LibretroTest
	COMMAND LibretroTest $<TARGET_FILE:play_libretro>
		${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
		${CMAKE_CURRENT_BINARY_DIR}/home
)
set_tests_properties(LibretroTest PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
