#pragma once

#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Menu::map {
inline constexpr int kRoomTextColumns = 16;
[[nodiscard]] std::expected<void, std::string> ShowLiveMapRoomName(
    std::string_view area, std::span<const Content::TextToken> name);
[[nodiscard]] std::expected<void, std::string> ShowLivePalingCaption();
// Room names end with the scene. The Paling survives a module reset until
// dismissal, replacement or a cold session; non-map pages are unrelated.
void ClearLiveMapText(bool cold);
}  // namespace VS::Menu::map
