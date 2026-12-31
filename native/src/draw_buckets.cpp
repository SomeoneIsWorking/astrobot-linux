#include "draw_buckets.h"

#include "guest_map.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <atomic>

namespace astrobot {
namespace {

// Memory that is given out from its start again.
void restart(void *memory) noexcept {
  constexpr std::size_t kStart = 0x10;
  constexpr std::size_t kNext = 0x18;
  guest::field<void *>(memory, kNext) = guest::field<void *>(memory, kStart);
}

} // namespace

std::optional<std::int32_t> BucketMap::index(std::uint32_t name) noexcept {
  using Node = MapNode<std::uint32_t, std::int32_t>;
  constexpr std::size_t kMap = 0x10;
  auto *const buckets = *guest::pointer<void *>(guest_symbols::g_bucket_registry);
  const auto *const found = Node::find(guest::field<Node *>(buckets, kMap), name);
  return found != nullptr ? std::optional(*found) : std::nullopt;
}

void DrawListSet::restartDeformers() noexcept {
  restart(deformer_memory);
}

void DrawListSet::empty() noexcept {
  const auto clear = [](std::int32_t &count) {
    std::atomic_ref(count).store(0);
  };
  if (bucket_count == 0) {
    return;
  }
  for (std::int32_t i = 0; i < bucket_count; ++i) {
    clear(buckets[i].copy_count);
    clear(buckets[i].request_count);
    clear(buckets[i].listed_count);
    buckets[i].has_copy_flags = 0;
  }
  if (effect_memory != nullptr) {
    restart(effect_memory);
    clear(effect_parts);
    clear(effect_count);
  }
  restartDeformers();
  clear(deformer_count);
  clear(deformer_reserved);
  clear(submissions);
}

DrawBucket *DrawBuckets::find(DrawListSet &set, std::optional<std::int32_t> index) noexcept {
  const bool present = index && *index >= 0 &&
                       static_cast<std::size_t>(*index) < DrawListSet::kBuckets &&
                       *index < set.bucket_count;
  return present ? set.buckets + *index : nullptr;
}

DisplayList *DrawBuckets::build(DrawListSet *set, const std::uint32_t *name,
                                BuildServices *services, BuildJob *job, std::int32_t thread,
                                BuildFilter *filter) noexcept {
  auto *const bucket = find(*set, BucketMap::index(*name));
  if (bucket == nullptr) {
    return nullptr;
  }
  services->mesh_picker = set->listener;
  services->thread = thread;
  if (services->scratch == nullptr) {
    return nullptr;
  }
  job->culls = bucket->culls;
  job->wants = bucket->wants;
  const auto copies = std::atomic_ref(bucket->copy_count).load();
  const auto listed = std::atomic_ref(bucket->listed_count).load();
  const Hook sort_key(bucket->sort_key);
  return guest::pointer<decltype(DisplayListBuild::build)>(guest_symbols::display_list_build)(
      job, services, &bucket->listed, filter, copies, listed, &sort_key.get());
}

} // namespace astrobot
