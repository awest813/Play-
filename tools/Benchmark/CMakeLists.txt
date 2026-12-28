cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(Benchmark)
if (NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../../Source/
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()

add_executable(playbench
	Main.cpp
)
target_link_libraries(playbench PlayCore)

# The Vulkan renderer, off screen (--gs vulkan), to compare its draw paths.
find_package(Vulkan)
if(Vulkan_FOUND AND NOT EMSCRIPTEN)
	if(NOT TARGET gsh_vulkan)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/../../Source/gs/GSH_Vulkan
			${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_Vulkan
		)
	endif()
	# Before PlayCore again: the renderer uses the core's GS code.
	target_link_libraries(playbench gsh_vulkan PlayCore)
	target_compile_definitions(playbench PRIVATE HAS_GSH_VULKAN=1)

	# Both Vulkan draw paths draw the same thing. Skipped without a Vulkan
	# device; the CI installs a software one (lavapipe).
	find_package(Python3 COMPONENTS Interpreter)
	if(Python3_FOUND)
		add_test(NAME VulkanDrawPaths
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CompareVulkanPaths.py
				$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
		)
		set_tests_properties(VulkanDrawPaths PROPERTIES SKIP_RETURN_CODE 77)
		add_test(NAME VulkanUpscaling
			COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CompareUpscaled.py
				$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
		)
		set_tests_properties(VulkanUpscaling PROPERTIES SKIP_RETURN_CODE 77)
	endif()

	# GS readback returns this frame's data on both draw paths: the program
	# exits early on stale data. Run past the 16 frames that the renderer once
	# needed to see before it stopped waiting for transfers.
	add_test(NAME VulkanReadback
		COMMAND playbench --gs vulkan --warmup 0 --frames 40 --timeout 120
			${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_readback.elf
	)
	add_test(NAME VulkanReadbackBasic
		COMMAND playbench --gs vulkan --setting renderer.vulkan.basicfeatures=true --warmup 0 --frames 40 --timeout 120
			${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_readback.elf
	)
	set_tests_properties(VulkanReadback VulkanReadbackBasic PROPERTIES SKIP_RETURN_CODE 77)

	# Texture edges, 16 bit readbacks, the texture function's product and
	# dithering, on both draw paths: the programs exit early on a wrong pixel.
	foreach(CHECK_NAME gs_edges gs_exact)
		foreach(BASIC_FEATURES false true)
			add_test(NAME Vulkan_${CHECK_NAME}_basicfeatures_${BASIC_FEATURES}
				COMMAND playbench --gs vulkan --setting renderer.vulkan.basicfeatures=${BASIC_FEATURES} --warmup 0 --frames 10 --timeout 120
					${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/${CHECK_NAME}.elf
			)
			set_tests_properties(Vulkan_${CHECK_NAME}_basicfeatures_${BASIC_FEATURES} PROPERTIES SKIP_RETURN_CODE 77)
		endforeach()
	endforeach()
endif()

# The OpenGL renderer, off screen (--gs opengl), through EGL without a
# surface. Linux only: elsewhere the frontends make the context.
if(TARGET_PLATFORM_UNIX AND NOT EMSCRIPTEN)
	find_package(GLEW)
	if(GLEW_FOUND)
		if(NOT TARGET gsh_opengl)
			add_subdirectory(
				${CMAKE_CURRENT_SOURCE_DIR}/../../Source/gs/GSH_OpenGL
				${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_OpenGL
			)
		endif()
		target_sources(playbench PRIVATE GSH_OpenGLOffscreen.cpp GSH_OpenGLOffscreen.h)
		target_link_libraries(playbench gsh_opengl PlayCore ${CMAKE_DL_LIBS})
		target_compile_definitions(playbench PRIVATE HAS_GSH_OPENGL=1)
		add_test(NAME OpenGL_gs_edges
			COMMAND playbench --gs opengl --warmup 0 --frames 10 --timeout 120
				${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_edges.elf
		)
		set_tests_properties(OpenGL_gs_edges PROPERTIES SKIP_RETURN_CODE 77)
		# Exact blending needs a GPU that lets shaders read the frame buffer: Mesa's
		# software one does.
		add_test(NAME OpenGL_gs_exact
			COMMAND playbench --gs opengl --warmup 0 --frames 10 --timeout 120
				${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_exact.elf
		)
		set_tests_properties(OpenGL_gs_exact PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1")
	endif()
endif()

# Where presentation puts the picture, for each aspect ratio and scaling
# option, on every renderer that can present off screen here.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
	add_test(NAME Presentation
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CheckPresentation.py
			$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
	)
	set_tests_properties(Presentation PROPERTIES SKIP_RETURN_CODE 77)

	# Post-processing at presentation (filtering, line blending, scanlines):
	# the window must match one computed from the displayed picture.
	add_test(NAME PostProcess
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CheckPostProcess.py
			$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
	)
	set_tests_properties(PostProcess PROPERTIES SKIP_RETURN_CODE 77)

	# The Vulkan and OpenGL renderers draw the same picture of gs_scenes,
	# outside the areas where OpenGL has known gaps (docs/RENDERERS.md).
	add_test(NAME RendererConformance
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CheckRendererConformance.py
			$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
	)
	set_tests_properties(RendererConformance PROPERTIES SKIP_RETURN_CODE 77)

	# Vulkan pipelines kept on disk: a second run prewarms every draw
	# pipeline the first used and creates none while drawing, on both draw
	# paths, at 1x and 2x; damaged files are ignored.
	add_test(NAME VulkanPipelineCache
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/CheckPipelineCache.py
			$<TARGET_FILE:playbench> ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench/gs_scenes.elf
	)
	set_tests_properties(VulkanPipelineCache PROPERTIES SKIP_RETURN_CODE 77)
endif()

# Smoke test: every benchmark program boots and runs for a few frames.
# Real measurements are made with tools/Benchmark/RunBenchmarks.py.
set(BENCH_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/bench)
foreach(BENCH_NAME ee_int ee_fpu vu0_macro gif_path3 vu1_xform)
	add_test(NAME Bench_${BENCH_NAME}
		COMMAND playbench --warmup 2 --frames 10 --timeout 120 ${BENCH_DIR}/${BENCH_NAME}.elf
	)
endforeach()
