#include "render_levels.h"

#include "frame_upscale.h"
#include "guest_code.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;

constexpr std::size_t kWorldLevel = 0x18e8;
constexpr std::size_t kWorldStages = 0x1600;
constexpr std::size_t kWorldShared = 0x16d0; // a stage all levels share
constexpr std::size_t kSettingsFixed = 0x308ad5;
constexpr std::size_t kSettingsLevel = 0x3093b4;

struct Size {
  std::uint32_t width;
  std::uint32_t height;
};
constexpr float kUpscale = 1.5F; // FSR's "Quality"
constexpr std::array<Size, RenderLevels::kExtra> kSizes{{{1600, 900}, {1280, 720}}};

// The game's copies of the sizes, one value a level.
struct Table {
  enum class Value : std::uint8_t { Width, Height };
  enum class Type : std::uint8_t { U16, U32, F32 };
  std::uint64_t address;
  Value value;
  Type type;

  [[nodiscard]] std::size_t element() const noexcept {
    return type == Type::U16 ? 2 : 4;
  }
  [[nodiscard]] std::uint32_t bits(const Size &size) const noexcept {
    const auto number = value == Value::Width ? size.width : size.height;
    return type == Type::F32 ? std::bit_cast<std::uint32_t>(static_cast<float>(number)) : number;
  }
};
constexpr std::array<Table, 11> kTables{{
    {symbols::drs_size_width_u32_0, Table::Value::Width, Table::Type::U32},
    {symbols::drs_size_height_u32_0, Table::Value::Height, Table::Type::U32},
    {symbols::drs_size_width_u32_1, Table::Value::Width, Table::Type::U32},
    {symbols::drs_size_height_u32_1, Table::Value::Height, Table::Type::U32},
    {symbols::drs_size_width_u32_2, Table::Value::Width, Table::Type::U32},
    {symbols::drs_size_height_u32_2, Table::Value::Height, Table::Type::U32},
    {symbols::drs_size_width_u16_0, Table::Value::Width, Table::Type::U16},
    {symbols::drs_size_height_u16_0, Table::Value::Height, Table::Type::U16},
    {symbols::drs_size_width_f32_0, Table::Value::Width, Table::Type::F32},
    {symbols::drs_size_width_f32_1, Table::Value::Width, Table::Type::F32},
    {symbols::drs_size_width_f32_2, Table::Value::Width, Table::Type::F32},
}};

// Where the game looks a level up: `cmp <level>,5; jae`, then a `lea` of each table.
struct Lookup {
  std::uint64_t check;
  std::size_t limit; // of the 5, from `check`
  std::array<std::size_t, 2> loads;
};
constexpr std::array<Lookup, 8> kLookups{{
    {symbols::drs_level_check_stats, 3, {0x06, 0x11}},
    {symbols::drs_level_check_stage, 3, {0x09, 0x10}},
    {symbols::drs_level_check_stage_width, 3, {0x06, 0}},
    {symbols::drs_level_check_stage_u16, 3, {0x09, 0x10}},
    {symbols::drs_level_check_width, 2, {0x08, 0}},
    {symbols::drs_level_check_path, 3, {0x09, 0x10}},
    {symbols::drs_level_check_ratio, 3, {0x06, 0}},
    {symbols::drs_level_check_path_width, 3, {0x06, 0}},
}};
constexpr std::size_t kLoadSize = 7; // lea r64,[rip+offset]

const Table *loaded(const std::byte *load) noexcept {
  std::int32_t offset = 0;
  std::memcpy(&offset, load + 3, sizeof(offset));
  const auto *const target = load + kLoadSize + offset;
  const auto *const table = std::ranges::find_if(kTables, [target](const Table &candidate) {
    return guest::pointer<const std::byte>(candidate.address) == target;
  });
  return table != kTables.end() ? table : nullptr;
}

constexpr std::array<std::uint8_t, 16> kNextLevel{0x49, 0x83, 0xc7, 0x08, 0x41, 0xff, 0xc6, 0x49,
                                                  0xff, 0xcc, 0x0f, 0x84, 0x2d, 0x0d, 0x00, 0x00};
constexpr std::array<std::uint8_t, 6> kWidthSwitch{0x48, 0x83, 0xf8, 0x04, 0x77, 0x1a};
constexpr std::array<std::uint8_t, 3> kAllLevels{0x83, 0xfb, 0x05}; // cmp ebx,5
constexpr std::array<std::uint8_t, 7> kReducedPost{0x0f, 0x9c, 0x81, 0x50, 0x01, 0x00, 0x00};
// lea r14,[rbx+0x30]; mov [rbp-0x30],ecx; mov [rbp-0x2c],edx: the level and whether it changed.
constexpr std::array<std::uint8_t, 10> kLevelTaken{0x4c, 0x8d, 0x73, 0x30, 0x89,
                                                   0x4d, 0xd0, 0x89, 0x55, 0xd4};

void limitAt(std::uint64_t address, std::byte limit) {
  guest::writeCode(guest::pointer<std::byte>(address), std::span(&limit, 1));
}

} // namespace

const std::array<Replacement, 5> RenderLevels::s_replacements{{
    {.name = "world_stages_build",
     .entry = symbols::world_stages_build,
     .size = 0x13f0,
     .hash = 0x7eeab812d94690bb,
     .native = reinterpret_cast<void (*)()>(&RenderLevels::buildStages),
     .original = &s_build_stages,
     .moved = 0x0d},
    {.name = "world_frame_begin",
     .entry = symbols::world_frame_begin,
     .size = 0x2f0,
     .hash = 0xd84a6dc2b4fcb633,
     .native = reinterpret_cast<void (*)()>(&RenderLevels::beginFrame),
     .original = &s_begin_frame,
     .moved = 0x0e},
    {.name = "world_frame_stages",
     .entry = symbols::world_frame_stages,
     .size = 0x230,
     .hash = 0x0f223a3e88dd8cc6,
     .native = reinterpret_cast<void (*)()>(&RenderLevels::useStages),
     .original = &s_use_stages,
     .moved = 0x0a},
    {.name = "world_release",
     .entry = symbols::world_release,
     .size = 0x740,
     .hash = 0x72a3846752fa7051,
     .native = reinterpret_cast<void (*)()>(&RenderLevels::release),
     .original = &s_release,
     .moved = 0x09},
    {.name = "drs_scene_level",
     .entry = symbols::drs_scene_level,
     .size = 0x160,
     .hash = 0x13016cdd2540b3d4,
     .native = reinterpret_cast<void (*)()>(&RenderLevels::sceneLevel),
     .original = &s_scene_level,
     .moved = 0x0a},
}};

std::span<const Replacement> RenderLevels::replacements() noexcept {
  return s_replacements;
}

bool RenderLevels::known() noexcept {
  const bool lookups = std::ranges::all_of(kLookups, [](const Lookup &lookup) {
    const auto *const code = guest::pointer<std::byte>(lookup.check);
    return code[lookup.limit] == std::byte{RenderLevels::kGame} &&
           std::ranges::all_of(lookup.loads, [code](std::size_t load) {
             return load == 0 || loaded(code + load) != nullptr;
           });
  });
  return lookups && guest::holds(symbols::world_stages_build_next_level, kNextLevel) &&
         guest::holds(symbols::drs_width_ratio_switch, kWidthSwitch) &&
         guest::holds(symbols::main_stage_all_levels_test, kAllLevels) &&
         guest::holds(symbols::post_reduced_store, kReducedPost) &&
         guest::holds(symbols::world_frame_level_taken, kLevelTaken);
}

void RenderLevels::extend() {
  constexpr std::size_t kMemory = 0x1000;
  guest::NearCode near(kMemory);

  // Each table with the two sizes after the game's five.
  std::array<const std::byte *, kTables.size()> longer{};
  for (std::size_t i = 0; i < kTables.size(); ++i) {
    const auto &table = kTables[i];
    near.align();
    longer[i] = near.here();
    near.put({guest::pointer<std::byte>(table.address), kGame * table.element()});
    for (const auto &size : kSizes) {
      const auto bits = table.bits(size);
      near.put(std::as_bytes(std::span(&bits, 1)).first(table.element()));
    }
  }
  const auto longerThan = [&longer](const Table *table) {
    return longer[static_cast<std::size_t>(table - kTables.data())];
  };

  // The loop that builds the stages goes round again for the levels after the game's.
  near.align();
  const auto *const next_level = near.here();
  constexpr auto kBuild = symbols::world_stages_build_next_level + kNextLevel.size();
  constexpr auto kBuilt = kBuild + 0xd2d;
  near.code({0x49, 0x83, 0xc7, 0x08});  // add r15,8
  near.code({0x41, 0xff, 0xc6});        // inc r14d
  near.code({0x49, 0xff, 0xcc});        // dec r12
  near.reach({0x0f, 0x85}, kBuild);     // jne
  near.code({0x41, 0x83, 0xfe, kGame}); // cmp r14d,5
  near.reach({0x0f, 0x85}, kBuilt);     // jne
  near.code({0x49, 0xbf});              // mov r15,s_stages
  near.number(&s_stages);
  near.code({0x48, 0x8b, 0x85, 0x48, 0xfe, 0xff, 0xff}); // mov rax,[rbp-0x1b8]: the world
  near.code({0x48, 0xa3});                               // mov [s_world],rax
  near.number(&s_world);
  near.code({0x41, 0xbc, kExtra, 0, 0, 0}); // mov r12d,2
  near.reach({0xe9}, kBuild);               // jmp

  // The two levels have the smaller post-processing, as the game's lowest two.
  near.align();
  const auto *const reduced_post = near.here();
  constexpr auto kPostStored = symbols::post_reduced_store + kReducedPost.size();
  near.put(std::as_bytes(std::span(kReducedPost))); // setl [rcx+0x150]
  near.code({0x50, 0x48, 0xa0});                    // push rax; mov al,[s_full_post_next]
  near.number(&s_full_post_next);
  near.code({0x84, 0xc0, 0x58, 0x74, 0x0c});             // test al,al; pop rax; je
  near.code({0xc6, 0x81, 0x50, 0x01, 0x00, 0x00, 0x00}); // mov byte [rcx+0x150],0
  near.reach({0xe9}, kPostStored);                       // jmp
  near.code({0x41, 0x83, 0xfc, kGame});                  // cmp r12d,5
  near.reach({0x0f, 0x8c}, kPostStored);                 // jl
  near.code({0xc6, 0x81, 0x50, 0x01, 0x00, 0x00, 0x01}); // mov byte [rcx+0x150],1
  near.reach({0xe9}, kPostStored);                       // jmp

  // A frame that starts or stops being upscaled is a new size to the game, as one of another level.
  near.align();
  const auto *const level_taken = near.here();
  near.code({0x48, 0xa0}); // mov al,[s_upscale_changed]
  near.number(&s_upscale_changed);
  near.code({0x84, 0xc0, 0x74, 0x08});             // test al,al; je
  near.code({0xb2, 0x01});                         // mov dl,1
  near.code({0x88, 0x93, 0x64, 0x02, 0x00, 0x00}); // mov [rbx+0x264],dl
  near.put(std::as_bytes(std::span(kLevelTaken)));
  near.reach({0xe9}, symbols::world_frame_level_taken + kLevelTaken.size()); // jmp
  near.seal();

  for (const auto &lookup : kLookups) {
    auto *const code = guest::pointer<std::byte>(lookup.check);
    for (const auto load : lookup.loads) {
      if (load != 0) {
        const auto offset =
            guest::offsetTo(longerThan(loaded(code + load)), code + load + kLoadSize);
        guest::writeCode(code + load + 3, std::as_bytes(std::span(&offset, 1)));
      }
    }
    limitAt(lookup.check + lookup.limit, std::byte{kAll});
  }

  // The switch over the level becomes a lookup: lea rcx,[rip+widths]; vmovss xmm3,[rcx+rax*4]; jmp.
  auto *const ratio = guest::pointer<std::byte>(symbols::drs_width_ratio_switch);
  const auto *const widths =
      std::ranges::find(kTables, symbols::drs_size_width_f32_2, &Table::address);
  const auto offset = guest::offsetTo(longerThan(widths), ratio + kLoadSize);
  std::array<std::uint8_t, 14> lookup{0x48, 0x8d, 0x0d, 0,    0,    0,    0,
                                      0xc5, 0xfa, 0x10, 0x1c, 0x81, 0xeb, 0x6d};
  std::memcpy(lookup.data() + 3, &offset, sizeof(offset));
  guest::writeCode(ratio, std::as_bytes(std::span(lookup)));

  // Level 5 is a level now, no longer the mark for all five at once.
  constexpr std::byte kNoLevel{0x7f};
  limitAt(symbols::main_stage_all_levels_test + 2, kNoLevel);
  guest::divert(symbols::post_reduced_store, kReducedPost, reduced_post);
  guest::divert(symbols::world_frame_level_taken, kLevelTaken, level_taken);
  guest::divert(symbols::world_stages_build_next_level, kNextLevel, next_level);
}

std::uint32_t RenderLevels::width(std::int32_t level) noexcept {
  const auto index = static_cast<std::size_t>(level);
  return index < kGame ? guest::pointer<std::uint32_t>(symbols::drs_size_width_u32_1)[index]
                       : kSizes[std::min(index, kAll - 1) - kGame].width;
}

RenderLevels::Tiles RenderLevels::tiles(std::int32_t level) noexcept {
  constexpr std::uint32_t kTile = 16;
  const auto index = static_cast<std::size_t>(level);
  if (index < kGame) {
    return {.x = guest::pointer<std::uint32_t>(symbols::drs_tiles_x_u32)[index],
            .y = guest::pointer<std::uint32_t>(symbols::drs_tiles_y_u32)[index]};
  }
  if (index >= kAll) {
    return {};
  }
  const auto &size = kSizes[index - kGame];
  return {.x = (size.width + kTile - 1) / kTile, .y = (size.height + kTile - 1) / kTile};
}

std::int32_t RenderLevels::fitting(RendererWindow::Size window, bool upscaled) noexcept {
  const auto picture = window.pictureWidth();
  const auto wanted = upscaled ? picture / kUpscale : picture;
  std::int32_t nearest = k1080p;
  const auto distance = [wanted](std::int32_t level) {
    return std::abs(static_cast<float>(width(level)) - wanted);
  };
  for (std::int32_t level = 0; level < static_cast<std::int32_t>(kAll); ++level) {
    if (distance(level) < distance(nearest)) {
      nearest = level;
    }
  }
  return nearest;
}

void *RenderLevels::beginFrame(void *world) noexcept {
  const auto window = RendererWindow::size();
  s_upscale_changed = FrameUpscale::take(window);
  auto level = chosen();
  if (level == kAuto) {
    level = window.width != 0 ? fitting(window, FrameUpscale::next()) : kDynamic;
  }
  if (level != kDynamic) {
    guest::pointer<void(std::int32_t)>(symbols::drs_fixed_level_set)(level);
  }
  // A change starts the game's own choice again at its lowest level.
  guest::pointer<void(bool)>(symbols::drs_fixed_level_switch_set)(level != kDynamic);
  auto *const result = reinterpret_cast<decltype(&beginFrame)>(s_begin_frame)(world);
  s_upscale_changed = false;
  return result;
}

void *RenderLevels::buildStages(void *world) noexcept {
  auto *const result = reinterpret_cast<decltype(&buildStages)>(s_build_stages)(world);
  const auto &stages = guest::field<Stages>(world, kWorldStages);
  constexpr std::array<const char *, kReduced.size()> kNames{"Main_4K_0", "Main_4K_1", "Main_4K_2"};
  s_full_post_next = true;
  for (std::size_t i = 0; i < kReduced.size(); ++i) {
    // As the game's own loop makes a level's.
    struct Result {
      std::uint32_t code;
      std::array<std::uint32_t, 5> text;
    } made{};
    const auto level = kReduced[i];
    const auto of = [&stages, level](std::size_t kind) {
      return level < kGame ? stages[kind][level] : s_stages[kind][level - kGame];
    };
    guest::pointer<void(Result *, void *, void **, std::uint32_t, std::uint32_t)>(
        symbols::main_stage_create)(&made, *guest::pointer<void *>(symbols::g_gfx_allocator),
                                    &s_full_post[i], 0, 0);
    guest::pointer<void(Result *, void *, const char *, std::uint32_t, void *, void *, void *,
                        std::uint64_t)>(symbols::main_stage_init)(
        &made, s_full_post[i], kNames[i], 0, of(kGeometry), of(kExtraGeometry),
        guest::field<void *>(world, kWorldShared), level);
  }
  s_full_post_next = false;
  return result;
}

void *&RenderLevels::mainStage(void *world, std::size_t level) noexcept {
  auto &mains = guest::field<Stages>(world, kWorldStages)[kMain];
  if (FrameUpscale::next()) {
    const bool full = FrameUpscale::fullOutput(width(static_cast<std::int32_t>(level)));
    const auto *const reduced = std::ranges::find(kReduced, level);
    if (full && reduced != kReduced.end()) {
      return s_full_post[static_cast<std::size_t>(reduced - kReduced.begin())];
    }
    // These two differ in the post-processing only.
    if (level == 1 || level == 2) {
      return mains[full ? 2 : 1];
    }
  }
  return level < kGame ? mains[level] : s_stages[kMain][level - kGame];
}

void *RenderLevels::useStages(void *world) noexcept {
  auto &level = guest::field<std::int32_t>(world, kWorldLevel);
  const auto wanted = level;
  const auto from = static_cast<std::size_t>(wanted);
  // The game's arrays end after five levels: an added one stands in for the first meanwhile.
  const auto slot = from < kGame ? from : 0;
  auto &stages = guest::field<Stages>(world, kWorldStages);
  Stages own = stages;
  stages[kMain][slot] = mainStage(world, from);
  if (from >= kGame) {
    for (std::size_t kind = kMain + 1; kind < kKinds; ++kind) {
      stages[kind][slot] = s_stages[kind][from - kGame];
    }
  }
  level = static_cast<std::int32_t>(slot);
  auto *const result = reinterpret_cast<decltype(&useStages)>(s_use_stages)(world);
  level = wanted;
  stages = own;
  guest::field<std::int32_t>(*guest::pointer<void *>(symbols::g_gfx_settings), kSettingsLevel) =
      wanted;
  return result;
}

void *RenderLevels::release(void *world) noexcept {
  auto *const result = reinterpret_cast<decltype(&release)>(s_release)(world);
  if (world != s_world) {
    return result; // another one has its stages here by now
  }
  constexpr std::size_t kRelease = 0x18;
  const auto drop = [](void *&stage) {
    if (auto *const held = std::exchange(stage, nullptr); held != nullptr) {
      guest::callSlot<kRelease>(held);
    }
  };
  for (auto &kind : s_stages) {
    std::ranges::for_each(kind, drop);
  }
  std::ranges::for_each(s_full_post, drop);
  return result;
}

std::int32_t RenderLevels::sceneLevel(void *controller, std::int32_t level) noexcept {
  // The game would hold a fixed level to its own five, and move away from it.
  if (guest::field<bool>(*guest::pointer<void *>(symbols::g_gfx_settings), kSettingsFixed)) {
    return level;
  }
  return reinterpret_cast<decltype(&sceneLevel)>(s_scene_level)(controller, level);
}

} // namespace astrobot
