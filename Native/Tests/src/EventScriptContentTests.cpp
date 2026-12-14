#include <algorithm>
#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;

// The native writer's form of a small program (the schema tests' fixture).
std::string Document() {
  auto text = ReadTestFile("Native\\Tests\\data\\events\\sample-event.json");
  std::erase(text, '\r');
  return text;
}

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

std::expected<content::EventDocument, std::string> Load(std::string_view text) {
  auto document = content::ParseEventDocument(Bytes(text), "test");
  if (!document) return std::unexpected(document.error());
  if (auto valid = content::ValidateEventScript(document->script, "test");
      !valid) {
    return std::unexpected(valid.error());
  }
  return document;
}

std::string Refusal(std::string_view from, std::string_view to) {
  const auto loaded = Load(ReplacedOnce(Document(), from, to));
  return loaded ? std::string() : loaded.error();
}

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}
}  // namespace

TEST_CASE("Event scripts round trip through JSON and the original encoding",
          "[event-script]") {
  const std::string document = Document();
  const auto loaded = Load(document);
  INFO((loaded ? std::string() : loaded.error()));
  REQUIRE(loaded);
  if (!loaded) return;
  const auto& script = loaded->script;
  REQUIRE(script.instructions.size() == 5);
  CHECK(script.instructions[0].arguments[3] == 3);

  CHECK(content::FormatEventDocument(*loaded) == document);

  const auto encoded = content::EncodeEventScriptBytes(script, nullptr, "test");
  REQUIRE(encoded);
  if (!encoded) return;
  const auto decoded = content::DecodeEventScriptBytes(*encoded, "encoded");
  INFO((decoded ? std::string() : decoded.error()));
  REQUIRE(decoded);
  if (decoded) {
    CHECK(decoded->script == script);
    CHECK(decoded->import.patches.empty());
  }
}

TEST_CASE("Event scripts refuse programs the VM cannot run", "[event-script]") {
  CHECK(Refusal(R"("target": "label-0")", R"("target": "label-9")")
            .contains("label-9"));
  CHECK(Refusal(R"("op": "wait_frames")", R"("op": "wait_forever")")
            .contains("wait_forever"));
  CHECK(!Refusal(R"("frames": 20)", R"("frames": 300)").empty());
  CHECK(
      Refusal(R"("text": "line-0")", R"("text": "line-9")").contains("line-9"));
  CHECK(Refusal(R"("pattern_selector": 0)", R"("pattern_selector": 13)")
            .contains("buffering a pattern"));
  CHECK(Load(ReplacedOnce(Document(), R"("pattern_selector": 0)",
                          R"("pattern_selector": 8)")));
  CHECK(Refusal("{code:F6,EF}", "{code:E8}").contains("has markup of its own"));
  CHECK(Refusal("{code:F6,EF}", "{code:F6}").contains("parameter"));
  CHECK(Refusal("{glyph:E0}", "{glyph:E0").contains("hexadecimal"));
}

TEST_CASE("Event text keeps controls and glyphs the codec does not name",
          "[event-script]") {
  const std::vector bytes{std::byte{0xF6}, std::byte{0xEF}, std::byte{0xE0},
                          std::byte{0xE7}};
  const auto markup = content::DecodeEventText(bytes, "line");
  REQUIRE(markup);
  if (!markup) return;
  CHECK(*markup == "{code:F6,EF}{glyph:E0}");
  const auto encoded = content::EncodeEventText(*markup, "line");
  REQUIRE(encoded);
  if (encoded) CHECK(*encoded == bytes);
}

TEST_CASE("Committed event script schema matches the authoring contract",
          "[event-script]") {
  auto schema = ReadTestFile(
      "Native\\Content\\schemas\\events\\event-script.schema.json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatEventScriptSchema());
}

TEST_CASE("Converted event scripts load and rebuild their disc files",
          "[event-script][extract]") {
  const auto& store = ExtractedStore();
  const auto* manifest = store.Conversions();
  REQUIRE(manifest != nullptr);
  if (manifest == nullptr) return;
  const auto files = content::DirectoryFileReader(store.Root());
  std::size_t events = 0;
  for (const auto& output : manifest->outputs) {
    if (output.converter != content::kEventScriptConverter.name) continue;
    const std::string id = output.id.substr(output.id.find('.') + 1);
    INFO(id);
    const auto script = content::LoadEventScript(store, id);
    INFO((script ? std::string() : script.error()));
    REQUIRE(script);
    if (!script || id == content::kEventSubroutineId) continue;
    ++events;
    const auto* source = store.Find(output.source);
    REQUIRE(source != nullptr);
    if (source == nullptr) continue;
    const auto original = store.ReadAll(*source);
    const auto import_text = files(content::EventImportPath(id));
    REQUIRE(original);
    REQUIRE(import_text);
    if (!original || !import_text) continue;
    const auto import = content::ParseEventImport(*import_text, id, id);
    REQUIRE(import);
    if (!import) continue;
    const auto rebuilt =
        content::EncodeEventScriptBytes(**script, &*import, id);
    REQUIRE(rebuilt);
    if (rebuilt)
      CHECK(std::ranges::equal(*rebuilt, std::as_bytes(std::span(*original))));
  }
  CHECK(events == 101);
  CHECK(!content::LoadEventScript(store, "event-0999"));
}
