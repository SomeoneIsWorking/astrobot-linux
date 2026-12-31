#include "frame_upscale.h"

#include "guest_code.h"
#include "guest_symbols.h"
#include "renderer_options.h"

#include <array>
#include <utility>

namespace astrobot {
namespace {

namespace symbols = guest_symbols;

// The game's jitter is in pixels of this size, whatever it draws at.
constexpr std::uint32_t kJitterWidth = 3840;
constexpr std::uint32_t kJitterHeight = 2160;

// shl ecx,4; add ecx,0x10; mov [r8+0x1d8bc],ecx
constexpr std::array<std::uint8_t, 13> kPhaseCount{0xc1, 0xe1, 0x04, 0x83, 0xc1, 0x10, 0x41,
                                                   0x89, 0x88, 0xbc, 0xd8, 0x01, 0x00};

struct Call {
  std::uint64_t site;
  std::uint64_t callee;
};
// Inside view_setup: with another call there the native one, which asks here, is not in place.
constexpr Call kViewCall{symbols::view_jitter_call, symbols::taa_jitter_current};
constexpr Call kTaaLiteCall{symbols::taalite_jitter_current_call, symbols::taa_jitter_current};
constexpr Call kPreviousCall{symbols::taalite_jitter_previous_call, symbols::taa_jitter_previous};

bool calls(const Call &call) noexcept {
  constexpr std::size_t kSize = 5;
  const auto offset = static_cast<std::uint32_t>(call.callee - call.site - kSize);
  std::array<std::uint8_t, kSize> code{0xe8};
  std::memcpy(code.data() + 1, &offset, sizeof(offset));
  return guest::holds(call.site, code);
}

} // namespace

void FrameUpscale::start(bool on) noexcept {
  s_chosen.store(on, std::memory_order_relaxed);
  s_next = on;
  s_drawn.store(on, std::memory_order_relaxed);
  s_told.store(on, std::memory_order_relaxed);
}

bool FrameUpscale::known() noexcept {
  return guest::holds(symbols::taa_jitter_phase_count, kPhaseCount) && calls(kViewCall) &&
         calls(kTaaLiteCall) && calls(kPreviousCall);
}

void FrameUpscale::extend() {
  constexpr std::size_t kMemory = 0x100;
  guest::NearCode near(kMemory);
  const auto entry = [&near](void (*function)()) {
    near.align();
    const auto *const at = near.here();
    near.code({0xff, 0x25, 0, 0, 0, 0}); // jmp [rip+0]
    near.number(function);
    return at;
  };
  const auto *const taa_lite = entry(&taaLiteJitter);
  const auto *const previous = entry(reinterpret_cast<void (*)()>(&previousJitter));

  near.align();
  const auto *const phases = near.here();
  const auto code = std::as_bytes(std::span(kPhaseCount));
  constexpr std::size_t kCounted = 6;
  near.put(code.first(kCounted));
  near.code({0x50, 0xa1}); // push rax; mov eax,[s_phases]
  near.number(&s_phases);
  near.code({0x85, 0xc0, 0x0f, 0x45, 0xc8, 0x58}); // test eax,eax; cmovne ecx,eax; pop rax
  near.put(code.subspan(kCounted));
  near.reach({0xe9}, symbols::taa_jitter_phase_count + kPhaseCount.size()); // jmp
  near.seal();

  guest::redirectCall(kTaaLiteCall.site, taa_lite);
  guest::redirectCall(kPreviousCall.site, previous);
  guest::divert(symbols::taa_jitter_phase_count, kPhaseCount, phases);
  s_extended = true;
}

bool FrameUpscale::take(RendererWindow::Size window) noexcept {
  const auto on = s_chosen.load(std::memory_order_relaxed) && RendererOptions::canUpscale();
  const auto picture = window.pictureWidth();
  const auto reduced = on && picture > 0 && picture <= static_cast<float>(kReducedWidth);
  const bool changed = std::exchange(s_next, on) != on;
  return std::exchange(s_next_reduced, reduced) != reduced || changed;
}

std::uint32_t FrameUpscale::outputWidth(std::uint32_t render_width) noexcept {
  return s_next_reduced && render_width <= kReducedWidth ? kReducedWidth : kFullWidth;
}

void FrameUpscale::hand(std::uint32_t render_width) noexcept {
  s_drawn.store(s_next, std::memory_order_release);
  // As many as FSR asks for: 8 for each pixel of the picture in one of the render.
  const auto scale =
      static_cast<float>(outputWidth(render_width)) / static_cast<float>(render_width);
  s_phases = s_next ? static_cast<std::uint32_t>(8.0F * scale * scale) : 0;
}

__m128 FrameUpscale::widened(Jitter *original, void *view, std::uint32_t width,
                             std::uint32_t height, bool clip) noexcept {
  const auto jitter = original(view, width, height, clip);
  if (!s_extended || clip || width == 0 || height == 0 ||
      !s_drawn.load(std::memory_order_acquire)) {
    return jitter;
  }
  // From half a pixel of a 4K picture to a whole one of the render, which FSR expects.
  return _mm_mul_ps(jitter, _mm_setr_ps(2.0F * kJitterWidth / static_cast<float>(width),
                                        2.0F * kJitterHeight / static_cast<float>(height), 0, 0));
}

__m128 FrameUpscale::viewJitter(void *view, std::uint32_t width, std::uint32_t height,
                                bool clip) noexcept {
  return widened(guest::pointer<Jitter>(symbols::taa_jitter_current), view, width, height, clip);
}

__m128 FrameUpscale::previousJitter(void *view, std::uint32_t width, std::uint32_t height,
                                    bool clip) noexcept {
  return widened(guest::pointer<Jitter>(symbols::taa_jitter_previous), view, width, height, clip);
}

[[gnu::naked]] void FrameUpscale::taaLiteJitter() noexcept {
  __asm__("mov %%r13d, %%r8d\n"
          "jmp %P0\n"
          :
          : "i"(&currentJitter));
}

__m128 FrameUpscale::currentJitter(void *view, std::uint32_t width, std::uint32_t height, bool clip,
                                   std::uint32_t frame) noexcept {
  if (const auto on = s_drawn.load(std::memory_order_acquire);
      s_told.exchange(on, std::memory_order_acq_rel) != on) {
    RendererOptions::upscaleFrom(frame, on);
  }
  return viewJitter(view, width, height, clip);
}

} // namespace astrobot
