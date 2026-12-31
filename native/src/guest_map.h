#pragma once

#include <cstdint>

namespace astrobot {

// A node of the game's std::map. Its head is a node as well: the first, the root and the last one,
// marked as the end.
template <typename Key, typename Value> struct MapNode {
  MapNode *left;
  MapNode *parent;
  MapNode *right;
  std::uint8_t color;
  std::uint8_t is_end;
  alignas(Key) alignas(Value) Key key; // the two are a pair
  Value value;

  // Of a map with this head; null when it has no such key.
  [[nodiscard]] static Value *find(MapNode *head, Key key) noexcept {
    auto *found = head;
    for (auto *node = head->parent; node->is_end == 0;) {
      const bool reached = node->key >= key;
      found = reached ? node : found;
      node = reached ? node->left : node->right;
    }
    return found != head && found->key == key ? &found->value : nullptr;
  }

  // The node after this one; the head after the last.
  [[nodiscard]] MapNode *next() noexcept {
    if (right->is_end == 0) {
      auto *node = right;
      while (node->left->is_end == 0) {
        node = node->left;
      }
      return node;
    }
    auto *node = this;
    auto *above = parent;
    while (above->is_end == 0 && node == above->right) {
      node = above;
      above = above->parent;
    }
    return above;
  }
};

} // namespace astrobot
