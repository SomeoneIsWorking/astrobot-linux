#include "half_size_effects.h"

#include "display_list_build.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>

namespace astrobot {
namespace {

using guest::field;

struct Entry { // one part of an effect that is to be drawn
  static constexpr std::size_t size = 0xd0, part = 0x60;
};
struct Part {
  static constexpr std::size_t material = 0x28;
};
struct EffectMaterial {
  static constexpr std::size_t stage = 0x5c, decorates = 0x5d; // the second is unused by the game
  static constexpr std::uint8_t half_size = 3;
};

bool leavesOut(std::byte *entry) noexcept {
  auto *const material = field<void *>(field<void *>(entry, Entry::part), Part::material);
  return material != nullptr &&
         field<std::uint8_t>(material, EffectMaterial::stage) == EffectMaterial::half_size &&
         field<std::uint8_t>(material, EffectMaterial::decorates) != 0;
}

} // namespace

const std::array<Replacement, 3> HalfSizeEffects::s_replacements{{
    {.name = "effect_load",
     .entry = guest_symbols::effect_load,
     .size = 0x16f,
     .hash = 0x982b52609d14a124,
     .native = reinterpret_cast<void (*)()>(&HalfSizeEffects::load),
     .original = &s_load,
     .moved = 20},
    {.name = "effect_material_create",
     .entry = guest_symbols::effect_material_create,
     .size = 0x410,
     .hash = 0x7471faac51e5339f,
     .native = reinterpret_cast<void (*)()>(&HalfSizeEffects::createMaterial),
     .original = &s_create_material,
     .moved = 17},
    {.name = "effect_pass_draw",
     .entry = guest_symbols::effect_pass_draw,
     .size = 0x7f2,
     .hash = 0x2c6d0b3aa296812,
     .native = reinterpret_cast<void (*)()>(&HalfSizeEffects::draw),
     .original = &s_draw,
     .moved = 20},
}};

std::span<const Replacement> HalfSizeEffects::replacements() noexcept {
  return s_replacements;
}

bool HalfSizeEffects::decorates(std::string_view file) noexcept {
  constexpr std::string_view kDecorations[]{
      "aerial_garden_fog", "aerial_garden_room_dust", "aerial_garden_wind",
      // What feet, wheels and landings stir up.
      "common_ground_", "common_surface_land_", "enemy_ground_", "ground_grass_", "ground_sand_",
      "ground_snow_", "ground_water_", "wildlife_dolphin_jump", "wildlife_meerkat_dig",
      "wildlife_turtle_water", "wildlife_water_strider",
      // The ship that carries the player, not its weapons.
      "controller_ship_boost_start", "controller_ship_hover_", "controller_ship_jet",
      "controller_ship_title_jet", "controller_ship_wing_", "controller_ship_world_map_jet",
      "speedrun_ice_waterfall", "weather_"};
  const auto name = file.substr(file.rfind('/') + 1); // 0 without a folder
  return std::ranges::any_of(kDecorations, [name](std::string_view beginning) {
    return name.starts_with(beginning);
  });
}

std::uint32_t HalfSizeEffects::load(void *effects, const char *file, void *data, void *size,
                                    void *extra, void *folder) noexcept {
  s_decorates = file != nullptr && decorates(file);
  const auto id =
      reinterpret_cast<decltype(&load)>(s_load)(effects, file, data, size, extra, folder);
  s_decorates = false;
  return id;
}

bool HalfSizeEffects::createMaterial(void *context, void *part) noexcept {
  const bool created =
      reinterpret_cast<decltype(&createMaterial)>(s_create_material)(context, part);
  if (created) {
    field<std::uint8_t>(field<void *>(part, Part::material), EffectMaterial::decorates) =
        static_cast<std::uint8_t>(s_decorates);
  }
  return created;
}

void HalfSizeEffects::draw(void *pass, std::byte *entries, std::int32_t count) noexcept {
  const auto original = reinterpret_cast<decltype(&draw)>(s_draw);
  if (!DisplayListBuild::choices().no_half_size_effects) {
    original(pass, entries, count);
    return;
  }
  const auto at = [entries](std::int32_t index) {
    return entries + static_cast<std::size_t>(index) * Entry::size;
  };
  // The game draws each run of entries that stay.
  for (std::int32_t first = 0; first < count;) {
    auto end = first;
    while (end < count && !leavesOut(at(end))) {
      ++end;
    }
    if (end > first) {
      original(pass, at(first), end - first);
    }
    first = end + 1;
  }
}

} // namespace astrobot
