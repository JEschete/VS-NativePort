#include <Windows.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/Skeleton.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/JsonText.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EnemyDefinitionSource.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Platform/Paths.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"
#include "TestSupport/ZoneTemplates.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace fs = std::filesystem;
using Json = content::JsonDocument;
using VS::test_support::ErrorOf;
using VS::test_support::ModelRoot;
using VS::test_support::Required;

constexpr std::array<std::uint8_t, 15> kGuildenstern{
    0x10, 0x38, 0x2C, 0x2F, 0x27, 0x28, 0x31, 0x36,
    // NOLINTNEXTLINE(whitespace/indent_namespace): array initializer.
    0x37, 0x28, 0x35, 0x31, 0xE7, 0xFF, 0xFF};
// Guildenstern through its E7: a zone name's slot pads with zeros.
constexpr std::size_t kGuildensternText = 13;
constexpr std::string_view kZonesPath = "catalogs/world/zones.csv";
constexpr std::string_view kArchetype = "models/archetypes/guildenstern.json";
constexpr std::string_view kModelPath = "models/characters/4B.gltf";

void Write(const fs::path& root, std::string_view path, std::string_view text) {
  const extract::OutputBytes output{
      .name = path,
      .bytes = std::as_bytes(std::span(text.data(), text.size()))};
  const auto written = extract::WriteOutputFiles(root, std::span(&output, 1));
  INFO(ErrorOf(written));
  REQUIRE(written.has_value());
}

std::string Read(const fs::path& root, std::string_view path) {
  const auto bytes =
      Required(extract::ReadFileBytes(root / VS::Platform::Utf8Path(path)));
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

Json ReadJson(const fs::path& root, std::string_view path) {
  const auto bytes = Required(extract::ReadFileBytes(root / fs::path(path)));
  return Required(content::ParseJsonText(bytes, path));
}

content::ZoneRecord Zone() {
  content::ZoneRecord zone{.id = "zone.wine-cellar",
                           .legacy_zone = 9,
                           .music_id = 7,
                           .music = "asset.music.music007.dat",
                           .wave_bank = "asset.sound.wave0085.dat",
                           .rooms = {"room.entrance-to-darkness"},
                           .textures = {"image.map.zone009.00"},
                           .enemies = {}};
  content::ZoneEnemyRecord enemy{.id = "enemy.map.zone009.00",
                                 .archetype = "archetype.guildenstern",
                                 .data = {}};
  std::ranges::copy(
      std::as_bytes(std::span(kGuildenstern).first(kGuildensternText)),
      enemy.data.begin() + 4);
  enemy.data.at(0x34) = std::byte{1};   // blade item id
  enemy.data.at(0x238) = std::byte{9};  // first limb HP
  VS::test_support::UseReservedBytes(enemy.data);
  zone.enemies.push_back(enemy);
  return zone;
}

// The disc files `zone`'s templates are imported from: one ZUD every
// template names and a ZND holding the templates. The labels name enemies
// from these, not from published tables (#199).
std::vector<extract::SourceFile> ZoneSources(const content::ZoneRecord& zone) {
  constexpr std::int32_t kZudBytes = 2048;
  content::ZndFile znd{.music_id = zone.music_id,
                       .rooms = {},
                       .enemies = {},
                       .textures = std::nullopt};
  for (const auto& enemy : zone.enemies) {
    znd.enemies.push_back(
        {.zud = {.sector = ModelRoot::kFirstLba, .bytes = kZudBytes},
         .data = enemy.data});
  }
  return {{.path = "MAP/Z009U00.ZUD",
           .bytes = std::vector<std::byte>(kZudBytes, std::byte{3})},
          {.path = "MAP/ZONE009.ZND",
           .bytes = Required(content::EncodeZndFile(znd))}};
}

content::ZoneRecord WithoutEnemies(content::ZoneRecord zone) {
  zone.enemies.clear();
  return zone;
}

// No limb names an action, so the tables need no action catalog.
void WriteZone(const fs::path& root, const content::ZoneRecord& zone) {
  const auto tables = Required(content::FormatZoneTables(
      std::span(&zone, 1), content::ZoneTableReader{}));
  for (const auto table : content::kPublishedZoneTables) {
    Write(root, content::ZoneTablePath(table),
          tables.at(static_cast<std::size_t>(table)));
    Write(root, content::ZoneTableSchemaPath(table),
          content::FormatTableSchema(content::ZoneTableSpec(table)));
  }
}

void WriteWorkshop(const fs::path& root,
                   const content::WorkshopRecipeTable& table) {
  const auto texts = content::FormatWorkshopTables(table);
  for (const auto part : content::kWorkshopTableParts) {
    Write(root, content::WorkshopTablePath(table.kind, part),
          texts.at(static_cast<std::size_t>(part)));
    Write(root, content::WorkshopSchemaPath(table.kind, part),
          content::FormatTableSchema(
              content::WorkshopTableSpec(table.kind, part)));
  }
}

std::vector<content::ZoneRecord> ReadZones(const fs::path& root) {
  return Required(content::ReadZoneTables(
      [&](std::string_view path) -> std::expected<std::string, std::string> {
        auto bytes = extract::ReadFileBytes(root / fs::path(path));
        if (!bytes) return std::unexpected(bytes.error());
        return std::string(reinterpret_cast<const char*>(bytes->data()),
                           bytes->size());
      },
      content::ZoneTableScope::kPublished));
}

void WriteModels(const fs::path& root) {
  const std::string hash(64, 'a');
  const Json archetype{{"schema", content::kActorArchetypeSchema},
                       {"schema_version", 1},
                       {"source", "MAP/Z009U00.ZUD"},
                       {"source_sha256", hash},
                       {"body", {{"model", "model.obj.4b"}}}};
  const Json model{
      {"asset",
       {{"version", "2.0"},
        {"extras",
         {{"vs", {{"id", "model.obj.4b"}, {"source", "OBJ/4B.SHP"}}}}}}}};
  Write(root, kArchetype, content::FormatJsonText(archetype) + "\n");
  Write(root, kModelPath, content::FormatJsonText(model) + "\n");
  content::ConversionManifest manifest;
  manifest.converters = {{std::string(content::kZudArchetypeConverterName), 1},
                         {"shp-gltf", 1}};
  manifest.outputs = {
      {.id = "archetype.guildenstern",
       .source = "MAP/Z009U00.ZUD",
       .source_sha256 = hash,
       .converter = std::string(content::kZudArchetypeConverterName),
       .files = {std::string(kArchetype)},
       .dependencies = {},
       .unreferenced = false,
       .note = {},
       .alias_of = {}},
      {.id = "model.obj.4b",
       .source = "OBJ/4B.SHP",
       .source_sha256 = hash,
       .converter = "shp-gltf",
       .files = {std::string(kModelPath)},
       .dependencies = {},
       .unreferenced = false,
       .note = {},
       .alias_of = {}}};
  const auto written = extract::WriteConversionManifest(root, manifest);
  INFO(ErrorOf(written));
  REQUIRE(written.has_value());
}

void EditCell(const fs::path& root, std::string_view column, std::string value,
              std::string_view path = kZonesPath) {
  auto records = Required(content::ParseCsv(Read(root, path), path));
  auto& header = records.front().fields;
  const auto found = std::ranges::find(header, column);
  REQUIRE(found != header.end());
  const auto index = static_cast<std::size_t>(found - header.begin());
  records.at(1).fields.at(index) = std::move(value);
  std::vector<std::vector<std::string>> rows;
  for (auto& record : records) rows.push_back(std::move(record.fields));
  Write(root, path, content::FormatCsv(rows));
}

extract::SourceFile RecipeNames(bool collision = false) {
  constexpr std::size_t kWidth = 24;
  constexpr std::size_t kCount = 512;
  constexpr std::size_t kShield = 127;
  constexpr std::array<std::uint8_t, 6> kKnife{0x14, 0x31, 0x2C,
                                               0x29, 0x28, 0xE7};
  constexpr std::array<std::uint8_t, 5> kDirk{0x0D, 0x2C, 0x35, 0x2E, 0xE7};
  constexpr std::array<std::uint8_t, 8> kBuckler{0x0B, 0x38, 0x26, 0x2E,
                                                 0x2F, 0x28, 0x35, 0xE7};
  constexpr std::array<std::uint8_t, 9> kUntitled{0x38, 0x31, 0x37, 0x2C, 0x37,
                                                  0x2F, 0x28, 0x27, 0xE7};
  std::vector<std::byte> bytes(kCount * kWidth);
  auto out = std::span(bytes);
  std::ranges::copy(std::as_bytes(std::span(kKnife)),
                    out.subspan(kWidth).begin());
  if (collision) {
    std::ranges::copy(std::as_bytes(std::span(kKnife)),
                      out.subspan(2 * kWidth).begin());
  } else {
    std::ranges::copy(std::as_bytes(std::span(kDirk)),
                      out.subspan(2 * kWidth).begin());
  }
  std::ranges::copy(std::as_bytes(std::span(kBuckler)),
                    out.subspan(kShield * kWidth).begin());
  std::ranges::copy(std::as_bytes(std::span(kUntitled)),
                    out.subspan(3 * kWidth).begin());
  return {.path = "MENU/ITEMNAME.BIN", .bytes = std::move(bytes)};
}

// A BATTLE.PRG whose limb name table (vs_battle_limbNames, file offset
// 0x81E20) points name N at "#PART<N>" and name 0 at an empty text.
extract::SourceFile LimbNameProgram() {
  constexpr std::size_t kTableAt = 0x81E20;
  constexpr std::uint32_t kLoadAddress = 0x80068800;
  constexpr std::size_t kNames = 20;
  constexpr std::size_t kTextsAt = 0x100;
  constexpr std::size_t kTextStride = 16;
  std::vector<std::byte> bytes(kTableAt + (kNames * sizeof(std::uint32_t)));
  for (std::size_t name = 0; name < kNames; ++name) {
    const std::size_t at = kTextsAt + (name * kTextStride);
    if (name != 0) {
      const std::string text = std::format("#PART{}", name);
      std::ranges::copy(std::as_bytes(std::span(text)),
                        std::span(bytes).subspan(at).begin());
    }
    const auto address = static_cast<std::uint32_t>(kLoadAddress + at);
    for (std::size_t byte = 0; byte < sizeof address; ++byte) {
      bytes.at(kTableAt + (name * sizeof address) + byte) =
          static_cast<std::byte>(address >> (CHAR_BIT * byte));
    }
  }
  return {.path = "BATTLE/BATTLE.PRG", .bytes = std::move(bytes)};
}

content::WorkshopRecipeTable SmallRecipe(content::WorkshopKind kind) {
  auto table = VS::test_support::FullWorkshopTable(kind);
  if (kind == content::WorkshopKind::kBlade) {
    table.blades.resize(3);
    table.blades.at(1).stats.strength = 17;
    table.pairs = {
        {.first = "blade-001", .second = "blade-002", .result = "blade-001"},
        {.first = "blade-002", .second = "blade-001", .result = "blade-002"}};
  } else {
    table.pieces.resize(2);
    table.pieces.at(1).category = 1;
  }
  return table;
}

content::WorkshopRecipeTable ReadRecipe(const fs::path& root,
                                        content::WorkshopKind kind) {
  content::WorkshopTexts texts;
  for (const auto part : content::kWorkshopTableParts) {
    texts.at(static_cast<std::size_t>(part)) =
        Read(root, content::WorkshopTablePath(kind, part));
  }
  return Required(content::ParseWorkshopTables(kind, texts));
}

content::WorkshopRecipeTable WithUntitledTail() {
  auto table = SmallRecipe(content::WorkshopKind::kBlade);
  content::BladeResult unused{};
  unused.id = "blade-003";
  unused.legacy_id = 3;
  unused.damage_type = 1;
  unused.cost_type = 2;
  unused.attack_shape = 1;
  table.blades.push_back(unused);
  return table;
}

// Appends a former raw.byte<N> `column` to the table at `path`, holding
// `value` in record `row` (1 is the first data row) and 0 elsewhere.
void AddRawColumn(const fs::path& root, std::string_view path,
                  std::string_view column, std::size_t row,
                  std::string_view value) {
  auto records = Required(content::ParseCsv(Read(root, path), path));
  std::vector<std::vector<std::string>> rows;
  for (std::size_t index = 0; index < records.size(); ++index) {
    auto fields = std::move(records.at(index).fields);
    fields.emplace_back(index == 0     ? column
                        : index == row ? value
                                       : std::string_view("0"));
    rows.push_back(std::move(fields));
  }
  Write(root, path, content::FormatCsv(rows));
}

// Writes a blade recipe whose results table still has the former raw.byte7
// (171 in legacy record 1) and raw.byte11 (all 0) columns and a stale schema.
content::WorkshopRecipeTable WriteRawColumns(const fs::path& root) {
  const auto table = SmallRecipe(content::WorkshopKind::kBlade);
  WriteWorkshop(root, table);
  const std::string path = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kResults);
  AddRawColumn(root, path, "raw.byte7", 2, "171");
  AddRawColumn(root, path, "raw.byte11", 2, "0");
  Write(root,
        content::WorkshopSchemaPath(table.kind,
                                    content::WorkshopTablePart::kResults),
        "{}\n");
  return table;
}

struct PublicationFixture {
  ModelRoot root{{}};
  content::ConversionManifest previous;
  extract::ConverterBatch batch;

  PublicationFixture()
      : batch(extract::StartBatch(previous, "fixture-csv", 1, false)) {
    previous.converters = {{"fixture-csv", 1}, {"shared-json", 1}};
    content::ConversionOutput output{.id = "catalog.fixture",
                                     .source = "SOURCE.BIN",
                                     .source_sha256 = std::string(64, 'a'),
                                     .converter = "fixture-csv",
                                     .files = {"old.txt", "kept.txt"},
                                     .dependencies = {},
                                     .note = {},
                                     .alias_of = {}};
    previous.outputs.push_back(output);
    output.id = "catalog.shared";
    output.converter = "shared-json";
    output.files = {"kept.txt"};
    previous.outputs.push_back(output);
    output.id = "catalog.fixture";
    output.converter = "fixture-csv";
    output.files = {"new.txt", "second.txt"};
    batch.outputs.push_back(output);
    Write(root.Root(), "old.txt", "old");
    Write(root.Root(), "kept.txt", "shared");
    REQUIRE(extract::WriteConversionManifest(root.Root(), previous));
  }

  std::expected<std::size_t, std::string> Publish() const {
    constexpr std::string_view kText = "new";
    const auto bytes = std::as_bytes(std::span(kText));
    const std::array files{extract::OutputBytes{"new.txt", bytes},
                           extract::OutputBytes{"second.txt", bytes}};
    return extract::PublishPreparedBatches(root.Root(), previous,
                                           std::span(&batch, 1), files);
  }
};

void ChangeSourceClaim(content::ConversionOutput& output,
                       std::string_view kind) {
  if (kind == "hash") output.dependencies.front().source_sha256.assign(64, 'c');
  if (kind == "added") {
    output.dependencies.push_back({"OTHER.BIN", std::string(64, 'c')});
  }
  if (kind == "removed") output.dependencies.clear();
  if (kind == "path") output.dependencies.front().source = "OTHER.BIN";
  if (kind == "primary") output.source = "OTHER.BIN";
  if (kind == "primary-hash") output.source_sha256.assign(64, 'c');
}

std::expected<std::size_t, std::string> PublishAuthoredFile(
    const PublicationFixture& fixture, extract::ConverterBatch& batch,
    const content::ConversionOutput& output, bool force, bool& wrote) {
  return extract::PublishAuthoredBatch(
      fixture.previous, fixture.root.Root(), batch, output, force,
      [&](const fs::path& staging) -> std::expected<void, std::string> {
        wrote = true;
        Write(staging, output.files.front(), "new");
        return {};
      });
}

}  // namespace

TEST_CASE(
    "Prepared publication retains shared files and repeats complete bytes",
    "[converter-publication]") {
  PublicationFixture fixture;
  CHECK(Required(fixture.Publish()) == 1);
  CHECK_FALSE(fs::exists(fixture.root.Root() / "old.txt"));
  CHECK(Read(fixture.root.Root(), "kept.txt") == "shared");
  CHECK(Read(fixture.root.Root(), "new.txt") == "new");
  CHECK(Read(fixture.root.Root(), "second.txt") == "new");
  const auto manifest = Read(fixture.root.Root(), "manifest.json");
  auto expected = fixture.previous;
  extract::ReplaceConverterOutputs(expected, fixture.batch.name,
                                   fixture.batch.version,
                                   fixture.batch.outputs);
  CHECK(manifest == Required(extract::FormatConversionManifest(expected)));
  CHECK(Required(fixture.Publish()) == 0);
  CHECK(Read(fixture.root.Root(), "manifest.json") == manifest);
}

TEST_CASE("Prepared publication reports stale cleanup failure after commit",
          "[converter-publication]") {
  PublicationFixture fixture;
  const auto path = fixture.root.Root() / "old.txt";
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto result = fixture.Publish();
  CloseHandle(lock);
  if (result) FAIL("Locked stale file was removed");
  CHECK(result.error().contains("outputs committed, stale cleanup failed"));
  CHECK(result.error().contains("old.txt"));
  CHECK(Read(fixture.root.Root(), "old.txt") == "old");
  CHECK(Read(fixture.root.Root(), "new.txt") == "new");
  CHECK(Read(fixture.root.Root(), "second.txt") == "new");
  CHECK(Required(fixture.Publish()) == 1);
}

TEST_CASE("Authored publication refuses changed composite source claims",
          "[converter-publication][converter-ownership]") {
  PublicationFixture fixture;
  auto& recorded = fixture.previous.outputs.front();
  recorded.dependencies = {{"DEPENDENCY.BIN", std::string(64, 'b')}};
  REQUIRE(
      extract::WriteConversionManifest(fixture.root.Root(), fixture.previous));
  const auto manifest = Read(fixture.root.Root(), "manifest.json");
  auto output = recorded;
  output.files = {"old.txt"};
  const auto change =
      GENERATE("hash", "added", "removed", "path", "primary", "primary-hash");
  ChangeSourceClaim(output, change);
  auto batch = extract::StartBatch(fixture.previous, "fixture-csv", 1, false);
  bool wrote = false;
  const auto result = PublishAuthoredFile(fixture, batch, output, false, wrote);
  CAPTURE(change);
  CHECK_FALSE(result.has_value());
  CHECK_FALSE(wrote);
  CHECK(batch.outputs.empty());
  CHECK(Read(fixture.root.Root(), "old.txt") == "old");
  CHECK(Read(fixture.root.Root(), "manifest.json") == manifest);
  if (!result) CHECK(result.error().contains("preserve authored edits"));
}

TEST_CASE("Authored publication permits unchanged or explicitly forced claims",
          "[converter-publication][converter-ownership]") {
  PublicationFixture fixture;
  auto output = fixture.previous.outputs.front();
  output.files = {"old.txt"};
  const bool force = GENERATE(false, true);
  if (force) {
    output.source = "NEW.BIN";
    output.source_sha256.assign(64, 'c');
    output.dependencies = {{"DEPENDENCY.BIN", std::string(64, 'b')}};
  }
  auto batch = extract::StartBatch(fixture.previous, "fixture-csv", 1, force);
  bool wrote = false;
  REQUIRE(PublishAuthoredFile(fixture, batch, output, force, wrote));
  CHECK(wrote);
  CHECK(Read(fixture.root.Root(), "old.txt") == "new");
  const auto manifest =
      Required(content::LoadConversionManifest(fixture.root.Root()));
  if (!manifest) FAIL("Missing published manifest");
  const auto* published = manifest->Find(output.id);
  if (published == nullptr) FAIL("Missing authored output");
  CHECK(*published == output);
  CHECK(Read(fixture.root.Root(), "kept.txt") == "shared");
}

TEST_CASE("Forced authored publication still refuses foreign files",
          "[converter-publication][converter-ownership]") {
  PublicationFixture fixture;
  auto output = fixture.previous.outputs.front();
  output.files = {"old.txt"};
  const auto owner = GENERATE("unowned", "another-output", "another-converter");
  const std::string_view kind(owner);
  if (kind == "unowned") {
    output.files = {"unowned.txt"};
    Write(fixture.root.Root(), "unowned.txt", "authored");
  }
  if (kind == "another-output") output.files = {"kept.txt"};
  if (kind == "another-converter") output.converter = "other-csv";
  const auto before = Read(fixture.root.Root(), output.files.front());
  const auto manifest = Read(fixture.root.Root(), "manifest.json");
  auto batch = extract::StartBatch(fixture.previous, "fixture-csv", 1, true);
  bool wrote = false;
  const auto result = PublishAuthoredFile(fixture, batch, output, true, wrote);
  CAPTURE(owner);
  CHECK_FALSE(result.has_value());
  CHECK_FALSE(wrote);
  CHECK(batch.outputs.empty());
  CHECK(Read(fixture.root.Root(), output.files.front()) == before);
  CHECK(Read(fixture.root.Root(), "manifest.json") == manifest);
}

TEST_CASE("Failed output replacement preserves the previous complete file set",
          "[converter-publication]") {
  ModelRoot root({});
  Write(root.Root(), "first.txt", "before");
  fs::create_directory(root.Root() / "blocked.txt");
  constexpr std::string_view kAfter = "after";
  const auto bytes = std::as_bytes(std::span(kAfter.data(), kAfter.size()));
  const std::array files{extract::OutputBytes{"first.txt", bytes},
                         extract::OutputBytes{"created.txt", bytes},
                         extract::OutputBytes{"blocked.txt", bytes}};
  const auto result = extract::WriteOutputFiles(root.Root(), files);
  if (result) FAIL("Directory accepted as an output file");
  CHECK(result.error().contains("blocked.txt"));
  CHECK(Read(root.Root(), "first.txt") == "before");
  CHECK_FALSE(fs::exists(root.Root() / "created.txt"));
  CHECK_FALSE(fs::exists(root.Root() / "blocked.txt.tmp"));
}

TEST_CASE(
    "Locked output rollback restores existing files and removes additions",
    "[converter-publication]") {
  ModelRoot root({});
  Write(root.Root(), "first.txt", "before");
  Write(root.Root(), "locked.txt", "locked before");
  constexpr std::string_view kAfter = "after";
  const auto bytes = std::as_bytes(std::span(kAfter.data(), kAfter.size()));
  const std::array files{extract::OutputBytes{"first.txt", bytes},
                         extract::OutputBytes{"created.txt", bytes},
                         extract::OutputBytes{"locked.txt", bytes}};
  const auto path = root.Root() / "locked.txt";
  const HANDLE lock =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const auto result = extract::WriteOutputFiles(root.Root(), files);
  CloseHandle(lock);
  if (result) FAIL("Locked output replacement succeeded");
  CHECK(result.error().contains("locked.txt"));
  CHECK(Read(root.Root(), "first.txt") == "before");
  CHECK(Read(root.Root(), "locked.txt") == "locked before");
  CHECK_FALSE(fs::exists(root.Root() / "created.txt"));
  for (const auto& file : files) {
    CHECK_FALSE(fs::exists(root.Root() / (std::string(file.name) + ".tmp")));
    CHECK_FALSE(fs::exists(root.Root() / (std::string(file.name) + ".bak")));
  }
}

TEST_CASE("Output batches refuse overlapping paths before publishing",
          "[converter-publication]") {
  ModelRoot root({});
  const std::string second = GENERATE("first.txt", "FIRST.TXT", "first.txt.tmp",
                                      "FIRST.TXT.bak", "first.txt/child");
  constexpr std::string_view kText = "new";
  const auto bytes = std::as_bytes(std::span(kText.data(), kText.size()));
  std::array files{extract::OutputBytes{"first.txt", bytes},
                   extract::OutputBytes{second, bytes}};
  if (GENERATE(false, true)) std::ranges::reverse(files);
  CAPTURE(second);
  CHECK_FALSE(extract::WriteOutputFiles(root.Root(), files));
  CHECK_FALSE(fs::exists(root.Root() / "first.txt"));
  CHECK_FALSE(fs::exists(root.Root() / "first.txt.tmp"));
}

TEST_CASE("Output batches never overwrite pre-existing staging or backup data",
          "[converter-publication]") {
  ModelRoot root({});
  const std::string retained = GENERATE("first.txt.tmp", "first.txt.bak");
  Write(root.Root(), "first.txt", "before");
  Write(root.Root(), retained, "retained");
  constexpr std::string_view kText = "new";
  const extract::OutputBytes output{"first.txt",
                                    std::as_bytes(std::span(kText))};
  CHECK_FALSE(extract::WriteOutputFiles(root.Root(), std::span(&output, 1)));
  CHECK(Read(root.Root(), "first.txt") == "before");
  CHECK(Read(root.Root(), retained) == "retained");
}

TEST_CASE("Output reservations recognize Windows Unicode case aliases",
          "[converter-publication]") {
  ModelRoot root({});
  constexpr std::string_view kFirst = "caf\xC3\xA9.txt";
  const std::string second =
      GENERATE("CAF\xC3\x89.TXT", "CAF\xC3\x89.TXT.tmp", "CAF\xC3\x89.TXT.bak",
               "CAF\xC3\x89.TXT/child");
  Write(root.Root(), kFirst, "before");
  constexpr std::string_view kText = "new";
  const auto bytes = std::as_bytes(std::span(kText));
  std::array files{extract::OutputBytes{kFirst, bytes},
                   extract::OutputBytes{second, bytes}};
  if (GENERATE(false, true)) std::ranges::reverse(files);
  CAPTURE(second);
  CHECK_FALSE(extract::WriteOutputFiles(root.Root(), files));
  CHECK(Read(root.Root(), kFirst) == "before");
}

TEST_CASE("Output staging failure leaves existing files unchanged",
          "[converter-publication]") {
  ModelRoot root({});
  Write(root.Root(), "first.txt", "before");
  Write(root.Root(), "parent", "not a directory");
  constexpr std::string_view kText = "new";
  const auto bytes = std::as_bytes(std::span(kText));
  const std::array files{extract::OutputBytes{"first.txt", bytes},
                         extract::OutputBytes{"parent/second.txt", bytes}};
  CHECK_FALSE(extract::WriteOutputFiles(root.Root(), files));
  CHECK(Read(root.Root(), "first.txt") == "before");
  CHECK(Read(root.Root(), "parent") == "not a directory");
  CHECK_FALSE(fs::exists(root.Root() / "first.txt.tmp"));
}

TEST_CASE("Output reservations refuse Windows trailing-dot and space aliases",
          "[converter-publication]") {
  ModelRoot root({});
  Write(root.Root(), "first.txt", "before");
  const std::string second =
      GENERATE("first.txt.", "first.txt ", "first.txt.bak.", "first.txt.tmp ",
               "nested. /child");
  constexpr std::string_view kText = "new";
  const auto bytes = std::as_bytes(std::span(kText));
  std::array files{extract::OutputBytes{"first.txt", bytes},
                   extract::OutputBytes{second, bytes}};
  if (GENERATE(false, true)) std::ranges::reverse(files);
  CAPTURE(second);
  CHECK_FALSE(extract::WriteOutputFiles(root.Root(), files));
  CHECK(Read(root.Root(), "first.txt") == "before");
}

TEST_CASE(
    "Output batches replace complete file sets repeatedly without leftovers",
    "[converter-publication]") {
  ModelRoot root({});
  Write(root.Root(), "first.txt", "before");
  constexpr std::string_view kText = "new";
  const auto bytes = std::as_bytes(std::span(kText));
  const std::array files{extract::OutputBytes{"first.txt", bytes},
                         extract::OutputBytes{"nested/second.txt", bytes}};
  for (int repeat = 0; repeat < 2; ++repeat) {
    REQUIRE(extract::WriteOutputFiles(root.Root(), files));
    for (const auto& file : files) {
      CHECK(Read(root.Root(), file.name) == kText);
      CHECK_FALSE(fs::exists(root.Root() / (std::string(file.name) + ".tmp")));
      CHECK_FALSE(fs::exists(root.Root() / (std::string(file.name) + ".bak")));
    }
  }
}

TEST_CASE("Readable names stop before terminator padding", "[asset-labels]") {
  CHECK(Required(extract::DecodeAssetName(
            std::as_bytes(std::span(kGuildenstern)))) == "Guildenstern");
  const std::array empty{std::byte{}, std::byte{}};
  CHECK(Required(extract::DecodeAssetName(empty)).empty());
}

TEST_CASE("Readable names retain punctuation accents and visible unknowns",
          "[asset-labels]") {
  const std::array text{std::byte{0x0A}, std::byte{0x96}, std::byte{0x9F},
                        std::byte{0x91}, std::byte{0x3E}, std::byte{0x41},
                        std::byte{0x91}, std::byte{0x6B}, std::byte{0xE7}};
  CHECK(Required(extract::DecodeAssetName(text)) ==
        "A',\"\xC5\x92\xC3\x82\"[glyph 6B]");
}

TEST_CASE("Readable names consume layout parameters without displaying them",
          "[asset-labels]") {
  const std::array text{std::byte{0xFB}, std::byte{2},   std::byte{0x0A},
                        std::byte{0xFA}, std::byte{4},   std::byte{0x0B},
                        std::byte{0xE5}, std::byte{0xE7}};
  CHECK(Required(extract::DecodeAssetName(text)) == "A B");
  const std::array truncated{std::byte{0xFB}};
  CHECK_FALSE(extract::DecodeAssetName(truncated).has_value());
}

TEST_CASE("CSV labels do not shift runtime columns or weaken validation",
          "[asset-labels]") {
  const std::array<content::ColumnSpec, 2> columns{
      {{.name = "id",
        .type = content::ColumnType::kId,
        .references = {},
        .description = {}},
       {.name = "hp",
        .minimum = 0,
        .maximum = 99,
        .references = {},
        .description = {}}}};
  const std::array<std::string_view, 1> key{"id"};
  const content::TableSpec spec{
      .name = "enemies", .description = {}, .columns = columns, .key = key};
  const auto rows = Required(content::ReadTable(
      spec, "id,display_name,hp\nwolf,\"Wolf, \"\"A\"\"\",12\n", "test.csv"));
  CHECK(rows.front().cells == std::vector<std::string>{"wolf", "12"});
  CHECK(rows.front().values.at(1) == 12);
  CHECK_FALSE(content::ReadTable(
      spec, "id,display_name,display_name,hp\nwolf,A,B,12\n", "test.csv"));
  CHECK_FALSE(
      content::ReadTable(spec, "id,display_name,hp\nwolf,A,100\n", "test.csv"));
  CHECK_FALSE(
      content::ReadTable(spec, "id,display_name,hp\nwolf,12\n", "test.csv"));
  CHECK_FALSE(
      content::ReadTable(spec, "id,display_nam,hp\nwolf,A,12\n", "test.csv"));
}

TEST_CASE(
    "JSON annotations allow only text and leave other member checks strict",
    "[asset-labels]") {
  Json value{{"display_name", "Wolf"}, {"hp", 12}};
  CHECK(content::JsonMembers(value, "enemy").Only({"hp"}));
  value["display_name"] = 7;
  CHECK_FALSE(content::JsonMembers(value, "enemy").Only({"hp"}));
  value["display_name"] = "Wolf";
  value["hpp"] = 12;
  CHECK_FALSE(content::JsonMembers(value, "enemy").Only({"hp"}));
}

TEST_CASE("Zone labels preserve every source field and are stable on repeat",
          "[asset-labels]") {
  const auto zone = Zone();
  ModelRoot root(ZoneSources(zone));
  WriteZone(root.Root(), zone);
  const auto first = Required(extract::LabelNativeAssets(root.Root()));
  CHECK(first.written == content::kPublishedZoneTables.size());
  CHECK(first.rows == 4);
  // The kind is named after its first template, read from the source zone.
  const std::string kinds(content::ZoneTablePath(content::ZoneTable::kKinds));
  CHECK(Read(root.Root(), kinds).contains(",Guildenstern (kind "));
  for (const auto table : content::kZoneTables) {
    CHECK(fs::exists(root.Root() / content::ZoneTablePath(table)) ==
          content::IsPublishedZoneTable(table));
  }
  CHECK(ReadZones(root.Root()) == std::vector{WithoutEnemies(zone)});
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
}

TEST_CASE("Zone labels made from a zone's file follow its zone id",
          "[asset-labels]") {
  ModelRoot root({});
  WriteZone(root.Root(), Zone());
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  // Version 18's caption, made from the zone's file, follows the new id.
  const std::string zones(content::ZoneTablePath(content::ZoneTable::kZones));
  const std::string labeled = Read(root.Root(), zones);
  CHECK(labeled.contains("zone.wine-cellar,Zone zone.wine-cellar,9,no,"));
  Write(root.Root(), zones,
        VS::test_support::ReplacedOnce(labeled, ",Zone zone.wine-cellar,",
                                       ",Zone zone.map.zone009,"));
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 1);
  CHECK(Read(root.Root(), zones) == labeled);
}

TEST_CASE("Refreshing labels never replaces native gameplay or custom edits",
          "[asset-labels]") {
  ModelRoot root({});
  auto zone = WithoutEnemies(Zone());
  WriteZone(root.Root(), zone);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  EditCell(root.Root(), "display_name", "Owner's name, \"quoted\"");
  EditCell(root.Root(), "music_id", "1234");
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
  CHECK(Read(root.Root(), kZonesPath).find("Owner's name") !=
        std::string::npos);
  REQUIRE(extract::LabelNativeAssets(root.Root(), true));
  const auto records =
      Required(content::ParseCsv(Read(root.Root(), kZonesPath), kZonesPath));
  CHECK(records.at(1).fields.at(1) == "Zone zone.wine-cellar");
  zone.music_id = 1234;
  CHECK(ReadZones(root.Root()) == std::vector{zone});
}

TEST_CASE("Archetype names reach model extras without changing glTF structure",
          "[asset-labels]") {
  ModelRoot root(ZoneSources(Zone()));
  WriteZone(root.Root(), Zone());
  WriteModels(root.Root());
  const Json original = ReadJson(root.Root(), kModelPath);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  auto model = ReadJson(root.Root(), kModelPath);
  auto& payload = model["asset"]["extras"]["vs"];
  CHECK(payload.at("display_name") == "Guildenstern");
  CHECK_FALSE(model.contains("display_name"));
  payload.erase("display_name");
  CHECK(model == original);
  const auto archetype = ReadJson(root.Root(), kArchetype);
  CHECK(archetype.begin().key() == "display_name");
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
}

TEST_CASE("Recipe labels use item names with the original equipment offset",
          "[asset-labels]") {
  const auto kind =
      GENERATE(content::WorkshopKind::kBlade, content::WorkshopKind::kShield);
  constexpr std::size_t kNameWidth = 24;
  constexpr std::size_t kItemCount = 512;
  constexpr std::size_t kFirstShield = 127;
  std::vector<std::byte> names(kItemCount * kNameWidth);
  names.at(kNameWidth) = std::byte{0x0A};
  names.at(kNameWidth + 1) = std::byte{0xE7};
  names.at(kFirstShield * kNameWidth) = std::byte{0x0B};
  names.at(kFirstShield * kNameWidth + 1) = std::byte{0xE7};
  ModelRoot root({{.path = "MENU/ITEMNAME.BIN", .bytes = names}});
  auto table = VS::test_support::FullWorkshopTable(kind);
  const auto id = VS::test_support::WorkshopResultId(kind, 1);
  table.pairs = {{.first = id, .second = id, .result = id}};
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  content::WorkshopTexts texts;
  for (const auto part : content::kWorkshopTableParts) {
    texts.at(static_cast<std::size_t>(part)) =
        Read(root.Root(), content::WorkshopTablePath(kind, part));
  }
  CHECK(Required(content::ParseWorkshopTables(kind, texts)) == table);
  const auto results = Required(content::ParseCsv(texts.at(0), "results"));
  CHECK(results.at(2).fields.at(1) ==
        (kind == content::WorkshopKind::kBlade ? "A" : "B"));
  const auto pairs = Required(content::ParseCsv(texts.at(1), "pairs"));
  CHECK(pairs.at(1).fields.at(1) ==
        (kind == content::WorkshopKind::kBlade ? "A + A -> A" : "B + B -> B"));
}

TEST_CASE("Native recipe captions never borrow the empty record's name",
          "[asset-labels][workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto kind = content::WorkshopKind::kBlade;
  content::WorkshopRecipeTable table;
  table.blades = {{.id = "blade.none", .legacy_id = 0, .stats = {}},
                  {.id = "blade.practice", .category = 1, .stats = {}}};
  table.pairs = {{"blade.practice", "blade.practice", "blade.practice"}};
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const auto results = Required(content::ParseCsv(
      Read(root.Root(), content::WorkshopTablePath(
                            kind, content::WorkshopTablePart::kResults)),
      "results"));
  CHECK(results.at(1).fields.at(1) == "Empty result");
  CHECK(results.at(2).fields.at(1) == "blade.practice");
  CHECK(ReadRecipe(root.Root(), kind) == table);
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).renamed == 0);
  CHECK(ReadRecipe(root.Root(), kind) == table);
}

TEST_CASE(
    "Authored workshop labels use the shared item's caption without an alias",
    "[asset-labels][workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  content::WorkshopRecipeTable table;
  table.blades = {{.id = "blade.practice", .category = 1, .stats = {}}};
  table.pairs = {{"blade.practice", "blade.practice", "blade.practice"}};
  WriteWorkshop(root.Root(), table);
  Write(root.Root(), "catalogs/items/items.csv",
        "id,legacy_id,kind,display_name,name,use_action,help,model\n"
        "blade.practice,,blade,Practice Knife,,,,\n");
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const auto pairs =
      Read(root.Root(), content::WorkshopTablePath(
                            table.kind, content::WorkshopTablePart::kPairs));
  CHECK(pairs.contains("Practice Knife + Practice Knife -> Practice Knife"));
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
}

TEST_CASE("Workshop result names label the weapon models they show",
          "[asset-labels]") {
  const auto kind =
      GENERATE(content::WorkshopKind::kBlade, content::WorkshopKind::kShield);
  constexpr std::string_view kWeaponPath = "models/weapons/siege-bow.gltf";
  ModelRoot root({RecipeNames()});
  auto table = VS::test_support::FullWorkshopTable(kind);
  WriteWorkshop(root.Root(), table);
  AddRawColumn(
      root.Root(),
      content::WorkshopTablePath(kind, content::WorkshopTablePart::kResults),
      "model", 2, "89");
  REQUIRE(extract::UpgradeWorkshopRecipeSchema(root.Root()));
  const std::string hash(64, 'a');
  const Json model{
      {"asset",
       {{"version", "2.0"},
        {"extras",
         {{"vs",
           {{"id", "model.weapon.siege-bow"}, {"source", "OBJ/59.WEP"}}}}}}}};
  Write(root.Root(), kWeaponPath, content::FormatJsonText(model) + "\n");
  content::ConversionManifest manifest;
  manifest.converters = {{std::string(content::kWepModelConverterName), 5}};
  manifest.outputs = {
      {.id = "model.weapon.siege-bow",
       .source = "OBJ/59.WEP",
       .source_sha256 = hash,
       .converter = std::string(content::kWepModelConverterName),
       .files = {std::string(kWeaponPath)},
       .dependencies = {},
       .unreferenced = false,
       .note = {},
       .alias_of = {}}};
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  CHECK(ReadJson(root.Root(), kWeaponPath)
            .at("asset")
            .at("extras")
            .at("vs")
            .at("display_name") ==
        (kind == content::WorkshopKind::kBlade ? "Knife" : "Buckler"));
}

TEST_CASE("Material rule captions name categories and replace retired ones",
          "[asset-labels]") {
  ModelRoot root({RecipeNames()});
  auto table =
      VS::test_support::FullWorkshopTable(content::WorkshopKind::kArmor);
  table.materials = {{.first_material = "material.bronze",
                      .first_category = 2,
                      .second_material = "material.iron",
                      .second_category = 5,
                      .material = "material.hagane"}};
  WriteWorkshop(root.Root(), table);
  const std::string path = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kMaterials);
  const auto caption = [&root, &path] {
    return Required(content::ParseCsv(Read(root.Root(), path), path))
        .at(1)
        .fields.at(1);
  };
  constexpr std::string_view kCaption =
      "Bronze + Iron -> Hagane (helm + glove)";
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  CHECK(caption() == kCaption);
  EditCell(root.Root(), "display_name",
           "Bronze + Iron -> Hagane (categories 2 + 5)", path);
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 1);
  CHECK(caption() == kCaption);
  EditCell(root.Root(), "display_name", "Owner's rule", path);
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
  CHECK(caption() == "Owner's rule");
  const std::string results = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kResults);
  EditCell(root.Root(), "display_name", "", results);
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
  CHECK(Required(content::ParseCsv(Read(root.Root(), results), results))
            .at(1)
            .fields.at(1)
            .empty());
}

namespace {
content::ShpModelDocument BodyPlanSourceFixture() {
  content::ShpModelDocument body;
  body.id = "model.fixture";
  body.shp.bones = {
      {.tag = 3, .limb_ids = 0xF0}, {.tag = 1, .limb_ids = 0xF1},
      {.tag = 2, .limb_ids = 2},    {.tag = 3, .limb_ids = 2},
      {.tag = 2, .limb_ids = 3},    {.tag = 0, .limb_ids = 4},
  };
  return body;
}

void CheckSourceBodyPlan(const content::BodyPlanDefinition& plan,
                         const content::ShpModelDocument& body,
                         std::span<const std::string> names) {
  std::vector<VS::Actors::BoneLabels> labels;
  for (const auto& bone : body.shp.bones) {
    labels.push_back({bone.tag, bone.limb_ids, bone.auxiliary_tag});
  }
  REQUIRE(plan.parts.size() == 6);
  for (std::size_t at = 0; at < plan.parts.size(); ++at) {
    const auto bone =
        VS::Actors::FindBoneTag(labels, static_cast<std::int32_t>(at),
                                VS::Actors::BoneTagKind::kLowLimb);
    const auto& part = plan.parts.at(at);
    CHECK(part.bone == bone.value_or(0));
    CHECK(part.order == at);
    CHECK(part.name == (bone ? names[labels.at(*bone).tag] : names.front()));
  }
}

void CheckSourceArchetypePlan(const content::DataStore& store,
                              const content::ZoneEnemyRecord& enemy,
                              std::span<const std::string> names) {
  CAPTURE(enemy.id);
  const auto archetype =
      Required(content::LoadActorArchetypeDefinition(store, enemy.archetype));
  if (!archetype->body) FAIL("Missing source body");
  const auto plan = Required(extract::ImportEnemyBodyPlan(
      "bodyplan.fixture", *archetype->body, names));
  CheckSourceBodyPlan(plan, *archetype->body, names);
}
}  // namespace

TEST_CASE(
    "Shared limb name decoding preserves labels and rejects malformed sources",
    "[asset-labels][enemy-body-import]") {
  const auto names = Required(extract::ReadLimbDisplayNames(LimbNameProgram()));
  REQUIRE(names.size() == 20);
  CHECK(names.front().empty());
  CHECK(names.at(1) == "PART1");
  CHECK(names.back() == "PART19");
  auto malformed = LimbNameProgram();
  SECTION("truncated table") { malformed.bytes.resize(0x81E20); }
  SECTION("pointer before image") { malformed.bytes.at(0x81E23) = std::byte{}; }
  SECTION("non-text label") { malformed.bytes.at(0x110) = std::byte{1}; }
  CHECK_FALSE(extract::ReadLimbDisplayNames(malformed));
}

TEST_CASE("Source body plans preserve native anchors and unlabeled parts",
          "[enemy-body-import]") {
  const auto body = BodyPlanSourceFixture();
  const std::array<std::string, 4> names{"", "HEAD", "R.ARM", "TAIL"};
  const auto plan =
      Required(extract::ImportEnemyBodyPlan("bodyplan.fixture", body, names));
  CheckSourceBodyPlan(plan, body, names);
  CHECK(plan.parts.at(0).part == "head");
  CHECK(plan.parts.at(1).part == "right-arm");
  CHECK(plan.parts.at(2).part == "right-arm-2");
  CHECK(plan.parts.at(3).part == "unlabeled");
  CHECK(plan.parts.at(3).bone == 5);
  CHECK(plan.parts.at(4).part == "unlabeled-2");
  CHECK(plan.parts.at(5).part == "unlabeled-3");
  CHECK(Required(extract::ImportEnemyBodyPlan("bodyplan.fixture", body,
                                              names)) == plan);
}

TEST_CASE("Source body plans reject missing label and skeleton bindings",
          "[enemy-body-import]") {
  auto body = BodyPlanSourceFixture();
  std::vector<std::string> names{"", "HEAD", "R.ARM", "TAIL"};
  std::string id = "bodyplan.fixture";
  SECTION("no skeleton") { body.shp.bones.clear(); }
  SECTION("no labels") { names.clear(); }
  SECTION("nonempty name zero") { names.at(0) = "Root"; }
  SECTION("unresolved name") { body.shp.bones.at(1).tag = 4; }
  SECTION("invalid plan ID") { id = "bad identity"; }
  CHECK_FALSE(extract::ImportEnemyBodyPlan(id, body, names));
}

TEST_CASE(
    "Every original enemy body plan matches native skeleton label selection",
    "[enemy-body-import][extract]") {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto root = models->parent_path().parent_path();
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(root));
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("Missing source store");
  const auto battle = Required(extract::ReadSource(root, "BATTLE/BATTLE.PRG"));
  const auto names = Required(extract::ReadLimbDisplayNames(battle));
  const auto zones = Required(extract::ReadSourceZoneTemplates(
      root, Required(content::DataStore::LoadManifest(root))));
  std::size_t enemies = 0;
  for (const auto& zone : zones) {
    for (const auto& enemy : zone.enemies) {
      CheckSourceArchetypePlan(*store, enemy, names);
      ++enemies;
    }
  }
  CHECK(zones.size() == 256);
  CHECK(enemies == 455);
}

TEST_CASE("Shared model labels retain distinct enemy aliases",
          "[asset-labels]") {
  auto zone = Zone();
  auto second = zone.enemies.front();
  second.id = "enemy.map.zone009.01";
  second.data.at(4) = std::byte{0x0A};
  second.data.at(5) = std::byte{0xE7};
  std::fill(second.data.begin() + 6, second.data.begin() + 0x1C, std::byte{});
  VS::test_support::UseReservedBytes(second.data, 1);
  zone.enemies.push_back(second);
  ModelRoot root(ZoneSources(zone));
  WriteZone(root.Root(), zone);
  WriteModels(root.Root());
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const auto model = ReadJson(root.Root(), kModelPath);
  CHECK(model.at("asset").at("extras").at("vs").at("display_name") ==
        "A / Guildenstern");
  CHECK(ReadZones(root.Root()) == std::vector{WithoutEnemies(zone)});
}

TEST_CASE("Standalone audio metadata can be labeled without a disc inventory",
          "[asset-labels]") {
  ModelRoot root({});
  REQUIRE(fs::remove(root.Root() / content::DataStore::ManifestName));
  constexpr std::string_view kIndex = "audio/streams/index.json";
  const Json index{
      {"version", 1},
      {"streams",
       Json::array({{{"id", "stream-id"}, {"source", "EFFECT/E001.P"}}})},
      {"xa", Json::array()}};
  Write(root.Root(), kIndex, content::FormatJsonText(index) + "\n");
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const auto labeled = ReadJson(root.Root(), kIndex);
  CHECK(labeled.at("display_name") == "Audio stream index");
  CHECK(labeled.at("streams").at(0).at("display_name") ==
        "Audio stream from Effect package EFFECT/E001.P");
  CHECK(Required(extract::LabelNativeAssets(root.Root())).written == 0);
}

TEST_CASE("Help atlases are labeled by their manual topic and depth",
          "[asset-labels][help-atlas]") {
  ModelRoot root({});
  const auto [topic, depth, label] =
      GENERATE(std::tuple{1U, content::ImageDepth::kIndexed8,
                          "Basic Controls manual illustration atlas (8-bit)"},
               std::tuple{14U, content::ImageDepth::kIndexed4,
                          "Read Me manual illustration atlas (4-bit)"});
  constexpr std::string_view kAtlas = "textures/ui/help/help.atlas.json";
  Write(root.Root(), kAtlas,
        content::FormatJsonText(
            Json{{"schema", content::kHelpAtlasSchema},
                 {"id", content::HelpAtlasId(topic, depth)}}) +
            "\n");
  content::ConversionManifest manifest;
  manifest.converters = {{"help-atlas-png", 3}};
  manifest.outputs = {{.id = content::HelpAtlasImageId(topic, depth),
                       .source = std::format("SMALL/HELP{:02}.HF1", topic),
                       .source_sha256 = std::string(64, 'a'),
                       .converter = "help-atlas-png",
                       .files = {std::string(kAtlas)},
                       .dependencies = {},
                       .note = {},
                       .alias_of = {}}};
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  CHECK(ReadJson(root.Root(), kAtlas).at("display_name") == label);
}

TEST_CASE(
    "Native-owned text font and import records bypass generic asset labels",
    "[asset-labels][learning-catalog]") {
  const auto schema = GENERATE("vs.strings", "vs.font", "vs.text-contributions",
                               "vs.save-text-import", "vs.bestiary-import",
                               "vs.material-import", "vs.learning-import",
                               "vs.status-import", "vs.action-category-import");
  const bool refresh = GENERATE(false, true);
  const ModelRoot root({});
  const std::string text = std::string("{\"schema\":\"") + schema +
                           "\", \"native_owner\":\"preserve my formatting\"}\n";
  Write(root.Root(), "native-owned.json", text);
  content::ConversionManifest manifest;
  manifest.converters = {{"owner-json", 1}};
  manifest.outputs = {{.id = "owner.test",
                       .source = "SLUS_010.40",
                       .source_sha256 = std::string(64, 'a'),
                       .converter = "owner-json",
                       .files = {"native-owned.json"},
                       .dependencies = {},
                       .note = {},
                       .alias_of = {}}};
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  const auto stamp = fs::last_write_time(root.Root() / "native-owned.json");
  const auto result =
      Required(extract::LabelNativeAssets(root.Root(), refresh));
  CHECK(result.written == 0);
  CHECK(Read(root.Root(), "native-owned.json") == text);
  CHECK(fs::last_write_time(root.Root() / "native-owned.json") == stamp);
}

TEST_CASE("A malformed existing annotation is refused without replacing it",
          "[asset-labels]") {
  ModelRoot root({});
  WriteModels(root.Root());
  auto model = ReadJson(root.Root(), kModelPath);
  model["asset"]["extras"]["vs"]["display_name"] = Json::array({1, 2});
  const std::string malformed = content::FormatJsonText(model) + "\n";
  Write(root.Root(), kModelPath, malformed);
  const auto labeled = extract::LabelNativeAssets(root.Root());
  REQUIRE_FALSE(labeled.has_value());
  CHECK(labeled.error().find("display_name must be a string") !=
        std::string::npos);
  CHECK(Read(root.Root(), kModelPath) == malformed);
}

TEST_CASE("Semantic recipe IDs preserve directed combinations and every byte",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto before = SmallRecipe(content::WorkshopKind::kBlade);
  WriteWorkshop(root.Root(), before);
  const auto report = Required(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(report.renamed == 3);
  CHECK(report.references == 6);
  const auto after = ReadRecipe(root.Root(), before.kind);
  CHECK(after.blades.at(1).id == "blade.knife");
  CHECK(after.blades.at(2).id == "blade.dirk");
  CHECK(after.pairs.at(0).result == "blade.knife");
  CHECK(after.pairs.at(1).result == "blade.dirk");
  CHECK(Required(extract::EncodeSydRecipes(after)) ==
        Required(extract::EncodeSydRecipes(before)));
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).written == 0);
}

TEST_CASE("Recipe migration preserves custom identities labels and stat edits",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  auto before = SmallRecipe(content::WorkshopKind::kBlade);
  before.blades.at(1).id = "blade.owner-choice";
  before.pairs.clear();
  WriteWorkshop(root.Root(), before);
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const std::string path = content::WorkshopTablePath(
      before.kind, content::WorkshopTablePart::kResults);
  EditCell(root.Root(), "display_name", "Owner's caption", path);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const auto after = ReadRecipe(root.Root(), before.kind);
  CHECK(after.blades.at(1).id == "blade.owner-choice");
  CHECK(after.blades.at(1).stats == before.blades.at(1).stats);
  CHECK(Read(root.Root(), path).find("Owner's caption") != std::string::npos);
}

TEST_CASE("Semantic ID collisions fail before any recipe file changes",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames(true)});
  const auto table = SmallRecipe(content::WorkshopKind::kBlade);
  WriteWorkshop(root.Root(), table);
  const std::string path = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kResults);
  const auto before = Read(root.Root(), path);
  const auto migrated = extract::UpgradeWorkshopAuthoring(root.Root());
  REQUIRE_FALSE(migrated.has_value());
  CHECK(migrated.error().find("collides") != std::string::npos);
  CHECK(Read(root.Root(), path) == before);
}

TEST_CASE("Legacy recipe aliases normalize without duplicating directed pairs",
          "[workshop-authoring]") {
  auto table = SmallRecipe(content::WorkshopKind::kBlade);
  table.blades.at(0).id = "blade.none";
  table.blades.at(1).id = "blade.knife";
  table.blades.at(2).id = "blade.dirk";
  const auto parsed = Required(content::ParseWorkshopTables(
      table.kind, content::FormatWorkshopTables(table)));
  CHECK(parsed.pairs.at(0).first == "blade.knife");
  CHECK(parsed.pairs.at(1).first == "blade.dirk");
  table.pairs.push_back({.first = "blade.knife",
                         .second = "blade.dirk",
                         .result = "blade.knife"});
  const auto duplicate = content::ParseWorkshopTables(
      table.kind, content::FormatWorkshopTables(table));
  REQUIRE_FALSE(duplicate.has_value());
  CHECK(duplicate.error().find("duplicate ingredients") != std::string::npos);
}

TEST_CASE("Known categories disambiguate names without numeric ID suffixes",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames(true)});
  auto table = SmallRecipe(content::WorkshopKind::kBlade);
  table.blades.at(1).category = 4;
  table.blades.at(2).category = 7;
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const auto named = ReadRecipe(root.Root(), table.kind);
  CHECK(named.blades.at(1).id == "blade.knife.axe-mace");
  CHECK(named.blades.at(2).id == "blade.knife.heavy-mace");
  CHECK(Required(extract::EncodeSydRecipes(named)) ==
        Required(extract::EncodeSydRecipes(table)));
}

TEST_CASE(
    "Unreferenced stock untitled slots move to lossless import provenance",
    "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto table = WithUntitledTail();
  WriteWorkshop(root.Root(), table);
  const auto report = Required(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(report.quarantined == 1);
  const auto named = ReadRecipe(root.Root(), table.kind);
  CHECK(named.blades.size() == 3);
  const auto imported =
      ReadJson(root.Root(), extract::WorkshopImportPath(table.kind));
  CHECK(imported.at("unused_results").at(0).at("legacy_id") == 3);
  CHECK(Required(extract::EncodeWorkshopAuthoring(root.Root(), named)) ==
        Required(extract::EncodeSydRecipes(table)));
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).written == 0);
}

TEST_CASE("Former raw record-byte columns move to import provenance",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto table = WriteRawColumns(root.Root());
  const auto report = Required(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(report.reserved == 1);
  constexpr auto kResults = content::WorkshopTablePart::kResults;
  CHECK(Read(root.Root(), content::WorkshopTablePath(table.kind, kResults))
            .find("raw.") == std::string::npos);
  CHECK(Read(root.Root(), content::WorkshopSchemaPath(table.kind, kResults)) ==
        content::FormatTableSchema(
            content::WorkshopTableSpec(table.kind, kResults)));
  const std::array reserved{
      extract::ReservedRecordByte{.legacy_id = 1, .offset = 7, .value = 171}};
  CHECK(Required(extract::EncodeWorkshopAuthoring(
            root.Root(), ReadRecipe(root.Root(), table.kind))) ==
        Required(extract::EncodeSydRecipes(table, reserved)));
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).written == 0);
}

TEST_CASE("Moved raw record bytes are version 2 import entries",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto table = WriteRawColumns(root.Root());
  const auto path = extract::WorkshopImportPath(table.kind);
  Write(root.Root(), path, R"({
    "schema":"vs.workshop-import","schema_version":2,"source":"MENU/BLADE.SYD",
    "record_bytes":16,"unused_results":[],
    "reserved_bytes":[{"legacy_id":1,"byte":7,"value":171}]
  })");
  const auto before =
      Required(extract::ReadWorkshopImport(root.Root(), table.kind));
  const std::vector<extract::ReservedRecordByte> expected{{1, 7, 171}};
  CHECK(before.reserved_bytes == expected);
  const auto upgraded =
      Required(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(upgraded.reserved == 0);
  const auto imported = ReadJson(root.Root(), path);
  CHECK(imported.at("schema_version") == 3);
  REQUIRE(imported.at("reserved_bytes").size() == 1);
  CHECK(Required(extract::EncodeWorkshopAuthoring(
            root.Root(), ReadRecipe(root.Root(), table.kind))) ==
        Required(extract::EncodeSydRecipes(table, expected)));
}

TEST_CASE("Moved raw record bytes are version 3 import entries",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto table = WriteRawColumns(root.Root());
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const auto imported =
      ReadJson(root.Root(), extract::WorkshopImportPath(table.kind));
  CHECK(imported.at("schema_version") == 3);
  REQUIRE(imported.at("reserved_bytes").size() == 1);
  const auto& entry = imported.at("reserved_bytes").at(0);
  CHECK(entry.at("legacy_id") == 1);
  CHECK(entry.at("byte") == 7);
  CHECK(entry.at("value") == 171);
}

TEST_CASE(
    "Existing workshop provenance cannot be replaced by a conflicting model",
    "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto kind = content::WorkshopKind::kBlade;
  WriteWorkshop(root.Root(), SmallRecipe(kind));
  const auto file =
      content::WorkshopTablePath(kind, content::WorkshopTablePart::kResults);
  AddRawColumn(root.Root(), file, "model", 2, "10");
  REQUIRE(extract::UpgradeWorkshopRecipeSchema(root.Root()));
  const auto original = Read(root.Root(), extract::WorkshopImportPath(kind));
  AddRawColumn(root.Root(), file, "model", 2, "11");
  const auto edit = Read(root.Root(), file);
  const auto refused = extract::UpgradeWorkshopAuthoring(root.Root());
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("differs from the import file"));
  CHECK(Read(root.Root(), file) == edit);
  CHECK(Read(root.Root(), extract::WorkshopImportPath(kind)) == original);
}

TEST_CASE("Version 1 recipe imports upgrade without losing records",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto table = WithUntitledTail();
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const std::string path = extract::WorkshopImportPath(table.kind);
  auto version1 = ReadJson(root.Root(), path);
  version1["schema_version"] = 1;
  auto with_reserved = version1;
  version1.erase("reserved_bytes");
  Write(root.Root(), path, content::FormatJsonText(with_reserved) + "\n");
  const auto refused = extract::UpgradeWorkshopAuthoring(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("reserved_bytes needs schema_version 2") !=
        std::string::npos);
  Write(root.Root(), path, content::FormatJsonText(version1) + "\n");
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).written == 1);
  const auto upgraded = ReadJson(root.Root(), path);
  CHECK(upgraded.at("schema_version") == 3);
  CHECK(upgraded.at("unused_results") == version1.at("unused_results"));
  CHECK(Required(extract::EncodeWorkshopAuthoring(
            root.Root(), ReadRecipe(root.Root(), table.kind))) ==
        Required(extract::EncodeSydRecipes(table)));
}

TEST_CASE("Edited or referenced untitled records require an explicit identity",
          "[workshop-authoring]") {
  const bool referenced = GENERATE(false, true);
  ModelRoot root({RecipeNames()});
  auto table = WithUntitledTail();
  if (referenced) {
    table.pairs.push_back(
        {.first = "blade-001", .second = "blade-001", .result = "blade-003"});
  } else {
    table.blades.back().stats.strength = 1;
  }
  WriteWorkshop(root.Root(), table);
  const auto refused = extract::UpgradeWorkshopAuthoring(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("needs an explicit semantic id") !=
        std::string::npos);
  CHECK_FALSE(
      fs::exists(root.Root() / extract::WorkshopImportPath(table.kind)));
  table.blades.back().id = "blade.experimental";
  if (referenced) table.pairs.back().result = "blade.experimental";
  WriteWorkshop(root.Root(), table);
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).quarantined ==
        0);
}

TEST_CASE("Shared shield identities cannot hide divergent armor-table copies",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  const auto shield = SmallRecipe(content::WorkshopKind::kShield);
  auto armor = SmallRecipe(content::WorkshopKind::kArmor);
  armor.pieces.at(1).stats.strength = 1;
  WriteWorkshop(root.Root(), shield);
  WriteWorkshop(root.Root(), armor);
  const auto refused = extract::UpgradeWorkshopAuthoring(root.Root());
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().find("differs between recipe tables") !=
        std::string::npos);
  armor.pieces.at(1).id = "shield.buckler.strong";
  WriteWorkshop(root.Root(), armor);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(ReadRecipe(root.Root(), shield.kind).pieces.at(1).id ==
        "shield.buckler");
  CHECK(ReadRecipe(root.Root(), armor.kind).pieces.at(1).id ==
        "shield.buckler.strong");
}

TEST_CASE("Shield-only recipe fields stay exact when armor shares the identity",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  auto shield = SmallRecipe(content::WorkshopKind::kShield);
  const auto armor = SmallRecipe(content::WorkshopKind::kArmor);
  shield.pieces.at(1).gem_slots = 3;
  WriteWorkshop(root.Root(), shield);
  WriteWorkshop(root.Root(), armor);
  constexpr auto kResults = content::WorkshopTablePart::kResults;
  AddRawColumn(root.Root(), content::WorkshopTablePath(shield.kind, kResults),
               "model", 2, "7");
  AddRawColumn(root.Root(), content::WorkshopTablePath(armor.kind, kResults),
               "model", 2, "18");
  AddRawColumn(root.Root(), content::WorkshopTablePath(armor.kind, kResults),
               "gem_slots", 2, "2");
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const auto named_shield = ReadRecipe(root.Root(), shield.kind);
  const auto named_armor = ReadRecipe(root.Root(), armor.kind);
  CHECK(named_shield.pieces.at(1).id == named_armor.pieces.at(1).id);
  const std::array shield_bytes{extract::ReservedRecordByte{1, 1, 7}};
  const std::array armor_bytes{extract::ReservedRecordByte{1, 1, 18},
                               extract::ReservedRecordByte{1, 3, 2}};
  CHECK(named_shield.pieces.at(1).gem_slots == 3);
  CHECK(Required(extract::EncodeWorkshopAuthoring(root.Root(), named_shield)) ==
        Required(extract::EncodeSydRecipes(shield, shield_bytes)));
  CHECK(Required(extract::EncodeWorkshopAuthoring(root.Root(), named_armor)) ==
        Required(extract::EncodeSydRecipes(armor, armor_bytes)));
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).written == 0);
}

TEST_CASE("Incremental recipe conversion keeps authored IDs and import records",
          "[workshop-authoring]") {
  constexpr std::size_t kNameWidth = 24;
  auto names = RecipeNames();
  auto table =
      VS::test_support::FullWorkshopTable(content::WorkshopKind::kBlade);
  for (auto& blade : table.blades) {
    if (!blade.legacy_id) FAIL("missing blade import alias");
    blade.id = "blade.fixture-" + std::to_string(*blade.legacy_id);
  }
  auto placeholder = WithUntitledTail().blades.back();
  const auto last = static_cast<std::uint32_t>(table.blades.size() - 1);
  placeholder.legacy_id = last;
  placeholder.id =
      content::LegacyWorkshopResultId(content::LayoutOf(table.kind), last);
  table.blades.back() = placeholder;
  std::ranges::copy(std::span(names.bytes).subspan(3 * kNameWidth, kNameWidth),
                    std::span(names.bytes).subspan(last * kNameWidth).begin());
  const extract::SourceFile source{
      .path = "MENU/BLADE.SYD",
      .bytes = Required(extract::EncodeSydRecipes(table))};
  ModelRoot root({names, source});
  WriteWorkshop(root.Root(), table);
  const auto converted = Required(extract::ConvertSydRecipes(source));
  content::ConversionManifest manifest;
  manifest.converters[std::string(content::kSydRecipeConverterName)] =
      content::kSydRecipeConverterVersion;
  manifest.outputs.push_back(converted.output);
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
  CHECK(Required(extract::UpgradeWorkshopAuthoring(root.Root())).quarantined ==
        1);
  auto authored = ReadRecipe(root.Root(), table.kind);
  authored.blades.at(1).stats.strength = 42;
  WriteWorkshop(root.Root(), authored);
  CHECK(Required(extract::ConvertDiscTables(root.Root(), false)).unchanged ==
        1);
  CHECK(ReadRecipe(root.Root(), table.kind).blades.at(1).stats.strength == 42);
  REQUIRE(fs::remove(root.Root() / extract::WorkshopImportPath(table.kind)));
  CHECK_FALSE(extract::ConvertDiscTables(root.Root(), false));
}

TEST_CASE(
    "Named recipe domains preserve legacy values and reject invalid names",
    "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  auto table = SmallRecipe(content::WorkshopKind::kBlade);
  table.blades.at(1).category = 1;
  table.blades.at(1).damage_type = 2;
  table.blades.at(1).cost_type = 2;
  table.blades.at(1).cost = 3;
  table.blades.at(1).attack_shape = 4;
  table.materials = {{.first_material = "material.bronze",
                      .first_category = 1,
                      .second_material = "material.iron",
                      .second_category = 2,
                      .material = "material.hagane"}};
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  const auto result_path = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kResults);
  const auto material_path = content::WorkshopTablePath(
      table.kind, content::WorkshopTablePart::kMaterials);
  CHECK(Read(root.Root(), result_path).find("dagger,edged,risk") !=
        std::string::npos);
  CHECK(Read(root.Root(), result_path).find(",cone,0") != std::string::npos);
  CHECK(
      Read(root.Root(), material_path)
          .find("material.bronze,dagger,material.iron,sword,material.hagane") !=
      std::string::npos);
  CHECK(Required(
            extract::EncodeSydRecipes(ReadRecipe(root.Root(), table.kind))) ==
        Required(extract::EncodeSydRecipes(table)));
  EditCell(root.Root(), "cost_type", "mana", result_path);
  CHECK_FALSE(extract::UpgradeWorkshopAuthoring(root.Root()));
}

TEST_CASE("Armor recipe categories are authored by name",
          "[workshop-authoring]") {
  ModelRoot root({RecipeNames()});
  auto table = SmallRecipe(content::WorkshopKind::kArmor);
  table.materials = {{.first_material = "material.bronze",
                      .first_category = 2,
                      .second_material = "material.iron",
                      .second_category = 5,
                      .material = "material.hagane"}};
  WriteWorkshop(root.Root(), table);
  REQUIRE(extract::UpgradeWorkshopAuthoring(root.Root()));
  CHECK(Read(root.Root(), content::WorkshopTablePath(
                              table.kind, content::WorkshopTablePart::kResults))
            .find(",shield,") != std::string::npos);
  CHECK(
      Read(root.Root(), content::WorkshopTablePath(
                            table.kind, content::WorkshopTablePart::kMaterials))
          .find("material.bronze,helm,material.iron,glove,material.hagane") !=
      std::string::npos);
  CHECK(Required(
            extract::EncodeSydRecipes(ReadRecipe(root.Root(), table.kind))) ==
        Required(extract::EncodeSydRecipes(table)));
}

TEST_CASE("Material identity upgrades reject duplicate resolved rules",
          "[workshop-authoring]") {
  const auto kind = content::WorkshopKind::kShield;
  auto table = SmallRecipe(kind);
  table.materials = {{.first_material = "material.bronze",
                      .first_category = 0,
                      .second_material = "material.iron",
                      .second_category = 0,
                      .material = "material.hagane"}};
  auto texts = content::FormatWorkshopTables(table);
  ModelRoot root({RecipeNames()});
  WriteWorkshop(root.Root(), table);
  texts.at(2) += "3,iron,hagane\n";
  Write(
      root.Root(),
      content::WorkshopTablePath(kind, content::WorkshopTablePart::kMaterials),
      texts.at(2));
  const auto duplicate = extract::UpgradeWorkshopRecipeSchema(root.Root());
  REQUIRE_FALSE(duplicate.has_value());
  CHECK(duplicate.error().find("repeats the key") != std::string::npos);
}
