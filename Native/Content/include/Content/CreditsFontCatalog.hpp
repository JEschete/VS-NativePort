#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"

// The staff roll's font metrics (ENDING.PRG, #62): how wide each glyph of the
// credits font sheet is drawn and how far the pen then advances. The sheet
// holds two banks of 112 cells, 16 texels square and 16 to a row; script code
// 1 selects the first bank and code 2 the second, and character code c of a
// bank draws cell bank * 112 + c - 32, at texel ((cell % 16) * 16,
// (cell / 16) * 16). The renderer computes the cell; the table holds only the
// advance.
namespace VS::Content {

inline constexpr ConverterVersion kCreditsFontConverter{
    kCreditsFontCatalogConverters.front(),
};
inline constexpr std::string_view kCreditsFontSource = "ENDING/ENDING.PRG";
inline constexpr std::string_view kCreditsFontOutputId{
    "catalog.ending.credits-font",
};
inline constexpr std::string_view kCreditsFontPath{
    "catalogs/ending/credits-font.csv",
};
inline constexpr std::string_view kCreditsFontSchemaPath{
    "catalogs/ending/credits-font.schema.json",
};
inline constexpr std::uint8_t kCreditsFontFirstCode = 0x20;
inline constexpr std::size_t kCreditsFontBankCells = 112;
inline constexpr std::size_t kCreditsFontBankCount = 2;
inline constexpr std::size_t kCreditsFontCells{
    kCreditsFontBankCells * kCreditsFontBankCount,
};
inline constexpr std::uint8_t kCreditsFontLastCode{
    kCreditsFontFirstCode + kCreditsFontBankCells - 1,
};
inline constexpr std::size_t kCreditsFontCellSize = 16;
inline constexpr std::size_t kCreditsFontCellColumns = 16;
inline constexpr std::size_t kCreditsFontSheetWidth{
    kCreditsFontCellSize * kCreditsFontCellColumns,
};

enum class CreditsFontBank : std::uint8_t { kFirst, kSecond };

// The cell character code `code` of `bank` draws.
[[nodiscard]] constexpr std::size_t CreditsFontCell(CreditsFontBank bank,
                                                    std::uint8_t code) {
  return (static_cast<std::size_t>(bank) * kCreditsFontBankCells) + code -
         kCreditsFontFirstCode;
}
// The id and readable name the import gives the glyph of `code` in `bank`.
[[nodiscard]] std::string CreditsGlyphIdentity(CreditsFontBank bank,
                                               std::uint8_t code);
[[nodiscard]] std::string CreditsGlyphLabel(std::uint8_t code);

struct CreditsGlyph {
  std::string id;
  CreditsFontBank bank = CreditsFontBank::kFirst;
  std::uint8_t code = kCreditsFontFirstCode;
  // The sprite's width in texels; the pen then moves advance - 1, so 0 draws
  // nothing and steps back one pixel.
  std::uint8_t advance = 0;
  bool operator==(const CreditsGlyph&) const = default;
};

struct CreditsFont {
  // In cell order (CreditsFontCell). A parsed table holds every cell.
  std::vector<CreditsGlyph> glyphs;

  // The cell's advance; none past the table.
  [[nodiscard]] std::optional<int> Advance(std::size_t cell) const;
  bool operator==(const CreditsFont&) const = default;
};

[[nodiscard]] const TableSpec& CreditsFontSpec();
[[nodiscard]] std::vector<CatalogTableSource> CreditsFontCatalogSources();
[[nodiscard]] std::string FormatCreditsFont(const CreditsFont& font);
[[nodiscard]] std::expected<CreditsFont, std::string> ParseCreditsFont(
    std::string_view text);
[[nodiscard]] std::expected<CreditsFont, std::string> LoadCreditsFont(
    const CatalogDatabase& database);

}  // namespace VS::Content
