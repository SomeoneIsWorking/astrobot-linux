#include "checkpoint_note.h"

#include "lucent/json.h"
#include "lucent/log.h"
#include "lucent/platform.h"
#include "lucent/text.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <system_error>
#include <utility>

namespace astrobot {
namespace {

using lucent::json::Value;

constexpr std::int64_t kVersion = 1;

template <typename Number>
std::optional<Number> integer(const Value &object, std::string_view name) {
  const auto *const value = object.find(name);
  const auto number = value != nullptr ? value->integer() : std::nullopt;
  if (!number || *number < std::numeric_limits<Number>::min() ||
      *number > std::numeric_limits<Number>::max()) {
    return {};
  }
  return static_cast<Number>(*number);
}

const std::string *text(const Value &object, std::string_view name) {
  const auto *const value = object.find(name);
  return value != nullptr ? value->string() : nullptr;
}

std::optional<CheckpointNote::Record> record(const Value &object) {
  const auto *const kind = text(object, "kind");
  const auto id = integer<std::uint32_t>(object, "id");
  const auto type = integer<std::uint32_t>(object, "type");
  const auto *const content = text(object, "text");
  if (kind == nullptr || kind->size() != 1 || !id || !type || content == nullptr) {
    return {};
  }
  return CheckpointNote::Record{.kind = kind->front(), .id = *id, .type = *type, .text = *content};
}

// Waits until a file or folder is on the drive. One that is gone again needs no waiting.
bool flush(const std::filesystem::path &path) {
  const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (descriptor < 0) {
    return errno == ENOENT;
  }
  const bool flushed = ::fsync(descriptor) == 0;
  ::close(descriptor);
  return flushed;
}

bool flushAll(const std::filesystem::path &folder) {
  std::error_code error;
  bool flushed = flush(folder);
  for (std::filesystem::recursive_directory_iterator one(folder, error), end; !error && one != end;
       one.increment(error)) {
    flushed &= flush(one->path());
  }
  return flushed && !error;
}

} // namespace

std::string CheckpointNote::written() const {
  using lucent::text::json_quote;
  std::string text =
      std::format("{{\n  \"version\": {},\n  \"level\": {},\n  \"marker\": {},\n"
                  "  \"game_mode\": {},\n  \"coins\": {},\n  \"tried\": {},\n  \"place\": [",
                  kVersion, json_quote(level), marker, game_mode, coins, tried);
  for (std::size_t i = 0; i < place.size(); ++i) {
    // The shortest text that reads back as the same number.
    text += std::format("{}{}", i == 0 ? "" : ", ", place[i]);
  }
  text += "],\n  \"records\": [";
  for (std::size_t i = 0; i < records.size(); ++i) {
    const auto &one = records[i];
    text += std::format("{}\n    {{\"kind\": {}, \"id\": {}, \"type\": {}, \"text\": {}}}",
                        i == 0 ? "" : ",", json_quote(std::string(1, one.kind)), one.id, one.type,
                        json_quote(one.text));
  }
  text += "]\n}\n";
  return text;
}

std::optional<CheckpointNote> CheckpointNote::read(std::string_view written) {
  std::string error;
  const auto value = lucent::json::parse(written, error);
  if (!value || integer<std::int64_t>(*value, "version") != kVersion) {
    return {};
  }
  const auto *const level = text(*value, "level");
  const auto marker = integer<std::uint32_t>(*value, "marker");
  const auto game_mode = integer<std::uint32_t>(*value, "game_mode");
  const auto coins = integer<int>(*value, "coins");
  const auto *const tried = value->find("tried");
  const auto *const place = value->find("place");
  const auto *const records = value->find("records");
  if (level == nullptr || level->empty() || !marker || !game_mode || !coins || tried == nullptr ||
      tried->boolean() == nullptr || place == nullptr || place->array() == nullptr ||
      records == nullptr || records->array() == nullptr) {
    return {};
  }
  CheckpointNote note{.level = *level,
                      .marker = *marker,
                      .game_mode = *game_mode,
                      .coins = *coins,
                      .tried = *tried->boolean()};
  const auto &numbers = *place->array();
  if (numbers.size() != note.place.size()) {
    return {};
  }
  for (std::size_t i = 0; i < numbers.size(); ++i) {
    const auto number = numbers[i].real();
    if (!number || !std::isfinite(*number)) {
      return {};
    }
    note.place[i] = static_cast<float>(*number);
  }
  for (const auto &one : *records->array()) {
    auto read = record(one);
    if (!read) {
      return {};
    }
    note.records.push_back(std::move(*read));
  }
  return note;
}

CheckpointNoteFile::CheckpointNoteFile(std::filesystem::path file, std::filesystem::path saves)
    : m_file(std::move(file)), m_saves(std::move(saves)), m_thread([this] {
        work();
      }) {
}

CheckpointNoteFile::~CheckpointNoteFile() {
  {
    const std::scoped_lock lock(m_mutex);
    m_ends = true;
  }
  m_asked.notify_one();
  m_thread.join();
}

std::optional<CheckpointNote> CheckpointNoteFile::last() const {
  std::ifstream stream(m_file);
  if (!stream) {
    return {};
  }
  const std::string text{std::istreambuf_iterator<char>(stream), {}};
  auto note = CheckpointNote::read(text);
  if (!note) {
    lucent::warn("resume", "{} holds no whole note of a checkpoint", m_file.string());
  }
  return note;
}

void CheckpointNoteFile::keep(CheckpointNote note) {
  {
    const std::scoped_lock lock(m_mutex);
    m_next.emplace(std::move(note));
  }
  m_asked.notify_one();
}

bool CheckpointNoteFile::keepNow(const CheckpointNote &note) const {
  std::string error;
  if (!lucent::platform::write_file_atomically(m_file, note.written(), error)) {
    lucent::error("resume", "the checkpoint is not noted: {}", error);
    return false;
  }
  return flush(m_file.parent_path());
}

void CheckpointNoteFile::forget() {
  {
    const std::scoped_lock lock(m_mutex);
    m_next.emplace(std::nullopt);
  }
  m_asked.notify_one();
}

void CheckpointNoteFile::work() {
  std::unique_lock lock(m_mutex);
  for (;;) {
    m_asked.wait(lock, [this] {
      return m_next || m_ends;
    });
    if (!m_next) {
      return;
    }
    const auto note = std::move(*m_next);
    m_next.reset();
    lock.unlock();
    store(note);
    lock.lock();
  }
}

void CheckpointNoteFile::store(const std::optional<CheckpointNote> &note) const {
  if (!note) {
    std::error_code error;
    std::filesystem::remove(m_file, error);
    if (error) {
      lucent::error("resume", "the note of the checkpoint stays: {}", error.message());
    }
    return;
  }
  if (!flushAll(m_saves)) {
    lucent::warn("resume", "the save in {} may not be on the drive yet", m_saves.string());
  }
  if (!keepNow(*note)) {
    return;
  }
  lucent::info("resume", "checkpoint noted: {} at ({:.3f}, {:.3f}, {:.3f}), {} coins, {} records",
               note->level, note->place[12], note->place[13], note->place[14], note->coins,
               note->records.size());
}

} // namespace astrobot
