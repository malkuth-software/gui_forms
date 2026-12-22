#pragma once

#include <cstdint>

namespace gui_forms::abi1 {

// The calling thread's number in the host, never zero. It is read without
// touching thread-local storage: on macOS and in a loaded ELF library the
// first touch of a thread's storage allocates, and a device's audio thread
// calls this once per block.
[[nodiscard]] std::uint64_t calling_thread_number() noexcept;

} // namespace gui_forms::abi1
