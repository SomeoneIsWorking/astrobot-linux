#include "scene_lights.h"

#include "draw_buckets.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "range_task.h"
#include "renderer_settings.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

using guest::field;
namespace symbols = guest_symbols;

struct Renderer {
  static constexpr std::size_t lights = 0x1f680, made = 0x2de70, made_count = 0x2e278,
                               pass_lists = 0x33330;
};

struct LightList {
  std::uint32_t count;
  std::uint32_t capacity;
  void **lights;
};

struct LightWork {
  void *made;
  LightList *lights;
  void *scratch;
  void *allocator;
};
static_assert(sizeof(RangeTask<LightWork>) == 0x40);

} // namespace

void SceneLights::take(void *renderer) noexcept {
  auto &lights = field<LightList>(renderer, Renderer::lights);
  auto &found = *field<DrawListSet *>(renderer, Renderer::pass_lists);
  const auto made = std::atomic_ref(field<std::uint32_t>(renderer, Renderer::made_count));
  const LightWork work{.made = &field<std::byte>(renderer, Renderer::made),
                       .lights = &lights,
                       .scratch = RenderSettings::of<void *>(RenderSettings::scratch),
                       .allocator = FrameMemory::allocator()};
  lights.count = 0;
  if (found.deformer_memory == nullptr) {
    made.store(0);
    return;
  }
  found.restartDeformers();
  for (std::int32_t i = 0; i < std::atomic_ref(found.deformer_count).load(); ++i) {
    if (lights.count < lights.capacity) {
      lights.lights[lights.count++] = found.deformers[i];
    }
  }
  made.store(0);
  if (lights.count != 0) {
    RangeTask<LightWork>::run(symbols::vtable_light_job, 0, static_cast<std::int32_t>(lights.count),
                              1, work);
  }
  made.fetch_add(lights.count);
}

} // namespace astrobot
