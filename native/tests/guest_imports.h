#pragma once

#include "guest_memory.h"
#include "guest_string.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <link.h>
#include <map>
#include <new>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// What the game's functions import, for calling them in a test: memory, strings, and the runtime's
// part in the objects that their first user makes. Their calls are noted.
namespace astrobot::test {

using guest::field;
using guest::pointer;

class Imports {
public:
  // Kinds of events, beside a test's own.
  // NOLINTNEXTLINE(performance-enum-size): recorded as a word
  enum Kind : std::uint64_t { Acquire = 1000, Release, AtExit, New, Construct };

  // Strings of the game that are kept, for a check that none is lost.
  static inline long s_allocated = 0;

  static void put(void *object, std::size_t offset, std::string_view text) {
    auto &string = *new (&field<std::byte>(object, offset)) GuestString;
    string.size = text.size();
    if (text.size() < GuestString::kInline) {
      std::ranges::copy(text, string.characters);
      return;
    }
    auto *const characters = static_cast<char *>(allocate(text.size() + 1));
    std::ranges::copy(text, characters);
    characters[text.size()] = '\0';
    string.pointer = characters;
    string.capacity = text.size();
  }
  static void drop(void *object, std::size_t offset) {
    auto &string = field<GuestString>(object, offset);
    if (string.capacity >= GuestString::kInline) {
      release(const_cast<char *>(string.pointer));
    }
    new (&string) GuestString;
  }

  [[nodiscard]] static std::uint64_t hashed(std::string_view text) {
    return std::hash<std::string_view>{}(text);
  }
  [[nodiscard]] static std::string written(const char *format, std::va_list arguments) {
    char text[0x200];
    std::vsnprintf(text, sizeof(text), format, arguments);
    return text;
  }

  // An object that its first user makes, in this memory. Each run decides whether it is made
  // already.
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  static void madeOnce(std::uint64_t object, std::uint64_t guard, std::size_t size,
                       std::uint64_t construct, void *memory) {
    s_objects[value(pointer<void>(guard))] = object;
    s_memory[size] = memory;
    OriginalCode::redirect(construct, code(constructed));
    s_made.push_back({object, guard, memory});
  }
  // The same for a part's log flags.
  static void logFlags(std::uint64_t flags) {
    s_flags.push_back(flags);
  }
  static void fill() {
    for (const auto &[object, guard, memory] : s_made) {
      *pointer<void *>(object) = memory;
      *pointer<std::uint8_t>(guard) = static_cast<std::uint8_t>(Recorder::below(2));
    }
    for (const auto address : s_flags) {
      auto *const flags = pointer<std::uint32_t>(address);
      *flags = static_cast<std::uint32_t>(Recorder::below(0x100));
      *pointer<std::uint8_t>(address + 0x8) = static_cast<std::uint8_t>(Recorder::below(2));
      *pointer<void *>(address + 0x10) = Recorder::chance(2) != 0 ? nullptr : flags;
    }
  }
  // Adds the globals about them to a run's memory.
  static void take(std::vector<std::byte> &bytes) {
    const auto add = [&bytes](std::uint64_t first, std::size_t size) {
      bytes.insert(bytes.end(), pointer<std::byte>(first), pointer<std::byte>(first + size));
    };
    for (const auto &made : s_made) {
      add(made.object, 0x10);
      add(made.guard, 0x1);
    }
    for (const auto flags : s_flags) {
      add(flags, 0x18);
    }
  }

  // How many kinds of calls no run has made, of a test's own first `own` and these; names them.
  [[nodiscard]] static int missing(const std::set<std::uint64_t> &kinds, std::uint64_t own) {
    int count = 0;
    const auto check = [&](std::uint64_t kind) {
      if (!kinds.contains(kind)) {
        std::printf("no run made a call of kind %lu\n", kind);
        ++count;
      }
    };
    for (std::uint64_t kind = 0; kind < own; ++kind) {
      check(kind);
    }
    for (const auto kind : {Acquire, Release, AtExit, New, Construct}) {
      check(kind);
    }
    return count;
  }

  static void redirect() {
    constexpr std::uint64_t kStackGuard = 0x8e51418;
    constexpr std::uint64_t kAllocate = 0x8ff0028;
    *pointer<std::uint64_t *>(kStackGuard) = &s_guard;
    *pointer<void *(*)(std::size_t)>(kAllocate) = &allocate;
    *pointer<void (*)(void *)>(guest_symbols::g_free) = &release;
    OriginalCode::redirect(guest_symbols::import_cxa_guard_acquire, code(acquire));
    OriginalCode::redirect(guest_symbols::import_cxa_guard_release, code(guardReleased));
    OriginalCode::redirect(guest_symbols::import_cxa_atexit, code(atExit));
    OriginalCode::redirect(guest_symbols::import_operator_new, code(make));
    OriginalCode::redirect(0x74bbf10, code(subtract));
    OriginalCode::redirect(0x74b6e00, code(std::memcmp));
    OriginalCode::redirect(0x74b6df0, code(std::strncmp));
    OriginalCode::redirect(0x74bbd60, code(std::strcmp));
    OriginalCode::redirect(0x74b6c30, code(std::strlen));
    OriginalCode::redirect(0x74bc230, code(std::memcpy));
    OriginalCode::redirect(0x74bc240, code(std::memmove));
  }

private:
  struct Made {
    std::uint64_t object;
    std::uint64_t guard;
    void *memory;
  };
  static inline std::vector<Made> s_made;
  static inline std::vector<std::uint64_t> s_flags;
  static inline std::map<std::uint64_t, std::uint64_t> s_objects; // by the address of the guard
  static inline std::map<std::size_t, void *> s_memory;           // by its size
  static inline std::uint64_t s_guard = 0x1234;

  static void *allocate(std::size_t size) {
    ++s_allocated;
    return std::malloc(size);
  }
  static void release(void *memory) {
    --s_allocated;
    std::free(memory);
  }
  static std::uint32_t subtract(std::uint32_t *number, std::uint32_t amount, int) {
    const auto before = *number;
    *number -= amount;
    return before;
  }
  static int acquire(void *guard) {
    Recorder::note({Acquire, value(guard)});
    if (Recorder::chance(4) != 0) {
      return 0; // made by another thread meanwhile
    }
    if (const auto object = s_objects.find(value(guard)); object != s_objects.end()) {
      *pointer<void *>(object->second) = nullptr;
    }
    return 1;
  }
  static void guardReleased(void *guard) {
    const auto object = s_objects.find(value(guard));
    Recorder::note({Release, value(guard),
                    object == s_objects.end() ? 0 : value(*pointer<void *>(object->second))});
    field<std::uint8_t>(guard, 0) = 1;
  }
  static int atExit(void *destroy, void *handle, void *program) {
    Recorder::note({AtExit, value(destroy), value(handle), value(program)});
    return 0;
  }
  static void *make(std::size_t size) {
    Recorder::note({New, size});
    return s_memory.at(size);
  }
  static void constructed(void *object) {
    // The byte after each object's place: whether it is noted as being made.
    std::uint64_t making = 0;
    for (const auto &made : s_made) {
      making = making * 2 + *pointer<std::uint8_t>(made.object + 0x8);
    }
    Recorder::note({Construct, value(object), making});
  }
};

// Whether the thread's own root object of the game, just below the thread pointer, is clear of the
// test's own thread-local objects. An object aligned to 64 bytes among them leaves the room.
[[nodiscard]] inline bool ownRootIsFree() {
  bool free = true;
  dl_iterate_phdr(
      [](dl_phdr_info *program, std::size_t, void *result) {
        for (std::size_t i = 0; i < program->dlpi_phnum; ++i) {
          if (const auto &part = program->dlpi_phdr[i]; part.p_type == PT_TLS) {
            const auto end = static_cast<std::byte *>(program->dlpi_tls_data) + part.p_memsz;
            *static_cast<bool *>(result) =
                end <= static_cast<std::byte *>(__builtin_thread_pointer()) - 0x10;
          }
        }
        return 1; // the program itself comes first
      },
      &free);
  return free;
}

// A yes or no of the settings, and the group that may hold another.
struct Property {
  std::byte own[0x30];
  std::byte owner[0x30];
  std::byte group[0x40];
  std::byte others[3][0x30];

  // `vtable` for one whose value may be changed.
  void fill(const void *vtable = nullptr) {
    const auto one = [](std::byte *property) {
      constexpr std::uint8_t kYesOrNo = 4;
      field<std::uint32_t>(property, 0x18) = static_cast<std::uint32_t>(Recorder::below(3));
      field<std::uint8_t>(property, 0x22) = kYesOrNo;
      field<std::uint8_t>(property, 0x26) = static_cast<std::uint8_t>(Recorder::below(2));
    };
    one(own);
    field<const void *>(own, 0) = vtable;
    field<void *>(own, 0x8) = Recorder::chance(4) != 0 ? nullptr : owner;
    field<std::uint8_t>(own, 0x25) = static_cast<std::uint8_t>(Recorder::chance(4) | 2U);
    field<std::uint8_t>(owner, 0x22) = static_cast<std::uint8_t>(Recorder::chance(4) != 0 ? 0 : 1);
    field<void *>(owner, 0x28) = Recorder::chance(4) != 0 ? nullptr : group;
    const auto count = Recorder::below(4);
    field<void *>(group, 0x30) = count == 0 ? nullptr : others[0];
    for (std::size_t i = 0; i < count; ++i) {
      one(others[i]);
      field<void *>(others[i], 0x10) = i + 1 < count ? others[i + 1] : nullptr;
    }
  }
};

// What one run left behind.
struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> bytes;
  std::vector<std::string> strings;
  long allocated = 0;

  // Whether a second run left the same; says what differs.
  [[nodiscard]] bool same(const Outcome &native, std::uint64_t seed) const {
    if (!sameCalls(events, native.events, seed)) {
      return false;
    }
    if (strings != native.strings) {
      std::printf("seed %lu: a string differs\n", seed);
      return false;
    }
    const auto first = std::ranges::mismatch(bytes, native.bytes).in1;
    if (first != bytes.end()) {
      std::printf("seed %lu: byte 0x%tx of the game differs\n", seed, first - bytes.begin());
      return false;
    }
    if (allocated != native.allocated) {
      std::printf("seed %lu: %ld strings kept, native %ld\n", seed, allocated, native.allocated);
      return false;
    }
    return true;
  }
};

} // namespace astrobot::test
