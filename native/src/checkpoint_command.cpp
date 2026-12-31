#include "checkpoint_command.h"

#include "guest_handle.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "lucent/log.h"
#include "respawn.h"
#include "respawn_manager.h"
#include "running_level.h"

#include <array>
#include <exception>
#include <fstream>
#include <ios>
#include <memory>
#include <system_error>
#include <utility>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;
using guest::pointer;

} // namespace

std::atomic<CheckpointCommand *> CheckpointCommand::s_command{nullptr};

CheckpointCommand::CheckpointCommand(std::filesystem::path file) : m_file(std::move(file)) {
}

void CheckpointCommand::controlledBy(const std::filesystem::path &folder) {
  s_command = std::unique_ptr<CheckpointCommand>(new CheckpointCommand(folder / "checkpoint"))
                  .release(); // to the end
}

void CheckpointCommand::update(void *manager) noexcept {
  auto *const command = s_command.load();
  if (command == nullptr || !RespawnManager::plays(manager)) {
    return;
  }
  try {
    if (command->m_marker != 0) {
      command->take(manager);
    } else {
      command->go(manager);
    }
  } catch (const std::exception &error) {
    lucent::error("checkpoint", "no way to the checkpoint: {}", error.what());
  }
}

void CheckpointCommand::go(void *manager) {
  std::uint32_t marker = 0;
  if (!(std::ifstream(m_file) >> std::hex >> marker) || !RunningLevel::isIn()) {
    return;
  }
  std::error_code error;
  std::filesystem::remove(m_file, error);
  const GuestHandle *const handle = RunningLevel::object(marker);
  void *const object = GuestHandle::live(handle);
  if (object == nullptr) {
    lucent::warn("checkpoint", "no marker {:#x} in the loaded parts of the level", marker);
    return;
  }
  auto there = RunningLevel::checkpoint(manager);
  there.marker = marker;
  alignas(16) std::array<float, 16> place{};
  pointer<void(void *, void *)>(symbols::marker_place)(&place, object);
  there.place = place;
  if (!RunningLevel::putBack(manager, there)) {
    lucent::warn("checkpoint", "the level cannot take the player to a marker now");
    return;
  }
  m_marker = marker;
  lucent::info("checkpoint", "on the way to {:#x} at ({:.3f}, {:.3f}, {:.3f})", marker, place[12],
               place[13], place[14]);
}

void CheckpointCommand::take(void *manager) noexcept {
  GuestHandle *const handle = RunningLevel::object(std::exchange(m_marker, 0));
  if (GuestHandle::live(handle) != nullptr) {
    Respawn::requestAt(manager, &handle);
  }
}

} // namespace astrobot
