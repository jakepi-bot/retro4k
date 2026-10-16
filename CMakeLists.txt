cmake_minimum_required(VERSION 3.16)
project(retro4k C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

set(R4K_SOURCES
  src/main.c
  src/engine.c
  src/canvas.c
  src/audio.c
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
  target_link_directories(retro4k PRIVATE ${SDL2_LIBRARY_DIRS})
  target_link_libraries(retro4k PRIVATE ${SDL2_LIBRARIES} m)
endif()
