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
          walk_stencil_registers gpu_resource_registry display_list_fill_arrays vtable_display_list_instances
          display_list_build display_list_init display_list_set_view display_list_order_parts view_frustum_from_matrix
          view_frustum_test model_part_group_test model_parts_select sort_key_front_to_back sort_key_back_to_front
          vtable_sort_key_function import_process_time_counter import_process_time_frequency
          display_list_build_named_call pass_job_list_build_call
  DEPENDS "${repo}/tools/guest_symbols.py" "${decomp_symbols}"
  VERBATIM)

# The game walks rbp chains in crash reports; both sides keep frame pointers.
add_compile_options(-Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -gline-tables-only -gz=zstd)

# The console's CPU has both; the game's own code uses them throughout.
set_source_files_properties(src/display_list_arrays.cpp src/display_list_build.cpp PROPERTIES COMPILE_OPTIONS "-mavx;-mfma;-ffp-contract=off")

add_library(astrobot_pieces STATIC src/display_list_arrays.cpp src/display_list_build.cpp src/display_list_walk.cpp src/guest_entry.cpp src/list_cuts.cpp src/list_recorder.cpp src/renderer_depth.cpp src/scene_depth.cpp src/shared_poses.cpp "${guest_symbols}")
target_include_directories(astrobot_pieces PUBLIC src "${CMAKE_CURRENT_BINARY_DIR}/generated"
                           "${repo}/external/KytyPS5/src")
target_link_libraries(astrobot_pieces PUBLIC lucent::lucent)

# Preloaded into the game, so it exports nothing the game's own symbols could meet.
add_library(astrobot_native MODULE src/native_pieces.cpp)
set_target_properties(astrobot_native PROPERTIES PREFIX "")
target_link_libraries(astrobot_native PRIVATE astrobot_pieces)
target_link_options(astrobot_native PRIVATE -Wl,--no-undefined
                    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")
set_target_properties(astrobot_native PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/exports.map")

# Weighs a recording of display lists offline.
add_executable(weigh_lists tools/weigh_lists.cpp)
target_link_libraries(weigh_lists PRIVATE astrobot_pieces)

foreach(piece display_list_arrays display_list_build display_list_walk scene_depth shared_poses)
  add_executable(${piece}_test tests/${piece}_test.cpp tests/original_code.cpp)
  target_link_libraries(${piece}_test PRIVATE astrobot_pieces)
  target_link_options(${piece}_test PRIVATE -pie) # the game's own addresses stay free
endforeach()
