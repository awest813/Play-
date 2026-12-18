include(Header)

project(GsPostProcess)

if(NOT TARGET Nuanceur)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../../deps/Nuanceur/build_cmake
		${CMAKE_CURRENT_BINARY_DIR}/Nuanceur
	)
endif()

# Post-processing shared by the renderers: they link it, and PlayCore for the
# settings it reads.
add_library(gs_postprocess STATIC
	GsPostProcess.cpp
	GsPostProcess.h
)
target_link_libraries(gs_postprocess PUBLIC Nuanceur PlayCore)
target_include_directories(gs_postprocess PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
