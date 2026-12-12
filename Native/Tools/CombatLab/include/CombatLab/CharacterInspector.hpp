#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>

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

// Writes the glTF animation preview of `model` playing `animation` to `glb`,
// its joint matrices beside it (<glb>.joints.json) and returns its fidelity
// to production posing.
[[nodiscard]] std::expected<std::string, std::string> ExportAnimationPreview(
    std::string_view model, std::string_view animation,
    const std::filesystem::path& glb);

// Compares the preview at `glb` (an edited or re-exported file) with a fresh
// native preview of `model` playing `animation`; the report and whether it
// passed.
[[nodiscard]] std::expected<std::pair<std::string, bool>, std::string>
CheckAnimationPreviewFile(std::string_view model, std::string_view animation,
                          const std::filesystem::path& glb);

}  // namespace VS::combat_lab
