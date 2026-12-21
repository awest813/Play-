include(Header)

project(SH_SDL3)

if(NOT TARGET audio_queue)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../AudioQueue
		${CMAKE_CURRENT_BINARY_DIR}/AudioQueue
	)
endif()

if(NOT TARGET SDL3::SDL3-static)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/SDL3
		${CMAKE_CURRENT_BINARY_DIR}/SDL3
	)
endif()

add_library(sh_sdl3 STATIC
	SH_SDL3.cpp
	SH_SDL3.h
)
target_link_libraries(sh_sdl3 PUBLIC audio_queue SDL3::SDL3-static)
