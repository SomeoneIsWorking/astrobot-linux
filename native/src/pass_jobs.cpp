#include "pass_jobs.h"

#include "guest_math.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "list_cuts.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace astrobot {
namespace {

using guest::field;
using guest::pointer;

// What decides on the models of one list; the game's own classes, by their vtables.
struct RegionFilter {
  BuildFilter base;
  Bounds region;
  std::byte unknown_30[0x60]{};
  float planes[6][4]{}; // of the view
  std::uint32_t signs = 0;
};
static_assert(offsetof(RegionFilter, region) == 0x10 && offsetof(RegionFilter, planes) == 0x90 &&
              offsetof(RegionFilter, signs) == 0xf0);

struct HookFilter {
  BuildFilter base;
  GuestHook hooks[2]{};
};
static_assert(offsetof(HookFilter, hooks) == 0x10);

constexpr std::size_t kCopied = offsetof(PassJob, filters);

void copy(PassJob &target, const PassJob &source) noexcept {
  std::memcpy(static_cast<void *>(&target), &source, kCopied);
  target.filters[0].copy(source.filters[0]);
  target.filters[1].copy(source.filters[1]);
  target.culls = source.culls;
}

void destroyHooks(GuestHook (&hooks)[2]) noexcept {
  hooks[1].destroy();
  hooks[0].destroy();
}

void grow(PassJobList &jobs) noexcept {
  const auto count = static_cast<std::size_t>(jobs.last - jobs.first);
  const auto capacity = std::max(count + count / 2, count + 1);
  auto *const allocate = *pointer<void *(*)(std::size_t)>(guest_symbols::g_container_allocate);
  auto *const grown = static_cast<PassJob *>(allocate(capacity * sizeof(PassJob)));
  for (std::size_t i = 0; i < count; ++i) {
    copy(grown[i], jobs.first[i]);
  }
  if (jobs.first != nullptr) {
    for (std::size_t i = 0; i < count; ++i) {
      destroyHooks(jobs.first[i].filters);
    }
    (*pointer<void (*)(void *)>(guest_symbols::g_free))(jobs.first);
  }
  jobs.first = grown;
  jobs.last = grown + count;
  jobs.end = grown + capacity;
}

// 0 for no name.
std::uint32_t hashOf(const char *name) noexcept {
  return name != nullptr ? bucketHash(name) : 0;
}

BuildFilter filterOf(const PassJob &job, std::uint64_t vtable) noexcept {
  return {.vtable = pointer<void>(vtable),
          .smallest = job.smallest,
          .front_to_back = static_cast<std::uint8_t>(job.back_to_front == 0)};
}

RegionFilter regionFilter(const PassJob &job) noexcept {
  RegionFilter filter{.base = filterOf(job, guest_symbols::vtable_list_filter_region),
                      .region = job.region};
  const auto both = guest_math::multiply(job.view->view, job.view->projection);
  pointer<void(float (*)[4], const Matrix *)>(guest_symbols::frustum_planes_from_matrix)(
      filter.planes, &both);
  const auto &half_size = job.region.half_size;
  for (std::uint32_t i = 0; i < std::size(filter.planes); ++i) {
    const auto &plane = filter.planes[i];
    const float along = half_size[0] * plane[0] + half_size[1] * plane[1] + half_size[2] * plane[2];
    filter.signs |= std::uint32_t{along < 0.0F} << i;
  }
  return filter;
}

struct Settings {
  static constexpr std::size_t frame = 0x308a94, scratch = 0x322de8, frames = 0x322df0;
};
struct Renderer {
  static constexpr std::size_t culls_on_gpu = 0x1d474, unknown_1de0c = 0x1de0c, lists = 0x33368;
};

// This thread's number, in the program's thread-local storage; -1 before it has one.
std::int32_t threadNumber() noexcept {
  constexpr std::size_t kBelowThread = 0x64;
  auto &number =
      field<std::int32_t>(static_cast<std::byte *>(__builtin_thread_pointer()) - kBelowThread, 0);
  if (number == -1) {
    number = std::atomic_ref(*pointer<std::int32_t>(guest_symbols::g_thread_count)).fetch_add(1);
  }
  return number;
}

} // namespace

// NOLINTBEGIN(bugprone-easily-swappable-parameters): the game's signatures

void PassJobs::init(PassJob *job, DrawListSet *set, const char *stage, const char *bucket,
                    std::uint32_t index, const ViewRecord *view, float smallest,
                    std::uint32_t back_to_front, const float (*center)[4],
                    const float (*half_size)[4], const GuestHook *filter_0,
                    const GuestHook *filter_1, std::uint8_t culls) noexcept {
  job->set = set;
  job->stage = stage;
  job->bucket = bucket;
  job->index = index;
  job->view = view;
  job->smallest = smallest;
  job->back_to_front = back_to_front;
  std::memcpy(job->region.center, *center, sizeof(*center));
  std::memcpy(job->region.half_size, *half_size, sizeof(*half_size));
  job->filters[0].copy(*filter_0);
  job->filters[1].copy(*filter_1);
  job->culls = culls;

  constexpr std::uint32_t kNoBucket = 0xff;
  const auto place = BucketMap::index(hashOf(bucket));
  job->key = std::uint64_t{hashOf(stage)} << 32u |
             (place ? static_cast<std::uint32_t>(*place) : kNoBucket) << 24u |
             (index & 0xffu) << 16u;
  if (bucket != nullptr && set != nullptr) {
    if (auto *const target = DrawBuckets::find(*set, place); target != nullptr) {
      target->culls = culls;
    }
  }
}

void PassJobs::push(PassJobList *jobs, const PassJob *job) noexcept {
  const bool inside = job >= jobs->first && job < jobs->last;
  const auto place = inside ? job - jobs->first : 0;
  if (jobs->last == jobs->end) {
    grow(*jobs);
  }
  copy(*jobs->last, inside ? jobs->first[place] : *job);
  jobs->last++;
}

ListEntry PassJobs::build(BuildServices *services, const PassJob *job, std::int32_t thread,
                          std::uint8_t gpu_culled) noexcept {
  const auto *const view = job->view;
  if (view == nullptr) {
    return {};
  }
  constexpr std::uint32_t kAllArrays = 0xf;
  BuildJob build{};
  build.vtable = pointer<void>(guest_symbols::vtable_list_build_job);
  build.projection = view->projection;
  build.view = view->view;
  build.view_radius = view->view_radius;
  build.smallest_on_screen = view->smallest_on_screen;
  build.culls = job->culls;
  build.wants = kAllArrays;
  build.index = job->index;
  build.sorts_parts = 1;
  build.gpu_culled = gpu_culled;
  std::ranges::copy(view->camera, build.camera);
  const auto name = hashOf(job->bucket);
  const auto listOf = [&](BuildFilter &filter) {
    return DrawBuckets::build(job->set, &name, services, &build, thread, &filter);
  };

  DisplayList *list = nullptr;
  if (job->region.center[3] > 0.0F) {
    const DisplayListBuild::OfBucket scope(name);
    auto filter = regionFilter(*job);
    list = listOf(filter.base);
  } else if (job->filters[0].body == nullptr && job->filters[1].body == nullptr) {
    const DisplayListBuild::OfBucket scope(name);
    auto filter = filterOf(*job, guest_symbols::vtable_list_filter);
    list = listOf(filter);
  } else {
    // Without a scope: a list with rules of its own is no list the port's choices are for.
    HookFilter filter{.base = filterOf(*job, guest_symbols::vtable_list_filter_hooks)};
    filter.hooks[0].copy(job->filters[0]);
    filter.hooks[1].copy(job->filters[1]);
    list = listOf(filter.base);
    destroyHooks(filter.hooks);
  }
  return {.key = job->key, .list = list};
}

void PassJobs::prepare(void *renderer, const PassJob *job) noexcept {
  auto *const settings = *pointer<void *>(guest_symbols::g_gfx_settings);
  const auto frame = field<std::uint32_t>(settings, Settings::frame);
  BuildServices services{
      .scratch = field<void *>(settings, Settings::scratch),
      .frame = field<void *>(settings, Settings::frames + std::size_t{frame} * sizeof(void *)),
      .mesh_picker = nullptr,
      .thread = 0};
  const auto entry =
      build(&services, job, threadNumber(), field<std::uint8_t>(renderer, Renderer::culls_on_gpu));
  if (entry.list != nullptr) {
    entry.list->applies_stencil = false;
    entry.list->instance_flag =
        static_cast<std::uint8_t>(!(field<float>(renderer, Renderer::unknown_1de0c) > 0.0F));
  }
  auto *const lists = &field<std::byte>(renderer, Renderer::lists);
  *pointer<ListEntry *(void *, const ListEntry *)>(guest_symbols::list_registry_place)(
      lists, &entry) = entry;
}

// NOLINTEND(bugprone-easily-swappable-parameters)

} // namespace astrobot
