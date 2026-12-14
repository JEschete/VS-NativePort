#include "Menu/MapSceneStorageLive.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

#include "Menu/TextBoxStateLive.hpp"

namespace VS::Menu::map {
void ClearLiveMapTextBorrow(std::span<const std::byte> bytes) {
  if (bytes.empty()) return;
  auto box = ReadLiveTextBox(0);
  const auto address = reinterpret_cast<std::uintptr_t>(box.text);
  const auto first = reinterpret_cast<std::uintptr_t>(bytes.data());
  if (address >= first && address - first < bytes.size()) {
    box.text = nullptr;
    box.state = 0;
    WriteLiveTextBox(0, box);
  }
}
}  // namespace VS::Menu::map
