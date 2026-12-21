include(Header)

project(InputProviderSDL3)

if(NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

if(NOT TARGET SDL3::SDL3-static)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/SDL3
		${CMAKE_CURRENT_BINARY_DIR}/SDL3
	)
endif()

add_library(input_sdl3 STATIC
	InputProviderSDL3.cpp
	InputProviderSDL3.h
)
target_link_libraries(input_sdl3 PUBLIC PlayCore SDL3::SDL3-static)
