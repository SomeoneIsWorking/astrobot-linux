#include "list_recorder.h"

#include "guest_memory.h"
#include "lucent/log.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string_view>
#include <sys/uio.h>
#include <unistd.h>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
using recording::Chunk;

constexpr std::size_t kModelName = 0x10;
struct BoneBinding {
  static constexpr std::size_t first = 0x8, count = 0xa;
};

template <typename T> void append(std::vector<std::byte> &target, const T &value) {
  const auto *const bytes = reinterpret_cast<const std::byte *>(&value);
  target.insert(target.end(), bytes, bytes + sizeof(T));
}

// Reads memory that may be gone: false instead of a fault.
bool readOwn(std::uint64_t address, std::span<std::byte> target) noexcept {
  const iovec local{.iov_base = target.data(), .iov_len = target.size()};
  const iovec remote{.iov_base =
                         reinterpret_cast<void *>(address), // NOLINT(performance-no-int-to-ptr)
                     .iov_len = target.size()};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) ==
         static_cast<ssize_t>(target.size());
}

std::uint64_t address(const void *object) noexcept {
  return reinterpret_cast<std::uint64_t>(object);
}

recording::RecordedItem recorded(const DisplayListItem &item, const PoseSource &source) {
  auto *const material = item.material->material;
  const auto &bounds = source.request->bounds;
  recording::RecordedItem result{};
  result.mesh = address(item.mesh);
  result.bones = address(item.bones);
  std::ranges::copy(item.bone_values, result.bone_values);
  result.model = address(source.request->model);
  result.instance = address(source.request->instance);
  std::copy_n(bounds.center, 3, result.center);
  std::copy_n(bounds.half_size, 3, result.half_size);
  result.share = source.share;
  result.material_key = field<std::int32_t>(material, Material::key);
  result.pass = item.material->pass;
  result.indices = callSlot<MeshSlot::index_count, std::int32_t>(item.mesh);
  if (item.bones != nullptr) {
    result.first_bone = field<std::uint16_t>(item.bones, BoneBinding::first);
    result.bone_count = field<std::uint16_t>(item.bones, BoneBinding::count);
  }
  result.bone_flag = item.bone_flag;
  result.hook_flag = item.hook_flag;
  result.material_merges = callSlot<MaterialSlot::merges, std::uint8_t>(material);
  result.mesh_merges = callSlot<MeshSlot::merges, std::uint8_t>(item.mesh);
  return result;
}

} // namespace

void ListRecorder::arm(std::filesystem::path folder) {
  s_armed = std::make_unique<ListRecorder>(std::move(folder));
}

bool ListRecorder::beginsList(const void *frame) {
  if (!m_file.is_open()) {
    std::error_code error;
    if (!std::filesystem::exists(m_folder / "start", error)) {
      return false;
    }
    m_file.open(m_folder / "lists.bin.part", std::ios::binary);
    m_frame = frame;
    lucent::info("native", "recording display lists");
  }
  if (frame != m_frame) {
    m_frame = frame;
    ++m_frames;
  }
  if (m_frames > kFrames) {
    finish();
    return false;
  }
  return m_frames > 0;
}

void ListRecorder::finish() {
  std::filesystem::remove(m_folder / "start");
  m_file.close();
  const bool failed = m_file.fail();
  m_file.clear();
  m_frames = 0;
  m_named.clear();
  m_palettes.clear();
  if (failed) {
    lucent::error("native", "the display list recording could not be written");
    return;
  }
  std::filesystem::rename(m_folder / "lists.bin.part", m_folder / "lists.bin");
  lucent::info("native", "display lists recorded");
}

void ListRecorder::write(Chunk kind, std::span<const std::byte> payload) {
  const recording::ChunkHeader header{
      .kind = kind, .unused = {}, .frame = m_frames, .size = payload.size()};
  m_file.write(reinterpret_cast<const char *>(&header), sizeof(header));
  m_file.write(reinterpret_cast<const char *>(payload.data()),
               static_cast<std::streamsize>(payload.size()));
}

void ListRecorder::add(const List &list) {
  const std::scoped_lock lock(m_mutex);
  if (!beginsList(list.frame)) {
    return;
  }
  std::vector<std::byte> payload;
  std::uint32_t requests = 0;
  std::vector<std::byte> request_bytes;
  for (const auto *const request : list.requests) {
    if (request->model == nullptr || request->instance == nullptr) {
      continue;
    }
    recording::RecordedRequest record{.model = address(request->model),
                                      .instance = address(request->instance),
                                      .model_bones = Pose::ofModel(request->model),
                                      .instance_bones = {}};
    std::memcpy(record.instance_bones, &field<std::byte>(request->instance, Pose::kInstanceBones),
                sizeof(record.instance_bones));
    append(request_bytes, record);
    ++requests;
    if (m_named.insert(request->model).second) {
      std::vector<std::byte> name;
      append(name, recording::NameHeader{.model = address(request->model)});
      std::byte text[0x80]{};
      if (readOwn(field<std::uint64_t>(request->model, kModelName), text)) {
        auto *const end = std::ranges::find(text, std::byte{0});
        name.insert(name.end(), std::begin(text), end);
      }
      write(Chunk::Name, name);
    }
  }
  append(payload,
         recording::ListHeader{.bucket = list.bucket,
                               .requests = requests,
                               .items = static_cast<std::uint32_t>(list.items.size()),
                               .orthographic = static_cast<std::uint8_t>(list.orthographic),
                               .front_to_back = static_cast<std::uint8_t>(list.front_to_back),
                               .gpu_culled = static_cast<std::uint8_t>(list.gpu_culled),
                               .unused = 0,
                               .view = *list.view,
                               .projection = *list.projection});
  payload.insert(payload.end(), request_bytes.begin(), request_bytes.end());
  for (const auto &item : list.items) {
    append(payload, recorded(item, list.sources[static_cast<std::size_t>(item.data_offset)]));
  }
  write(Chunk::List, payload);
  writePalettes(list);
}

// Every pose an item of the list could be given: those of all instances of its model.
void ListRecorder::writePalettes(const List &list) {
  std::map<const void *, std::size_t> bones; // each skinned model's, as far as its items reach
  for (const auto &item : list.items) {
    if (item.bones != nullptr) {
      const auto &source = list.sources[static_cast<std::size_t>(item.data_offset)];
      auto &most = bones[source.request->model];
      most = std::max(most, std::size_t{field<std::uint16_t>(item.bones, BoneBinding::first)} +
                                field<std::uint16_t>(item.bones, BoneBinding::count));
    }
  }
  for (const auto *const request : list.requests) {
    const auto found = bones.find(request->model);
    const auto pose = Pose::of(*request);
    if (found == bones.end() || pose.bones == 0) {
      continue;
    }
    auto &written = m_palettes[{m_frames, pose.bones}];
    if (written >= found->second) {
      continue;
    }
    written = found->second;
    std::vector<std::byte> payload;
    append(payload, recording::PaletteHeader{.address = pose.bones,
                                             .model = address(request->model),
                                             .instance = address(request->instance)});
    const auto header = payload.size();
    payload.resize(header + found->second * recording::kBoneSize);
    if (!readOwn(pose.bones, std::span(payload).subspan(header))) {
      payload.resize(header);
    }
    write(Chunk::Palette, payload);
  }
}

} // namespace astrobot
