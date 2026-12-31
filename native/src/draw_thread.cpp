#include "draw_thread.h"

#include "draw_worker.h"
#include "frame_timer.h"
#include "guest_lock.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "kick_gate.h"
#include "stage_jobs.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace astrobot {

struct App {
  // NOLINTNEXTLINE(performance-enum-size): a word of the game's
  enum class Frame : std::int32_t { Handed = 1, Drawn = 2 };
  struct Mode {
    static constexpr std::uint32_t picture = 0x2, headset = 0x4;
  };

  std::byte unknown_000[0x5c];
  std::int32_t user;
  std::byte unknown_060[0xc];
  std::uint8_t shows_overlay;
  std::byte unknown_06d[0x48];
  std::uint8_t draws;
  std::byte unknown_0b6[0x7a];
  std::byte mutex[0x28];
  std::byte condition[0x10];
  Frame frame;
  std::byte unknown_16c[0x4];
  DrawWorker *geometry;
  DrawWorker *extra_geometry;
  DrawWorker *shadow;
  DrawWorker *decal;
  DrawWorker *headset;
  std::byte unknown_198[0x10];
  std::uint32_t mode;
  std::int32_t first_frames; // that show nothing
  std::uint8_t shows_nothing;
  std::byte unknown_1b1[0xf7];
  FrameTimer drawing;
  std::byte unknown_2f8[0xf0];
  FrameTimer flip;
  FrameTimer whole;
  std::byte unknown_488[0xc8];
  std::byte thread_stamps[0x210];
  std::byte prepare_stamps[0x4c0];
  std::byte *labels[2]; // of this frame, for the stages before and after the G-buffer
};
static_assert(offsetof(App, draws) == 0xb5 && offsetof(App, mutex) == 0x130 &&
              offsetof(App, frame) == 0x168 && offsetof(App, mode) == 0x1a8 &&
              offsetof(App, drawing) == 0x2a8 && offsetof(App, flip) == 0x3e8 &&
              offsetof(App, whole) == 0x438 && offsetof(App, thread_stamps) == 0x550 &&
              offsetof(App, prepare_stamps) == 0x760 && offsetof(App, labels) == 0xc20);

namespace {

using guest::callSlot;
using guest::field;
using guest::pointer;
namespace symbols = guest_symbols;

constexpr std::int32_t kFrames = 3; // drawn at once, each with command buffers of its own
constexpr std::uint32_t kNoTarget = 0xffff;

struct Stage {
  static constexpr std::int32_t early = 0, field = 1, g_buffer = 2, picture = 6, extra_geometry = 9,
                                decal = 10;
};
struct CommandBuffer {
  static constexpr std::size_t begin = 0x10, end = 0x18, submit = 0x20;
};
struct Settings {
  static constexpr std::size_t contexts = 0x308a80, early_graph = 0x322e10, submits = 0x323d10,
                               textures = 0x323e70;
};

// What the grass's list reads (decomp docs/notes/foliage.md) is prepared on another thread.
struct FieldGates {
  KickGate g_buffer; // Draw Extra Geometry waits for the stage 2 prepare
  KickGate depth;    // Draw Geometry waits for Draw Shadow
};
constinit FieldGates s_field_gates;

void (*s_original_loop)() = nullptr;

void *settings() noexcept {
  return *pointer<void *>(symbols::g_gfx_settings);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): as the game's
void prepareStage(std::int32_t context, std::int32_t stage, const DrawWorker &counted,
                  std::uint32_t target, void *labels, std::uint8_t shows_nothing) noexcept {
  constexpr std::uint32_t kFirstError = 0x84000000;
  StageResult result{};
  pointer<StageResult *(StageResult *, void *, std::int32_t, std::uint32_t, std::int32_t,
                        std::uint32_t, std::uint64_t, void *, std::uint8_t)>(
      symbols::stage_prepare_job)(&result, settings(), context, 0, stage, counted.kicks(), target,
                                  labels, shows_nothing);
  if (result.code >= kFirstError) {
    pointer<void(StageResult *)>(symbols::sdk_error_report)(&result);
  }
}

struct StageLabels {
  std::byte *of[2];
};

void drawStage(std::int32_t stage, const DrawWorker &counted, const App &app,
               std::uint32_t unknown_11) noexcept {
  StageResult result{};
  pointer<StageResult *(StageResult *, std::int32_t, std::uint32_t, std::uint32_t, std::int32_t,
                        std::uint32_t, std::uint32_t, std::uint32_t, StageLabels, std::uint32_t,
                        std::uint32_t)>(symbols::stage_execute_job)(
      &result, 0, 0, 0, stage, counted.kicks(), kNoTarget, kNoTarget,
      {app.labels[0], app.labels[1]}, 0, unknown_11);
}

void takeTextures() noexcept {
  constexpr std::size_t kMutex = 0x68;
  auto *const textures = &field<std::byte>(settings(), Settings::textures);
  const GuestLock lock(textures + kMutex);
  pointer<void(void *)>(symbols::texture_requests_take)(textures);
}

void updateMaterialTextures() noexcept {
  constexpr std::size_t kCount = 0x2e278;
  constexpr std::size_t kModels = 0x2de70;
  auto *const context = field<void *>(settings(), Settings::contexts);
  if (context == nullptr) {
    return;
  }
  const std::atomic_ref count(field<std::int32_t>(context, kCount)); // the game takes models out
  for (std::int32_t i = 0; i < count.load(); ++i) {
    if (void *const model = (&field<void *>(context, kModels))[i]; model != nullptr) {
      pointer<void(void *)>(symbols::material_textures_update)(model);
    }
  }
}

// The draw threads' command buffers and labels, made with the first worker.
class FrameContext {
public:
  explicit FrameContext(std::int32_t number) noexcept
      : m_all(*pointer<std::byte *>(symbols::g_draw_contexts)), m_slot(number % kFrames) {
  }

  [[nodiscard]] void *commands() const noexcept {
    return m_all + 0x758 + m_slot * 0x80;
  }
  // The flip follows it.
  [[nodiscard]] void *last() const noexcept {
    return m_all + 0x38 + m_slot * 0x78;
  }
  [[nodiscard]] std::byte *labels(std::size_t set) const noexcept {
    constexpr std::size_t kSets[]{0xbd8, 0x1058};
    return m_all + kSets[set] + m_slot * 0x180;
  }
  static void clear(std::byte *labels) noexcept {
    constexpr std::size_t kLabels = 6;
    constexpr std::size_t kSize = 0x40;
    for (std::size_t i = 0; i < kLabels; ++i) {
      for (const std::size_t half : {0x30, 0x38}) {
        *field<std::uint64_t *>(labels, i * kSize + half) = 0;
      }
    }
  }

private:
  std::byte *m_all;
  std::ptrdiff_t m_slot;
};

// The one of the two pictures that is shown next.
std::uint16_t shownPicture() noexcept {
  auto *const contexts = *pointer<void *>(symbols::g_draw_contexts);
  const auto turn = field<std::uint32_t>(contexts, 0x1eb8) & 1u;
  return (&field<std::uint16_t>(contexts, 0x1ea0))[turn];
}

void drawOverlay(const App &app, std::uint32_t picture) noexcept {
  constexpr std::size_t kDraw = 0x1a0;
  constexpr std::uint32_t kMirror = 0x22;
  const std::uint32_t kind = app.mode != kMirror ? 2 : 0;
  for (const std::uint32_t which : {0u, 1u}) {
    auto *const overlay =
        pointer<void *(std::uint32_t, std::int32_t)>(symbols::overlay_context)(which, app.user);
    callSlot<kDraw>(overlay, 0u, kind, picture, kNoTarget, 0u);
  }
}

// Marks the end of the frame on the GPU, which tells when its resources are free.
class GpuFrames {
public:
  static void end() noexcept {
    auto *const pools = field<void *>(*pointer<void *>(symbols::gpu_resource_registry), 0x8);
    if (field<std::uint8_t>(pools, 0) == 0) {
      return;
    }
    pointer<void(void *)>(symbols::gpu_pools_frame_end)(&field<std::byte>(pools, 0x1f8));
    if (field<std::uint8_t>(pools, 0x116c) != 0) {
      next(pools);
    }
  }

private:
  struct Slot {
    void *unknown_00;
    void *label;
    std::uint64_t number;
  };

  static void next(void *pools) noexcept {
    constexpr std::size_t kSubmit = 0x68;
    constexpr std::size_t kSlots = 0x38;
    auto &slot = field<std::int32_t>(pools, 0x1190);
    auto &last_slot = field<std::int32_t>(pools, 0x1194);
    auto &number = field<std::uint32_t>(pools, 0x1198);

    auto &frame = field<Slot *>(pools, 0x1178)[slot];
    frame.number = number;
    pointer<void(void *, std::uint32_t, void *)>(symbols::gpu_fence_write)(
        &field<std::byte>(pools, 0x570), number, frame.label);
    auto *const queue = field<void *>(pools, 0x158);
    callSlot<kSubmit>(queue, &field<std::byte>(pools, 0xb10));
    ++number;
    const auto drawn = slot;
    last_slot = drawn;
    slot = static_cast<std::int32_t>(static_cast<std::uint32_t>(drawn + 1) %
                                     callSlot<kSlots, std::uint32_t>(queue));
  }
};

// One frame of the picture, for the thread that holds the app's mutex.
class PictureFrame {
public:
  explicit PictureFrame(App &app) noexcept
      : m_app(app), m_picture(shownPicture()),
        m_number(static_cast<std::int32_t>(app.headset->count())), m_context(m_number),
        // The GPU's work is submitted in this order.
        m_workers{app.geometry, app.extra_geometry, app.decal, app.shadow} {
  }

  void draw() noexcept {
    start();
    for (auto *const worker : m_workers) {
      worker->kick();
    }
    fill();
    for (auto *const worker : m_workers) {
      worker->await();
    }
    m_app.drawing.stop();
  }

  void submit() noexcept {
    callSlot<CommandBuffer::submit>(m_context.commands());
    for (auto *const worker : m_workers) {
      worker->submit();
    }
    pointer<void(void *, std::int32_t)>(symbols::frame_flip_submit)(m_context.last(), m_app.user);
  }

private:
  void start() noexcept {
    for (std::size_t set = 0; set < std::size(m_app.labels); ++set) {
      m_app.labels[set] = m_context.labels(set);
      FrameContext::clear(m_app.labels[set]);
    }
    *pointer<std::int32_t>(symbols::g_frame_number) = m_number;
    updateMaterialTextures();
  }

  // The thread's own command buffers.
  void fill() noexcept {
    callSlot<CommandBuffer::begin>(m_context.commands());
    callSlot<CommandBuffer::begin>(m_context.last());
    GpuStamps::begin(m_app.thread_stamps);
    GpuStamps::begin(m_app.prepare_stamps);
    if (m_app.draws != 0) {
      prepareStage(0, Stage::g_buffer, *m_app.headset, kNoTarget, m_app.labels[0],
                   m_app.shows_nothing);
    }
    s_field_gates.g_buffer.pass(m_app.extra_geometry->kicks());
    GpuStamps::end(m_app.prepare_stamps);
    if (m_app.draws != 0) {
      prepareStage(1, Stage::picture, *m_app.headset, m_picture, m_app.labels[1],
                   m_app.shows_nothing);
    } else {
      pointer<void(std::uint32_t)>(symbols::shown_picture_clear)(m_picture);
    }
    if (m_app.shows_overlay != 0) {
      drawOverlay(m_app, m_picture);
    }
    GpuStamps::end(m_app.thread_stamps);
    callSlot<CommandBuffer::end>(m_context.commands());
    callSlot<CommandBuffer::end>(m_context.last());
  }

  App &m_app;
  std::uint16_t m_picture;
  std::int32_t m_number;
  FrameContext m_context;
  std::array<DrawWorker *, 4> m_workers;
};

void beginFrame(App &app) noexcept {
  app.whole.start();
  if (app.draws != 0) {
    pointer<void(void *)>(symbols::frame_work_begin)(settings());
  }
  app.shows_nothing = app.draws == 0 ? 1 : 0;
  if (app.first_frames > 0) {
    --app.first_frames;
    app.shows_nothing = 1;
  }
}

// While no other thread submits.
PictureFrame drawFrame(App &app) noexcept {
  constexpr std::size_t kSubmitMutex = 0x100;
  const GuestLock lock(field<std::byte *>(settings(), Settings::submits) + kSubmitMutex);
  takeTextures();
  app.drawing.start();
  PictureFrame frame(app);
  frame.draw();
  return frame;
}

void drawPicture(App &app) noexcept {
  auto frame = drawFrame(app);
  app.flip.start();
  pointer<void(App *)>(symbols::frame_flip_wait)(&app);
  app.flip.stop();
  frame.submit();
  GpuFrames::end();
}

// The app that a job's function object holds.
App &appOf(void *job) noexcept {
  return *field<App *>(job, 0x8);
}

} // namespace

void DrawThread::loop(App *app) noexcept {
  while (true) {
    {
      const GuestLock lock(app->mutex);
      while (app->frame != App::Frame::Handed) {
        GuestLock::wait(app->condition);
      }
      if ((app->mode & App::Mode::headset) == 0) {
        beginFrame(*app);
        if ((app->mode & App::Mode::picture) != 0) {
          drawPicture(*app);
        }
        app->whole.stop();
        app->frame = App::Frame::Drawn;
        GuestLock::signal(app->condition);
        continue;
      }
    }
    // The game's own loop finds the frame still handed over, and goes on for good.
    s_field_gates.g_buffer.open();
    s_field_gates.depth.open();
    reinterpret_cast<void (*)(App *)>(s_original_loop)(app);
  }
}

void DrawThread::awaitFlip(App *app) noexcept {
  constexpr std::uint32_t kHeadsetOnly = 12;
  constexpr std::int32_t kMostPending = 2;
  constexpr std::uint32_t kMicroseconds = 100;
  if (app->mode != kHeadsetOnly) {
    while (pointer<std::int32_t(std::int32_t)>(symbols::import_flip_pending)(
               *pointer<std::int32_t>(symbols::g_video_out)) > kMostPending) {
      pointer<std::int32_t(std::uint32_t)>(symbols::import_usleep)(kMicroseconds);
    }
  }
  pointer<std::int32_t()>(symbols::import_suspend_point)();
}

void DrawThread::geometry(void *job) noexcept {
  const auto &app = appOf(job);
  if (app.draws == 0) {
    return;
  }
  pointer<void(void *, void *)>(symbols::early_graph_run)(
      &field<std::byte>(settings(), Settings::early_graph), settings());
  s_field_gates.depth.await(app.geometry->kicks());
  drawStage(Stage::early, *app.geometry, app, 0);
}

void DrawThread::extraGeometry(void *job) noexcept {
  const auto &app = appOf(job);
  if (app.draws == 0) {
    return;
  }
  s_field_gates.g_buffer.await(app.extra_geometry->kicks());
  drawStage(Stage::extra_geometry, *app.extra_geometry, app, 1);
}

void DrawThread::shadow(void *job) noexcept {
  const auto &app = appOf(job);
  if (app.draws != 0) {
    prepareStage(0, Stage::field, *app.shadow, kNoTarget, app.labels[0], 0);
  }
  s_field_gates.depth.pass(app.geometry->kicks());
}

void DrawThread::decal(void *job) noexcept {
  const auto &app = appOf(job);
  if (app.draws != 0) {
    prepareStage(0, Stage::decal, *app.decal, kNoTarget, app.labels[0], 0);
  }
}

// The fixes' jumps over the game's instructions.
constexpr PatchSite kLoopPatches[]{{.address = symbols::draw_thread_gbuffer_prepared, .size = 6}};
constexpr PatchSite kGeometryPatches[]{
    {.address = symbols::draw_geometry_job_kick_count, .size = 7}};
constexpr PatchSite kExtraGeometryPatches[]{
    {.address = symbols::draw_extra_geometry_job_kick_count, .size = 7}};
constexpr PatchSite kShadowPatches[]{{.address = symbols::draw_shadow_job_entry, .size = 11},
                                     {.address = symbols::draw_shadow_job_done, .size = 7}};

const Replacement DrawThread::s_replacements[]{
    {.name = "draw_thread_loop",
     .entry = symbols::draw_thread_loop,
     .size = 0x219f,
     .hash = 0xd88f63c9c9d3b920,
     .native = reinterpret_cast<void (*)()>(&DrawThread::loop),
     .original = &s_original_loop,
     .moved = 0x14,
     .patches = kLoopPatches},
    {.name = "draw_worker_loop",
     .entry = symbols::draw_worker_loop,
     .size = 0x5e6,
     .hash = 0xd14f52c8dbb90590,
     .native = reinterpret_cast<void (*)()>(&DrawWorker::loop)},
    {.name = "draw_geometry_job",
     .entry = symbols::draw_geometry_job,
     .size = 0xa1,
     .hash = 0x17480a89f06a6ded,
     .native = reinterpret_cast<void (*)()>(&DrawThread::geometry),
     .patches = kGeometryPatches},
    {.name = "draw_extra_geometry_job",
     .entry = symbols::draw_extra_geometry_job,
     .size = 0x8b,
     .hash = 0x9ba24034e23a7665,
     .native = reinterpret_cast<void (*)()>(&DrawThread::extraGeometry),
     .patches = kExtraGeometryPatches},
    {.name = "draw_shadow_job",
     .entry = symbols::draw_shadow_job,
     .size = 0x99,
     .hash = 0xc07952f71b0e9913,
     .native = reinterpret_cast<void (*)()>(&DrawThread::shadow),
     .patches = kShadowPatches},
    {.name = "draw_decal_job",
     .entry = symbols::draw_decal_job,
     .size = 0x99,
     .hash = 0x1e306909c608bb8f,
     .native = reinterpret_cast<void (*)()>(&DrawThread::decal)},
    {.name = "frame_flip_wait",
     .entry = symbols::frame_flip_wait,
     .size = 0xb2,
     .hash = 0xff07bafc1a30b04,
     .native = reinterpret_cast<void (*)()>(&DrawThread::awaitFlip)},
};

std::span<const Replacement> DrawThread::replacements() noexcept {
  return s_replacements;
}

} // namespace astrobot
