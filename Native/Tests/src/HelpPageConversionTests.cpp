#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/HelpPage.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Extract/HelpPageConversion.hpp"
#include "Menu/HelpArtStore.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace support = VS::test_support;
using help_art_tests::Bytes;
using help_art_tests::HelpLine;

constexpr std::string_view kPagePath = "ui/help/basic-controls.json";
constexpr std::string_view kSourcePath = "disc/SMALL/HELP01.HF0";
constexpr std::string_view kFirstLineId =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "text.ui.help.basic-controls.line-000";
constexpr std::array<std::string_view, 3> kLines{"Move", "", "Look"};

content::HelpBlink SampleBlink() {
  return {.frames = "####....####....", .frame_ticks = 4, .repeat = true};
}

// Topic 1's page: kLines, a blinking 8-bit TextTopicSprite and one orange
// diagram line.
content::HelpPage SamplePage() {
  content::HelpPage page{.lines = {},
                         .illustrations = {help_art_tests::TextTopicSprite()},
                         .diagram_lines = {{.from = {.x = 40, .y = 21},
                                            .to = {.x = 96, .y = 21},
                                            .red = 255,
                                            .green = 128,
                                            .blue = 0,
                                            .blink = std::nullopt}}};
  page.illustrations.front().blink = SampleBlink();
  for (const std::string_view line : kLines) {
    page.lines.push_back(HelpLine(line));
  }
  return page;
}

Bytes SampleHf0() { return help_art_tests::HelpPageHf0(SamplePage()); }

std::uint32_t Word(std::span<const std::byte> bytes, std::size_t at) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < 4; ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[at + index]) << (8 * index);
  }
  return value;
}

void PutHalfword(Bytes& bytes, std::size_t at, std::uint16_t value) {
  bytes.at(at) = static_cast<std::byte>(value & 0xFFU);
  bytes.at(at + 1) = static_cast<std::byte>(value >> 8U);
}

// The byte offset of the first illustration record and of the first diagram
// line record of a one-illustration HF0.
std::size_t IllustrationRecord(std::span<const std::byte> bytes) {
  return 16 + Word(bytes, 0) + 4;
}
std::size_t DiagramLineRecord(std::span<const std::byte> bytes) {
  return 16 + Word(bytes, 0) + Word(bytes, 4) + 2;
}

std::string Refusal(std::span<const std::byte> bytes, std::uint32_t topic = 1) {
  const auto decoded =
      extract::DecodeHelpPageHf0(topic, bytes, std::string(64, 'a'));
  return decoded ? std::string{} : decoded.error();
}

std::expected<extract::ImportedHelpPage, std::string> ImportedSample() {
  return extract::DecodeHelpPageHf0(1, SampleHf0(), std::string(64, 'a'));
}

std::expected<content::HelpPageDocument, std::string> SampleJsonPage() {
  const std::string text =
      support::ReadTestFile("Native\\Tests\\data\\help-page\\sample.json");
  return content::ReadHelpPage(std::as_bytes(std::span(text)), "sample.json");
}

std::string ReadText(const std::filesystem::path& file) {
  return support::ReadTestFile(file);
}

// Topic 1's converted page as a JSON document, edited by `edit` and written
// back as an author would.
template <typename Edit>
void EditJson(const std::filesystem::path& root, std::string_view path,
              Edit edit) {
  auto json = content::JsonDocument::parse(
      ReadText(root / std::filesystem::path(path)));
  edit(json);
  support::WriteTestFile(root, path, content::FormatJsonText(json));
}

void ReplaceSource(const std::filesystem::path& root, const Bytes& bytes) {
  support::WriteTestFile(
      root, kSourcePath,
      std::string_view(reinterpret_cast<const char*>(bytes.data()),
                       bytes.size()));
}

std::string LoadError() {
  const content::DataStore* const store = content::DataStore::Get();
  if (store == nullptr) return "no store";
  const auto page = content::LoadHelpPage(*store, 1);
  return page ? std::string{} : page.error();
}

// A store whose topic 1 is SamplePage, with its atlases and page converted.
void OpenSample(help_art_tests::HelpArtStore& store) {
  store.AddTopic(1, help_art_tests::HelpAssetBytes(2, 16), SampleHf0());
  const auto opened = store.OpenWithPages();
  INFO((opened ? std::string{} : opened.error()));
  REQUIRE(opened);
}

// OpenSample, then an author moves the illustration and rewrites line 0.
void OpenEditedSample(help_art_tests::HelpArtStore& store) {
  OpenSample(store);
  EditJson(store.Root(), kPagePath, [](content::JsonDocument& json) {
    json["illustrations"][0]["x"] = 9;
  });
  EditJson(store.Root(), content::kSaveTextPath,
           [](content::JsonDocument& json) {
             json["strings"][std::string(kFirstLineId)] = "Press {btn:circle}";
           });
}
}  // namespace

TEST_CASE("A help page reads its authored JSON", "[help-page]") {
  const auto page = SampleJsonPage();
  INFO((page ? std::string{} : page.error()));
  REQUIRE(page);
  CHECK(page->id == "ui.help.basic-controls");
  CHECK(page->topic == 1);
  CHECK(page->source.source == "SMALL/HELP01.HF0");
  CHECK(page->lines ==
        std::vector<std::optional<std::string>>{
            std::string(kFirstLineId), std::nullopt,
            std::string("text.ui.help.basic-controls.line-002")});
  CHECK(page->illustrations ==
        std::vector{content::HelpPageIllustration{
            .sprite = "sprite.ui.help.basic-controls.illustration-000",
            .palette = "palette.ui.help.basic-controls.indexed4.clut-000",
            .at = {.x = 24, .y = 13},
            .width = 16,
            .height = 16,
            .blink = SampleBlink()}});
  CHECK(page->diagram_lines ==
        std::vector{content::HelpPageDiagramLine{.from = {.x = 40, .y = 21},
                                                 .to = {.x = 96, .y = 21},
                                                 .color = 0xFF8000U,
                                                 .blink = std::nullopt}});
}

TEST_CASE("A help page writes back the JSON it reads", "[help-page]") {
  const auto page = SampleJsonPage();
  INFO((page ? std::string{} : page.error()));
  REQUIRE(page);
  const auto written = content::WriteHelpPage(*page);
  REQUIRE(written);
  const auto reread =
      content::ReadHelpPage(std::as_bytes(std::span(*written)), "written");
  REQUIRE(reread);
  CHECK(*reread == *page);
}

TEST_CASE("A help page refuses JSON that names no page, colour or text",
          "[help-page]") {
  const std::string text =
      support::ReadTestFile("Native\\Tests\\data\\help-page\\sample.json");
  const auto refusal = [](const std::string& edited) {
    const auto read =
        content::ReadHelpPage(std::as_bytes(std::span(edited)), "edited");
    return read ? std::string{} : read.error();
  };
  CHECK(refusal(support::ReplacedOnce(text, "\"topic\": \"basic-controls\"",
                                      "\"topic\": \"basics\""))
            .contains("is not a manual topic"));
  CHECK(
      refusal(support::ReplacedOnce(text, "\"id\": \"ui.help.basic-controls\"",
                                    "\"id\": \"ui.help.items\""))
          .contains("must be ui.help.basic-controls"));
  CHECK(refusal(support::ReplacedOnce(text, "#ff8000", "orange"))
            .contains("#rrggbb"));
  CHECK(refusal(support::ReplacedOnce(text, "null", "7"))
            .contains("a text id or null"));
}

TEST_CASE("An HF0 page imports its lines as text ids", "[help-page]") {
  const auto imported = ImportedSample();
  INFO((imported ? std::string{} : imported.error()));
  REQUIRE(imported);
  const content::HelpPageDocument& page = imported->document;
  CHECK(page.id == "ui.help.basic-controls");
  CHECK(page.source.source == "SMALL/HELP01.HF0");
  CHECK(page.source.source_sha256 == std::string(64, 'a'));
  CHECK(page.lines == std::vector<std::optional<std::string>>{
                          std::string(kFirstLineId), std::nullopt,
                          std::string("text.ui.help.basic-controls.line-002")});
  CHECK(
      imported->strings ==
      content::JsonDocument{{std::string(kFirstLineId), "Move"},
                            {"text.ui.help.basic-controls.line-002", "Look"}});
}

TEST_CASE("An HF0 page imports its sprites and diagram lines", "[help-page]") {
  const auto imported = ImportedSample();
  INFO((imported ? std::string{} : imported.error()));
  REQUIRE(imported);
  const content::HelpPageDocument& page = imported->document;
  REQUIRE(page.illustrations.size() == 1);
  CHECK(page.illustrations[0] ==
        content::HelpPageIllustration{
            .sprite = "sprite.ui.help.basic-controls.illustration-000",
            .palette = "palette.ui.help.basic-controls.indexed8.clut-000",
            .at = {.x = 5, .y = 7},
            .width = 16,
            .height = 16,
            .blink = SampleBlink()});
  REQUIRE(page.diagram_lines.size() == 1);
  CHECK(page.diagram_lines[0] ==
        content::HelpPageDiagramLine{.from = {.x = 40, .y = 21},
                                     .to = {.x = 96, .y = 21},
                                     .color = 0xFF8000U,
                                     .blink = std::nullopt});
}

TEST_CASE("An HF0 page refuses a short header, unknown topic or long text",
          "[help-page]") {
  const Bytes bytes = SampleHf0();
  REQUIRE_FALSE(bytes.empty());
  CHECK(Refusal(std::span(bytes).first(8)).contains("16-byte header"));
  CHECK(Refusal(bytes, 15).contains("15 is not a manual topic"));

  Bytes oversized = bytes;
  PutHalfword(oversized, 0, static_cast<std::uint16_t>(bytes.size()));
  CHECK(Refusal(oversized).contains("text section exceeds the file"));

  content::HelpPage short_blink = SamplePage();
  short_blink.illustrations.front().blink = content::HelpBlink{
      .frames = "####....", .frame_ticks = 4, .repeat = true};
  const auto encoded = extract::EncodeHelpPageHf0(short_blink);
  REQUIRE_FALSE(encoded);
  CHECK(encoded.error().contains("HF0 blinks have 16 frames"));
}

TEST_CASE("An HF0 page refuses records its native page cannot hold",
          "[help-page]") {
  const Bytes bytes = SampleHf0();
  REQUIRE_FALSE(bytes.empty());
  Bytes running = bytes;
  PutHalfword(running, IllustrationRecord(bytes) + 8, 1);
  CHECK(Refusal(running).contains("not a fresh blink"));

  Bytes short_tiles = bytes;
  PutHalfword(short_tiles, IllustrationRecord(bytes) + 24, 1);
  CHECK(Refusal(short_tiles)
            .contains("declares 1 tiles; a 16 x 16 illustration covers 2"));

  Bytes colors = bytes;
  PutHalfword(colors, IllustrationRecord(bytes) + 26, 32);
  CHECK(Refusal(colors).contains("color count 32"));

  Bytes wide_blue = bytes;
  PutHalfword(wide_blue, DiagramLineRecord(bytes) + 26, 0x100);
  CHECK(Refusal(wide_blue).contains("blue channel 256 exceeds 8 bits"));
}

TEST_CASE("Converted help pages load as the page their HF0 draws",
          "[help-page]") {
  help_art_tests::HelpArtStore store;
  store.AddTopic(1, help_art_tests::HelpAssetBytes(2, 16), SampleHf0());
  store.AddSaveTextSources();
  REQUIRE(store.Open());
  const auto converted = store.ConvertPages();
  INFO((converted ? std::string{} : converted.error()));
  REQUIRE(converted);
  CHECK(converted->converted == 1);
  const content::DataStore* const current = content::DataStore::Get();
  REQUIRE(current != nullptr);
  const auto page = content::LoadHelpPage(*current, 1);
  INFO((page ? std::string{} : page.error()));
  REQUIRE(page);
  CHECK(*page == SamplePage());
}

TEST_CASE("Converting help pages again leaves their page and text alone",
          "[help-page]") {
  help_art_tests::HelpArtStore store;
  OpenSample(store);
  const auto strings = content::JsonDocument::parse(
      ReadText(store.Root() / content::kSaveTextPath));
  CHECK(strings["strings"][std::string(kFirstLineId)] == "Move");
  CHECK_FALSE(
      strings["strings"].contains("text.ui.help.basic-controls.line-001"));

  const std::string json = ReadText(store.Root() / kPagePath);
  const std::string manifest = ReadText(store.Root() / "manifest.json");
  const auto again = store.ConvertPages();
  REQUIRE(again);
  CHECK(again->converted == 0);
  CHECK(again->unchanged == 1);
  CHECK(ReadText(store.Root() / kPagePath) == json);
  CHECK(ReadText(store.Root() / "manifest.json") == manifest);
}

TEST_CASE("Authored help page and text edits survive an unforced import",
          "[help-page]") {
  help_art_tests::HelpArtStore store;
  OpenEditedSample(store);
  const auto kept = store.ConvertPages();
  INFO((kept ? std::string{} : kept.error()));
  REQUIRE(kept);
  CHECK(kept->converted == 0);
  const content::DataStore* const current = content::DataStore::Get();
  REQUIRE(current != nullptr);
  const auto edited = content::LoadHelpPage(*current, 1);
  INFO((edited ? std::string{} : edited.error()));
  REQUIRE(edited);
  CHECK(edited->illustrations.at(0).at.x == 9);
  CHECK(edited->lines.at(0) == HelpLine("Press {btn:circle}"));
}

TEST_CASE("A forced help page import replaces authored edits", "[help-page]") {
  help_art_tests::HelpArtStore store;
  OpenEditedSample(store);
  const auto forced = store.ConvertPages(true);
  INFO((forced ? std::string{} : forced.error()));
  REQUIRE(forced);
  CHECK(forced->converted == 1);
  const content::DataStore* const current = content::DataStore::Get();
  REQUIRE(current != nullptr);
  const auto restored = content::LoadHelpPage(*current, 1);
  INFO((restored ? std::string{} : restored.error()));
  REQUIRE(restored);
  CHECK(*restored == SamplePage());
}

namespace {
auto SetManualPrompt(help_art_tests::HelpArtStore& store,
                     const std::string& line) {
  EditJson(store.Root(), content::kSaveTextPath,
           [&line](content::JsonDocument& json) {
             json["strings"][std::string(kFirstLineId)] = line;
           });
  return content::DataStore::Open(store.Root());
}
}  // namespace

TEST_CASE("Help page prompts show the logical button their text names",
          "[help-page]") {
  help_art_tests::HelpArtStore store;
  OpenSample(store);
  std::vector<content::NativeText> prompts;
  for (const std::string_view button :
       {"triangle", "square", "circle", "cross"}) {
    const std::string line = std::format("Press {{btn:{}}}", button);
    INFO(line);
    REQUIRE(SetManualPrompt(store, line));
    const content::DataStore* const current = content::DataStore::Get();
    REQUIRE(current != nullptr);
    const auto page = content::LoadHelpPage(*current, 1);
    INFO((page ? std::string{} : page.error()));
    REQUIRE(page);
    CHECK(page->lines.at(0) == HelpLine(line));
    CHECK(std::ranges::find(prompts, page->lines.at(0)) == prompts.end());
    prompts.push_back(page->lines.at(0));
  }
  CHECK(prompts.size() == 4);
  const auto refused = SetManualPrompt(store, "Press {btn:r2}");
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(
      "text.ui.help.basic-controls.line-000: text byte 6: unsupported "
      "instant-text control {btn:r2}"));
}

TEST_CASE("A native manual spacing edit needs no HF0 byte representation",
          "[help-page][manual-native-text]") {
  help_art_tests::HelpArtStore store;
  OpenSample(store);
  const auto opened = SetManualPrompt(store, "{spacing:256}Go");
  if (!opened) FAIL(opened.error());
  const auto* current = content::DataStore::Get();
  if (!current) FAIL("No manual store");
  const auto page = content::LoadHelpPage(*current, 1);
  if (!page) FAIL(page.error());
  CHECK(page->lines.at(0) == HelpLine("{spacing:256}Go"));
  CHECK_FALSE(extract::EncodeHelpPageHf0(*page));
}

TEST_CASE("Help pages refuse stale pages, sources and atlases", "[help-page]") {
  SECTION("a page whose source hash is not the manifest's") {
    help_art_tests::HelpArtStore store;
    OpenSample(store);
    EditJson(store.Root(), kPagePath, [](content::JsonDocument& json) {
      json["source_sha256"] = std::string(64, 'c');
    });
    REQUIRE(content::DataStore::Open(store.Root()));
    const std::string error = LoadError();
    CHECK(error.contains("does not match its conversion manifest"));
    CHECK(error.contains("rerun VS.Extract help-pages"));
  }
  SECTION("an HF0 changed after its page and atlases were converted") {
    help_art_tests::HelpArtStore store;
    OpenSample(store);
    Bytes moved = SampleHf0();
    PutHalfword(moved, IllustrationRecord(moved) + 16, 6);
    ReplaceSource(store.Root(), moved);
    REQUIRE(content::DataStore::Open(store.Root()));
    CHECK(LoadError().contains("rerun VS.Extract help-pages"));
    const auto converted = store.ConvertPages();
    REQUIRE_FALSE(converted);
    CHECK(converted.error().contains("run VS.Extract images first"));
  }
}

// Topic 1's converted page edited by `edit`, then loaded: the refusal.
template <typename Edit>
std::string EditedPageRefusal(Edit edit) {
  help_art_tests::HelpArtStore store;
  OpenSample(store);
  EditJson(store.Root(), kPagePath, edit);
  if (!content::DataStore::Open(store.Root())) return "the store did not open";
  return LoadError();
}

TEST_CASE("Help pages refuse lines, sprites and palettes that name nothing",
          "[help-page]") {
  const std::string text = EditedPageRefusal([](content::JsonDocument& json) {
    json["lines"][0] = "text.ui.help.basic-controls.line-099";
  });
  CHECK(text.contains(
      "line 0: text.ui.help.basic-controls.line-099: missing string ID"));
  CHECK(text.contains("rerun VS.Extract help-pages"));
  CHECK(EditedPageRefusal([](content::JsonDocument& json) {
          json["illustrations"][0]["sprite"] =
              "sprite.ui.help.basic-controls.illustration-009";
        })
            .contains("no help atlas defines sprite "
                      "'sprite.ui.help.basic-controls.illustration-009'"));
  CHECK(EditedPageRefusal([](content::JsonDocument& json) {
          json["illustrations"][0]["palette"] =
              "palette.ui.help.basic-controls.indexed8.clut-240";
        })
            .contains("palette 'palette.ui.help.basic-controls.indexed8."
                      "clut-240' is not in"));
}

TEST_CASE("Help pages refuse placement past the page and unusable blinks",
          "[help-page]") {
  CHECK(EditedPageRefusal([](content::JsonDocument& json) {
          json["illustrations"][0]["x"] = 321;
        }).contains("must be a whole number from -320 to 320"));
  for (const int ticks : {0, 3601}) {
    INFO(ticks);
    CHECK(EditedPageRefusal([ticks](content::JsonDocument& json) {
            json["illustrations"][0]["blink"]["frame_ticks"] = ticks;
          }).contains("frame_ticks must be a whole number from 1 to 3600"));
  }
  CHECK(EditedPageRefusal([](content::JsonDocument& json) {
          json["illustrations"][0]["blink"]["visible_frames"] = "#x#";
        }).contains("frames must each be '#' (shown) or '.' (hidden)"));
}

TEST_CASE("Extracted help pages rebuild every original HF0",
          "[extract][help-page]") {
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared("Native\\data");
  if (!opened) SKIP("Extracted Native data is unavailable");
  const content::DataStore* const store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  for (std::uint32_t topic = 1; topic <= content::kHelpTopicCount; ++topic) {
    INFO(content::HelpPageSource(topic));
    const auto page = content::LoadHelpPage(*store, topic);
    INFO((page ? std::string{} : page.error()));
    REQUIRE(page);
    const auto rebuilt = extract::EncodeHelpPageHf0(*page);
    REQUIRE(rebuilt);
    const auto* entry = store->Find(content::HelpPageSource(topic));
    REQUIRE(entry != nullptr);
    const auto source = store->ReadAll(*entry);
    REQUIRE(source);
    CHECK(std::ranges::equal(*rebuilt, std::as_bytes(std::span(*source))));
  }
}

namespace {
content::JsonDocument PublishedManualTopics(
    const content::NativeTextCatalog& catalog) {
  auto strings = content::JsonDocument::object();
  for (const auto& [id, tokens] : catalog.strings) {
    if (!id.starts_with("text.menu.manual.")) continue;
    const auto markup = content::FormatNativeText(tokens, id);
    if (!markup) FAIL(markup.error());
    strings[id] = *markup;
  }
  return strings;
}

void CheckTopicEdits(content::NativeTextCatalog edited) {
  edited.strings["text.menu.manual.game-modes.name"] = HelpLine("Two\nlines");
  CHECK_FALSE(content::ValidateManualTopics(edited));
  edited.strings["text.menu.manual.game-modes.name"] = HelpLine("New");
  edited.strings["text.menu.manual.read-me.description"] =
      HelpLine("{value:item}");
  CHECK_FALSE(content::ValidateManualTopics(edited));
}
}  // namespace

TEST_CASE("Manual topic IDs reconstruct the original labels and help alone",
          "[extract][help-page][manual-catalog]") {
  content::DataStore::ScopedOverride restore;
  const auto opened = content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  const auto* store = content::DataStore::Get();
  if (!store || !store->SaveText()) FAIL("No manual catalog");
  const auto* entry = store->Find(content::kManualTopicSource);
  if (!entry) FAIL("No manual source");
  const auto source = store->ReadAll(*entry);
  if (!source) FAIL(source.error());
  const auto original =
      std::as_bytes(std::span(*source))
          .subspan(extract::kManualTopicStart, extract::kManualTopicBytes);
  const auto& catalog = store->SaveText()->catalog;
  const auto strings = PublishedManualTopics(catalog);
  CHECK(strings.size() == 28);
  const auto rebuilt = extract::EncodeManualTopics(strings);
  if (!rebuilt) FAIL(rebuilt.error());
  CHECK(std::ranges::equal(*rebuilt, original));
  CheckTopicEdits(catalog);
}
