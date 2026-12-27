#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/MenuText.hpp"
#include "Content/ScoreText.hpp"

namespace VS::Extract {
struct IndexedText {
  std::size_t offset;
  std::size_t bytes;
  std::span<const std::string_view> ids;
  std::span<const std::string_view> strings{};
  std::span<const std::string_view> numbers{};
};
inline constexpr IndexedText kMagicTable{0x2258, 4922, Content::kMagicTextIds};
inline constexpr IndexedText kTeleportTable{
    0x3594,
    2632,
    Content::kTeleportTextIds,
};
inline constexpr auto kMapTables = std::to_array<IndexedText>({
    {0x5BFC, 562, Content::kMapAreaIds},
    {0x5E30, 638, Content::kMapExitIds},
    {0x60B0, 1044, Content::kMapDoorIds},
    {0x64C4, 32, Content::kMapCaptionIds},
});
inline constexpr auto kAbilityTables = std::to_array<IndexedText>({
    {0x1E90, 2082, Content::kAbilityTextIds},
    {0x26D8, 390, Content::kAbilityUnlockIds, Content::kUnlockRoles},
});
inline constexpr IndexedText kBreakArtTable{
    0xC78,
    4230,
    Content::kBreakArtTextIds,
};
inline constexpr IndexedText kStoragePromptTable{
    0x81B0,
    122,
    Content::kStoragePromptIds,
};
inline constexpr IndexedText kTransferTable{
    0x6D2C,
    1046,
    Content::kTransferTextIds,
};
inline constexpr IndexedText kOptionsTable{
    0x2D58,
    2060,
    Content::kOptionsTextIds,
};
inline constexpr IndexedText kRenameTable{
    0x35B4,
    244,
    Content::kRenameTextIds,
    Content::kMenuItemRole,
};
inline constexpr IndexedText kInventoryTable{
    0x6BB8,
    426,
    Content::kInventoryTextIds,
};
inline constexpr IndexedText kLootTable{
    0x7A80,
    644,
    Content::kLootTextIds,
    Content::kMenuItemRole,
};
inline constexpr IndexedText kSetupTable{
    0, 2448, Content::kSetupTextIds, {}, Content::kSlotCountRole,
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

inline constexpr IndexedText kScoreRankTable{
    0x5D64,
    384,
    Content::kScoreRankIds,
};

template <std::size_t Size>
struct ScoreColumns {
  std::array<std::string_view, Size> names{};
  std::array<std::string_view, Size> help{};

  explicit consteval ScoreColumns(
      const std::array<Content::ScoreLabel, Size>& rows) {
    for (std::size_t i = 0; i < Size; ++i) {
      names.at(i) = rows.at(i).name;
      help.at(i) = rows.at(i).help;
    }
  }
};
inline constexpr ScoreColumns kTitleFields{Content::kScoreTitles};
inline constexpr ScoreColumns kStatisticFields{Content::kScoreStatistics};
inline constexpr ScoreColumns kTrialFields{Content::kScoreTrials};
inline constexpr auto kScoreRecordTables = std::to_array<IndexedText>({
    {0x5EE4, 728, kTitleFields.names},
    {0x61BC, 1566, kTitleFields.help},
    {0x67DC, 548, kStatisticFields.names},
    {0x6A00, 920, kStatisticFields.help},
    {0x6D98, 116, kTrialFields.names},
    {0x6E0C, 464, kTrialFields.help},
    {0x6FDC, 146, Content::kScoreMissing},
});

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
