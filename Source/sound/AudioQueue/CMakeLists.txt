include(Header)

project(AudioQueue)

if(NOT TARGET Framework)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/Framework/build_cmake/Framework
		${CMAKE_CURRENT_BINARY_DIR}/Framework
	)
endif()

add_library(audio_queue STATIC
	AudioQueue.cpp
	AudioQueue.h
)
target_link_libraries(audio_queue PUBLIC Framework)
target_include_directories(audio_queue INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
