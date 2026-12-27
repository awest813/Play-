cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(Play)

if(NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()
list(APPEND UI_JS_PROJECT_LIBS PlayCore)

if(NOT TARGET ui_shared)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../ui_shared
		${CMAKE_CURRENT_BINARY_DIR}/ui_shared
	)
endif()
list(APPEND UI_JS_PROJECT_LIBS ui_shared)

if(NOT TARGET gsh_opengl)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../gs/GSH_OpenGL
		${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_OpenGL
	)
endif()
list(APPEND UI_JS_PROJECT_LIBS gsh_opengl)

if(NOT TARGET audio_queue)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../sound/AudioQueue
		${CMAKE_CURRENT_BINARY_DIR}/AudioQueue
	)
endif()
list(APPEND UI_JS_PROJECT_LIBS audio_queue)

add_executable(Play
	GSH_OpenGLJs.cpp
	GSH_OpenGLJs.h
	InputProviderEmscripten.cpp
	InputProviderEmscripten.h
	Main.cpp
	OpfsBackend.cpp
	SH_WebAudio.cpp
	SH_WebAudio.h
)
#OpfsBackend.cpp builds a source of Emscripten's.
set_source_files_properties(OpfsBackend.cpp PROPERTIES
	COMPILE_OPTIONS "-I${EMSCRIPTEN_ROOT_PATH}/system/lib/wasmfs;-I${EMSCRIPTEN_ROOT_PATH}/system/lib/pthread"
)
target_link_libraries(Play PUBLIC ${UI_JS_PROJECT_LIBS})

target_link_options(Play PRIVATE "--bind")
target_link_options(Play PRIVATE "-sMODULARIZE=1")
target_link_options(Play PRIVATE "-sEXPORT_ES6=1")
target_link_options(Play PRIVATE "-sUSE_ES6_IMPORT_META=0")
target_link_options(Play PRIVATE "-sEXPORTED_FUNCTIONS=['_main', '_initVm']")
# DiscImageDevice copies disc reads into HEAPU8 and wakes the reader through HEAP32,
# whose memory SoundOutput reads sound from.
target_link_options(Play PRIVATE "-sEXPORTED_RUNTIME_METHODS=['ccall', 'FS', 'HEAPU8', 'HEAP32']")
target_link_options(Play PRIVATE "-sFORCE_FILESYSTEM")
# Memory cards and save states live under the personal data path, which is put
# in the origin private file system (OPFS). Only WasmFS can do that.
target_link_options(Play PRIVATE "-sWASMFS")
target_link_options(Play PRIVATE "-sALLOW_TABLE_GROWTH")
# The default heap is 16MB. EE RAM alone is 32MB, so boot copies the
# SharedArrayBuffer several times as it grows. Start at 256MB, a size a
# cross-origin-isolated desktop browser can allocate, and allow growth up to
# 1GB for the JIT cache. A low-memory tab can still fail to instantiate.
target_link_options(Play PRIVATE "-sINITIAL_MEMORY=268435456")
target_link_options(Play PRIVATE "-sMAXIMUM_MEMORY=1073741824")
target_link_options(Play PRIVATE "-sALLOW_MEMORY_GROWTH")
#target_link_options(Play PRIVATE "-sASSERTIONS=2")
target_link_options(Play PRIVATE "-sEXPORT_NAME=Play")
# The GS, startup, OPFS, emulation, sound and disc reading threads.
target_link_options(Play PRIVATE "-sPTHREAD_POOL_SIZE=6")
target_link_options(Play PRIVATE "-sWASM_BIGINT")
# The GS thread owns #outputCanvas as an OffscreenCanvas and issues WebGL there.
# OFFSCREEN_FRAMEBUFFER would proxy every GL call back to the browser main thread.
target_link_options(Play PRIVATE "-sOFFSCREENCANVAS_SUPPORT=1")
target_link_options(Play PRIVATE "-sENVIRONMENT=web,worker")
target_link_options(Play PRIVATE "-sUSE_WEBGL2=1")
