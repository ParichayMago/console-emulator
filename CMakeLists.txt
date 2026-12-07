cmake_minimum_required(VERSION 3.16)
project(Cobble VERSION 0.1.0 LANGUAGES CXX)

# Everything the build produces goes under <repo>/build (or a folder inside it), never next to sources.
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  get_filename_component(_cobble_bin "${CMAKE_BINARY_DIR}" REALPATH)
  get_filename_component(_cobble_want "${CMAKE_SOURCE_DIR}/build" REALPATH)
  string(FIND "${_cobble_bin}/" "${_cobble_want}/" _cobble_pos)
  if(NOT _cobble_pos EQUAL 0)
    message(FATAL_ERROR
      "Configure the Cobble build in ${CMAKE_SOURCE_DIR}/build:\n"
      "    cmake -S . -B build && cmake --build build\n"
      "If you just ran CMake somewhere else, delete the CMakeCache.txt and CMakeFiles it left there.")
  endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

option(COBBLE_BUILD_APP "Build the emulator window (needs SDL2 and Dear ImGui)" ON)
option(COBBLE_BUILD_TESTS "Build the unit tests (needs doctest)" ON)

add_library(cobble_warnings INTERFACE)
target_compile_options(cobble_warnings INTERFACE -Wall -Wextra -Wpedantic)

# Console core: CPU, memory map, video, I/O, cartridges, instruction table.
add_library(cobble_core STATIC
  src/core/cartridge.cpp
  src/core/cpu.cpp
  src/core/isa.cpp
  src/core/machine.cpp)
target_include_directories(cobble_core PUBLIC src/core)
target_link_libraries(cobble_core PRIVATE cobble_warnings)

# Assembler.
add_library(cobble_asm STATIC src/asm/assembler.cpp src/asm/png_tiles.cpp)
target_include_directories(cobble_asm PUBLIC src/asm)
target_include_directories(cobble_asm SYSTEM PRIVATE third_party/stb)
target_link_libraries(cobble_asm PUBLIC cobble_core PRIVATE cobble_warnings)

add_executable(cobble-asm src/asm/main.cpp)
target_link_libraries(cobble-asm PRIVATE cobble_asm cobble_warnings)

# Cartridges shipped with the repo, assembled into build/carts.
set(COBBLE_CART_DIR ${CMAKE_BINARY_DIR}/carts)
function(cobble_cartridge name source)
  get_filename_component(_dir "${source}" DIRECTORY)
  file(GLOB _deps CONFIGURE_DEPENDS "${_dir}/*.asm" "${_dir}/*.inc")
  add_custom_command(
    OUTPUT ${COBBLE_CART_DIR}/${name}.cob
    COMMAND ${CMAKE_COMMAND} -E make_directory ${COBBLE_CART_DIR}
    COMMAND cobble-asm ${source} -o ${COBBLE_CART_DIR}/${name}.cob --symbols ${COBBLE_CART_DIR}/${name}.sym
    DEPENDS cobble-asm ${_deps}
    COMMENT "Assembling cartridge ${name}.cob"
    VERBATIM)
  add_custom_target(cart_${name} ALL DEPENDS ${COBBLE_CART_DIR}/${name}.cob)
endfunction()
cobble_cartridge(testpic ${CMAKE_SOURCE_DIR}/carts/testpic/testpic.asm)
cobble_cartridge(orchard ${CMAKE_SOURCE_DIR}/carts/orchard/orchard.asm)

# Front-end helpers that need neither SDL nor ImGui, so the tests can use them.
add_library(cobble_app_support STATIC src/app/breakpoints.cpp src/app/cart_path.cpp src/app/file_watcher.cpp src/app/listing.cpp
  src/app/live_source.cpp src/app/memory_view.cpp src/app/panel_layout.cpp src/app/recent_files.cpp src/app/screenshot.cpp
  src/app/sound_recorder.cpp src/app/sound_view.cpp src/app/symbol_table.cpp src/app/tile_inspector.cpp src/app/wav.cpp)
target_include_directories(cobble_app_support PUBLIC src/app)
target_include_directories(cobble_app_support SYSTEM PRIVATE third_party/stb)
target_link_libraries(cobble_app_support PUBLIC cobble_asm cobble_core PRIVATE cobble_warnings)

# Emulator window.
if(COBBLE_BUILD_APP)
  find_package(SDL2 REQUIRED)
  find_package(imgui CONFIG QUIET)
  if(NOT imgui_FOUND)
    message(FATAL_ERROR
      "Dear ImGui was not found. Point CMake at an installed imgui package with "
      "-Dimgui_DIR=<prefix>/lib/cmake/imgui, or configure with -DCOBBLE_BUILD_APP=OFF to build "
      "only the core, the assembler and the tests.")
  endif()
  add_executable(cobble
    src/app/app.cpp
    src/app/file_browser.cpp
    src/app/main.cpp)
  target_link_libraries(cobble PRIVATE cobble_core cobble_app_support imgui::imgui SDL2::SDL2 cobble_warnings)
endif()

# Tests.
if(COBBLE_BUILD_TESTS)
  find_package(doctest CONFIG QUIET)
  if(doctest_FOUND)
    enable_testing()
    add_executable(cobble_tests
      tests/main.cpp
      tests/test_assembler.cpp
      tests/test_breakpoints.cpp
      tests/test_cartridge.cpp
      tests/test_cpu.cpp
      tests/test_file_watcher.cpp
      tests/test_listing.cpp
      tests/test_live_source.cpp
      tests/test_machine.cpp
      tests/test_memory_view.cpp
      tests/test_orchard.cpp
      tests/test_panel_layout.cpp
      tests/test_png_tiles.cpp
      tests/test_recent_files.cpp
      tests/test_screenshot.cpp
      tests/test_sound_recorder.cpp
      tests/test_sound_view.cpp
      tests/test_spec_tables.cpp
      tests/test_testpic.cpp
      tests/test_tile_inspector.cpp
      tests/test_wav.cpp)
    target_link_libraries(cobble_tests PRIVATE cobble_asm cobble_app_support doctest::doctest cobble_warnings)
    target_include_directories(cobble_tests SYSTEM PRIVATE third_party/stb)
    target_compile_definitions(cobble_tests PRIVATE
      COBBLE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME cobble_tests COMMAND cobble_tests)
  else()
    message(WARNING "doctest not found; unit tests will not be built")
  endif()
endif()
