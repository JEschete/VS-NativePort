#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Content/CompactFont.hpp"
#include "Content/SystemImages.hpp"
#include "Extract/CompactFontConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/SystemImageConversion.hpp"
#include "Extract/VariableFontConversion.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace fs = std::filesystem;
using VS::test_support::ReadTestFile;
using VS::test_support::ScratchDataRoot;

template <typename T>
T Checked(std::expected<T, std::string> result) {
  if (!result) FAIL(result.error());
  return std::move(*result);
}

content::CompactFontAsset Reload(const fs::path& root) {
  const auto manifest = Checked(content::LoadConversionManifest(root));
  if (!manifest) FAIL("missing compact font manifest");
  return Checked(content::LoadCompactFont(root, *manifest));
}

std::string Publish(const ScratchDataRoot& data) {
  const auto disc = fs::path("Native") / "data" / "disc";
  if (!fs::exists(disc / content::kFontMetricsSource)) {
    SKIP("No extracted compact font");
  }
  const auto battle = ReadTestFile(disc / content::kFontMetricsSource);
  const auto art = ReadTestFile(disc / content::kSystemArtSource);
  const auto loading = ReadTestFile(disc / content::kLoadingArtSource);
  data.Write("disc/BATTLE/BATTLE.PRG", battle);
  data.Write("disc/BATTLE/SYSTEM.DAT", art);
  data.Write("disc/SLUS_010.40", loading);
  data.Write(content::DataStore::ManifestName,
             std::format("lba\tsize\tform\tpath\n"
                         "100\t{}\traw\tBATTLE/BATTLE.PRG\n"
                         "500\t{}\traw\tBATTLE/SYSTEM.DAT\n"
                         "650\t{}\traw\tSLUS_010.40\n",
                         battle.size(), art.size(), loading.size()));
  Checked(extract::ConvertDiscSystemImages(data.Root(), false));
  const auto converted = extract::ConvertCompactFont(data.Root(), false);
  if (!converted) FAIL(converted.error());
  return battle;
}

std::string PublishFonts(const ScratchDataRoot& data) {
  const auto battle = Publish(data);
  const auto saved = extract::ConvertVariableFont(data.Root(), false);
  if (!saved) FAIL(saved.error());
  return battle;
}

content::JsonDocument VariableDocument(const fs::path& root) {
  const auto text = ReadTestFile(root / content::kVariableFontPath);
  return Checked(content::ParseJsonText(std::as_bytes(std::span(text)),
                                        content::kVariableFontPath));
}
}  // namespace

TEST_CASE(
    "Variable font retains both original advance banks without expansion words",
    "[variable-font][extract]") {
  const ScratchDataRoot data("test-variable-font");
  const auto original = PublishFonts(data);
  data.Open();
  const auto widths = Checked(content::LoadLiveVariableFont());
  const auto bytes = Checked(extract::EncodeVariableMetrics(widths));
  CHECK(std::ranges::equal(bytes,
                           std::as_bytes(std::span(original))
                               .subspan(extract::kVariableMetricsOffset, 380)));
  CHECK(widths.back() == 0);
  const auto& root = data.Root();
  const auto manifest = ReadTestFile(root / content::kConversionManifestName);
  const auto file = ReadTestFile(root / content::kVariableFontPath);
  REQUIRE(extract::ConvertVariableFont(root, false));
  CHECK(ReadTestFile(root / content::kVariableFontPath) == file);
  CHECK(ReadTestFile(root / content::kConversionManifestName) == manifest);
}

namespace {
void EditVariableAdvances(const ScratchDataRoot& data) {
  auto doc = VariableDocument(data.Root());
  // random.Random("498:variable-font:1").sample(sorted(glyphs), 5).
  auto& glyphs = doc["glyphs"];
  glyphs["#"]["base"] = 9;
  glyphs["1"]["alternate"] = 300;
  glyphs["\xC3\x94"]["base"] = 8;
  glyphs["q"]["alternate"] = 11;
  glyphs["\""]["base"] = 7;
  data.Write(content::kVariableFontPath, content::FormatJsonText(doc));
  REQUIRE(extract::ConvertVariableFont(data.Root(), false));
}
}  // namespace

TEST_CASE(
    "Five seeded variable advances survive import and scoped live binding",
    "[variable-font][extract]") {
  const ScratchDataRoot data("test-variable-font");
  PublishFonts(data);
  data.Open();
  const auto stock = Checked(content::LoadLiveVariableFont());
  const VS::Render::ScopedLiveVariableFont outer(stock);
  EditVariableAdvances(data);
  data.Open();
  const auto edited = Checked(content::LoadLiveVariableFont());
  {
    const VS::Render::ScopedLiveVariableFont inner(edited);
    const auto advances = VS::Render::LiveVariableFontGlyphWidths();
    const auto read = [&](std::uint32_t glyph, std::uint8_t bank) {
      return VS::Render::VariableWidthGlyphAdvance({.table_select = bank},
                                                   advances, glyph);
    };
    CHECK(read(146, 0) == 9);
    CHECK(read(1, 1) == 300);
    CHECK(read(78, 0) == 8);
    CHECK(read(52, 1) == 11);
    CHECK(read(145, 0) == 7);
    CHECK_FALSE(extract::EncodeVariableMetrics(edited));
  }
  CHECK(std::ranges::equal(VS::Render::LiveVariableFontGlyphWidths(), stock));
}

TEST_CASE(
    "Variable font refuses malformed metrics without touching either owner",
    "[variable-font][extract]") {
  const ScratchDataRoot data("test-variable-font");
  PublishFonts(data);
  const auto& root = data.Root();
  const auto compact = ReadTestFile(root / content::kCompactFontPath);
  const auto manifest = ReadTestFile(root / content::kConversionManifestName);
  auto json = VariableDocument(root);
  SECTION("missing glyph") { json["glyphs"].erase("A"); }
  SECTION("invalid advance") { json["glyphs"]["A"]["alternate"] = -2; }
  SECTION("space is a fixed step") { json["glyphs"][" "]["base"] = 9; }
  SECTION("missing continuation frame") { json["continuation"].erase("early"); }
  SECTION("foreign atlas") { json["image"] = "image.system.secondary-font"; }
  const auto edited = content::FormatJsonText(json);
  data.Write(content::kVariableFontPath, edited);
  CHECK_FALSE(extract::ConvertVariableFont(root, false));
  CHECK(ReadTestFile(root / content::kVariableFontPath) == edited);
  CHECK(ReadTestFile(root / content::kCompactFontPath) == compact);
  CHECK(ReadTestFile(root / content::kConversionManifestName) == manifest);
}

TEST_CASE("Variable import rejects unexpected blank widths and trailing bytes",
          "[variable-font]") {
  extract::VariableMetricsBytes bytes;
  bytes.fill(std::byte{6});
  std::fill_n(bytes.begin() + 189 + 107, 27, std::byte{12});
  bytes.at(378) = bytes.at(379) = std::byte{};
  REQUIRE(extract::DecodeVariableMetrics(bytes));
  CHECK_FALSE(extract::DecodeVariableMetrics(std::span(bytes).first(379)));
  SECTION("reserved blank") { bytes.at(108) = std::byte{8}; }
  SECTION("padding") { bytes.back() = std::byte{1}; }
  CHECK_FALSE(extract::DecodeVariableMetrics(bytes));
}

TEST_CASE("Compact font reproduces every packed width cell and capital pair",
          "[compact-font][extract]") {
  const ScratchDataRoot data("test-compact-font");
  const auto battle = Publish(data);
  const auto& root = data.Root();
  const auto font = Reload(root);
  const auto bytes = Checked(extract::EncodeCompactMetrics(font.metrics));
  const auto original = std::as_bytes(std::span(battle))
                            .subspan(extract::kCompactMetricsOffset,
                                     extract::kCompactMetricsBytes);
  CHECK(std::ranges::equal(bytes, original));
  CHECK(font.metrics.trims.at('V' - 'A') == 2);
  CHECK(font.metrics.trims.at(content::kCompactCapitals) == 1);
  CHECK(font.metrics.glyphs.at('*' - ' ').y == 75);
  CHECK(font.metrics.glyphs.at('*' - ' ').height == 11);
  const auto manifest = ReadTestFile(root / content::kConversionManifestName);
  REQUIRE(extract::ConvertCompactFont(root, false));
  CHECK(ReadTestFile(root / content::kConversionManifestName) == manifest);
}

namespace {
std::string EditedFont(const fs::path& root) {
  const auto original = ReadTestFile(root / content::kCompactFontPath);
  auto json = Checked(content::ParseJsonText(std::as_bytes(std::span(original)),
                                             content::kCompactFontPath));
  // random.Random("498:compact-font:1").sample(sorted(glyphs), 5).
  auto& glyphs = json["font"]["glyphs"];
  glyphs["M"]["advance"] = 19;
  glyphs[","]["x"] = 245;
  glyphs[" "]["visible"] = false;
  glyphs["2"]["width"] = 7;
  glyphs["5"]["y"] = 77;
  json["kerning"]["MA"] = 5;
  return content::FormatJsonText(json);
}
}  // namespace

TEST_CASE("Five seeded compact glyph edits survive reimport without repacking",
          "[compact-font][extract]") {
  const ScratchDataRoot data("test-compact-font");
  Publish(data);
  const auto& root = data.Root();
  const auto edited = EditedFont(root);
  data.Write(content::kCompactFontPath, edited);
  REQUIRE(extract::ConvertCompactFont(root, false));
  CHECK(ReadTestFile(root / content::kCompactFontPath) == edited);
  const auto loaded = Reload(root);
  const auto& cells = loaded.metrics.glyphs;
  CHECK(cells.at('M' - ' ').advance == 19);
  CHECK(cells.at(',' - ' ').x == 245);
  CHECK_FALSE(cells.front().visible);
  CHECK(cells.at('2' - ' ').width == 7);
  CHECK(cells.at('5' - ' ').y == 77);
  CHECK(loaded.metrics.trims.at(('M' - 'A') * content::kCompactCapitals) == 5);
  CHECK_FALSE(extract::EncodeCompactMetrics(loaded.metrics));
}

TEST_CASE("Compact font refuses lossy imports and preserves authored files",
          "[compact-font][extract]") {
  const ScratchDataRoot data("test-compact-font");
  auto battle = Publish(data);
  const auto& root = data.Root();
  const auto manifest = ReadTestFile(root / content::kConversionManifestName);
  const auto original = EditedFont(root);
  data.Write(content::kCompactFontPath, original);
  bool force = true;
  SECTION("truncated metrics") {
    battle.resize(extract::kCompactMetricsOffset +
                  extract::kCompactMetricsBytes - 1);
  }
  SECTION("unexpected padding") {
    battle.at(extract::kCompactMetricsOffset + 169) = 1;
  }
  SECTION("source changed under an edit") {
    battle.back() ^= 1;
    force = false;
  }
  SECTION("stale system art") {
    data.Write("disc/BATTLE/SYSTEM.DAT", "different");
  }
  data.Write("disc/BATTLE/BATTLE.PRG", battle);
  CHECK_FALSE(extract::ConvertCompactFont(root, force));
  CHECK(ReadTestFile(root / content::kCompactFontPath) == original);
  CHECK(ReadTestFile(root / content::kConversionManifestName) == manifest);
}

TEST_CASE("Compact font refuses to overwrite an unowned file even with force",
          "[compact-font][extract]") {
  const ScratchDataRoot data("test-compact-font");
  Publish(data);
  const auto& root = data.Root();
  const auto path = root / content::kConversionManifestName;
  auto previous = Checked(content::LoadConversionManifest(root));
  if (!previous) FAIL("missing manifest");
  std::erase_if(previous->outputs, [](const auto& entry) {
    return entry.id == content::kCompactFontId;
  });
  REQUIRE(extract::WriteConversionManifest(root, *previous));
  const auto changed = ReadTestFile(path);
  data.Write(content::kCompactFontPath, "foreign");
  CHECK_FALSE(extract::ConvertCompactFont(root, true));
  CHECK(ReadTestFile(root / content::kCompactFontPath) == "foreign");
  CHECK(ReadTestFile(path) == changed);
}

TEST_CASE("Compact font refuses invalid glyphs and ambiguous pair adjustments",
          "[compact-font]") {
  extract::CompactMetricsBytes bytes{};
  bytes.at(172 + 16) = std::byte{0x50};
  auto json = Checked(extract::DecodeCompactMetrics(bytes));
  content::NativeImage hud;
  hud.width = 256;
  hud.height = 224;
  const auto good = content::FormatJsonText(json);
  REQUIRE(content::ParseCompactFont(std::as_bytes(std::span(good)), hud));
  auto& glyphs = json["font"]["glyphs"];
  SECTION("alignment control") {
    const auto glyph = glyphs.at("A");
    glyphs["#"] = glyph;
  }
  SECTION("rectangle past the atlas") { glyphs["A"]["x"] = 252; }
  SECTION("wrong palette") { json["palette_row"] = 0; }
  SECTION("malformed pair") { json["kerning"]["A"] = 1; }
  SECTION("unbound second glyph") { json["kerning"]["AB"] = 1; }
  SECTION("nonpositive advance") { json["kerning"]["AA"] = 5; }
  SECTION("fractional distance") { json["kerning"]["AA"] = 1.5; }
  SECTION("duplicate pair") { json["kerning"]["AA"] = 1; }
  auto text = content::FormatJsonText(json);
  if (json["kerning"].contains("AA") && json["kerning"]["AA"] == 1) {
    text = VS::test_support::ReplacedOnce(text, "\"AA\": 1",
                                          "\"AA\": 1, \"AA\": 2");
  }
  CHECK_FALSE(content::ParseCompactFont(std::as_bytes(std::span(text)), hud));
}
