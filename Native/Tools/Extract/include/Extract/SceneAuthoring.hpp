#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogTable.hpp"

namespace VS::Extract {

[[nodiscard]] std::string FormatEditedRows(
    std::vector<Content::CsvRecord> records);

// Stage one reference column without publishing until all owners are ready.
[[nodiscard]] std::expected<std::optional<std::string>, std::string>
RenameColumnIds(std::string_view text, std::string_view path,
                std::string_view column,
                const std::map<std::string, std::string, std::less<>>& renamed);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeSceneEffectIds(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeWeaponShapeIds(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeArchetypeRoles(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeActionRoles(
    const std::filesystem::path& root);

[[nodiscard]] std::expected<std::size_t, std::string> UpgradeAudioRoles(
    const std::filesystem::path& root);

[[nodiscard]] std::map<std::string, std::string, std::less<>>
ImportedEffectRenames();

}  // namespace VS::Extract
