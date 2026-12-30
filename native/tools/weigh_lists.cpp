// Weighs a recording of display lists (list_recorder.h) without the game: runs its items through
// the shipping pose sharing and grouping, and counts and prices the draws of each pass.

#include "display_list_arrays.h"
#include "guest_memory.h"
#include "list_cuts.h"
#include "list_recording.h"
#include "scene_depth.h"
#include "shared_poses.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <vector>

namespace {

using namespace astrobot;            // NOLINT(google-build-using-namespace)
using namespace astrobot::recording; // NOLINT(google-build-using-namespace)
using guest::field;

// Microseconds of the renderer's command processor for a draw, per pass (one hidden run of
// 2026-12-29 on the PC, plan 0003).
struct Price {
  const char *pass;
  double microseconds;
};
enum class Pass : std::uint8_t { GBuffer, Prepass, Shadow, Forward };
constexpr Price kPrices[]{
    {"G-buffer", 12.8}, {"depth prepass", 3.0}, {"sun shadow", 2.6}, {"other", 12.5}};
// A draw saved by joining it to the one before is a cheap one: its part of the pass's mean, from
// the pair of game runs of 2026-12-29.
constexpr double kJoinedShare = 0.6;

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
                                 "ExportGrassColor"};
static_assert(bucketHash("OpaqueGrass") == 0x9dc7dc4c);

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

// Whether the walk draws an item with the one before it, but for its limit of instances.
bool joins(const RecordedItem &previous, const RecordedItem &item) {
  return item.material_merges == 1 && item.mesh_merges != 0 && previous.mesh == item.mesh &&
         previous.material_key == item.material_key && previous.pass == item.pass &&
         previous.hook_flag == item.hook_flag &&
         (item.bones == 0 || (previous.bones == item.bones && item.bone_values[0] != 0 &&
                              std::ranges::equal(previous.bone_values, item.bone_values) &&
                              previous.bone_flag == item.bone_flag));
}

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

// The scene's depth saved beside the recording, seen with the camera that drew the solid objects.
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

// How a draw differs from the one before it in its list, by what the walk binds for it.
struct Neighbours {
  std::size_t draws = 0;
  std::size_t first = 0;      // of its material binding, or of the list
  std::size_t other_mesh = 0; // but the same pose, or none
  std::size_t other_pose = 0; // of the same mesh
  std::size_t other_both = 0;
  std::size_t same = 0; // the draw before was full, or one of the two takes no instances
  void add(const Neighbours &other) {
    draws += other.draws;
    first += other.first;
    other_mesh += other.other_mesh;
    other_pose += other.other_pose;
    other_both += other.other_both;
    same += other.same;
  }
};

struct Weight {
  std::size_t lists = 0;
  std::size_t items = 0;
  std::size_t skinned = 0;
  std::size_t draws = 0;
  std::size_t kept_draws = 0; // after the cuts
  std::size_t lighter_draws = 0;
  Neighbours neighbours; // of the lighter draws
  void add(const Weight &other) {
    neighbours.add(other.neighbours);
    lists += other.lists;
    items += other.items;
    skinned += other.skinned;
    draws += other.draws;
    kept_draws += other.kept_draws;
    lighter_draws += other.lighter_draws;
  }
};

struct Changes {
  bool shared_poses = true;
  ListCuts cuts{.depth_prepass = true, .small_shadows = true};
  float screen = SharedPoses::kScreenShare;
  float map = SharedPoses::kMapShare;
};

struct Lent { // an item drawn in another's pose
  const RecordedItem *item;
  std::uint64_t pose;
};

class Weigher {
public:
  Weigher(const Changes &changes, const std::map<std::uint64_t, std::string> &names,
          const SceneDepth *depth)
      : m_changes(changes), m_names(names), m_depth(depth) {
    m_mesh_slots[MeshSlot::merges / 8] = slot(merges);
    m_mesh_slots[MeshSlot::index_count / 8] = slot(indices);
    m_mesh_slots[MeshSlot::base_vertex / 8] = slot(none);
    m_mesh_slots[MeshSlot::first_index / 8] = slot(none);
    m_material_slots[MaterialSlot::merges / 8] = slot(merges);
    m_arena_slots[0x10 / 8] = slot(take);
  }

  Weight weigh(const RecordedList &recorded, std::vector<Lent> &lent) {
    build(recorded);
    Weight result{.lists = 1, .items = m_items.size(), .neighbours = {}};
    result.skinned = static_cast<std::size_t>(std::ranges::count_if(m_items, [](const auto &item) {
      return item.bones != nullptr;
    }));
    result.draws = groups();
    cut(recorded.header);
    result.kept_draws = groups();
    if (m_changes.shared_poses) {
      const auto limit = recorded.header.orthographic != 0 ? m_changes.map : m_changes.screen;
      SharedPoses(m_requests, limit).apply(m_items, m_sources, recorded.header.front_to_back != 0);
    }
    result.lighter_draws = groups(&result.neighbours);
    for (const auto &item : m_items) {
      const auto &from = recorded.items[static_cast<std::size_t>(item.data_offset)];
      if (item.bones != nullptr && item.bone_values[0] != from.bone_values[0]) {
        lent.push_back({.item = &from, .pose = item.bone_values[0]});
      }
    }
    return result;
  }

  // The player's view is known before the first list is weighed, as it is in the game from the
  // second frame on.
  void see(const ListHeader &header) {
    if (header.orthographic != 0) {
      return;
    }
    float camera[4]{};
    // The view matrix moves the world by minus the camera, then turns it.
    for (std::size_t i = 0; i < 3; ++i) {
      for (std::size_t j = 0; j < 3; ++j) {
        camera[i] -= header.view.rows[3][j] * header.view.rows[i][j];
      }
    }
    m_main_view.see(header.bucket, header.projection, camera);
  }

private:
  void cut(const ListHeader &header) {
    if (m_changes.cuts.leavesOut(header.bucket, header.orthographic != 0)) {
      m_items.clear();
    }
    if (header.orthographic != 0) {
      std::erase_if(m_items, [this](const DisplayListItem &item) {
        return m_changes.cuts.leavesOutShadow(
            m_main_view, m_sources[static_cast<std::size_t>(item.data_offset)].bounds);
      });
    } else if (m_depth != nullptr && ListCuts::takesHidden(header.bucket)) {
      const Sight sight(*m_depth, header.view, header.projection);
      std::erase_if(m_items, [this, &sight](const DisplayListItem &item) {
        return sight.hides(m_sources[static_cast<std::size_t>(item.data_offset)].bounds);
      });
    }
  }

  void build(const RecordedList &recorded) {
    m_request_objects.clear();
    m_requests.clear();
    std::map<std::pair<std::uint64_t, std::uint64_t>, const DrawRequest *> known;
    for (const auto &record : recorded.requests) {
      auto &request = m_request_objects.emplace_back();
      request.model = m_memory.object(record.model, kObject);
      request.instance = m_memory.object(record.instance, kObject);
      field<std::uint64_t>(request.model, kModelBones) = record.model_bones;
      const auto name = m_names.find(record.model);
      field<const char *>(request.model, Pose::kModelName) =
          name != m_names.end() ? name->second.c_str() : nullptr;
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
          {.request = found != known.end() ? found->second : &m_no_request,
           .share = from.share,
           .bounds = {.center = {from.center[0], from.center[1], from.center[2], 1},
                      .half_size = {from.half_size[0], from.half_size[1], from.half_size[2], 0}}});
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

  [[nodiscard]] static Neighbours compare(const DisplayList &list) {
    const auto *const groups =
        reinterpret_cast<const DrawArguments *>( // NOLINT(performance-no-int-to-ptr)
            list.draw_arguments);
    Neighbours result{.draws = static_cast<std::size_t>(list.argument_groups)};
    for (std::int32_t i = 0; i < list.argument_groups; ++i) {
      const auto &item = list.items[groups[i].first_item];
      const auto *const before = i > 0 ? &list.items[groups[i - 1].first_item] : nullptr;
      const auto key = [](const DisplayListItem &of) {
        return field<std::int32_t>(of.material->material, Material::key);
      };
      if (before == nullptr || key(*before) != key(item) ||
          before->material->pass != item.material->pass || before->hook_flag != item.hook_flag ||
          merges(static_cast<Stub *>(item.material->material)) != 1) {
        ++result.first;
        continue;
      }
      const bool pose =
          (before->bones == nullptr && item.bones == nullptr) || samePose(*before, item);
      const bool mesh = before->mesh == item.mesh;
      ++(mesh ? (pose ? result.same : result.other_pose)
              : (pose ? result.other_mesh : result.other_both));
    }
    return result;
  }

  // The draws the shipping code makes of the items.
  std::size_t groups(Neighbours *neighbours = nullptr) {
    Arena arena{.vtable = m_arena_slots, .blocks = {}};
    DisplayList list{};
    list.items = m_items.data();
    list.count = static_cast<std::int32_t>(m_items.size());
    DisplayListArrayBlock arrays;
    DisplayListArrays::fill(&arrays, &arena, &arena, &list, DisplayListArrays::Wants::culling, 0,
                            nullptr, &m_matrix, &m_matrix, 1);
    if (neighbours != nullptr) {
      *neighbours = compare(list);
    }
    return static_cast<std::size_t>(list.argument_groups);
  }

  static constexpr std::size_t kObject = 0x240;
  static constexpr std::size_t kModelBones = 0x198;
  const Changes m_changes;
  const std::map<std::uint64_t, std::string> &m_names;
  const SceneDepth *const m_depth; // null: hidden models stay
  MainView m_main_view;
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

// The models whose parts make the draws of each pass, as the game's lists have them.
void printModels(const Recording &recording, double frames) {
  constexpr std::size_t kShown = 20;
  std::map<Pass, std::map<std::string, std::size_t>> draws;
  for (const auto &list : recording.lists) {
    const RecordedItem *previous = nullptr;
    for (const auto &item : list.items) {
      if (previous == nullptr || !joins(*previous, item)) {
        const auto name = recording.names.find(item.model);
        ++draws[list.pass()][name != recording.names.end() ? name->second : "?"];
      }
      previous = &item;
    }
  }
  for (const auto &[pass, models] : draws) {
    std::vector<std::pair<std::string, std::size_t>> sorted(models.begin(), models.end());
    std::ranges::sort(sorted, std::greater<>(), &std::pair<std::string, std::size_t>::second);
    std::printf("\ndraws per frame by model, %s\n", kPrices[static_cast<std::size_t>(pass)].pass);
    for (const auto &[name, count] : std::span(sorted).first(std::min(kShown, sorted.size()))) {
      std::printf("%8.0f  %s\n", static_cast<double>(count) / frames, name.c_str());
    }
  }
}

struct ScreenPoint { // from the picture's top left, 0 to 1
  float x;
  float y;
};

struct Projected {
  ScreenPoint center;
  float radius; // of the box's largest side, in picture heights
  float depth;
};

std::optional<Projected> project(const ListHeader &header, const RecordedItem &item) {
  const auto transform = [](const float (&point)[4], const Matrix &matrix, float (&result)[4]) {
    for (std::size_t column = 0; column < 4; ++column) {
      result[column] = 0;
      for (std::size_t row = 0; row < 4; ++row) {
        result[column] += point[row] * matrix.rows[row][column];
      }
    }
  };
  const float world[4]{item.center[0], item.center[1], item.center[2], 1};
  float view[4];
  float clip[4];
  transform(world, header.view, view);
  transform(view, header.projection, clip);
  if (!(clip[3] > 0)) {
    return std::nullopt;
  }
  const float side = std::ranges::max(item.half_size);
  return Projected{.center = {.x = (1 + clip[0] / clip[3]) / 2, .y = (1 - clip[1] / clip[3]) / 2},
                   .radius = std::fabs(side * header.projection.rows[1][1] / clip[3]) / 2,
                   .depth = clip[3]};
}

// The models whose boxes cover a point of the picture, the nearest to the camera first.
void printAt(const Recording &recording, ScreenPoint point) {
  constexpr float kAspect = 16.0F / 9.0F;
  struct Hit {
    Projected at;
    std::string name;
    std::string bucket;
    bool skinned;
  };
  std::vector<Hit> hits;
  std::set<std::pair<std::uint64_t, std::string>> known;
  for (const auto &list : recording.lists) {
    if (list.header.orthographic != 0 || list.frame != recording.lists.front().frame) {
      continue;
    }
    const auto bucket = bucketName(list.header.bucket);
    for (const auto &item : list.items) {
      const auto at = project(list.header, item);
      if (!at ||
          std::hypot((at->center.x - point.x) * kAspect, at->center.y - point.y) > at->radius) {
        continue;
      }
      if (known.emplace(item.instance, bucket).second) {
        const auto name = recording.names.find(item.model);
        hits.push_back({.at = *at,
                        .name = name != recording.names.end() ? name->second : "?",
                        .bucket = bucket,
                        .skinned = item.bones != 0});
      }
    }
  }
  std::ranges::sort(hits, {}, [](const Hit &hit) {
    return hit.at.depth;
  });
  std::printf("\nmodels at %.3f %.3f of the picture\n%9s %7s %7s %7s  %-24s %s\n",
              static_cast<double>(point.x), static_cast<double>(point.y), "distance", "x", "y",
              "radius", "bucket", "model");
  for (const auto &hit : hits) {
    std::printf("%9.2f %7.3f %7.3f %7.3f  %-24s %s%s\n", static_cast<double>(hit.at.depth),
                static_cast<double>(hit.at.center.x), static_cast<double>(hit.at.center.y),
                static_cast<double>(hit.at.radius), hit.bucket.c_str(), hit.name.c_str(),
                hit.skinned ? " (skinned)" : "");
  }
}

// The models whose boxes lie wholly behind what was seen.
void printHidden(const Recording &recording, const SceneDepth &depth) {
  std::map<std::string, std::pair<std::size_t, std::size_t>> models; // hidden and all
  for (const auto &list : recording.lists) {
    const Sight sight(depth, list.header.view, list.header.projection);
    if (list.frame != recording.lists.front().frame || list.pass() != Pass::GBuffer) {
      continue;
    }
    for (const auto &item : list.items) {
      const auto name = recording.names.find(item.model);
      auto &[hidden, all] = models[name != recording.names.end() ? name->second : "?"];
      ++all;
      hidden += static_cast<std::size_t>(
          sight.hides({.center = {item.center[0], item.center[1], item.center[2], 1},
                       .half_size = {item.half_size[0], item.half_size[1], item.half_size[2], 0}}));
    }
  }
  std::vector<std::pair<std::string, std::pair<std::size_t, std::size_t>>> sorted(models.begin(),
                                                                                  models.end());
  std::ranges::sort(sorted, std::greater<>(), [](const auto &entry) {
    return entry.second.first;
  });
  std::printf("\nsolid parts hidden, of all, by model\n");
  for (const auto &[name, count] : sorted) {
    if (count.first != 0) {
      std::printf("%7zu %7zu  %s\n", count.first, count.second, name.c_str());
    }
  }
}

struct Report {
  bool poses = false;
  bool buckets = false;
  bool models = false;
  bool hidden = false;
  bool neighbours = false;
  float moved = 0;
  std::optional<ScreenPoint> at;
};

int run(const char *path, const Changes &changes, const Report &report) {
  const Recording recording(path);
  std::set<std::uint32_t> frames;
  std::map<std::pair<Pass, std::string>, Weight> weights;
  std::map<std::uint32_t, std::vector<Lent>> lent;
  std::optional<SceneDepth> depth;
  if (report.hidden) {
    depth =
        readDepth(recording, std::filesystem::path(path).replace_extension(".depth"), report.moved);
  }
  Weigher weigher(changes, recording.names, depth ? &*depth : nullptr);
  for (const auto &list : recording.lists) {
    weigher.see(list.header);
  }
  for (const auto &list : recording.lists) {
    frames.insert(list.frame);
    weights[{list.pass(), bucketName(list.header.bucket)}].add(
        weigher.weigh(list, lent[list.frame]));
  }
  const auto count = static_cast<double>(frames.size());
  std::printf(
      "%zu frames, per frame; prices in microseconds of the command processor\n%-32s %6s %7s "
      "%8s %7s %8s %9s %9s\n",
      frames.size(), "pass", "lists", "items", "skinned", "draws", "lighter", "price", "saved");
  const auto print = [count](const std::string &name, const Weight &weight, double price) {
    const auto left_out = static_cast<double>(weight.draws - weight.kept_draws);
    const auto joined = static_cast<double>(weight.kept_draws - weight.lighter_draws);
    std::printf(
        "%-32s %6.0f %7.0f %8.0f %7.0f %8.0f %9.0f %9.0f\n", name.c_str(),
        static_cast<double>(weight.lists) / count, static_cast<double>(weight.items) / count,
        static_cast<double>(weight.skinned) / count, static_cast<double>(weight.draws) / count,
        static_cast<double>(weight.lighter_draws) / count,
        static_cast<double>(weight.draws) / count * price,
        (left_out + joined * kJoinedShare) / count * price);
  };
  for (const auto pass : {Pass::GBuffer, Pass::Prepass, Pass::Shadow, Pass::Forward}) {
    const auto &price = kPrices[static_cast<std::size_t>(pass)];
    Weight total;
    for (const auto &[key, weight] : weights) {
      if (key.first == pass) {
        total.add(weight);
      }
    }
    print(price.pass, total, price.microseconds);
    for (const auto &[key, weight] : weights) {
      if (report.buckets && key.first == pass && weight.items != 0) {
        print("  " + key.second, weight, price.microseconds);
      }
    }
  }
  if (report.neighbours) {
    std::printf("\nlighter draws per frame against the one before in their list\n%-32s %7s %9s "
                "%10s %10s %10s %7s\n",
                "pass", "draws", "material", "mesh", "pose", "mesh, pose", "same");
    for (const auto pass : {Pass::GBuffer, Pass::Prepass, Pass::Shadow, Pass::Forward}) {
      Neighbours total;
      for (const auto &[key, weight] : weights) {
        if (key.first == pass) {
          total.add(weight.neighbours);
        }
      }
      const auto mean = [count](std::size_t number) {
        return static_cast<double>(number) / count;
      };
      std::printf("%-32s %7.0f %9.0f %10.0f %10.0f %10.0f %7.0f\n",
                  kPrices[static_cast<std::size_t>(pass)].pass, mean(total.draws),
                  mean(total.first), mean(total.other_mesh), mean(total.other_pose),
                  mean(total.other_both), mean(total.same));
    }
  }
  if (report.models) {
    printModels(recording, count);
  }
  if (depth) {
    printHidden(recording, *depth);
  }
  if (report.poses) {
    printPoses(recording, lent);
  }
  if (report.at) {
    printAt(recording, *report.at);
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  constexpr const char *kUsage =
      "usage: weigh_lists RECORDING [--buckets] [--models] [--poses] [--at X Y]\n"
      "                   [--screen-share S] [--map-share S]\n\n"
      "Counts and prices the draws of a display list recording (`ctl record_lists`) as the native\n"
      "pieces make them: the game's, and the lighter ones with shared poses, without the depth\n"
      "prepass and without the shadows of small models.\n\n"
      "  --only CHANGE     of these only `poses`, `prepass` or `shadows`; may be repeated\n"
      "  --buckets         a line for each bucket of a pass\n"
      "  --models          the models that make the most draws of each pass\n"
      "  --neighbours      what each draw changes against the one before it in its list\n"
      "  --hidden          also leaves out the models behind others, by the scene's depth beside "
      "the\n"
      "                    recording (<name>.depth), and lists them\n"
      "  --moved D         with --hidden: the depth is from before the camera moved by D sideways\n"
      "  --at X Y          the models at a point of the picture, 0 to 1 from its top left\n"
      "  --poses           which models take another's pose, and how far it is from their own\n"
      "  --screen-share S  models below this share of the view's height share poses\n"
      "  --map-share S     the same in a shadow map\n";
  try {
    const char *path = nullptr;
    Changes changes;
    Report report;
    bool only = false;
    for (int i = 1; i < argc; ++i) {
      const std::string_view argument = argv[i];
      if (argument == "--help") {
        std::fputs(kUsage, stdout);
        return 0;
      }
      if (argument == "--poses") {
        report.poses = true;
      } else if (argument == "--buckets") {
        report.buckets = true;
      } else if (argument == "--hidden") {
        report.hidden = true;
      } else if (argument == "--neighbours") {
        report.neighbours = true;
      } else if (argument == "--moved" && i + 1 < argc) {
        report.moved = std::stof(argv[++i]);
      } else if (argument == "--models") {
        report.models = true;
      } else if (argument == "--only" && i + 1 < argc) {
        const std::string_view name = argv[++i];
        if (!only) {
          changes.shared_poses = false;
          changes.cuts = {};
          only = true;
        }
        if (name == "poses") {
          changes.shared_poses = true;
        } else if (name == "prepass") {
          changes.cuts.depth_prepass = true;
        } else if (name == "shadows") {
          changes.cuts.small_shadows = true;
        } else {
          throw std::runtime_error("no such change: " + std::string(name));
        }
      } else if (argument == "--at" && i + 2 < argc) {
        const float x = std::stof(argv[++i]);
        report.at = ScreenPoint{.x = x, .y = std::stof(argv[++i])};
      } else if (argument == "--screen-share" && i + 1 < argc) {
        changes.screen = std::stof(argv[++i]);
      } else if (argument == "--map-share" && i + 1 < argc) {
        changes.map = std::stof(argv[++i]);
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
    return run(path, changes, report);
  } catch (const std::exception &error) {
    std::fprintf(stderr, "weigh_lists: %s\n", error.what());
    return 1;
  }
}
