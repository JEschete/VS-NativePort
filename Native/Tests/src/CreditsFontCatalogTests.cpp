#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/CatalogTable.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/CreditsFontConversion.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;

constexpr std::size_t kWidthSteps = 9;
constexpr std::uint8_t kNarrowestWidth = 4;

// An original-shaped source: cell n is 4 + n % 9 texels wide.
extract::CreditsFontSource Original() {
  extract::CreditsFontSource source;
  for (std::size_t cell = 0; cell < source.widths.size(); ++cell) {
    source.widths[cell] =
        static_cast<std::uint8_t>(kNarrowestWidth + (cell % kWidthSteps));
  }
  return source;
}

// The error DecodeCreditsFont gives for `source`; empty when it imports.
std::string ImportRefusal(const extract::CreditsFontSource& source) {
  const auto imported =
      extract::DecodeCreditsFont(extract::ReconstructCreditsFontSource(source));
  return imported ? std::string{} : imported.error();
}

// The error the table gives; empty when it parses.
std::string Refusal(std::string_view text) {
  const auto parsed = content::ParseCreditsFont(text);
  return parsed ? std::string{} : parsed.error();
}

void Source(VS::test_support::ScratchDataRoot& root, std::string_view prefix) {
  const auto widths = extract::ReconstructCreditsFontSource(Original());
  std::string bytes(extract::kCreditsFontSourceOffset, '\0');
  for (const auto byte : widths) bytes += static_cast<char>(byte);
  root.Write(std::string(prefix) + "/disc/ENDING/ENDING.PRG", bytes);
  root.Write(std::string(prefix) + "/files.tsv",
             "lba\tsize\tform\tpath\n24\t" + std::to_string(bytes.size()) +
                 "\traw\tENDING/ENDING.PRG\n");
}

// Converts the original source under `root`/source and narrows 'A' from 10
// to 3 in the converted table; returns the authored table.
std::string AuthoredSource(VS::test_support::ScratchDataRoot& root) {
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscCreditsFont(data, false));
  auto text =
      ReplacedOnce(ReadTestFile(data / content::kCreditsFontPath),
                   "capital-a,A,first,65,10\n", "capital-a,A,first,65,3\n");
  root.Write("source/catalogs/ending/credits-font.csv", text);
  return text;
}

std::filesystem::path ConfiguredData() { return {"Native\\data"}; }

// The configured extracted ENDING.PRG's 224 widths; empty when the disc is
// not extracted.
std::vector<std::byte> ConfiguredWidths() {
  const auto path = ConfiguredData() / "disc" / "ENDING" / "ENDING.PRG";
  if (!std::filesystem::is_regular_file(path)) return {};
  const auto bytes = extract::ReadFileBytes(path);
  if (!bytes || bytes->size() < extract::kCreditsFontSourceOffset +
                                    extract::kCreditsFontSourceBytes) {
    FAIL("configured ENDING.PRG is shorter than the credits glyph widths");
  }
  const auto widths = std::span(*bytes).subspan(
      extract::kCreditsFontSourceOffset, extract::kCreditsFontSourceBytes);
  return {widths.begin(), widths.end()};
}
}  // namespace

TEST_CASE(
    "Credits font import keeps every source byte and names each glyph by "
    "bank and code",
    "[credits-font][content-tables]") {
  const auto source = Original();
  const auto imported =
      extract::DecodeCreditsFont(extract::ReconstructCreditsFontSource(source));
  REQUIRE(imported);
  if (!imported) return;
  const auto& glyphs = imported->definitions.glyphs;
  REQUIRE(glyphs.size() == content::kCreditsFontCells);
  CHECK(glyphs[0].id == "credits-glyph.first.space");
  CHECK(glyphs[33].id == "credits-glyph.first.capital-a");
  CHECK(glyphs[95].id == "credits-glyph.first.code-7f");
  CHECK(glyphs[223].id == "credits-glyph.second.code-8f");
  CHECK_FALSE(imported->definitions.Advance(content::kCreditsFontCells));
}

TEST_CASE("Credits font import places each glyph in its cell with its width",
          "[credits-font][content-tables]") {
  const auto source = Original();
  const auto imported =
      extract::DecodeCreditsFont(extract::ReconstructCreditsFontSource(source));
  REQUIRE(imported);
  if (!imported) return;
  const auto& glyphs = imported->definitions.glyphs;
  REQUIRE(glyphs.size() == content::kCreditsFontCells);
  for (std::size_t cell = 0; cell < glyphs.size(); ++cell) {
    INFO(cell);
    CHECK(content::CreditsFontCell(glyphs[cell].bank, glyphs[cell].code) ==
          cell);
    CHECK(imported->definitions.Advance(cell) == source.widths[cell]);
  }
}

TEST_CASE(
    "Credits font source and provenance round trip and refuse what they "
    "cannot hold",
    "[credits-font][content-tables]") {
  const auto source = Original();
  const auto bytes = extract::ReconstructCreditsFontSource(source);
  const auto decoded = extract::DecodeCreditsFontSource(bytes);
  REQUIRE(decoded);
  if (decoded) CHECK(*decoded == source);
  const auto provenance =
      extract::FormatCreditsFontProvenance(source, std::string(64, 'b'));
  const auto restored =
      extract::ParseCreditsFontProvenance(std::as_bytes(std::span(provenance)));
  REQUIRE(restored);
  if (restored) CHECK(*restored == source);

  // Cell 15's left texel is 240, so 17 runs past the 256-texel sheet.
  auto wide = source;
  wide.widths[15] = 17;
  CHECK(ImportRefusal(wide).contains(
      "the cell's left texel 240 plus advance 17 is past the 256-texel "
      "sheet"));
  CHECK_FALSE(extract::DecodeCreditsFontSource(std::span(bytes).first(223)));
  const auto moved =
      ReplacedOnce(provenance, "\"byte_offset\": 30588", "\"byte_offset\": 1");
  CHECK_FALSE(
      extract::ParseCreditsFontProvenance(std::as_bytes(std::span(moved))));
}

TEST_CASE("Credits font table formats and parses the imported glyphs",
          "[credits-font][content-tables]") {
  const auto imported = extract::DecodeCreditsFont(
      extract::ReconstructCreditsFontSource(Original()));
  REQUIRE(imported);
  if (!imported) return;
  const auto table = content::FormatCreditsFont(imported->definitions);
  CHECK(
      table.starts_with("id,display_name,bank,code,advance\n"
                        "credits-glyph.first.space,space,first,32,4\n"
                        "credits-glyph.first.exclamation-mark,!,first,33,5\n"));
  CHECK(table.contains("credits-glyph.first.code-7f,special 7F,first,127,"));
  const auto parsed = content::ParseCreditsFont(table);
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == imported->definitions);
}

TEST_CASE("Committed credits font schema matches the authoring contract",
          "[credits-font][content-tables]") {
  auto schema = ReadTestFile(
      "Native\\Content\\schemas\\catalogs\\ending\\credits-font.schema.json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatTableSchema(content::CreditsFontSpec()));
}

TEST_CASE("Credits font table refuses what the staff roll cannot draw",
          "[credits-font]") {
  const auto imported = extract::DecodeCreditsFont(
      extract::ReconstructCreditsFontSource(Original()));
  REQUIRE(imported);
  if (!imported) return;
  const auto valid = content::FormatCreditsFont(imported->definitions);
  REQUIRE(Refusal(valid).empty());
  const auto edited = [&valid](std::string_view from, std::string_view to) {
    return Refusal(ReplacedOnce(valid, from, to));
  };

  // A repeated code leaves its original code without a glyph.
  CHECK(edited("credits-glyph.first.capital-b,B,first,66,",
               "credits-glyph.first.capital-b,B,first,65,")
            .contains("65 repeats the first bank's code of line 35"));
  CHECK(edited("\ncredits-glyph.second.tilde,~,second,126,12\n", "\n")
            .contains("the second bank has no glyph for code 126"));
  // Cell 47 ('O') sits at texel 240.
  CHECK(edited("credits-glyph.first.capital-o,O,first,79,6",
               "credits-glyph.first.capital-o,O,first,79,17")
            .contains("left texel 240 plus advance 17 is past the 256-texel "
                      "sheet"));
  CHECK_FALSE(edited("credits-glyph.first.capital-a,A,first,65,",
                     "credits-glyph.first.capital-a,A,first,144,")
                  .empty());
  CHECK_FALSE(edited("credits-glyph.first.capital-a,A,first,65,10",
                     "credits-glyph.first.capital-a,A,first,65,256")
                  .empty());
  CHECK_FALSE(edited("credits-glyph.first.capital-a,A,first,",
                     "credits-glyph.first.capital-a,A,third,")
                  .empty());
  CHECK(
      edited("credits-glyph.first.capital-b,", "credits-glyph.first.capital-a,")
          .contains("repeats the key"));
}

TEST_CASE(
    "Credits font converter preserves ownership edits and repairs a missing "
    "schema",
    "[credits-font]") {
  VS::test_support::ScratchDataRoot root("test-credits-font");
  const auto text = AuthoredSource(root);
  const auto data = root.Root() / "source";
  const auto csv = data / content::kCreditsFontPath;
  const auto stamp = std::filesystem::last_write_time(csv);
  std::filesystem::remove(data / content::kCreditsFontSchemaPath);
  REQUIRE(extract::ConvertDiscCreditsFont(data, false));
  CHECK(ReadTestFile(csv) == text);
  CHECK(std::filesystem::last_write_time(csv) == stamp);
  CHECK(
      std::filesystem::is_regular_file(data / content::kCreditsFontSchemaPath));
  const auto repeat = extract::ConvertDiscCreditsFont(data, false);
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->unchanged == 1);
  Source(root, "foreign");
  root.Write("foreign/catalogs/ending/credits-font.csv", "not owned");
  CHECK_FALSE(extract::ConvertDiscCreditsFont(root.Root() / "foreign", true));
}

TEST_CASE("Credits font converter publishes authored advances to the store",
          "[credits-font]") {
  VS::test_support::ScratchDataRoot root("test-credits-font");
  AuthoredSource(root);
  const auto data = root.Root() / "source";
  std::filesystem::remove(data / content::kCreditsFontSchemaPath);
  REQUIRE(extract::ConvertDiscCreditsFont(data, false));
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::Open(data);
  REQUIRE(opened);
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* font = store->CreditsFontMetrics();
  REQUIRE(font != nullptr);
  CHECK(font->Advance(33) == 3);
  CHECK(font->Advance(34) == 11);
}

TEST_CASE(
    "Credits font converter refuses stale sources without replacing authored "
    "data",
    "[credits-font]") {
  VS::test_support::ScratchDataRoot root("test-credits-font");
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscCreditsFont(data, false));
  const auto csv = data / content::kCreditsFontPath;
  const auto original = ReadTestFile(csv);
  auto source = ReadTestFile(data / "disc/ENDING/ENDING.PRG");
  source.front() = 'x';
  root.Write("source/disc/ENDING/ENDING.PRG", source);
  CHECK_FALSE(extract::ConvertDiscCreditsFont(data, false));
  CHECK(ReadTestFile(csv) == original);
}

TEST_CASE(
    "Credits font configured disc and persisted provenance reload the "
    "original widths exactly",
    "[credits-font][content-tables][extract]") {
  const auto widths = ConfiguredWidths();
  if (widths.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = extract::DecodeCreditsFont(widths);
  REQUIRE(imported);
  if (!imported) return;
  CHECK(std::ranges::equal(
      extract::ReconstructCreditsFontSource(imported->original), widths));
  for (std::size_t cell = 0; cell < widths.size(); ++cell) {
    INFO(cell);
    CHECK(imported->definitions.Advance(cell) ==
          std::to_integer<int>(widths[cell]));
  }
  // The space is 6 texels and 'A' 9.
  CHECK(imported->definitions.glyphs[0].advance == 6);
  CHECK(imported->definitions.glyphs[33].advance == 9);
}

TEST_CASE("Credits font configured provenance restores the original widths",
          "[credits-font][content-tables][extract]") {
  const auto widths = ConfiguredWidths();
  if (widths.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = extract::DecodeCreditsFont(widths);
  REQUIRE(imported);
  if (!imported) return;
  const auto provenance = extract::ReadFileBytes(
      ConfiguredData() / extract::kCreditsFontImportPath);
  REQUIRE(provenance);
  if (!provenance) return;
  const auto restored = extract::ParseCreditsFontProvenance(*provenance);
  REQUIRE(restored);
  if (restored) CHECK(*restored == imported->original);
}

TEST_CASE("Credits font configured data store publishes the original widths",
          "[credits-font][content-tables][extract]") {
  const auto widths = ConfiguredWidths();
  if (widths.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = extract::DecodeCreditsFont(widths);
  REQUIRE(imported);
  if (!imported) return;
  content::DataStore::ScopedOverride restore;
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data does not open");
  }
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* published = store->CreditsFontMetrics();
  REQUIRE(published != nullptr);
  CHECK(*published == imported->definitions);
}
