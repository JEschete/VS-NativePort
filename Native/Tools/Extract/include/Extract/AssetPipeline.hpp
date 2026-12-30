#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "Content/Disc.hpp"

namespace VS::Extract {

using DiscFiles = std::span<const Content::DiscEntry>;
using StagedConverter = std::function<int(const Content::Disc&, DiscFiles,
                                          const std::filesystem::path&)>;

[[nodiscard]] std::expected<void, std::string> StageDisc(
    const std::filesystem::path& cue, const std::filesystem::path& stage);
[[nodiscard]] std::expected<void, std::string> VerifyStage(
    const std::filesystem::path& stage);
[[nodiscard]] std::expected<void, std::string> ConvertStage(
    const std::filesystem::path& stage, const std::filesystem::path& output,
    const StagedConverter& convert);
[[nodiscard]] std::expected<void, std::string> ValidateOutput(
    const std::filesystem::path& output, bool runtime_only);
[[nodiscard]] std::expected<void, std::string> ExportRoomPreview(
    const std::filesystem::path& data, std::string_view room,
    const std::filesystem::path& output);

}  // namespace VS::Extract
