#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/AnimationSetRequests.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Sha256.hpp"
#include "Extract/EventScriptConversion.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/PublishedEvents.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "nlohmann/json.hpp"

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

// Zone 9 with two rooms, an item, an animation set request, effect package 35
// and, as a room's scripts see them, zone 9 as the script's own zone.
content::RoomReferences SampleReferences() {
  std::vector<content::ZoneRecord> zones(2);
  zones[0].id = "zone.mines";
  zones[0].legacy_zone = 9;
  zones[0].rooms = {"", "room.mines-b"};
  zones[1].id = "zone.town";
  zones[1].legacy_zone = 12;
  zones[1].rooms = {"room.town-a"};
  const std::vector<content::ItemDefinition> items{
      {.id = "key.steel-key", .legacy_id = 5, .kind = content::ItemKind::kKey}};
  const content::AnimationSetRequests requests{
      .requests = {{.legacy_request = 3,
                    .animation_set = "animation-set.crab",
                    .effect_texture = {}}}};
  content::EffectIds effects;
  REQUIRE(effects.Add(35, "effect.gust"));
  content::RoomReferences references;
  REQUIRE(content::AddEventReferences(references, {.zones = zones,
                                                   .items = items,
                                                   .requests = &requests,
                                                   .assets = nullptr,
                                                   .effects = &effects}));
  REQUIRE(references.Add(content::kHomeZoneRoomDomain, 1, "room.mines-b"));
  return references;
}

std::string ChangeRoom(std::string_view zone, std::string_view room) {
  return std::format(
      R"({{"op": "change_room", "zone": {}, "room": {}, "tile_x": 9, )"
      R"("surface": 0, "tile_z": 12, "facing": 0, "entry_step": false, )"
      R"("walks_in": false, "keep_event": false, "zone_music_switch": true, )"
      R"("effect": 0, "speed": 240}})",
      zone, room);
}

std::string ReferenceDocument(std::string_view instructions) {
  return std::format(
      R"({{"schema": "vs.event-script", "schema_version": 1, )"
      R"("id": "event-0901", "script": {{"instructions": [{}]}}}})",
      instructions);
}

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}

// Event 0510 moves to room.untitled-506 of zone.untitled-250, whose ZND is
// the only file its ids come from.
constexpr std::string_view kZoneEvent = "event-0510";
constexpr std::string_view kZoneEventSource = "EVENT/0510.EVT";
constexpr std::string_view kZoneEventZone = "MAP/ZONE250.ZND";

// Copies event 0510, its zone's ZND and the published zone tables from the
// extracted data into `root`, listing both disc files.
void WriteZoneEventSources(const VS::test_support::ScratchDataRoot& root,
                           const std::filesystem::path& extracted) {
  std::string listing = "lba\tsize\tform\tpath\n";
  std::size_t lba = 100;
  for (const std::string_view path : {kZoneEventSource, kZoneEventZone}) {
    const auto bytes = ReadTestFile(extracted / "disc" / path);
    root.Write(std::format("disc/{}", path), bytes);
    listing += std::format("{}\t{}\traw\t{}\n", lba, bytes.size(), path);
    lba += 100;
  }
  root.Write(content::DataStore::ManifestName, listing);
  for (const content::ZoneTable table : content::kPublishedZoneTables) {
    for (const std::string& path :
         {content::ZoneTablePath(table), content::ZoneTableSchemaPath(table)}) {
      root.Write(path, ReadTestFile(extracted / path));
    }
  }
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

namespace {
constexpr std::size_t kByteFormSteps = 126;

// `script` with pattern 0 a small-motor envelope of `steps` one-frame steps.
content::EventScript WithSmallMotorSteps(content::EventScript script,
                                         std::size_t steps) {
  content::EventVibration vibration;
  vibration.small_motor.steps.assign(steps, {.frames = 1, .level = 9});
  script.vibrations[0] = vibration;
  return script;
}
}  // namespace

TEST_CASE("Event vibrations longer than the byte form holds stay typed",
          "[event-script]") {
  const auto loaded = Load(Document());
  REQUIRE(loaded);
  if (!loaded) return;
  const auto longer = WithSmallMotorSteps(loaded->script, kByteFormSteps + 1);
  CHECK(content::ValidateEventScript(longer, "long"));
  const auto refused = content::EncodeEventScriptBytes(longer, nullptr, "long");
  REQUIRE_FALSE(refused);
  if (!refused) {
    CHECK(refused.error().contains("the original byte form holds at most"));
  }
}

TEST_CASE("Event vibrations the byte form holds round-trip through it",
          "[event-script]") {
  const auto loaded = Load(Document());
  REQUIRE(loaded);
  if (!loaded) return;
  const auto fits = WithSmallMotorSteps(loaded->script, kByteFormSteps);
  CHECK(content::ValidateEventScript(fits, "long"));
  const auto encoded = content::EncodeEventScriptBytes(fits, nullptr, "long");
  REQUIRE(encoded);
  if (!encoded) return;
  const auto decoded = content::DecodeEventScriptBytes(*encoded, "long");
  REQUIRE(decoded);
  if (decoded) CHECK(decoded->script == fits);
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

namespace {
// Checks event `id`'s disc file `source_path` rebuilds byte for byte from its
// script and import record.
void CheckEventRebuilt(const content::DataStore& store,
                       const content::ImageFileReader& files,
                       std::string_view source_path, const std::string& id,
                       const content::EventScript& script) {
  const auto* source = store.Find(source_path);
  REQUIRE(source != nullptr);
  if (source == nullptr) return;
  const auto original = store.ReadAll(*source);
  const auto import_text = files(content::EventImportPath(id));
  REQUIRE(original);
  REQUIRE(import_text);
  if (!original || !import_text) return;
  const auto import = content::ParseEventImport(*import_text, id, id);
  REQUIRE(import);
  if (!import) return;
  const auto rebuilt = content::EncodeEventScriptBytes(script, &*import, id);
  REQUIRE(rebuilt);
  if (rebuilt) {
    CHECK(std::ranges::equal(*rebuilt, std::as_bytes(std::span(*original))));
  }
}
}  // namespace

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
    CheckEventRebuilt(store, files, output.source, id, **script);
  }
  CHECK(events == 101);
  CHECK(!content::LoadEventScript(store, "event-0999"));
}

namespace {
// Why the open store refuses event `id` (empty if it loads).
std::string LoadRefusal(std::string_view id) {
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return "no store";
  const auto loaded = content::LoadEventScript(*store, id);
  return loaded ? std::string() : loaded.error();
}
}  // namespace

// #624: an event no output publishes is authored. Its document names no disc
// source and its file alone registers it. A converted document, one naming
// its source, still needs its output, and the output its source's hash.
TEST_CASE("Authored events load by id without a disc source",
          "[event-script]") {
  const auto authored = nlohmann::json::parse(Document());
  const auto id = authored.at("id").get<std::string>();
  REQUIRE_FALSE(authored.contains("source"));
  const std::string source = "EVT bytes the loader never decodes";
  auto converted = authored;
  converted["source"] = "EVENT/0900.EVT";
  converted["source_sha256"] = VS::Core::Sha256Hex(Bytes(source));
  {
    const VS::test_support::ScratchDataRoot root("event-authored");
    VS::test_support::PublishAuthoredEvent(root, authored);
    CHECK(LoadRefusal(id).empty());
    CHECK(LoadRefusal("event-0901").contains("no authored event"));
  }
  {
    const VS::test_support::ScratchDataRoot root("event-authored");
    VS::test_support::PublishAuthoredEvent(root, converted);
    CHECK(LoadRefusal(id).contains("converted from EVENT/0900.EVT"));
  }
  for (const bool current : {true, false}) {
    CAPTURE(current);
    const VS::test_support::ScratchDataRoot root("event-authored");
    VS::test_support::PublishEvent(root, converted,
                                   current ? source : source + " changed");
    CHECK(LoadRefusal(id).empty() == current);
  }
}

namespace {
using VS::test_support::ScratchDataRoot;

std::string ConvertEvents(const ScratchDataRoot& root, bool force) {
  const auto report = VS::Extract::ConvertDiscEvents(root.Root(), force);
  if (!report) return report.error();
  CHECK(report->converted == 1);
  return {};
}

// Why a store opened over `root` refuses event 0510 (empty if it does not).
std::string EventRefusal(const ScratchDataRoot& root) {
  root.Open();
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return "no store";
  const auto loaded = content::LoadEventScript(*store, kZoneEvent);
  return loaded ? std::string() : loaded.error();
}

// Changes event 0510's zone file under `root` from the extracted one.
void ChangeZone(const ScratchDataRoot& root,
                const std::filesystem::path& extracted, char mask) {
  auto bytes = ReadTestFile(extracted / "disc" / kZoneEventZone);
  bytes.back() = static_cast<char>(bytes.back() ^ mask);
  root.Write(std::format("disc/{}", kZoneEventZone), bytes);
}

// Checks event 0510's output records its zone file as its one dependency.
void CheckZoneDependency(const ScratchDataRoot& root) {
  const auto manifest = content::LoadConversionManifest(root.Root());
  REQUIRE(manifest);
  REQUIRE(*manifest);
  if (!manifest || !*manifest) return;
  const auto* output = (*manifest)->Find(content::EventOutputId(kZoneEvent));
  REQUIRE(output != nullptr);
  if (output == nullptr) return;
  REQUIRE(output->dependencies.size() == 1);
  CHECK(output->dependencies[0].source == kZoneEventZone);
}

// Checks an authored edit survives a change of zone until a forced
// conversion replaces it.
void CheckEventEditKeptUntilForced(const ScratchDataRoot& root,
                                   const std::filesystem::path& extracted) {
  const std::string path = content::EventPath(kZoneEvent);
  const std::string edited = ReplacedOnce(ReadTestFile(root.Root() / path),
                                          R"("operand": 0)", R"("operand": 7)");
  root.Write(path, edited);
  ChangeZone(root, extracted, 2);
  CHECK(ConvertEvents(root, false).contains("--force"));
  CHECK(ReadTestFile(root.Root() / path) == edited);
  CHECK(ConvertEvents(root, true).empty());
  CHECK(ReadTestFile(root.Root() / path) != edited);
  CHECK(EventRefusal(root).empty());
}

// Checks a file an earlier converter spelled by number, which holds no
// authored edit, is replaced without forcing.
void CheckNumberedZoneReplaced(const ScratchDataRoot& root,
                               const std::filesystem::path& extracted) {
  const std::string path = content::EventPath(kZoneEvent);
  const std::string converted = ReadTestFile(root.Root() / path);
  root.Write(path, ReplacedOnce(converted, R"("zone": "zone.untitled-250")",
                                R"("zone": 250)"));
  ChangeZone(root, extracted, 4);
  CHECK(ConvertEvents(root, false).empty());
  CHECK(ReadTestFile(root.Root() / path) == converted);
}
}  // namespace

// An event output records the disc files its ids come from: changing or
// deleting one makes the runtime refuse the event until the converter runs
// again, which replaces unedited files and keeps authored edits unless forced.
TEST_CASE("Event outputs go stale with the zone files their ids name",
          "[event-script][extract]") {
  const std::filesystem::path extracted = ExtractedStore().Root();
  const ScratchDataRoot root("event-dependency");
  WriteZoneEventSources(root, extracted);
  REQUIRE(ConvertEvents(root, false).empty());
  CheckZoneDependency(root);
  CHECK(EventRefusal(root).empty());

  ChangeZone(root, extracted, 1);
  CHECK(EventRefusal(root).contains(
      std::format("stale evt-json dependency {}", kZoneEventZone)));
  CHECK(ConvertEvents(root, false).empty());
  CHECK(EventRefusal(root).empty());

  CheckEventEditKeptUntilForced(root, extracted);
  CheckNumberedZoneReplaced(root, extracted);

  std::filesystem::remove(root.Root() / "disc" / kZoneEventZone);
  CHECK(EventRefusal(root).contains("ZONE250.ZND"));
}

namespace {
// Checks the zone and room numbers the sample's three room changes name.
void CheckRoomArguments(
    const std::vector<content::EventInstruction>& instructions) {
  CHECK(instructions[0].arguments[0] == 9);
  CHECK(instructions[0].arguments[1] == 1);
  CHECK(instructions[1].arguments[0] == 0);
  CHECK(instructions[1].arguments[1] == 1);
  CHECK(instructions[2].arguments[0] == 12);
}

// Checks the catalog numbers the sample's model, item, music and effect
// instructions name.
void CheckCatalogArguments(
    const std::vector<content::EventInstruction>& instructions) {
  CHECK(instructions[3].arguments[0] == 3);
  CHECK(instructions[4].arguments[0] == 5);
  CHECK(instructions[5].arguments[0] == 7);
  CHECK(instructions[6].arguments[0] == 35);
  CHECK(instructions[7].arguments[0] == 209);
}

// Checks each bound number is written as its id again, while the unbound
// music and effect numbers stay numbers.
void CheckWrittenIds(const std::string& written) {
  CHECK(written.contains(R"("zone": "zone.mines")"));
  CHECK(written.contains(R"("zone": "current")"));
  CHECK(written.contains(R"("room": "room.town-a")"));
  CHECK(written.contains(R"("model": "animation-set.crab")"));
  CHECK(written.contains(R"("item": "key.steel-key")"));
  CHECK(written.contains(R"("music": 7)"));
  CHECK(written.contains(R"("effect": "effect.gust")"));
  CHECK(written.contains(R"("effect": 209)"));
}
}  // namespace

TEST_CASE("Event scripts name catalog numbers by id and keep the rest",
          "[event-script]") {
  const content::RoomReferences references = SampleReferences();
  const std::string text = ReferenceDocument(
      ChangeRoom(R"("zone.mines")", R"("room.mines-b")") + ", " +
      ChangeRoom(R"("current")", R"("room.mines-b")") + ", " +
      ChangeRoom(R"("zone.town")", "0") + ", " +
      R"({"op": "load_object_model", "model": "animation-set.crab", )"
      R"("slot": 1, "load_mode": "load_model_with_textures", )"
      R"("texture_slot_offset": 1}, )"
      R"({"op": "store_inventory_item_count", "item": "key.steel-key", )"
      R"("flag": 901}, )"
      R"({"op": "load_music_slot", "music": 7, "slot": 1}, )"
      R"({"op": "play_actor_effect", "effect": "effect.gust", "actor": 131}, )"
      R"({"op": "play_actor_effect", "effect": 209, "actor": 131}, )"
      R"({"op": "finish_event_ff"})");
  const auto loaded =
      content::ParseEventDocument(Bytes(text), "test", &references);
  INFO((loaded ? std::string() : loaded.error()));
  REQUIRE(loaded);
  if (!loaded) return;
  const auto& instructions = loaded->script.instructions;
  REQUIRE(instructions.size() == 9);
  CheckRoomArguments(instructions);
  CheckCatalogArguments(instructions);

  const std::string written =
      content::FormatEventDocument(*loaded, &references);
  CheckWrittenIds(written);
  const auto reread =
      content::ParseEventDocument(Bytes(written), "written", &references);
  REQUIRE(reread);
  if (reread) CHECK(reread->script == loaded->script);
  // Without references the ids are numbers.
  CHECK(content::FormatEventDocument(*loaded).contains(R"("zone": 9)"));
}

TEST_CASE("Event script ids refuse rooms of another zone and unknown ids",
          "[event-script]") {
  const content::RoomReferences references = SampleReferences();
  const auto refusal = [&](const std::string& instruction,
                           const content::RoomReferences* bound) {
    const std::string text =
        ReferenceDocument(instruction + R"(, {"op": "finish_event_ff"})");
    const auto loaded = content::ParseEventDocument(Bytes(text), "test", bound);
    return loaded ? std::string() : loaded.error();
  };
  CHECK(refusal(ChangeRoom(R"("zone.town")", R"("room.mines-b")"), &references)
            .contains("not of zone 12"));
  CHECK(refusal(ChangeRoom(R"("current")", R"("room.town-a")"), &references)
            .contains("own zone holds no such room"));
  CHECK(refusal(ChangeRoom(R"("zone.nowhere")", "0"), &references)
            .contains("zone.nowhere"));
  CHECK(refusal(ChangeRoom(R"("zone.mines")", "1"), nullptr)
            .contains("no zone ids are loaded"));
}

TEST_CASE("Event splash references migrate source aliases to semantic artwork",
          "[event-script][content-gim]") {
  auto references = SampleReferences();
  REQUIRE(
      references.Add(content::kSplashImageDomain, 13, "asset.gim.manor-fire"));
  const std::string text = ReferenceDocument(
      R"({"op": "load_splash_image", "image": "asset.gim.enkei.gim", )"
      R"("first_texture_page": 28}, {"op": "finish_event_ff"})");
  const auto loaded =
      content::ParseEventDocument(Bytes(text), "legacy splash", &references);
  if (!loaded) FAIL(loaded.error());
  const std::string written =
      content::FormatEventDocument(*loaded, &references);
  CHECK(written.find("asset.gim.manor-fire") != std::string::npos);
  CHECK(written.find("asset.gim.enkei.gim") == std::string::npos);
  const auto reloaded =
      content::ParseEventDocument(Bytes(written), "native splash", &references);
  if (!reloaded) FAIL(reloaded.error());
  CHECK(reloaded->script == loaded->script);
}

TEST_CASE("Native event scripts name unlocked actions by identity",
          "[event-script][action-unlock]") {
  VS::test_support::ActionRoot root;
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* stock = store->Actions();
  REQUIRE(stock != nullptr);
  auto actions = *stock;
  constexpr std::size_t kRuntimeIndex = 70000;
  actions.native_actions.resize(kRuntimeIndex - content::kActionCount + 1);
  content::ActionRule native{};
  native.id = "action.native-script";
  native.name = "Native script action";
  actions.native_actions.back() = native;
  const auto runtime_index = actions.RuntimeIndex(native.id);
  REQUIRE(runtime_index);
  REQUIRE(*runtime_index > std::numeric_limits<std::uint16_t>::max());
  CHECK(*runtime_index == static_cast<int>(kRuntimeIndex));

  const std::string text =
      R"({"schema":"vs.event-script","schema_version":1,"id":"event.native-action","script":{"instructions":[{"op":"run_special_operation","operation":"unlock_action","argument":"action.native-script"},{"op":"finish_event"}]}})";
  const auto parsed = content::ParseEventDocument(Bytes(text), "native action",
                                                  nullptr, &actions);
  if (!parsed) FAIL(parsed.error());
  const auto& unlock = parsed->script.instructions.front();
  CHECK(unlock.arguments[1] == *runtime_index);

  const std::string written =
      content::FormatEventDocument(*parsed, nullptr, &actions);
  CHECK(written.find(R"("argument": "action.native-script")") !=
        std::string::npos);
  const auto restored = content::ParseEventDocument(
      Bytes(written), "restored action", nullptr, &actions);
  if (!restored) FAIL(restored.error());
  CHECK(restored->script == parsed->script);

  const auto native_bytes =
      content::EncodeEventScriptBytes(parsed->script, nullptr, "native action");
  CHECK_FALSE(native_bytes);
  if (!native_bytes) {
    CHECK(native_bytes.error().find("original 8-bit field") !=
          std::string::npos);
  }

  const std::string legacy_text =
      R"({"schema":"vs.event-script","schema_version":1,"id":"event.legacy-action","script":{"instructions":[{"op":"run_special_operation","operation":"unlock_action","argument":12},{"op":"finish_event"}]}})";
  const auto legacy = content::ParseEventDocument(
      Bytes(legacy_text), "legacy action", nullptr, &actions);
  if (!legacy) FAIL(legacy.error());
  CHECK(legacy->script.instructions.front().arguments[1] == 12);
  CHECK(content::FormatEventDocument(*legacy, nullptr, &actions)
            .find(R"("argument": 12)") != std::string::npos);

  const std::string wrong_operation =
      ReplacedOnce(text, "unlock_action", "force_skip");
  const auto refused = content::ParseEventDocument(
      Bytes(wrong_operation), "wrong action operation", nullptr, &actions);
  CHECK_FALSE(refused);
  if (!refused) {
    CHECK(refused.error().find("only for unlock_action") != std::string::npos);
  }
}

TEST_CASE("Subroutine arguments stay numeric without an action catalog",
          "[event-script][action-unlock]") {
  const std::string text =
      R"({"schema":"vs.event-script","schema_version":1,"id":"event.subroutine","script":{"instructions":[{"op":"run_special_operation","operation":"call_subroutine","argument":0},{"op":"finish_event"}]}})";
  const auto parsed =
      content::ParseEventDocument(Bytes(text), "subroutine", nullptr, nullptr);
  if (!parsed) FAIL(parsed.error());
  REQUIRE(parsed->script.instructions.size() == 2);
  CHECK(parsed->script.instructions.front().arguments[1] == 0);

  const std::string written =
      content::FormatEventDocument(*parsed, nullptr, nullptr);
  CHECK(written.find(R"("operation": "call_subroutine")") != std::string::npos);
  CHECK(written.find(R"("argument": 0)") != std::string::npos);
  const auto restored = content::ParseEventDocument(
      Bytes(written), "restored subroutine", nullptr, nullptr);
  if (!restored) FAIL(restored.error());
  CHECK(restored->script == parsed->script);
}
