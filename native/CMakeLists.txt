cmake_minimum_required(VERSION 3.25)
project(astrobot_native LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(decomp_symbols "${repo}/external/astrobot-decomp/symbols/eboot.csv" CACHE FILEPATH "The decomp's symbol map")
add_subdirectory("${repo}/external/lucent" lucent EXCLUDE_FROM_ALL)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(guest_symbols "${CMAKE_CURRENT_BINARY_DIR}/generated/guest_symbols.h")
add_custom_command(
  OUTPUT "${guest_symbols}"
  COMMAND Python3::Interpreter "${repo}/tools/guest_symbols.py" --symbols "${decomp_symbols}" --out "${guest_symbols}"
          display_list_draw_items display_list_draw_items_culled material_state_apply register_writer_put
          walk_stencil_registers gpu_resource_registry vtable_display_list_instances
  DEPENDS "${repo}/tools/guest_symbols.py" "${decomp_symbols}"
  VERBATIM)

# The game walks rbp chains in crash reports; both sides keep frame pointers.
add_compile_options(-Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -gline-tables-only -gz=zstd)

add_library(astrobot_pieces STATIC src/display_list_walk.cpp src/guest_entry.cpp "${guest_symbols}")
target_include_directories(astrobot_pieces PUBLIC src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(astrobot_pieces PUBLIC lucent::lucent)

# Preloaded into the game, so it exports nothing the game's own symbols could meet.
add_library(astrobot_native MODULE src/native_pieces.cpp)
set_target_properties(astrobot_native PROPERTIES PREFIX "")
target_link_libraries(astrobot_native PRIVATE astrobot_pieces)
target_link_options(astrobot_native PRIVATE -Wl,--no-undefined
                    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")
set_target_properties(astrobot_native PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")

add_executable(display_list_walk_test tests/display_list_walk_test.cpp tests/original_code.cpp)
target_link_libraries(display_list_walk_test PRIVATE astrobot_pieces)
target_link_options(display_list_walk_test PRIVATE -pie) # the game's own addresses stay free
