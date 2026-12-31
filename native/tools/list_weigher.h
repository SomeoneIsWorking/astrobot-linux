#pragma once

#include "display_list_arrays.h"
#include "list_cuts.h"
#include "recorded_lists.h"
#include "scene_depth.h"
#include "scenery.h"
#include "shared_poses.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <sys/mman.h>
#include <utility>
#include <vector>

// Runs recorded items through the shipping pose sharing, cuts and grouping, and counts the draws.
namespace astrobot::recording {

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
struct Arena {
  void *const *vtable;
  std::deque<std::unique_ptr<std::byte[]>> blocks;
};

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
  std::size_t binds = 0; // draws of the game that bind another material
  Neighbours neighbours; // of the lighter draws
  void add(const Weight &other) {
    neighbours.add(other.neighbours);
    lists += other.lists;
    items += other.items;
    skinned += other.skinned;
    draws += other.draws;
    kept_draws += other.kept_draws;
    lighter_draws += other.lighter_draws;
    binds += other.binds;
  }
};

// Cuts that are only weighed, of the solid objects' lists (ListCuts::takesHidden). Heights are of
// the picture at kPictureHeight.
struct Trial {
  static constexpr float kPictureHeight = 1080;
  float leaves_out_below = 0;       // models lower than this
  float still_below = 0;            // skinned models lower than this take their model's rest pose
  std::set<std::string> leaves_out; // models of these names, in every list
  float one_material_below = 0;     // lower than this, a mesh is drawn with one material for all
  // As the library's choices do (shared_materials.h), but for materials the recording cannot tell
  // to be unlike.
  bool joined_grass = false;
  float far_materials_below = 0;
  float small_solids_below = 0;
  // Every rigid mesh of a binding; the recording does not tell which lie in the same buffers.
  bool joined_pieces = false;
  bool by_material = false; // equal material, mesh and pose follow each other
};

struct Changes {
  bool shared_poses = true;
  ListCuts cuts{.depth_prepass = true, .small_shadows = true};
  float screen = SharedPoses::kScreenShare;
  float map = SharedPoses::kMapShare;
  Trial trial;
};

struct Lent { // an item drawn in another's pose
  const RecordedItem *item;
  std::uint64_t pose;
};

// One draw of the lighter lists.
struct Drawn {
  std::vector<const RecordedItem *> items;
  std::uint64_t pose;
  bool binds;     // its material, which the draw before it did not have
  float height;   // of the model in the player's view, in pixels
  float distance; // from the player's camera
};

class Weigher {
public:
  Weigher(Changes changes, const recording::Recording &recording, const SceneDepth *depth);

  Weight weigh(const RecordedList &recorded, std::vector<Lent> &lent, std::vector<Drawn> &drawn);

  // The player's view is known before the first list is weighed, as it is in the game from the
  // second frame on.
  void see(const ListHeader &header);

private:
  using Stubs = std::map<std::pair<std::uint64_t, std::uint8_t>, Stub>;

  void build(const RecordedList &recorded);
  void cut(const ListHeader &header);
  void tryOut(const RecordedList &recorded);
  [[nodiscard]] bool is(SceneryOf::Kind kind, const RecordedItem &item) const;
  [[nodiscard]] bool sharesMaterial(const RecordedList &recorded,
                                    const DisplayListItem &item) const;
  void still();
  [[nodiscard]] float height(const DisplayListItem &item) const;
  // The draws the shipping code makes of the items.
  std::vector<DrawArguments> groups();
  // Those a draw of ranges would hold made one.
  void joinPieces(std::vector<DrawArguments> &groups) const;
  [[nodiscard]] Neighbours compare(std::span<const DrawArguments> groups) const;
  [[nodiscard]] bool binds(std::span<const DrawArguments> groups, std::size_t index) const;

  static constexpr std::size_t kObject = 0x240;
  static constexpr std::size_t kModelBones = 0x198;
  const Changes m_changes;
  const recording::Recording &m_recording;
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
  float m_camera[3]{};
};

} // namespace astrobot::recording
