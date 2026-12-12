#pragma once

#include <cstdint>

namespace gui_forms::detail {

// Page requests are asynchronous. The browser owns scheduling. The table
// owns the path until completion, then takes ownership of the malloc block.
void start_page_fetch(std::uint32_t id, const char* path, int delay_ms);
[[nodiscard]] bool on_page_thread() noexcept;
void page_file_arrived(int id, void* data, int size);

} // namespace gui_forms::detail
