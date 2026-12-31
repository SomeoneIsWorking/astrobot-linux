#pragma once

#include "guest_map.h"

namespace astrobot::test {

// Links nodes[first, end), whose keys rise, into a balanced tree of the game's std::map.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the head stands for a missing child
template <typename Node> Node *linkTree(Node *nodes, int first, int end, Node *head, Node *above) {
  if (first == end) {
    return head;
  }
  const int middle = first + (end - first) / 2;
  auto &node = nodes[middle];
  node.parent = above;
  node.is_end = 0;
  node.left = linkTree(nodes, first, middle, head, &node);
  node.right = linkTree(nodes, middle + 1, end, head, &node);
  return &node;
}

template <typename Node> void linkMap(Node *nodes, int count, Node *head) {
  head->is_end = 1;
  head->left = count > 0 ? nodes : head;
  head->right = count > 0 ? nodes + count - 1 : head;
  head->parent = linkTree(nodes, 0, count, head, head);
}

} // namespace astrobot::test
