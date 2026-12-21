# Builds the vendored SDL3 (SDL/) as a static library with only what Play!
# uses: audio output and game controllers. This file is ours, not upstream's.
cmake_minimum_required(VERSION 3.18)

if(TARGET SDL3::SDL3-static)
	return()
endif()

function(play_add_sdl3)
	set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	set(SDL_STATIC ON CACHE BOOL "" FORCE)
	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	set(SDL_AUDIO ON CACHE BOOL "" FORCE)
	set(SDL_JOYSTICK ON CACHE BOOL "" FORCE)
	set(SDL_HAPTIC ON CACHE BOOL "" FORCE)
	set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
	set(SDL_SENSOR ON CACHE BOOL "" FORCE)
	foreach(SUBSYSTEM VIDEO GPU RENDER CAMERA POWER DIALOG TRAY)
		set(SDL_${SUBSYSTEM} OFF CACHE BOOL "" FORCE)
	endforeach()
	# No windows on purpose: skip the check for X11 or Wayland
	set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
	set(SDL_IBUS OFF CACHE BOOL "" FORCE)
	set(SDL_LIBURING OFF CACHE BOOL "" FORCE)
	# Play! can also be built as a shared library (libretro)
	set(CMAKE_POSITION_INDEPENDENT_CODE ON)
	add_subdirectory(SDL ${CMAKE_CURRENT_BINARY_DIR}/SDL EXCLUDE_FROM_ALL)
endfunction()
play_add_sdl3()

# SDL loads these libraries at run time, but only the ones whose headers were
# there at build time. Without any, it builds fine and stays silent.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	find_path(PLAY_ALSA_INCLUDE_DIR alsa/asoundlib.h)
	find_path(PLAY_PULSEAUDIO_INCLUDE_DIR pulse/pulseaudio.h)
	if(NOT PLAY_ALSA_INCLUDE_DIR AND NOT PLAY_PULSEAUDIO_INCLUDE_DIR)
		message(WARNING "No ALSA or PulseAudio headers: Play! will have no sound. Install libasound2-dev and libpulse-dev (or your distribution's equivalents).")
	endif()
endif()
