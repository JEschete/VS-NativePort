#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
inline constexpr std::string_view kTextCatalogConverter{
    Content::kNativeTextCatalogConverter,
};
inline constexpr auto kTextCatalogId = Content::kNativeTextCatalogId;
inline constexpr std::string_view kTextOwnershipPath{
    "text/strings.import.json",
};

struct TextContribution {
  std::string owner;
  std::string prefix;
  Content::SourceDependency source;
  Content::JsonDocument strings;
  std::vector<Content::SourceDependency> dependencies{};  // sorted, no primary
  std::span<const std::pair<std::string_view, std::string_view>> renames{};
};
struct PreparedTextContribution {
  ConverterBatch batch;
  std::vector<Content::ImageFile> files;
  std::string catalog_json;  // Complete base text, including retained edits.
};
// The sole writer of strings.en.json. Ownership is per ID; unchanged source
// and dependency hashes retain authored strings; force replaces only that
// owner.
[[nodiscard]] std::expected<PreparedTextContribution, std::string>
PrepareTextContribution(const std::filesystem::path& root,
                        const Content::ConversionManifest& previous,
                        const TextContribution& contribution, bool force);
// Merge all source owners before preparing one shared output. Duplicate owners,
// ID collisions and inconsistent hashes for one source are refused atomically.
[[nodiscard]] std::expected<PreparedTextContribution, std::string>
PrepareTextContributions(const std::filesystem::path& root,
                         const Content::ConversionManifest& previous,
                         std::span<const TextContribution> contributions,
                         bool force);
}  // namespace VS::Extract
