cmake_minimum_required(VERSION 3.16)
project(retro4k C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# Link SDL2 statically. A dynamic link to a package-manager SDL2 produces a
# binary that only runs on the machine that built it: the .app ends up with an
# absolute /opt/homebrew/... dependency and dies in dyld on the user's Mac.
option(R4K_SDL2_STATIC "Link SDL2 statically (self-contained binary)" OFF)
option(R4K_HANDHELD "Handheld friendly build (gamepad-only UI, larger playfield)" OFF)

set(R4K_SOURCES
  src/main.c
  src/engine.c
  src/canvas.c
  src/audio.c
  src/music.c
  src/launcher.c
  src/games/drop.c
  src/games/capsule.c
  src/games/runner.c
)

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  # Cross-compiling from Linux with mingw-w64: use the vendored SDL2.
  set(SDL2_MINGW_DIR
      "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sdl2-mingw/SDL2-2.32.10/x86_64-w64-mingw32"
      CACHE PATH "mingw-w64 SDL2 prefix")
  add_executable(retro4k WIN32 ${R4K_SOURCES})
  target_include_directories(retro4k PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    "${SDL2_MINGW_DIR}/include"
    "${SDL2_MINGW_DIR}/include/SDL2")
  target_link_directories(retro4k PRIVATE "${SDL2_MINGW_DIR}/lib")
  target_link_libraries(retro4k PRIVATE mingw32 SDL2main SDL2 m)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED sdl2)
  add_executable(retro4k ${R4K_SOURCES})
  target_include_directories(retro4k PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${SDL2_INCLUDE_DIRS})

  if(R4K_SDL2_STATIC)
    # `-lSDL2` is not enough: when both libSDL2.a and a shared libSDL2 are
    # present the linker silently picks the shared one. Name the archive
    # explicitly, and keep the rest of pkg-config's static flags (on macOS
    # those include -framework Cocoa and friends, which must not be dropped).
    execute_process(COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=libdir sdl2
      OUTPUT_VARIABLE _sdl2_libdir OUTPUT_STRIP_TRAILING_WHITESPACE)
    find_library(SDL2_STATIC_ARCHIVE NAMES libSDL2.a SDL2
      PATHS "${_sdl2_libdir}" NO_DEFAULT_PATH)
    if(NOT SDL2_STATIC_ARCHIVE)
      message(FATAL_ERROR "no static SDL2 archive in ${_sdl2_libdir}")
    endif()

    execute_process(COMMAND ${PKG_CONFIG_EXECUTABLE} --static --libs sdl2
      OUTPUT_VARIABLE _sdl2_all
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE _sdl2_rc)
    if(NOT _sdl2_rc EQUAL 0)
      message(FATAL_ERROR "pkg-config --static --libs sdl2 failed")
    endif()
    separate_arguments(_sdl2_all_list UNIX_COMMAND "${_sdl2_all}")
    set(_sdl2_extra "")
    foreach(_f ${_sdl2_all_list})
      if(NOT _f STREQUAL "-lSDL2")
        list(APPEND _sdl2_extra "${_f}")
      endif()
    endforeach()

    message(STATUS "static SDL2 archive: ${SDL2_STATIC_ARCHIVE}")
    target_link_libraries(retro4k PRIVATE "${SDL2_STATIC_ARCHIVE}" ${_sdl2_extra})
  else()
    target_link_directories(retro4k PRIVATE ${SDL2_LIBRARY_DIRS})
    target_link_libraries(retro4k PRIVATE ${SDL2_LIBRARIES} m)
  endif()
endif()

if(R4K_HANDHELD)
  target_compile_definitions(retro4k PRIVATE R4K_HANDHELD=1)
endif()
