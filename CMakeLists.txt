cmake_minimum_required(VERSION 3.25)
project(rpglite LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(RPGLITE_BUILD_TESTS "Build the unit test executable" ON)

include(FetchContent)

# --- Dependencies ------------------------------------------------------------
# SDL3: window, GL context, input, timing. Built static so there is no DLL to ship.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
  URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SYSTEM
)
FetchContent_MakeAvailable(SDL3)

# --- Shared compile settings for our own targets ------------------------------
function(rpglite_target_defaults target)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
  if(MINGW)
    # Fully static exe: no libstdc++/libgcc/winpthread DLLs needed next to it.
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

# --- Engine (static library, knows nothing about the game) --------------------
add_library(engine STATIC
  engine/app/app.cpp
  engine/core/file.cpp
  engine/core/fixed_timestep.cpp
  engine/core/log.cpp
  engine/gfx/gl.cpp
  engine/gfx/mesh.cpp
  engine/gfx/mesh_data.cpp
  engine/gfx/shader.cpp
  engine/gfx/texture_array.cpp
  engine/math/noise.cpp
  engine/proc/material_library.cpp
  engine/proc/pattern.cpp
  engine/proc/texture_recipe.cpp
  engine/platform/input.cpp
  engine/platform/screenshot.cpp
  engine/platform/time.cpp
  engine/platform/window.cpp
)
target_include_directories(engine PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(engine PUBLIC SDL3::SDL3-static)
rpglite_target_defaults(engine)

# --- Game ---------------------------------------------------------------------
# All game code except main() is a library, so tests can link it.
add_library(game STATIC
  game/gallery.cpp
  game/lighting.cpp
  game/materials.cpp
  game/rpg_app.cpp
  game/world/fly_camera.cpp
  game/world/terrain.cpp
  game/world/world.cpp
)
target_link_libraries(game PUBLIC engine)
# Shaders and data/ are read from the source tree at runtime, so edits show up with F5 and no rebuild.
target_compile_definitions(game PRIVATE RPGLITE_ASSET_DIR="${PROJECT_SOURCE_DIR}")
rpglite_target_defaults(game)

add_executable(rpglite game/main.cpp)
target_link_libraries(rpglite PRIVATE game)
rpglite_target_defaults(rpglite)

# --- Tests --------------------------------------------------------------------
if(RPGLITE_BUILD_TESTS)
  set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
  set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
  FetchContent_Declare(doctest
    URL https://github.com/doctest/doctest/archive/refs/tags/v2.5.3.tar.gz
    URL_HASH SHA256=174ebc4e769928959614789c5b4e9c3d0a0f81a62bb608756b127bfebfb21331
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM
  )
  FetchContent_MakeAvailable(doctest)

  enable_testing()
  add_executable(rpglite_tests
    tests/test_main.cpp
    tests/core/fixed_timestep_test.cpp
    tests/gfx/mesh_data_test.cpp
    tests/math/frustum_test.cpp
    tests/math/math_test.cpp
    tests/math/noise_test.cpp
    tests/proc/material_library_test.cpp
    tests/proc/pattern_test.cpp
    tests/proc/texture_recipe_test.cpp
    tests/world/terrain_test.cpp
  )
  target_link_libraries(rpglite_tests PRIVATE game doctest::doctest)
  rpglite_target_defaults(rpglite_tests)
  add_test(NAME rpglite_tests COMMAND rpglite_tests)
endif()
