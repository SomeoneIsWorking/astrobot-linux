#include "recorded_lists.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace astrobot::recording {
namespace {

constexpr const char *kBuckets[]{"Opaque",
                                 "Opaque2",
                                 "OpaqueGrass",
                                 "Sky",
                                 "ZPrepass",
                                 "GrassZPrepass",
                                 "Shadowmap",
                                 "Shadowmap2",
                                 "ShadowmapTransparent",
                                 "OpaqueGrassShadow",
                                 "TransparentGrassShadow",
                                 "Transparent",
                                 "TransparentGrass",
                                 "AlphaToCoverageGrass",
                                 "AlphaToCoverage",
                                 "ExportGrassColor",
                                 "CloudSoftDepth",
                                 "DecalShadow",
                                 "DecalTransparent",
                                 "DecalAfterTransparent",
                                 "DistortionTransparent",
                                 "SkyTransparent",
                                 "TransparentBeforeCapture",
                                 "UnderwaterSurface"};
static_assert(bucketHash("OpaqueGrass") == 0x9dc7dc4c);

} // namespace

std::string bucketName(std::uint32_t hash) {
  for (const auto *const name : kBuckets) {
    if (bucketHash(name) == hash) {
      return name;
    }
  }
  char text[16];
  std::snprintf(text, sizeof(text), "%08x", hash);
  return text;
}

Pass RecordedList::pass() const {
  const auto name = bucketName(header.bucket);
  if (header.orthographic != 0) {
    return Pass::Shadow;
  }
  if (name == "ZPrepass" || name == "GrassZPrepass") {
    return Pass::Prepass;
  }
  return name == "Opaque" || name == "Opaque2" || name == "OpaqueGrass" || name == "Sky"
             ? Pass::GBuffer
             : Pass::Forward;
}

Recording::Recording(const char *path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> data((std::istreambuf_iterator<char>(file)), {});
  if (data.empty()) {
    throw std::runtime_error(std::string("nothing to read in ") + path);
  }
  std::size_t at = 0;
  const auto take = [&data, &at](void *target, std::size_t size) {
    if (size > data.size() - at) {
      throw std::runtime_error("the recording ends inside a chunk");
    }
    std::memcpy(target, data.data() + at, size);
    at += size;
  };
  while (at < data.size()) {
    ChunkHeader chunk{};
    take(&chunk, sizeof(chunk));
    switch (chunk.kind) {
    case Chunk::List: {
      auto &list = lists.emplace_back();
      list.frame = chunk.frame;
      take(&list.header, sizeof(list.header));
      list.requests.resize(list.header.requests);
      list.items.resize(list.header.items);
      take(list.requests.data(), list.requests.size() * sizeof(RecordedRequest));
      take(list.items.data(), list.items.size() * sizeof(RecordedItem));
      break;
    }
    case Chunk::Name: {
      NameHeader header{};
      take(&header, sizeof(header));
      std::string text(chunk.size - sizeof(header), '\0');
      take(text.data(), text.size());
      const std::filesystem::path file(text);
      names[header.model] = file.has_parent_path() ? file.stem().string() : text;
      if (file.has_parent_path()) {
        files[header.model] = std::move(text);
      }
      break;
    }
    case Chunk::Palette: {
      PaletteHeader header{};
      take(&header, sizeof(header));
      Palette palette{.model = header.model, .instance = header.instance, .bones = {}};
      palette.bones.resize((chunk.size - sizeof(header)) / sizeof(float));
      take(palette.bones.data(), palette.bones.size() * sizeof(float));
      auto &known = palettes[{chunk.frame, header.address}];
      if (known.bones.size() <= palette.bones.size()) {
        known = std::move(palette);
      }
      break;
    }
    default:
      throw std::runtime_error("not a display list recording");
    }
  }
}

std::string Recording::name(std::uint64_t model) const {
  const auto known = names.find(model);
  return known != names.end() ? known->second : "?";
}

SceneDepth readDepth(const Recording &recording, const std::filesystem::path &path, float moved) {
  const auto main = std::ranges::find_if(recording.lists, [](const RecordedList &list) {
    return list.header.bucket == bucketHash("Opaque") && list.header.orthographic == 0;
  });
  std::ifstream file(path, std::ios::binary);
  std::uint32_t size[2]{};
  file.read(reinterpret_cast<char *>(size), sizeof(size));
  if (!file || main == recording.lists.end()) {
    throw std::runtime_error("no scene depth in " + path.string());
  }
  std::vector<float> depths(std::size_t{size[0]} * size[1]);
  file.read(reinterpret_cast<char *>(depths.data()),
            static_cast<std::streamsize>(depths.size() * sizeof(float)));
  if (!file) {
    throw std::runtime_error(path.string() + " ends early");
  }
  // As if the camera had moved sideways since.
  auto view = main->header.view;
  view.rows[3][0] += moved;
  const SceneDepth::Picture picture{.width = size[0], .height = size[1]};
  return {picture, SceneDepth::reduce(picture, depths), view, main->header.projection};
}

} // namespace astrobot::recording
