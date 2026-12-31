#include "checkpoint_command.h"
#include "checkpoint_state.h"
#include "coin_counter.h"
#include "contact_shadows.h"
#include "display_list_arrays.h"
#include "display_list_build.h"
#include "display_list_run.h"
#include "display_list_walk.h"
#include "draw_buckets.h"
#include "draw_calls.h"
#include "draw_requests.h"
#include "draw_thread.h"
#include "far_shadows.h"
#include "frame_timer.h"
#include "frame_upscale.h"
#include "guest_entry.h"
#include "guest_symbols.h"
#include "half_size_effects.h"
#include "level_choice.h"
#include "level_resume.h"
#include "list_recorder.h"
#include "model_levels.h"
#include "model_parts.h"
#include "scene_model_jobs.h"
#include "shadow_cascades.h"
#include "view_frustum.h"
#include "view_setup.h"
#include "view_volume.h"
#include "lucent/log.h"
#include "option_commands.h"
#include "options_menu.h"
#include "output_volumes.h"
#include "pass_end.h"
#include "pass_jobs.h"
#include "recorded_choices.h"
#include "register_writer.h"
#include "render_graph.h"
#include "render_levels.h"
#include "renderer_frame.h"
#include "respawn.h"
#include "respawn_arrival.h"
#include "sound_categories.h"
#include "stage_jobs.h"
#include "state_flush.h"
#include "texture_streamer.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

// The library the port preloads into the game: puts each native piece in place of the game's
// function before the game's first instruction runs.
namespace astrobot {
namespace {

const Replacement kPieces[]{
    {.name = "display_list_draw_items",
     .entry = guest_symbols::display_list_draw_items,
     .size = 0xef0,
     .hash = 0xce5299d564e8719d,
     .native = reinterpret_cast<void (*)()>(&DisplayListWalk::draw)},
    {.name = "display_list_draw_items_culled",
     .entry = guest_symbols::display_list_draw_items_culled,
     .size = 0x1029,
     .hash = 0xf77aa0ba0c7c5e14,
     .native = reinterpret_cast<void (*)()>(&DisplayListWalk::drawCulled)},
    {.name = "display_list_fill_arrays",
     .entry = guest_symbols::display_list_fill_arrays,
     .size = 0xfb6,
     .hash = 0xf6ca0ca39eb10a60,
     .native = reinterpret_cast<void (*)()>(&DisplayListArrays::fill)},
    {.name = "display_list_build",
     .entry = guest_symbols::display_list_build,
     .size = 0x257e,
     .hash = 0xef980d606ece901f,
     .native = reinterpret_cast<void (*)()>(&DisplayListBuild::build)},
    {.name = "frustum_planes_from_matrix",
     .entry = guest_symbols::frustum_planes_from_matrix,
     .size = 0x493,
     .hash = 0x2e023622ebd559d5,
     .native = reinterpret_cast<void (*)()>(&ViewFrustum::makePlanes)},
    {.name = "view_frustum_from_matrix",
     .entry = guest_symbols::view_frustum_from_matrix,
     .size = 0x604,
     .hash = 0x4c423a65af92dda3,
     .native = reinterpret_cast<void (*)()>(&ViewFrustum::make)},
    {.name = "view_frustum_test",
     .entry = guest_symbols::view_frustum_test,
     .size = 0x2cc,
     .hash = 0xb38dfcee2565a356,
     .native = reinterpret_cast<void (*)()>(&ViewFrustum::testBox)},
    {.name = "view_frustum_test_turned",
     .entry = guest_symbols::view_frustum_test_turned,
     .size = 0x3ce,
     .hash = 0xffd48a1ddee2ea43,
     .native = reinterpret_cast<void (*)()>(&ViewFrustum::testTurnedBox)},
    {.name = "model_part_group_test",
     .entry = guest_symbols::model_part_group_test,
     .size = 0x4f3,
     .hash = 0xcdded9d1081ccc43,
     .native = reinterpret_cast<void (*)()>(&ModelPartGroup::test)},
    {.name = "model_parts_select",
     .entry = guest_symbols::model_parts_select,
     .size = 0x82e,
     .hash = 0xf602f380d8afbe62,
     .native = reinterpret_cast<void (*)()>(&PartSelection::run)},
    {.name = "view_volume_outside_test",
     .entry = guest_symbols::view_volume_outside_test,
     .size = 0x132,
     .hash = 0x611b980dd0254deb,
     .native = reinterpret_cast<void (*)()>(&ViewVolume::isOutside)},
    {.name = "view_volume_inside_test",
     .entry = guest_symbols::view_volume_inside_test,
     .size = 0x1e8,
     .hash = 0x41ac193d44908319,
     .native = reinterpret_cast<void (*)()>(&ViewVolume::isInside)},
    {.name = "lod_select",
     .entry = guest_symbols::lod_select,
     .size = 0x4e7,
     .hash = 0x5e5f4bd6691b5841,
     .native = reinterpret_cast<void (*)()>(&ModelLevels::select)},
    {.name = "model_instance_level_show",
     .entry = guest_symbols::model_instance_level_show,
     .size = 0xd9,
     .hash = 0x6eb85b1fae770ba8,
     .native = reinterpret_cast<void (*)()>(&ModelLevels::show)},
    {.name = "model_lod_job_a",
     .entry = guest_symbols::model_lod_job_a,
     .size = 0x33f,
     .hash = 0x40306a8bc88772db,
     .native = reinterpret_cast<void (*)()>(&SceneModelJobs::fileThirdSet)},
    {.name = "model_lod_job_b",
     .entry = guest_symbols::model_lod_job_b,
     .size = 0xcab,
     .hash = 0xf6a03154a958b49c,
     .native = reinterpret_cast<void (*)()>(&SceneModelJobs::fileViews)},
    {.name = "gfx_state_flush",
     .entry = guest_symbols::gfx_state_flush,
     .size = 0xe0e,
     .hash = 0x4c4a2002d7c635b4,
     .native = reinterpret_cast<void (*)()>(&StateFlush::flush)},
    {.name = "gfx_draw_indexed_instanced",
     .entry = guest_symbols::gfx_draw_indexed_instanced,
     .size = 0x1cf,
     .hash = 0x75ba4e55482e2a18,
     .native = reinterpret_cast<void (*)()>(&DrawCalls::indexed)},
    {.name = "gfx_draw_indexed_indirect",
     .entry = guest_symbols::gfx_draw_indexed_indirect,
     .size = 0x1f0,
     .hash = 0x8ff7002fbaaaefe7,
     .native = reinterpret_cast<void (*)()>(&DrawCalls::indexedIndirect)},
    {.name = "mesh_draw_indexed",
     .entry = guest_symbols::mesh_draw_indexed,
     .size = 0x2f,
     .hash = 0x16ef3038552fa7d8,
     .native = reinterpret_cast<void (*)()>(&DrawCalls::mesh)},
    {.name = "mesh_draw_indexed_indirect",
     .entry = guest_symbols::mesh_draw_indexed_indirect,
     .size = 0x26,
     .hash = 0xe51e355ba752b5fc,
     .native = reinterpret_cast<void (*)()>(&DrawCalls::meshIndirect)},
    {.name = "mesh_bones_bind",
     .entry = guest_symbols::mesh_bones_bind,
     .size = 0x14b,
     .hash = 0xe2d720eaabaaab43,
     .native = reinterpret_cast<void (*)()>(&DrawBindings::bones)},
    {.name = "instance_arrays_bind",
     .entry = guest_symbols::instance_arrays_bind,
     .size = 0x285,
     .hash = 0x51f409e947ba431f,
     .native = reinterpret_cast<void (*)()>(&DrawBindings::instances)},
    {.name = "material_state_apply",
     .entry = guest_symbols::material_state_apply,
     .size = 0x223,
     .hash = 0x88d3551b267a56c8,
     .native = reinterpret_cast<void (*)()>(&DrawBindings::materialState)},
    {.name = "register_writer_put",
     .entry = guest_symbols::register_writer_put,
     .size = 0x143,
     .hash = 0x7583fa763ad61862,
     .native = reinterpret_cast<void (*)()>(&RegisterWriter::putShader)},
    {.name = "register_writer_put_context",
     .entry = guest_symbols::register_writer_put_context,
     .size = 0x143,
     .hash = 0x9551bff5289631b9,
     .native = reinterpret_cast<void (*)()>(&RegisterWriter::putContext)},
    {.name = "register_writer_put_user_config",
     .entry = guest_symbols::register_writer_put_user_config,
     .size = 0x143,
     .hash = 0x6196fd5f9cf69653,
     .native = reinterpret_cast<void (*)()>(&RegisterWriter::putUserConfig)},
    {.name = "view_setup",
     .entry = guest_symbols::view_setup,
     .size = 0x1af7,
     .hash = 0xfae71701b24cc450,
     .native = reinterpret_cast<void (*)()>(&ViewSetup::set)},
    {.name = "dir_shadow_cascades_fit",
     .entry = guest_symbols::dir_shadow_cascades_fit,
     .size = 0x2a43,
     .hash = 0xc3bdcf6b0b68f7f7,
     .native = reinterpret_cast<void (*)()>(&ShadowCascades::fit)},
    {.name = "draw_request_submit",
     .entry = guest_symbols::draw_request_submit,
     .size = 0x11a6,
     .hash = 0x1ee783d911bf9892,
     .native = reinterpret_cast<void (*)()>(&DrawRequests::submit)},
    {.name = "pass_job_init",
     .entry = guest_symbols::pass_job_init,
     .size = 0x2bf,
     .hash = 0x36328941f5a2f711,
     .native = reinterpret_cast<void (*)()>(&PassJobs::init)},
    {.name = "pass_job_list_push",
     .entry = guest_symbols::pass_job_list_push,
     .size = 0x28e,
     .hash = 0xdc53a49ae7baae4e,
     .native = reinterpret_cast<void (*)()>(&PassJobs::push)},
    {.name = "pass_job_list_build",
     .entry = guest_symbols::pass_job_list_build,
     .size = 0x931,
     .hash = 0x69c975e7ae665bc8,
     .native = reinterpret_cast<void (*)()>(&PassJobs::build)},
    {.name = "display_list_build_named",
     .entry = guest_symbols::display_list_build_named,
     .size = 0x19d,
     .hash = 0xa0793a629efe0fa0,
     .native = reinterpret_cast<void (*)()>(&DrawBuckets::build)},
    {.name = "pass_job_list_prepare",
     .entry = guest_symbols::pass_job_list_prepare,
     .size = 0x14c,
     .hash = 0x27993e4efdd56c2c,
     .native = reinterpret_cast<void (*)()>(&PassJobs::prepare)},
    {.name = "display_list_run",
     .entry = guest_symbols::display_list_run,
     .size = 0x202,
     .hash = 0x9ea007b00d45ebc0,
     .native = reinterpret_cast<void (*)()>(&DisplayListRun::run)},
    {.name = "display_list_execute",
     .entry = guest_symbols::display_list_execute,
     .size = 0x192,
     .hash = 0x49045227b84180ef,
     .native = reinterpret_cast<void (*)()>(&DisplayListRun::execute)},
    {.name = "display_list_instances",
     .entry = guest_symbols::display_list_instances,
     .size = 0x1c4,
     .hash = 0x519d0e347397a8ac,
     .native = reinterpret_cast<void (*)()>(&DisplayListWalk::drawOwn)},
    {.name = "stage_prepare_job",
     .entry = guest_symbols::stage_prepare_job,
     .size = 0x142,
     .hash = 0xdfee9484a039cc1e,
     .native = reinterpret_cast<void (*)()>(&StageJobs::prepareJob)},
    {.name = "stage_prepare_run",
     .entry = guest_symbols::stage_prepare_run,
     .size = 0x150,
     .hash = 0x7d005a11b8b8db4e,
     .native = reinterpret_cast<void (*)()>(&StageJobs::prepare)},
    {.name = "render_stage_run",
     .entry = guest_symbols::render_stage_run,
     .size = 0x1d,
     .hash = 0xee8b8efea764fad0,
     .native = reinterpret_cast<void (*)()>(&StageJobs::draw)},
    {.name = "gfx_pass_end",
     .entry = guest_symbols::gfx_pass_end,
     .size = 0x20c,
     .hash = 0xf70cfc1a26a37db8,
     .native = reinterpret_cast<void (*)()>(&PassEnd::end)},
    {.name = "gfx_depth_write_mask_set",
     .entry = guest_symbols::gfx_depth_write_mask_set,
     .size = 0x78,
     .hash = 0x384a06d27f797a83,
     .native = reinterpret_cast<void (*)()>(&PassEnd::writeDepth)},
    {.name = "render_graph_execute",
     .entry = guest_symbols::render_graph_execute,
     .size = 0xf2,
     .hash = 0x3bca8c552483a85b,
     .native = reinterpret_cast<void (*)()>(&RenderGraph::execute)},
    {.name = "render_graph_node_execute",
     .entry = guest_symbols::render_graph_node_execute,
     .size = 0x12c,
     .hash = 0x962092d6214cd92e,
     .native = reinterpret_cast<void (*)()>(&RenderGraph::executeNode)},
    {.name = "render_graph_times_read",
     .entry = guest_symbols::render_graph_times_read,
     .size = 0x164,
     .hash = 0x6e0649cec761937f,
     .native = reinterpret_cast<void (*)()>(&RenderGraph::readTimes)},
    {.name = "frame_timer_lap",
     .entry = guest_symbols::frame_timer_lap,
     .size = 0xc2,
     .hash = 0xccd6d6e05e5c75e2,
     .native = reinterpret_cast<void (*)()>(&FrameTimer::lapOf)},
};

void put(const Replacement &piece) {
  const GuestEntry entry(piece);
  switch (entry.state()) {
  case GuestEntry::State::Absent:
    break;
  case GuestEntry::State::Changed:
    lucent::warn("native", "{} is not the code it was written for; the game's own runs",
                 piece.name);
    break;
  case GuestEntry::State::Original:
    entry.replace();
    lucent::info("native", "{} runs natively", piece.name);
    break;
  }
}

bool original(const Replacement &piece) {
  return GuestEntry(piece).state() == GuestEntry::State::Original;
}

// The draw threads wait for each other, in the native functions or in the game's.
void putDrawThreads() {
  const auto pieces = DrawThread::replacements();
  if (std::ranges::all_of(pieces, original)) {
    std::ranges::for_each(pieces, put);
  } else if (GuestEntry(pieces.front()).state() != GuestEntry::State::Absent) {
    lucent::warn("native", "the draw threads are not the code they were written for; the game's "
                           "own run");
  }
}

// The effects are told apart only with all their functions.
void putHalfSizeEffects() {
  const auto pieces = HalfSizeEffects::replacements();
  if (std::ranges::all_of(pieces, original)) {
    std::ranges::for_each(pieces, put);
  } else if (GuestEntry(pieces.front()).state() != GuestEntry::State::Absent) {
    lucent::warn("native", "no-half-size-effects does nothing: the game's code is not the one it "
                           "was written for");
  }
}

// The render sizes and the upscaling come with all their functions or not at all.
void putRenderLevels() {
  const auto pieces = RenderLevels::replacements();
  if (std::ranges::any_of(pieces, [](const Replacement &piece) {
        return GuestEntry(piece).state() == GuestEntry::State::Absent;
      })) {
    return;
  }
  if (!std::ranges::all_of(pieces, original) || !original(RendererFrame::replacements().front()) ||
      !RenderLevels::known() || !FrameUpscale::known()) {
    lucent::warn("native",
                 "the render resolution and the upscaling stay as they started: the game's "
                 "code is not the one this was written for");
    return;
  }
  for (const auto &piece : pieces) {
    put(piece);
  }
  RenderLevels::extend();
  FrameUpscale::extend();
}

[[gnu::constructor]] void install() {
  // ASTROBOT_NATIVE=0 leaves the game's own functions in place.
  if (const auto *value = std::getenv("ASTROBOT_NATIVE");
      value != nullptr && std::string_view(value) == "0") {
    return;
  }
  // ASTROBOT_NATIVE_CONTROL=<folder>: `ctl record_lists`, `lighter`, `option` and `checkpoint` work
  // through it.
  const auto *const folder = std::getenv("ASTROBOT_NATIVE_CONTROL");
  if (folder != nullptr) {
    ListRecorder::arm(folder);
    DisplayListBuild::controlledBy(folder);
    CheckpointCommand::controlledBy(folder);
  }
  // As the renderer reads it: the folder of a command-processor capture.
  if (const auto *const capture = std::getenv("KYTY_CP_CAPTURE");
      capture != nullptr && *capture != '\0') {
    RecordedChoices::arm(capture);
  }
  try {
    for (const auto &piece : kPieces) {
      put(piece);
    }
    putDrawThreads();
    if (GuestEntry(kPieces[0]).state() != GuestEntry::State::Absent) {
      ContactShadows::start();
    }
    for (const auto &piece : FarShadowEntries::replacements()) {
      put(piece);
    }
    // ASTROBOT_RESUME=<file>: the last checkpoint is kept there, and the next start goes back to
    // it.
    if (const auto *const file = std::getenv("ASTROBOT_RESUME"); file != nullptr) {
      LevelResume::start(file, "_sd_mem"); // where libSceSaveData keeps it, in the run folder
    }
    for (const auto pieces : {LevelChoice::replacements(), Respawn::replacements(),
                              RespawnArrival::replacements(), TextureRequests::replacements(),
                              CheckpointState::replacements(), CoinCounter::replacements()}) {
      for (const auto &piece : pieces) {
        put(piece);
      }
    }
    if (folder != nullptr) { // only `ctl lighter` asks for it
      putHalfSizeEffects();
    }
    // ASTROBOT_OPTIONS=<file>: the port's option values; the level's options menu has their rows.
    if (const auto *const file = std::getenv("ASTROBOT_OPTIONS"); file != nullptr) {
      auto &options = *std::make_unique<PortOptions>(file).release(); // the game's to its end
      options.start();
      if (folder != nullptr) {
        OptionCommands::listen(options, folder);
      }
      OptionsMenu::show(options);
      // As the renderer reads it.
      const auto *const upscale = std::getenv("ASTROHYBRID_FSR");
      FrameUpscale::start(upscale != nullptr && std::string_view(upscale) == "1");
      putRenderLevels();
      for (const auto pieces : {OptionsMenu::replacements(), OutputVolumes::replacements(),
                                SoundCategories::replacements()}) {
        for (const auto &piece : pieces) {
          put(piece);
        }
      }
    }
    put(RendererFrame::replacements()
            .front()); // after the choice of a render level, which looks for the game's
  } catch (const std::exception &error) {
    lucent::error("native", "{}", error.what());
    std::abort();
  }
}

} // namespace
} // namespace astrobot
