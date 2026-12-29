#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "Content/EventScript.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports the event scripts (#202): every EVENT/NNNN.EVT that holds a script
// into events/event-NNNN.json with dialog roles in the shared text catalog,
// and BATTLE.PRG's built-in subroutine into events/subroutine.json, with
// the JSON Schema. Reserved bits, gaps, padding and dialog operands stay in
// events/import/<id>.json; every output rebuilds its original byte for byte
// before it is published. All-zero EVT files are unused placeholders.
namespace VS::Extract {
// The event number EVENT/NNNN.EVT names, or nothing for another path.
[[nodiscard]] std::optional<std::uint32_t> EventFileNumber(
    std::string_view path);

// One converted event: its document and offline import.
struct ConvertedEvent {
  Content::EventDocument document;
  Content::EventScriptImport import;
};

// Offline decode with inline markup. Refuses a file that does not decode,
// reload through `references` or rebuild exactly.
[[nodiscard]] std::expected<ConvertedEvent, std::string> ConvertEventFile(
    const SourceFile& file, std::string_view id,
    const Content::RoomReferences* references = nullptr,
    const Content::ActionCatalog* actions = nullptr);
[[nodiscard]] std::expected<ConvertedEvent, std::string> ConvertEventSubroutine(
    const SourceFile& battle,
    const Content::RoomReferences* references = nullptr);

// Writes each argument a published catalog under `root` names by its id
// (Content/EventReferences.hpp); the rest stay numbers. Event documents,
// offline imports and any shared dialog contributions publish together.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEvents(const std::filesystem::path& root, bool force);

// Migrate only scene IDs and references in published events and rooms.
[[nodiscard]] std::expected<std::size_t, std::string> UpgradeEventAuthoring(
    const std::filesystem::path& root);
}  // namespace VS::Extract
