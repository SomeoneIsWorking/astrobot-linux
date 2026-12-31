// Runs the game's own draw layer and the native one through the same random draws and compares
// every call they make, the registers they write and all memory they leave. Usage: draw_layer_test
// <the installed game executable>

#include "draw_calls.h"
#include "graphics_state.h"
#include "original_code.h"
#include "recorder.h"
#include "register_writer.h"
#include "state_flush.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <random>
#include <vector>

namespace {

using astrobot::DrawBindings;
using astrobot::DrawCalls;
using astrobot::RegisterEntry;
using astrobot::RegisterWriter;
using astrobot::State;
using astrobot::StateFlush;
using astrobot::guest::field;
using astrobot::guest::pointer;
using astrobot::test::code;
using astrobot::test::Event;
using astrobot::test::Object;
using astrobot::test::OriginalCode;
using astrobot::test::Recorder;
using astrobot::test::sameCalls;
using astrobot::test::slot;
using astrobot::test::value;
using astrobot::test::Vtable;
namespace symbols = astrobot::guest_symbols;

constexpr std::uint64_t kStackGuard = 0x8e51418;
constexpr std::uint64_t kMemcpyStub = 0x74bc230;
constexpr std::uint64_t kMemcpySafeStub = 0x74bc0c0;
// The flush sets up these two constants on its first run: the dirty bits of index state and of
// blending, each with its done byte 8 bytes on.
constexpr std::uint64_t kIndexBits = 0xeeb4f18;
constexpr std::uint64_t kBlendBits = 0xeeb4f28;
// The same for the border colours the chip knows.
constexpr std::uint64_t kTransparent = 0xeeb4f38;
constexpr std::uint64_t kBlack = 0xeeb4f50;
constexpr std::uint64_t kWhite = 0xeeb4f70;
constexpr int kBuffers = 8;
constexpr int kMaterials = 6;
constexpr int kRecords = 8;
constexpr int kStages = 6;
constexpr int kTextures = 6;
constexpr int kLayouts = 4;
constexpr int kSurfaces = 5;
constexpr int kLists = 5;  // of slots a stage reads
constexpr int kSlots = 20; // some beyond what the shaders' layouts hold
constexpr std::size_t kArguments = 0x20100;
constexpr std::size_t kArenaWords = 0x1000;
// The register entries the program holds, which it fills in when it starts.
constexpr std::uint64_t kRegisterEntries = 0xe9a6410;
constexpr std::uint64_t kRegisterEntriesEnd = 0xe9a67e0;

// Keeps the words below the thread pointer free: the bones last bound are remembered there.
[[gnu::used]] alignas(64) thread_local std::uint64_t reserved_words[8] = {1};

struct BufferSlot {
  void *buffer;
  std::byte rest[0x78];
};

// What a pipeline's stage reads, and where its shader takes it.
struct Stage {
  std::byte reads[0xb0];
  std::uint8_t slots[kLists][8];
};
struct Shader {
  std::byte object[0x40];
  std::byte draw[0x20];
  std::byte constants[0x30];
  std::byte layout[0x40];
  std::uint16_t numbers[0x10];
  std::uint16_t arguments[3][kSlots];
  std::uint16_t takes_counters;
  std::uint32_t registers[48];
  std::byte descriptors[33 * 16];
  std::uint32_t offsets[33];
};
struct Texture {
  void *vtable;
  std::byte words[2][0x20];
};
// A texture that can be drawn to.
struct Surface {
  void *vtable;
  RegisterEntry registers[17];
};
struct TextureSlot {
  Texture *texture;
  std::byte rest[0x38];
};

struct World {
  std::byte state[0x8e00];
  void *context[1];
  std::byte device[0x200];
  BufferSlot slots[kBuffers];
  std::byte buffers[kBuffers][0x280];
  std::uint32_t offsets[32];
  std::byte layouts[kLayouts][0x410];
  BufferSlot layout_slots[kLayouts];
  Texture textures[kTextures];
  TextureSlot texture_slots[kTextures];
  Surface surfaces[kSurfaces];
  std::byte texture_table[0x40];
  std::byte buffer_table[0x40];
  Stage stages[kStages];
  std::byte table[0x300];
  void *registry[2];
  Object pipeline;
  Shader shaders[kRecords];
  std::byte constant_data[0x40];
  std::uint32_t arena[kArenaWords];
  std::uint32_t past_arena[0x40]; // the game writes a word for attributes it took no memory for
  Object materials[kMaterials];
  std::byte mesh[0x20];
  std::byte bones[0x10];
  std::uint64_t arrays[8];
  std::uint16_t index_buffer;
  std::byte arguments[kArguments]; // those that are not registers, of all shaders
};
World *current = nullptr;

enum Call : std::uint8_t {
  Import = 1,
  Open,
  SetAddress,
  AddRegisters,
  Refill,
  Primitive,
  PipelineCall,
  MaterialSlots,
  MaterialMatrices,
  ConstantsWrite,
  ConstantsBind,
  ConstantsFlush,
};

template <std::uint64_t Id, typename... Args> void imported(Args... args) {
  Recorder::note({Import, Id, std::uint64_t{args}...});
}
template <std::uint64_t Bank>
std::uint64_t openPacket(std::uint64_t commands, std::uint64_t address, std::uint32_t count) {
  Recorder::note({Open, Bank, commands, address, count});
  return Recorder::chance(16) != 0 ? 0 : 0x1000 + Recorder::below(1000);
}
template <std::uint64_t Bank> void setAddress(std::uint64_t packet, std::uint64_t address) {
  Recorder::note({SetAddress, Bank, packet, address});
}
template <std::uint64_t Bank> void addRegisters(std::uint64_t packet, std::uint32_t count) {
  Event event{AddRegisters, Bank, packet, count};
  // The entries just written end where the bank's free ones begin.
  auto *const writer = current->state + State::registers;
  const auto block = field<std::uint64_t>(writer, 0x18 + Bank * 0x10);
  const auto capacity = field<std::int32_t>(writer, 0x50 + Bank * 4);
  const auto left = field<std::int32_t>(writer, 0x40 + Bank * 4);
  event.push_back(block + static_cast<std::uint64_t>(capacity - left) * 8);
  Recorder::note(std::move(event));
}
bool refill(std::uint64_t *allocator, std::uint32_t words, void *argument) {
  Recorder::note({Refill, words, value(argument)});
  allocator[3] = value(current->arena + kArenaWords);
  return true;
}
void primitiveType(void *commands, std::uint32_t type) {
  Recorder::note({Primitive, value(commands), type});
}

void pipelineSet(Object *, void *commands, void *data) {
  Recorder::note({PipelineCall, 1, value(commands), value(data)});
}
void pipelineChanged(Object *, void *commands, const std::uint64_t *dirty) {
  Recorder::note({PipelineCall, 2, value(commands), *dirty});
}
std::uint64_t pipelineStage(Object *, std::uint32_t stage) {
  Recorder::note({PipelineCall, 3, stage});
  return value(&current->stages[stage]);
}
std::uint32_t pipelineKind(Object *self) {
  return static_cast<std::uint32_t>(self->id);
}

void *writableWords(Texture *self) {
  Recorder::note({PipelineCall, 4, value(self)});
  return self->words[1];
}

template <std::uint64_t Id> RegisterEntry *surfaceRegisters(Surface *self, std::uint32_t mip) {
  Recorder::note({PipelineCall, Id, value(self), mip});
  return self->registers;
}

// A material names some of its slots and leaves the others out.
template <std::uint32_t Which> std::int32_t materialSlot(Object *self) {
  Recorder::note({MaterialSlots, self->id, Which});
  return (self->id * 7 + std::uint64_t{Which} * 5) % 3 == 0
             ? -1
             : static_cast<std::int32_t>(self->id + Which);
}
void materialMatrices(Object *self, void *context, std::uint64_t address, std::uint64_t size) {
  Recorder::note({MaterialMatrices, self->id, value(context), address, size});
}
void constantsWrite(void *self, std::uint32_t name, std::uint64_t address, std::uint32_t size) {
  Recorder::note({ConstantsWrite, value(self), name, address, size});
}
void constantsBind(void *self, std::uint32_t kind, std::uint32_t target, std::uint64_t address,
                   std::uint64_t size) {
  Recorder::note({ConstantsBind, value(self), kind, target, address, size});
}
void constantsFlush(void *self, void *commands) {
  Recorder::note({ConstantsFlush, value(self), value(commands)});
}

struct Vtables {
  Vtable pipeline{}, material{}, constants{}, texture{}, surface{};

  Vtables() {
    pipeline.slots[0x10 / 8] = slot(pipelineSet);
    pipeline.slots[0x20 / 8] = slot(pipelineChanged);
    pipeline.slots[0x28 / 8] = slot(pipelineStage);
    pipeline.slots[0x38 / 8] = slot(pipelineKind);
    material.slots[0x20 / 8] = slot(materialMatrices);
    material.slots[0x58 / 8] = slot(materialSlot<1>);
    material.slots[0x60 / 8] = slot(materialSlot<2>);
    material.slots[0x68 / 8] = slot(materialSlot<3>);
    material.slots[0x70 / 8] = slot(materialSlot<4>);
    material.slots[0x78 / 8] = slot(materialSlot<5>);
    material.slots[0x80 / 8] = slot(materialSlot<6>);
    material.slots[0x88 / 8] = slot(materialSlot<7>);
    material.slots[0x90 / 8] = slot(materialSlot<8>);
    texture.slots[0x40 / 8] = slot(writableWords);
    surface.slots[0x18 / 8] = slot(surfaceRegisters<5>);
    surface.slots[0x30 / 8] = slot(surfaceRegisters<6>);
    constants.slots[0x28 / 8] = slot(constantsWrite);
    constants.slots[0x50 / 8] = slot(constantsBind);
    constants.slots[0x60 / 8] = slot(constantsFlush);
  }
};

// The layer's entries: the game's or the native ones.
struct Layer {
  decltype(&StateFlush::flush) flush = &StateFlush::flush;
  decltype(&DrawCalls::mesh) mesh = &DrawCalls::mesh;
  decltype(&DrawCalls::meshIndirect) mesh_indirect = &DrawCalls::meshIndirect;
  decltype(&DrawBindings::bones) bones = &DrawBindings::bones;
  decltype(&DrawBindings::instances) instances = &DrawBindings::instances;
  decltype(&DrawBindings::materialState) material_state = &DrawBindings::materialState;
  decltype(&RegisterWriter::putShader) put[3]{
      &RegisterWriter::putShader, &RegisterWriter::putContext, &RegisterWriter::putUserConfig};

  static Layer game() {
    Layer layer;
    const auto take = [](auto &entry, std::uint64_t address) {
      entry = reinterpret_cast<std::remove_reference_t<decltype(entry)>>(pointer<void>(address));
    };
    take(layer.flush, symbols::gfx_state_flush);
    take(layer.mesh, symbols::mesh_draw_indexed);
    take(layer.mesh_indirect, symbols::mesh_draw_indexed_indirect);
    take(layer.bones, symbols::mesh_bones_bind);
    take(layer.instances, symbols::instance_arrays_bind);
    take(layer.material_state, symbols::material_state_apply);
    take(layer.put[0], symbols::register_writer_put);
    take(layer.put[1], symbols::register_writer_put_context);
    take(layer.put[2], symbols::register_writer_put_user_config);
    return layer;
  }
};

class Scene {
public:
  Scene(World &world, Vtables &vtables, std::uint64_t seed)
      : m_world(world), m_vtables(vtables), m_random(seed) {
    std::memset(static_cast<void *>(&world), 0, sizeof(world));
    for (auto entry = kRegisterEntries; entry < kRegisterEntriesEnd; entry += 8) {
      *pointer<std::uint64_t>(entry) = m_random();
    }
    writer();
    resources();
    state(vtables);
    for (int i = 0; i < kMaterials; ++i) {
      world.materials[i].vtable = &vtables.material;
      world.materials[i].id = static_cast<std::uint64_t>(i);
    }
  }

  // Draws and what comes between them, the same for both layers.
  void play(const Layer &layer) {
    astrobot::boundBones() = 0;
    for (int i = 0; i < 12; ++i) {
      disturb();
      step(layer);
    }
  }

private:
  std::uint64_t below(std::uint64_t limit) {
    return m_random() % limit;
  }
  bool oneIn(std::uint64_t n) {
    return below(n) == 0;
  }
  template <typename T> T &at(std::size_t offset) {
    return field<T>(m_world.state, offset);
  }
  void fill(std::size_t begin, std::size_t end) {
    for (auto offset = begin; offset < end; ++offset) {
      at<std::uint8_t>(offset) = static_cast<std::uint8_t>(m_random());
    }
  }

  void state(Vtables &vtables) {
    m_world.context[0] = m_world.state;
    at<void *>(State::device) = m_world.device;
    at<void *>(State::constants) = &vtables.constants;
    m_world.pipeline.vtable = &vtables.pipeline;
    m_world.pipeline.id = 1 + below(5);
    m_with_pipeline = !oneIn(8);
    at<void *>(State::pipeline) = m_with_pipeline ? &m_world.pipeline : nullptr;
    for (std::size_t i = 0; i < kRecords; ++i) {
      shader(i);
    }
    for (auto &stage : m_world.stages) {
      stageReads(stage);
    }
    samplers();
    changeRegisters();
  }

  void shader(std::size_t index) {
    auto &shader = m_world.shaders[index];
    field<void *>(shader.object, 0x8) = shader.constants;
    field<void *>(shader.object, 0x28) = shader.draw;
    field<std::uint64_t>(shader.draw, 0x18) = oneIn(4) ? 0x123456 + index : 0x20000000 + index;
    field<std::uint16_t>(shader.constants, 0x2a) = static_cast<std::uint16_t>(below(9));
    field<void *>(shader.layout, 0x0) = shader.numbers;
    field<void *>(shader.layout, 0x8) = shader.arguments[0];
    field<void *>(shader.layout, 0x18) = shader.arguments[1];
    field<void *>(shader.layout, 0x10) = shader.arguments[2];
    field<std::uint16_t>(shader.layout, 0x30) = 7;
    field<void *>(shader.constants, 0x0) = &shader.takes_counters;
    shader.takes_counters = oneIn(3) ? 0xffff : 0;
    shader.numbers[0] = static_cast<std::uint16_t>(below(48));
    field<std::uint16_t>(shader.layout, 0x2e) = 16;
    field<std::uint16_t>(shader.layout, 0x32) = 12;
    shader.numbers[1] = static_cast<std::uint16_t>(oneIn(4) ? 0xffff : below(48));
    shader.numbers[10] = static_cast<std::uint16_t>(below(48));
    for (auto &arguments : shader.arguments) {
      for (auto &argument : arguments) {
        argument = static_cast<std::uint16_t>(below(80) | (oneIn(2) ? 0x8000u : 0u));
      }
    }
    shader.arguments[2][below(7)] = 0x7fff;
    const auto record = State::stages + index * 0x70;
    at<void *>(record) = shader.object;
    at<void *>(record + 0x8) = shader.layout;
    at<void *>(record + 0x10) = shader.registers;
    at<void *>(record + 0x18) = m_world.arguments;
    at<void *>(record + 0x20) = shader.descriptors;
    at<void *>(record + 0x28) = shader.offsets;
    at<std::uint32_t>(record + 0x40) = static_cast<std::uint32_t>(below(33));
    at<std::uint32_t>(record + 0x44) = static_cast<std::uint32_t>(below(2));
    at<std::uint8_t>(record + 0x58) = oneIn(3) ? 1 : 0;
    at<std::uint8_t>(record + 0x68) = 1;
  }

  void stageReads(Stage &stage) {
    struct List {
      std::size_t offset;
      std::uint64_t slots;
    };
    // Buffers, textures, samplers, constant blocks, what it writes to.
    constexpr List lists[kLists]{{0x58, kSlots}, {0x78, kSlots}, {0x88, 16}, {0x98, 1}, {0x48, 8}};
    for (std::size_t i = 0; i < kLists; ++i) {
      const auto &list = lists[i];
      field<void *>(stage.reads, list.offset) = stage.slots[i];
      field<std::int32_t>(stage.reads, list.offset + 8) =
          static_cast<std::int32_t>(below(list.slots == 1 ? 2 : 9));
      for (auto &slot : stage.slots[i]) {
        slot = static_cast<std::uint8_t>(below(list.slots));
      }
    }
  }

  void samplers() {
    constexpr std::size_t kSets = 0x71a8;
    for (std::size_t stage = 0; stage < kStages; ++stage) {
      const auto set = kSets + stage * 0x484;
      fill(set, set + 0x480);
      for (std::size_t sampler = 0; sampler < 16; ++sampler) {
        const auto one = set + sampler * 0x44;
        for (const std::size_t wrap : {0x4, 0x8, 0xc}) {
          at<std::uint32_t>(one + wrap) = static_cast<std::uint32_t>(below(8));
        }
        borderColor(one + 0x1c);
      }
      at<std::uint32_t>(set + 0x480) = static_cast<std::uint32_t>(m_random() & 0xffffu);
    }
    if (oneIn(2)) {
      at<void *>(0x8cc0) = m_world.arena;
      at<std::uint32_t>(0x8cc8) = static_cast<std::uint32_t>(0x7c + below(5));
    }
  }

  void borderColor(std::size_t offset) {
    const auto kind = below(4);
    for (std::size_t channel = 0; channel < 4; ++channel) {
      const float plain = kind == 2 || (kind == 1 && channel == 3) ? 1.0F : 0.0F;
      at<float>(offset + channel * 4) = kind == 3 ? static_cast<float>(below(3)) / 2 : plain;
    }
  }

  void changeResources() {
    constexpr std::size_t kNone = 0x7fff;
    for (std::size_t stage = 0; stage < kStages; ++stage) {
      const auto written = State::buffers + stage * 0x580;
      const auto wanted = written + 0x2100;
      for (std::size_t slot = 0; slot < kSlots; ++slot) {
        for (const auto side : {written, wanted}) {
          at<std::uint16_t>(side + slot * 2) = static_cast<std::uint16_t>(
              oneIn(2) ? below(kTextures) : 0x8000u | (oneIn(8) ? kNone : below(kBuffers)));
          at<std::uint8_t>(side + 0x100 + slot) = static_cast<std::uint8_t>(below(2));
        }
        const auto id = at<std::uint16_t>(wanted + slot * 2);
        if (oneIn(2) && id >= 0x8000 && id != 0xffff) {
          at<std::uint16_t>(written + slot * 2) = id;
          at<std::uint64_t>(written + 0x180 + slot * 8) =
              field<std::uint64_t>(m_world.buffers[id & kNone], 0x18) & 0xffffffffffffu;
        }
      }
      for (const std::size_t side : {0x5670, 0x56d0}) {
        const auto block = side + stage * 0x10;
        at<void *>(block) = oneIn(4) ? nullptr : m_world.constant_data + below(2) * 4;
        at<std::uint32_t>(block + 8) = static_cast<std::uint32_t>(below(2));
      }
      at<std::uint32_t>(State::dirty_rest + stage * 4) =
          static_cast<std::uint32_t>(m_random() & m_random());
    }
    at<std::uint8_t>(0x5650) = oneIn(4) ? 1 : 0;
    at<std::uint8_t>(0x5730) = oneIn(4) ? 1 : 0;
    at<std::uint16_t>(State::vertex_buffer) =
        static_cast<std::uint16_t>(oneIn(4) ? 0xffff : below(kBuffers));
    at<void *>(State::vertex_buffer + 8) = oneIn(3) ? nullptr : m_world.buffers[below(kBuffers)];
    at<std::uint16_t>(State::vertex_layout) =
        static_cast<std::uint16_t>(oneIn(4) ? 0xffff : below(kLayouts));
  }

  template <typename T> void set(std::size_t offset, std::uint64_t number) {
    at<T>(offset) = static_cast<T>(number);
  }

  void changeTargets() {
    fill(State::targets, State::viewports);
    for (std::size_t i = 0; i < 9; ++i) {
      const auto target = State::targets + i * 0x38;
      set<std::uint16_t>(target + 2, oneIn(3) ? 0xffff : m_random() & 0x7fffu);
      at<void *>(target + 8) = oneIn(4) ? nullptr : &m_world.surfaces[below(kSurfaces)];
    }
    for (const std::size_t mask : {0x1dc, 0x1e0, 0x1e8, 0x1ec}) {
      set<std::uint32_t>(State::targets + mask, oneIn(3) ? 0 : m_random());
    }
    for (const std::size_t samples : {0x1fc, 0x1fd, 0x204, 0x205, 0x210}) {
      set<std::uint8_t>(State::targets + samples, below(2));
    }
    for (const std::size_t log : {0x200, 0x208}) {
      set<std::uint32_t>(State::targets + log, below(5));
    }
    for (const std::size_t log : {0x20c, 0x214}) {
      set<std::uint32_t>(State::targets + log, below(7));
    }
  }

  void changeViewports() {
    set<std::uint32_t>(State::viewport_value, below(6));
    fill(State::viewports, State::viewports + 0x28c);
    for (std::size_t number = 0; number < std::size_t{16} * 6; ++number) {
      at<float>(State::viewports + number * 4) =
          (static_cast<float>(below(12000)) - 2000.0F) / 3.0F;
    }
    set<std::uint32_t>(State::viewports + 0x284, oneIn(16) ? 0 : below(20000));
    set<std::uint32_t>(State::viewports + 0x288, oneIn(16) ? 0 : below(20000));
    for (const auto changed : {State::viewports_changed, State::scissors_changed}) {
      const auto some = oneIn(3) ? 1 : m_random();
      set<std::uint16_t>(changed, oneIn(3) ? 0 : some);
    }
  }

  // 32 the vertex layout reads, then 32 that are an attribute each.
  void changeStreams() {
    for (std::size_t i = 0; i < 64; ++i) {
      const auto stream = State::vertex_buffer + 0x18 + i * 0x28;
      const auto stride = i >= 32 && oneIn(2) ? 0 : (1 + below(12)) * (oneIn(8) ? 1 : 4);
      const auto begin = below(1000) * 4;
      fill(stream + 0x4, stream + 0x14);
      if (!oneIn(8)) {
        at<std::uint32_t>(stream + 0x4) &= ~3u;
      }
      set<std::uint32_t>(stream + 0x14, stride);
      set<std::uint64_t>(stream + 0x18, begin);
      set<std::uint64_t>(stream + 0x20, oneIn(4) ? 0 : begin + below(5000));
    }
  }

  void changeWritables() {
    for (const std::size_t stage : {0x5740, 0x5d60}) {
      fill(stage, stage + 0x310);
      for (std::size_t slot = 0; slot < 8; ++slot) {
        const auto texture = stage + slot * 0x30;
        const auto buffer = texture + 0x180;
        set<std::uint64_t>(texture + 0x8, below(4));
        at<void *>(buffer + 0x8) = oneIn(4) ? nullptr : m_world.buffers[below(kBuffers)];
        at<void *>(buffer + 0x10) = m_world.buffers[below(kBuffers)];
        set<std::uint32_t>(buffer + 0x28, below(5));
      }
      set<std::uint32_t>(stage + 0x308, oneIn(4) ? 0 : m_random());
    }
  }

  void changeRegisters() {
    changeResources();
    changeTargets();
    changeViewports();
    changeStreams();
    changeWritables();

    fill(0x13f4, 0x13fc);
    at<std::uint32_t>(State::cull_mode) = static_cast<std::uint32_t>(below(3));
    fill(0x141c, 0x1450);
    for (std::size_t changed = 0x13fc; changed <= 0x1400; ++changed) {
      at<std::uint8_t>(changed) = oneIn(3) ? 1 : 0;
    }
    if (oneIn(2)) {
      at<std::uint32_t>(0x1430) = 1;
    }
    fill(0x6618, 0x6690);
    for (const std::size_t flag : {0x6618, 0x6619, 0x6620, 0x6621, 0x664c, 0x664d}) {
      at<std::uint8_t>(flag) = static_cast<std::uint8_t>(below(2));
    }
    at<std::uint32_t>(0x661c) = static_cast<std::uint32_t>(below(8));
    for (std::size_t operation = 0x6624; operation < 0x6644; operation += 4) {
      at<std::uint32_t>(operation) = static_cast<std::uint32_t>(below(4));
    }
    at<std::uint32_t>(0x6680) = static_cast<std::uint32_t>(below(2));
    at<std::uint32_t>(State::vertex_mode) = static_cast<std::uint32_t>(below(4));
    // With separate streams the game does not ask whether the layout is there.
    if (auto &layout = at<std::uint16_t>(State::vertex_layout);
        at<std::uint32_t>(State::vertex_mode) == 1 && layout != 0xffff &&
        m_world.layout_slots[layout].buffer == nullptr) {
      layout = 0xffff;
    }
    at<std::uint8_t>(State::vertex_streams_set) = static_cast<std::uint8_t>(below(2));
    fill(0x70c8, 0x71a4);
    for (std::size_t target = 0; target < 8; ++target) {
      at<std::uint32_t>(0x70d0 + target * 0x18) &= 0xff77ffff; // eight operations
    }
    at<std::uint8_t>(0x7198) = static_cast<std::uint8_t>(below(2));
  }

  void writer() {
    auto *const commands = m_world.state + State::commands;
    field<void *>(commands, 0x10) = m_world.arena;
    field<void *>(commands, 0x18) = m_world.arena + 100 + below(kArenaWords - 100);
    field<void *>(commands, 0x20) = slot(refill);
    field<std::uint64_t>(commands, 0x28) = 0x5151;
    field<std::uint32_t>(commands, 0x30) = static_cast<std::uint32_t>(below(8));
    auto *const writer = m_world.state + State::registers;
    field<void *>(writer, 0) = commands;
    field<void *>(writer, 8) = commands;
    field<std::uint32_t>(writer, 0x4c) = static_cast<std::uint32_t>(1 + below(40));
  }

  void resources() {
    field<void *>(m_world.device, 0xd0) = m_world.slots;
    field<std::int32_t>(m_world.table, 0x2a8) = kBuffers - 1;
    field<void *>(m_world.table, 0x2c8) = m_world.slots;
    m_world.registry[1] = m_world.table;
    for (int i = 0; i < kBuffers; ++i) {
      if (!oneIn(4)) {
        m_world.slots[i].buffer = m_world.buffers[i];
      }
      buffer(m_world.buffers[i]);
    }
    for (std::size_t i = 0; i < kTextures; ++i) {
      auto &texture = m_world.textures[i];
      texture.vtable = &m_vtables.texture;
      for (auto &word : texture.words[0]) {
        word = static_cast<std::byte>(m_random());
      }
      std::memset(texture.words[1], static_cast<int>(i + 1), sizeof(texture.words[1]));
      m_world.texture_slots[i].texture = oneIn(4) ? nullptr : &texture;
    }
    for (auto &surface : m_world.surfaces) {
      surface.vtable = &m_vtables.surface;
      for (auto &entry : surface.registers) {
        entry = {.offset = static_cast<std::uint32_t>(m_random()),
                 .value = static_cast<std::uint32_t>(oneIn(2) ? 0 : m_random())};
      }
    }
    field<void *>(m_world.texture_table, 0x38) = m_world.texture_slots;
    field<void *>(m_world.buffer_table, 0x38) = m_world.slots;
    at<void *>(State::buffers + 0x4208) = m_world.texture_table;
    at<void *>(State::buffers + 0x4210) = m_world.buffer_table;
    for (auto &word : m_world.constant_data) {
      word = static_cast<std::byte>(m_random());
    }
    for (std::size_t i = 0; i < kLayouts; ++i) {
      m_world.layout_slots[i].buffer = oneIn(4) ? nullptr : m_world.layouts[i];
      layout(m_world.layouts[i]);
    }
    field<void *>(m_world.device, 0x1f8) = m_world.layout_slots;
  }

  void buffer(std::byte *buffer) {
    for (std::size_t offset = 0x28; offset < 0x228; offset += 8) {
      field<std::uint64_t>(buffer, offset) = m_random();
    }
    // Copied ones have up to 0x100 bytes.
    const auto stride = below(5) * 4;
    field<std::uint64_t>(buffer, 0x18) =
        value(m_world.constant_data) | stride << 48u | below(4) << 62u;
    field<std::uint32_t>(buffer, 0x20) = static_cast<std::uint32_t>(below(5));
    field<std::uint32_t>(buffer, 0x24) = static_cast<std::uint32_t>(m_random());
    field<std::uint64_t>(buffer, 0x8) = m_random();
    field<std::uint64_t>(buffer, 0x10) = m_random();
    field<std::uint64_t>(buffer, 0x238) = below(200);
    if (oneIn(8)) { // no memory, so none for its counter
      field<std::uint64_t>(buffer, 0x18) = 0;
      field<std::uint32_t>(buffer, 0x20) = 0;
      field<std::uint64_t>(buffer, 0x238) = 0;
    }
    field<std::uint8_t>(buffer, 0x26f) = static_cast<std::uint8_t>(below(2));
    field<std::uint8_t>(buffer, 0x270) = static_cast<std::uint8_t>(below(2));
    field<void *>(buffer, 0x228) = m_world.offsets;
    field<std::uint32_t>(buffer, 0x230) = static_cast<std::uint32_t>(below(33));
    // Every buffer has positions first, meaning 1.
    std::uint64_t semantics = 0;
    for (int i = 0; i < 15; ++i) {
      semantics = semantics << 4u | below(4);
    }
    field<std::uint64_t>(buffer, 0x250) = semantics << 4u | 1u;
    field<std::uint64_t>(buffer, 0x260) = oneIn(2) ? 0 : m_random() & 0x3333333333333333u;
  }

  void layout(std::byte *layout) {
    field<std::uint64_t>(layout, 0x408) = below(33);
    for (std::size_t i = 0; i < 32; ++i) {
      field<std::uint16_t>(layout, 0x10 + i * 0x20) =
          static_cast<std::uint16_t>(i == 0 ? 1 : below(6));
      field<std::uint16_t>(layout, 0x12 + i * 0x20) =
          static_cast<std::uint16_t>(i == 0 ? 0 : below(3));
      field<std::uint64_t>(layout, 0x8 + i * 0x20) = oneIn(8) ? 0 : 1;
      field<std::uint32_t>(layout, 0x14 + i * 0x20) = oneIn(8) ? 0 : attributeFormat();
      field<std::uint32_t>(layout, 0x18 + i * 0x20) = static_cast<std::uint32_t>(below(32));
      field<std::uint32_t>(layout, 0x1c + i * 0x20) =
          static_cast<std::uint32_t>(below(16) * (oneIn(8) ? 1 : 4));
    }
  }

  std::uint32_t attributeFormat() {
    // Red, or with it green, or blue as well, or all four.
    constexpr std::uint32_t kChannels[]{0x004, 0x02c, 0x1ac, 0xfac};
    const auto channels = oneIn(8) ? below(0x1000) : kChannels[below(4)];
    const auto number = below(oneIn(4) ? 16 : 8);
    return static_cast<std::uint32_t>((m_random() & 0xff000000u) | channels << 12u | number << 8u |
                                      below(0x40));
  }

  void disturb() {
    if (oneIn(3)) {
      changeRegisters();
    }
    std::uint64_t dirty = m_random() & m_random();
    if (oneIn(3)) {
      dirty &= m_random() & m_random() & m_random();
    }
    if (!m_with_pipeline) {
      dirty &= ~(astrobot::Dirty::samplers | astrobot::Dirty::resources |
                 astrobot::Dirty::constant_blocks | astrobot::Dirty::vertices |
                 astrobot::Dirty::writables);
    }
    astrobot::dirtyBits(m_world.state) |= oneIn(4) ? 0 : dirty;
    if (oneIn(4)) {
      at<std::uint8_t>(State::culled_drawn) = 1;
    }
  }

  void step(const Layer &layer) {
    auto *const context = static_cast<void *>(m_world.context);
    auto &material = m_world.materials[below(kMaterials)];
    switch (below(8)) {
    case 0:
      layer.flush(m_world.state);
      break;
    case 1:
    case 2:
      mesh();
      layer.mesh(m_world.mesh, context, static_cast<std::uint32_t>(below(3)));
      break;
    case 3:
      mesh();
      layer.mesh_indirect(
          m_world.mesh, context, oneIn(8) ? 0xffff : static_cast<std::uint32_t>(below(kBuffers)),
          static_cast<std::uint32_t>(m_random()), static_cast<std::uint32_t>(below(4) * 32));
      break;
    case 4:
      field<std::uint16_t>(m_world.bones, 0x8) = static_cast<std::uint16_t>(below(3));
      field<std::uint16_t>(m_world.bones, 0xa) = static_cast<std::uint16_t>(m_random());
      layer.bones(m_world.bones, context, &material, below(3) * 0x1000, below(2) * 0x9000,
                  static_cast<std::uint32_t>(below(2)));
      if (astrobot::boundBones() % 0x30 != 0x10) {
        Recorder::note({0, astrobot::boundBones()});
      }
      break;
    case 5:
      if (m_with_pipeline) {
        instances(layer, context, material);
      }
      break;
    case 6:
      for (std::size_t byte = 0x28; byte < 0x33; ++byte) {
        field<std::uint8_t>(&material, byte) = static_cast<std::uint8_t>(below(4));
      }
      field<std::uint64_t>(&material, 0x18) = below(3);
      field<std::uint64_t>(&material, 0x8) = below(3);
      layer.material_state(&material, context);
      material.id = static_cast<std::uint64_t>(&material - m_world.materials);
      break;
    default: {
      RegisterEntry entries[60];
      for (auto &entry : entries) {
        entry = {.offset = static_cast<std::uint32_t>(m_random()),
                 .value = static_cast<std::uint32_t>(m_random())};
      }
      auto *const writer = m_world.state + State::registers;
      const auto bank = below(3);
      Recorder::note(
          {0, value(layer.put[bank](writer, entries, static_cast<std::uint32_t>(1 + below(60))))});
      break;
    }
    }
  }

  void mesh() {
    field<std::uint8_t>(m_world.mesh, 0xa) = static_cast<std::uint8_t>(below(3));
    field<std::uint32_t>(m_world.mesh, 0xc) = static_cast<std::uint32_t>(below(3));
    field<std::uint32_t>(m_world.mesh, 0x10) = static_cast<std::uint32_t>(m_random());
    field<std::uint32_t>(m_world.mesh, 0x18) = static_cast<std::uint32_t>(m_random());
  }

  void instances(const Layer &layer, void *context, Object &material) {
    for (int i = 1; i < 7; ++i) {
      m_world.arrays[i] = oneIn(4) ? 0 : m_random() >> 8u;
    }
    m_world.arrays[6] = oneIn(4) ? 0 : value(m_world.arguments); // may be copied from
    m_world.index_buffer = static_cast<std::uint16_t>(below(kBuffers + 1));
    m_world.arrays[7] = value(&m_world.index_buffer);
    const auto first = static_cast<std::int32_t>(below(1000));
    const auto count = static_cast<std::int32_t>(below(65));
    layer.instances(m_world.arrays, context, first, count, &material,
                    static_cast<std::uint32_t>(below(2)), static_cast<std::uint32_t>(below(2)));
  }

  World &m_world;
  Vtables &m_vtables;
  std::mt19937_64 m_random;
  bool m_with_pipeline = true;
};

struct Outcome {
  std::vector<Event> events;
  std::vector<std::byte> memory;
};

Outcome run(World &world, Vtables &vtables, const Layer &layer, std::uint64_t seed) {
  Recorder::begin(seed);
  Scene(world, vtables, seed).play(layer);
  const auto *const bytes = reinterpret_cast<const std::byte *>(&world);
  return {.events = Recorder::take(), .memory = {bytes, bytes + sizeof(world)}};
}

void standIns() {
  const auto put = [](std::uint64_t address, auto *function) {
    OriginalCode::redirect(address, code(function));
  };
  put(
      kMemcpySafeStub, +[](void *target, std::size_t, const void *source, std::size_t size) {
        std::memcpy(target, source, size);
        return 0;
      });
  put(kMemcpyStub, static_cast<void *(*)(void *, const void *, std::size_t)>(std::memcpy));
  put(symbols::import_set_num_instances, imported<1, std::uint64_t, std::uint32_t>);
  put(symbols::import_draw_index_offset,
      imported<2, std::uint64_t, std::uint32_t, std::uint32_t, std::uint64_t>);
  put(symbols::import_draw_index_indirect,
      imported<3, std::uint64_t, std::uint32_t, std::uint64_t>);
  put(symbols::import_set_base_indirect_args,
      imported<4, std::uint64_t, std::uint32_t, std::uint64_t>);
  put(symbols::import_stall_command_buffer_parser, imported<5, std::uint64_t>);
  put(symbols::import_set_index_count, imported<6, std::uint64_t, std::uint32_t>);
  put(symbols::import_set_index_size,
      imported<7, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t>);
  put(symbols::import_set_index_buffer, imported<8, std::uint64_t, std::uint64_t>);
  put(symbols::import_set_sh_registers_indirect, openPacket<0>);
  put(symbols::import_set_cx_registers_indirect, openPacket<1>);
  put(symbols::import_set_uc_registers_indirect, openPacket<2>);
  put(symbols::import_sh_packet_set_address, setAddress<0>);
  put(symbols::import_cx_packet_set_address, setAddress<1>);
  put(symbols::import_uc_packet_set_address, setAddress<2>);
  put(symbols::import_sh_packet_add_registers, addRegisters<0>);
  put(symbols::import_cx_packet_add_registers, addRegisters<1>);
  put(symbols::import_uc_packet_add_registers, addRegisters<2>);
  put(symbols::gfx_primitive_type_set, primitiveType);
  put(symbols::import_dma_data,
      imported<9, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint64_t,
               std::uint32_t, std::uint32_t, std::uint64_t, std::uint32_t, std::uint32_t,
               std::uint32_t, std::uint32_t>);
  put(symbols::import_release_mem,
      imported<10, std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
               std::uint64_t, std::uint32_t, std::uint64_t, std::uint32_t, std::uint32_t,
               std::uint32_t, std::uint32_t>);
}

int test(const char *executable) {
  const OriginalCode original(executable);
  standIns();
  std::uint64_t guard = 0x5a5a5a5a;
  *pointer<std::uint64_t *>(kStackGuard) = &guard;
  pointer<std::uint64_t>(kIndexBits)[0] = 0x38000;
  pointer<std::uint64_t>(kIndexBits)[1] = 1;
  pointer<std::uint64_t>(kBlendBits)[0] = 0xffc00000;
  pointer<std::uint64_t>(kBlendBits)[1] = 1;
  pointer<float>(kBlack)[3] = 1;
  std::fill_n(pointer<float>(kWhite), 4, 1.0F);
  for (const auto color : {kTransparent, kBlack, kWhite}) {
    pointer<std::uint64_t>(color)[2] = 1;
  }

  const auto world = std::make_unique<World>();
  Vtables vtables;
  current = world.get();
  *pointer<void *>(symbols::gpu_resource_registry) = static_cast<void *>(world->registry);

  const auto game = Layer::game();
  const Layer native;
  std::size_t calls = 0;
  std::size_t draws = 0;
  constexpr std::uint64_t kSeeds = 30000;
  for (std::uint64_t seed = 0; seed < kSeeds; ++seed) {
    const auto expected = run(*world, vtables, game, seed);
    const auto actual = run(*world, vtables, native, seed);
    if (!sameCalls(expected.events, actual.events, seed)) {
      return 1;
    }
    for (std::size_t i = 0; i < expected.memory.size(); ++i) {
      if (expected.memory[i] != actual.memory[i]) {
        std::printf("seed %lu: memory differs at world +0x%zx (state 0x0..0x8e00)\n", seed, i);
        return 1;
      }
    }
    calls += expected.events.size();
    for (const auto &event : expected.events) {
      draws += event[0] == Import && (event[1] == 2 || event[1] == 3) ? 1 : 0;
    }
  }
  std::printf("draw layer: %lu runs, %zu draws, %zu calls the same\n", kSeeds, draws, calls);
  return draws > kSeeds ? 0 : 1;
}

} // namespace

int main(int count, char **arguments) {
  if (count != 2) {
    std::printf("usage: draw_layer_test <the installed game executable>\n");
    return 2;
  }
  try {
    return test(arguments[1]);
  } catch (const std::exception &error) {
    std::printf("%s\n", error.what());
    return 1;
  }
}
