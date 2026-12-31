#include "guest_memory.h"

#include <sys/uio.h>
#include <unistd.h>

namespace astrobot::guest {

bool read(std::uint64_t address, std::span<std::byte> target) noexcept {
  const iovec local{.iov_base = target.data(), .iov_len = target.size()};
  const iovec remote{.iov_base =
                         reinterpret_cast<void *>(address), // NOLINT(performance-no-int-to-ptr)
                     .iov_len = target.size()};
  return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) ==
         static_cast<ssize_t>(target.size());
}

} // namespace astrobot::guest
