#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActorAnimation.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Content/ZudFile.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ZudConversion.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/ZoneTemplates.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::JsonFixture;
using VS::test_support::LittleWord;
using VS::test_support::ReadModel;
using VS::test_support::Reparsed;

constexpr std::size_t kExtractedZudCount = 455;
// The weapon section's offset word in the header.
constexpr std::size_t kWeaponOffsetAt = 0x10;

// Identity bytes 1 to 7, then the pad byte; section i holds i + 1 bytes of
// value i + 1, except an empty shield.
content::ZudFile SampleZud() {
  content::ZudFile zud;
  for (std::size_t index = 0; index + 1 < zud.identity.size(); ++index) {
    zud.identity.at(index) = static_cast<std::uint8_t>(index + 1);
  }
  for (std::size_t index = 0; index < zud.sections.size(); ++index) {
    zud.sections.at(index).assign(index + 1, static_cast<std::byte>(index + 1));
  }
  zud.sections.at(static_cast<std::size_t>(content::ZudSection::kShield))
      .clear();
  return zud;
}

Bytes Encoded(const content::ZudFile& zud) {
  return VS::test_support::Required(content::EncodeZudFile(zud));
}

TEST_CASE("ZUD files round-trip their identity and packed sections",
          "[content-models][zud]") {
  const content::ZudFile zud = SampleZud();
  const Bytes bytes = Encoded(zud);
  REQUIRE(bytes.size() == content::kZudHeaderBytes + 12);
  CHECK(std::to_integer<int>(bytes.at(6)) == 7);
  CHECK(std::to_integer<int>(bytes.at(7)) == 0);
  // Offset and size words: the empty shield sits where the next one starts.
  const std::vector<std::uint32_t> words{0x30, 1,    0x31, 2,    0x33,
                                         0,    0x33, 4,    0x37, 5};
  for (std::size_t word = 0; word < words.size(); ++word) {
    CAPTURE(word);
    CHECK(LittleWord(bytes, content::kZudIdentityBytes + (4 * word)) ==
          words.at(word));
  }
  CHECK(content::DecodeZudFile(bytes) == zud);
  const content::ZudFile empty;
  const Bytes header = Encoded(empty);
  CHECK(header.size() == content::kZudHeaderBytes);
  CHECK(content::DecodeZudFile(header) == empty);
}

TEST_CASE("ZUD decoding names the bytes it rejects", "[content-models][zud]") {
  struct Refused {
    Bytes bytes;
    std::string_view error;
  };
  const Bytes bytes = Encoded(SampleZud());
  Bytes short_header(bytes.begin(),
                     bytes.begin() + content::kZudHeaderBytes - 1);
  Bytes cut = bytes;
  cut.pop_back();
  Bytes trailing = bytes;
  trailing.push_back(std::byte{0});
  Bytes gap = bytes;
  gap.at(kWeaponOffsetAt) = std::byte{0x32};
  const std::vector<Refused> refusals{
      {short_header, "47 bytes are too short for the 48-byte header"},
      {cut,
       "the battle animation section's 5 bytes at 0x37 run past the 59-byte "
       "file"},
      {trailing, "1 bytes follow the battle animation section"},
      {gap,
       "the weapon section starts at 0x32, not 0x31 where the one before it "
       "ends"},
  };
  for (const Refused& refused : refusals) {
    CAPTURE(refused.error);
    CHECK(ErrorOf(content::DecodeZudFile(refused.bytes)) == refused.error);
  }
}

// The animation fixture `name` in Native/Tests/data/animation.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("animation/{}", name));
}

// An archetype naming a converted body, weapon and common bank, with the
// SEQ tests' sample bank as a battle bank of its own.
content::ActorArchetypeDocument SampleDocument() {
  const auto bank = content::ActorAnimationOf(Fixture("sample-bank.json"),
                                              "sample-bank.json");
  INFO(ErrorOf(bank));
  REQUIRE(bank.has_value());
  return {.source = "MAP/Z001U00.ZUD",
          .source_sha256 =
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934c"
              "a495991b7852b855",
          .header = {.model_id = 0x4F,
                     .blade = "blade.item-1",
                     .weapon_category = 1,
                     .weapon_material = 3,
                     .shield = "shield.item-129",
                     .shield_material = 4,
                     .movement_class = 2},
          .body = content::ArchetypeReference{.id = "model.obj.4f"},
          .weapon = content::ArchetypeReference{.id = "model.obj.01.wep"},
          .shield = content::ArchetypeReference{.id = "model.obj.63.wep"},
          .common_animation =
              content::ArchetypeReference{.id = "animation.obj.4f_com"},
          .battle_animation = bank->file};
}

TEST_CASE("The actor-archetype form writes and reads the sample archetype",
          "[content-models][zud]") {
  content::ActorArchetypeDocument document = SampleDocument();
  const content::JsonDocument json = content::ActorArchetypeJson(document);
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("sample-archetype.json"));
  const auto read =
      content::ActorArchetypeOf(Reparsed(json), "sample-archetype.json");
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == document);
}

TEST_CASE("The actor-archetype form writes and reads an own bare archetype",
          "[content-models][zud]") {
  content::ActorArchetypeDocument document = SampleDocument();
  // A body of its own, bare hands, no shield and no banks.
  document.body = content::ArchetypeOwnModel{.file = "nothing-3.gltf"};
  document.header.blade = std::nullopt;
  document.header.weapon_category = content::kBareHandsWeaponCategory;
  document.header.shield = std::nullopt;
  document.header.movement_class = 0;
  document.weapon = std::nullopt;
  document.shield = std::nullopt;
  document.common_animation = std::monostate{};
  document.battle_animation = std::monostate{};
  const content::JsonDocument own_json = content::ActorArchetypeJson(document);
  CHECK(own_json["header"]["blade"].is_null());
  CHECK(own_json["header"]["weapon_category"] == "bare-hands");
  CHECK(own_json["header"]["shield"].is_null());
  CHECK(own_json["header"]["movement_class"] == "none");
  const auto own = content::ActorArchetypeOf(Reparsed(own_json), "own");
  INFO(ErrorOf(own));
  REQUIRE(own.has_value());
  CHECK(*own == document);
}

TEST_CASE("The actor-archetype reader names the member at fault",
          "[content-models][zud]") {
  using content::JsonDocument;
  struct Edit {
    std::string_view pointer;
    JsonDocument value;
    std::string_view error;
  };
  const std::vector<Edit> edits{
      {"/schema_version", 2, "s is vs.actor-archetype version 2; this build"},
      {"/source_sha256", "ABC", "s.source_sha256 must be a lowercase SHA-256"},
      {"/header/blade", "Blade.Rapier",
       "s.header.blade \"Blade.Rapier\" is not a content id"},
      {"/header/shield", 98, "s.header.shield must be a string"},
      {"/header/movement_class", "hop", "s.header.movement_class \"hop\": "},
      {"/header/weapon_category", "none",
       "s.header.weapon_category must be one of \"dagger\""},
      {"/header/shield_material", 4,
       "s.header.shield_material must be one of \"none\", \"wood\""},
      {"/header/extra", 1, "s.header has an unknown member"},
      {"/body", JsonDocument::parse(R"({"model": "Model.OBJ.4F"})"),
       "s.body.model \"Model.OBJ.4F\" is not a content id"},
      {"/body", JsonDocument::parse(R"({"file": "../4F.gltf"})"),
       "s.body.file \"../4F.gltf\" must be a .gltf file name"},
      {"/body", JsonDocument::parse(R"({"file": "Z.gltf", "model": "m"})"),
       "s.body has an unknown member"},
      {"/weapon", JsonDocument::parse(R"({"animation": "m"})"),
       "s.weapon has an unknown member"},
      {"/shield", 1, "s.shield must be an object"},
      {"/common_animation", JsonDocument::parse(R"({"animation": 7})"),
       "s.common_animation.animation must be a string"},
      {"/battle_animation/bones", 42,
       "s.battle_animation.bones must be a whole number from 1 to 41"},
      {"/battle_animation/bank/map/1", 255,
       "s.battle_animation.bank.map[1] must be a whole number"},
      {"/extra", 1, "s has an unknown member"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.pointer);
    JsonDocument json = content::ActorArchetypeJson(SampleDocument());
    json[JsonDocument::json_pointer(std::string(edit.pointer))] = edit.value;
    const auto read = content::ActorArchetypeOf(json, "s");
    REQUIRE_FALSE(read.has_value());
    INFO(read.error());
    CHECK(read.error().contains(edit.error));
  }
}

constexpr std::string_view kNumberedFile = "models/zud/Z001U00.json";
// The sample's identity bytes: blade 1, shield item 129 (byte 98).
content::ArchetypeHeader SampleHeader() {
  return {.model_id = 0x4F,
          .blade_item_id = 1,
          .weapon_category = 1,
          .weapon_material = 3,
          .shield = 98,
          .shield_material = 4,
          .movement_class = 2};
}

// `document` with an author's label, first among its members.
content::JsonDocument LabelledSample(
    const content::ActorArchetypeDocument& document = SampleDocument()) {
  content::JsonDocument json = content::JsonDocument::object();
  json["display_name"] = "An author's label";
  for (const auto& [key, value] :
       content::ActorArchetypeJson(document).items()) {
    json[key] = value;
  }
  return json;
}

// The labelled `document` as zud-json 3 to 8 wrote it: its blade and shield
// as item numbers and its movement class as a number.
content::JsonDocument ItemNumberSample(
    const content::ActorArchetypeDocument& document = SampleDocument()) {
  content::JsonDocument json = LabelledSample(document);
  json["schema_version"] = VS::Extract::kItemNumberArchetypeSchemaVersion;
  json["header"] = VS::Extract::ItemNumberHeaderJson(SampleHeader());
  return json;
}

// `json` as the archetype zud-json `version` wrote, recorded as such.
void WriteArchetypeSample(const fs::path& root,
                          const content::JsonDocument& json,
                          std::uint32_t version) {
  VS::test_support::WriteTestFile(root, kNumberedFile,
                                  content::FormatJsonText(json) + "\n");
  content::ConversionManifest manifest;
  manifest.converters = {
      {std::string(content::kZudArchetypeConverterName), version}};
  manifest.outputs = {
      {.id = "archetype.map.z001u00",
       .source = "MAP/Z001U00.ZUD",
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(content::kZudArchetypeConverterName),
       .files = {std::string(kNumberedFile)},
       .dependencies = {},
       .unreferenced = false,
       .note = {},
       .alias_of = {}}};
  REQUIRE(VS::Extract::WriteConversionManifest(root, manifest));
}

// The labelled sample as zud-json 2 wrote it, its header bytes numbered and
// the battle sequence `sequence`, recorded as a version 2 conversion.
void WriteNumberedSample(const fs::path& root, int sequence) {
  content::JsonDocument json = LabelledSample();
  json["schema_version"] = VS::Extract::kNumberedHeaderArchetypeVersion;
  json["header"] = {{"character_id", 0x4F},
                    {"weapon", 1},
                    {"battle_sequence_model", sequence},
                    {"weapon_material", 3},
                    {"shield", 98},
                    {"shield_material", 4},
                    {"default_material", 2}};
  WriteArchetypeSample(root, json,
                       VS::Extract::kNumberedHeaderArchetypeVersion);
}

content::JsonDocument ReadNumberedFile(const fs::path& root) {
  return VS::test_support::Required(content::ParseJsonText(
      ReadModel(root / fs::path(kNumberedFile)), kNumberedFile));
}

// The zud-json version root's manifest records, if any.
std::optional<std::uint32_t> ZudConverterVersion(const fs::path& root) {
  const auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root));
  if (!manifest) return std::nullopt;
  const auto found = manifest->converters.find(
      std::string(content::kZudArchetypeConverterName));
  if (found == manifest->converters.end()) return std::nullopt;
  return found->second;
}

TEST_CASE("Authoring names existing archetype headers in place",
          "[content-models][zud]") {
  const VS::test_support::ModelRoot root({});
  WriteNumberedSample(root.Root(), 1);

  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeArchetypeAuthoring(root.Root()));
  CHECK(report.headers == 1);
  CHECK(report.written == 2);
  CHECK(ReadNumberedFile(root.Root()) == ItemNumberSample());
  CHECK(ZudConverterVersion(root.Root()) ==
        VS::Extract::kNamedHeaderArchetypeVersion);
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeArchetypeAuthoring(root.Root()))
            .written == 0);
}

TEST_CASE("Authoring leaves an archetype header it cannot name",
          "[content-models][zud]") {
  const VS::test_support::ModelRoot root({});
  // 0 is no weapon category; loadSeq reads it as the common sequence.
  WriteNumberedSample(root.Root(), 0);
  const content::JsonDocument before = ReadNumberedFile(root.Root());

  const auto refused = VS::Extract::UpgradeArchetypeAuthoring(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("header.weapon_category must be one of"));
  CHECK(ReadNumberedFile(root.Root()) == before);
  CHECK(ZudConverterVersion(root.Root()) ==
        VS::Extract::kNumberedHeaderArchetypeVersion);
}

TEST_CASE("Authoring names the gimmick commands older archetypes number",
          "[content-models][zud]") {
  const VS::test_support::ModelRoot root({});
  content::ActorArchetypeDocument document = SampleDocument();
  auto& script = std::get<content::SeqEvents>(
      std::get<content::SeqFile>(document.battle_animation).bank.motion.at(5));
  const std::vector<content::SeqEvent> gimmicks{
      {.frame = 1, .op = 28, .arguments = {1}},
      {.frame = 2, .op = 28, .arguments = {9}}};
  script.events.insert(std::next(script.events.begin()), gimmicks.begin(),
                       gimmicks.end());
  content::JsonDocument numbered = ItemNumberSample(document);
  numbered["schema_version"] =
      VS::Extract::kItemNumberArchetypeSchemaVersion - 1;
  auto& events = numbered["battle_animation"]["bank"]["motion"][5]["events"];
  events[1]["command"] = 1;
  WriteArchetypeSample(root.Root(), numbered,
                       VS::Extract::kReadableArchetypeVersion);

  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeGimmickAuthoring(root.Root()));
  CHECK(report.documents == 1);
  CHECK(report.written == 2);
  const content::JsonDocument named = ReadNumberedFile(root.Root());
  CHECK(named == ItemNumberSample(document));
  const auto& upgraded = named["battle_animation"]["bank"]["motion"][5];
  CHECK(upgraded["events"][1]["command"] == "drop");
  CHECK(upgraded["events"][2]["command"] == 9);
  CHECK(ZudConverterVersion(root.Root()) ==
        VS::Extract::kItemNumberArchetypeVersion);
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeGimmickAuthoring(root.Root()))
            .written == 0);
}

// A zone whose one template, Training Guard, loads the ZUD of `bytes` at
// `sector`.
Bytes NamingZone(std::uint32_t sector, std::int32_t bytes) {
  content::ZndTemplate data{};
  VS::test_support::UseReservedBytes(data);
  const auto name = VS::test_support::Required(
      content::EncodeZoneName("Training Guard", "fixture"));
  std::ranges::copy(name, data.begin() + 4);
  content::ZndFile zone;
  zone.enemies.push_back(
      {.zud = {.sector = static_cast<std::int32_t>(sector), .bytes = bytes},
       .data = data});
  return VS::test_support::Required(content::EncodeZndFile(zone));
}

// The manifest of `root` lists the upgraded archetype under its template name
// and keeps the disc-path id as its alias.
void CheckTemplateNamedManifest(const fs::path& root,
                                std::string_view named_file) {
  const auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root));
  if (!manifest) FAIL("missing upgraded manifest");
  const content::ConversionOutput* named =
      manifest->Find("archetype.training-guard");
  REQUIRE(named != nullptr);
  CHECK(named->files == std::vector<std::string>{std::string(named_file)});
  const content::ConversionOutput* alias =
      manifest->Find("archetype.map.z001u00");
  REQUIRE(alias != nullptr);
  CHECK(alias->alias_of == "archetype.training-guard");
}

TEST_CASE("Model ids move archetypes to their template names and items",
          "[content-models][zud][model-naming]") {
  constexpr std::int32_t kZudBytes = 2048;
  const VS::test_support::ModelRoot root(
      {{.path = "MAP/Z001U00.ZUD", .bytes = Bytes(kZudBytes, std::byte{3})},
       {.path = "MAP/ZONE001.ZND",
        .bytes =
            NamingZone(VS::test_support::ModelRoot::kFirstLba, kZudBytes)}});
  WriteArchetypeSample(root.Root(), ItemNumberSample(),
                       VS::Extract::kItemNumberArchetypeVersion);
  VS::test_support::WriteTestFile(
      root.Root(), content::kItemTablePath,
      content::FormatItems(VS::test_support::AllItemRows()));

  const auto report =
      VS::test_support::Required(VS::Extract::UpgradeModelIds(root.Root()));
  CHECK(report.renamed == 1);
  // models\zud empties and goes; the header names its blade and shield.
  constexpr std::string_view kNamedFile =
      "models/archetypes/training-guard.json";
  CHECK(VS::test_support::Required(content::ParseJsonText(
            ReadModel(root.Root() / fs::path(kNamedFile)), kNamedFile)) ==
        LabelledSample());
  CHECK_FALSE(fs::exists(root.Root() / fs::path(kNumberedFile)));
  CHECK_FALSE(fs::exists(root.Root() / "models" / "zud"));
  CheckTemplateNamedManifest(root.Root(), kNamedFile);
  CHECK(ZudConverterVersion(root.Root()) ==
        content::kZudArchetypeConverterVersion);
  CHECK(VS::test_support::Required(VS::Extract::UpgradeModelIds(root.Root()))
            .written == 0);
}

TEST_CASE("Extracted ZUD files decode and rebuild their exact bytes",
          "[content-models][zud][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  std::size_t files = 0;
  for (const auto& entry :
       fs::directory_iterator(models->parent_path() / "MAP")) {
    if (entry.path().extension() != fs::path(content::kZudExtension)) {
      continue;
    }
    CAPTURE(entry.path().filename().string());
    const Bytes bytes = ReadModel(entry.path());
    const auto zud = content::DecodeZudFile(bytes);
    INFO(ErrorOf(zud));
    REQUIRE(zud.has_value());
    CHECK(zud->identity.back() == 0);
    CHECK(Encoded(*zud) == bytes);
    ++files;
  }
  CHECK(files == kExtractedZudCount);
}

TEST_CASE("Extracted ZUD archetypes load from their JSON as exact bytes",
          "[content-models][zud][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kZudExtension, content::LoadConvertedArchetype,
            VS::test_support::ExtractedEventLengths(*models)) ==
        kExtractedZudCount);
}

void CheckTypedArchetypeParts(
    const content::ActorArchetypeDefinition& definition,
    const content::ZudFile& original,
    std::span<const std::uint8_t> event_lengths) {
  for (const auto& [section, weapon] :
       {std::pair{content::ZudSection::kWeapon, definition.weapon},
        std::pair{content::ZudSection::kShield, definition.shield}}) {
    const auto& bytes = original.sections.at(static_cast<std::size_t>(section));
    CAPTURE(content::ZudSectionName(section));
    CHECK(static_cast<bool>(weapon) == !bytes.empty());
    if (weapon) {
      CHECK(weapon->wep ==
            VS::test_support::Required(content::DecodeWep(bytes)));
    }
  }
  for (const auto& [section, bank] :
       {std::pair{content::ZudSection::kCommonAnimation,
                  definition.common_animation},
        std::pair{content::ZudSection::kBattleAnimation,
                  definition.battle_animation}}) {
    const auto& bytes = original.sections.at(static_cast<std::size_t>(section));
    CAPTURE(content::ZudSectionName(section));
    CHECK(static_cast<bool>(bank) == !bytes.empty());
    if (bank) {
      CHECK(*bank == VS::test_support::Required(
                         content::DecodeSeqFile(bytes, event_lengths)));
    }
  }
}

void CheckTypedArchetype(const content::DataStore& store,
                         const content::ConversionOutput& output,
                         const fs::path& models,
                         std::span<const std::uint8_t> event_lengths) {
  CAPTURE(output.id);
  const auto definition = VS::test_support::Required(
      content::LoadActorArchetypeDefinition(store, output.id));
  const auto* entry = store.Find(output.source);
  if (entry == nullptr) FAIL("missing archetype source");
  const auto bytes = VS::test_support::Required(store.ReadAll(*entry));
  const auto original = VS::test_support::Required(
      content::DecodeZudFile(std::as_bytes(std::span(bytes))));
  CHECK(VS::test_support::Required(content::ResolveArchetypeHeader(
            definition->header, store.Items())) ==
        content::ArchetypeHeaderOf(original.identity));
  const auto& body = original.sections.at(
      static_cast<std::size_t>(content::ZudSection::kBody));
  const auto texture =
      VS::test_support::Required(content::PeekShpTexture(body));
  std::optional<bool> colored;
  if (texture.lender) {
    colored = VS::test_support::LenderColored(models, *texture.lender);
  }
  if (!definition->body) FAIL("missing archetype body");
  VS::test_support::CheckTypedShpDocument(
      *definition->body,
      VS::test_support::Required(content::DecodeShp(body, colored)),
      event_lengths);
  CheckTypedArchetypeParts(*definition, original, event_lengths);
}

TEST_CASE("Typed archetypes preserve the complete extracted ZUD corpus",
          "[content-models][archetype-definitions][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(models->parent_path().parent_path())
              .has_value());
  const auto* store = content::DataStore::Get();
  if (store == nullptr || store->Conversions() == nullptr) {
    FAIL("missing archetype conversion manifest");
  }
  const auto events = VS::test_support::ExtractedEventLengths(*models);
  std::size_t archetypes = 0;
  for (const auto& output : store->Conversions()->outputs) {
    if (output.converter != content::kZudArchetypeConverterName ||
        !output.alias_of.empty()) {
      continue;
    }
    CheckTypedArchetype(*store, output, *models, events);
    ++archetypes;
  }
  CHECK(archetypes == kExtractedZudCount);
}

}  // namespace
