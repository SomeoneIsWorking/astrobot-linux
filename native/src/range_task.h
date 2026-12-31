#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"

#include <cstddef>
#include <cstdint>

namespace astrobot {

// The game's parallel loops, tasks of the Threading Building Blocks: a task halves its range until
// it is no larger than the grain and hands the upper halves to other threads.
template <typename Work> struct RangeTask {
  void *vtable;
  std::int32_t end;
  std::int32_t begin;
  std::uint64_t grain;
  Work work;
  std::uint64_t unknown_end;

  // Runs the loop from `first` to `last` on the game's threads and waits for it.
  static void run(std::uint64_t vtable_address, std::int32_t first, std::int32_t last,
                  std::uint64_t grain, const Work &work) noexcept {
    Context context;
    void *proxy = &context;
    auto *const task = static_cast<RangeTask *>(guest::pointer<void *(void **, std::size_t)>(
        guest_symbols::tbb_allocate_root)(&proxy, sizeof(RangeTask)));
    auto &prefix = Prefix::of(task);
    prefix.state = Prefix::kAllocated;
    task->vtable = guest::pointer<void>(vtable_address);
    task->end = last;
    task->begin = first;
    task->grain = grain;
    task->work = work;
    constexpr std::size_t kSpawnAndWait = 0x10;
    guest::callSlot<kSpawnAndWait>(prefix.owner, static_cast<void *>(task),
                                   static_cast<void *>(&prefix.next));
    guest::pointer<void(Context *)>(guest_symbols::tbb_context_destroy)(&context);
  }

  // Leaves this task's own part in begin and end. `vtable_address`: the loop's.
  void split(std::uint64_t vtable_address) noexcept {
    using namespace guest_symbols; // NOLINT(google-build-using-namespace)
    using Allocate = void *(void *task, std::size_t size);
    while (grain < static_cast<std::uint64_t>(std::int64_t{end - begin})) {
      auto *const join = static_cast<Join *>(
          guest::pointer<Allocate>(tbb_allocate_continuation)(this, sizeof(Join)));
      Prefix::of(join).state = Prefix::kAllocated;
      join->vtable = guest::pointer<void>(vtable_loop_join);
      join->stolen = 0;
      Prefix::of(this).parent = join;
      Prefix::of(join).references = 2;

      auto *const other = static_cast<RangeTask *>(
          guest::pointer<Allocate>(tbb_allocate_child)(join, sizeof(RangeTask)));
      Prefix::of(other).state = Prefix::kAllocated;
      other->vtable = guest::pointer<void>(vtable_address);
      other->end = end;
      end = begin + static_cast<std::int32_t>(static_cast<std::uint32_t>(end - begin) / 2);
      other->begin = end;
      other->grain = grain;
      other->work = work;
      guest::callSlot<0>(Prefix::of(other).owner, static_cast<void *>(other),
                         static_cast<void *>(&Prefix::of(other).next));
    }
  }

private:
  // Of a loop nothing else waits for or cancels; its destructor is called for it.
  struct Context {
    std::uint32_t kind = 1;
    std::uint32_t unknown_04 = 0;
    std::uint64_t unknown_08[0xf]{};
    std::uint64_t version_and_traits = 1;
    std::uint64_t unknown_88[0x3]{};
    std::uint64_t unknown_a0 = 1;
    std::byte unknown_a8[0x58]{};
  };

  // In front of every task.
  struct Prefix {
    static constexpr std::uint8_t kAllocated = 1;

    void *origin;
    void *owner; // the scheduler that spawns it
    void *parent;
    std::uint64_t references;
    std::byte unknown_20[0x5];
    std::uint8_t state;
    std::byte unknown_26[0x2];
    void *next;

    static Prefix &of(void *task) noexcept {
      return static_cast<Prefix *>(task)[-1];
    }
  };
  static_assert(sizeof(Prefix) == 0x30);

  struct Join {
    void *vtable;
    std::uint8_t stolen;
    std::byte unknown_09[0x7];
  };
};

} // namespace astrobot
