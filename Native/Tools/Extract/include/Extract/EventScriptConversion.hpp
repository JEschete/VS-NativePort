#pragma once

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
// into events/event-NNNN.json, and BATTLE.PRG's built-in subroutine into
// events/subroutine.json, with the JSON Schema. What the canonical encoding
// does not reproduce (reserved bits, gaps, padding) stays offline in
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

// Refuses a file that does not decode, reload or rebuild exactly. The
// document reloads through `references` (the ids it is written with).
[[nodiscard]] std::expected<ConvertedEvent, std::string> ConvertEventFile(
    const SourceFile& file, std::string_view id,
    const Content::RoomReferences* references = nullptr);
[[nodiscard]] std::expected<ConvertedEvent, std::string> ConvertEventSubroutine(
    const SourceFile& battle,
    const Content::RoomReferences* references = nullptr);

// Writes each argument a published catalog under `root` names by its id
// (Content/EventReferences.hpp); the rest stay numbers.

[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEvents(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
