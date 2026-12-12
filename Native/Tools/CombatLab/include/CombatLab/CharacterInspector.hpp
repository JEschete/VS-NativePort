#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "Diagnostics/CharacterInspection.hpp"

namespace VS::combat_lab {
class Canvas;

void DrawCharacterInspector(Canvas& canvas, int actor, std::size_t palette,
                            std::uint64_t tick,
                            std::span<const std::uint32_t> scene,
                            int scene_width, int scene_height,
                            std::string_view message);

[[nodiscard]] std::expected<void, std::string> ExportCharacterInspection(
    const Game::CharacterInspection& character, std::size_t palette,
    std::uint64_t tick, const std::filesystem::path& directory);

}  // namespace VS::combat_lab
