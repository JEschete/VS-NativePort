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

#include "Content/CreditsFontCatalog.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports the staff roll's glyph widths (the first 224 bytes of G00788, at
// ENDING.PRG 0x777C) into catalogs/ending/credits-font.csv. The bytes stay
// offline in the import provenance and rebuild byte for byte; the game reads
// only the catalog. The embedded TIMs that follow them are not part of it.
namespace VS::Extract {
inline constexpr std::size_t kCreditsFontSourceOffset = 0x777C;
inline constexpr std::size_t kCreditsFontSourceBytes{
    Content::kCreditsFontCells,
};
inline constexpr std::string_view kCreditsFontImportPath{
    "catalogs/ending/import/credits-font.json",
};

// Offline source record only: one width byte per cell, in cell order.
struct CreditsFontSource {
  std::array<std::uint8_t, kCreditsFontSourceBytes> widths{};
  bool operator==(const CreditsFontSource&) const = default;
};
struct ImportedCreditsFont {
  CreditsFontSource original;
  Content::CreditsFont definitions;
};

[[nodiscard]] std::expected<CreditsFontSource, std::string>
DecodeCreditsFontSource(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<std::byte> ReconstructCreditsFontSource(
    const CreditsFontSource& source);
[[nodiscard]] std::expected<ImportedCreditsFont, std::string> DecodeCreditsFont(
    std::span<const std::byte> bytes);
[[nodiscard]] std::string FormatCreditsFontProvenance(
    const CreditsFontSource& source, std::string_view source_sha256);
[[nodiscard]] std::expected<CreditsFontSource, std::string>
ParseCreditsFontProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscCreditsFont(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
