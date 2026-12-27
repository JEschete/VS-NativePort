#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/MenuText.hpp"

namespace VS::Extract {
struct IndexedText {
  std::size_t offset;
  std::size_t bytes;
  std::span<const std::string_view> ids;
  std::span<const std::string_view> strings{};
  std::span<const std::string_view> numbers{};
};
inline constexpr IndexedText kStatusTable{
    0x4C48,
    3132,
    Content::kStatusTextIds,
    Content::kConditionRoles,
};

inline constexpr IndexedText kScoreChoiceTable{
    0x5D20,
    66,
    Content::kScoreChoices,
};

[[nodiscard]] std::expected<void, std::string> ConvertMenuText(
    const std::filesystem::path& root, bool force);

// Offsets relative to the section, in halfwords. Only reviewed sections
// ending at the final string's alignment byte belong here.
[[nodiscard]] std::expected<Content::JsonDocument, std::string>
DecodeIndexedText(const IndexedText& definition,
                  std::span<const std::byte> section);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeIndexedText(const IndexedText& definition,
                  const Content::JsonDocument& strings);
}  // namespace VS::Extract
