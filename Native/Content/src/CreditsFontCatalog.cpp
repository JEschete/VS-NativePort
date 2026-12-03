#include "Content/CreditsFontCatalog.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
constexpr std::array<EnumValue, kCreditsFontBankCount> kBanks{{
    {0, "first"},
    {1, "second"},
}};
// Unicode names of the printable ASCII codes 0x20-0x7E, lowercased.
constexpr std::array<std::string_view, 0x5F> kAsciiNames{
    "space",
    "exclamation-mark",
    "quotation-mark",
    "number-sign",
    "dollar-sign",
    "percent-sign",
    "ampersand",
    "apostrophe",
    "left-parenthesis",
    "right-parenthesis",
    "asterisk",
    "plus-sign",
    "comma",
    "hyphen-minus",
    "full-stop",
    "solidus",
    "digit-0",
    "digit-1",
    "digit-2",
    "digit-3",
    "digit-4",
    "digit-5",
    "digit-6",
    "digit-7",
    "digit-8",
    "digit-9",
    "colon",
    "semicolon",
    "less-than-sign",
    "equals-sign",
    "greater-than-sign",
    "question-mark",
    "commercial-at",
    "capital-a",
    "capital-b",
    "capital-c",
    "capital-d",
    "capital-e",
    "capital-f",
    "capital-g",
    "capital-h",
    "capital-i",
    "capital-j",
    "capital-k",
    "capital-l",
    "capital-m",
    "capital-n",
    "capital-o",
    "capital-p",
    "capital-q",
    "capital-r",
    "capital-s",
    "capital-t",
    "capital-u",
    "capital-v",
    "capital-w",
    "capital-x",
    "capital-y",
    "capital-z",
    "left-square-bracket",
    "reverse-solidus",
    "right-square-bracket",
    "circumflex-accent",
    "low-line",
    "grave-accent",
    "small-a",
    "small-b",
    "small-c",
    "small-d",
    "small-e",
    "small-f",
    "small-g",
    "small-h",
    "small-i",
    "small-j",
    "small-k",
    "small-l",
    "small-m",
    "small-n",
    "small-o",
    "small-p",
    "small-q",
    "small-r",
    "small-s",
    "small-t",
    "small-u",
    "small-v",
    "small-w",
    "small-x",
    "small-y",
    "small-z",
    "left-curly-bracket",
    "vertical-line",
    "right-curly-bracket",
    "tilde",
};
constexpr std::uint8_t kLastAscii = 0x7E;
constexpr std::string_view kGlyphPrefix = "credits-glyph.";

enum FontColumn : std::uint8_t {
  kIdColumn,
  kBankColumn,
  kCodeColumn,
  kAdvanceColumn,
};
constexpr std::array kFontColumns{
    ColumnSpec{.name = "id",
               .type = ColumnType::kId,
               .references = {},
               .description = "Semantic identity."},
    EnumColumn("bank", kBanks,
               "The font bank: script code 1 selects first, code 2 second. "
               "The first bank's cells are rows 0-6 of the credits font "
               "sheet, the second's rows 7-13."),
    ColumnSpec{.name = "code",
               .minimum = kCreditsFontFirstCode,
               .maximum = kCreditsFontLastCode,
               .references = {},
               .description =
                   "The character code (32-143) the script writes. The "
                   "renderer draws cell bank * 112 + code - 32 at texel "
                   "((cell % 16) * 16, (cell / 16) * 16); every code of both "
                   "banks needs one row."},
    ColumnSpec{.name = "advance",
               .minimum = 0,
               .maximum = UINT8_MAX,
               .references = {},
               .description =
                   "The glyph sprite's width in texels; the pen then moves "
                   "advance - 1 pixels, so neighbours overlap by one and 0 "
                   "draws nothing and steps back one. The cell's left texel "
                   "plus advance is at most 256, the sheet's width."},
};
constexpr std::array<std::string_view, 1> kIdKey{"id"};
constexpr TableSpec kFontSpec = {
    .name = "credits-font",
    .description =
        "The staff roll font's advance for every character code of its two "
        "banks; the scrolling credits are measured, centred and drawn from "
        "it.",
    .columns = kFontColumns,
    .key = kIdKey,
};

std::expected<CreditsFont, std::string> FromRows(
    std::span<const TableRow> rows) {
  std::vector<std::optional<CreditsGlyph>> cells(kCreditsFontCells);
  std::vector<std::size_t> lines(kCreditsFontCells);
  std::string_view source = kCreditsFontPath;
  for (const auto& row : rows) {
    source = row.source;
    const CreditsGlyph glyph{
        .id = row.cells[kIdColumn],
        .bank = static_cast<CreditsFontBank>(row.values[kBankColumn]),
        .code = static_cast<std::uint8_t>(row.values[kCodeColumn]),
        .advance = static_cast<std::uint8_t>(row.values[kAdvanceColumn])};
    const auto cell = CreditsFontCell(glyph.bank, glyph.code);
    if (cells[cell]) {
      return std::unexpected(CellError(
          row.source, row.line, "code",
          std::format("{} repeats the {} bank's code of line {}", glyph.code,
                      kBanks.at(static_cast<std::size_t>(glyph.bank)).name,
                      lines[cell])));
    }
    const auto left = (cell % kCreditsFontCellColumns) * kCreditsFontCellSize;
    if (left + glyph.advance > kCreditsFontSheetWidth) {
      return std::unexpected(CellError(
          row.source, row.line, "advance",
          std::format("the cell's left texel {} plus advance {} is past the "
                      "{}-texel sheet",
                      left, glyph.advance, kCreditsFontSheetWidth)));
    }
    cells[cell] = glyph;
    lines[cell] = row.line;
  }
  CreditsFont font;
  font.glyphs.reserve(kCreditsFontCells);
  for (std::size_t cell = 0; cell < cells.size(); ++cell) {
    if (!cells[cell]) {
      const auto bank = cell / kCreditsFontBankCells;
      return std::unexpected(CellError(
          source, 1, "code",
          std::format("the {} bank has no glyph for code {}",
                      kBanks.at(bank).name,
                      (cell % kCreditsFontBankCells) + kCreditsFontFirstCode)));
    }
    font.glyphs.push_back(std::move(*cells[cell]));
  }
  return font;
}
}  // namespace

std::string CreditsGlyphIdentity(CreditsFontBank bank, std::uint8_t code) {
  std::string id(kGlyphPrefix);
  id += kBanks.at(static_cast<std::size_t>(bank)).name;
  id += '.';
  if (code >= kCreditsFontFirstCode && code <= kLastAscii) {
    id += kAsciiNames.at(code - kCreditsFontFirstCode);
  } else {
    id += std::format("code-{:02x}", code);
  }
  return id;
}

std::string CreditsGlyphLabel(std::uint8_t code) {
  if (code == kCreditsFontFirstCode) return "space";
  if (code > kCreditsFontFirstCode && code <= kLastAscii) {
    return std::string(1, static_cast<char>(code));
  }
  return std::format("special {:02X}", code);
}

std::optional<int> CreditsFont::Advance(std::size_t cell) const {
  if (cell >= glyphs.size()) return std::nullopt;
  return glyphs[cell].advance;
}

const TableSpec& CreditsFontSpec() { return kFontSpec; }

std::vector<CatalogTableSource> CreditsFontCatalogSources() {
  return {{kFontSpec, Platform::Utf8Path(kCreditsFontPath)}};
}

std::string FormatCreditsFont(const CreditsFont& font) {
  std::vector<std::vector<std::string>> rows{
      {"id", "display_name", "bank", "code", "advance"}};
  for (const auto& glyph : font.glyphs) {
    rows.push_back({glyph.id, CreditsGlyphLabel(glyph.code),
                    std::string(kBanks.at(static_cast<std::size_t>(glyph.bank))
                                    .name),
                    std::to_string(glyph.code), std::to_string(glyph.advance)});
  }
  return FormatCsv(rows);
}

std::expected<CreditsFont, std::string> ParseCreditsFont(
    std::string_view text) {
  auto rows = ReadTable(kFontSpec, text, kCreditsFontPath);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}

std::expected<CreditsFont, std::string> LoadCreditsFont(
    const CatalogDatabase& database) {
  auto rows = database.Read(kFontSpec);
  if (!rows) return std::unexpected(rows.error());
  return FromRows(*rows);
}
}  // namespace VS::Content
