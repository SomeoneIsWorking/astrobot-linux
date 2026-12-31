// The render stages of all seven sizes, built by the game's own loop with its own textures and
// heaps, then used and released as its world does; and frames that FSR upscales or not.
#include "guest_memory.h"
#include "guest_symbols.h"
#include "hybrid/kytyGpuOptions.h"
#include "original_code.h"
#include "render_levels.h"
#include "renderer_frame.h"
#include "upscaled_frames.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <sys/mman.h>

namespace {

std::array<std::uint32_t, 2> g_window{3840, 2160};

using astrobot::FrameUpscale;
using astrobot::GuestEntry;
using astrobot::RendererFrame;
using astrobot::RenderLevels;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::OriginalCode;
using astrobot::test::UpscaledFrames;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kAllocator = 0xf372d00;
constexpr std::uint64_t kTextureRegistry = 0xeeb4d20;
constexpr std::uint64_t kNames = 0xeeb44c0;   // the list of resource names; an empty one keeps none
constexpr std::uint64_t kSizeMap = 0xf4e0aa0; // a tree the program's own start empties
// Objects of the engine that only have to exist: the numbering of samplers.
constexpr std::array<std::uint64_t, 1> kEngineObjects{0xeeb53e0};
constexpr std::uint64_t kEngineHeap = 0xeeb4de8;
constexpr std::uint64_t kGpuDeviceReady = 0xee2a008;
constexpr std::uint64_t kGpuDevice = 0xee2a010;
// Numbers of textures other parts of the engine make: three wind maps and three plain ones.
constexpr std::array<std::uint64_t, 6> kEngineTextures{0xe9a6a44, 0xe9a6a46, 0xe9a6a48,
                                                       0xe9a6a4a, 0xe9a6a4c, 0xe9a6a4e};
constexpr std::uint64_t kTextureMake = 0x45a730;
constexpr std::uint64_t kTextureFacts = 0x4526b0;  // size and format, as the list keeps them
constexpr std::uint64_t kHeapAllocate = 0x88ee9d8; // a slot of the heaps' table of functions
constexpr std::uint64_t kLoopEnd = 0xc61189;

constexpr std::uint64_t kLoopBegin = 0xc60418;

int check(bool holds, const std::string &what) {
  if (!holds) {
    std::fprintf(stderr, "failed: %s\n", what.c_str());
  }
  return holds ? 0 : 1;
}

void *zeroed(std::size_t size, std::size_t alignment) {
  alignment = std::max<std::size_t>(alignment, 32);
  size = (size + alignment - 1) / alignment * alignment;
  auto *const memory = std::aligned_alloc(alignment, size);
  std::memset(memory, 0, size);
  return memory;
}
void *newObject(std::size_t size) {
  return zeroed(size, 32);
}
void *engineAllocate(std::uint32_t size, std::uint32_t alignment, std::uint32_t /*heap*/) {
  return zeroed(size, alignment);
}
int guardAcquire(const std::uint8_t *guard) {
  return *guard == 0 ? 1 : 0;
}
void guardRelease(std::uint8_t *guard) {
  *guard = 1;
}
int zero() {
  return 0;
}
// An object of the game that is only called through its table of functions.
struct Interface {
  std::array<void (*)(), 16> functions{};
  struct Object {
    void (**functions)();
  } object{functions.data()};
};
// The game goes on after an assertion when this returns 0. Kept, for the test to judge.
std::map<std::string, int> g_assertions;
int engineAssert(const char * /*file*/, int /*line*/, int /*kind*/, const char * /*module*/,
                 const char * /*format*/, const char *message) {
  if (++g_assertions[message] == 1) {
    std::fprintf(stderr, "the game asserts: %s\n", message);
  }
  return 0;
}
[[noreturn]] void stackSmashed() {
  std::abort();
}

// The game's four blocks of memory for render targets, which the levels share, as 0x736c0d3 sizes
// them.
struct Block {
  const char *name;
  std::size_t offset; // in the settings: its address, then its size
  std::uint64_t base;
  std::uint64_t size;
};
constexpr std::uint64_t kMiB = std::uint64_t{1} << 20U;
constexpr std::array<Block, 4> kBlocks{{{"targets", 0x323888, 0x1000000000, 466 * kMiB},
                                        {"scene", 0x323848, 0x2000000000, 180 * kMiB},
                                        {"small", 0x3238a8, 0x3000000000, 16 * kMiB},
                                        {"other", 0x323828, 0x4000000000, 376 * kMiB}}};

// The stage the loop is building, and all that it asked for.
class Building {
public:
  static constexpr std::size_t kKinds = 5;
  static constexpr std::array<const char *, kKinds> kKindNames{"main", "geometry 1", "geometry 2",
                                                               "third", "fifth"};
  enum class What : std::uint8_t { Texture, Shared, Own, Buffer };
  struct Made {
    What what{};
    std::size_t block = 0;                // of Shared
    std::uint64_t offset = 0;             // in the block
    std::uint64_t bytes = 0;              // of all but Texture
    std::array<std::uint16_t, 4> shape{}; // of Texture: format, width, height, depth
    std::string name{};
    std::size_t level = 0;
    std::size_t kind = 0;
    bool in_loop = true;
    bool operator==(const Made &) const = default;
  };
  static void add(const void *frame, Made made) {
    made.level = s_level;
    made.in_loop = placed(frame, made.kind);
    s_made.push_back(std::move(made));
  }
  // The loop starts each level by writing its number into five names.
  static int write(char *text, std::size_t size, const char *format, ...) {
    std::va_list values;
    va_start(values, format);
    const auto from = returnsTo(__builtin_return_address(0));
    if (from >= kLoopBegin && from < kLoopEnd) {
      std::va_list first;
      va_copy(first, values);
      s_level = va_arg(first, unsigned);
      va_end(first);
    }
    const int written = std::vsnprintf(text, size, format, values);
    va_end(values);
    return written;
  }
  [[nodiscard]] static std::vector<Made> take() {
    return std::exchange(s_made, {});
  }

private:
  static std::uint64_t returnsTo(const void *address) {
    return reinterpret_cast<std::uint64_t>(address) - astrobot::guest::kRelinkOffset;
  }
  // Up the game's frames to the call the loop made.
  static bool placed(const void *frame, std::size_t &kind) {
    // The loop's order, and where it has stored each.
    struct Part {
      std::uint64_t end;
      std::size_t kind;
    };
    constexpr std::array<Part, kKinds> kParts{
        {{0xc60e82, 1}, {0xc60ed8, 2}, {0xc60f73, 3}, {0xc61010, 0}, {kLoopEnd, 4}}};
    for (const auto *at = static_cast<void *const *>(frame); at != nullptr;
         at = static_cast<void *const *>(at[0])) {
      const auto from = returnsTo(at[1]);
      if (from >= kLoopBegin && from < kLoopEnd) {
        kind = std::ranges::find_if(kParts, [from](const Part &part) {
                 return from < part.end;
               })->kind;
        return true;
      }
    }
    return false; // the added main stages, and the test's own
  }
  static inline std::size_t s_level = 0;
  static inline std::vector<Made> s_made;
};

// What each heap over a block gives out.
class Heaps {
public:
  static void *allocate(void *heap, std::size_t size, std::uint32_t alignment) {
    auto *const memory = s_original(heap, size, alignment);
    const auto address = reinterpret_cast<std::uint64_t>(memory);
    if (memory == nullptr) {
      std::fprintf(stderr, "a heap is full at %zu bytes more\n", size);
      ++s_full;
      return memory;
    }
    const auto block = blockOf(address);
    Building::add(__builtin_frame_address(0), {.what = Building::What::Shared,
                                               .block = block,
                                               .offset = address - kBlocks[block].base,
                                               .bytes = size});
    return memory;
  }
  static void install() {
    auto &slot = *pointer<Allocate>(kHeapAllocate);
    s_original = slot;
    slot = &allocate;
  }
  using Allocate = void *(*)(void *, std::size_t, std::uint32_t);
  static inline int s_full = 0;

private:
  static std::size_t blockOf(std::uint64_t address) {
    for (std::size_t i = 0; i < kBlocks.size(); ++i) {
      if (address >= kBlocks[i].base && address < kBlocks[i].base + kBlocks[i].size) {
        return i;
      }
    }
    std::fprintf(stderr, "a heap gave out %llx\n", static_cast<unsigned long long>(address));
    std::abort();
  }
  static inline Allocate s_original = nullptr;
};

struct TextureEntry {
  void *texture;
  std::array<std::byte, 0x25> facts;
  std::int32_t users = 1;
  std::uint64_t unknown;
};
static_assert(sizeof(TextureEntry) == 0x40 && offsetof(TextureEntry, users) == 0x30);

// The engine's list of textures; the textures are its own.
class Textures {
public:
  static void install() {
    s_registry[1] = s_list.data();
    *pointer<void **>(kTextureRegistry) = s_registry.data();
    field<TextureEntry *>(s_list.data(), 0x238) = s_entries.data();
    field<std::uint16_t>(s_list.data(), 0x248) = s_entries.size();
    s_allocator.functions[2] = reinterpret_cast<void (*)()>(&allocate);
    s_pool.allocator = &s_allocator.object;
    *pointer<Interface::Object *>(kEngineHeap) = &s_allocator.object;
    field<Interface::Object *>(s_gpu_device.data(), 0x1e18) = &s_allocator.object;
    *pointer<std::byte *>(kGpuDevice) = s_gpu_device.data();
    *pointer<bool>(kGpuDeviceReady) = true;
    s_device_memory = reserve();
    s_device_allocator.functions[2] = reinterpret_cast<void (*)()>(&allocateOwn);
    for (const std::size_t place : {0x10, 0x50}) {
      field<Interface::Object *>(s_device.data(), place) = &s_device_allocator.object;
    }
  }
  static std::int32_t create(void * /*registry*/, std::uint16_t *id, std::byte *description,
                             void *context) {
    const auto *const text = field<std::uint64_t>(description, 0x20) > 0xf
                                 ? field<const char *>(description, 0x08)
                                 : &field<const char>(description, 0x08);
    Building::add(__builtin_frame_address(0),
                  {.what = Building::What::Texture,
                   .shape = field<std::array<std::uint16_t, 4>>(description, 0x30),
                   .name = text});
    const auto index = static_cast<std::size_t>(s_count++);
    if (index == s_entries.size()) {
      std::abort();
    }
    field<std::int32_t>(s_list.data(), 0x218) = s_count;
    auto &entry = s_entries[index];
    entry.texture = pointer<void *(void *, void *, void *, void *)>(kTextureMake)(
        &s_pool, s_device.data(), description, context);
    std::array<std::byte, 0x28> facts{};
    pointer<void(void *, std::byte **)>(kTextureFacts)(facts.data(), &description);
    std::memcpy(entry.facts.data(), facts.data(), entry.facts.size());
    *id = static_cast<std::uint16_t>(index);
    return 0;
  }

  // One for all of kEngineTextures; how large they are does not depend on the level.
  static void makeEngineTextures() {
    std::array<std::byte, 0x70> description{};
    field<std::uint64_t>(description.data(), 0x20) = 0xf; // of its empty name
    field<std::uint32_t>(description.data(), 0x28) = 3;
    field<std::array<std::uint16_t, 9>>(description.data(), 0x2c) = {0, 0x802, 0x1e, 512,   512,
                                                                     1, 1,     1,    0xffff};
    field<std::uint8_t>(description.data(), 0x3e) = 2;
    field<std::uint32_t>(description.data(), 0x4a) = 0x3030203;
    std::uint16_t id = 0;
    create(nullptr, &id, description.data(), nullptr);
    for (const auto texture : kEngineTextures) {
      *pointer<std::uint16_t>(texture) = id;
    }
  }

private:
  static void *allocate(void * /*allocator*/, std::size_t size, std::size_t alignment) {
    return zeroed(size, alignment);
  }
  static std::uint64_t allocateOwn(void * /*allocator*/, std::uint64_t size,
                                   std::uint64_t /*alignment*/) {
    constexpr std::uint64_t kAlignment = 0x10000; // more than any asks for
    const auto address = s_device_memory;
    s_device_memory += (size + kAlignment - 1) / kAlignment * kAlignment;
    Building::add(__builtin_frame_address(0),
                  {.what = Building::What::Own, .bytes = size}); // outside the shared blocks
    return address;
  }
  // Some are filled at once, so there is memory; what is not touched takes none.
  static std::uint64_t reserve() {
    constexpr std::size_t kSize = std::size_t{16} << 30U;
    auto *const memory = mmap(nullptr, kSize, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (memory == MAP_FAILED) {
      std::abort();
    }
    return reinterpret_cast<std::uint64_t>(memory);
  }
  static inline std::uint64_t s_device_memory = 0;
  static inline Interface s_device_allocator;
  static inline std::int32_t s_count = 0;
  static inline std::array<void *, 2> s_registry{};
  static inline std::array<std::byte, 0x400> s_list{};
  static inline std::array<TextureEntry, 16384> s_entries{};
  static inline std::array<std::byte, 0x400> s_device{};
  static inline std::array<std::byte, 0x4000> s_gpu_device{};
  struct Pool {
    void *unknown;
    Interface::Object *allocator;
  };
  static inline Pool s_pool{};
  static inline Interface s_allocator;
};

// The engine's list of buffers; only their sizes matter here.
class Buffers {
public:
  static std::int32_t create(void * /*registry*/, std::uint16_t *id, void *description,
                             void * /*context*/) {
    const auto size =
        field<std::uint64_t>(description, 0x38) * field<std::uint64_t>(description, 0x40);
    Building::add(__builtin_frame_address(0), {.what = Building::What::Buffer, .bytes = size});
    *id = s_count++;
    return 0;
  }

private:
  static inline std::uint16_t s_count = 0;
};

// What each pass has in the engine's other lists: only its number.
std::int32_t createForPass(void * /*registry*/, std::uint16_t *id) {
  *id = 0;
  return 0;
}

// A picture from the game's files; its users keep the number of its texture.
struct LoadResult {
  std::uint64_t status;
  std::array<std::uint64_t, 2> text;
};
LoadResult loadPicture(void * /*files*/, void **resource, const char * /*name*/, void * /*?*/) {
  static_assert(sizeof(LoadResult) > 16); // returned through a pointer, as the game's is
  auto *const picture = newObject(0x100);
  field<std::uint16_t>(picture, 0x18) = *pointer<std::uint16_t>(kEngineTextures.front());
  *resource = picture;
  return {0x10000, {}};
}

void *timer(const char * /*group*/, const char * /*name*/) {
  return newObject(0x100);
}

// From the start of world_stages_build, once it has saved its registers, to its loop; and out of it
// where the loop ends.
constexpr std::uint64_t kRegistersSaved = symbols::world_stages_build + 0x0d;
[[gnu::naked]] void enterLoop() {
  __asm__("sub $0x1a8, %rsp\n"
          "mov %rdi, -0x1b8(%rbp)\n"
          "mov %rdi, %r14\n"
          "mov $0x1060418, %eax\n"
          "jmp *%rax\n");
}
[[gnu::naked]] void leaveLoop() {
  __asm__("lea -0x28(%rbp), %rsp\n"
          "pop %rbx\n"
          "pop %r12\n"
          "pop %r13\n"
          "pop %r14\n"
          "pop %r15\n"
          "pop %rbp\n"
          "ret\n");
}

template <typename T> void standIn(std::uint64_t guest_address, T *function) {
  OriginalCode::redirect(guest_address, reinterpret_cast<void (*)()>(function));
}

// An import the test has no function for says which it is.
[[noreturn, gnu::used]] void reportImport(std::uint64_t after) {
  std::fprintf(stderr, "the game calls its import at %llx\n",
               static_cast<unsigned long long>(after - 5 - astrobot::guest::kRelinkOffset));
  std::abort();
}
[[gnu::naked]] void missingImport() {
  __asm__("pop %%rdi\n"
          "jmp %P0\n"
          :
          : "i"(&reportImport));
}
void catchImports() {
  constexpr std::uint64_t kResolver = 0x74b6980;
  constexpr std::uint64_t kEnd = 0x74bd570;
  standIn(kResolver, &missingImport);
  for (auto stub = kResolver + 0x10; stub < kEnd; stub += 0x10) {
    auto *const code = pointer<std::byte>(stub);
    const auto offset = static_cast<std::int32_t>(kResolver - stub - 5);
    code[0] = std::byte{0xe8};
    std::memcpy(code + 1, &offset, sizeof(offset));
  }
}

void emptyMap(std::uint64_t head) {
  void *const node = newObject(0x50);
  field<std::array<void *, 3>>(node, 0) = {node, node, node};
  field<std::uint16_t>(node, 0x18) = 0x101; // black, and no value
  *pointer<void *>(head) = node;
}

void prepareSystem() {
  emptyMap(kSizeMap);
  for (const auto object : kEngineObjects) {
    *pointer<void *>(object) = newObject(0x1000);
  }
  catchImports();
  standIn(0x74b6be0, &newObject);
  standIn(0x74b6b90, &std::free);
  standIn(0x74b6cb0, &newObject); // of an array
  standIn(0x74b6cc0, &std::free);
  standIn(0x74b6a70, &std::malloc);
  standIn(0x74b6ae0, &std::free);
  standIn(0x74bc230, &std::memcpy);
  standIn(0x74bc240, &std::memmove);
  standIn(0x74bbb20, &std::memset);
  standIn(0x74b6df0, &std::memcmp);
  standIn(0x74b6c30, &std::strlen);
  standIn(0x74bbd60, &std::strcmp);
  standIn(0x74b6c80, &Building::write); // sprintf_s
  standIn(0x74bba90, &std::snprintf);
  standIn(0x74b6e50, &std::vsnprintf); // vsprintf_s
  standIn(0x74b6bf0, &std::sprintf);
  standIn(0x74b6c50, &std::strncmp);
  standIn(0x74b6c70, &std::strcpy);
  standIn(0x74bbe00, &std::strncpy);
  standIn(0x74bc130, &::tanf);
  standIn(0x74bc160, &::atanf);
  standIn(0x74bc400, &::atan2f);
  standIn(0x74bc4d0, &::exp2f);
  standIn(0x74bcae0, &::logf);
  standIn(0x74bcaf0, &::sincosf);
  standIn(0x74bcb00, &::powf);
  standIn(0x74bcb20, &::sinf);
  standIn(0x74bcbd0, &::expf);
  standIn(0x74bcc00, &::fmodf);
  standIn(0x74bcc10, &::log2f);
  standIn(0x74bcc20, &::cosf);
  standIn(0x74b6b70, &guardAcquire);
  standIn(0x74b6b80, &guardRelease);
  // atexit and the mutexes: one thread runs here
  for (const std::uint64_t import :
       {0x74b6b60, 0x74bb8b0, 0x74bb8c0, 0x74bb8e0, 0x74bb8f0, 0x74bb900, 0x74bb910, 0x74bb940}) {
    standIn(import, &zero);
  }
  standIn(0x74bb890, &stackSmashed);
  standIn(0x1aa0, &engineAssert);
  standIn(0x2170, &engineAllocate);
  standIn(0x454540, &Textures::create);
  standIn(0x474290, &Buffers::create);
  standIn(0x478970, &createForPass);
  standIn(0x471ae0, &createForPass); // its shader
  standIn(0x701bce0, &loadPicture);
  standIn(0x736f020, &timer);
}

using Made = Building::Made;
using What = Building::What;

struct Size {
  std::uint32_t width;
  std::uint32_t height;
  bool reduced_post;
  bool operator==(const Size &) const = default;
};
constexpr std::array<Size, RenderLevels::kAll> kSizes{{{1920, 1080, true},
                                                       {2432, 1368, true},
                                                       {2432, 1368, false},
                                                       {3328, 1872, false},
                                                       {3840, 2160, false},
                                                       {1600, 900, true},
                                                       {1280, 720, true}}};

std::vector<Made> ofLevel(const std::vector<Made> &made, std::size_t level, What what) {
  std::vector<Made> result;
  std::ranges::copy_if(made, std::back_inserter(result), [=](const Made &one) {
    return one.in_loop && one.level == level && one.what == what;
  });
  return result;
}

// The added levels have every texture of 1080p, in the same format. Those that change between the
// game's two lowest levels have the added level's size, the others stay.
int scaled(const std::vector<Made> &made, std::size_t level) {
  const auto full = ofLevel(made, 0, What::Texture);
  const auto next = ofLevel(made, 1, What::Texture);
  const auto smaller = ofLevel(made, level, What::Texture);
  int failed = check(full.size() == smaller.size() && full.size() == next.size(),
                     "level " + std::to_string(level) + " has as many textures as 1080p");
  if (failed != 0) {
    return failed;
  }
  const double scale = kSizes[level].width / 1920.0;
  std::size_t followed = 0;
  for (std::size_t i = 0; i < full.size(); ++i) {
    const auto &before = full[i].shape;
    const auto &after = smaller[i].shape;
    const bool stays = before == next[i].shape;
    const auto follows = [scale](std::uint16_t large, std::uint16_t small) {
      return std::abs(small - large * scale) <= 8.0; // rounded to blocks
    };
    followed += stays ? 0 : 1;
    failed += check(before[0] == after[0] && before[3] == after[3] &&
                        (stays ? before == after
                               : follows(before[1], after[1]) && follows(before[2], after[2])),
                    "level " + std::to_string(level) + ", " + Building::kKindNames[full[i].kind] +
                        " " + full[i].name + ": " + std::to_string(before[1]) + "x" +
                        std::to_string(before[2]) + " is " + std::to_string(after[1]) + "x" +
                        std::to_string(after[2]));
  }
  std::printf("level %zu: %zu textures, %zu of them at its own size\n", level, full.size(),
              followed);
  return failed + check(followed > 0, "the size changes textures");
}

// Every level's memory: how far it fills the shared blocks, and what it takes outside them.
void report(const std::vector<Made> &made) {
  for (std::size_t level = 0; level < RenderLevels::kAll; ++level) {
    std::array<std::uint64_t, kBlocks.size()> used{};
    for (const auto &one : ofLevel(made, level, What::Shared)) {
      used[one.block] = std::max(used[one.block], one.offset + one.bytes);
    }
    std::printf("level %zu:", level);
    for (std::size_t i = 0; i < kBlocks.size(); ++i) {
      std::printf(" %s %.1f", kBlocks[i].name, static_cast<double>(used[i]) / kMiB);
    }
    std::array<double, Building::kKinds> own{};
    for (const auto what : {What::Own, What::Buffer}) {
      for (const auto &one : ofLevel(made, level, what)) {
        own[one.kind] += static_cast<double>(one.bytes) / kMiB;
      }
    }
    std::printf(" MiB; own");
    for (std::size_t kind = 0; kind < own.size(); ++kind) {
      std::printf(" %s %.1f", Building::kKindNames[kind], own[kind]);
    }
    std::printf(" MiB\n");
  }
}

// Which textures of a main stage lie on which of its level's other stages, by their order. The game
// lets some, whose contents are not needed at the same time.
std::set<std::pair<std::size_t, std::size_t>> overlaps(const std::vector<Made> &main,
                                                       const std::vector<Made> &others) {
  std::set<std::pair<std::size_t, std::size_t>> found;
  for (std::size_t i = 0; i < main.size(); ++i) {
    for (std::size_t j = 0; j < others.size(); ++j) {
      const auto &a = main[i];
      const auto &b = others[j];
      if (a.block == b.block && a.offset < b.offset + b.bytes && b.offset < a.offset + a.bytes) {
        found.emplace(i, j);
      }
    }
  }
  return found;
}

// The second main stages of the smaller levels, for post-processing at 4K: made after the loop, one
// after the other.
constexpr std::array<std::size_t, 3> kFullPost{0, RenderLevels::k900p, RenderLevels::k720p};

int fullPost(const std::vector<Made> &made) {
  std::vector<Made> all;
  std::ranges::copy_if(made, std::back_inserter(all), [](const Made &one) {
    return !one.in_loop;
  });
  const auto mainOf = [&made](std::size_t level, What what) {
    auto result = ofLevel(made, level, what);
    std::erase_if(result, [](const Made &one) {
      return one.kind != 0;
    });
    return result;
  };
  const auto othersOf = [&made](std::size_t level) {
    auto result = ofLevel(made, level, What::Shared);
    std::erase_if(result, [](const Made &one) {
      return one.kind == 0;
    });
    return result;
  };
  const auto game_overlaps = overlaps(mainOf(2, What::Shared), othersOf(2));
  std::printf("the game's level 2: %zu overlaps of its main stage with the others\n",
              game_overlaps.size());
  const auto high = [](const std::vector<Made> &some) {
    std::array<std::uint64_t, kBlocks.size()> used{};
    for (const auto &one : some) {
      if (one.what == What::Shared) {
        used[one.block] = std::max(used[one.block], one.offset + one.bytes);
      }
    }
    return used;
  };
  int failed = check(!all.empty() && all.size() % kFullPost.size() == 0, "three stages alike");
  if (failed != 0) {
    return failed;
  }
  const auto reduced = mainOf(1, What::Texture);
  const auto full = mainOf(2, What::Texture);
  const auto limits = high(made);
  const auto each = all.size() / kFullPost.size();
  for (std::size_t i = 0; i < kFullPost.size(); ++i) {
    const auto first = all.begin() + static_cast<std::ptrdiff_t>(i * each);
    const std::vector<Made> one(first, first + static_cast<std::ptrdiff_t>(each));
    const auto name = "level " + std::to_string(kFullPost[i]) + " with post at 4K";
    std::vector<Made> textures;
    std::uint64_t own = 0;
    for (const auto &made_one : one) {
      if (made_one.what == What::Texture) {
        textures.push_back(made_one);
      } else if (made_one.what != What::Shared) {
        own += made_one.bytes;
      }
    }
    const auto same = mainOf(kFullPost[i], What::Texture);
    failed += check(textures.size() == same.size(), name + " has a main stage's textures");
    int post = 0;
    for (std::size_t at = 0; at < std::min(textures.size(), same.size()); ++at) {
      const bool is_post = reduced[at].shape != full[at].shape;
      post += is_post ? 1 : 0;
      failed +=
          check(textures[at].shape == (is_post ? full : same)[at].shape,
                name + ": " + textures[at].name + " " + std::to_string(textures[at].shape[1]));
    }
    failed += check(post > 0, "the post-processing's size changes textures");
    std::vector<Made> shared;
    std::ranges::copy_if(one, std::back_inserter(shared), [](const Made &part) {
      return part.what == What::Shared;
    });
    const auto over = overlaps(shared, othersOf(kFullPost[i]));
    failed += check(shared.size() == mainOf(2, What::Shared).size() &&
                        std::ranges::includes(game_overlaps, over),
                    name + " lies on no texture the game's own does not");
    std::printf("%zu overlaps; ", over.size());
    const auto used = high(one);
    std::printf("%s: %zu textures, %d of them for it;", name.c_str(), textures.size(), post);
    for (std::size_t block = 0; block < kBlocks.size(); ++block) {
      std::printf(" %s %.1f", kBlocks[block].name, static_cast<double>(used[block]) / kMiB);
      failed += check(used[block] <= limits[block], name + " fills no block further than before");
    }
    std::printf(" MiB; own %.1f MiB\n", static_cast<double>(own) / kMiB);
  }
  return failed;
}

// The stages the renderer uses, by kind.
using InUse = std::array<void *, Building::kKinds>;
InUse inUse() {
  constexpr std::array<std::size_t, Building::kKinds> kPlaces{0x3237d8, 0x3237c8, 0x323810,
                                                              0x323818, 0x3237f8};
  InUse stages{};
  std::ranges::transform(kPlaces, stages.begin(), [](std::size_t place) {
    return field<void *>(*pointer<void *>(symbols::g_gfx_settings), place);
  });
  return stages;
}

InUse use(void *world, std::size_t level) {
  field<std::int32_t>(world, 0x18e8) = static_cast<std::int32_t>(level);
  pointer<void *(void *)>(symbols::world_frame_stages)(world);
  return inUse();
}

Size sizeOf(const InUse &stages) {
  auto *const path = field<std::byte *>(stages[0], 0x80);
  return {field<std::uint32_t>(path, 0x148), field<std::uint32_t>(path, 0x14c),
          field<bool>(path, 0x150)};
}

// Each level draws with its own five stages, at its size, however the level moves.
int used(void *world, std::set<void *> &all) {
  int failed = 0;
  field<void *>(world, 0x16d0) = newObject(0x100); // a stage that has no levels
  std::array<InUse, RenderLevels::kAll> stages{};
  std::vector<std::byte> before(field<std::array<std::byte, 0xc8>>(world, 0x1600).begin(),
                                field<std::array<std::byte, 0xc8>>(world, 0x1600).end());
  for (const std::size_t level : {0, 5, 6, 5, 1, 6, 2, 3, 4, 0, 6, 0}) {
    const auto now = use(world, level);
    const auto name = "level " + std::to_string(level);
    failed +=
        check(stages[level][0] == nullptr || stages[level] == now, name + " keeps its stages");
    stages[level] = now;
    failed += check(sizeOf(now) == kSizes[level], name + " draws at its size");
    failed += check(field<std::int32_t>(*pointer<void *>(symbols::g_gfx_settings), 0x3093b4) ==
                        static_cast<std::int32_t>(level),
                    name + " is the level the settings hold");
    all.insert(now.begin(), now.end());
  }
  failed += check(std::memcmp(before.data(), &field<std::byte>(world, 0x1600), before.size()) == 0,
                  "the world's own stages are where they were");
  return failed +
         check(all.size() == RenderLevels::kAll * Building::kKinds && !all.contains(nullptr),
               "seven levels have five stages each");
}

// FSR goes on and off between frames, at every size and while the size changes: the size of the
// post-processing, the jitter and the graphics driver change in the same frame.
// In a window that shows no more, the smaller post-processing stays.
int upscaled(void *world, std::set<void *> &all) {
  int failed = 0;
  UpscaledFrames frames(world);
  FrameUpscale::start(false);
  Libs::Graphics::Fsr::UpscaleSwitch::Start(false);
  bool on = false;
  bool before = false;
  std::int32_t level_before = -1;
  bool small_before = false;
  g_window = {3840, 2160};
  std::array<std::array<float, 2>, RenderLevels::kAll> reach{};
  constexpr std::uint32_t kFirst = 0xffffff00; // the frame's number wraps
  for (std::uint32_t i = 0; i < 1400; ++i) {
    // Long enough for every phase of the smallest size, then in quick turns.
    if (i < 1100 ? i % 79 == 0 : i % 3 == 0) {
      on = !on;
      FrameUpscale::choose(on);
    }
    // Then the window changes as well.
    constexpr std::array<std::array<std::uint32_t, 2>, 5> kWindows{
        {{1920, 1080}, {3840, 2160}, {2432, 1368}, {2560, 1440}, {5120, 1200}}};
    if (i >= 1100) {
      g_window = kWindows[i / 7 % kWindows.size()];
    }
    const bool small = i >= 1100 && g_window[0] != 3840 && g_window[0] != 2560;
    const auto level = static_cast<std::int32_t>(i / 158 % RenderLevels::kAll);
    const auto &size = kSizes[static_cast<std::size_t>(level)];
    const auto drawn =
        frames.draw(kFirst + i, {.level = level, .width = size.width, .height = size.height});
    const auto name = "frame " + std::to_string(i) + ", level " + std::to_string(level) +
                      (on ? ", upscaled" : "");
    const auto stages = inUse();
    all.insert(stages.begin(), stages.end());
    failed += check(drawn.upscaled == on, name + ": the graphics driver");
    const bool reduced_output = small && size.width <= 2432;
    failed += check(sizeOf(stages) ==
                        Size{size.width, size.height, on ? reduced_output : size.reduced_post},
                    name + ": the stage");
    const auto scale = (reduced_output ? 2432.0F : 3840.0F) / static_cast<float>(size.width);
    failed += check(drawn.phases == (on ? static_cast<std::uint32_t>(8 * scale * scale) : 16),
                    name + ": the phases");
    failed += check(drawn.jitter == drawn.picture, name + ": one jitter");
    failed += check(drawn.changed == (on != before || level != level_before ||
                                      (on && before && small != small_before)),
                    name + ": the game's flag for a change");
    auto &far = reach[static_cast<std::size_t>(level)][on ? 1 : 0];
    far = std::max(far, std::abs(drawn.jitter));
    before = on;
    small_before = small;
    level_before = level;
    if (failed != 0) {
      return failed;
    }
  }
  for (std::size_t level = 0; level < reach.size(); ++level) {
    const auto [game, fsr] = reach[level];
    std::printf("level %zu: the jitter reaches %.3f of a pixel, upscaled %.3f\n", level, game, fsr);
    failed += check(fsr > 0.4F && fsr < 0.501F, "FSR's jitter covers the pixel");
    failed += check(game < 0.251F * static_cast<float>(kSizes[level].width) / 3840,
                    "the game's own jitter comes back");
  }
  return failed + check(all.size() == RenderLevels::kAll * Building::kKinds + kFullPost.size(),
                        "three more main stages");
}

// Counts what is released, in place of the objects' own functions.
class Releases {
public:
  static void watch(void *object) {
    field<Interface::Object>(object, 0) = s_functions.object;
  }
  static void install() {
    s_functions.functions.fill(reinterpret_cast<void (*)()>(&zero));
    s_functions.functions[3] = reinterpret_cast<void (*)()>(&release);
  }
  static inline std::map<void *, int> s_count{};

private:
  static int release(void *object) {
    ++s_count[object];
    return 0;
  }
  static inline Interface s_functions;
};

int released(void *world, const std::set<void *> &stages) {
  Releases::install();
  void *const other = newObject(0x20);
  Releases::watch(other);
  for (const auto [first, end] : {std::pair{0x0, 0x30}, {0xb00, 0xb30}, {0x16c8, 0x1760}}) {
    for (int at = first; at < end; at += 8) {
      field<void *>(world, static_cast<std::size_t>(at)) = other;
    }
  }
  for (auto *const stage : stages) {
    Releases::watch(stage);
  }
  const auto release = pointer<void *(void *)>(symbols::world_release);
  std::vector<std::byte> another(0x4000);
  std::memcpy(another.data(), world, another.size());
  std::memset(&another[0x1600], 0, 0xc8);
  release(another.data());
  int failed = check(std::ranges::none_of(stages,
                                          [](void *stage) {
                                            return Releases::s_count.contains(stage);
                                          }),
                     "another world's end leaves these stages");
  release(world);
  return failed + check(std::ranges::all_of(stages,
                                            [](void *stage) {
                                              return Releases::s_count[stage] == 1;
                                            }),
                        "each stage is released once with its world");
}

} // namespace

extern "C" int KytyGpuUpscaleFrom(std::uint32_t frame, std::uint32_t on) {
  return Libs::Graphics::Fsr::UpscaleSwitch::From(frame, on != 0) ? 1 : 0;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the renderer's signature
extern "C" int KytyGpuWindowSize(std::uint32_t *width, std::uint32_t *height) {
  *width = g_window[0];
  *height = g_window[1];
  return 1;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: render_stages_test <the installed game's executable>\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  OriginalCode::relocate();
  std::uint64_t guard = 0x1234;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  std::vector<std::byte> settings(0x3241a0);
  *pointer<std::byte *>(symbols::g_gfx_settings) = settings.data();
  std::vector<std::byte> allocator(0x1000);
  *pointer<std::byte *>(kAllocator) = allocator.data();
  std::array<void *, 2> names{};
  *pointer<void **>(kNames) = names.data();
  for (const auto &block : kBlocks) {
    field<std::uint64_t>(settings.data(), block.offset) = block.base;
    field<std::uint64_t>(settings.data(), block.offset + 8) = block.size;
  }
  prepareSystem();
  Heaps::install();
  Textures::install();
  Textures::makeEngineTextures();
  standIn(kRegistersSaved, &enterLoop);
  standIn(kLoopEnd, &leaveLoop);
  int failed = 0;
  const auto build = [] {
    std::vector<std::byte> world(0x4000);
    pointer<void *(void *)>(symbols::world_stages_build)(world.data());
    return std::pair{std::move(world), Building::take()};
  };
  static_cast<void>(build()); // what is made once for all stages is made now
  const auto game = build().second;
  const auto asserted = std::exchange(g_assertions, {});
  failed += check(RenderLevels::known() && FrameUpscale::known(),
                  "the game's code is the one this was written for");
  for (const auto pieces : {RenderLevels::replacements(), RendererFrame::replacements()}) {
    for (const auto &piece : pieces) {
      GuestEntry(piece).replace();
    }
  }
  RenderLevels::extend();
  FrameUpscale::extend();
  auto [world, made] = build();
  auto first_five = made;
  std::erase_if(first_five, [](const Made &one) {
    return one.level >= RenderLevels::kGame || !one.in_loop;
  });
  failed += check(first_five == game, "the game's five levels are as they were");
  failed += check(Heaps::s_full == 0, "every texture has its place in the shared blocks");
  for (const auto &[message, count] : g_assertions) {
    failed += check(asserted.contains(message), "the game asserts nothing new: " + message);
  }
  report(made);
  failed += scaled(made, RenderLevels::k900p) + scaled(made, RenderLevels::k720p);
  failed += fullPost(made);
  std::set<void *> stages;
  failed += used(world.data(), stages);
  failed += upscaled(world.data(), stages);
  failed += released(world.data(), stages);
  std::printf("%s\n", failed == 0 ? "render stages: passed" : "render stages: FAILED");
  return failed == 0 ? 0 : 1;
}
