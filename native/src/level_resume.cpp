#include "level_resume.h"

#include "lucent/log.h"
#include "player_save.h"
#include "picture_fade.h"
#include "respawn_manager.h"
#include "running_level.h"

#include <exception>
#include <memory>
#include <utility>

namespace astrobot {
std::atomic<LevelResume *> LevelResume::s_resume{nullptr};

LevelResume::LevelResume(std::filesystem::path file, std::filesystem::path saves)
    : m_file(std::move(file), std::move(saves)) {
}

void LevelResume::start(std::filesystem::path file, std::filesystem::path saves) {
  s_resume = std::unique_ptr<LevelResume>(new LevelResume(std::move(file), std::move(saves)))
                 .release(); // to the end
}

std::optional<std::string> LevelResume::levelAtStart() {
  auto *const resume = s_resume.load();
  return resume != nullptr ? resume->level() : std::nullopt;
}

std::optional<std::string> LevelResume::level() {
  auto note = m_file.last();
  if (!note) {
    return {};
  }
  m_kept = true;
  if (note->tried) {
    lucent::warn("resume",
                 "the last start did not get back to the checkpoint in {}: a normal start",
                 note->level);
    return {};
  }
  void *const save = PlayerSave::first();
  if (save == nullptr) {
    lucent::warn("resume", "no save is loaded: the checkpoint in {} is left alone", note->level);
    return {};
  }
  // The save is written before the note, so it may only be newer.
  const auto playing = PlayerSave::playingLevel(save);
  const auto coins = PlayerSave::coins(save);
  if (playing != note->level || coins < note->coins) {
    lucent::warn("resume",
                 "the checkpoint in {} with {} coins does not belong to the save, which has {} "
                 "with {} coins",
                 note->level, note->coins, playing, coins);
    return {};
  }
  note->tried = true;
  if (!m_file.keepNow(*note)) {
    return {};
  }
  note->tried = false;
  m_note = std::move(*note);
  m_way = Way::Starts;
  lucent::info("resume", "back into {}", m_note.level);
  return m_note.level;
}

void LevelResume::follow(Part part) noexcept {
  auto *const resume = s_resume.load();
  if (resume == nullptr || resume->m_part.exchange(part) == part) {
    return;
  }
  switch (part) {
  case Part::Title:
  case Part::Map:
  case Part::Hub:
  case Part::FinalStage:
    resume->leave();
    break;
  case Part::Level:
    break;
  }
}

void LevelResume::leave() noexcept {
  m_way = Way::None;
  m_scene.leave();
  if (m_kept.exchange(false)) {
    m_file.forget();
  }
}

void LevelResume::checkpoint(void *manager, bool saves) noexcept {
  auto *const resume = s_resume.load();
  if (resume == nullptr || resume->m_part != Part::Level || !RunningLevel::isIn()) {
    return;
  }
  const auto marker = RunningLevel::marker(manager);
  if (const Way way = resume->m_way;
      way == Way::Starts || way == Way::Started || way == Way::Leaves) {
    if (way == Way::Starts) {
      resume->m_way = Way::Started;
    }
    resume->m_start = marker;
    return;
  }
  if (resume->m_way == Way::Back && marker == resume->m_start && marker != resume->m_note.marker) {
    lucent::warn("resume", "the level's start was taken again on the way back");
    return;
  }
  resume->m_way = Way::None; // a new one replaces the one it came back to
  if (!saves) {
    PlayerSave::request();
  }
  resume->keep(manager);
}

void LevelResume::keep(void *manager) noexcept {
  try {
    auto note = RunningLevel::checkpoint(manager);
    m_kept = true;
    m_file.keep(std::move(note));
  } catch (const std::exception &error) {
    lucent::error("resume", "the checkpoint is not noted: {}", error.what());
  }
}

void LevelResume::update(void *manager, float seconds) noexcept {
  auto *const resume = s_resume.load();
  if (resume == nullptr) {
    return;
  }
  if (const Way way = resume->m_way; way == Way::Starts || way == Way::Started) {
    PictureFade::staysDark(); // the level's start, with the flight there, is not where he goes on
  }
  try {
    resume->step(manager, seconds);
  } catch (const std::exception &error) {
    resume->m_way = Way::None;
    lucent::error("resume", "the level goes on from its start: {}", error.what());
  }
}

bool LevelResume::staysDark() noexcept {
  auto *const resume = s_resume.load();
  if (resume == nullptr || resume->m_way != Way::Leaves) {
    return false;
  }
  resume->m_scene.start();
  return true;
}

bool LevelResume::shows() noexcept {
  auto *const resume = s_resume.load();
  return resume == nullptr || resume->m_scene.isReady();
}

void LevelResume::step(void *manager, float seconds) {
  if (!RespawnManager::plays(manager)) {
    return; // the game brings him in or back, however long that takes
  }
  switch (m_way.load()) {
  case Way::None:
  case Way::Starts:
    return;
  case Way::Started:
    if (RunningLevel::goBack(manager, m_note)) {
      m_way = Way::Leaves;
      lucent::info("resume", "on the way to the checkpoint of {}", m_note.level);
    }
    return;
  case Way::Leaves:
    m_way = Way::Back;
    lucent::info("resume", "back at the checkpoint of {} at ({:.3f}, {:.3f}, {:.3f})", m_note.level,
                 m_note.place[12], m_note.place[13], m_note.place[14]);
    return;
  case Way::Back:
    arrive(seconds);
    return;
  }
}

void LevelResume::arrive(float seconds) noexcept {
  constexpr float kPlays = 3;
  m_played += seconds;
  if (m_played < kPlays) {
    return;
  }
  m_way = Way::None;
  try {
    m_file.keep(m_note);
  } catch (const std::exception &error) {
    lucent::error("resume", "the checkpoint is not noted: {}", error.what());
  }
}

} // namespace astrobot
