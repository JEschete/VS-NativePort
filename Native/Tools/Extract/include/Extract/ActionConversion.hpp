#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/EffectPackages.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {
inline constexpr std::size_t kActionSourceOffset = 0x3C1DC;
inline constexpr std::size_t kActionRecordBytes = 52;
inline constexpr std::size_t kActionNameBytes = 24;
using ActionNameBytes = std::array<std::byte, kActionNameBytes>;
[[nodiscard]] std::expected<ActionNameBytes, std::string> EncodeActionName(
    std::string_view name, std::string_view id);
inline constexpr std::size_t kActionSourceBytes = 13312;
static_assert(kActionSourceBytes == Content::kActionCount * kActionRecordBytes);
inline constexpr std::string_view kActionImportPath{
    "catalogs/battle/import/actions.json",
};

// Offline source bits the catalog does not keep: the AI flag bits and record
// bits no code reads, the reserved word, and whatever follows the name's
// terminator. The runtime never sees or reconstructs this layout.
struct ActionSourceRecord {
  std::uint8_t unused_ai_bits = 0;
  std::uint8_t reserved_d_bit0 = 0;
  std::int32_t reserved10 = 0;
  std::vector<std::byte> name_tail;
  bool operator==(const ActionSourceRecord&) const = default;
};
template <typename Record>
using PerAction = std::array<Record, Content::kActionCount>;
using ActionSourceRecords = PerAction<ActionSourceRecord>;
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ImportedActions {
  ActionSourceRecords originals;
  Content::ActionCatalog definitions;
  // The package number of every effect id the definitions name.
  Content::EffectIds effects;
};
// The effect id of each package number an action record plays (0 plays
// none): effect.<slug> of the first titled action (by index) that plays it,
// else its scene or timeline role. The effect conversion names its packages by
// it (NameEffectPackages), so the ids the action table names are the ones it
// publishes.
[[nodiscard]] std::expected<Content::EffectIds, std::string> ActionEffectIds(
    const PerAction<std::uint8_t>& numbers, const Content::ActionIds& ids);
// The id ActionEffectIds gives package `number` among `played`, the effects
// an action table plays. Only unknown imports fall back to effect.untitled-NNN.
[[nodiscard]] std::string PlayedEffectId(const Content::EffectIds& played,
                                         std::uint32_t number);
[[nodiscard]] std::expected<ImportedActions, std::string> DecodeActions(
    std::span<const std::byte> bytes);
// DecodeActions of the action table inside SLUS_010.40.
[[nodiscard]] std::expected<ImportedActions, std::string> DecodeDiscActions(
    const SourceFile& executable);
// Refuses extra actions and values the original record would truncate.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ReconstructActionSource(const ImportedActions& imported);
[[nodiscard]] std::string FormatActionProvenance(
    const ImportedActions& imported, std::string_view source_sha256);
[[nodiscard]] std::expected<ActionSourceRecords, std::string>
ParseActionProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscActions(const std::filesystem::path& root, bool force);

struct ActionAuthoringReport {
  std::size_t renamed_columns = 0;
  std::size_t named_values = 0;
  std::size_t written = 0;
};
// Renames legacy column headers and spells numeric enum codes in the authored
// action tables by name, renames effect packages named by asset id or number
// to their effect ids (ActionEffectIds of the root's SLUS_010.40), and
// refreshes the schemas, refusing a rewrite that would change any rule. A
// root without the action tables is left alone.
[[nodiscard]] std::expected<ActionAuthoringReport, std::string>
UpgradeActionAuthoring(const std::filesystem::path& root);
}  // namespace VS::Extract
