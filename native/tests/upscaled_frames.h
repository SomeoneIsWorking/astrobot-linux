#pragma once

#include "frame_upscale.h"
#include "graphics/host_gpu/renderer/fsrUpscaleSwitch.h"
#include "guest_code.h"
#include "guest_memory.h"
#include "guest_symbols.h"
#include "render_levels.h"
#include "renderer_frame.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace astrobot::test {

// A frame through the game's own code: its world begins it and takes the stages, its renderer takes
// the settings, counts the jitter's phases and draws TaaLite, and the graphics driver's switch
// decides at that pass.
class UpscaledFrames {
public:
  explicit UpscaledFrames(void *world) : m_world(world) {
    guest::field<std::byte *>(world, 0x28) = reinterpret_cast<std::byte *>(&m_after_level);
    m_after_level = m_after_level_calls.data();
    m_after_level_calls[0x38 / sizeof(void *)] = &leaveFrame;
    *guest::pointer<std::byte *>(kFrameHold) = m_hold.data();
    *guest::pointer<bool>(kAfterSettingsReady) = true;
    guest::field<bool>(m_frame.data(), 0x120 + 0x235) = true; // calls kAfterSettings
    guest::field<bool>(m_view.data(), 0x368) = true;
    guest::field<std::array<std::int32_t, 2>>(m_view.data(), 0x374) = {2, 3};
    guest::field<float>(m_view.data(), 0x37c) = 1;
    leadTo(kWorldTick, &nothing);
    leadTo(kHandleCopy, &nothing);
    leadTo(kAfterSettings, &leaveFrame);
    for (const auto site :
         {guest_symbols::taalite_jitter_current_call, guest_symbols::taalite_jitter_previous_call,
          guest_symbols::view_jitter_call}) {
      leadTo(site + 5, &leavePart);
    }
    leadTo(guest_symbols::taa_jitter_phase_count + 13, &leavePart);
  }

  struct Drawn {
    bool changed;         // the game's flag for a frame of another size
    std::uint32_t phases; // of the jitter
    float jitter;         // of TaaLite and of the picture, in pixels of the render
    float picture;
    bool upscaled; // by the graphics driver
  };
  struct Render {
    std::int32_t level;
    std::uint32_t width;
    std::uint32_t height;
  };
  // The frame with this number.
  Drawn draw(std::uint32_t number, const Render &render) {
    const auto [level, width, height] = render;
    RenderLevels::choose(level);
    guest::pointer<void *(void *)>(guest_symbols::world_frame_begin)(m_world);
    guest::pointer<void *(void *)>(guest_symbols::world_frame_stages)(m_world);
    guest::field<std::int32_t>(m_frame.data(), 0x120 + 0x230) = level;
    guest::pointer<void *(void *, void *, void *, void *, std::uint32_t, std::uint32_t)>(
        guest_symbols::renderer_begin_frame)(m_result.data(), m_renderer.data(), m_frame.data(),
                                             nullptr, 0, 0);
    countPhases(m_renderer.data());
    const auto phases = guest::field<std::uint32_t>(m_renderer.data(), 0x1d8bc);
    guest::field<std::uint32_t>(m_view.data(), 0x36c) = number % phases;
    guest::field<std::uint32_t>(m_view.data(), 0x370) = (number + phases - 1) % phases;
    const auto pixels = [width = width](__m128 jitter) {
      return _mm_cvtss_f32(jitter) * static_cast<float>(width) / 2;
    };
    const auto picture = pixels(viewCall(m_view.data(), width, height, false, number));
    const auto jitter = pixels(currentCall(m_view.data(), width, height, false, number));
    static_cast<void>(previousCall(m_view.data(), width, height, false, number));
    return {.changed = guest::field<bool>(m_world, 0x264),
            .phases = phases,
            .jitter = jitter,
            .picture = picture,
            .upscaled = Libs::Graphics::Fsr::UpscaleSwitch::On(number)};
  }

private:
  static constexpr std::uint64_t kFrameHold = 0xee2a050;
  static constexpr std::uint64_t kWorldTick = 0xd21f40;
  static constexpr std::uint64_t kHandleCopy = 0x640;
  // The first function renderer_begin_frame calls once it has the settings.
  static constexpr std::uint64_t kAfterSettings = 0x73e5c10;
  static constexpr std::uint64_t kAfterSettingsReady = 0xee29f60;

  // The game's function at this address, whose code is sealed by now, becomes a jump.
  static void leadTo(std::uint64_t address, void (*target)()) {
    std::array<std::byte, 14> jump{std::byte{0xff}, std::byte{0x25}}; // jmp [rip+0]
    const auto to = reinterpret_cast<std::uint64_t>(target);
    std::memcpy(jump.data() + 6, &to, sizeof(to));
    guest::writeCode(guest::pointer<std::byte>(address), jump);
  }

  static void nothing() {
  }
  // Out of a function of the game in place of one it calls.
  [[gnu::naked]] static void leaveFrame() {
    __asm__("lea -0x28(%rbp), %rsp\n"
            "pop %rbx\n"
            "pop %r12\n"
            "pop %r13\n"
            "pop %r14\n"
            "pop %r15\n"
            "pop %rbp\n"
            "ret\n");
  }
  // Single instructions of the game's: in by a jump, out at leavePart.
  [[gnu::naked]] static void leavePart() {
    __asm__("pop %r13\n"
            "ret\n");
  }
  [[gnu::naked]] static void countPhases(void * /*renderer*/) {
    __asm__("push %%r13\n"
            "mov %%rdi, %%r8\n"
            "xor %%ecx, %%ecx\n"
            "mov %0, %%eax\n"
            "jmp *%%rax\n"
            :
            : "i"(guest_symbols::taa_jitter_phase_count + guest::kRelinkOffset));
  }
  template <std::uint64_t kSite>
  [[gnu::naked]] static __m128 callAt(void * /*view*/, std::uint32_t /*width*/,
                                      std::uint32_t /*height*/, bool /*clip*/,
                                      std::uint32_t /*number*/) {
    __asm__("push %%r13\n"
            "mov %%r8d, %%r13d\n"
            "mov %0, %%eax\n"
            "jmp *%%rax\n"
            :
            : "i"(kSite + guest::kRelinkOffset));
  }
  static constexpr auto viewCall = &callAt<guest_symbols::view_jitter_call>;
  static constexpr auto currentCall = &callAt<guest_symbols::taalite_jitter_current_call>;
  static constexpr auto previousCall = &callAt<guest_symbols::taalite_jitter_previous_call>;

  void *m_world;
  std::vector<std::byte> m_result = std::vector<std::byte>(0x100);
  std::vector<std::byte> m_renderer = std::vector<std::byte>(0x90000);
  std::vector<std::byte> m_frame = std::vector<std::byte>(0x1000);
  std::array<std::byte, 0x380> m_view{};
  std::array<std::byte, 0x80> m_hold{};
  std::array<void (*)(), 0x10> m_after_level_calls{};
  void (**m_after_level)() = nullptr;
};

} // namespace astrobot::test
