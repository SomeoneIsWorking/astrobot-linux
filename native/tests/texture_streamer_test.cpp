// What the picture waits for behind the dark: the loader's requests against the game's own code,
// and the wait itself beside the game's own streamer thread, pass by pass.
#include "texture_streamer.h"

#include "guest_imports.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "original_code.h"
#include "recorder.h"
#include "scene_wait.h"

#include <algorithm>
#include <array>
#include <bit>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <semaphore>
#include <set>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using astrobot::SceneWait;
using astrobot::TextureRequests;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Imports;
using astrobot::test::OriginalCode;
using astrobot::test::Outcome;
using astrobot::test::Recorder;
using astrobot::test::value;
namespace symbols = astrobot::guest_symbols;

// Keeps the words below the thread pointer free: the thread's own root object is there. The
// flag of part two pushes the block down by its alignment.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

using Table = std::array<void (*)(), 0x20>;
constexpr std::size_t kSettings = 0x330000;
constexpr std::size_t kStreamer = 0x323d20;

struct Data {
  std::uint64_t size;
  std::uint32_t unused;
  bool coarse;
};
static_assert(offsetof(Data, coarse) == 0xc);

struct Texture {
  const Table *vtable;
  std::byte unused[0x12];
  bool streams;
  bool fixed;
  bool no_wish;
  bool no_release;
  Data *data;
  std::uint32_t number;
  float rating;
  char path[0x20];
  // The test's own.
  Data fine;
  Data low;
  Data empty;
  long users;
};
static_assert(offsetof(Texture, streams) == 0x1a && offsetof(Texture, data) == 0x20);
static_assert(offsetof(Texture, number) == 0x28 && offsetof(Texture, path) == 0x30);

// What a load made, until it is put in place.
struct Loaded {
  const Table *vtable;
  Data *data;
  long users;
};

struct Node {
  Node *next;
  Node *previous;
  std::uint64_t id;
  Texture *texture;
};

struct Loader {
  const Table *vtable;
  std::byte unused[0x8];
  Node *textures;
  std::byte rest[0x300];
};

Table g_loader_table;
Table g_texture_table;
Table g_loaded_table;
Table g_file_table;

// Part one: a request by itself.
namespace request {

// NOLINTNEXTLINE(performance-enum-size): recorded as a word
enum Kind : std::uint64_t {
  Lock,
  Unlock,
  Find,
  Forget,
  Retain,
  Release,
  Open,
  Load,
  Empty,
  Coarse,
  File,
  Kinds
};

struct Game {
  Loader loader;
  Texture texture;
  Loaded loaded;
  const Table *file;
  bool found;
};
Game g_game;

void lock(void *, void *mutex) {
  Recorder::note({Lock, value(mutex)});
}
void unlock(void *, void *mutex) {
  Recorder::note({Unlock, value(mutex)});
}
void *find(void *loader, std::uint64_t id) {
  Recorder::note({Find, value(loader), id});
  return g_game.found ? &g_game.texture : nullptr;
}
void forget(void *drawn, std::uint32_t number) {
  Recorder::note({Forget, value(drawn), number});
}
void retain(void *object) {
  Recorder::note({Retain, value(object)});
}
void release(void *object) {
  Recorder::note({Release, value(object)});
}
std::int32_t error() {
  return Recorder::chance(3) != 0 ? -7 : static_cast<std::int32_t>(Recorder::below(2));
}
void open(std::int32_t *result, void *loader, void **file, const char *path, int a, int b,
          void *c) {
  Recorder::note({Open, value(loader), value(path), static_cast<std::uint64_t>(a),
                  static_cast<std::uint64_t>(b), value(c)});
  *result = error();
  *file = Recorder::chance(3) != 0 ? nullptr : static_cast<void *>(&g_game.file);
}
void load(std::int32_t *result, void *loader, void **loaded, void *file, const char *path,
          std::uint64_t id, const char *name) {
  Recorder::note({Load, value(loader), value(file), value(path), id, Imports::hashed(name)});
  *result = error();
  *loaded = &g_game.loaded;
}
void empty(void *loader, void **loaded, const char *path, std::uint64_t id, const char *name) {
  Recorder::note({Empty, value(loader), value(path), id, Imports::hashed(name)});
  *loaded = &g_game.loaded;
}
void coarse(std::int32_t *result, void *loader, void **loaded, const char *path, std::uint64_t id,
            const char *name) {
  Recorder::note({Coarse, value(loader), value(path), id, Imports::hashed(name)});
  *result = error();
  *loaded = &g_game.loaded;
}
void fileCall(void *file) {
  Recorder::note({File, value(file)});
}

// Uses the made vector as the game's own code left it, and gives it back.
struct Made {
  void *proxy;
  void **first;
  void **last;
  void **end;
};

Outcome run(std::uint64_t seed, bool natively) {
  Recorder::begin(seed);
  Imports::s_allocated = 0;
  std::memset(static_cast<void *>(&g_game), static_cast<int>(Recorder::below(0x80)),
              sizeof(g_game));
  g_game.loader.vtable = &g_loader_table;
  g_game.texture.vtable = &g_texture_table;
  g_game.loaded.vtable = &g_loaded_table;
  g_game.file = &g_file_table;
  g_game.found = Recorder::chance(8) == 0;
  g_game.texture.fixed = Recorder::chance(5) != 0;
  g_game.texture.fine.coarse = Recorder::below(2) != 0;
  g_game.texture.data = Recorder::chance(4) != 0 ? nullptr : &g_game.texture.fine;

  Made made{};
  const auto capacity = Recorder::below(4);
  const auto held = capacity == 0 ? 0 : Recorder::below(capacity + 1);
  if (capacity != 0) {
    constexpr std::uint64_t kAllocate = 0x8ff0028;
    made.first = static_cast<void **>((*pointer<void *(*)(std::size_t)>(kAllocate))(capacity * 16));
    std::memset(static_cast<void *>(made.first), 0x11, capacity * 16);
    made.last = made.first + held * 2;
    made.end = made.first + capacity * 2;
  }
  const std::uint64_t id = Recorder::below(1000);
  using Call = bool(void *, void *, std::uint64_t) noexcept;
  const bool result =
      seed % 2 != 0
          ? (natively ? &TextureRequests::request
                      : pointer<Call>(symbols::texture_request))(&g_game.loader, &made, id)
          : (natively ? &TextureRequests::makeCoarse
                      : pointer<Call>(symbols::texture_make_coarse))(&g_game.loader, &made, id);
  Outcome outcome;
  outcome.events = Recorder::take();
  outcome.allocated = Imports::s_allocated;
  const auto *const game = reinterpret_cast<const std::byte *>(&g_game);
  outcome.bytes.assign(game, game + sizeof(g_game));
  const auto *const list = reinterpret_cast<const std::byte *>(made.first);
  outcome.bytes.insert(outcome.bytes.end(), list,
                       list + (made.last - made.first) * static_cast<long>(sizeof(void *)));
  outcome.bytes.push_back(static_cast<std::byte>(result));
  outcome.bytes.push_back(static_cast<std::byte>(made.end - made.first));
  if (made.first != nullptr) {
    (*pointer<void (*)(void *)>(symbols::g_free))(static_cast<void *>(made.first));
  }
  return outcome;
}

int check() {
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  redirect(symbols::mutex_lock, lock);
  redirect(symbols::mutex_unlock, unlock);
  redirect(symbols::texture_find, find);
  redirect(symbols::texture_use_forget, forget);
  redirect(symbols::texture_load, load);
  g_loader_table[0x68 / 8] = code(empty);
  g_loader_table[0x70 / 8] = code(coarse);
  g_loader_table[0x78 / 8] = code(open);
  for (auto *const table : {&g_texture_table, &g_loaded_table}) {
    (*table)[0x10 / 8] = code(retain);
    (*table)[0x18 / 8] = code(release);
  }
  g_file_table.fill(code(fileCall));

  constexpr std::uint64_t kRuns = 60'000;
  std::set<std::uint64_t> kinds;
  int failed = 0;
  for (std::uint64_t seed = 0; seed < kRuns && failed < 5; ++seed) {
    const auto expected = run(seed, false);
    failed += expected.same(run(seed, true), seed) ? 0 : 1;
    for (const auto &event : expected.events) {
      kinds.insert(event[0]);
    }
  }
  for (std::uint64_t kind = 0; kind < File; ++kind) { // the file is never touched
    if (!kinds.contains(kind)) {
      std::printf("no request made a call of kind %lu\n", kind);
      ++failed;
    }
  }
  return failed;
}

} // namespace request

// Part two: the game's streamer thread and the wait.
namespace way {

constexpr std::uint64_t kFine = 100;
constexpr std::uint64_t kLow = 1;
constexpr int kNever = 1'000'000'000;

// How a texture fails, if it does.
enum class Fault : std::uint8_t { None, NoFile, BadFile, NoCoarse };

struct Scene {
  int textures = 0;
  std::uint64_t memory = 0;
  std::vector<int> drawn_from; // by texture, in frames since the wait began
  std::vector<int> drawn_until;
  std::vector<Fault> faults;
  bool empty_is_coarse = false;
  int alternates = 0;       // one half of the textures and the other, so many frames each
  int loads_until = 0;      // parts of the level
  int paused_from = kNever; // by the game
  int paused_until = kNever;
  bool suspended = false;
  int passes = 1;      // the thread can make in a frame
  int load_frames = 0; // each load takes so long
  bool woken_paused = false;
};

struct World {
  alignas(16) std::byte settings[kSettings];
  alignas(16) std::byte main[0x280];
  alignas(16) std::byte context[0x1000];
  alignas(16) std::byte room[0x10];
  Loader loader;
  std::vector<Texture> textures;
  std::vector<Node> nodes;
  std::vector<int> last_drawn;
  Scene scene;
  std::uint64_t used;
  int frame;
  long loaded;
  long asked;
};
World g_world;

void *streamer() {
  return &g_world.settings[kStreamer];
}
bool isDrawn(std::size_t i) {
  const auto &scene = g_world.scene;
  if (g_world.frame < scene.drawn_from[i] || g_world.frame >= scene.drawn_until[i]) {
    return false;
  }
  return scene.alternates == 0 ||
         static_cast<std::size_t>(g_world.frame / scene.alternates) % 2 == i % 2;
}

// The streamer's thread runs only when it is let go: it stops where it sleeps until a signal, and
// before each pass, since one that wanted something is followed by the next at once.
std::binary_semaphore g_go{0};
std::binary_semaphore g_stops{0};
std::jmp_buf g_end;
thread_local bool t_streams = false;
bool g_sleeps = false;
bool g_signalled = false;
bool g_ends = false;
bool g_loads = false;

void nothing() {
}
void stop(bool sleeps) {
  g_sleeps = sleeps;
  g_stops.release();
  g_go.acquire();
  if (g_ends) {
    std::longjmp(g_end, 1); // NOLINT(cert-err52-cpp): out of the game's endless loop
  }
}
void wait(void *, void *) {
  stop(true);
}
void lock(void *, void *mutex) {
  constexpr std::size_t kMutex = 0x80; // taken before each pass
  if (t_streams && mutex == &field<std::byte>(streamer(), kMutex)) {
    stop(false);
  }
}
void signal(void *, void *) {
  g_signalled = true;
}
// The lock of the list of what has to be loaded, always free.
void exchanged(void *, void *, void *, std::uint32_t *before) {
  *before = 0;
}
std::uint32_t threadNumber() {
  return 1;
}

void *find(void *, std::uint64_t id) {
  return id < g_world.textures.size() ? &g_world.textures[id] : nullptr;
}
struct Use {
  std::uint64_t first;
  std::uint64_t second;
};
Use use(void *, std::uint32_t number) {
  constexpr std::uint64_t kNotDrawn = 0xffff'0000;
  const int last = g_world.last_drawn[number];
  if (last < 0) {
    return {kNotDrawn, 0};
  }
  const auto since = static_cast<std::uint64_t>(std::min(g_world.frame - last, 0xffff));
  const auto distance = std::bit_cast<std::uint32_t>(1.0F + static_cast<float>(number));
  return {since << 32U, (since == 0 ? 1ULL << 32U : 0) | distance};
}
void forget(void *, std::uint32_t) {
}
void retain(Texture *texture) {
  ++texture->users;
}
void release(Texture *texture) {
  --texture->users;
}
void retainLoaded(Loaded *loaded) {
  ++loaded->users;
}
void releaseLoaded(Loaded *loaded) {
  if (--loaded->users == 0) {
    delete loaded;
    --g_world.loaded;
  }
}
void make(void **loaded, Data &data) {
  *loaded = new Loaded{.vtable = &g_loaded_table, .data = &data, .users = 0};
  ++g_world.loaded;
}
void takeTime() {
  g_loads = true;
  for (int i = 0; i < g_world.scene.load_frames; ++i) {
    stop(false);
  }
  g_loads = false;
}
void open(std::int32_t *result, void *, void **file, const char *path, int, int, void *) {
  takeTime();
  auto *const texture =
      reinterpret_cast<Texture *>(const_cast<char *>(path) - offsetof(Texture, path));
  ++g_world.asked;
  const bool fails = g_world.scene.faults[texture->number] == Fault::NoFile;
  *result = fails ? -1 : 0;
  *file = fails ? nullptr : static_cast<void *>(texture);
}
void load(std::int32_t *result, void *, void **loaded, Texture *texture, const char *,
          std::uint64_t, const char *) {
  *result = g_world.scene.faults[texture->number] == Fault::BadFile ? -1 : 0;
  if (*result >= 0) {
    make(loaded, texture->fine);
  }
}
void makeEmpty(void *, void **loaded, const char *, std::uint64_t id, const char *) {
  make(loaded, g_world.textures[id].empty);
}
void loadCoarse(std::int32_t *result, void *, void **loaded, const char *, std::uint64_t id,
                const char *) {
  takeTime();
  ++g_world.asked;
  *result = g_world.scene.faults[id] == Fault::NoCoarse ? -1 : 0;
  if (*result >= 0) {
    make(loaded, g_world.textures[id].low);
  }
}
void put(void *, Loaded *loaded, Texture *texture) {
  if (texture->data != nullptr) {
    g_world.used -= texture->data->size;
  }
  texture->data = loaded->data;
  g_world.used += texture->data->size;
}
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the game's signature
void usage(void *, std::uint64_t *used, std::uint64_t *memory) {
  *used = g_world.used;
  *memory = g_world.scene.memory;
}
bool levelIsLoaded(void *) {
  return g_world.frame >= g_world.scene.loads_until;
}

void stage(const Scene &scene) {
  std::memset(g_world.settings, 0, sizeof(g_world.settings));
  g_world.scene = scene;
  g_world.frame = 0;
  g_world.asked = 0;
  g_world.loader.vtable = &g_loader_table;
  const auto count = static_cast<std::size_t>(scene.textures);
  g_world.textures.assign(count, {});
  g_world.nodes.assign(count + 1, {});
  g_world.last_drawn.assign(count, -1);
  g_world.used = 0;
  g_world.loader.textures = g_world.nodes.data();
  for (std::size_t i = 0; i < count; ++i) {
    auto &texture = g_world.textures[i];
    texture.vtable = &g_texture_table;
    texture.streams = true;
    texture.number = static_cast<std::uint32_t>(i);
    texture.fine = {.size = kFine, .unused = 0, .coarse = false};
    texture.low = {.size = kLow, .unused = 0, .coarse = true};
    texture.empty = {.size = 0, .unused = 0, .coarse = scene.empty_is_coarse};
    // What cannot be made coarse is fine from the start, as after another level.
    texture.data = scene.faults[i] == Fault::NoCoarse ? &texture.fine : &texture.low;
    g_world.used += texture.data->size;
    g_world.nodes[i + 1].id = i;
    g_world.nodes[i + 1].texture = &texture;
  }
  for (std::size_t i = 0; i <= count; ++i) {
    g_world.nodes[i].next = &g_world.nodes[(i + 1) % (count + 1)];
    g_world.nodes[(i + 1) % (count + 1)].previous = &g_world.nodes[i];
  }
  *pointer<void *>(symbols::g_gfx_settings) = g_world.settings;
  field<void *>(g_world.settings, 0x323d10) = &g_world.loader;
  field<void *>(streamer(), 0) = &g_world.loader;
  field<bool>(g_world.settings, 0x308ad1) = scene.suspended;
  // It has been idle for long before the player dies.
  field<bool>(streamer(), 0x134) = true;

  *pointer<void *>(symbols::g_main) = g_world.main;
  field<void *>(g_world.main, 0x0) = g_world.context;
  field<void *>(g_world.main, 0x18) = g_world.room;
}

void draw() {
  for (std::size_t i = 0; i < g_world.textures.size(); ++i) {
    if (isDrawn(i)) {
      g_world.last_drawn[i] = g_world.frame;
    }
  }
}
// The thread's part of a frame: the game signals it once unless it is paused.
void threadRuns() {
  g_signalled |= g_world.scene.woken_paused || field<std::uint32_t>(streamer(), 0x130) == 0;
  for (int passes = 0; passes < g_world.scene.passes;) {
    if (g_sleeps && !g_signalled) {
      return;
    }
    g_signalled &= !g_sleeps;
    g_go.release();
    g_stops.acquire();
    passes += g_sleeps ? 0 : 1;
  }
}

struct End {
  int frames = 0;    // until the picture comes back
  bool ends = false; // at all
  int coarse = 0;    // textures in the picture that are not fine
  int asked = 0;     // textures the streamer asked for
  bool kept = false; // something was not given back
};

End play(const Scene &scene, int most) {
  stage(scene);
  g_ends = false;
  g_signalled = false;
  std::thread thread([] {
    t_streams = true;
    if (setjmp(g_end) == 0) { // NOLINT(cert-err52-cpp)
      pointer<void(void *)>(symbols::texture_streamer_thread)(streamer());
    }
  });
  g_stops.acquire();

  SceneWait wait;
  wait.start();
  End end;
  for (; g_world.frame < most && !end.ends; ++g_world.frame) {
    if (g_world.frame == scene.paused_from) {
      pointer<void()>(symbols::texture_streamer_pause)();
    } else if (g_world.frame == scene.paused_until) {
      pointer<void()>(symbols::texture_streamer_resume)();
    }
    end.ends = wait.isReady();
    if (end.ends) {
      break;
    }
    draw();
    threadRuns();
  }
  wait.leave();
  end.frames = g_world.frame;
  end.asked = static_cast<int>(g_world.asked);
  for (std::size_t i = 0; i < g_world.textures.size(); ++i) {
    end.coarse += isDrawn(i) && g_world.textures[i].data->coarse ? 1 : 0;
  }
  while (g_loads) { // its pass comes to an end
    g_world.scene.load_frames = 0;
    g_go.release();
    g_stops.acquire();
  }
  for (const auto &texture : g_world.textures) {
    end.kept |= texture.users != 0;
  }
  end.kept |= g_world.loaded != 0;
  g_ends = true;
  g_go.release();
  thread.join();
  auto *&made = field<void *>(streamer(), 0x18);
  if (made != nullptr) {
    (*pointer<void (*)(void *)>(symbols::g_free))(made);
  }
  return end;
}

int g_failed = 0;
void check(bool holds, const char *what) {
  if (!holds) {
    std::printf("FAILED: %s\n", what);
    ++g_failed;
  }
}
End told(const char *name, const Scene &scene) {
  constexpr int kMost = 200'000;
  const auto end = play(scene, kMost);
  std::printf("%-46s %s after %d frames, %d asked for, %d of the picture coarse\n", name,
              end.ends ? "ends" : "NEVER ENDS", end.frames, end.asked, end.coarse);
  check(end.ends, name);
  check(!end.kept, "every texture is given back");
  return end;
}

struct Shape {
  int textures;
  int drawn_after;
  std::uint64_t memory;
};
Scene scene(const Shape &shape) {
  Scene scene;
  scene.textures = shape.textures;
  scene.memory = shape.memory;
  const auto size = static_cast<std::size_t>(shape.textures);
  scene.drawn_from.assign(size, shape.drawn_after);
  scene.drawn_until.assign(size, kNever);
  scene.faults.assign(size, Fault::None);
  return scene;
}

void redirect() {
  const auto redirect = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  redirect(symbols::mutex_lock, lock);
  redirect(symbols::mutex_unlock, nothing);
  redirect(symbols::condition_wait, wait);
  redirect(symbols::condition_signal, signal);
  redirect(symbols::texture_find, find);
  redirect(symbols::texture_use_get, use);
  redirect(symbols::texture_use_forget, forget);
  redirect(symbols::texture_load, load);
  redirect(symbols::texture_put, put);
  redirect(symbols::app_context_loaded, levelIsLoaded);
  redirect(0x2a0, exchanged);
  redirect(0x270, nothing);
  redirect(0x280, nothing);
  redirect(0x290, nothing);
  redirect(0x74b6e10, threadNumber);
  g_loader_table[0x10 / 8] = reinterpret_cast<void (*)()>(&TextureRequests::request);
  g_loader_table[0x18 / 8] = reinterpret_cast<void (*)()>(&TextureRequests::makeCoarse);
  g_loader_table[0x28 / 8] = code(usage);
  g_loader_table[0x68 / 8] = code(makeEmpty);
  g_loader_table[0x70 / 8] = code(loadCoarse);
  g_loader_table[0x78 / 8] = code(open);
  g_texture_table[0x10 / 8] = code(retain);
  g_texture_table[0x18 / 8] = code(release);
  g_loaded_table[0x10 / 8] = code(retainLoaded);
  g_loaded_table[0x18 / 8] = code(releaseLoaded);
}

void named() {
  constexpr int kCount = 60;
  constexpr std::uint64_t kAmple = kFine * kCount * 2;
  constexpr int kDrawnAfter = 5;
  const auto plain = scene({kCount, kDrawnAfter, kAmple});
  check(told("a checkpoint whose textures are coarse", plain).coarse == 0,
        "the picture is fine when it comes back");

  told("more in the picture than the pool holds", scene({kCount, kDrawnAfter, kFine * kCount / 2}));

  auto loading = plain;
  loading.loads_until = 300;
  loading.drawn_from.assign(kCount, 300);
  check(told("the level loads for 300 frames", loading).coarse == 0,
        "the picture is fine after a long loading");

  auto slow = plain;
  slow.load_frames = 20;
  check(told("each texture takes 20 frames", slow).coarse == 0,
        "one pass with many loads is waited for");

  auto paused = plain;
  paused.paused_from = 14;
  paused.paused_until = 400;
  paused.drawn_from.assign(kCount, 100);
  const auto after_pause = told("the game pauses the streamer meanwhile", paused);
  check(after_pause.coarse == 0 && after_pause.frames > paused.paused_until,
        "a paused streamer does not count as done");
  paused.woken_paused = true;
  check(told("something wakes it in the pause", paused).frames > paused.paused_until,
        "nor when it is woken");

  for (const int which : {0, kCount / 2, kCount - 1}) {
    auto missing = plain;
    missing.faults[static_cast<std::size_t>(which)] = Fault::NoFile;
    told("one file cannot be opened", missing);
    missing.faults[static_cast<std::size_t>(which)] = Fault::BadFile;
    missing.empty_is_coarse = true;
    told("one file cannot be read", missing);
  }
  check(told("the next way back, with all files", slow).coarse == 0,
        "what failed before does not count again");

  auto full = scene({kCount, kDrawnAfter, kFine * kCount});
  full.faults.assign(kCount, Fault::NoCoarse);
  for (std::size_t i = 0; i < kCount / 2; ++i) {
    full.drawn_until[i] = kDrawnAfter + 1;
  }
  told("a full pool, nothing can be made coarse", full);

  auto moving = plain;
  for (std::size_t i = 0; i < kCount; ++i) {
    moving.drawn_from[i] = kDrawnAfter + static_cast<int>(i) * 7;
  }
  check(told("something new comes every seven frames", moving).coarse == 0,
        "what comes into the picture meanwhile is fine too");

  auto alternating = scene({kCount, kDrawnAfter, kFine * kCount * 6 / 10});
  alternating.alternates = 100;
  told("two halves take turns, one fits the pool", alternating);

  auto suspended = plain;
  suspended.suspended = true;
  told("the streamer is switched off", suspended);
}

void random() {
  constexpr std::uint64_t kRuns = 3'000;
  int longest = 0;
  int fine = 0;
  for (std::uint64_t seed = 0; seed < kRuns && g_failed < 5; ++seed) {
    Recorder::begin(seed);
    const auto below = [](int limit) {
      return static_cast<int>(Recorder::below(static_cast<std::uint64_t>(limit)));
    };
    const int count = 1 + below(40);
    const auto all = static_cast<std::uint64_t>(count) * kFine;
    const bool ample = below(2) == 0;
    auto one = scene({count, 0, ample ? all * 2 : 1 + all * (1 + Recorder::below(15)) / 10});
    const bool sound = below(2) == 0;
    const int loads = below(2) == 0 ? 0 : below(200);
    one.loads_until = loads;
    int last = 0;
    for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
      one.drawn_from[i] = loads + below(10);
      if (!sound && below(4) == 0) {
        one.drawn_from[i] += below(300);
        one.drawn_until[i] = one.drawn_from[i] + 1 + below(300);
      }
      if (!sound && below(6) == 0) {
        one.faults[i] = static_cast<Fault>(1 + below(3));
      }
      last = std::max(last, one.drawn_from[i]);
    }
    one.empty_is_coarse = below(2) == 0;
    one.passes = 1 + below(5);
    one.load_frames = below(3) == 0 ? 1 + below(20) : 0;
    one.woken_paused = below(2) == 0;
    one.alternates = !sound && below(4) == 0 ? 1 + below(120) : 0;
    if (below(3) == 0) {
      one.paused_from = loads + below(100);
      one.paused_until = one.paused_from + 1 + below(200);
      last = std::max(last, one.paused_until);
    }
    // Each pass that is not idle asks for a texture, and none is asked for more than ten times,
    // with less than ten passes in between.
    const int most = last + 400 + count * 2 * 10 * (10 + one.load_frames);
    const auto end = play(one, most);
    if (!end.ends || end.kept || (sound && ample && end.coarse != 0)) {
      std::printf("FAILED: seed %lu, %d textures: %s after %d frames, %d coarse%s\n", seed, count,
                  end.ends ? "ends" : "does not end", end.frames, end.coarse,
                  end.kept ? ", something kept" : "");
      ++g_failed;
    }
    fine += sound && ample ? 1 : 0;
    longest = std::max(longest, end.frames - last);
  }
  std::printf("%lu random ways back end, at most %d frames after the last change; %d of them with "
              "room for all, their picture fine\n",
              kRuns, longest, fine);
}

int check() {
  redirect();
  named();
  random();
  return g_failed;
}

} // namespace way

} // namespace

int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: texture_streamer_test <the installed game's executable>\n");
    return 2;
  }
  if (!astrobot::test::ownRootIsFree()) {
    std::fprintf(stderr, "the words below the thread pointer are not free\n");
    return 2;
  }
  const OriginalCode original(argv[1]);
  Imports::redirect();
  const int failed = request::check() + way::check();
  std::printf("%s\n", failed == 0 ? "texture_streamer: passed" : "texture_streamer: FAILED");
  return failed == 0 ? 0 : 1;
}
