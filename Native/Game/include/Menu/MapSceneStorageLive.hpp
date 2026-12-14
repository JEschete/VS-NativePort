#pragma once

#include <cstddef>
#include <span>

namespace VS::Menu::map {
// Releases text box 0 when it still shows text inside `bytes`, before the
// bytes are freed.
void ClearLiveMapTextBorrow(std::span<const std::byte> bytes);
}  // namespace VS::Menu::map
