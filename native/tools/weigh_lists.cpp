// Weighs a recording of display lists (list_recorder.h) without the game: runs its items through
// the shipping pose sharing and grouping, and counts and prices the draws of each pass.

#include "list_weigher.h"
#include "recorded_lists.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace astrobot;            // NOLINT(google-build-using-namespace)
using namespace astrobot::recording; // NOLINT(google-build-using-namespace)

// Microseconds of the renderer's command processor for a draw that binds another material than the
// one before it, and for one that does not. From the two Aerial Garden runs of 2026-12-29 on the PC
// (docs/probes.md); only the G-buffer's is split by measurement.
struct Price {
  const char *pass;
  double binds;
  double follows;

  [[nodiscard]] double of(std::size_t draws, std::size_t binding) const {
    return static_cast<double>(binding) * binds + static_cast<double>(draws - binding) * follows;
  }
};
constexpr Price kPrices[]{{.pass = "G-buffer", .binds = 11, .follows = 4},
                          {.pass = "depth prepass", .binds = 4.9, .follows = 4.9},
                          {.pass = "sun shadow", .binds = 2.9, .follows = 2.9},
                          {.pass = "other", .binds = 11, .follows = 4}};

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
      auto &model = models[recording.name(one.item->model)];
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

// A list and the draws the lighter lists make of it.
struct DrawnList {
  const RecordedList *list;
  std::vector<Drawn> draws;
};

// The models that make the draws of each pass in the lighter lists.
void printModels(const Recording &recording, std::span<const DrawnList> lists, double frames) {
  constexpr std::size_t kShown = 40;
  struct Model {
    std::size_t draws = 0;
    std::size_t binds = 0;
    std::size_t items = 0;
    std::set<std::uint64_t> meshes;
    std::set<std::pair<std::int32_t, std::int32_t>> materials;
    std::set<std::uint64_t> instances;
    std::vector<float> heights;
    std::vector<float> distances;
  };
  std::map<Pass, std::map<std::string, Model>> passes;
  for (const auto &[list, draws] : lists) {
    for (const auto &draw : draws) {
      const auto &item = *draw.items.front();
      auto &model = passes[list->pass()][recording.name(item.model)];
      ++model.draws;
      model.binds += static_cast<std::size_t>(draw.binds);
      model.items += draw.items.size();
      model.meshes.insert(item.mesh);
      model.materials.emplace(item.material_key, item.pass);
      for (const auto *const one : draw.items) {
        model.instances.insert(one->instance);
      }
      model.heights.push_back(draw.height);
      model.distances.push_back(draw.distance);
    }
  }
  for (const auto &[pass, models] : passes) {
    std::vector<std::pair<std::string, Model>> sorted(models.begin(), models.end());
    std::ranges::sort(sorted, std::greater<>(), [](const auto &entry) {
      return entry.second.draws;
    });
    std::printf(
        "\nlighter draws per frame by model, %s (heights in pixels at 1080 lines; copies are "
        "of both frames)\n%7s %7s %7s %7s %9s %7s %8s %8s %8s %9s  %s\n",
        kPrices[static_cast<std::size_t>(pass)].pass, "draws", "binds", "items", "meshes",
        "materials", "copies", "lowest", "median", "highest", "distance", "model");
    for (auto &[name, model] : std::span(sorted).first(std::min(kShown, sorted.size()))) {
      std::ranges::sort(model.heights);
      std::ranges::sort(model.distances);
      const auto middle = [](const std::vector<float> &values) {
        return static_cast<double>(values[values.size() / 2]);
      };
      const auto mean = [frames](std::size_t number) {
        return static_cast<double>(number) / frames;
      };
      std::printf("%7.0f %7.0f %7.0f %7zu %9zu %7zu %8.0f %8.0f %8.0f %9.0f  %s\n",
                  mean(model.draws), mean(model.binds), mean(model.items), model.meshes.size(),
                  model.materials.size(), model.instances.size(),
                  static_cast<double>(model.heights.front()), middle(model.heights),
                  static_cast<double>(model.heights.back()), middle(model.distances), name.c_str());
    }
  }
}

// How many draws belong to models below each height.
void printSizes(std::span<const DrawnList> lists, double frames) {
  constexpr float kLimits[]{4,  8,  12, 16,  24,  32,
                            48, 64, 96, 128, 256, std::numeric_limits<float>::max()};
  std::printf(
      "\nlighter draws of the solid objects per frame by the model's height in pixels at 1080 "
      "lines\n%8s %7s %7s %7s\n",
      "below", "draws", "binds", "items");
  for (const auto limit : kLimits) {
    std::size_t count = 0;
    std::size_t binds = 0;
    std::size_t items = 0;
    for (const auto &[list, draws] : lists) {
      for (const auto &draw : draws) {
        if (list->pass() == Pass::GBuffer && draw.height < limit) {
          ++count;
          binds += static_cast<std::size_t>(draw.binds);
          items += draw.items.size();
        }
      }
    }
    std::printf("%8s %7.0f %7.0f %7.0f\n",
                limit < 1e6F ? std::to_string(static_cast<int>(limit)).c_str() : "all",
                static_cast<double>(count) / frames, static_cast<double>(binds) / frames,
                static_cast<double>(items) / frames);
  }
}

// Every item of the lighter lists with the draw it is in, tab separated.
void writeDraws(const Recording &recording, std::span<const DrawnList> lists, const char *path) {
  const std::unique_ptr<std::FILE, int (*)(std::FILE *)> file(std::fopen(path, "w"), std::fclose);
  if (file == nullptr) {
    throw std::runtime_error(std::string("cannot write ") + path);
  }
  std::fputs(
      "frame\tlist\tbucket\tpass\tdraw\tbinds\tmodel\tinstance\tmesh\tmaterial\tmaterial_pass\t"
      "flag\tpose\tindices\theight\tdistance\n",
      file.get());
  for (std::size_t number = 0; number < lists.size(); ++number) {
    const auto &[list, draws] = lists[number];
    for (std::size_t i = 0; i < draws.size(); ++i) {
      for (const auto *const item : draws[i].items) {
        std::fprintf(file.get(),
                     "%u\t%zu\t%s\t%s\t%zu\t%d\t%s\t%llx\t%llx\t%d\t%d\t%d\t%llx\t%d\t%.1f\t%.1f\n",
                     list->frame, number, bucketName(list->header.bucket).c_str(),
                     kPrices[static_cast<std::size_t>(list->pass())].pass, i,
                     static_cast<int>(draws[i].binds), recording.name(item->model).c_str(),
                     static_cast<unsigned long long>(item->instance),
                     static_cast<unsigned long long>(item->mesh), item->material_key, item->pass,
                     item->hook_flag,
                     static_cast<unsigned long long>(item->bones != 0 ? draws[i].pose : 0),
                     item->indices, static_cast<double>(draws[i].height),
                     static_cast<double>(draws[i].distance));
      }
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
        hits.push_back({.at = *at,
                        .name = recording.name(item.model),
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
      auto &[hidden, all] = models[recording.name(item.model)];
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
  bool sizes = false;
  float moved = 0;
  const char *draws = nullptr;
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
  if (recording.files.empty() &&
      (changes.trial.small_solids_below > 0 || changes.trial.far_materials_below > 0)) {
    throw std::runtime_error("the recording is from before it held the models' files: nothing "
                             "tells which are scenery");
  }
  Weigher weigher(changes, recording, depth ? &*depth : nullptr);
  for (const auto &list : recording.lists) {
    weigher.see(list.header);
  }
  std::vector<DrawnList> drawn;
  std::size_t not_drawn = 0;
  for (const auto &list : recording.lists) {
    frames.insert(list.frame);
    if (!list.drawn()) {
      not_drawn += list.items.size();
      continue;
    }
    auto &draws = drawn.emplace_back(DrawnList{.list = &list, .draws = {}}).draws;
    weights[{list.pass(), bucketName(list.header.bucket)}].add(
        weigher.weigh(list, lent[list.frame], draws));
  }
  const auto count = static_cast<double>(frames.size());
  std::printf(
      "%zu frames, per frame; prices in microseconds of the command processor\n%-32s %6s %7s "
      "%8s %7s %7s %8s %7s %9s %9s\n",
      frames.size(), "pass", "lists", "items", "skinned", "draws", "binds", "lighter", "binds",
      "price", "saved");
  const auto print = [count](const std::string &name, const Weight &weight, const Price &price) {
    const auto mean = [count](std::size_t number) {
      return static_cast<double>(number) / count;
    };
    const auto cost = price.of(weight.draws, weight.binds) / count;
    std::printf("%-32s %6.0f %7.0f %8.0f %7.0f %7.0f %8.0f %7.0f %9.0f %9.0f\n", name.c_str(),
                mean(weight.lists), mean(weight.items), mean(weight.skinned), mean(weight.draws),
                mean(weight.binds), mean(weight.lighter_draws), mean(weight.neighbours.first), cost,
                cost - price.of(weight.lighter_draws, weight.neighbours.first) / count);
  };
  for (const auto pass : {Pass::GBuffer, Pass::Prepass, Pass::Shadow, Pass::Forward}) {
    const auto &price = kPrices[static_cast<std::size_t>(pass)];
    Weight total;
    for (const auto &[key, weight] : weights) {
      if (key.first == pass) {
        total.add(weight);
      }
    }
    print(price.pass, total, price);
    for (const auto &[key, weight] : weights) {
      if (report.buckets && key.first == pass && weight.items != 0) {
        print("  " + key.second, weight, price);
      }
    }
  }
  std::printf("%-32s %14.0f items, in no pass\n", "built without a bucket",
              static_cast<double>(not_drawn) / count);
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
    printModels(recording, drawn, count);
  }
  if (report.sizes) {
    printSizes(drawn, count);
  }
  if (report.draws != nullptr) {
    writeDraws(recording, drawn, report.draws);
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
      "  --sizes           the solid objects' draws by the height of their models\n"
      "  --draws FILE      every item of the lighter lists with its draw, tab separated\n"
      "  --poses           which models take another's pose, and how far it is from their own\n"
      "  --screen-share S  models below this share of the view's height share poses\n"
      "  --map-share S     the same in a shadow map\n"
      "Tried on the solid objects' lists, not in the library (heights in pixels at 1080 lines):\n"
      "  --below PIXELS    models lower than this are left out\n"
      "  --still PIXELS    skinned models lower than this take their model's rest pose\n"
      "  --one-material P  models lower than this: one material for all copies of a mesh\n"
      "  --joined-grass    clumps of one grass mesh take one material\n"
      "  --far-materials P the same for copies of scenery lower than this\n"
      "  --small-solids P  scenery that stands alone and is lower than this is left out\n"
      "  --joined-pieces   rigid meshes that follow each other in a binding are one draw, in every "
      "list\n"
      "  --by-material     equal material, mesh and pose follow each other\n"
      "  --without MODEL   leaves a model out of every list; may be repeated\n";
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
      } else if (argument == "--sizes") {
        report.sizes = true;
      } else if (argument == "--joined-pieces") {
        changes.trial.joined_pieces = true;
      } else if (argument == "--by-material") {
        changes.trial.by_material = true;
      } else if (argument == "--draws" && i + 1 < argc) {
        report.draws = argv[++i];
      } else if (argument == "--below" && i + 1 < argc) {
        changes.trial.leaves_out_below = std::stof(argv[++i]);
      } else if (argument == "--still" && i + 1 < argc) {
        changes.trial.still_below = std::stof(argv[++i]);
      } else if (argument == "--one-material" && i + 1 < argc) {
        changes.trial.one_material_below = std::stof(argv[++i]);
      } else if (argument == "--joined-grass") {
        changes.trial.joined_grass = true;
      } else if (argument == "--far-materials" && i + 1 < argc) {
        changes.trial.far_materials_below = std::stof(argv[++i]);
      } else if (argument == "--small-solids" && i + 1 < argc) {
        changes.trial.small_solids_below = std::stof(argv[++i]);
      } else if (argument == "--without" && i + 1 < argc) {
        changes.trial.leaves_out.emplace(argv[++i]);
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