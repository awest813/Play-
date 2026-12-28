# Fuzz targets for the parsers that read untrusted files: disc images, ELF
# executables and saves. See tests/fuzz/README.md.

set(PLAY_FUZZ_TARGETS
	Chd
	Cso
	CueSheet
	Elf
	Isz
	Mds
	OpticalMedia
	Save
)

set(PLAY_FUZZ_CORPUS_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/fuzz)

foreach(TARGET_SUFFIX IN LISTS PLAY_FUZZ_TARGETS)
	string(TOLOWER ${TARGET_SUFFIX} TARGET_SUFFIX_LOWER)
	set(TARGET_NAME fuzz_${TARGET_SUFFIX_LOWER})

	if(PLAY_BUILD_FUZZERS)
		add_executable(${TARGET_NAME} Fuzz${TARGET_SUFFIX}.cpp FuzzAppConfig.cpp FuzzCommon.h)
		target_compile_options(${TARGET_NAME} PRIVATE -fsanitize=fuzzer)
		target_link_options(${TARGET_NAME} PRIVATE -fsanitize=fuzzer)
		# -runs=0 replays the corpus once and exits instead of fuzzing. The limits
		# make hangs and huge allocations fail the replay, as they do while fuzzing.
		set(REPLAY_ARGS -runs=0 -timeout=10 -malloc_limit_mb=512)
	else()
		add_executable(${TARGET_NAME} Fuzz${TARGET_SUFFIX}.cpp FuzzAppConfig.cpp FuzzCommon.h FuzzStandaloneMain.cpp)
		set(REPLAY_ARGS)
	endif()
	target_link_libraries(${TARGET_NAME} PlayCore)
	target_include_directories(${TARGET_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../Source)

	set(CORPUS_DIR ${PLAY_FUZZ_CORPUS_ROOT}/${TARGET_SUFFIX_LOWER})
	if(BUILD_TESTS AND EXISTS ${CORPUS_DIR})
		add_test(NAME Fuzz${TARGET_SUFFIX}Corpus COMMAND ${TARGET_NAME} ${REPLAY_ARGS} ${CORPUS_DIR})
	endif()
endforeach()

# Not a fuzzer: checks that the valid seed images still decode correctly, so that
# hardening a parser can't silently break well-formed images.
if(BUILD_TESTS)
	add_executable(fuzz_seedcheck SeedCheck.cpp FuzzAppConfig.cpp)
	target_link_libraries(fuzz_seedcheck PlayCore)
	target_include_directories(fuzz_seedcheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../Source)
	add_test(NAME FuzzSeedImagesDecode COMMAND fuzz_seedcheck ${PLAY_FUZZ_CORPUS_ROOT})
endif()
