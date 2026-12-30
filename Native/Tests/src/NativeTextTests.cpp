#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"
#include "Content/LearningCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Extract/BattleNoticeConversion.hpp"
#include "Extract/EnemyGraphConversion.hpp"
#include "Extract/EnemyIdentityPolicy.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/IndexedText.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/TextContribution.hpp"
#include "Extract/ZudConversion.hpp"
#include "Render/NativeTextDraw.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/TextureInstance.hpp"
#include "Save/NativeFileText.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/ZoneTemplates.hpp"

namespace {
namespace text = VS::Content;
namespace render = VS::Render;
std::span<const std::byte> Bytes(std::string_view value) {
  return std::as_bytes(std::span(value));
}
text::NativeFont Font() {
  text::NativeFont font{"font.test", "image.test", 12, {}};
  for (char c = ' '; c <= '~'; ++c) {
    font.glyphs.emplace(std::string(1, c),
                        text::GlyphMetric{0, 0, 12, 12, 6, c != ' '});
  }
  return font;
}
}  // namespace

TEST_CASE("Native text parses Unicode and typed instant controls",
          "[native-text]") {
  auto parsed = text::ParseNativeText("A\xC3\xA9{{}}\n{btn:circle}{value:slot}",
                                      "text.test");
  REQUIRE(parsed);
  CHECK(parsed->size() == 7);
  CHECK((*parsed)[1].identity == "\xC3\xA9");
  CHECK((*parsed)[4].kind == text::TextTokenKind::kNewline);
  CHECK((*parsed)[5].identity == "{btn:circle}");
  CHECK((*parsed)[6].kind == text::TextTokenKind::kArgument);
}

TEST_CASE("Native text rejects unsupported meanings and malformed Unicode",
          "[native-text]") {
  for (const auto input : {"{wait:30}", "{confirm}", "{font:unknown}",
                           "{value:}", "{", "}", "\xC0\xAF", "\xED\xA0\x80"}) {
    auto result = text::ParseNativeText(input, "text.invalid");
    INFO(input);
    REQUIRE_FALSE(result);
    CHECK(result.error().find("text.invalid: text byte 0") !=
          std::string::npos);
  }
}

TEST_CASE("Native text formats the markup it parses from", "[native-text]") {
  constexpr std::string_view kMarkup =
      "A\xC3\xA9{{}} b\n{btn:circle}{spacing:6}{value:slot}{level}";
  const auto parsed =
      VS::test_support::Required(text::ParseNativeText(kMarkup, "text.test"));
  const auto markup =
      VS::test_support::Required(text::FormatNativeText(parsed, "text.test"));
  CHECK(markup == kMarkup);
  for (const auto& glyph : {std::string("\n"), std::string("ab"),
                            std::string("{btn:unknown}"), std::string()}) {
    const std::array token{text::TextToken{.identity = glyph}};
    INFO(glyph);
    const auto refused = text::FormatNativeText(token, "text.bad");
    REQUIRE_FALSE(refused);
    CHECK(refused.error().starts_with("text.bad: "));
  }
}

TEST_CASE("Native palette markup selects per-glyph CLUT rows",
          "[native-text]") {
  constexpr std::string_view kMarkup =
      "A{palette:slot=1,bank=current}BC"
      "{palette:slot=2,bank=current}D";
  const auto parsed = VS::test_support::Required(
      text::ParseNativeText(kMarkup, "text.palette"));
  CHECK(VS::test_support::Required(
            text::FormatNativeText(parsed, "text.palette")) == kMarkup);

  const auto layout = VS::test_support::Required(
      render::LayoutNativeText(parsed, Font(), {100, 12, 1}));
  REQUIRE(layout.glyphs.size() == 4);
  CHECK(layout.glyphs[0].palette == 0);
  CHECK(layout.glyphs[1].palette == 1);
  CHECK(layout.glyphs[2].palette == 1);
  CHECK(layout.glyphs[3].palette == 2);
  CHECK(layout.width == 30);
  CHECK(layout.height == 12);
  for (const auto input :
       {"{palette:slot=4,bank=current}", "{palette:slot=1,bank=upper}",
        "{palette:slot=x,bank=current}"}) {
    CHECK_FALSE(text::ParseNativeText(input, "text.palette.invalid"));
  }
}

TEST_CASE(
    "Native menu rows scroll whole cells and retain prior palette changes",
    "[native-text][native-ui-text]") {
  const auto tokens = VS::test_support::Required(text::ParseNativeText(
      "A{palette:slot=1,bank=current}B{spacing:6}C", "item.name"));
  const auto font = Font();
  const auto first = VS::test_support::Required(
      render::LayoutNativeTextRow(tokens, font, 18, 0, 3));
  REQUIRE(first.layout.glyphs.size() == 2);
  CHECK(first.layout.glyphs.front().palette == 3);
  CHECK(first.layout.glyphs.back().palette == 1);
  CHECK(first.next_token == 1);
  const auto second = VS::test_support::Required(
      render::LayoutNativeTextRow(tokens, font, 18, first.next_token, 3));
  CHECK(second.next_token == 3);
  const auto last = VS::test_support::Required(
      render::LayoutNativeTextRow(tokens, font, 18, second.next_token, 3));
  REQUIRE(last.layout.glyphs.size() == 1);
  CHECK(last.layout.glyphs.front().x == 6);
  CHECK(last.layout.glyphs.front().palette == 1);
  CHECK(last.next_token == 0);
}

TEST_CASE("Native menu rows reach the tail without byte limits or wrapping",
          "[native-text][native-ui-text]") {
  const auto font = Font();
  const auto tokens = VS::test_support::Required(
      text::ParseNativeText(std::string(300, 'A') + "B", "item.name"));
  std::size_t start = 0;
  std::size_t steps = 0;
  bool inside = true;
  do {
    const auto window = VS::test_support::Required(
        render::LayoutNativeTextRow(tokens, font, 24, start, 0));
    inside = inside && window.layout.width == 24 &&
             window.layout.height == 12 && window.layout.glyphs.size() == 3;
    start = window.next_token;
    ++steps;
  } while (start != 0 && steps <= tokens.size());
  CHECK(steps == 299);
  CHECK(inside);
  CHECK_FALSE(render::LayoutNativeTextRow(tokens, font, 11, 0, 0));
  CHECK_FALSE(
      render::LayoutNativeTextRow(tokens, font, 24, tokens.size() + 1, 0));
  CHECK_FALSE(render::LayoutNativeTextRow(tokens, font, 24, 0, 4));
  for (const auto bad : {"AA\nB", "AA{value:name}", "AA{btn:circle}"}) {
    const auto invalid =
        VS::test_support::Required(text::ParseNativeText(bad, "item.invalid"));
    CHECK_FALSE(render::LayoutNativeTextRow(invalid, font, 12, 0, 0));
  }
}

TEST_CASE(
    "Native spacing preserves pixel units through binding and scaled layout",
    "[native-text]") {
  const auto parsed = VS::test_support::Required(text::ParseNativeText(
      "A{spacing:9}{value:letter}{spacing:14}", "text.spaced"));
  CHECK(parsed.at(1).advance == 9);
  const auto bound = VS::test_support::Required(text::BindNativeText(
      parsed, {{"letter", std::string("B")}}, "text.spaced"));
  const auto layout = VS::test_support::Required(
      render::LayoutNativeText(bound, Font(), {100, 30, 1.5}));
  REQUIRE(layout.glyphs.size() == 2);
  CHECK(layout.glyphs.at(1).x == 22.5);
  CHECK(layout.width == 52.5);
  CHECK(layout.height == 18);
  const auto wide = VS::test_support::Required(
      text::ParseNativeText("{spacing:300}A", "text.wide"));
  const auto wide_layout = VS::test_support::Required(
      render::LayoutNativeText(wide, Font(), {320, 12, 1}));
  CHECK(wide_layout.glyphs.at(0).x == 300);
}

TEST_CASE("Native spacing rejects malformed units and respects word wrapping",
          "[native-text]") {
  for (const auto input : {"{spacing:}", "{spacing:-1}", "{spacing:+1}",
                           "{spacing:1x}", "{spacing:4294967296}"}) {
    const auto refused = text::ParseNativeText(input, "text.invalid");
    if (refused) FAIL("Invalid spacing accepted");
    CHECK(refused.error().contains("text.invalid: text byte 0:"));
  }
  const auto value = VS::test_support::Required(
      text::ParseNativeText("AA{spacing:6}BB", "text.wrap"));
  const auto layout = VS::test_support::Required(
      render::LayoutNativeText(value, Font(), {30, 24, 1}));
  CHECK(layout.glyphs.at(2).x == 0);
  CHECK(layout.glyphs.at(2).y == 12);
  const auto gap = VS::test_support::Required(
      text::ParseNativeText("{spacing:31}", "text.gap"));
  CHECK_FALSE(render::LayoutNativeText(gap, Font(), {30, 24, 1}));
  CHECK_FALSE(render::LayoutNativeText(value, Font(), {30, 12, 1}));
}

namespace {
struct ImportedTextFixture {
  text::DataStore::ScopedOverride restore;
  std::filesystem::path root;
  ImportedTextFixture() {
    static std::atomic<unsigned> counter = 0;
    root = std::filesystem::current_path() / "build" / "quality" /
           ("native-text-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(counter++));
    std::vector<std::byte> mcman(1600);
    const auto yes = text::EncodeGameText("{spacing:16}YES", "text.test.yes");
    const auto no = text::EncodeGameText("{spacing:16}NO", "text.test.no");
    REQUIRE(yes);
    REQUIRE(no);
    std::ranges::copy(*yes, mcman.begin() + 1558);
    std::ranges::copy(*no, mcman.begin() + 1564);
    Write("disc/MENU/MCMAN.BIN", mcman);
    std::vector<std::byte> title(0x54B68);
    for (std::size_t row = 0; row < 8; ++row) {
      for (std::size_t color = 0; color < 16; ++color) {
        const auto word = static_cast<std::uint16_t>(row * 16 + color);
        const std::size_t at = 0x54A68 + (row * 16 + color) * 2;
        title[at] = static_cast<std::byte>(word & 0xFFU);
        title[at + 1] = static_cast<std::byte>(word >> 8U);
      }
    }
    Write("disc/TITLE/TITLE.PRG", title);
    Write("files.tsv", Bytes("lba\tsize\tform\tpath\n100\t1600\traw\tMENU/"
                             "MCMAN.BIN\n200\t346984\traw\tTITLE/TITLE.PRG\n"));
    Catalogs();
    auto converted = VS::Extract::ConvertSaveText(root, false);
    INFO((converted ? "" : converted.error()));
    REQUIRE(converted);
  }
  ~ImportedTextFixture() {
    try {
      VS::Game::Save::ResetNativeFileText();
      restore.Restore();
      std::error_code error;
      std::filesystem::remove_all(root, error);
      if (error) std::abort();
    } catch (...) {
      std::abort();
    }
  }
  void Write(std::string_view file, std::span<const std::byte> bytes) const {
    const auto path = root / file;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out);
  }
  std::string Read(std::string_view file) const {
    std::ifstream input(root / file, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
  }
  void Catalogs() const {
    text::JsonDocument assets{{"schema", "vs.assets"},
                              {"schema_version", 1},
                              {"assets", text::JsonDocument::array()}};
    for (const auto& [path, size] :
         std::array{std::pair{"MENU/MCMAN.BIN", 1600},
                    std::pair{"TITLE/TITLE.PRG", 0x54B68}}) {
      assets["assets"].push_back(
          {{"id", text::AssetIdForDiscPath(path).value_or("")},
           {"file", std::string("disc/") + path},
           {"bytes", size},
           {"provenance",
            {{"disc_path", path}, {"lba", path[0] == 'M' ? 100 : 200}}}});
    }
    const auto table = [](int count) {
      auto rows = text::JsonDocument::array();
      for (int i = 0; i < count; ++i) {
        rows.push_back({{"legacyId", i}, {"asset", "asset.title.title.prg"}});
      }
      return rows;
    };
    text::JsonDocument audio{
        {"schema", "vs.audio"},
        {"schema_version", 1},
        {"music", table(200)},
        {"sfx_banks", table(100)},
        {"wave_banks", table(100)},
        {"menu",
         {{"sample_banks", {"asset.title.title.prg", "asset.title.title.prg"}},
          {"effect_sample_bank", "asset.title.title.prg"},
          {"effect_programs", "asset.title.title.prg"}}}};
    Write("catalogs/assets.json", Bytes(text::FormatJsonText(assets)));
    Write("catalogs/audio.json", Bytes(text::FormatJsonText(audio)));
  }
};
}  // namespace

TEST_CASE(
    "Native string arguments are literal and numbers are not byte limited",
    "[native-text]") {
  auto parsed =
      text::ParseNativeText("{value:file} {value:number}", "text.test");
  REQUIRE(parsed);
  text::TextArguments args{
      {"file", std::string("{btn:circle}\nname")},
      {"number", std::numeric_limits<std::int64_t>::max()}};
  auto bound = text::BindNativeText(*parsed, args, "text.test");
  REQUIRE(bound);
  std::string value;
  for (const auto& token : *bound) {
    CHECK(token.kind == text::TextTokenKind::kGlyph);
    value += token.identity;
  }
  CHECK(value == "{btn:circle} name 9223372036854775807");
  CHECK_FALSE(text::BindNativeText(*parsed, {}, "text.test"));
  args["file"] = std::string(65536, '\n');
  CHECK_FALSE(text::BindNativeText(*parsed, args, "text.test"));
}

TEST_CASE("Native text catalogs validate IDs duplicates and references",
          "[native-text]") {
  const std::string valid =
      R"({"schema":"vs.strings","schema_version":1,"font":"font.test","scale":1.25,"strings":{"text.save.confirm.load":"Load a longer message"}})";
  auto catalog = text::ParseNativeStrings(Bytes(valid));
  REQUIRE(catalog);
  CHECK(catalog->Find("text.save.confirm.load"));
  CHECK_FALSE(catalog->Find("text.missing"));
  CHECK_FALSE(text::ParseNativeStrings(Bytes(
      R"({"schema":"vs.strings","schema_version":1,"font":"font.test","scale":1,"strings":{"text.a":"A","text.a":"B"}})")));
  CHECK_FALSE(text::ParseNativeStrings(Bytes(
      R"({"schema":"vs.strings","schema_version":1,"font":"table-offset","scale":1,"strings":{"32":"A"}})")));
}

TEST_CASE("Native font metrics reject invalid atlas and glyph definitions",
          "[native-text]") {
  text::NativeImage image;
  image.width = 16;
  image.height = 16;
  text::JsonDocument font{{"schema", "vs.font"},
                          {"schema_version", 1},
                          {"id", "font.test"},
                          {"image", "image.test"},
                          {"line_height", 12},
                          {"glyphs",
                           {{"A",
                             {{"x", 0},
                              {"y", 0},
                              {"width", 12},
                              {"height", 12},
                              {"advance", 6},
                              {"visible", true}}}}}};
  CHECK(text::ParseNativeFont(Bytes(text::FormatJsonText(font)), image));
  font["glyphs"]["A"]["x"] = 10;
  CHECK_FALSE(text::ParseNativeFont(Bytes(text::FormatJsonText(font)), image));
  font["glyphs"]["A"]["x"] = 0;
  font["glyphs"]["A"]["advance"] = -1;
  CHECK_FALSE(text::ParseNativeFont(Bytes(text::FormatJsonText(font)), image));
}

TEST_CASE("Native layout wraps longer scaled text without truncating cautions",
          "[native-text]") {
  auto text_value = text::ParseNativeText(
      "Longer native save confirmation text beyond twenty four bytes",
      "text.long");
  REQUIRE(text_value);
  const auto font = Font();
  auto layout = render::LayoutNativeText(*text_value, font, {304, 30, 1.25});
  REQUIRE(layout);
  CHECK(layout->height == 30);
  CHECK(layout->glyphs.size() > 24);
  CHECK_FALSE(render::LayoutNativeText(*text_value, font, {20, 12, 1}));
  CHECK_FALSE(render::LayoutNativeText(
      *text_value, font, {304, 30, std::numeric_limits<double>::infinity()}));
  CHECK(render::LayoutNativeText(*text_value, font, {304, 30, 1.25})
            ->glyphs.size() == layout->glyphs.size());
}

TEST_CASE("Native layout refuses unbound or absent glyphs and owns geometry",
          "[native-text]") {
  auto value = text::ParseNativeText("AAA", "text.test");
  REQUIRE(value);
  auto font = Font();
  auto layout = render::LayoutNativeText(*value, font, {304, 30, 1});
  REQUIRE(layout);
  font.glyphs.clear();
  value->clear();
  CHECK(layout->glyphs.size() == 3);
  CHECK(layout->glyphs[2].x == 12);
  const std::array tokens{
      text::TextToken{text::TextTokenKind::kArgument, "name"}};
  CHECK_FALSE(render::LayoutNativeText(tokens, font, {304, 30, 1}));
}

TEST_CASE("Native word wrapping includes the last glyph paint extent",
          "[native-text]") {
  const auto value = text::ParseNativeText("AA BB", "text.test");
  REQUIRE(value);
  const auto layout = render::LayoutNativeText(*value, Font(), {30, 24, 1});
  REQUIRE(layout);
  REQUIRE(layout->glyphs.size() == 4);
  CHECK(layout->glyphs[2].x == 0);
  CHECK(layout->glyphs[2].y == 12);
  CHECK(layout->width == 18);
}

TEST_CASE(
    "Native text backend validates the entire run before publishing geometry",
    "[native-text]") {
  text::NativeImage atlas;
  atlas.depth = text::ImageDepth::kIndexed4;
  atlas.width = 16;
  atlas.height = 16;
  atlas.indices.resize(256);
  atlas.palettes.assign(3, std::vector<std::uint16_t>(16));
  render::TextLayout layout{
      {{text::GlyphMetric{0, 0, 12, 12, 6, true}, 0, 0, 15, 15, 2}}, 15, 15};
  const std::array draws{render::NativeTextDraw{&layout, 4, 4}};
  auto source = render::TextureInstance::Create(
      std::make_shared<text::NativeImage>(std::move(atlas)));
  if (!source) FAIL(source.error());
  const auto texture =
      std::make_shared<render::TextureInstance>(*std::move(source));
  const auto result = render::NativeTextGeometry(draws, texture);
  if (!result) FAIL(result.error());
  REQUIRE(result->size() == 1);
  const auto& binding = result->front().material.native_texture;
  if (!binding) FAIL("missing text material");
  CHECK(binding->texture == texture);
  CHECK(binding->palette_row == 2);
  CHECK(result->front().corners.back() ==
        render::DrawCorner{19, 19, 0, 0, 0, 12, 12});
  layout.glyphs.push_back(
      {text::GlyphMetric{15, 0, 12, 12, 6, true}, 0, 0, 15, 15});
  CHECK_FALSE(render::NativeTextGeometry(draws, texture));
}

namespace {
using VS::Content::BattleNotice;
using VS::test_support::Required;
namespace notices = VS::Extract;

std::string OriginalNotices(const ImportedTextFixture& fixture) {
  const auto path =
      std::filesystem::path("Native") / "data" / "disc" / text::kNoticeSource;
  if (!std::filesystem::exists(path)) SKIP("No extracted battle notices");
  const auto battle = VS::test_support::ReadTestFile(path);
  fixture.Write("disc/BATTLE/BATTLE.PRG", Bytes(battle));
  fixture.Write(
      "files.tsv",
      Bytes(fixture.Read("files.tsv") +
            std::format("500\t{}\traw\tBATTLE/BATTLE.PRG\n", battle.size())));
  return battle.substr(notices::kNoticeOffset, notices::kNoticeBytes);
}

void PublishNotices(const ImportedTextFixture& fixture, bool force = false) {
  const auto result = notices::ConvertBattleNotices(fixture.root, force);
  if (!result) FAIL(result.error());
}

const text::NativeTextCatalog& OpenNotices(const ImportedTextFixture& fixture) {
  const auto opened = text::DataStore::Open(fixture.root);
  if (!opened) FAIL(opened.error());
  const auto* store = text::DataStore::Get();
  if (!store || !store->SaveText()) FAIL("notice store not loaded");
  return store->SaveText()->catalog;
}
}  // namespace

TEST_CASE("Target descriptions retain the original extent and opaque blank",
          "[target-text][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  const auto& table = notices::kTargetTable;
  auto source =
      fixture.Read("disc/BATTLE/BATTLE.PRG").substr(table.offset, table.bytes);
  const auto catalog =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = catalog.at("strings");
  CHECK(std::ranges::equal(Required(notices::EncodeIndexedText(table, strings)),
                           Bytes(source)));
  CHECK(strings.at(text::kBlockerLabel) == "");
  CHECK(strings.at("text.target.policy.direct-actor") ==
        strings.at("text.target.policy.direct-limb"));
  const auto first = source.find("\xF6\xEF");
  REQUIRE(first != std::string::npos);
  source.at(first + 1) = 1;
  CHECK_FALSE(notices::DecodeIndexedText(table, Bytes(source)));
  source.at(2) = source.front();
  CHECK_FALSE(notices::DecodeIndexedText(table, Bytes(source)));
}

TEST_CASE("Target descriptions bind edited status policy and numeric roles",
          "[target-text][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  strings["text.target.status.air-defense-up"] = "Wind guard";
  strings["text.target.status.intelligence-down"] = "Mind down";
  strings["text.target.status.regeneration"] = "Renew";
  strings["text.target.part.mouth"] = "Jaw";
  strings["text.target.policy.ground-area"] = "Ground";
  strings[text::kTargetSummary] =
      "{value:policy} "
      "{value:name}\n{value:detail}{value:damage}{value:affinity}{value:class}";
  strings[text::kStatusDetail] = "{value:chance}% {value:status}";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  PublishNotices(fixture);
  const auto& live = OpenNotices(fixture);
  text::TargetArguments args;
  args.numbers = {-12, 78};
  const auto bind = [&](std::size_t slot, std::string_view id) {
    const auto value = Required(live.Find(id));
    args.text.at(slot).assign(value.begin(), value.end());
  };
  bind(0, "text.target.part.mouth");
  bind(1, text::kStatusDetail);
  bind(2, "text.target.policy.ground-area");
  for (const auto& [id, expected] : std::array{
           std::pair{"text.target.status.air-defense-up", "Wind guard"},
           std::pair{"text.target.status.intelligence-down", "Mind down"},
           std::pair{"text.target.status.regeneration", "Renew"}}) {
    bind(6, id);
    const auto result = Required(text::BindTargetSummary(live, args));
    CHECK(Required(text::FormatNativeText(result, "test")) ==
          std::string("Ground Jaw\n78% ") + expected);
  }
  bind(1, "text.target.detail.mp");
  const auto mp = Required(text::BindTargetSummary(live, args));
  CHECK(Required(text::FormatNativeText(mp, "test")) ==
        "Ground Jaw\nMP -12/78%");
  strings[text::kStatusDetail] = "{value:status}{value:unknown}";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK_FALSE(notices::ConvertBattleNotices(fixture.root, false));
  CHECK(Required(text::BindTargetSummary(live, args)) == mp);
}

namespace {
void OriginalMenus(const ImportedTextFixture& fixture,
                   std::initializer_list<std::string_view> sources) {
  auto files = fixture.Read("files.tsv");
  int lba = 500;
  for (const auto source : sources) {
    const auto path =
        std::filesystem::path("Native") / "data" / "disc" / source;
    if (!std::filesystem::exists(path)) SKIP("No extracted menu program");
    const auto file = VS::test_support::ReadTestFile(path);
    fixture.Write(std::string("disc/") + std::string(source), Bytes(file));
    files += std::format("{}\t{}\traw\t{}\n", lba, file.size(), source);
    lba += 100;
  }
  fixture.Write("files.tsv", Bytes(files));
  auto published = notices::ConvertMenuText(fixture.root, false);
  if (!published) FAIL(published.error());
}

std::string OriginalSetup(const ImportedTextFixture& fixture) {
  const auto path = std::filesystem::path("Native") / "data" / "disc" /
                    text::kSetupTextSource;
  if (!std::filesystem::exists(path)) SKIP("No extracted Setup text");
  const auto file = VS::test_support::ReadTestFile(path);
  fixture.Write("disc/MENU/MENU12.BIN", Bytes(file));
  fixture.Write(
      "files.tsv",
      Bytes(fixture.Read("files.tsv") +
            std::format("500\t{}\traw\tMENU/MENU12.BIN\n", file.size())));
  const auto published = notices::ConvertMenuText(fixture.root, false);
  if (!published) FAIL(published.error());
  return file;
}

std::string OriginalScore(const ImportedTextFixture& fixture) {
  const auto path = std::filesystem::path("Native") / "data" / "disc" /
                    text::kScoreTextSource;
  if (!std::filesystem::exists(path)) SKIP("No extracted Score program");
  const auto file = VS::test_support::ReadTestFile(path);
  fixture.Write("disc/MENU/MENU9.PRG", Bytes(file));
  fixture.Write("files.tsv", Bytes(fixture.Read("files.tsv") +
                                   std::format("500\t{}\traw\tMENU/MENU9.PRG\n",
                                               file.size())));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  return file;
}
}  // namespace

TEST_CASE(
    "Inventory and loot fields reproduce their different original sections",
    "[inventory-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kInventoryTextSource, text::kLootTextSource});
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  for (const auto& [source, table] : std::array{
           std::pair{text::kInventoryTextSource, notices::kInventoryTable},
           std::pair{text::kLootTextSource, notices::kLootTable}}) {
    auto file = fixture.Read(std::string("disc/") + std::string(source));
    const auto bytes = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, base.at("strings"))),
        bytes));
    file.at(table.offset + 2) = 0;
    CHECK_FALSE(notices::DecodeIndexedText(table, bytes));
  }
}

TEST_CASE("Edited equipment and chest roles remain independent on reimport",
          "[inventory-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kInventoryTextSource, text::kLootTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.inventory.equip.none.help", "Not worn"},
      std::pair{"text.inventory.equip.shield", "Shield slot"},
      std::pair{"text.inventory.manage.equip", "Dress"},
      std::pair{"text.inventory.equip.accessory", "Accessory slot"},
      std::pair{"text.inventory.manage.setup", "Workbench"},
      std::pair{"text.loot.manage.setup.help", "Work on equipment"},
      std::pair{"text.loot.chest.empty", "Nothing left"},
      std::pair{"text.loot.restriction.use-prohibited", "Cannot use now"},
      std::pair{"text.loot.choice.yes", "Proceed"},
      std::pair{"text.loot.disassemble.confirm", "{value:item} - dismantle?"}};
  for (const auto& [id, value] : edits) strings[id] = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  const auto* previous = text::DataStore::Get();
  for (const auto& [id, invalid] : std::array{
           std::pair{"text.loot.organize.confirm", "{value:amount}"},
           std::pair{"text.loot.leave.protected", "{value:item}{value:item}"},
           std::pair{"text.loot.reserved.first", "Used"},
           std::pair{"text.inventory.reserved.before-restrictions", "Used"},
           std::pair{"text.inventory.equip.shield", "Two\nrows"}}) {
    auto bad = base;
    bad.at("strings")[id] = invalid;
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(bad)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK(text::DataStore::Get() == previous);
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
    CHECK(fixture.Read(text::kSaveTextPath) == text::FormatJsonText(bad));
  }
}

TEST_CASE(
    "Map area, connection, door and Paling texts reconstruct independently",
    "[map-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kMapTextSource});
  const auto file = fixture.Read("disc/MENU/MENU5.PRG");
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = base.at("strings");
  for (const auto& table : notices::kMapTables) {
    const auto original = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, strings)), original));
    CHECK_FALSE(notices::DecodeIndexedText(table, original.subspan(2)));
  }
  const auto& catalog = OpenNotices(fixture);
  CHECK(Required(catalog.Find("text.map.area.unused-018")).empty());
  CHECK(Required(catalog.Find("text.map.exit.unused-031")).empty());
  CHECK(Required(catalog.Find("text.map.door.reserved.state-128")).empty());
  CHECK_FALSE(
      strings.at(text::kPalingCaption).get<std::string>().contains('{'));
}

TEST_CASE("Map choices and directional labels retain independent edits",
          "[map-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kMapTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.map.area.town-center-south", "Southern Quarter"},
      std::pair{"text.map.area.iron-maiden-b1", "Labyrinth B1"},
      std::pair{"text.map.area.iron-maiden-b3", "Labyrinth B3"},
      std::pair{"text.map.area.sanctum", "Shrine"},
      std::pair{"text.map.area.forgotten-pathway", "Lost Trail"},
      std::pair{"text.map.exit.town-center-south", "To South"},
      std::pair{"text.map.exit.iron-maiden-b1", "To Labyrinth B1"},
      std::pair{"text.map.exit.wine-cellar", "To the Cellar"},
      std::pair{"text.map.exit.iron-maiden-b3", "To Labyrinth B3"},
      std::pair{"text.map.exit.sanctum", "To Shrine"},
      std::pair{"text.map.door.stock-sigil", "Stock Seal"},
      std::pair{"text.map.door.latch.the-fruits-of-friendship",
                "Sliding latch"},
      std::pair{"text.map.door.latch.villeport-way", "Catch"},
      std::pair{"text.map.door.marigold-sigil", "Gold Seal"},
      std::pair{"text.map.door.iron-key", "Iron lock"},
      std::pair{"text.map.paling.caption", "A barrier blocks the view"},
      std::pair{"text.map.door.one-way.bandits-hollow.lower-x", "Passage"},
      std::pair{"text.map.door.one-way.bandits-hollow.higher-x", "Exit"}};
  for (const auto& [id, value] : edits) strings.at(id) = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  strings.at("text.map.door.iron-key") = "Iron\nlock";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
}

TEST_CASE("MENU0 preserves spell slots and numbered teleport fragments",
          "[magic-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kMagicTextSource});
  const auto file = fixture.Read("disc/MENU/MENU0.PRG");
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = base.at("strings");
  for (const auto& table : {notices::kMagicTable, notices::kTeleportTable}) {
    const auto original = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, strings)), original));
    CHECK_FALSE(
        notices::DecodeIndexedText(table, original.first(original.size() - 1)));
  }
  const auto& catalog = OpenNotices(fixture);
  for (int i = 36; i <= 48; ++i) {
    const auto id = std::format("text.teleport.placeholder.destination-{}", i);
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          std::format("_{}", i));
    CHECK(strings.at(id + ".help") == "\xC3\x88__");
  }
}

TEST_CASE("Magic and teleport retain independent authored names and help",
          "[magic-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kMagicTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.magic.warlock.fireball.help", "{spacing:256}Fire"},
      std::pair{"text.magic.warlock.locked", "No attack spells"},
      std::pair{"text.magic.warlock.spirit-surge", "Light Surge"},
      std::pair{"text.magic.sorcerer.locked", "No aid spells"},
      std::pair{"text.magic.warlock.dark-chant", "Dark Song"},
      std::pair{"text.teleport.the-crumbling-market.help",
                "Travel to the market"},
      std::pair{"text.teleport.the-ore-road.help", "Travel to the mine"},
      std::pair{"text.teleport.the-wood-gate", "Forest Gate"},
      std::pair{"text.teleport.placeholder.destination-45",
                "Spare destination"},
      std::pair{"text.teleport.way-down", "Descent"}};
  for (const auto& [id, value] : edits) strings.at(id) = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  for (const auto id : {"text.magic.enchanter", "text.teleport.way-down"}) {
    const auto saved = strings.at(id);
    strings.at(id) = "First\nSecond";
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
    const auto refused = text::DataStore::Open(fixture.root);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().contains(id));
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
    strings.at(id) = saved;
  }
}

TEST_CASE("MENU2 reconstructs assignment help and the separate unlock prompts",
          "[ability-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kAbilityTextSource});
  const auto file = fixture.Read("disc/MENU/MENU2.PRG");
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  for (const auto& table : notices::kAbilityTables) {
    const auto original = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, base.at("strings"))),
        original));
    CHECK_FALSE(notices::DecodeIndexedText(table, original.subspan(2)));
  }
  const auto& catalog = OpenNotices(fixture);
  const auto notice =
      Required(text::BindUnlockMessage(catalog, "Test{level}3", 10));
  CHECK(std::ranges::any_of(
      notice, [](const auto& token) { return token.identity == "{level}"; }));
  CHECK_FALSE(text::BindUnlockMessage(catalog, "Test", 11));
}

TEST_CASE("Learned ability help and named unlock arguments survive reimport",
          "[ability-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kAbilityTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.ability.snake-venom.help", "Venom strike"},
      std::pair{"text.ability.windbreak.help", "Air guard"},
      std::pair{"text.ability.impact-guard.help", "Impact block"},
      std::pair{"text.ability.raging-ache.help", "Risk attack"},
      std::pair{"text.ability.gain-life.help", "Life restore"},
      std::pair{"text.ability.unlock.weapon.heavy-mace", "Maul"},
      std::pair{"text.ability.unlock.weapon.staff", "Rod"},
      std::pair{"text.ability.unlock.weapon.sword", "Swordplay"},
      std::pair{"text.ability.unlock.learned", "{value:action} learned"},
      std::pair{"text.ability.unlock.weapon.crossbow", "Bow"}};
  for (const auto& [id, value] : edits) strings.at(id) = value;
  strings.at(text::kArtNotice) = "{value:action} for {value:weapon}";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  const auto message = Required(text::BindUnlockMessage(catalog, "Gale", 2));
  const auto line = Required(text::FormatNativeText(message, text::kArtNotice));
  CHECK(line.starts_with("Gale"));
  CHECK(line.contains("for Swordplay"));
  for (const auto bad : {"{value:weapon}", "{value:action}",
                         "{value:weapon}{value:action}{value:action}"}) {
    strings.at(text::kArtNotice) = bad;
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  }
}

TEST_CASE("MENU1 preserves every tier in equipment order including bare hands",
          "[art-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kBreakArtTextSource});
  const auto file = fixture.Read("disc/MENU/MENU1.PRG");
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& table = notices::kBreakArtTable;
  CHECK(std::ranges::equal(
      Required(notices::EncodeIndexedText(table, base.at("strings"))),
      Bytes(file).subspan(table.offset, table.bytes)));
  const auto& catalog = OpenNotices(fixture);
  for (int weapon = 1; weapon <= 10; ++weapon) {
    for (int tier = 1; tier <= 4; ++tier) {
      const auto learning = text::BreakArtLearningId(weapon % 10, tier);
      const auto id = "text.break-arts." +
                      learning.substr(std::string_view("learning.").size()) +
                      ".help";
      CHECK(table.ids[32 + (weapon - 1) * 4 + tier - 1] == id);
      CHECK_FALSE(Required(catalog.Find(id)).empty());
    }
  }
}

TEST_CASE("Break Arts edits preserve locked and learned help independently",
          "[art-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kBreakArtTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const std::array edits{
      std::pair{"text.break-arts.sirocco.help", "Staff technique"},
      std::pair{"text.break-arts.view", "Browse"},
      std::pair{"text.break-arts.category.staff.locked", "No staff arts yet"},
      std::pair{"text.break-arts.lotus-palm.help", "Unarmed strike"},
      std::pair{"text.break-arts.category.polearm", "Spears"}};
  for (const auto& [id, value] : edits) base.at("strings").at(id) = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  base.at("strings").at("text.break-arts.view") = "Second\nrow";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
}

TEST_CASE("Storage prompts and transfers reconstruct only their text sections",
          "[storage-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture,
                {text::kStoragePromptSource, text::kTransferTextSource});
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  for (const auto& [source, table] : std::array{
           std::pair{text::kStoragePromptSource, notices::kStoragePromptTable},
           std::pair{text::kTransferTextSource, notices::kTransferTable}}) {
    const auto file = fixture.Read(std::string("disc/") + std::string(source));
    const auto bytes = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, base.at("strings"))),
        bytes));
    CHECK_FALSE(
        notices::DecodeIndexedText(table, bytes.first(bytes.size() - 1)));
  }
}

TEST_CASE("Container prompts and row help preserve independent edits",
          "[storage-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture,
                {text::kStoragePromptSource, text::kTransferTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const std::array edits{
      std::pair{"text.storage.open", "{spacing:256}Open?"},
      std::pair{"text.storage.save-or-discard", "Save these transfers?"},
      std::pair{"text.storage.choice.yes", "Accept"},
      std::pair{"text.storage.heading", "Vault"},
      std::pair{"text.storage.choice.no", "Decline"},
      std::pair{"text.transfer.restriction.prohibited", "Keep this item"},
      std::pair{"text.transfer.store.heading", "Vault deposit"},
      std::pair{"text.transfer.empty.stored", "Nothing to deposit"},
      std::pair{"text.transfer.remove.help", "Take items from storage"},
      std::pair{"text.transfer.empty.container", "No stored items"}};
  for (const auto& [id, value] : edits) base.at("strings").at(id) = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  for (const auto id :
       {"text.storage.choice.yes", "text.transfer.reserved.before-restrictions",
        "text.transfer.action.store"}) {
    auto bad = base;
    bad.at("strings").at(id) = "Invalid\nlabel";
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(bad)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  }
}

TEST_CASE("Options and Rename use separate sections and retain the keyboard",
          "[settings-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kSettingsTextSource});
  const auto original = fixture.Read("disc/MENU/MENU8.PRG");
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  for (const auto& table : {notices::kOptionsTable, notices::kRenameTable}) {
    const auto bytes = Bytes(original).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, base.at("strings"))),
        bytes));
  }
  const auto keyboard =
      Required(text::ResolveRenameKeyboard(OpenNotices(fixture)));
  CHECK(keyboard.cells.front().front() == 10);
  CHECK(keyboard.cells.at(5).front() == 0);
  CHECK(keyboard.cells.at(6).back() == 0xAD);
  CHECK(keyboard.cells.at(8).at(6) == 0xA1);
}

TEST_CASE("Settings and keyboard edits survive reimport with independent roles",
          "[settings-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kSettingsTextSource});
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.options.vibration", "Rumble"},
      std::pair{"text.options.information.on.help", "Always explain items"},
      std::pair{"text.options.weapon-status.off.help", "Hide weapon wear"},
      std::pair{"text.options.puzzle-mode.off", "Disabled"},
      std::pair{"text.options.simple-map", "Mini map"},
      std::pair{"text.rename.confirm", "{value:item} - keep this name?"},
      std::pair{"text.rename.choice.yes", "Keep"},
      std::pair{"text.rename.command.insert", "Space"},
      std::pair{"text.rename.command.back", "Erase"}};
  for (const auto& [id, value] : edits) strings.at(id) = value;
  auto& grid = strings.at(text::kRenameGrid).get_ref<std::string&>();
  std::swap(grid.at(0), grid.at(1));
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(id)), id)) ==
          value);
  }
  const auto keyboard = Required(text::ResolveRenameKeyboard(catalog));
  CHECK(keyboard.cells.front().front() == 11);
  CHECK(keyboard.cells.front().at(1) == 10);
  CHECK(keyboard.commands.back().size() == 5);
}

TEST_CASE("Settings reject malformed keyboard rows and invalid prompt roles",
          "[settings-text][extract]") {
  ImportedTextFixture fixture;
  OriginalMenus(fixture, {text::kSettingsTextSource});
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto grid = base.at("strings").at(text::kRenameGrid).get<std::string>();
  for (const auto& [id, value] : std::array{
           std::pair{text::kRenameGrid, grid.substr(1)},
           std::pair{text::kRenameGrid, grid + "A"},
           std::pair{text::kRenameGrid, "{spacing:6}" + grid.substr(1)},
           std::pair{text::kRenameConfirm, std::string("Keep?")},
           std::pair{text::kRenameTextIds.front(), std::string("Extra")},
           std::pair{text::kRenameCommands.front(), std::string("Too wide!")},
           std::pair{text::kOptionsTextIds.front(),
                     std::string("Two\nrows")}}) {
    CAPTURE(id);
    auto bad = base;
    bad.at("strings")[id] = value;
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(bad)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  }
}

TEST_CASE(
    "Setup strings reconstruct the complete MENU12 file including the repair "
    "wait",
    "[setup-text][extract]") {
  ImportedTextFixture fixture;
  const auto original = OriginalSetup(fixture);
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = base.at("strings");
  CHECK(std::ranges::equal(
      Required(notices::EncodeIndexedText(notices::kSetupTable, strings)),
      Bytes(original)));
  CHECK(
      strings.at(text::kRepairComplete).get<std::string>().find("{confirm}") ==
      std::string::npos);
  auto damaged = original;
  const auto wait = damaged.find('\xE6');
  REQUIRE(wait != std::string::npos);
  damaged.at(wait) = 1;
  CHECK_FALSE(notices::DecodeIndexedText(notices::kSetupTable, Bytes(damaged)));
  const auto& catalog = OpenNotices(fixture);
  for (const auto id :
       {"text.setup.attach.weapon.slots", "text.setup.attach.shield.slots"}) {
    const auto tokens = Required(catalog.Find(id));
    CHECK_FALSE(text::BindNativeText(tokens, {}, id));
    const auto line =
        Required(text::BindNativeText(tokens, {{"slot-count", 12}}, id));
    CHECK(Required(text::FormatNativeText(line, id)).contains("12"));
  }
}

TEST_CASE(
    "Workshop label and warning edits retain independent roles across reimport",
    "[setup-text][extract]") {
  ImportedTextFixture fixture;
  OriginalSetup(fixture);
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array edits{
      std::pair{"text.setup.disassemble.weapon.equipped", "Equipped weapon"},
      std::pair{"text.setup.placeholder.grips.help", "Choose the grip"},
      std::pair{"text.setup.combine.result.shield", "Forged shield"},
      std::pair{"text.setup.restriction.no-weapons", "No weapons available"}};
  for (const auto& [key, value] : edits) strings[key] = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto& [key, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(catalog.Find(key)), key)) ==
          value);
  }
  for (const auto key : {"text.setup.reserved.before-single-item",
                         "text.setup.attach.shield.slots"}) {
    auto invalid = base;
    invalid["strings"][key] = "Invalid";
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(invalid)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  }
}

TEST_CASE(
    "Rank lines reconstruct the whole table and bind independently by identity",
    "[score-text][extract]") {
  ImportedTextFixture fixture;
  const auto file = OriginalScore(fixture);
  const auto& table = notices::kScoreRankTable;
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  CHECK(std::ranges::equal(Required(notices::EncodeIndexedText(table, strings)),
                           Bytes(file).subspan(table.offset, table.bytes)));
  const std::array edits{"raging-berserker", "grand-paladin",
                         "master-gladiator", "grand-master-breaker",
                         "destroyer"};
  for (const auto key : edits) {
    strings[std::string("text.riskbreaker-rank.") + key] =
        std::string("{level}9 ") + key;
  }
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& catalog = OpenNotices(fixture);
  for (const auto key : edits) {
    text::RiskbreakerRank rank;
    rank.id = std::string("riskbreaker-rank.") + key;
    rank.label = "text." + rank.id;
    const auto line = Required(text::ResolveScoreRank(rank, &catalog));
    CHECK(Required(text::FormatNativeText(line, rank.id)) ==
          std::string("{level}9 ") + key);
  }
  strings[text::kScoreRankIds.front()] = "one\ntwo";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
}

TEST_CASE("Original Score record fields reconstruct independent sections",
          "[score-text][extract]") {
  ImportedTextFixture fixture;
  const auto file = OriginalScore(fixture);
  const auto base =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = base.at("strings");
  for (const auto& table : notices::kScoreRecordTables) {
    INFO(table.ids.front());
    const auto source = Bytes(file).subspan(table.offset, table.bytes);
    CHECK(std::ranges::equal(
        Required(notices::EncodeIndexedText(table, strings)), source));
    CHECK_FALSE(
        notices::DecodeIndexedText(table, source.first(source.size() - 1)));
  }
}

TEST_CASE("Score record edits retain independent names help and locked fields",
          "[score-text][extract]") {
  ImportedTextFixture fixture;
  OriginalScore(fixture);
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  const std::array keys{"title.staff",          "title.death-and-ogre-zombie",
                        "title.no-break-arts",  "title.dagger",
                        "title.axe-mace",       "stat.heavy-mace",
                        "stat.longest-chain",   "stat.phantom-kills",
                        "stat.dagger",          "stat.staff",
                        "trial.snow-dragon",    "trial.dragon",
                        "trial.minotaur",       "trial.death-and-ogre-zombie",
                        "trial.damascus-golem", "locked.title",
                        "locked.trial",         "locked.enemy"};
  for (const auto key : keys) {
    const auto id = std::string("text.score.") + key;
    strings[id] = std::string("Name ") + key;
    strings[id + ".help"] = std::string("Details ") + key;
  }
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& live = OpenNotices(fixture);
  for (const auto key : keys) {
    const auto id = std::string("text.score.") + key;
    CHECK(Required(text::FormatNativeText(Required(live.Find(id)), id)) ==
          std::string("Name ") + key);
    CHECK(Required(
              text::FormatNativeText(Required(live.Find(id + ".help")), id)) ==
          std::string("Details ") + key);
  }
  strings["text.score.title.staff"] = "Invalid\nrow";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
}

TEST_CASE("Score choices retain the unselectable fifth original field offline",
          "[score-text][extract]") {
  ImportedTextFixture fixture;
  const auto file = OriginalScore(fixture);
  const auto& table = notices::kScoreChoiceTable;
  const auto source = Bytes(file).subspan(table.offset, table.bytes);
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  CHECK(std::ranges::equal(Required(notices::EncodeIndexedText(table, strings)),
                           source));
  CHECK(strings.at(text::kScoreChoices.back()) == "");
  const std::array choices{"Earned titles", "History", "Best times",
                           "Creatures"};
  for (std::size_t i = 0; i < choices.size(); ++i) {
    strings[text::kScoreChoices.at(i)] = choices.at(i);
  }
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& live = OpenNotices(fixture);
  for (std::size_t i = 0; i < choices.size(); ++i) {
    const auto id = text::kScoreChoices.at(i);
    CHECK(Required(text::FormatNativeText(Required(live.Find(id)), id)) ==
          choices.at(i));
  }
  strings[text::kScoreChoices.back()] = "Invalid fifth page";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
}

TEST_CASE("Status menu text preserves its section and five native edits",
          "[status-text][extract]") {
  ImportedTextFixture fixture;
  const auto path = std::filesystem::path("Native") / "data" / "disc" /
                    text::kStatusTextSource;
  if (!std::filesystem::exists(path)) SKIP("No extracted status program");
  const auto file = VS::test_support::ReadTestFile(path);
  fixture.Write("disc/MENU/MENU4.PRG", Bytes(file));
  fixture.Write("files.tsv", Bytes(fixture.Read("files.tsv") +
                                   std::format("500\t{}\traw\tMENU/MENU4.PRG\n",
                                               file.size())));
  const auto& table = notices::kStatusTable;
  const auto source = Bytes(file).subspan(table.offset, table.bytes);
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  auto base = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = base.at("strings");
  CHECK(std::ranges::equal(Required(notices::EncodeIndexedText(table, strings)),
                           source));
  const std::array edits{
      std::pair{"text.menu.status.limb.good", "Stable"},
      std::pair{"text.menu.status.effect.quicken", "Haste"},
      std::pair{"text.menu.status.effect.strength-up", "Power"},
      std::pair{"text.menu.status.effect.weapon-earth-up", "Stone edge"},
      std::pair{"text.menu.status.effect.armor-fire-down", "Heat risk"}};
  for (const auto& [id, value] : edits) strings[id] = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  REQUIRE(notices::ConvertMenuText(fixture.root, false));
  const auto& live = OpenNotices(fixture);
  for (const auto& [id, value] : edits) {
    CHECK(Required(text::FormatNativeText(Required(live.Find(id)), id)) ==
          value);
  }
  strings[text::kLimbCondition] = "{value:limb} {value:limb}";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(base)));
  CHECK_FALSE(notices::ConvertMenuText(fixture.root, false));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
}

TEST_CASE(
    "Command titles and action templates reconstruct only the menu section",
    "[battle-menu][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  const auto menu =
      fixture.Read("disc/BATTLE/BATTLE.PRG")
          .substr(notices::kBattleMenuOffset, notices::kBattleMenuBytes);
  const auto catalog =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto& strings = catalog.at("strings");
  CHECK(std::ranges::equal(Required(notices::EncodeBattleMenu(strings)),
                           Bytes(menu)));
  auto damaged = menu;
  damaged.at(2) = damaged.front();
  CHECK_FALSE(notices::DecodeBattleMenu(Bytes(damaged)));
  damaged = menu;
  damaged.back() = 0;
  CHECK_FALSE(notices::DecodeBattleMenu(Bytes(damaged)));
  const auto& live = OpenNotices(fixture);
  CHECK(text::ValidateBattleMenu(live));
  CHECK_FALSE(text::BindDisabledCommand(live, text::kCommandReasons.size()));
  auto damaged_catalog = live;
  damaged_catalog.strings["text.battle.menu.action.spell"].clear();
  CHECK_FALSE(text::ValidateBattleMenu(damaged_catalog));
}

TEST_CASE("Seeded battle menu edits preserve command and reason identities",
          "[battle-menu][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  auto catalog = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = catalog.at("strings");
  strings["text.battle.menu.magic"] = "Casting";
  strings["text.battle.menu.status"] = "Vitals";
  strings["text.battle.menu.options"] = "Preferences";
  strings["text.battle.menu.reason.cube"] = "Hands full";
  strings["text.battle.menu.disabled"] = "{value:reason}\nTry again";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(catalog)));
  PublishNotices(fixture);
  const auto& live = OpenNotices(fixture);
  const auto reason = Required(text::BindDisabledCommand(live, 1));
  CHECK(Required(text::FormatNativeText(reason, "test")) ==
        "Hands full\nTry again");
  CHECK(Required(text::FormatNativeText(
            Required(live.Find(text::kCommandTitles.at(0))), "test")) ==
        "Casting");
  strings["text.battle.menu.reason.reserved-middle"] = "Misleading";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(catalog)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK_FALSE(notices::ConvertBattleNotices(fixture.root, false));
  CHECK(Required(text::BindDisabledCommand(live, 1)) == reason);
}

TEST_CASE("Battle notice catalog and provenance reproduce every original slot",
          "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  const auto original = OriginalNotices(fixture);
  PublishNotices(fixture);
  const auto catalog =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  const auto source =
      text::JsonDocument::parse(fixture.Read(text::kNoticeImportPath));
  notices::BattleNoticeImport imported{catalog.at("strings"),
                                       source.at("entries")};
  CHECK(std::ranges::equal(Required(notices::RebuildBattleNotices(imported)),
                           Bytes(original)));
  imported.entries.at(1)["halfword_offset"] = 11;
  CHECK_FALSE(notices::RebuildBattleNotices(imported));
  const auto& live = OpenNotices(fixture);
  const auto item =
      Required(text::ParseNativeText("Gate{spacing:6}Key", "text.test"));
  for (const auto& notice : text::kBattleNotices) {
    CAPTURE(notice.text);
    auto pages = Required(text::BindBattleNotice(live, notice.role, item));
    CHECK(std::ranges::search(pages.first, item).empty() != notice.uses_item);
    CHECK(pages.after_confirm.empty() == notice.after_confirm.empty());
  }
  CHECK_FALSE(text::BindBattleNotice(live, BattleNotice::kDoorKeyRequired));
}

namespace {
void EditBattleNotices(const ImportedTextFixture& fixture) {
  auto catalog = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  auto& strings = catalog["strings"];
  // Seed 500, sampled from the sorted page IDs.
  strings["text.battle.notice.door.sigil-consumed"] = "Use {value:item}";
  strings["text.battle.notice.door.sigil-required"] = "{value:item} needed";
  strings["text.battle.notice.door.sigil-unlocked"] = "Open with {value:item}";
  strings["text.battle.notice.no-targets"] = std::string(160, 'A');
  strings["text.battle.notice.door.bound"] = "Sealed door";
  const auto edited = text::FormatJsonText(catalog);
  fixture.Write(text::kSaveTextPath, Bytes(edited));
  const auto manifest = fixture.Read("manifest.json");
  PublishNotices(fixture);
  CHECK(fixture.Read(text::kSaveTextPath) == edited);
  CHECK(fixture.Read("manifest.json") == manifest);
}
}  // namespace

TEST_CASE("Five seeded battle notice edits bind independently across reloads",
          "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  EditBattleNotices(fixture);
  const auto& live = OpenNotices(fixture);
  const auto item =
      Required(text::ParseNativeText("Blue{spacing:6}Seal", "text.test"));
  const auto unlocked = Required(
      text::BindBattleNotice(live, BattleNotice::kDoorSigilUnlocked, item));
  CHECK(Required(text::FormatNativeText(unlocked.first, "text.test")) ==
        "Open with Blue{spacing:6}Seal");
  CHECK(Required(text::FormatNativeText(unlocked.after_confirm, "text.test")) ==
        "Use Blue{spacing:6}Seal");
  const auto locked = Required(
      text::BindBattleNotice(live, BattleNotice::kDoorSigilRequired, item));
  CHECK(Required(text::FormatNativeText(locked.first, "text.test")) ==
        "Blue{spacing:6}Seal needed");
  const auto targets =
      Required(text::BindBattleNotice(live, BattleNotice::kNoTargets));
  CHECK(targets.first.size() == 160);
  CHECK(targets.down == 7);
  const auto door =
      Required(text::BindBattleNotice(live, BattleNotice::kDoorBound));
  CHECK(Required(text::FormatNativeText(door.first, "text.test")) ==
        "Sealed door");
  CHECK(
      Required(text::BindBattleNotice(live, BattleNotice::kChestBound)).first !=
      door.first);
}

TEST_CASE("Battle notice layers validate both pages before replacing the store",
          "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  fixture.Write(
      "catalog-layers.json",
      Bytes(
          R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})"));
  text::JsonDocument layer{
      {"schema", "vs.strings"},
      {"schema_version", 1},
      {"font", text::kSaveFontId},
      {"scale", 1},
      {"strings",
       {{"text.battle.notice.door.sigil-consumed", "Spent {value:item}"}}}};
  fixture.Write("mod/text/strings.en.json", Bytes(text::FormatJsonText(layer)));
  const auto& live = OpenNotices(fixture);
  const auto item = Required(text::ParseNativeText("Seal", "text.test"));
  const auto bound = Required(
      text::BindBattleNotice(live, BattleNotice::kDoorSigilUnlocked, item));
  CHECK(Required(text::FormatNativeText(bound.after_confirm, "text.test")) ==
        "Spent Seal");
  const auto* previous = text::DataStore::Get();
  for (auto bad : {"Spent", "{value:name}", "{value:item}{value:item}"}) {
    layer["strings"]["text.battle.notice.door.sigil-consumed"] = bad;
    fixture.Write("mod/text/strings.en.json",
                  Bytes(text::FormatJsonText(layer)));
    CHECK_FALSE(text::DataStore::Open(fixture.root));
    CHECK(text::DataStore::Get() == previous);
    CHECK_FALSE(notices::ConvertBattleNotices(fixture.root, true));
  }
}

namespace {
void CheckNoticeRefusal(const ImportedTextFixture& fixture) {
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  CHECK_FALSE(notices::ConvertBattleNotices(fixture.root, false));
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
}
}  // namespace

TEST_CASE("Battle notice import checks source slots before publication",
          "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  SECTION("overlapping slots") {
    auto battle = fixture.Read("disc/BATTLE/BATTLE.PRG");
    battle.at(notices::kNoticeOffset + 2) = battle.at(notices::kNoticeOffset);
    fixture.Write("disc/BATTLE/BATTLE.PRG", Bytes(battle));
  }
  SECTION("missing original substitution") {
    auto battle = fixture.Read("disc/BATTLE/BATTLE.PRG");
    const auto at =
        battle.find(static_cast<char>(0xFF), notices::kNoticeOffset);
    REQUIRE(at < notices::kNoticeOffset + notices::kNoticeBytes);
    battle.at(at) = static_cast<char>(0xFA);
    battle.at(at + 1) = 6;
    fixture.Write("disc/BATTLE/BATTLE.PRG", Bytes(battle));
  }
  SECTION("changed source outside the table") {
    PublishNotices(fixture);
    auto battle = fixture.Read("disc/BATTLE/BATTLE.PRG");
    battle.at(0) ^= 1;
    fixture.Write("disc/BATTLE/BATTLE.PRG", Bytes(battle));
  }
  CheckNoticeRefusal(fixture);
}

TEST_CASE("Battle notice registration must agree with the shared catalog",
          "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  PublishNotices(fixture);
  auto manifest = text::JsonDocument::parse(fixture.Read("manifest.json"));
  for (auto& output : manifest["outputs"]) {
    if (output.at("id").get<std::string>() != notices::kTextCatalogId) continue;
    for (auto& source : output["dependencies"]) {
      if (source.at("source").get<std::string>() == text::kNoticeSource) {
        source["source_sha256"] = std::string(64, '1');
      }
    }
  }
  fixture.Write("manifest.json", Bytes(text::FormatJsonText(manifest)));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CheckNoticeRefusal(fixture);
}

TEST_CASE(
    "Battle notice import refuses foreign or damaged owners before publication",
    "[battle-notices][extract]") {
  ImportedTextFixture fixture;
  OriginalNotices(fixture);
  SECTION("unregistered provenance") {
    fixture.Write(text::kNoticeImportPath, Bytes("other"));
  }
  SECTION("unregistered text") {
    auto catalog = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
    catalog["strings"]["text.battle.notice.no-targets"] = "Already owned";
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(catalog)));
  }
  SECTION("missing page") {
    PublishNotices(fixture);
    auto catalog = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
    catalog["strings"].erase("text.battle.notice.door.sigil-consumed");
    fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(catalog)));
  }
  SECTION("retained provenance") {
    PublishNotices(fixture);
    fixture.Write(text::kNoticeImportPath, Bytes("{}"));
  }
  CheckNoticeRefusal(fixture);
}

TEST_CASE("Save font conversion preserves all eight CLUT rows",
          "[native-text]") {
  ImportedTextFixture fixture;
  auto image =
      text::LoadImageFiles(fixture.root / "textures" / "ui", "save-font");
  INFO((image ? std::string{} : image.error()));
  REQUIRE(image);
  REQUIRE(image->image.palettes.size() == 8);
  for (std::size_t row = 0; row < image->image.palettes.size(); ++row) {
    for (std::size_t color = 0; color < image->image.PaletteEntries();
         ++color) {
      CHECK(image->image.palettes[row][color] == row * 16 + color);
    }
  }
}

TEST_CASE("Save text conversion preserves edits and its manifest on repeat",
          "[native-text]") {
  ImportedTextFixture fixture;
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"]["text.save.confirm.load"] =
      "Longer native confirmation beyond twenty four bytes";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto stamp =
      std::filesystem::last_write_time(fixture.root / text::kSaveTextPath);
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, false));
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK(std::filesystem::last_write_time(fixture.root / text::kSaveTextPath) ==
        stamp);
  CHECK(strings["strings"]["text.save.choice.yes"] == "YES");
}

TEST_CASE("Save text layers load transactionally and views own reset snapshots",
          "[native-text]") {
  ImportedTextFixture fixture;
  fixture.Write(
      "mod/text/strings.en.json",
      Bytes(
          R"({"schema":"vs.strings","schema_version":1,"font":"font.ui.save","scale":1.25,"strings":{"text.save.confirm.load":"Load this longer native save confirmation after checking it"}})"));
  fixture.Write(
      "catalog-layers.json",
      Bytes(
          R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})"));
  const auto opened = text::DataStore::Open(fixture.root);
  INFO((opened ? "" : opened.error()));
  REQUIRE(opened);
  const auto* original = text::DataStore::Get();
  REQUIRE(original != nullptr);
  REQUIRE(original->SaveText() != nullptr);
  CHECK(original->SaveText()->catalog.scale == 1.25);
  CHECK_NOTHROW(VS::Game::Save::BeginNativeFileText());
  fixture.Write(
      "mod/text/strings.en.json",
      Bytes(
          R"({"schema":"vs.strings","schema_version":1,"font":"font.wrong","scale":1,"strings":{}})"));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK(text::DataStore::Get() == original);
  CHECK_NOTHROW(VS::Game::Save::SelectNativeFileText("text.save.confirm.load"));
  VS::Game::Save::ResetNativeFileText();
  CHECK_NOTHROW(VS::Game::Save::BeginNativeFileText());
}

TEST_CASE("Card location labels do not enter the picker footer layout",
          "[native-text][card-refusal]") {
  ImportedTextFixture fixture;
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  constexpr auto kLocation = "text.save.screen.placeholder.location-59";
  strings["strings"][kLocation] = std::string(4097, 'A');
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  REQUIRE(text::DataStore::Open(fixture.root));
  VS::Game::Save::NativeFileTextResources picker;
  REQUIRE_NOTHROW(VS::Game::Save::BeginNativeFileText(picker));
  CHECK_NOTHROW(
      VS::Game::Save::SelectNativeFileText(picker, "text.save.select"));
  CHECK_THROWS_AS(VS::Game::Save::SelectNativeFileText(picker, kLocation),
                  std::runtime_error);
}

TEST_CASE("Native save text sessions are isolated per picker",
          "[native-text]") {
  ImportedTextFixture fixture;
  fixture.Write(
      "mod/text/strings.en.json",
      Bytes(
          R"({"schema":"vs.strings","schema_version":1,"font":"font.ui.save","scale":1.25,"strings":{"text.save.confirm.load":"Load this longer native save confirmation after checking it"}})"));
  fixture.Write(
      "catalog-layers.json",
      Bytes(
          R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})"));
  const auto opened = text::DataStore::Open(fixture.root);
  INFO((opened ? "" : opened.error()));
  REQUIRE(opened);
  VS::Game::Save::NativeFileTextResources first;
  VS::Game::Save::NativeFileTextResources second;
  CHECK_NOTHROW(VS::Game::Save::BeginNativeFileText(first));
  CHECK_NOTHROW(VS::Game::Save::BeginNativeFileText(second));
  CHECK_NOTHROW(
      VS::Game::Save::SelectNativeFileText(first, "text.save.confirm.load"));
  CHECK_NOTHROW(
      VS::Game::Save::SelectNativeFileText(second, "text.save.confirm.load"));
  VS::Game::Save::ResetNativeFileText(first);
  CHECK_NOTHROW(
      VS::Game::Save::SelectNativeFileText(second, "text.save.confirm.load"));
}

namespace {
void ContributeBatch(
    const ImportedTextFixture& fixture,
    std::span<const VS::Extract::TextContribution> contributions,
    bool force = false) {
  auto start = VS::Extract::StartRun(fixture.root);
  REQUIRE(start);
  if (!start) throw std::runtime_error(start.error());
  auto prepared = VS::Extract::PrepareTextContributions(
      fixture.root, start->previous, contributions, force);
  REQUIRE(prepared);
  if (!prepared) throw std::runtime_error(prepared.error());
  std::vector<VS::Extract::OutputBytes> files;
  for (const auto& file : prepared->files) {
    files.push_back({file.name, file.bytes});
  }
  const auto published = VS::Extract::PublishPreparedBatches(
      fixture.root, start->previous, std::span(&prepared->batch, 1), files);
  INFO(VS::test_support::ErrorOf(published));
  REQUIRE(published);
}

void Contribute(const ImportedTextFixture& fixture,
                const VS::Extract::TextContribution& contribution,
                bool force = false) {
  ContributeBatch(fixture, std::span(&contribution, 1), force);
}

std::array<VS::Extract::TextContribution, 2> EnemyTextContributions() {
  return {VS::Extract::TextContribution{
              "enemies.forest",
              "text.enemies.forest.",
              {"ZONE/FOREST.ZND", std::string(64, 'a')},
              {{"text.enemies.forest.weapon", "Forest blade"}}},
          VS::Extract::TextContribution{
              "enemies.keep",
              "text.enemies.keep.",
              {"ZONE/KEEP.ZND", std::string(64, 'b')},
              {{"text.enemies.keep.weapon", "Keep blade"}}}};
}

text::ConversionOutput SharedTextOutput(const ImportedTextFixture& fixture) {
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto* output = start.previous.Find(VS::Extract::kTextCatalogId);
  if (output == nullptr) FAIL("Missing shared text registration");
  return *output;
}

void AuthorText(const ImportedTextFixture& fixture, std::string_view id,
                std::string_view value) {
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"][id] = value;
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
}

constexpr std::string_view kFontPng = "textures/ui/save-font.png";
constexpr std::string_view kFontPalettes = "textures/ui/save-font.palettes.png";
constexpr std::string_view kFontSidecar = "textures/ui/save-font.image.json";

auto SaveTree(const ImportedTextFixture& fixture) {
  namespace fs = std::filesystem;
  std::map<fs::path, std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(fixture.root)) {
    if (entry.is_regular_file()) {
      files.emplace(entry.path(), VS::test_support::ReadTestFile(entry.path()));
    }
  }
  return files;
}

void EditSaveFont(const ImportedTextFixture& fixture, std::string_view path) {
  const auto directory = fixture.root / "textures" / "ui";
  if (path == kFontSidecar) {
    auto json = text::JsonDocument::parse(fixture.Read(path));
    json["display_name"] = "Authored glyphs";
    fixture.Write(path, Bytes(text::FormatJsonText(json) + "\n"));
  } else {
    auto document = VS::test_support::Required(
        text::LoadImageFiles(directory, "save-font"));
    if (path == kFontPng) {
      document.image.indices.at(0) = 1;
    } else {
      // Row zero also lives in the indexed PNG; edit only a later row.
      document.image.palettes.at(1).at(0) = 1;
    }
    const auto files = VS::test_support::Required(
        VS::Extract::EncodeImageFiles(document, "save-font"));
    const auto file = std::ranges::find(
        files, std::filesystem::path(path).filename().string(),
        &text::ImageFile::name);
    if (file == files.end()) FAIL("Missing encoded save font member");
    fixture.Write(path, file->bytes);
  }
  REQUIRE(text::LoadImageFiles(directory, "save-font").has_value());
}

void CheckSaveFontRecovery(
    const ImportedTextFixture& fixture, bool force,
    const std::map<std::filesystem::path, std::string>& expected) {
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, force));
  CHECK((SaveTree(fixture) == expected));
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, false));
  CHECK((SaveTree(fixture) == expected));
}
}  // namespace

TEST_CASE("An incomplete save font protects independently edited members",
          "[native-text][save-font][repair-confirmed]") {
  const auto [edited, missing] =
      GENERATE(table<std::string_view, std::string_view>(
          {{kFontPng, kFontPalettes},
           {kFontPng, kFontSidecar},
           {kFontPalettes, kFontPng},
           {kFontPalettes, kFontSidecar},
           {kFontSidecar, kFontPng},
           {kFontSidecar, kFontPalettes}}));
  CAPTURE(edited, missing);
  ImportedTextFixture fixture;
  Contribute(fixture, EnemyTextContributions().front());
  AuthorText(fixture, "text.enemies.forest.weapon", "Authored forest blade");
  const auto pristine = SaveTree(fixture);
  EditSaveFont(fixture, edited);
  REQUIRE(std::filesystem::remove(fixture.root / missing));
  const auto before = SaveTree(fixture);

  const auto refused = VS::Extract::ConvertSaveText(fixture.root, false);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains(edited));
  CHECK(refused.error().contains("--force"));
  CHECK((SaveTree(fixture) == before));
  CheckSaveFontRecovery(fixture, true, pristine);
}

TEST_CASE("Save font repair restores a missing member with pristine siblings",
          "[native-text][save-font][repair-confirmed]") {
  const auto missing = GENERATE(kFontPng, kFontPalettes, kFontSidecar);
  CAPTURE(missing);
  ImportedTextFixture fixture;
  AuthorText(fixture, "text.save.confirm.load", "Authored confirmation");
  const auto before = SaveTree(fixture);
  const auto retained =
      fixture.root / (missing == kFontPng ? kFontPalettes : kFontPng);
  const auto stamp = std::filesystem::last_write_time(retained);
  REQUIRE(std::filesystem::remove(fixture.root / missing));
  CheckSaveFontRecovery(fixture, false, before);
  CHECK(std::filesystem::last_write_time(retained) == stamp);
}

TEST_CASE(
    "Batched text contributions preserve per-source edits and repeat bytes",
    "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  ContributeBatch(fixture, contributions);
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"]["text.enemies.keep.weapon"] = "Authored keep blade";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  contributions[0].source.source_sha256 = std::string(64, 'c');
  contributions[0].strings["text.enemies.forest.weapon"] = "New forest blade";
  ContributeBatch(fixture, contributions);
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto stamp =
      std::filesystem::last_write_time(fixture.root / text::kSaveTextPath);
  ContributeBatch(fixture, contributions);
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK(std::filesystem::last_write_time(fixture.root / text::kSaveTextPath) ==
        stamp);
  const auto retained = text::JsonDocument::parse(before);
  CHECK(retained["strings"]["text.enemies.keep.weapon"] ==
        "Authored keep blade");
  CHECK(retained["strings"]["text.enemies.forest.weapon"] ==
        "New forest blade");
  CHECK(retained["strings"].contains("text.save.select"));
}

TEST_CASE("Save text publication rolls back a locked manifest",
          "[native-text][converter-publication]") {
  ImportedTextFixture fixture;
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"]["text.save.confirm.load"] = "Authored confirmation";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto path = fixture.root / "manifest.json";
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto result = VS::Extract::ConvertSaveText(fixture.root, true);
  CloseHandle(lock);
  if (result) FAIL("Locked manifest was replaced");
  CHECK(result.error().contains("manifest.json"));
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK_FALSE(std::filesystem::exists(fixture.root / "manifest.json.tmp"));
}

TEST_CASE("Batched text shares one source dependency without duplicate claims",
          "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  contributions[1].source = contributions[0].source;
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, contributions, false));
  REQUIRE(prepared.batch.outputs.size() == 1);
  CHECK(prepared.batch.outputs.front().source == "MENU/MCMAN.BIN");
  REQUIRE(prepared.batch.outputs.front().dependencies.size() == 1);
  CHECK(prepared.batch.outputs.front().dependencies.front().source ==
        "ZONE/FOREST.ZND");
  const auto catalog = VS::test_support::Required(
      text::ParseNativeStrings(Bytes(prepared.catalog_json)));
  CHECK(catalog.strings.contains("text.enemies.forest.weapon"));
  CHECK(catalog.strings.contains("text.enemies.keep.weapon"));
}

TEST_CASE("Shared text dependency order does not follow contributor insertion",
          "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  const auto contributions = EnemyTextContributions();
  const std::size_t first = GENERATE(0, 1);
  Contribute(fixture, contributions[first]);
  Contribute(fixture, contributions[1 - first]);
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto* output = start.previous.Find(VS::Extract::kTextCatalogId);
  if (output == nullptr) FAIL("Missing shared text registration");
  const std::vector expected{contributions[0].source, contributions[1].source};
  CHECK(output->dependencies == expected);
  const auto manifest = fixture.Read("manifest.json");
  ContributeBatch(fixture, contributions);
  CHECK(fixture.Read("manifest.json") == manifest);
}

TEST_CASE("A text owner can move a key without replacing the author's value",
          "[text-preflight][enemy-role-authoring]") {
  ImportedTextFixture fixture;
  auto contribution = EnemyTextContributions().front();
  constexpr std::string_view kPrevious = "text.enemies.forest.weapon";
  constexpr std::string_view kNew = "text.enemies.forest.blade";
  contribution.strings[std::string(kPrevious)] = "Custom blade";
  Contribute(fixture, contribution);
  constexpr std::array kMoves{std::pair{kPrevious, kNew}};
  contribution.renames = kMoves;
  contribution.strings = {{std::string(kNew), "Default"}};
  Contribute(fixture, contribution);
  const auto catalog =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  CHECK_FALSE(catalog.at("strings").contains(kPrevious));
  CHECK(catalog.at("strings").at(kNew) == "Custom blade");
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  CHECK_FALSE(VS::Extract::PrepareTextContribution(fixture.root, start.previous,
                                                   contribution, false));
}

TEST_CASE("Composite text sources are shared retained and removed by owner",
          "[native-text][text-dependencies]") {
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  const text::SourceDependency shared{"BATTLE/BATTLE.PRG",
                                      std::string(64, 'c')};
  contributions[0].dependencies = {shared};
  contributions[1].dependencies = {shared, contributions[0].source};
  ContributeBatch(fixture, contributions);
  const std::vector expected{shared, contributions[0].source,
                             contributions[1].source};
  CHECK(SharedTextOutput(fixture).dependencies == expected);
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, true));
  CHECK(SharedTextOutput(fixture).dependencies == expected);
  contributions[0].dependencies.clear();
  Contribute(fixture, contributions[0]);
  CHECK(SharedTextOutput(fixture).dependencies == expected);
  contributions[1].dependencies.clear();
  Contribute(fixture, contributions[1]);
  const std::vector remaining{contributions[0].source, contributions[1].source};
  CHECK(SharedTextOutput(fixture).dependencies == remaining);
}

TEST_CASE("Composite text dependency changes refresh only their owner",
          "[native-text][text-dependencies]") {
  const auto change = GENERATE("hash", "added", "removed");
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  contributions[0].dependencies = {{"BATTLE/BATTLE.PRG", std::string(64, 'c')}};
  contributions[1].dependencies = {{"SLUS_010.40", std::string(64, 'd')}};
  ContributeBatch(fixture, contributions);
  AuthorText(fixture, "text.enemies.forest.weapon", "Authored forest blade");
  AuthorText(fixture, "text.enemies.keep.weapon", "Authored keep blade");
  if (change == std::string_view("hash")) {
    contributions[0].dependencies.front().source_sha256 = std::string(64, 'e');
  } else if (change == std::string_view("added")) {
    contributions[0].dependencies.push_back(contributions[1].source);
  } else {
    contributions[0].dependencies.clear();
  }
  contributions[0].strings["text.enemies.forest.weapon"] = "New forest blade";
  ContributeBatch(fixture, contributions);
  const auto strings =
      text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  CHECK(strings["strings"]["text.enemies.forest.weapon"] == "New forest blade");
  CHECK(strings["strings"]["text.enemies.keep.weapon"] ==
        "Authored keep blade");
}

TEST_CASE("Unchanged composite text retains authored bytes and timestamps",
          "[native-text][text-dependencies]") {
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  contributions[0].dependencies = {{"BATTLE/BATTLE.PRG", std::string(64, 'c')}};
  ContributeBatch(fixture, contributions);
  AuthorText(fixture, "text.enemies.forest.weapon", "Authored forest blade");
  const auto strings = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto ownership = fixture.Read(VS::Extract::kTextOwnershipPath);
  const auto stamp =
      std::filesystem::last_write_time(fixture.root / text::kSaveTextPath);
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, contributions, false));
  CHECK(prepared.files.empty());
  ContributeBatch(fixture, contributions);
  CHECK(fixture.Read(text::kSaveTextPath) == strings);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK(fixture.Read(VS::Extract::kTextOwnershipPath) == ownership);
  CHECK(std::filesystem::last_write_time(fixture.root / text::kSaveTextPath) ==
        stamp);
}

TEST_CASE("Malformed composite text sources refuse the whole prepared batch",
          "[native-text][text-dependencies]") {
  const auto [failure, expected] = GENERATE(table<std::string, std::string>({
      {"hash", "invalid contributor source/hash"},
      {"empty", "invalid contributor source/hash"},
      {"duplicate", "sorted without repeats"},
      {"order", "sorted without repeats"},
      {"primary", "primary source"},
      {"conflict", "inconsistent text source hashes"},
      {"primary-conflict", "inconsistent text source hashes"},
  }));
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  const text::SourceDependency shared{"BATTLE/BATTLE.PRG",
                                      std::string(64, 'c')};
  contributions[0].dependencies = {shared};
  auto& dependencies = contributions[1].dependencies;
  dependencies = {shared};
  if (failure == "hash") dependencies.front().source_sha256 = "invalid";
  if (failure == "empty") dependencies.front().source.clear();
  if (failure == "duplicate") dependencies.push_back(shared);
  if (failure == "order") {
    dependencies.insert(dependencies.begin(),
                        {"SLUS_010.40", shared.source_sha256});
  }
  if (failure == "primary") dependencies = {contributions[1].source};
  if (failure == "conflict") {
    dependencies.front().source_sha256 = std::string(64, 'd');
  }
  if (failure == "primary-conflict") {
    dependencies.front().source = contributions[0].source.source;
  }
  const auto strings = fixture.Read(text::kSaveTextPath);
  const auto ownership = fixture.Read(VS::Extract::kTextOwnershipPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto refused = VS::Extract::PrepareTextContributions(
      fixture.root, start.previous, contributions, false);
  if (refused) FAIL("Malformed composite source accepted");
  CHECK(refused.error().contains(expected));
  CHECK(fixture.Read(text::kSaveTextPath) == strings);
  CHECK(fixture.Read(VS::Extract::kTextOwnershipPath) == ownership);
  CHECK(fixture.Read("manifest.json") == manifest);
}

TEST_CASE("Text ownership refuses malformed persisted dependency metadata",
          "[native-text][text-dependencies]") {
  const auto [failure, expected] = GENERATE(table<std::string, std::string>({
      {"array", "dependencies: expected an array"},
      {"member", "unknown member"},
      {"missing", "invalid contributor source/hash"},
      {"legacy", "not supported by ownership version 1"},
      {"future", "invalid ownership"},
  }));
  ImportedTextFixture fixture;
  auto ownership =
      text::JsonDocument::parse(fixture.Read(VS::Extract::kTextOwnershipPath));
  auto& dependencies = ownership["owners"]["save"]["dependencies"];
  dependencies =
      text::JsonDocument::array({{{"source", "BATTLE/BATTLE.PRG"},
                                  {"source_sha256", std::string(64, 'c')}}});
  if (failure == "array") dependencies = text::JsonDocument::object();
  if (failure == "member") dependencies.front()["typo"] = 1;
  if (failure == "missing") dependencies.front().erase("source_sha256");
  if (failure == "legacy") ownership["schema_version"] = 1;
  if (failure == "future") ownership["schema_version"] = 3;
  fixture.Write(VS::Extract::kTextOwnershipPath,
                Bytes(text::FormatJsonText(ownership)));
  const auto before = fixture.Read(VS::Extract::kTextOwnershipPath);
  const auto strings = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto refused = VS::Extract::ConvertSaveText(fixture.root, false);
  if (refused) FAIL("Malformed persisted dependency metadata accepted");
  CHECK(refused.error().contains(expected));
  CHECK(fixture.Read(text::kSaveTextPath) == strings);
  CHECK(fixture.Read(VS::Extract::kTextOwnershipPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
}

TEST_CASE("Shared composite source changes require all affected owners",
          "[native-text][text-dependencies]") {
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  const text::SourceDependency shared{"BATTLE/BATTLE.PRG",
                                      std::string(64, 'c')};
  for (auto& contribution : contributions) contribution.dependencies = {shared};
  ContributeBatch(fixture, contributions);
  contributions[1].dependencies.front().source_sha256 = std::string(64, 'd');
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto manifest = fixture.Read("manifest.json");
  const auto ownership = fixture.Read(VS::Extract::kTextOwnershipPath);
  const auto refused = VS::Extract::PrepareTextContribution(
      fixture.root, start.previous, contributions[1], false);
  if (refused) FAIL("Conflicting retained source owner accepted");
  CHECK(refused.error().contains("inconsistent text source hashes"));
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK(fixture.Read(VS::Extract::kTextOwnershipPath) == ownership);
  contributions[0].dependencies = contributions[1].dependencies;
  ContributeBatch(fixture, contributions);
  const std::vector expected{contributions[0].dependencies.front(),
                             contributions[0].source, contributions[1].source};
  CHECK(SharedTextOutput(fixture).dependencies == expected);
}

TEST_CASE("Version one text owners migrate without replacing authored values",
          "[native-text][text-dependencies]") {
  ImportedTextFixture fixture;
  const auto contributions = EnemyTextContributions();
  ContributeBatch(fixture, contributions);
  AuthorText(fixture, "text.save.select", "Authored save selection");
  AuthorText(fixture, "text.enemies.forest.weapon", "Authored forest blade");
  auto ownership =
      text::JsonDocument::parse(fixture.Read(VS::Extract::kTextOwnershipPath));
  ownership["schema_version"] = 1;
  for (auto& owner : ownership["owners"]) owner.erase("dependencies");
  fixture.Write(VS::Extract::kTextOwnershipPath,
                Bytes(text::FormatJsonText(ownership)));
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto stamp =
      std::filesystem::last_write_time(fixture.root / text::kSaveTextPath);
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, false));
  CHECK(text::JsonDocument::parse(fixture.Read(
            VS::Extract::kTextOwnershipPath))["schema_version"] == 2);
  ContributeBatch(fixture, contributions);
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(std::filesystem::last_write_time(fixture.root / text::kSaveTextPath) ==
        stamp);
}

TEST_CASE("Published composite text refuses changed or deleted source files",
          "[native-text][text-dependencies]") {
  ImportedTextFixture fixture;
  const auto primary = VS::test_support::Required(
      VS::Extract::ReadSource(fixture.root, "MENU/MCMAN.BIN"));
  const auto dependency = VS::test_support::Required(
      VS::Extract::ReadSource(fixture.root, "TITLE/TITLE.PRG"));
  const VS::Extract::TextContribution contribution{
      "enemies",
      "text.enemies.",
      {primary.path, VS::Extract::HashOf(primary)},
      {{"text.enemies.weapon", "Enemy blade"}},
      {{dependency.path, VS::Extract::HashOf(dependency)}}};
  Contribute(fixture, contribution);
  const auto store =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  const text::ConverterVersion converter{VS::Extract::kTextCatalogConverter, 1};
  REQUIRE(store->RequireConversion(VS::Extract::kTextCatalogId, converter));
  const auto path = "disc/" + dependency.path;
  SECTION("Changed dependency") {
    auto changed = dependency.bytes;
    changed.front() = std::byte{1};
    fixture.Write(path, changed);
  }
  SECTION("Deleted dependency") {
    REQUIRE(std::filesystem::remove(fixture.root / path));
  }
  const auto refused =
      store->RequireConversion(VS::Extract::kTextCatalogId, converter);
  if (refused) FAIL("Stale composite text accepted");
  CHECK(refused.error().contains("TITLE"));
  fixture.Write(path, dependency.bytes);
  CHECK(store->RequireConversion(VS::Extract::kTextCatalogId, converter));
}

TEST_CASE("Prepared publication refuses incomplete registration before writing",
          "[native-text][converter-publication]") {
  const auto [failure, expected] = GENERATE(table<std::string, std::string>({
      {"version", "version from 1"},
      {"hash", "lowercase SHA-256"},
      {"duplicate", "duplicate publication batch"},
      {"converter", "differs from its publication batch"},
      {"missing", "missing retained publication file"},
      {"unregistered", "not listed by a batch"},
  }));
  ImportedTextFixture fixture;
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, EnemyTextContributions(), false));
  std::vector batches{prepared.batch};
  std::vector<VS::Extract::OutputBytes> files;
  for (const auto& file : prepared.files) {
    files.push_back({file.name, file.bytes});
  }
  auto& batch = batches.front();
  if (failure == "version") batch.version = 0;
  if (failure == "hash") batch.outputs.front().source_sha256 = "invalid";
  if (failure == "duplicate") batches.push_back(batch);
  if (failure == "converter") {
    batch.outputs.front().converter = text::kSaveTextConverter;
  }
  if (failure == "missing") {
    batch.outputs.front().files.push_back("missing.csv");
  }
  if (failure == "unregistered") {
    files.push_back({"foreign.csv", Bytes("foreign")});
  }
  const auto result = VS::Extract::PublishPreparedBatches(
      fixture.root, start.previous, batches, files);
  if (result) FAIL("Invalid publication was accepted");
  CHECK(result.error().contains(expected));
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK_FALSE(std::filesystem::exists(fixture.root / "foreign.csv"));
}

TEST_CASE("Batched text refuses invalid late contributions without publication",
          "[native-text][text-preflight]") {
  const auto [failure, expected] = GENERATE(table<std::string, std::string>({
      {"empty", "missing source owners"},
      {"owner", "duplicate text contributor"},
      {"id", "ID collision"},
      {"source", "inconsistent text source hashes"},
      {"hash", "invalid contributor source/hash"},
      {"control", "unsupported"},
  }));
  ImportedTextFixture fixture;
  auto contributions = EnemyTextContributions();
  std::span<const VS::Extract::TextContribution> batch = contributions;
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto ownership = fixture.Read(VS::Extract::kTextOwnershipPath);
  const auto manifest = fixture.Read("manifest.json");
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  if (failure == "empty") {
    batch = {};
  } else if (failure == "owner") {
    contributions[1].owner = contributions[0].owner;
  } else if (failure == "id") {
    contributions[1].prefix = contributions[0].prefix;
    contributions[1].strings = contributions[0].strings;
  } else if (failure == "source") {
    contributions[1].source.source = contributions[0].source.source;
  } else if (failure == "hash") {
    contributions[1].source.source_sha256 = "invalid";
  } else if (failure == "control") {
    contributions[1].strings["text.enemies.keep.weapon"] = "{wait:30}";
  }
  const auto refused = VS::Extract::PrepareTextContributions(
      fixture.root, start.previous, batch, false);
  if (refused) FAIL("Invalid text batch accepted");
  CHECK(refused.error().contains(expected));
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(fixture.Read(VS::Extract::kTextOwnershipPath) == ownership);
  CHECK(fixture.Read("manifest.json") == manifest);
}

TEST_CASE("Text preflight returns retained edits when no output file changes",
          "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  const auto contributions = EnemyTextContributions();
  ContributeBatch(fixture, contributions);
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"]["text.enemies.keep.weapon"] = "Authored keep blade";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, contributions, false));
  CHECK(prepared.files.empty());
  CHECK(text::JsonDocument::parse(
            prepared.catalog_json)["strings"]["text.enemies.keep.weapon"] ==
        "Authored keep blade");
}

TEST_CASE(
    "Pending native text uses current layers and registered font validation",
    "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, EnemyTextContributions(), false));
  fixture.Write(
      "mod/text/strings.en.json",
      Bytes(
          R"({"schema":"vs.strings","schema_version":1,"font":"font.ui.save","scale":1.25,"strings":{"text.enemies.keep.weapon":"Modded blade"}})"));
  fixture.Write(
      "catalog-layers.json",
      Bytes(
          R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})"));
  fixture.Write(text::kSaveTextPath, Bytes("invalid previous text"));
  const auto resources =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  const auto preview = VS::test_support::Required(
      text::PreviewNativeTextAssets(*resources, Bytes(prepared.catalog_json)));
  CHECK(preview.catalog.scale == 1.25);
  CHECK(preview.catalog.strings.at("text.enemies.keep.weapon") ==
        VS::test_support::Required(
            text::ParseNativeText("Modded blade", "text.test")));
  CHECK(preview.catalog.strings.contains("text.enemies.forest.weapon"));
  CHECK(fixture.Read(text::kSaveTextPath) == "invalid previous text");
  CHECK_FALSE(text::LoadSaveTextAssets(*resources));
}

TEST_CASE("Pending native text rejects missing glyphs and incompatible fonts",
          "[native-text][text-preflight]") {
  ImportedTextFixture fixture;
  const auto resources =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  auto pending = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  std::string_view expected;
  SECTION("Missing glyph") {
    pending["strings"]["text.test"] = "Hi\xF0\x9F\x90\xBA";
    expected = "text.test: token 2: missing font glyph";
  }
  SECTION("Missing font identity") {
    pending["font"] = "font.missing";
    expected = "unresolved font/image reference";
  }
  SECTION("Malformed font") {
    fixture.Write(text::kSaveFontPath, Bytes("invalid font"));
    expected = "JSON";
  }
  const auto refused = text::PreviewNativeTextAssets(
      *resources, Bytes(text::FormatJsonText(pending)));
  if (refused) FAIL("Invalid pending text resources accepted");
  CHECK(refused.error().contains(expected));
}

TEST_CASE(
    "Shared text contributions preserve foreign owners edits and stable repeat "
    "timestamps",
    "[native-text][bestiary]") {
  ImportedTextFixture fixture;
  auto strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  strings["strings"]["text.save.select"] = "My authored save selection";
  fixture.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(strings)));
  const VS::Extract::TextContribution contribution{
      "bestiary",
      "text.bestiary.",
      {"SMALL/MON.BIN", std::string(64, 'a')},
      {{"text.bestiary.notes.name", "Native field notes"}}};
  Contribute(fixture, contribution);
  CHECK(text::JsonDocument::parse(
            fixture.Read(text::kSaveTextPath))["strings"]["text.save.select"] ==
        "My authored save selection");
  REQUIRE(VS::Extract::ConvertSaveText(fixture.root, true));
  strings = text::JsonDocument::parse(fixture.Read(text::kSaveTextPath));
  CHECK(strings["strings"]["text.bestiary.notes.name"] == "Native field notes");
  const auto before = fixture.Read(text::kSaveTextPath);
  const auto stamp =
      std::filesystem::last_write_time(fixture.root / text::kSaveTextPath);
  Contribute(fixture, contribution);
  CHECK(fixture.Read(text::kSaveTextPath) == before);
  CHECK(std::filesystem::last_write_time(fixture.root / text::kSaveTextPath) ==
        stamp);
}

TEST_CASE(
    "Shared text contributions reject ID collisions and invalid native "
    "controls before publication",
    "[native-text][bestiary]") {
  ImportedTextFixture fixture;
  auto start = VS::Extract::StartRun(fixture.root);
  REQUIRE(start);
  if (!start) throw std::runtime_error(start.error());
  VS::Extract::TextContribution collision{
      "bestiary",
      "text.",
      {"SMALL/MON.BIN", std::string(64, 'a')},
      {{"text.save.select", "Wrong owner"}}};
  CHECK_FALSE(VS::Extract::PrepareTextContribution(
      fixture.root, start->previous, collision, false));
  collision.strings = {{"text.bestiary.notes", "{spacing:40}Opaque"}};
  CHECK(VS::Extract::PrepareTextContribution(fixture.root, start->previous,
                                             collision, false));
  collision.strings = {{"text.bestiary.notes", "{wait:40}Opaque"}};
  CHECK_FALSE(VS::Extract::PrepareTextContribution(
      fixture.root, start->previous, collision, false));
  CHECK(text::JsonDocument::parse(fixture.Read(text::kSaveTextPath))["strings"]
            .size() == 27);
}

TEST_CASE(
    "Shared text refuses multiple physical catalog owners in import and "
    "runtime",
    "[native-text][bestiary]") {
  ImportedTextFixture fixture;
  REQUIRE(text::DataStore::Open(fixture.root));
  const auto* original = text::DataStore::Get();
  auto manifest = text::JsonDocument::parse(fixture.Read("manifest.json"));
  auto other = manifest["outputs"].front();
  other["id"] = "text.other-owner";
  other["files"] = {std::string(text::kSaveTextPath)};
  manifest["outputs"].push_back(other);
  fixture.Write("manifest.json", Bytes(text::FormatJsonText(manifest)));
  auto start = VS::Extract::StartRun(fixture.root);
  REQUIRE(start);
  if (!start) throw std::runtime_error(start.error());
  const VS::Extract::TextContribution contribution{
      "bestiary",
      "text.bestiary.",
      {"SMALL/MON.BIN", std::string(64, 'a')},
      {{"text.bestiary.notes", "Notes"}}};
  CHECK_FALSE(VS::Extract::PrepareTextContribution(
      fixture.root, start->previous, contribution, false));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  CHECK(text::DataStore::Get() == original);
}

namespace {
void WriteEnemyStoreTable(const ImportedTextFixture& fixture,
                          const text::CatalogTableSource& source,
                          std::string_view csv) {
  fixture.Write(source.file.generic_string(), Bytes(csv));
  auto schema = source.file;
  schema.replace_extension(".schema.json");
  fixture.Write(schema.generic_string(),
                Bytes(text::FormatTableSchema(source.spec)));
}

void AddEnemySharedCatalogs(const ImportedTextFixture& fixture,
                            text::ConversionManifest& manifest) {
  VS::test_support::AddItemCatalog(fixture.root,
                                   VS::test_support::AllItemRows(), manifest);
  VS::test_support::AddActionCategoryCatalog(
      fixture.root, VS::test_support::OriginalActionCategories(), manifest);
  VS::test_support::AddActionCatalog(
      fixture.root, VS::test_support::SyntheticActions().definitions, manifest);
  const auto materials = text::OriginalMaterialDefinitions();
  WriteEnemyStoreTable(fixture, text::MaterialCatalogSource(),
                       text::FormatMaterials(materials));
  manifest.converters.emplace(text::kMaterialConverterName,
                              text::kMaterialConverterVersion);
  manifest.outputs.push_back(
      {.id = std::string(text::kMaterialOutputId),
       .source = std::string(text::kMaterialSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(text::kMaterialConverterName),
       .files = {std::string(text::kMaterialTablePath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

VS::Extract::SourceFile EnemyStoreArchetype() {
  text::ShpFile shape;
  shape.bones = {{.parent = 0x2F}};
  shape.groups = {{.bone = 0, .end = 3}};
  shape.vertices = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
  shape.parts.front() = {{.flags = 4, .vertices = {0, 1, 2, 0}}};
  shape.limb_ranges.front() = 1;
  shape.texture = text::ShpTexture{.flags = text::kShp8BitTexture,
                                   .width_byte = 1,
                                   .height_byte = 1,
                                   .palette_words = 16,
                                   .palettes = std::vector<std::uint16_t>(32),
                                   .pixels = std::vector<std::uint8_t>(4)};
  auto body = text::EncodeShp(shape);
  if (!body) FAIL(body.error());
  text::ZudFile archetype;
  archetype.identity[2] = text::kBareHandsWeaponCategory;
  archetype.sections.front() = std::move(*body);
  auto bytes = text::EncodeZudFile(archetype);
  if (!bytes) FAIL(bytes.error());
  return {.path = "MAP/Z001U00.ZUD", .bytes = std::move(*bytes)};
}

text::SourceDependency AddEnemyStoreArchetype(
    const ImportedTextFixture& fixture, text::ConversionManifest& manifest,
    const VS::Extract::SourceFile& program) {
  const auto source = EnemyStoreArchetype();
  auto converted = VS::Extract::ConvertZudArchetype(
      {.zud = source,
       .id = "archetype.training-guard",
       .parts = std::vector<std::optional<VS::Extract::ZudPart>>(
           text::kZudSectionCount),
       .lender = std::nullopt,
       .lender_id = {},
       .events = {.source = program.path,
                  .source_sha256 = VS::Extract::HashOf(program),
                  .lengths =
                      std::vector<std::uint8_t>(text::kSeqEventLengthCount)},
       .items = nullptr});
  if (!converted) FAIL(converted.error());
  fixture.Write("disc/" + source.path, source.bytes);
  fixture.Write("files.tsv", Bytes(fixture.Read("files.tsv") + "2000\t" +
                                   std::to_string(source.bytes.size()) +
                                   "\traw\t" + source.path + "\n"));
  REQUIRE(VS::Extract::WriteImageFiles(fixture.root / text::kArchetypeDirectory,
                                       converted->files));
  manifest.converters.emplace(text::kZudArchetypeConverterName,
                              text::kZudArchetypeConverterVersion);
  manifest.outputs.push_back(std::move(converted->output));
  return {.source = source.path, .source_sha256 = VS::Extract::HashOf(source)};
}

std::string EnemyStoreRow(
    const text::TableSpec& spec,
    const std::map<std::string_view, std::string_view>& values) {
  std::vector<std::string> cells;
  for (const auto& column : spec.columns) {
    const auto found = values.find(column.name);
    cells.emplace_back(found == values.end() ? "0" : found->second);
  }
  const std::array rows{cells};
  return text::FormatTable(spec, rows);
}

void WriteStoreEnemy(const ImportedTextFixture& fixture, std::uint32_t hp) {
  const auto source = text::EnemyCatalogSources().front();
  const auto health = std::to_string(hp);
  WriteEnemyStoreTable(
      fixture, source,
      EnemyStoreRow(source.spec, {{"id", "enemy.fixture"},
                                  {"extends", ""},
                                  {"species", "species.fixture"},
                                  {"name", ""},
                                  {"archetype", ""},
                                  {"loadout", "loadout.fixture"},
                                  {"loot", "loot.fixture"},
                                  {"hp", health},
                                  {"movement_class", "walk"},
                                  {"gait_class", "none"},
                                  {"status_immunities", "none"},
                                  {"mobility", "none"},
                                  {"default_target_part", "head"},
                                  {"tile_step_limit", "1"},
                                  {"relation_category", "passive"},
                                  {"flee_rule", "below-quarter-hp"},
                                  {"avoided_trap_marks", "none"}}));
}

void WriteEnemyStoreDefinitions(const ImportedTextFixture& fixture) {
  const auto plans = text::BodyPlanCatalogSources();
  WriteEnemyStoreTable(fixture, plans.front(), "id\nbody.fixture\n");
  WriteEnemyStoreTable(fixture, plans.back(),
                       "id,body_plan,part,order,bone,name\n"
                       "part.fixture,body.fixture,head,0,0,Head\n");
  WriteEnemyStoreTable(fixture, text::SpeciesCatalogSource(),
                       "id,name,class,body_plan,archetype,legacy_kind\n"
                       "species.fixture,text.save.select,beast,body.fixture,"
                       "archetype.training-guard,\n");
  WriteEnemyStoreTable(fixture, text::LoadoutCatalogSources().front(),
                       "id,extends,weapon,shield,accessory,unarmed_"
                       "name\nloadout.fixture,,,,,\n");
  WriteEnemyStoreTable(fixture, text::EnemyLootCatalogSources().front(),
                       "id\nloot.fixture\n");
  const auto parts = text::EnemyCatalogSources()[1];
  WriteEnemyStoreTable(fixture, parts,
                       EnemyStoreRow(parts.spec, {{"id", "part.enemy.fixture"},
                                                  {"enemy", "enemy.fixture"},
                                                  {"part", "head"},
                                                  {"actions", "none"}}));
  WriteStoreEnemy(fixture, 123);
  WriteEnemyStoreTable(fixture, text::EnemyCatalogSources().back(),
                       "id,legacy_model_id,secondary_body,model_less\n"
                       "enemy.fixture,196,,disabled\n");
}

text::ConversionManifest PublishEnemyStore(const ImportedTextFixture& fixture) {
  auto loaded = text::LoadConversionManifest(fixture.root);
  if (!loaded || !*loaded) FAIL("missing fixture conversion manifest");
  auto manifest = std::move(**loaded);
  AddEnemySharedCatalogs(fixture, manifest);
  const VS::Extract::SourceFile source{
      .path = std::string(text::kEnemyCatalogSource),
      .bytes = std::vector<std::byte>(text::kSeqEventLengthsAt +
                                      text::kSeqEventLengthCount)};
  fixture.Write("disc/" + source.path, source.bytes);
  fixture.Write("files.tsv", Bytes(fixture.Read("files.tsv") + "1000\t" +
                                   std::to_string(source.bytes.size()) +
                                   "\traw\t" + source.path + "\n"));
  const auto archetype = AddEnemyStoreArchetype(fixture, manifest, source);
  text::ConversionOutput output{
      .id = std::string(text::kEnemyCatalogOutputId),
      .source = source.path,
      .source_sha256 = VS::Extract::HashOf(source),
      .converter = std::string(text::kEnemyCatalogConverter.name),
      .files = {},
      .dependencies = {archetype},
      .note = {},
      .alias_of = {}};
  for (const auto& table : text::EnemyCatalogGraphSources()) {
    WriteEnemyStoreTable(fixture, table, text::FormatTable(table.spec, {}));
    output.files.push_back(table.file.generic_string());
    auto schema = table.file;
    schema.replace_extension(".schema.json");
    output.files.push_back(schema.generic_string());
  }
  WriteEnemyStoreDefinitions(fixture);
  manifest.converters.emplace(text::kEnemyCatalogConverter.name,
                              text::kEnemyCatalogConverter.version);
  manifest.outputs.push_back(std::move(output));
  REQUIRE(VS::Extract::WriteConversionManifest(fixture.root, manifest));
  return manifest;
}

void WriteIncompatibleEnemyEquipment(const ImportedTextFixture& fixture) {
  const auto armor = text::ArmorTemplateCatalogSource();
  const std::map<std::string_view, std::string_view> fields{
      {"id", "armor.fixture"},
      {"extends", ""},
      {"item", "accessory.item-207"},
      {"material", "material.iron"},
      {"model", "none"}};
  WriteEnemyStoreTable(fixture, armor, EnemyStoreRow(armor.spec, fields));
  WriteEnemyStoreTable(fixture, text::LoadoutCatalogSources().back(),
                       "id,loadout,part,armor\n"
                       "binding.fixture,loadout.fixture,head,armor.fixture\n");
}

const text::DataStore& OpenEnemyStore(const ImportedTextFixture& fixture) {
  const auto opened = text::DataStore::Open(fixture.root);
  if (!opened) FAIL(opened.error());
  return *text::DataStore::Get();
}

void BreakEnemyStore(const ImportedTextFixture& fixture,
                     text::ConversionManifest& manifest,
                     std::string_view failure) {
  if (failure == "converter" || failure == "old-converter") {
    manifest.converters[std::string(text::kEnemyCatalogConverter.name)] =
        failure == "converter" ? text::kEnemyCatalogConverter.version + 1
                               : text::kEnemyCatalogConverter.version - 1;
  } else if (failure == "converter-name") {
    manifest.outputs.back().converter = "fixture-csv";
    manifest.converters.emplace("fixture-csv", 1);
  } else if (failure == "schema") {
    manifest.outputs.back().files.pop_back();
  } else if (failure == "owner") {
    auto other = manifest.outputs.back();
    other.id = "catalog.enemy-overlap";
    other.converter = "fixture-csv";
    other.files.resize(1);
    manifest.converters.emplace(other.converter, 1);
    manifest.outputs.push_back(std::move(other));
  } else if (failure == "dependency") {
    std::erase_if(manifest.outputs, [](const text::ConversionOutput& output) {
      return output.id == text::kMaterialOutputId;
    });
  } else if (failure == "text") {
    std::erase_if(manifest.outputs, [](const text::ConversionOutput& output) {
      return output.id == text::kSaveTextId;
    });
  } else if (failure == "source") {
    const std::array bytes{std::byte{1}};
    fixture.Write("disc/" + std::string(text::kEnemyCatalogSource), bytes);
  } else if (failure == "equipment") {
    WriteIncompatibleEnemyEquipment(fixture);
  } else if (failure == "body") {
    const std::string file = "models/archetypes/training-guard.json";
    auto archetype = text::JsonDocument::parse(fixture.Read(file));
    archetype["body"] = {{"model", "model.missing"}};
    fixture.Write(file, Bytes(text::FormatJsonText(archetype)));
  } else {
    FAIL("unknown registration failure fixture");
  }
}
}  // namespace

TEST_CASE("Data stores publish owned enemy graphs and reload shared SQL caches",
          "[native-text][enemy-store]") {
  ImportedTextFixture fixture;
  static_cast<void>(PublishEnemyStore(fixture));
  const auto original = OpenEnemyStore(fixture).EnemiesShared();
  if (original == nullptr) FAIL("missing owned enemy graph");
  const auto* cached = OpenEnemyStore(fixture).CatalogTables();
  if (cached == nullptr) FAIL("missing compiled catalogs");
  CHECK(cached->CacheHit());
  WriteStoreEnemy(fixture, 456);
  const auto* current = OpenEnemyStore(fixture).Enemies();
  if (current == nullptr) FAIL("missing enemy graph");
  if (current->Definitions().size() != 1 ||
      original->Definitions().size() != 1) {
    FAIL("missing enemy definition");
  }
  CHECK(current->Definitions().front().stats.hp == 456);
  CHECK(original->Definitions().front().stats.hp == 123);
  CHECK(current->Definitions().front().name == "text.save.select");
}

TEST_CASE(
    "Failed enemy registration leaves the active store and SQL cache intact",
    "[native-text][enemy-store]") {
  ImportedTextFixture fixture;
  auto manifest = PublishEnemyStore(fixture);
  const auto* original = &OpenEnemyStore(fixture);
  const auto cache = fixture.Read(".cache/catalog.sqlite");
  if (cache.empty()) FAIL("missing published catalog cache");
  const auto failure =
      GENERATE("converter", "old-converter", "converter-name", "schema",
               "owner", "dependency", "text", "source", "equipment", "body");
  CAPTURE(failure);
  BreakEnemyStore(fixture, manifest, failure);
  REQUIRE(VS::Extract::WriteConversionManifest(fixture.root, manifest));
  const auto refused = text::DataStore::Open(fixture.root);
  REQUIRE_FALSE(refused.has_value());
  CHECK_FALSE(refused.error().empty());
  CHECK(text::DataStore::Get() == original);
  CHECK(fixture.Read(".cache/catalog.sqlite") == cache);
}

TEST_CASE("Pending family declarations reject incomplete enemy registrations",
          "[native-text][enemy-store][text-preflight]") {
  ImportedTextFixture fixture;
  auto manifest = PublishEnemyStore(fixture);
  const auto before = fixture.Read("manifest.json");
  const auto failure = GENERATE("converter", "old-converter", "converter-name",
                                "schema", "owner", "dependency");
  CAPTURE(failure);
  BreakEnemyStore(fixture, manifest, failure);
  const auto refused = text::DataStore::CatalogSources(manifest);
  if (refused) FAIL("Invalid pending registration was accepted");
  CHECK_FALSE(refused.error().empty());
  CHECK(fixture.Read("manifest.json") == before);
}

TEST_CASE(
    "Resource snapshots resolve models without a valid previous enemy graph",
    "[native-text][enemy-store][resource-snapshot]") {
  ImportedTextFixture fixture;
  static_cast<void>(PublishEnemyStore(fixture));
  const auto* active = &OpenEnemyStore(fixture);
  const auto cache = fixture.Read(".cache/catalog.sqlite");
  const auto table = text::EnemyCatalogSources().front().file.generic_string();
  fixture.Write(table, Bytes("invalid enemy table\n"));
  CHECK_FALSE(text::DataStore::Open(fixture.root));
  auto snapshot =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  CHECK(text::DataStore::Get() == active);
  CHECK(snapshot->CatalogTables() == nullptr);
  CHECK(snapshot->Enemies() == nullptr);
  CHECK(snapshot->SaveText() == nullptr);
  const auto archetype =
      VS::test_support::Required(text::LoadActorArchetypeDefinition(
          *snapshot, "archetype.training-guard"));
  CHECK(archetype->body != nullptr);
  snapshot.reset();
  CHECK(text::DataStore::Get() == active);
  CHECK(fixture.Read(".cache/catalog.sqlite") == cache);
}

TEST_CASE(
    "Resource snapshots refuse malformed metadata without replacing the store",
    "[native-text][enemy-store][resource-snapshot]") {
  ImportedTextFixture fixture;
  REQUIRE(text::DataStore::Open(fixture.root));
  const auto* active = text::DataStore::Get();
  const auto path =
      GENERATE("files.tsv", "manifest.json", "catalogs/assets.json");
  fixture.Write(path, Bytes("invalid\nnot-a-row\n"));
  const auto snapshot = text::DataStore::LoadResources(fixture.root);
  if (snapshot) FAIL("Invalid resource metadata accepted");
  CHECK(snapshot.error().contains(
      std::filesystem::path(path).filename().string()));
  CHECK(text::DataStore::Get() == active);
}

namespace {
std::vector<text::PendingCatalogTable> ReplaceEnemyStoreTables(
    const ImportedTextFixture& fixture) {
  std::vector<text::PendingCatalogTable> pending;
  for (const auto& source : text::EnemyCatalogGraphSources()) {
    pending.push_back(
        {source.file, fixture.Read(source.file.generic_string())});
    fixture.Write(source.file.generic_string(), Bytes("invalid old table"));
  }
  const auto species =
      std::ranges::find(pending, text::SpeciesCatalogSource().file,
                        &text::PendingCatalogTable::file);
  if (species == pending.end()) FAIL("Missing pending species");
  species->csv =
      "id,name,class,body_plan,archetype,legacy_kind\n"
      "species.fixture,text.enemies.forest.weapon,beast,body.fixture,"
      "archetype.training-guard,\n";
  return pending;
}

std::expected<text::EnemyCatalog, std::string> PreviewStoreEnemies(
    const ImportedTextFixture& fixture,
    std::span<const text::PendingCatalogTable> pending,
    const text::NativeTextCatalog& names) {
  const auto resources =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  const auto* manifest = resources->Conversions();
  if (manifest == nullptr) FAIL("Missing preview manifest");
  const auto sources =
      VS::test_support::Required(text::DataStore::CatalogSources(*manifest));
  const auto identities = VS::test_support::Required(
      text::EnemyCatalogResourceIdentities(*resources));
  const auto database = text::CatalogDatabase::Preview(fixture.root, sources,
                                                       pending, identities);
  if (!database) return std::unexpected(database.error());
  return text::LoadEnemyCatalogGraph(
      *database, *resources, names,
      VS::test_support::Required(text::LoadItems(*database)),
      VS::test_support::Required(text::LoadMaterials(*database)),
      VS::test_support::Required(text::LoadActionCatalog(*database)));
}

void AddBestiaryPreviewLayer(const ImportedTextFixture& fixture) {
  auto start = VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  auto& manifest = start.previous;
  manifest.converters.emplace(text::kBestiaryConverter,
                              text::kBestiaryConverterVersion);
  manifest.outputs.push_back({
      .id = std::string(text::kBestiaryId),
      .source = std::string(text::kBestiarySource),
      .source_sha256 = std::string(64, 'c'),
      .converter = std::string(text::kBestiaryConverter),
      .files = {std::string(text::kBestiaryPath),
                std::string(text::kBestiarySchemaPath)},
      .dependencies = {},
      .note = {},
      .alias_of = {},
  });
  WriteEnemyStoreTable(fixture, text::BestiaryCatalogSource(),
                       text::FormatBestiary({}));
  REQUIRE(VS::Extract::WriteConversionManifest(fixture.root, manifest));
  fixture.Write("catalog-layers.json",
                Bytes(R"({"schema":"vs.catalog-layers","schema_version":1,)"
                      R"("layers":["mod"]})"));
  fixture.Write("mod/" + std::string(text::kBestiaryPath),
                Bytes("id,display_order\n"));
}
}  // namespace

TEST_CASE("Enemy preflight includes other registered families and their layers",
          "[native-text][enemy-store][catalog-preview][text-preflight]") {
  ImportedTextFixture fixture;
  static_cast<void>(PublishEnemyStore(fixture));
  const auto* active = &OpenEnemyStore(fixture);
  const auto cache = fixture.Read(".cache/catalog.sqlite");
  AddBestiaryPreviewLayer(fixture);
  const auto pending = ReplaceEnemyStoreTables(fixture);
  const auto manifest = fixture.Read("manifest.json");
  const auto resources =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, EnemyTextContributions(), false));
  const auto names = VS::test_support::Required(
      text::PreviewNativeTextAssets(*resources, Bytes(prepared.catalog_json)));
  const auto enemies = VS::test_support::Required(
      PreviewStoreEnemies(fixture, pending, names.catalog));
  CHECK(enemies.Definitions().size() == 1);
  fixture.Write("mod/" + std::string(text::kBestiaryPath),
                Bytes("id,unknown_property\n"));
  const auto refused = PreviewStoreEnemies(fixture, pending, names.catalog);
  if (refused) FAIL("Invalid registered-family patch was ignored");
  CHECK(refused.error().contains("bestiary.csv"));
  CHECK(refused.error().contains("unknown_property"));
  CHECK(text::DataStore::Get() == active);
  CHECK(fixture.Read(".cache/catalog.sqlite") == cache);
  CHECK(fixture.Read("manifest.json") == manifest);
}

TEST_CASE(
    "Pending enemy graphs validate new text and native resources together",
    "[native-text][enemy-store][catalog-preview][text-preflight]") {
  ImportedTextFixture fixture;
  static_cast<void>(PublishEnemyStore(fixture));
  const auto* active = &OpenEnemyStore(fixture);
  const auto cache = fixture.Read(".cache/catalog.sqlite");
  const auto manifest = fixture.Read("manifest.json");
  const auto pending = ReplaceEnemyStoreTables(fixture);
  const auto start =
      VS::test_support::Required(VS::Extract::StartRun(fixture.root));
  const auto prepared =
      VS::test_support::Required(VS::Extract::PrepareTextContributions(
          fixture.root, start.previous, EnemyTextContributions(), false));
  fixture.Write(text::kSaveTextPath, Bytes("invalid old text"));
  const auto resources =
      VS::test_support::Required(text::DataStore::LoadResources(fixture.root));
  auto names = VS::test_support::Required(
      text::PreviewNativeTextAssets(*resources, Bytes(prepared.catalog_json)));
  const auto enemies = VS::test_support::Required(
      PreviewStoreEnemies(fixture, pending, names.catalog));
  REQUIRE(enemies.Definitions().size() == 1);
  CHECK(enemies.Definitions().front().name == "text.enemies.forest.weapon");
  names.catalog.strings.erase("text.enemies.forest.weapon");
  const auto refused = PreviewStoreEnemies(fixture, pending, names.catalog);
  if (refused) FAIL("Missing pending name was accepted");
  CHECK(refused.error().contains("text.enemies.forest.weapon"));
  CHECK(text::DataStore::Get() == active);
  CHECK(fixture.Read(".cache/catalog.sqlite") == cache);
  CHECK(fixture.Read("manifest.json") == manifest);
  CHECK(fixture.Read(text::kSaveTextPath) == "invalid old text");
}

namespace {
struct EnemyPublicationFixture {
  ImportedTextFixture data;
  std::vector<VS::Extract::EnemyGraphIdentity> identities{
      {"MAP/ZONE001.ZND", 0, "enemy.training-guard", "species.training-guard",
       "bodyplan.training-guard"}};

  EnemyPublicationFixture() {
    auto manifest =
        VS::test_support::Required(VS::Extract::StartRun(data.root)).previous;
    AddEnemySharedCatalogs(data, manifest);
    VS::Extract::SourceFile battle{"BATTLE/BATTLE.PRG",
                                   std::vector<std::byte>(0x88FDC)};
    for (std::size_t name = 0; name < 20; ++name) {
      constexpr std::uint32_t kEmptyName = 0x80068900;
      for (std::size_t byte = 0; byte < sizeof(kEmptyName); ++byte) {
        battle.bytes.at(0x81E20 + name * sizeof(kEmptyName) + byte) =
            static_cast<std::byte>(kEmptyName >> (8 * byte));
      }
    }
    Raw(battle, 1000);
    Raw({"SLUS_010.40", std::vector<std::byte>(0x40788)}, 3000);
    Raw({"MENU/ITEMNAME.BIN", {std::byte{1}}}, 4000);
    for (auto& output : manifest.outputs) {
      // The effects the actions name are registered without their sources.
      if (output.converter == text::kEffectPackageConverter.name) continue;
      const auto source = VS::test_support::Required(
          VS::Extract::ReadSource(data.root, output.source));
      output.source_sha256 = VS::Extract::HashOf(source);
    }
    static_cast<void>(AddEnemyStoreArchetype(data, manifest, battle));
    auto zone = Zone(123);
    Raw({"MAP/ZONE001.ZND",
         VS::test_support::Required(text::EncodeZndFile(zone))},
        5000);
    REQUIRE(VS::Extract::WriteConversionManifest(data.root, manifest));
  }

  void Raw(const VS::Extract::SourceFile& source, std::uint32_t lba) const {
    data.Write("disc/" + source.path, source.bytes);
    data.Write("files.tsv", Bytes(data.Read("files.tsv") + std::to_string(lba) +
                                  "\t" + std::to_string(source.bytes.size()) +
                                  "\traw\t" + source.path + "\n"));
  }

  static text::ZndFile Zone(std::uint16_t hp) {
    text::ZndTemplate original{};
    VS::test_support::UseReservedBytes(original);
    const auto name = VS::test_support::Required(
        text::EncodeZoneName("Training Guard", "fixture"));
    std::ranges::copy(name, original.begin() + 4);
    original.at(0x1C) = static_cast<std::byte>(hp & 0xFF);
    original.at(0x1D) = static_cast<std::byte>(hp >> 8);
    const auto size = EnemyStoreArchetype().bytes.size();
    const auto sectors = (size + text::DataStore::kDataSectorBytes - 1) /
                         text::DataStore::kDataSectorBytes;
    text::ZndFile zone;
    zone.enemies.push_back(
        {{2000, static_cast<std::int32_t>(sectors *
                                          text::DataStore::kDataSectorBytes)},
         original});
    return zone;
  }

  std::expected<VS::Extract::TableConversionReport, std::string> Convert(
      bool force = false) const {
    auto store = text::DataStore::LoadResources(data.root);
    if (!store) return std::unexpected(store.error());
    auto sources = VS::Extract::ReadEnemySources(
        **store,
        [this](
            std::string_view path) -> std::expected<std::string, std::string> {
          if (path != text::kActionsPath && path != text::kItemTablePath) {
            return std::unexpected("Unexpected publication source table");
          }
          return data.Read(path);
        });
    if (!sources) return std::unexpected(sources.error());
    auto battle = VS::Extract::ReadSource(data.root, "BATTLE/BATTLE.PRG");
    auto executable = VS::Extract::ReadSource(data.root, "SLUS_010.40");
    if (!battle) return std::unexpected(battle.error());
    if (!executable) return std::unexpected(executable.error());
    const auto items = VS::test_support::AllItemCatalog();
    const auto actions = VS::test_support::SyntheticActions().definitions;
    const std::array<std::string, 1> names{""};
    const auto* manifest = (*store)->Conversions();
    if (manifest == nullptr) return std::unexpected("Missing manifest");
    return VS::Extract::ConvertEnemyGraph(
        **store, *sources, identities,
        {*battle, *executable, (*store)->Entries(), *manifest, *items, actions,
         names},
        force);
  }

  std::filesystem::path Bindings() const {
    std::vector<std::vector<std::string>> rows;
    for (const auto& identity : identities) {
      rows.push_back({identity.source, std::to_string(identity.template_index),
                      identity.enemy, identity.species, identity.body_plan});
    }
    const auto& spec = VS::Extract::EnemyGraphIdentityTableSpec();
    data.Write("source-bindings.csv", Bytes(text::FormatTable(spec, rows)));
    data.Write("source-bindings.schema.json",
               Bytes(text::FormatTableSchema(spec)));
    return data.root / "source-bindings.csv";
  }

  auto Snapshot() const {
    std::map<std::string,
             std::pair<std::string, std::filesystem::file_time_type>>
        result;
    auto start = VS::test_support::Required(VS::Extract::StartRun(data.root));
    for (const auto& output : start.previous.outputs) {
      if (output.converter == text::kEffectPackageConverter.name) continue;
      for (const auto& path : output.files) {
        result.emplace(
            path, std::pair{data.Read(path), std::filesystem::last_write_time(
                                                 data.root / path)});
      }
    }
    for (const auto path : {"manifest.json", ".cache/catalog.sqlite"}) {
      if (std::filesystem::exists(data.root / path)) {
        result.emplace(
            path, std::pair{data.Read(path), std::filesystem::last_write_time(
                                                 data.root / path)});
      }
    }
    return result;
  }
};

void EditPublishedEnemyHp(const EnemyPublicationFixture& fixture,
                          std::string_view hp) {
  const auto table = text::EnemyCatalogSources().front();
  auto parsed = VS::test_support::Required(text::ReadTable(
      table.spec, fixture.data.Read(table.file.generic_string()), "enemy"));
  const auto column =
      std::ranges::find(table.spec.columns, "hp", &text::ColumnSpec::name);
  if (column == table.spec.columns.end() || parsed.size() != 1) {
    FAIL("Missing publication fixture enemy HP");
  }
  parsed.front().cells.at(
      static_cast<std::size_t>(column - table.spec.columns.begin())) = hp;
  const std::array rows{parsed.front().cells};
  fixture.data.Write(table.file.generic_string(),
                     Bytes(text::FormatTable(table.spec, rows)));
}

std::uint32_t PublishedEnemyHp(const EnemyPublicationFixture& fixture) {
  const auto opened = text::DataStore::Open(fixture.data.root);
  if (!opened) FAIL(opened.error());
  const auto* store = text::DataStore::Get();
  if (store == nullptr || store->Enemies() == nullptr ||
      store->Enemies()->Definitions().size() != 1) {
    FAIL("Missing published enemy catalog");
  }
  return store->Enemies()->Definitions().front().stats.hp;
}
}  // namespace

TEST_CASE("Explicit enemy graphs publish and preserve authored repeat outputs",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  CHECK(VS::test_support::Required(fixture.Convert()).converted == 1);
  CHECK(PublishedEnemyHp(fixture) == 123);
  EditPublishedEnemyHp(fixture, "70000");
  const auto before = fixture.Snapshot();
  const auto* active = text::DataStore::Get();
  CHECK(VS::test_support::Required(fixture.Convert()).unchanged == 1);
  CHECK(fixture.Snapshot() == before);
  CHECK(text::DataStore::Get() == active);
  CHECK(PublishedEnemyHp(fixture) == 70000);
  CHECK(VS::test_support::Required(fixture.Convert(true)).converted == 1);
  CHECK(PublishedEnemyHp(fixture) == 123);
}

TEST_CASE("Enemy publication refuses changed identities even when forced",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  REQUIRE(fixture.Convert());
  const auto before = fixture.Snapshot();
  fixture.identities.front().enemy = "enemy.renamed-guard";
  const auto refused = fixture.Convert(true);
  if (refused) FAIL("Published identities changed without migration");
  CHECK(refused.error().contains("migration required"));
  CHECK(fixture.Snapshot() == before);
}

TEST_CASE("Enemy publication rejects invalid pending layers before any write",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  fixture.data.Write(
      "catalog-layers.json",
      Bytes(
          R"({"schema":"vs.catalog-layers","schema_version":1,"layers":["mod"]})"));
  fixture.data.Write(
      "mod/catalogs/enemies/enemies.csv",
      Bytes("id,loadout\nenemy.training-guard,loadout.missing\n"));
  const auto before = fixture.Snapshot();
  const auto refused = fixture.Convert();
  if (refused) FAIL("Invalid pending enemy reference was published");
  CHECK(refused.error().contains("loadout.missing"));
  CHECK(fixture.Snapshot() == before);
  CHECK_FALSE(std::filesystem::exists(fixture.data.root /
                                      VS::Extract::kEnemyGraphImportPath));
}

TEST_CASE("Enemy publication rolls graph and text back with a locked manifest",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  const auto before = fixture.Snapshot();
  const auto path = fixture.data.root / "manifest.json";
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto refused = fixture.Convert();
  CloseHandle(lock);
  CHECK_FALSE(refused);
  CHECK(fixture.Snapshot() == before);
  CHECK_FALSE(std::filesystem::exists(fixture.data.root /
                                      VS::Extract::kEnemyGraphImportPath));
  CHECK(VS::test_support::Required(fixture.Convert()).converted == 1);
}

TEST_CASE("Enemy publication refuses changed sources until explicit reimport",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  REQUIRE(fixture.Convert());
  const auto before = fixture.Snapshot();
  const auto zone = VS::test_support::Required(
      text::EncodeZndFile(EnemyPublicationFixture::Zone(321)));
  fixture.data.Write("disc/MAP/ZONE001.ZND", zone);
  CHECK_FALSE(fixture.Convert());
  CHECK(fixture.Snapshot() == before);
  CHECK(VS::test_support::Required(fixture.Convert(true)).converted == 1);
  CHECK(PublishedEnemyHp(fixture) == 321);
  const auto after = fixture.Snapshot();
  CHECK(VS::test_support::Required(fixture.Convert()).unchanged == 1);
  CHECK(fixture.Snapshot() == after);
}

TEST_CASE("Enemy publication retains authored names on an unchanged generation",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  REQUIRE(fixture.Convert());
  const auto original = fixture.data.Read(text::kSaveTextPath);
  auto catalog = VS::test_support::Required(
      text::ParseJsonText(Bytes(original), "published text"));
  auto& strings = catalog.at("strings");
  for (auto& value : strings) {
    if (value.get_ref<const std::string&>() == "Training Guard") {
      value = "Edited Guard";
    }
  }
  fixture.data.Write(text::kSaveTextPath, Bytes(text::FormatJsonText(catalog)));
  const auto before = fixture.Snapshot();
  CHECK(VS::test_support::Required(fixture.Convert()).unchanged == 1);
  CHECK(fixture.Snapshot() == before);
  CHECK(fixture.data.Read(text::kSaveTextPath).contains("Edited Guard"));
}

TEST_CASE("Enemy publication refuses invalid retained content without mutation",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  REQUIRE(fixture.Convert());
  SECTION("authored enemy value") { EditPublishedEnemyHp(fixture, "invalid"); }
  SECTION("authored text") {
    fixture.data.Write(text::kSaveTextPath, Bytes("invalid text"));
  }
  SECTION("generated schema") {
    fixture.data.Write("catalogs/enemies/enemies.schema.json",
                       Bytes("invalid schema"));
  }
  SECTION("import snapshot") {
    fixture.data.Write(VS::Extract::kEnemyGraphImportPath,
                       Bytes("invalid snapshot"));
  }
  SECTION("resource producer") {
    const auto state =
        VS::test_support::Required(VS::Extract::StartRun(fixture.data.root));
    const auto* output = state.previous.Find("archetype.training-guard");
    if (output == nullptr || output->files.empty()) {
      FAIL("Missing fixture archetype registration");
    }
    fixture.data.Write(output->files.front(), Bytes("invalid resource"));
  }
  const auto before = fixture.Snapshot();
  const auto refused = fixture.Convert();
  CHECK_FALSE(refused);
  CHECK(fixture.Snapshot() == before);
}

TEST_CASE("Enemy publication refuses missing and stale composite inputs",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  REQUIRE(fixture.Convert());
  const auto before = fixture.Snapshot();
  SECTION("missing original zone") {
    REQUIRE(
        std::filesystem::remove(fixture.data.root / "disc/MAP/ZONE001.ZND"));
  }
  SECTION("changed registered body source") {
    fixture.data.Write("disc/MAP/Z001U00.ZUD", Bytes("changed original body"));
  }
  SECTION("missing shared item input") {
    REQUIRE(
        std::filesystem::remove(fixture.data.root / "disc/MENU/ITEMNAME.BIN"));
  }
  const auto refused = fixture.Convert(true);
  CHECK_FALSE(refused);
  CHECK(fixture.Snapshot() == before);
}

TEST_CASE("Enemy publication validates patches to other registered families",
          "[enemy-graph-publication]") {
  EnemyPublicationFixture fixture;
  AddBestiaryPreviewLayer(fixture.data);
  CHECK(VS::test_support::Required(fixture.Convert()).converted == 1);
  fixture.data.Write("mod/" + std::string(text::kBestiaryPath),
                     Bytes("id,unknown_property\n"));
  const auto before = fixture.Snapshot();
  const auto refused = fixture.Convert();
  if (refused) FAIL("Ignored invalid registered-family patch");
  CHECK(refused.error().contains("unknown_property"));
  CHECK(fixture.Snapshot() == before);
}

TEST_CASE("Explicit source binding files drive complete enemy publication",
          "[enemy-identity-intake]") {
  EnemyPublicationFixture fixture;
  const auto bindings = fixture.Bindings();
  CHECK(VS::test_support::Required(
            VS::Extract::ConvertDiscEnemies(fixture.data.root, bindings, false))
            .converted == 1);
  CHECK(PublishedEnemyHp(fixture) == 123);
  EditPublishedEnemyHp(fixture, "70000");
  const auto before = fixture.Snapshot();
  CHECK(VS::test_support::Required(
            VS::Extract::ConvertDiscEnemies(fixture.data.root, bindings, false))
            .unchanged == 1);
  CHECK(fixture.Snapshot() == before);
  CHECK(PublishedEnemyHp(fixture) == 70000);
}

TEST_CASE(
    "Explicit binding intake requires the declared schema and all origins",
    "[enemy-identity-intake]") {
  EnemyPublicationFixture fixture;
  const auto bindings = fixture.Bindings();
  SECTION("missing declaration") {
    REQUIRE(std::filesystem::remove(fixture.data.root /
                                    "source-bindings.schema.json"));
  }
  SECTION("unsupported declaration") {
    fixture.data.Write("source-bindings.schema.json",
                       Bytes(R"({"schema_version":2})"));
  }
  SECTION("missing source binding") {
    fixture.identities.clear();
    static_cast<void>(fixture.Bindings());
  }
  SECTION("unknown source binding") {
    fixture.identities.front().source = "MAP/ZONE002.ZND";
    static_cast<void>(fixture.Bindings());
  }
  const auto before = fixture.Snapshot();
  CHECK_FALSE(
      VS::Extract::ConvertDiscEnemies(fixture.data.root, bindings, false));
  CHECK(fixture.Snapshot() == before);
}

TEST_CASE("Enemy source identity keys permit intentional native sharing",
          "[enemy-identity-intake]") {
  constexpr std::string_view kCsv =
      "source,template_index,enemy,species,body_plan\n"
      "MAP/ZONE001.ZND,0,enemy.guard,species.guard,bodyplan.guard\n"
      "MAP/ZONE002.ZND,2,enemy.guard,species.guard,bodyplan.guard\n";
  const auto identities = VS::test_support::Required(
      VS::Extract::ParseEnemyGraphIdentities(kCsv, "bindings.csv"));
  REQUIRE(identities.size() == 2);
  CHECK(identities.front().enemy == identities.back().enemy);
  CHECK(identities.back().source == "MAP/ZONE002.ZND");
  CHECK(identities.back().template_index == 2);
}

TEST_CASE("Enemy source identity intake refuses malformed keys and native IDs",
          "[enemy-identity-intake]") {
  const auto row = GENERATE(
      "../ZONE001.ZND,0,enemy.guard,species.guard,bodyplan.guard",
      "MAP/ZONE001.ZND,-1,enemy.guard,species.guard,bodyplan.guard",
      "MAP/ZONE001.ZND,1.5,enemy.guard,species.guard,bodyplan.guard",
      "MAP/ZONE001.ZND,4294967296,enemy.guard,species.guard,bodyplan.guard",
      "MAP/ZONE001.ZND,0,invalid name,species.guard,bodyplan.guard",
      "MAP/ZONE001.ZND,0,enemy.guard,,bodyplan.guard",
      "MAP/ZONE001.ZND,0,enemy.guard,species.guard,bodyplan.guard,extra",
      "MAP/ZONE001.ZND,0,enemy.guard,species.guard,bodyplan.guard\n"
      "MAP/ZONE001.ZND,0,enemy.other,species.guard,bodyplan.guard");
  const auto csv =
      std::string("source,template_index,enemy,species,body_plan\n") + row +
      "\n";
  const auto refused =
      VS::Extract::ParseEnemyGraphIdentities(csv, "bindings.csv");
  if (refused) FAIL("Accepted malformed source identities");
  CHECK(refused.error().contains("bindings.csv"));
}

TEST_CASE("The shipped source identity schema matches the compiled contract",
          "[enemy-identity-intake]") {
  const auto file = std::filesystem::current_path() / "Native" / "Content" /
                    "schemas" / "catalogs" / "enemies" /
                    "enemy-source-bindings.schema.json";
  const auto bytes =
      VS::test_support::Required(VS::Extract::ReadFileBytes(file));
  const auto actual =
      VS::test_support::Required(text::ParseJsonText(bytes, "identity schema"));
  const auto formatted =
      text::FormatTableSchema(VS::Extract::EnemyGraphIdentityTableSpec());
  const auto expected = VS::test_support::Required(
      text::ParseJsonText(Bytes(formatted), "compiled identity schema"));
  CHECK(actual == expected);
}

TEST_CASE("The enemy identity policy names species, variants and body plans",
          "[enemy-identity-policy]") {
  std::vector<VS::Extract::EnemyIdentityOrigin> origins{
      {"MAP/ZONE003.ZND", 1, 7, "M\xC3\xBCllenkamp Soldier", 2, 0},
      {"MAP/ZONE001.ZND", 1, 62, "Bat", 0, 1},
      {"MAP/ZONE004.ZND", 0, 64, "Bat 2", 0, 0},
      {"MAP/ZONE002.ZND", 1, 63, "Bat", 0, 0},
      {"MAP/ZONE001.ZND", 0, 62, "Bat", 0, 0},
      {"MAP/ZONE003.ZND", 0, 0, "", 1, 0},
      {"MAP/ZONE002.ZND", 0, 62, "Bat", 0, 1},
  };
  const bool reversed = GENERATE(false, true);
  if (reversed) std::ranges::reverse(origins);
  const std::vector<VS::Extract::EnemyGraphIdentity> expected{
      {"MAP/ZONE001.ZND", 0, "enemy.bat.variant-2", "species.bat",
       "bodyplan.bat"},
      {"MAP/ZONE001.ZND", 1, "enemy.bat", "species.bat", "bodyplan.bat"},
      {"MAP/ZONE002.ZND", 0, "enemy.bat", "species.bat", "bodyplan.bat"},
      {"MAP/ZONE002.ZND", 1, "enemy.bat-2", "species.bat-2", "bodyplan.bat"},
      {"MAP/ZONE003.ZND", 0, "enemy.player-body-placeholder",
       "species.player-body-placeholder", "bodyplan.player-body-placeholder"},
      {"MAP/ZONE003.ZND", 1, "enemy.mullenkamp-soldier",
       "species.mullenkamp-soldier", "bodyplan.mullenkamp-soldier"},
      {"MAP/ZONE004.ZND", 0, "enemy.bat-2-2", "species.bat-2-2",
       "bodyplan.bat"},
  };
  CHECK(VS::test_support::Required(
            VS::Extract::NameEnemyGraphIdentities(origins)) == expected);
}

TEST_CASE("The enemy identity policy keeps the earliest of tied definitions",
          "[enemy-identity-policy]") {
  std::vector<VS::Extract::EnemyIdentityOrigin> origins{
      {"MAP/ZONE001.ZND", 1, 5, "Ghost", 0, 1},
      {"MAP/ZONE001.ZND", 0, 5, "Ghost", 0, 0},
  };
  const auto named = VS::test_support::Required(
      VS::Extract::NameEnemyGraphIdentities(origins));
  REQUIRE(named.size() == 2);
  CHECK(named.front().enemy == "enemy.ghost");
  CHECK(named.back().enemy == "enemy.ghost.variant-2");
  std::string conflict;
  SECTION("repeated origin") {
    origins.front().template_index = 0;
    conflict = "MAP/ZONE001.ZND record 0: duplicate original enemy";
  }
  SECTION("differing body plans in one kind") {
    origins.front().body = 1;
    conflict = "MAP/ZONE001.ZND record 1: kind 5 has differing body plans";
  }
  const auto refused = VS::Extract::NameEnemyGraphIdentities(origins);
  if (refused) FAIL("Accepted conflicting enemy origins");
  CHECK(refused.error() == conflict);
}

TEST_CASE("Generated source bindings follow the policy and drive publication",
          "[enemy-identity-policy]") {
  EnemyPublicationFixture fixture;
  static_cast<void>(fixture.Bindings());
  const auto bindings = fixture.data.root / "generated-bindings.csv";
  CHECK(VS::test_support::Required(VS::Extract::WriteDiscEnemyBindings(
            fixture.data.root, bindings, false)) ==
        VS::Extract::EnemyBindingReport{1, 1, 1, 1, true});
  CHECK(fixture.data.Read("generated-bindings.csv") ==
        fixture.data.Read("source-bindings.csv"));
  CHECK(fixture.data.Read("generated-bindings.schema.json") ==
        fixture.data.Read("source-bindings.schema.json"));
  CHECK(VS::test_support::Required(
            VS::Extract::ConvertDiscEnemies(fixture.data.root, bindings, false))
            .converted == 1);
}

TEST_CASE("Generated source bindings keep edits unless forced",
          "[enemy-identity-policy]") {
  EnemyPublicationFixture fixture;
  static_cast<void>(fixture.Bindings());
  const auto generated = fixture.data.Read("source-bindings.csv");
  const auto bindings = fixture.data.root / "generated-bindings.csv";
  const auto write = [&](bool force) {
    return VS::Extract::WriteDiscEnemyBindings(fixture.data.root, bindings,
                                               force);
  };
  CHECK(VS::test_support::Required(write(false)).written);
  const auto written = std::filesystem::last_write_time(bindings);
  CHECK_FALSE(VS::test_support::Required(write(false)).written);
  CHECK(std::filesystem::last_write_time(bindings) == written);
  const auto edited = generated + "# edited\n";
  fixture.data.Write("generated-bindings.csv", Bytes(edited));
  const auto refused = write(false);
  if (refused) FAIL("Replaced edited bindings without --force");
  CHECK(refused.error().contains("--force"));
  CHECK(fixture.data.Read("generated-bindings.csv") == edited);
  CHECK(VS::test_support::Required(write(true)).written);
  CHECK(fixture.data.Read("generated-bindings.csv") == generated);
}
