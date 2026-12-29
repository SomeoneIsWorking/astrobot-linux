// Weighs a recording of display lists (list_recorder.h) without the game: runs its items through
// the shipping pose sharing and grouping, and counts and prices the draws of each pass.

#include "display_list_arrays.h"
#include "guest_memory.h"
#include "list_recording.h"
#include "shared_poses.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <vector>

namespace {

using namespace astrobot;            // NOLINT(google-build-using-namespace)
using namespace astrobot::recording; // NOLINT(google-build-using-namespace)
using guest::field;

// Thousands of the renderer's instructions for a draw, per pass (astrobot-linux plan 0011, the
// profile of draw commit).
struct Price {
  const char *pass;
  double instructions;
};
enum class Pass : std::uint8_t { GBuffer, Prepass, Shadow, Forward };
constexpr Price kPrices[]{
    {"G-buffer", 40.1}, {"depth prepass", 22.2}, {"sun shadow", 15.2}, {"other", 50.9}};
// A draw saved by joining it to the one before is a cheap one: 0.55 of the pass's mean, from the
// pair of game runs of 2026-12-29 (plan 0003).
constexpr double kJoinedShare = 0.55;

constexpr std::uint32_t nameHash(std::string_view name) {
  std::uint32_t hash = 0x811c9dc5;
  for (const char letter : name) {
    hash = (hash ^ static_cast<std::uint8_t>(letter)) * 0x01000193;
  }
  return hash;
}
constexpr std::string_view kBuckets[]{"Opaque",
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
                                      "ExportGrassColor"};
static_assert(nameHash("OpaqueGrass") == 0x9dc7dc4c);

std::string bucketName(std::uint32_t hash) {
  for (const auto name : kBuckets) {
    if (nameHash(name) == hash) {
      return std::string(name);
    }
  }
  char text[16];
  std::snprintf(text, sizeof(text), "%08x", hash);
  return text;
}

struct RecordedList {
  std::uint32_t frame;
  ListHeader header;
  std::vector<RecordedRequest> requests;
  std::vector<RecordedItem> items;

  [[nodiscard]] Pass pass() const {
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
};

struct Palette {
  std::uint64_t model;
  std::uint64_t instance;
  std::vector<float> bones;
};

struct Recording {
  std::vector<RecordedList> lists;
  std::map<std::uint64_t, std::string> names;
  std::map<std::pair<std::uint32_t, std::uint64_t>, Palette> palettes; // by frame and address

  explicit Recording(const char *path) {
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
        auto &name = names[header.model];
        name.resize(chunk.size - sizeof(header));
        take(name.data(), name.size());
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
};

// Memory at the addresses the game's objects had: the choice of a pose depends on them.
class Memory {
public:
  void *object(std::uint64_t address, std::size_t size) {
    for (auto page = address / kPage; page <= (address + size - 1) / kPage; ++page) {
      if (m_pages.insert(page).second) {
        auto *const wanted =
            reinterpret_cast<void *>(page * kPage); // NOLINT(performance-no-int-to-ptr)
        if (mmap(wanted, kPage, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != wanted) {
          throw std::runtime_error("an address of the recording is taken in this process");
        }
      }
    }
    return reinterpret_cast<void *>(address); // NOLINT(performance-no-int-to-ptr)
  }

private:
  static constexpr std::uint64_t kPage = 4096;
  std::set<std::uint64_t> m_pages;
};

// Stand-ins that answer as the recorded objects did.
struct Stub {
  void *const *vtable;
  std::uint8_t merges;
  std::int32_t indices;
  std::byte rest[0x60];
};
std::uint8_t merges(Stub *self) {
  return self->merges;
}
std::int32_t indices(Stub *self) {
  return self->indices;
}
std::int32_t none(Stub * /*self*/) {
  return 0;
}
struct Arena {
  void *const *vtable;
  std::deque<std::unique_ptr<std::byte[]>> blocks;
};
void *take(Arena *self, std::size_t size, std::size_t /*alignment*/) {
  return self->blocks.emplace_back(std::make_unique<std::byte[]>(size + 1)).get();
}
template <typename Function> void *slot(Function *function) {
  return reinterpret_cast<void *>(function);
}

struct Weight {
  std::size_t lists = 0;
  std::size_t items = 0;
  std::size_t skinned = 0;
  std::size_t draws = 0;
  std::size_t shared_draws = 0;
  void add(const Weight &other) {
    lists += other.lists;
    items += other.items;
    skinned += other.skinned;
    draws += other.draws;
    shared_draws += other.shared_draws;
  }
};

struct Limits {
  float screen = SharedPoses::kScreenShare;
  float map = SharedPoses::kMapShare;
};

struct Lent { // an item drawn in another's pose
  const RecordedItem *item;
  std::uint64_t pose;
};

class Weigher {
public:
  explicit Weigher(Limits limits) : m_limits(limits) {
    m_mesh_slots[MeshSlot::merges / 8] = slot(merges);
    m_mesh_slots[MeshSlot::index_count / 8] = slot(indices);
    m_mesh_slots[MeshSlot::base_vertex / 8] = slot(none);
    m_mesh_slots[MeshSlot::first_index / 8] = slot(none);
    m_material_slots[MaterialSlot::merges / 8] = slot(merges);
    m_arena_slots[0x10 / 8] = slot(take);
  }

  Weight weigh(const RecordedList &recorded, std::vector<Lent> &lent) {
    build(recorded);
    Weight result{.lists = 1, .items = m_items.size()};
    result.skinned = static_cast<std::size_t>(std::ranges::count_if(m_items, [](const auto &item) {
      return item.bones != nullptr;
    }));
    result.draws = groups();
    const auto limit = recorded.header.orthographic != 0 ? m_limits.map : m_limits.screen;
    SharedPoses(m_requests, limit).apply(m_items, m_sources, recorded.header.front_to_back != 0);
    result.shared_draws = groups();
    for (const auto &item : m_items) {
      const auto &from = recorded.items[static_cast<std::size_t>(item.data_offset)];
      if (item.bones != nullptr && item.bone_values[0] != from.bone_values[0]) {
        lent.push_back({.item = &from, .pose = item.bone_values[0]});
      }
    }
    return result;
  }

private:
  void build(const RecordedList &recorded) {
    m_request_objects.clear();
    m_requests.clear();
    std::map<std::pair<std::uint64_t, std::uint64_t>, const DrawRequest *> known;
    for (const auto &record : recorded.requests) {
      auto &request = m_request_objects.emplace_back();
      request.model = m_memory.object(record.model, kObject);
      request.instance = m_memory.object(record.instance, kObject);
      field<std::uint64_t>(request.model, kModelBones) = record.model_bones;
      std::memcpy(&field<std::byte>(request.instance, Pose::kInstanceBones), record.instance_bones,
                  sizeof(record.instance_bones));
      if (Pose::ofModel(request.model) != record.model_bones) {
        throw std::runtime_error("the model's bones are not where this tool puts them");
      }
      m_requests.push_back(&request);
      known[{record.model, record.instance}] = &request;
    }
    m_items.clear();
    m_sources.clear();
    m_references.clear();
    for (const auto &from : recorded.items) {
      DisplayListItem item{};
      item.mesh = stub(m_meshes, m_mesh_slots, from.mesh, from.mesh_merges, from.indices);
      auto *const material =
          stub(m_materials, m_material_slots, static_cast<std::uint32_t>(from.material_key),
               from.material_merges, 0);
      field<std::int32_t>(material, Material::key) = from.material_key;
      m_references.push_back({.material = material, .binding = nullptr, .pass = from.pass});
      item.material = &m_references.back();
      item.bones = reinterpret_cast<void *>(from.bones); // NOLINT(performance-no-int-to-ptr)
      std::ranges::copy(from.bone_values, item.bone_values);
      item.bone_flag = from.bone_flag;
      item.hook_flag = from.hook_flag;
      item.bounds_index = &m_no_bounds;
      std::ranges::fill(item.matrices, &m_matrix);
      item.data_offset = static_cast<std::int32_t>(m_items.size());
      m_items.push_back(item);
      const auto found = known.find({from.model, from.instance});
      m_sources.push_back(
          {.request = found != known.end() ? found->second : &m_no_request, .share = from.share});
    }
  }

  using Stubs = std::map<std::pair<std::uint64_t, std::uint8_t>, Stub>;
  static Stub *stub(Stubs &stubs, void *const *vtable, std::uint64_t key, std::uint8_t merging,
                    std::int32_t index_count) {
    return &stubs
                .try_emplace(
                    {key, merging},
                    Stub{.vtable = vtable, .merges = merging, .indices = index_count, .rest = {}})
                .first->second;
  }

  // The draws the shipping code makes of the items.
  std::size_t groups() {
    Arena arena{.vtable = m_arena_slots, .blocks = {}};
    DisplayList list{};
    list.items = m_items.data();
    list.count = static_cast<std::int32_t>(m_items.size());
    DisplayListArrayBlock arrays;
    DisplayListArrays::fill(&arrays, &arena, &arena, &list, DisplayListArrays::Wants::culling, 0,
                            nullptr, &m_matrix, &m_matrix, 1);
    return static_cast<std::size_t>(list.argument_groups);
  }

  static constexpr std::size_t kObject = 0x240;
  static constexpr std::size_t kModelBones = 0x198;
  const Limits m_limits;
  void *m_mesh_slots[0x40]{};
  void *m_material_slots[0x40]{};
  void *m_arena_slots[0x40]{};
  Memory m_memory;
  Stubs m_meshes;
  Stubs m_materials;
  std::deque<DrawRequest> m_request_objects;
  std::vector<const DrawRequest *> m_requests;
  std::vector<DisplayListItem> m_items;
  std::vector<PoseSource> m_sources;
  std::deque<MaterialReference> m_references;
  const DrawRequest m_no_request{};
  const Matrix m_matrix{};
  const std::int32_t m_no_bounds = -1;
};

struct PoseDifference {
  float scale = 0;    // the farthest a bone's size is from the item's own, as a factor
  float distance = 0; // the farthest a bone is moved, in the model's units
  bool unreadable = false;
};

PoseDifference difference(const Recording &recording, std::uint32_t frame, const Lent &lent) {
  const auto own = recording.palettes.find({frame, lent.item->bone_values[0]});
  const auto other = recording.palettes.find({frame, lent.pose});
  PoseDifference result;
  constexpr std::size_t kFloats = kBoneSize / sizeof(float);
  const auto last = std::size_t{lent.item->first_bone} + lent.item->bone_count;
  const auto whole = [&](const auto &palette) {
    return palette != recording.palettes.end() && palette->second.bones.size() >= last * kFloats;
  };
  if (!whole(own) || !whole(other)) {
    result.unreadable = true;
    return result;
  }
  for (std::size_t bone = lent.item->first_bone; bone < last; ++bone) {
    const auto *const a = own->second.bones.data() + bone * kFloats;
    const auto *const b = other->second.bones.data() + bone * kFloats;
    const auto size = [](const float *rows) {
      float sum = 0;
      for (const auto i : {0, 1, 2, 4, 5, 6, 8, 9, 10}) {
        sum += rows[i] * rows[i];
      }
      return std::sqrt(sum);
    };
    const float ratio = (size(b) + 1e-6F) / (size(a) + 1e-6F);
    result.scale = std::max({result.scale, ratio, 1 / ratio});
    result.distance =
        std::max(result.distance, std::hypot(a[3] - b[3], a[7] - b[7], a[11] - b[11]));
  }
  return result;
}

void printPoses(const Recording &recording,
                const std::map<std::uint32_t, std::vector<Lent>> &lent) {
  struct Model {
    std::size_t items = 0;
    std::size_t unreadable = 0;
    float scale = 1;
    float distance = 0;
    float share = 0;
  };
  std::map<std::string, Model> models;
  for (const auto &[frame, items] : lent) {
    for (const auto &one : items) {
      const auto name = recording.names.find(one.item->model);
      auto &model = models[name != recording.names.end() ? name->second : "?"];
      const auto found = difference(recording, frame, one);
      ++model.items;
      model.unreadable += static_cast<std::size_t>(found.unreadable);
      model.scale = std::max(model.scale, found.scale);
      model.distance = std::max(model.distance, found.distance);
      model.share = std::max(model.share, one.item->share);
    }
  }
  std::printf("\nmodels drawn in another's pose, over the recording (scale: a bone's size against "
              "the item's own)\n%-46s %7s %10s %10s %9s %7s\n",
              "model", "items", "unreadable", "scale", "distance", "share");
  std::vector<std::pair<std::string, Model>> sorted(models.begin(), models.end());
  std::ranges::sort(sorted, std::greater<>(), [](const auto &entry) {
    return entry.second.scale;
  });
  for (const auto &[name, model] : sorted) {
    std::printf("%-46s %7zu %10zu %10.3g %9.3g %7.3f\n", name.c_str(), model.items,
                model.unreadable, static_cast<double>(model.scale),
                static_cast<double>(model.distance), static_cast<double>(model.share));
  }
}

int run(const char *path, Limits limits, bool poses, bool buckets) {
  const Recording recording(path);
  std::set<std::uint32_t> frames;
  std::map<std::pair<Pass, std::string>, Weight> weights;
  std::map<std::uint32_t, std::vector<Lent>> lent;
  Weigher weigher(limits);
  for (const auto &list : recording.lists) {
    frames.insert(list.frame);
    weights[{list.pass(), bucketName(list.header.bucket)}].add(
        weigher.weigh(list, lent[list.frame]));
  }
  const auto count = static_cast<double>(frames.size());
  std::printf("%zu frames, per frame; prices in thousands of renderer instructions\n%-32s %6s %7s "
              "%8s %7s %8s %9s %9s\n",
              frames.size(), "pass", "lists", "items", "skinned", "draws", "shared", "price",
              "saved");
  const auto print = [count](const std::string &name, const Weight &weight, double price) {
    const auto saved = static_cast<double>(weight.draws - weight.shared_draws);
    std::printf(
        "%-32s %6.0f %7.0f %8.0f %7.0f %8.0f %9.0f %9.0f\n", name.c_str(),
        static_cast<double>(weight.lists) / count, static_cast<double>(weight.items) / count,
        static_cast<double>(weight.skinned) / count, static_cast<double>(weight.draws) / count,
        static_cast<double>(weight.shared_draws) / count,
        static_cast<double>(weight.draws) / count * price, saved / count * price * kJoinedShare);
  };
  for (const auto pass : {Pass::GBuffer, Pass::Prepass, Pass::Shadow, Pass::Forward}) {
    const auto &price = kPrices[static_cast<std::size_t>(pass)];
    Weight total;
    for (const auto &[key, weight] : weights) {
      if (key.first == pass) {
        total.add(weight);
      }
    }
    print(price.pass, total, price.instructions);
    for (const auto &[key, weight] : weights) {
      if (buckets && key.first == pass && weight.items != 0) {
        print("  " + key.second, weight, price.instructions);
      }
    }
  }
  if (poses) {
    printPoses(recording, lent);
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  constexpr const char *kUsage =
      "usage: weigh_lists RECORDING [--poses] [--buckets] [--screen-share S] [--map-share S]\n\n"
      "Counts and prices the draws of a display list recording (`ctl record_lists`) as the native\n"
      "pieces make them, each item in its own pose and with shared poses.\n\n"
      "  --poses           which models take another's pose, and how far it is from their own\n"
      "  --buckets         a line for each bucket of a pass\n"
      "  --screen-share S  models below this share of the view's height share poses\n"
      "  --map-share S     the same in a shadow map\n";
  try {
    const char *path = nullptr;
    Limits limits;
    bool poses = false;
    bool buckets = false;
    for (int i = 1; i < argc; ++i) {
      const std::string_view argument = argv[i];
      if (argument == "--help") {
        std::fputs(kUsage, stdout);
        return 0;
      }
      if (argument == "--poses") {
        poses = true;
      } else if (argument == "--buckets") {
        buckets = true;
      } else if (argument == "--screen-share" && i + 1 < argc) {
        limits.screen = std::stof(argv[++i]);
      } else if (argument == "--map-share" && i + 1 < argc) {
        limits.map = std::stof(argv[++i]);
      } else if (path == nullptr && !argument.starts_with('-')) {
        path = argv[i];
      } else {
        std::fputs(kUsage, stderr);
        return 2;
      }
    }
    if (path == nullptr) {
      std::fputs(kUsage, stderr);
      return 2;
    }
    return run(path, limits, poses, buckets);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "weigh_lists: %s\n", error.what());
    return 1;
  }
}
