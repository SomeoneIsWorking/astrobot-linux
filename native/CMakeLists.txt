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
          lod_select model_lod_job_a model_lod_job_b view_volume_outside_test view_volume_inside_test scene_model_components_count
          scene_model_lights_submit scene_attachment_submit deformer_shapes_set tbb_allocate_continuation tbb_allocate_child
          vtable_model_lod_job_a vtable_model_lod_job_b view_frustum_test view_frustum_test_turned vtable_jsa_grass model_instance_level_show model_part_group_test model_parts_select sort_key_front_to_back sort_key_back_to_front
          vtable_sort_key_function import_process_time_counter import_process_time_frequency
          g_gfx_settings vtable_model_holder
          draw_request_submit g_bucket_registry material_base_find display_list_build_named pass_job_init pass_job_list_push
          pass_job_list_build pass_job_list_prepare g_container_allocate vtable_list_filter vtable_list_filter_hooks
          vtable_list_filter_region vtable_list_build_job g_thread_count list_registry_place list_statistics_place
          display_list_run display_list_execute display_list_instances stage_prepare_job stage_prepare_run render_stage_run
          stage_debug_text sdk_error_report import_delete gfx_pass_end gfx_depth_write_mask_set g_app_config g_app_config_made
          effect_load effect_material_create effect_pass_draw effect_part_queue
          dir_shadow_stage_draw dir_shadow_cascades_fit import_powf frustum_planes_from_matrix gfx_depth_target_clear
          gfx_draw_indexed_indirect gfx_draw_indexed_instanced gfx_primitive_type_set
          gfx_state_flush
          table_sampler_wrap registers_border_color_table register_color_write_mask register_sample_rates
          register_viewport_transform register_sample_config register_screen_offset registers_sample_order registers_sample_places
          registers_sample_mask registers_depth_target registers_guard_band registers_color_target registers_screen_scissor
          registers_viewport table_shader_records table_buffer_formats table_buffer_layouts table_attribute_layouts
          table_attribute_formats import_dma_data import_release_mem import_cx_packet_add_registers import_cx_packet_set_address
          import_draw_index_indirect import_draw_index_offset import_set_base_indirect_args
          import_set_cx_registers_indirect import_set_index_buffer import_set_index_count import_set_index_size
          import_set_num_instances import_set_sh_registers_indirect import_set_uc_registers_indirect
          import_sh_packet_add_registers import_sh_packet_set_address import_stall_command_buffer_parser
          import_uc_packet_add_registers import_uc_packet_set_address instance_arrays_bind
          instance_index_buffer_default mesh_bones_bind mesh_draw_indexed mesh_draw_indexed_indirect mesh_draw_indexed_vtable
          polygon_offset_scale_unit register_blend_control register_index_offset register_polygon_offset_clamp
          register_polygon_offset_format register_polygon_offset_limit register_state_1448
          register_stencil_reference_back register_stencil_reference_front register_writer_put_context
          register_writer_put_user_config registers_blend_constant shader_record_renew registers_depth_bounds
          registers_polygon_offset_back registers_polygon_offset_front table_depth_function
          table_stencil_depth_fail_back table_stencil_depth_fail_front table_stencil_fail_back
          table_stencil_fail_front table_stencil_function_back table_stencil_function_front table_stencil_pass_back
          table_stencil_pass_front tables_blend_target_0 tables_blend_targets
          handle_free handle_release std_function_swap ui_page_options_bind ui_toggle_list_disable_row ui_toggle_list_enable_row ui_toggle_list_find_row
          ui_plain_list_disable_row ui_plain_list_enable_row ui_plain_list_find_row ui_plain_row_previous ui_plain_row_next ui_plain_row_select ui_plain_row_show
          ui_scroller_hide ui_scroller_open_first ui_scroller_page_next ui_scroller_page_previous ui_scroller_show
          ui_scroller_turn_end ui_scroller_turn_update ui_scroller_update renderer_begin_frame dir_shadow_texture_for_size
          ui_toggle_row_next ui_toggle_row_previous ui_toggle_row_select ui_toggle_row_show
          g_sndz_engine sndz_category_param_fade sndz_category_pause sndz_category_state sndz_engine_init
          sndz_fader_update sndz_faders_init import_audio_out2_port_create import_audio_out2_port_set_attributes
          drs_size_width_u32_0 drs_size_height_u32_0 drs_size_width_u32_1 drs_size_height_u32_1 drs_size_width_u32_2
          drs_size_height_u32_2 drs_size_width_u16_0 drs_size_height_u16_0 drs_size_width_f32_0 drs_size_width_f32_1
          drs_size_width_f32_2 drs_tiles_x_u32 drs_tiles_y_u32 drs_level_check_stats drs_level_check_stage
          drs_level_check_stage_width drs_level_check_stage_u16 drs_level_check_width drs_level_check_path
          drs_level_check_ratio drs_level_check_path_width drs_width_ratio_switch
          drs_fixed_level_set drs_fixed_level_switch_set drs_scene_level drs_update world_drs_update
          world_frame_begin world_frame_stages world_release world_stages_build world_stages_build_next_level
          main_stage_init main_stage_all_levels_test post_reduced_store
          main_stage_create g_gfx_allocator world_frame_level_taken taa_jitter_current taa_jitter_previous
          deferred_lighting_tiled_test view_setup view_jitter_call import_tanf taalite_jitter_current_call taalite_jitter_previous_call
          activity_queue_clear activity_queue_push app_config_get app_context_class boot_parse_args class_list_make
          debug_text_draw dso_handle fnv1a_hash g_class_list g_free g_level_table g_play_session g_sequence_log_flags
          g_sequence_settings g_users import_cxa_atexit import_cxa_guard_acquire import_cxa_guard_release
          import_hide_splash_screen import_operator_new import_printf input_code_test job_start
          level_activity_available level_is_final_stage level_name_of_resource level_table_find
          level_table_find_activity level_table_get log_print object_create_child play_go_chunk_status play_go_get
          play_session_get product_next_settings_ctor product_next_settings_dtor save_data_get save_level_find
          save_world_flag sequence_activity_start sequence_activity_take sequence_common_level_start
          sequence_enter_level sequence_map_name sequence_map_released sequence_map_waits_for_name
          sequence_save_user sequence_update string_assign string_assign_characters time_frequency time_now
          users_ctor users_dtor vtable_error_dialog_call
          character_state_restore character_state_store checkpoint_activate checkpoint_request
          checkpoint_apply_music checkpoint_apply_objects checkpoint_records_music checkpoint_records_objects
          checkpoint_request_at checkpoint_restore_level checkpoint_restore_progress checkpoint_store_level
          checkpoint_store_progress coins_clear_pending_objects coins_drop_pending coins_show debug_print
          debug_warn g_coins_in_level g_main g_respawn_log_flags g_respawn_settings g_sound_engine game_mode_active handle_retain
          locator_name marker_place mutex_lock mutex_unlock motion_state_restore motion_state_store music_state_restore music_state_store
          pickup_checkpoint pickup_coins respawn_restore respawn_set_state respawn_settings_ctor
          respawn_arrival_enter respawn_arrival_update respawn_seconds_bright respawn_uses_wipe room_objects_of_class shared_lock shared_unlock
          game_mode_begin game_mode_end wipe_open wipe_picture_select word_set_erase app_context_loaded texture_find texture_load
          texture_made_grow texture_make_coarse texture_put texture_request texture_streamer_is_idle
          texture_streamer_pause texture_streamer_resume texture_streamer_thread texture_use_forget texture_use_get g_world
          respawn_state_update respawn_update room_gone_store room_made_forget room_objects_restore
          room_objects_store room_reset save_request save_set_coins sound_engine_ctor sound_engine_dtor sound_number_set
          sound_switch_set sound_values_store statistics_checkpoint timers_store
          render_graph_execute render_graph_node_execute render_graph_times_read render_node_scope_begin render_node_scope_end
          gfx_state_set_all vtable_query_result frame_timer_lap g_time_base g_time_frequency g_time_frequency_made
          import_tsc_frequency
          draw_thread_loop draw_worker_loop draw_geometry_job draw_extra_geometry_job draw_shadow_job draw_decal_job
          draw_thread_gbuffer_prepared draw_geometry_job_kick_count draw_extra_geometry_job_kick_count draw_shadow_job_entry
          draw_shadow_job_done condition_wait condition_signal frame_flip_wait frame_flip_submit frame_work_begin
          texture_requests_take material_textures_update stage_execute_job early_graph_run shown_picture_clear overlay_context
          gpu_pools_frame_end gpu_fence_write g_draw_contexts g_video_out g_frame_number import_flip_pending import_usleep
          import_suspend_point
          cloud_texture_ids cube_view_constants_set cube_view_set default_texture_ids default_textures_make
          dir_shadow_cascade_setup frame_step_70c1e40 frame_step_734a0d0 frame_step_74a7de0 g_resolution_controller
          g_resolution_controller_made import_logf import_sinf import_strcpy light_set_fill light_set_finish
          light_set_upload light_volume_set renderer_model_listener_afe0 renderer_model_listener_aff0
          renderer_model_listener_b2e0 resolution_controller_destroy resolution_controller_handle
          scene_map_28_copy_nodes scene_map_28_free_nodes scene_map_3f0_copy_nodes scene_map_3f0_free_nodes
          scene_map_48_copy_nodes scene_map_48_free_nodes scene_member_3c8_assign scene_member_88_assign
          scene_member_c8_assign scene_record_c0_copy_construct scene_record_c0_destroy scene_record_c0_first_assign
          scene_record_c0_second_assign table_dither_a table_dither_b table_dither_c tbb_allocate_root
          tbb_context_destroy temporal_jitter_on view_records_grow view_volume_from_matrix vtable_light_job vtable_loop_join
          vtable_resolution_controller vtable_resource_reference_a vtable_view_callback water_over_point dir_shadow_size_constant shadow_cascade_cap_max shadow_cascade_cap_max_cmp shadow_ratio_culling_load
  DEPENDS "${repo}/tools/guest_symbols.py" "${decomp_symbols}"
  VERBATIM)

# The game walks rbp chains in crash reports; both sides keep frame pointers.
add_compile_options(-Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -gline-tables-only -gz=zstd)

# The console's CPU has both; the game's own code uses them throughout.
set_source_files_properties(src/cube_views.cpp src/cull_views.cpp src/display_list_arrays.cpp src/display_list_build.cpp src/far_shadows.cpp src/frame_constants.cpp src/frame_views.cpp src/ground_texture.cpp src/light_sets.cpp src/model_levels.cpp src/model_parts.cpp src/pass_jobs.cpp src/picture_fade.cpp src/scene_lights.cpp src/shadow_cascades.cpp src/tone_constants.cpp src/view_culling.cpp src/view_frustum.cpp src/view_setup.cpp src/view_volume.cpp PROPERTIES COMPILE_OPTIONS "-mavx;-mfma;-ffp-contract=off")

add_library(astrobot_pieces STATIC src/buffer_descriptor.cpp src/checkpoint_command.cpp src/checkpoint_note.cpp src/checkpoint_state.cpp src/coin_counter.cpp src/command_memory.cpp src/contact_shadows.cpp src/cube_views.cpp src/cull_views.cpp src/display_list_arrays.cpp src/display_list_build.cpp src/display_list_run.cpp src/display_list_walk.cpp src/draw_buckets.cpp src/draw_calls.cpp src/draw_packets.cpp src/draw_requests.cpp src/draw_thread.cpp src/draw_worker.cpp src/far_shadows.cpp src/frame_constants.cpp src/frame_timer.cpp src/frame_upscale.cpp src/frame_views.cpp src/ground_texture.cpp src/guest_code.cpp src/guest_entry.cpp src/guest_memory.cpp src/guest_property.cpp src/guest_string.cpp src/half_size_effects.cpp src/joined_pieces.cpp src/level_choice.cpp src/level_resume.cpp src/light_sets.cpp src/list_cuts.cpp src/list_recorder.cpp src/made_once.cpp src/model_file.cpp src/model_levels.cpp src/model_parts.cpp src/multisampling.cpp src/option_commands.cpp src/options_menu.cpp src/output_volumes.cpp src/pass_end.cpp src/pass_jobs.cpp src/picture_fade.cpp src/player_save.cpp src/port_cuts.cpp src/port_options.cpp src/recorded_choices.cpp src/register_writer.cpp src/render_graph.cpp src/render_levels.cpp src/render_targets.cpp src/renderer_depth.cpp src/renderer_frame.cpp src/renderer_options.cpp src/renderer_window.cpp src/respawn.cpp src/respawn_arrival.cpp src/running_level.cpp src/scene_copy.cpp src/scene_depth.cpp src/scene_lights.cpp src/scene_model_jobs.cpp src/scene_wait.cpp src/scenery.cpp src/sequence_globals.cpp src/shader_stages.cpp src/shadow_cascades.cpp src/shared_materials.cpp src/shared_poses.cpp src/shown_levels.cpp src/sound_categories.cpp src/stage_jobs.cpp src/state_flush.cpp src/sun_shadow_size.cpp src/texture_streamer.cpp src/tone_constants.cpp src/vertex_fetch.cpp src/view_culling.cpp src/view_frustum.cpp src/view_setup.cpp src/view_volume.cpp src/viewports.cpp src/writable_resources.cpp "${guest_symbols}")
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
add_executable(weigh_lists tools/list_weigher.cpp tools/recorded_lists.cpp tools/weigh_lists.cpp)
target_link_libraries(weigh_lists PRIVATE astrobot_pieces)

foreach(piece contact_shadows display_list_arrays display_list_build display_list_walk draw_layer draw_packets draw_requests draw_threads far_shadows half_size_effects joined_pieces level_choice level_resume list_choices menu_pages option_commands options_menu output_volumes pass_jobs port_cuts render_graph render_levels render_stages renderer_frame respawn respawn_arrival scene_depth scene_model_jobs shadow_cascades shared_materials shared_poses shown_levels sound_categories stage_jobs sun_shadow_size texture_streamer view_frustum view_setup)
  add_executable(${piece}_test tests/${piece}_test.cpp tests/original_code.cpp)
  target_link_libraries(${piece}_test PRIVATE astrobot_pieces)
  target_link_options(${piece}_test PRIVATE -pie) # the game's own addresses stay free
endforeach()
foreach(piece scene_model_jobs shadow_cascades view_frustum view_setup) # `--cost`
  target_sources(${piece}_test PRIVATE tests/cost.cpp)
endforeach()
target_link_libraries(output_volumes_test PRIVATE ${CMAKE_DL_LIBS})
# Run by tools/renderer_check.py with a built renderer preloaded.
add_executable(renderer_module_check EXCLUDE_FROM_ALL tests/renderer_module_check.cpp)
target_link_libraries(renderer_module_check PRIVATE astrobot_pieces)
# Ends a start of the game before its first instruction: `serve --check-start`.
add_library(start_stop MODULE tests/start_stop.cpp)
set_target_properties(start_stop PROPERTIES PREFIX "")
# In place of the renderer's functions.
target_link_options(port_cuts_test PRIVATE -Wl,--export-dynamic-symbol=KytyGpuSceneDepth)
target_link_options(render_stages_test PRIVATE -Wl,--export-dynamic-symbol=KytyGpuUpscaleFrom -Wl,--export-dynamic-symbol=KytyGpuWindowSize)
target_link_options(render_levels_test PRIVATE -Wl,--export-dynamic-symbol=KytyGpuWindowSize)
target_link_options(contact_shadows_test PRIVATE -Wl,--export-dynamic-symbol=KytyGpuSetOption)
target_link_options(options_menu_test PRIVATE -Wl,--export-dynamic-symbol=KytyGpuSetOption
                    -Wl,--export-dynamic-symbol=KytyGpuOptionAvailable
                    -Wl,--export-dynamic-symbol=KytyGpuListenOptions)
# In place of the pad library's function.
target_link_options(output_volumes_test PRIVATE -Wl,--export-dynamic-symbol=HtGQaPsMZ4o)
