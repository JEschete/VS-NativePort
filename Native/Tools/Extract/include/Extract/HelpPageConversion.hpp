#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/HelpPage.hpp"
#include "Content/JsonText.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// SMALL/HELPnn.HF0 to ui/help/<slug>.json pages and their text.ui.help.<slug>
// strings. HF0 bytes are an import source only: the page names its text by
// id and its illustrations by help-atlas sprite and palette, and the exact
// HF0 is rebuilt only offline, from the resolved page, to prove the import.
namespace VS::Extract {

inline constexpr std::size_t kManualTopicStart = 0x2654;
inline constexpr std::size_t kManualTopicBytes = 978;
[[nodiscard]] std::expected<Content::JsonDocument, std::string>
DecodeManualTopics(std::span<const std::byte> table);
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeManualTopics(const Content::JsonDocument& strings);

struct ImportedHelpPage {
  Content::HelpPageDocument document;
  Content::JsonDocument strings;  // text id -> markup, non-empty lines only
};

// Decodes manual topic `topic`'s HF0 whose SHA-256 is `sha256`. Refuses
// animation state other than a fresh 16-frame blink, colour depths other than
// 16 and 256, tile lists that do not cover their illustration and colours
// beyond 8 bits per channel.
[[nodiscard]] std::expected<ImportedHelpPage, std::string> DecodeHelpPageHf0(
    std::uint32_t topic, std::span<const std::byte> bytes,
    std::string_view sha256);

// The HF0 bytes of `page` (offline provenance only). Refuses blinks other than
// 16 frames, values beyond 16 bits and sections beyond HF0's offset range.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeHelpPageHf0(const Content::HelpPage& page);

// Converts every SMALL/HELPnn.HF0 files.tsv lists, after the help atlases
// (VS.Extract images), into pages and the shared text catalog. Pages whose
// source is unchanged keep their authored edits unless `force`.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertHelpPages(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
