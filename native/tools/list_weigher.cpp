#include "list_weigher.h"

#include "guest_memory.h"
#include "scenery.h"
#include "shared_materials.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <tuple>

namespace astrobot::recording {
namespace {

using guest::field;

std::uint8_t merges(Stub *self) {
  return self->merges;
}
std::int32_t indices(Stub *self) {
  return self->indices;
}
std::int32_t none(Stub * /*self*/) {
  return 0;
}
void *take(Arena *self, std::size_t size, std::size_t /*alignment*/) {
  return self->blocks.emplace_back(std::make_unique<std::byte[]>(size + 1)).get();
}
template <typename Function> void *slot(Function *function) {
  return reinterpret_cast<void *>(function);
}

using Stubs = std::map<std::pair<std::uint64_t, std::uint8_t>, Stub>;
Stub *stub(Stubs &stubs, void *const *vtable, std::uint64_t key, std::uint8_t merging,
           std::int32_t index_count) {
  return &stubs
              .try_emplace(
                  {key, merging},
                  Stub{.vtable = vtable, .merges = merging, .indices = index_count, .rest = {}})
              .first->second;
}

std::int32_t materialKey(const DisplayListItem &item) {
  return field<std::int32_t>(item.material->material, Material::key);
}

} // namespace

Weigher::Weigher(Changes changes, const std::map<std::uint64_t, std::string> &names,
                 const SceneDepth *depth)
    : m_changes(std::move(changes)), m_names(names), m_depth(depth) {
  m_mesh_slots[MeshSlot::merges / 8] = slot(merges);
  m_mesh_slots[MeshSlot::index_count / 8] = slot(indices);
  m_mesh_slots[MeshSlot::base_vertex / 8] = slot(none);
  m_mesh_slots[MeshSlot::first_index / 8] = slot(none);
  m_material_slots[MaterialSlot::merges / 8] = slot(merges);
  m_arena_slots[0x10 / 8] = slot(take);
}

void Weigher::still() {
  for (auto &item : m_items) {
    auto *const model = m_sources[static_cast<std::size_t>(item.data_offset)].request->model;
    if (item.bones != nullptr && model != nullptr && height(item) < m_changes.trial.still_below &&
        Pose::ofModel(model) != 0) {
      std::ranges::fill(item.bone_values, Pose::ofModel(model));
      item.bone_flag = 0;
    }
  }
}

Weight Weigher::weigh(const RecordedList &recorded, std::vector<Lent> &lent,
                      std::vector<Drawn> &drawn) {
  build(recorded);
  Weight result{.lists = 1, .items = m_items.size(), .neighbours = {}};
  result.skinned = static_cast<std::size_t>(std::ranges::count_if(m_items, [](const auto &item) {
    return item.bones != nullptr;
  }));
  const auto game = groups();
  result.draws = game.size();
  for (std::size_t i = 0; i < game.size(); ++i) {
    result.binds += static_cast<std::size_t>(binds(game, i));
  }
  cut(recorded.header);
  result.kept_draws = groups().size();
  tryOut(recorded);
  if (m_changes.shared_poses) {
    const auto limit = recorded.header.orthographic != 0 ? m_changes.map : m_changes.screen;
    SharedPoses(m_requests, limit).apply(m_items, m_sources, recorded.header.front_to_back != 0);
  }
  if (ListCuts::takesHidden(recorded.header.bucket)) {
    still();
  }
  auto lighter = groups();
  if (m_changes.trial.joined_pieces) {
    joinPieces(lighter);
  }
  result.lighter_draws = lighter.size();
  result.neighbours = compare(lighter);
  for (std::size_t i = 0; i < lighter.size(); ++i) {
    const auto &item = m_items[static_cast<std::size_t>(lighter[i].first_item)];
    const auto &source = m_sources[static_cast<std::size_t>(item.data_offset)];
    float squares = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const float offset = source.bounds.center[axis] - m_camera[axis];
      squares += offset * offset;
    }
    std::vector<const RecordedItem *> items;
    for (const auto &one :
         std::span(m_items).subspan(static_cast<std::size_t>(lighter[i].first_item),
                                    static_cast<std::size_t>(lighter[i].items))) {
      items.push_back(&recorded.items[static_cast<std::size_t>(one.data_offset)]);
    }
    drawn.push_back({.items = std::move(items),
                     .pose = item.bone_values[0],
                     .binds = binds(lighter, i),
                     .height = height(item),
                     .distance = std::sqrt(squares)});
  }
  for (const auto &item : m_items) {
    const auto &from = recorded.items[static_cast<std::size_t>(item.data_offset)];
    if (item.bones != nullptr && item.bone_values[0] != from.bone_values[0]) {
      lent.push_back({.item = &from, .pose = item.bone_values[0]});
    }
  }
  return result;
}

void Weigher::see(const ListHeader &header) {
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
  if (header.bucket == bucketHash("Opaque")) {
    std::copy_n(camera, 3, m_camera);
  }
  m_main_view.see(header.bucket, header.projection, camera);
}

float Weigher::height(const DisplayListItem &item) const {
  return m_main_view.share(m_sources[static_cast<std::size_t>(item.data_offset)].bounds) *
         Trial::kPictureHeight;
}

void Weigher::cut(const ListHeader &header) {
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

bool Weigher::sharesMaterial(const RecordedList &recorded, const DisplayListItem &item) const {
  const auto &trial = m_changes.trial;
  const auto &from = recorded.items[static_cast<std::size_t>(item.data_offset)];
  if (from.material_merges != 1) {
    return false;
  }
  if (height(item) < trial.one_material_below) {
    return true;
  }
  ListChoices choices;
  choices.joined_grass = trial.joined_grass;
  choices.far_materials = trial.far_materials_below > 0;
  const auto rules = SharedMaterials::Rules::of(choices, recorded.header.bucket);
  if (rules.grass || !rules.far) {
    return rules.grass;
  }
  const auto name = m_names.find(from.model);
  return height(item) < trial.far_materials_below && name != m_names.end() &&
         Scenery::has(std::string_view(name->second));
}

void Weigher::tryOut(const RecordedList &recorded) {
  const auto &trial = m_changes.trial;
  const auto recordedAs = [&recorded](const DisplayListItem &item) -> const RecordedItem & {
    return recorded.items[static_cast<std::size_t>(item.data_offset)];
  };
  std::erase_if(m_items, [&](const DisplayListItem &item) {
    const auto name = m_names.find(recordedAs(item).model);
    return name != m_names.end() && trial.leaves_out.contains(name->second);
  });
  if (!ListCuts::takesHidden(recorded.header.bucket)) {
    return;
  }
  const bool solid = recorded.header.bucket == bucketHash("Opaque") ||
                     recorded.header.bucket == bucketHash("Opaque2");
  std::erase_if(m_items, [&](const DisplayListItem &item) {
    const auto name = m_names.find(recordedAs(item).model);
    return height(item) < trial.leaves_out_below ||
           (solid && height(item) < trial.tiny_models_below && name != m_names.end() &&
            Scenery::has(std::string_view(name->second)));
  });
  // Where the first item with the material is: the game sorts by the material an item got.
  struct Shared {
    MaterialReference *material;
    std::size_t place;
  };
  std::map<std::tuple<void *, std::int32_t, std::uint8_t>, Shared> shared;
  std::vector<std::pair<std::size_t, DisplayListItem>> placed;
  for (std::size_t i = 0; i < m_items.size(); ++i) {
    auto &item = m_items[i];
    auto place = i;
    if (sharesMaterial(recorded, item)) {
      const auto &first =
          shared.try_emplace({item.mesh, item.material->pass, item.hook_flag}, item.material, i)
              .first->second;
      item.material = first.material;
      place = first.place;
    }
    placed.emplace_back(place, item);
  }
  std::ranges::stable_sort(placed, {}, &std::pair<std::size_t, DisplayListItem>::first);
  std::ranges::transform(placed, m_items.begin(), &std::pair<std::size_t, DisplayListItem>::second);
  if (trial.by_material) {
    // Each material, mesh and pose where its first item was.
    using Key = std::tuple<std::int32_t, std::int32_t, std::uint8_t>;
    std::map<Key, std::size_t> materials;
    std::map<std::pair<Key, void *>, std::size_t> meshes;
    std::map<std::uint64_t, std::size_t> poses;
    const auto key = [](const DisplayListItem &item) {
      return Key{materialKey(item), item.material->pass, item.hook_flag};
    };
    for (const auto &item : m_items) {
      materials.try_emplace(key(item), materials.size());
      meshes.try_emplace({key(item), item.mesh}, meshes.size());
      poses.try_emplace(item.bone_values[0], poses.size());
    }
    std::ranges::stable_sort(m_items, {}, [&](const DisplayListItem &item) {
      return std::tuple(materials.at(key(item)), meshes.at({key(item), item.mesh}),
                        poses.at(item.bone_values[0]));
    });
  }
}

void Weigher::build(const RecordedList &recorded) {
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

bool Weigher::binds(std::span<const DrawArguments> groups, std::size_t index) const {
  if (index == 0) {
    return true;
  }
  const auto &item = m_items[static_cast<std::size_t>(groups[index].first_item)];
  const auto &before = m_items[static_cast<std::size_t>(groups[index - 1].first_item)];
  return materialKey(before) != materialKey(item) || before.material->pass != item.material->pass ||
         before.hook_flag != item.hook_flag ||
         merges(static_cast<Stub *>(item.material->material)) != 1;
}

Neighbours Weigher::compare(std::span<const DrawArguments> groups) const {
  Neighbours result{.draws = groups.size()};
  for (std::size_t i = 0; i < groups.size(); ++i) {
    if (binds(groups, i)) {
      ++result.first;
      continue;
    }
    const auto &item = m_items[static_cast<std::size_t>(groups[i].first_item)];
    const auto &before = m_items[static_cast<std::size_t>(groups[i - 1].first_item)];
    const bool pose = (before.bones == nullptr && item.bones == nullptr) || samePose(before, item);
    const bool mesh = before.mesh == item.mesh;
    ++(mesh ? (pose ? result.same : result.other_pose)
            : (pose ? result.other_mesh : result.other_both));
  }
  return result;
}

void Weigher::joinPieces(std::vector<DrawArguments> &groups) const {
  const auto rigid = [this](const DrawArguments &group) {
    const auto &item = m_items[static_cast<std::size_t>(group.first_item)];
    return item.bones == nullptr && merges(static_cast<Stub *>(item.mesh)) != 0;
  };
  std::vector<DrawArguments> joined;
  for (std::size_t i = 0; i < groups.size(); ++i) {
    if (i > 0 && !binds(groups, i) && rigid(groups[i]) && rigid(joined.back()) &&
        joined.back().items + groups[i].items <= kMaxInstances) {
      joined.back().items += groups[i].items;
    } else {
      joined.push_back(groups[i]);
    }
  }
  groups = std::move(joined);
}

std::vector<DrawArguments> Weigher::groups() {
  Arena arena{.vtable = m_arena_slots, .blocks = {}};
  DisplayList list{};
  list.items = m_items.data();
  list.count = static_cast<std::int32_t>(m_items.size());
  DisplayListArrayBlock arrays;
  DisplayListArrays::fill(&arrays, &arena, &arena, &list, DisplayListArrays::Wants::culling, 0,
                          nullptr, &m_matrix, &m_matrix, 1);
  return {arrays.arguments, arrays.arguments + list.argument_groups};
}

} // namespace astrobot::recording
