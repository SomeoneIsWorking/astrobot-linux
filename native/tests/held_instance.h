#pragma once

#include "guest_memory.h"
#include "guest_symbols.h"
#include "model_file.h"

#include <cstddef>

namespace astrobot::test {

// An object of the level around its model's instance, as the running game had them.
class HeldInstance {
public:
  using Holder = ModelFile::Holder;

  // `file` lives longer than this.
  void hold(const char *file, std::size_t distance = Holder::nearest) noexcept {
    m_instance = m_object + distance;
    guest::field<void *>(m_object, Holder::vtable) =
        guest::pointer<void>(guest_symbols::vtable_model_holder);
    guest::field<void *>(m_object, Holder::instance) = m_instance;
    guest::field<void *>(m_object, Holder::definition) = m_definition;
    guest::field<const char *>(m_definition, ModelFile::kDefinitionFile) = file;
  }
  [[nodiscard]] void *instance() const noexcept {
    return m_instance;
  }

private:
  alignas(Holder::step) std::byte m_object[Holder::farthest + Holder::step]{};
  alignas(8) std::byte m_definition[ModelFile::kDefinitionFile + sizeof(void *)]{};
  void *m_instance = nullptr;
};

} // namespace astrobot::test
