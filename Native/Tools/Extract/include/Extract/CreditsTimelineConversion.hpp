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

#include "Content/CreditsTimeline.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports ENDING.PRG's staff roll script (G00787) and the illustrations'
// starting hold times (G00803) into catalogs/ending/credits-timeline.json.
// Both extents stay offline in the import provenance and rebuild byte for
// byte; the game reads only the timeline.
namespace VS::Extract {
inline constexpr std::size_t kCreditsScriptOffset = 0x5BFC;
inline constexpr std::size_t kCreditsScriptBytes = 7040;
inline constexpr std::size_t kCreditsHoldFramesOffset = 0x72FB4;
inline constexpr std::size_t kCreditsHoldFramesBytes{
    Content::kCreditsIllustrationCount * sizeof(std::uint16_t),
};
inline constexpr std::string_view kCreditsTimelineImportPath{
    "catalogs/ending/import/credits-timeline.json",
};

// The original extents, kept offline.
struct CreditsTimelineSource {
  std::vector<std::byte> script;
  std::vector<std::byte> hold_frames;
  bool operator==(const CreditsTimelineSource&) const = default;
};

// The timeline a script and hold table spell, and how many script bytes it
// used (the rest are padding after the end code).
struct ImportedCreditsTimeline {
  Content::CreditsTimeline timeline;
  std::size_t script_bytes = 0;
};

// Refuses an opcode, special or text code the timeline cannot name, and a
// script that does not end.
[[nodiscard]] std::expected<ImportedCreditsTimeline, std::string>
DecodeCreditsTimeline(std::span<const std::byte> script,
                      std::span<const std::byte> hold_frames);
// The original script encoding of `timeline`'s events; refuses a wait or hold
// time the byte script cannot hold.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeCreditsScript(const Content::CreditsTimeline& timeline);
[[nodiscard]] std::string FormatCreditsTimelineProvenance(
    const CreditsTimelineSource& source, std::string_view source_sha256);
[[nodiscard]] std::expected<CreditsTimelineSource, std::string>
ParseCreditsTimelineProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscCreditsTimeline(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
