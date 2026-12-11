#pragma once

#include <cstddef>
#include <span>

namespace VS::Core {

// The memory the game's own heap (Memory::GameHeap, Core/Memory/HeapLive.hpp)
// manages. On the PS1 it was a fixed RAM range (0x8010C000, 0xF2000 bytes);
// natively it is one aligned block owned by Core. It is larger than the
// original because the structs allocated from it hold 8-byte pointers on x64;
// the heap's block tables live outside it.
inline constexpr std::size_t kGameHeapSize = std::size_t{16} * 1024 * 1024;

[[nodiscard]] std::span<std::byte, kGameHeapSize> GameHeapArena() noexcept;

}  // namespace VS::Core
