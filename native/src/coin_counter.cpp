#include "coin_counter.h"

#include "game_main.h"
#include "guest_handle.h"
#include "guest_memory.h"
#include "guest_symbols.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::field;
using guest::pointer;

constexpr int kMost = 99'999;

struct Counter {
  static constexpr std::size_t kSaved = 0x0;
  static constexpr std::size_t kPending = 0x4;
  static constexpr std::size_t kDisplay = 0x10; // a handle
  static constexpr std::size_t kShowsOther = 0x39;
  static constexpr std::size_t kOther = 0x3c;
};

} // namespace

const std::array<Replacement, 1> CoinCounter::s_replacements{{
    {.name = "coins_drop_pending",
     .entry = symbols::coins_drop_pending,
     .size = 0x150,
     .hash = 0xdc5eb3a48fdfba5c,
     .native = reinterpret_cast<void (*)()>(&CoinCounter::dropPending)},
}};

std::span<const Replacement> CoinCounter::replacements() noexcept {
  return s_replacements;
}

void CoinCounter::add(void *counter, int number) noexcept {
  auto &saved = field<int>(counter, Counter::kSaved);
  saved = std::min(saved + number, kMost);
  pointer<void(int, bool)>(symbols::save_set_coins)(saved, true);
}

bool CoinCounter::keepPending() noexcept {
  void *const counter = GameMain::part<GameMain::kCoins>();
  auto &pending = field<int>(counter, Counter::kPending);
  if (pending == 0) {
    return false;
  }
  const int number = pending;
  pending = 0;
  add(counter, number);
  return true;
}

void CoinCounter::keep(int number) noexcept {
  void *const counter = GameMain::part<GameMain::kCoins>();
  auto &pending = field<int>(counter, Counter::kPending);
  if (pending < number) {
    pointer<void(const char *, ...)>(symbols::debug_warn)(
        "CoinCounter::StoreCoins m_numTempCoins (%d) < number (%d). Please let Gameplay Programmer "
        "know.",
        pending, number);
    return;
  }
  pending -= number;
  add(counter, number);
}

void CoinCounter::dropPending(void *counter) noexcept {
  field<int>(counter, Counter::kPending) = 0;
  pointer<void(void *)>(symbols::coins_clear_pending_objects)(counter);

  auto &shown_in_level = *pointer<int>(symbols::g_coins_in_level);
  constexpr std::size_t kUse = 0xe30; // of an app context
  constexpr std::uint32_t kPreloaded = 1;
  const auto preloaded = [] {
    return field<std::uint32_t>(GameMain::part<GameMain::kContext>(), kUse) == kPreloaded;
  };
  if (void *const display = GuestHandle::live(field<GuestHandle *>(counter, Counter::kDisplay))) {
    int number = 0;
    if (preloaded()) {
      number = shown_in_level;
    } else if (field<bool>(counter, Counter::kShowsOther)) {
      number = std::min(field<int>(counter, Counter::kOther), kMost);
    } else {
      number = std::min(
          field<int>(counter, Counter::kPending) + field<int>(counter, Counter::kSaved), kMost);
    }
    pointer<void(void *, int)>(symbols::coins_show)(display, number);
  }
  if (!preloaded()) {
    shown_in_level = field<int>(counter, Counter::kSaved);
  }
}

} // namespace astrobot
