# Opt-in sanitizer instrumentation for every target in the build.
#
# Set PLAY_SANITIZERS to a semicolon-separated list, for example:
#   -DPLAY_SANITIZERS="address;undefined"
#   -DPLAY_SANITIZERS=thread
# The "asan" and "tsan" presets in CMakePresets.json set this for you.
#
# Supported values: address, undefined, thread, leak.
# MSVC only supports "address".

set(PLAY_SANITIZERS "" CACHE STRING "Sanitizers to build with (semicolon-separated: address;undefined;thread;leak)")

if(NOT PLAY_SANITIZERS)
	return()
endif()

set(_play_known_sanitizers address undefined thread leak)
foreach(_sanitizer IN LISTS PLAY_SANITIZERS)
	if(NOT _sanitizer IN_LIST _play_known_sanitizers)
		message(FATAL_ERROR "Unknown sanitizer '${_sanitizer}' in PLAY_SANITIZERS. Supported: ${_play_known_sanitizers}")
	endif()
endforeach()

if("thread" IN_LIST PLAY_SANITIZERS AND ("address" IN_LIST PLAY_SANITIZERS OR "leak" IN_LIST PLAY_SANITIZERS))
	message(FATAL_ERROR "The thread sanitizer cannot be combined with the address or leak sanitizers.")
endif()

if(MSVC)
	if(NOT PLAY_SANITIZERS STREQUAL "address")
		message(FATAL_ERROR "MSVC only supports PLAY_SANITIZERS=address.")
	endif()
	add_compile_options(/fsanitize=address /Zi)
	add_link_options(/INCREMENTAL:NO)
else()
	list(JOIN PLAY_SANITIZERS "," _play_sanitizer_list)
	add_compile_options(-fsanitize=${_play_sanitizer_list} -fno-omit-frame-pointer -g)
	add_link_options(-fsanitize=${_play_sanitizer_list})
	if("undefined" IN_LIST PLAY_SANITIZERS)
		# Make undefined-behaviour reports fail the program instead of only printing.
		add_compile_options(-fno-sanitize-recover=undefined)
		if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
			# The "function" check reads a type signature stored just before the target
			# of every indirect call. Code emitted by the JIT has no such signature, so
			# the check faults when a JIT block starts at the beginning of a page.
			add_compile_options(-fno-sanitize=function)
		elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
			message(WARNING "GCC's UndefinedBehaviorSanitizer reports a false null-pointer error on "
				"member-function-pointer calls (for example in the VU instruction dispatch). "
				"Use Clang for UBSan builds; the asan preset does this.")
		endif()
	endif()
endif()

message(STATUS "Sanitizers enabled: ${PLAY_SANITIZERS}")
