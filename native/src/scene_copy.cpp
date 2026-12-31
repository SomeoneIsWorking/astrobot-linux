#include "scene_copy.h"

#include "guest_containers.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "made_once.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace astrobot {
namespace {

using guest::callSlot;
using guest::field;
using guest::pointer;
namespace symbols = guest_symbols;

template <typename... Args> void callGame(std::uint64_t function, Args... args) noexcept {
  pointer<void(Args...)>(function)(args...);
}

void copyBytes(void *to, std::size_t to_offset, void *from, std::size_t from_offset,
               std::size_t size) noexcept {
  std::memcpy(&field<std::byte>(to, to_offset), &field<std::byte>(from, from_offset), size);
}

// An object that counts its users itself.
struct Counted {
  static constexpr std::size_t kAdd = 0x10;
  static constexpr std::size_t kRelease = 0x18;

  static void assign(void *&place, void *object) noexcept {
    if (object != nullptr) {
      callSlot<kAdd>(object);
    }
    if (place != nullptr) {
      callSlot<kRelease>(place);
    }
    place = object;
  }
};

struct Frame {
  static constexpr std::size_t parameters = 0x120, lists = 0xbf0, references = 0xc00,
                               unknown_c58 = 0xc58;
};
struct Renderer {
  static constexpr std::size_t parameters = 0x1d340, lists = 0x1de10, references = 0x81660,
                               unknown_816b8 = 0x816b8, sun = 0x1d480, sun_changed = 0x60fc4,
                               level = 0x1d570, level_chosen = 0x1d575, level_fixed = 0x1d6e8;
};

// The scene's lists, by where they start.
struct Lists {
  static constexpr std::size_t groups = 0x8, map_20 = 0x20, map_40 = 0x40, effects = 0x60,
                               member_88 = 0x88, member_a8 = 0xa8, member_c8 = 0xc8,
                               member_e8 = 0xe8, vector_128 = 0x128, vector_148 = 0x148,
                               vector_1f8 = 0x1f8, vector_220 = 0x220, shared_240 = 0x240,
                               water = 0x268, vector_290 = 0x290, vector_2b0 = 0x2b0,
                               vector_2d0 = 0x2d0, vector_300 = 0x300, records_348 = 0x348,
                               vector_368 = 0x368, list_3b8 = 0x3b8, member_3c8 = 0x3c8,
                               map_3e8 = 0x3e8, vector_408 = 0x408;
};

struct Group {
  using Records = GuestVector<PlainRecord<0x20>>;

  void *unknown_00;
  Records records;
  std::byte unknown_20[0x18];

  void construct(const Group &other) noexcept {
    unknown_00 = nullptr;
    VectorCopy<PlainRecord<0x20>>::construct(records, other.records);
    std::memcpy(unknown_20, other.unknown_20, sizeof(unknown_20));
  }
  void assign(const Group &other) noexcept {
    VectorCopy<PlainRecord<0x20>>::assign(records, other.records);
    std::memcpy(unknown_20, other.unknown_20, sizeof(unknown_20));
  }
  void destroy() noexcept {
    VectorCopy<PlainRecord<0x20>>::destroy(records);
  }
};
static_assert(sizeof(Group) == 0x38);

// A record with a shared object in its middle and `After` bytes behind that. The game leaves the
// word after the object alone.
template <std::size_t Size, std::size_t Before, std::size_t Object, std::size_t After>
struct SharingRecord {
  static constexpr std::size_t kWord = Object + sizeof(SharedReference);
  static constexpr std::size_t kAfter =
      (kWord + sizeof(std::uint32_t) + 0xf) / 0x10 * 0x10 - (Object % 0x20 == 0 ? 0 : 0x8);

  alignas(8) std::byte bytes[Size];

  SharedReference &object() noexcept {
    return field<SharedReference>(bytes, Object);
  }
  void copyPlain(const SharingRecord &other) noexcept {
    std::memcpy(bytes, other.bytes, Before);
  }
  void construct(const SharingRecord &other) noexcept {
    copyPlain(other);
    object() = {.object = nullptr, .control = nullptr};
    field<std::uint32_t>(bytes, kWord) = 0;
    finish(other);
  }
  void assign(const SharingRecord &other) noexcept {
    copyPlain(other);
    finish(other);
  }
  void destroy() noexcept {
    if (void *const control = object().control; control != nullptr) {
      SharedReference::release(control);
    }
  }

private:
  void finish(const SharingRecord &other) noexcept {
    object().assign(const_cast<SharingRecord &>(other).object());
    std::memcpy(bytes + kAfter, other.bytes + kAfter, After);
  }
};
using Shared240 = SharingRecord<0xc30, 0x9ce, 0x9d0, 0x243>;
using Water = SharingRecord<0xc90, 0xb1e, 0xb20, 0x14d>;
static_assert(Shared240::kAfter == 0x9e8 && Water::kAfter == 0xb40);

struct Record348 {
  alignas(8) std::byte bytes[0xc0];

  void construct(const Record348 &other) noexcept {
    callGame(symbols::scene_record_c0_copy_construct, this, &other);
  }
  void assign(const Record348 &other) noexcept {
    constexpr std::size_t kSecond = 0x20;
    constexpr std::size_t kPlain = 0x40;
    callGame(symbols::scene_record_c0_first_assign, bytes, other.bytes);
    callGame(symbols::scene_record_c0_second_assign, bytes + kSecond, other.bytes + kSecond);
    std::memcpy(bytes + kPlain, other.bytes + kPlain, 0x78);
  }
  void destroy() noexcept {
    callGame(symbols::scene_record_c0_destroy, static_cast<void *>(nullptr), this);
  }
};

template <typename T> void copyVector(void *to, void *from, std::size_t offset) noexcept {
  VectorCopy<T>::assign(field<GuestVector<T>>(to, offset), field<GuestVector<T>>(from, offset));
}

// The game's std::map, as far as copying it goes: its nodes are copied by the game.
struct SceneMap {
  struct Node {
    Node *left, *parent, *right;
    std::uint8_t color, is_end;
  };
  void *unknown_00;
  Node *head;
  std::size_t size;

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  void assign(const SceneMap &other, std::uint64_t free_nodes, std::uint64_t copy_nodes) noexcept {
    callGame(free_nodes, this, head->parent);
    head->parent = head->left = head->right = head;
    size = 0;
    head->parent =
        pointer<Node *(SceneMap *, Node *, Node *)>(copy_nodes)(this, other.head->parent, head);
    size = other.size;
    if (head->parent->is_end != 0) {
      head->left = head->right = head;
      return;
    }
    head->left = head->parent;
    while (head->left->left->is_end == 0) {
      head->left = head->left->left;
    }
    head->right = head->parent;
    while (head->right->right->is_end == 0) {
      head->right = head->right->right;
    }
  }
};

// The game's std::list of 0x40 bytes each.
struct SceneList {
  struct Node {
    Node *next, *previous;
    std::byte value[0x40];
  };
  Node *head;
  std::size_t size;

  void assign(const SceneList &other) noexcept {
    const auto *from = other.head->next;
    auto *to = head->next;
    for (; from != other.head && to != head; from = from->next, to = to->next) {
      std::memcpy(to->value, from->value, sizeof(to->value));
    }
    for (; from != other.head; from = from->next) {
      auto *const node = static_cast<Node *>(ContainerMemory::allocate(sizeof(Node)));
      *node = {.next = head, .previous = head->previous, .value = {}};
      std::memcpy(node->value, from->value, sizeof(node->value));
      node->previous->next = node;
      head->previous = node;
      ++size;
    }
    while (to != head) {
      auto *const next = to->next;
      to->previous->next = next;
      next->previous = to->previous;
      --size;
      ContainerMemory::free(to);
      to = next;
    }
  }
};

// What a frame wants of the graphics chip's resources; three kinds, one list each.
template <std::size_t Kind> struct ResourceReference {
  static constexpr std::size_t kVtableSize = 0x28;

  void *vtable;
  std::uint32_t index;
  std::uint16_t generation;

  void construct(const ResourceReference &other) noexcept {
    vtable = pointer<void>(symbols::vtable_resource_reference_a + Kind * kVtableSize);
    assign(other);
  }
  void assign(const ResourceReference &other) noexcept {
    index = other.index;
    generation = other.generation;
  }
  void destroy() noexcept {
    callSlot<0>(this);
  }
};

template <std::size_t Kind> void takeReferencesOf(void *renderer, void *frame) noexcept {
  using List = GuestVector<ResourceReference<Kind>>;
  constexpr std::size_t kListSize = 0x20;
  VectorCopy<ResourceReference<Kind>>::assign(
      field<List>(renderer, Renderer::references + Kind * kListSize),
      field<List>(frame, Frame::references + Kind * kListSize));
}
template <std::size_t Kind> void emptyReferencesOf(void *frame) noexcept {
  constexpr std::size_t kListSize = 0x20;
  auto &list =
      field<GuestVector<ResourceReference<Kind>>>(frame, Frame::references + Kind * kListSize);
  VectorCopy<ResourceReference<Kind>>::destroyFrom(list.first, list.last);
  list.last = list.first;
}

void constructResolutionController(void *controller) noexcept {
  field<void *>(controller, 0x0) = pointer<void>(symbols::vtable_resolution_controller);
  field<std::uint32_t>(controller, 0x8) = 3;
  field<std::uint32_t>(controller, 0xc) = 3;
  constexpr std::uint32_t kState[]{0, 0, 0, 2, 0};
  std::memcpy(&field<std::byte>(controller, 0x24), kState, sizeof(kState));
  std::memset(&field<std::byte>(controller, 0x37), 0, 4);
}

// The game's object that picks the render level.
constexpr MadeOnce kResolutionController{
    .object = symbols::g_resolution_controller,
    .guard = symbols::g_resolution_controller_made,
    .size = 0x40,
    .construct = 0,
    .destroy = symbols::resolution_controller_destroy,
    .making = 0,
    .handle = symbols::resolution_controller_handle,
    .native = &constructResolutionController,
};

} // namespace

void SceneCopy::takeParameters(void *renderer, void *frame) noexcept {
  void *const to = &field<std::byte>(renderer, Renderer::parameters);
  void *const from = &field<std::byte>(frame, Frame::parameters);
  constexpr std::size_t kSun = Renderer::sun - Renderer::parameters;
  field<std::uint8_t>(renderer, Renderer::sun_changed) =
      field<float>(to, kSun) == field<float>(from, kSun) ? 0 : 1;

  // The rest between these is not the scene's.
  const auto copy = [to, from](std::size_t offset, std::size_t size) {
    copyBytes(to, offset, from, offset, size);
  };
  const auto count = [to, from](std::size_t offset) {
    Counted::assign(field<void *>(to, offset), field<void *>(from, offset));
  };
  copy(0x0, 0x23e);
  copy(0x240, 0x4f0);
  copy(0x730, 1);
  count(0x740);
  count(0x750);
  copy(0x758, 0x130);
  copy(0x890, 0x20);
  count(0x8b8);
  copy(0x8c0, 0x1c0);
  copy(0xa80, 0x50);
  field<std::uint32_t>(renderer, 0x1dadc) = field<std::uint32_t>(renderer, 0x1db34);

  if (field<std::uint8_t>(renderer, Renderer::level_chosen) != 0 &&
      field<std::uint8_t>(renderer, Renderer::level_fixed) == 0) {
    auto &level = field<std::int32_t>(renderer, Renderer::level);
    level = pointer<std::int32_t(void *, std::int32_t)>(symbols::drs_scene_level)(
        kResolutionController.get(), level);
  }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void SceneCopy::takeLists(void *renderer, void *frame) noexcept {
  void *const from = field<void *>(frame, Frame::lists);
  if (from == nullptr) {
    return;
  }
  void *const to = &field<std::byte>(renderer, Renderer::lists);
  const auto copy = [to, from](std::size_t offset, std::size_t size) {
    copyBytes(to, offset, from, offset, size);
  };
  const auto copyMember = [to, from](std::size_t offset, std::uint64_t function) {
    callGame(function, &field<std::byte>(to, offset), &field<std::byte>(from, offset));
  };
  const auto copyMap = [to, from](std::size_t offset, std::uint64_t free_nodes,
                                  std::uint64_t copy_nodes) {
    field<SceneMap>(to, offset).assign(field<SceneMap>(from, offset), free_nodes, copy_nodes);
  };

  copyVector<Group>(to, from, Lists::groups);
  copyMap(Lists::map_20, symbols::scene_map_28_free_nodes, symbols::scene_map_28_copy_nodes);
  copy(0x38, 0x4);
  copyMap(Lists::map_40, symbols::scene_map_48_free_nodes, symbols::scene_map_48_copy_nodes);
  copyVector<PlainRecord<0x30, 0x28>>(to, from, Lists::effects);
  copy(0x78, 0x4);
  copy(0x80, 0x4);
  copyMember(Lists::member_88, symbols::scene_member_88_assign);
  copyMember(Lists::member_a8, symbols::scene_member_88_assign);
  copyMember(Lists::member_c8, symbols::scene_member_c8_assign);
  copyMember(Lists::member_e8, symbols::scene_member_c8_assign);
  copy(0x108, 0x10);
  copyVector<PlainRecord<0x20, 0x14>>(to, from, Lists::vector_128);
  copyVector<PlainRecord<0x70, 0x68>>(to, from, Lists::vector_148);
  copy(0x160, 0x88);
  copyVector<PlainRecord<0x90>>(to, from, Lists::vector_1f8);
  copy(0x210, 0x4);
  copyVector<PlainRecord<0x60>>(to, from, Lists::vector_220);
  copyVector<Shared240>(to, from, Lists::shared_240);
  copy(0x258, 0x4);
  copyVector<Water>(to, from, Lists::water);
  copy(0x280, 0x4);
  copyVector<PlainRecord<0x40, 0x3e>>(to, from, Lists::vector_290);
  copyVector<PlainRecord<0x60, 0x5a>>(to, from, Lists::vector_2b0);
  copyVector<PlainRecord<0x190, 0x18c>>(to, from, Lists::vector_2d0);
  copy(0x2f0, 0x8);
  copyVector<PlainRecord<0x70, 0x63>>(to, from, Lists::vector_300);
  copy(0x320, 0x14);
  copyVector<Record348>(to, from, Lists::records_348);
  copyVector<PlainRecord<0xc0>>(to, from, Lists::vector_368);
  copy(0x380, 0x4);
  copy(0x390, 0x14);
  field<SceneList>(to, Lists::list_3b8).assign(field<SceneList>(from, Lists::list_3b8));
  copyMember(Lists::member_3c8, symbols::scene_member_3c8_assign);
  copyMap(Lists::map_3e8, symbols::scene_map_3f0_free_nodes, symbols::scene_map_3f0_copy_nodes);
  copyVector<PlainRecord<0x10>>(to, from, Lists::vector_408);
  copy(0x420, 0x78);
}

void SceneCopy::takeReferences(void *renderer, void *frame) noexcept {
  takeReferencesOf<0>(renderer, frame);
  takeReferencesOf<1>(renderer, frame);
  takeReferencesOf<2>(renderer, frame);
  copyBytes(renderer, Renderer::unknown_816b8, frame, Frame::unknown_c58, 0x40);
  emptyReferencesOf<0>(frame);
  emptyReferencesOf<1>(frame);
  emptyReferencesOf<2>(frame);
}

} // namespace astrobot
