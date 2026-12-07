#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/Ai/ActorSettings.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ZndFile.hpp"
#include "Extract/EnemySource.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::LittleWord;
using VS::test_support::ReadModel;

// Measured on the configured disc (ASSET_PIPELINE.md §6.9).
constexpr std::size_t kExtractedZoneCount = 256;
constexpr std::size_t kExtractedEnemyCount = 455;
constexpr std::size_t kExtractedRoomCount = 512;
constexpr std::size_t kExtractedEmptyRoomSlots = 421;
constexpr std::size_t kExtractedTexturedZones = 76;
constexpr std::size_t kExtractedTextureCount = 782;
// Header words: each section's offset and size, the music id, the reserved
// word.
constexpr std::size_t kEnemiesOffsetAt = 0x08;
constexpr std::size_t kReservedAt = 0x1C;

// Two rooms (the second slot empty), two enemies whose templates are filled
// with their index + 1, and a texture table of two payloads.
content::ZndFile SampleZone() {
  content::ZndFile zone;
  zone.music_id = 54;
  zone.rooms = {{.sector = 2947, .bytes = 61440}, {.sector = 0, .bytes = 0}};
  for (std::size_t index = 0; index < 2; ++index) {
    content::ZndEnemy enemy;
    enemy.zud = {.sector = static_cast<std::int32_t>(3464 + index),
                 .bytes = 2048};
    enemy.data.fill(static_cast<std::byte>(index + 1));
    zone.enemies.push_back(enemy);
  }
  zone.textures =
      std::vector<Bytes>{Bytes(8, std::byte{0x10}), Bytes(4, std::byte{0x20})};
  return zone;
}

Bytes Encoded(const content::ZndFile& zone) {
  return VS::test_support::Required(content::EncodeZndFile(zone));
}

void PutWord(Bytes& bytes, std::size_t at, std::uint32_t word) {
  for (std::size_t index = 0; index < 4; ++index) {
    bytes.at(at + index) = static_cast<std::byte>(word >> (8U * index));
  }
}

// A zone file with these sections, its header pointing at each in turn.
Bytes Packed(std::span<const std::byte> rooms,
             std::span<const std::byte> enemies,
             std::span<const std::byte> textures) {
  Bytes bytes(content::kZndHeaderBytes);
  std::size_t at = bytes.size();
  std::size_t word = 0;
  for (const auto section : {rooms, enemies, textures}) {
    PutWord(bytes, word, static_cast<std::uint32_t>(at));
    PutWord(bytes, word + 4, static_cast<std::uint32_t>(section.size()));
    bytes.insert(bytes.end(), section.begin(), section.end());
    at += section.size();
    word += 8;
  }
  return bytes;
}

constexpr std::array<std::byte, 4> kNoEnemies{};
constexpr std::array<std::byte, content::kZndEmptyTexturesBytes> kNoTextures{};

content::ZndFile CheckedZone(const fs::path& path) {
  CAPTURE(path.filename().string());
  const Bytes bytes = ReadModel(path);
  const auto zone = content::DecodeZndFile(bytes);
  INFO(ErrorOf(zone));
  REQUIRE(zone.has_value());
  CHECK(Encoded(*zone) == bytes);
  return *zone;
}

struct ZoneCounts {
  std::size_t zones = 0;
  std::size_t enemies = 0;
  std::size_t rooms = 0;
  std::size_t empty_rooms = 0;
  std::size_t textured = 0;
  std::size_t textures = 0;

  void Add(const content::ZndFile& zone) {
    ++zones;
    enemies += zone.enemies.size();
    for (const content::ZndFileEntry& room : zone.rooms) {
      const bool empty = room.sector == 0 && room.bytes == 0;
      ++(empty ? empty_rooms : rooms);
    }
    if (zone.textures) {
      ++textured;
      textures += zone.textures->size();
    }
  }
};

}  // namespace

TEST_CASE("ZND provenance offsets locate exact original templates",
          "[enemy-definition-import][znd]") {
  auto zone = SampleZone();
  zone.rooms.resize(7);
  const auto bytes = Encoded(zone);
  const auto decoded =
      VS::test_support::Required(content::DecodeZndFile(bytes));
  for (std::size_t index = 0; index < decoded.enemies.size(); ++index) {
    const auto offset =
        VS::test_support::Required(content::ZndTemplateOffset(decoded, index));
    CHECK(std::ranges::equal(
        std::span(bytes).subspan(offset, content::kZndTemplateBytes),
        decoded.enemies.at(index).data));
  }
  CHECK_FALSE(content::ZndTemplateOffset(decoded, decoded.enemies.size()));
  CHECK_FALSE(content::ZndTemplateOffset({}, 0));
}

TEST_CASE("ZND files round-trip their rooms, enemies and texture table",
          "[content-tables][znd]") {
  const content::ZndFile zone = SampleZone();
  const Bytes bytes = Encoded(zone);
  constexpr std::size_t kRooms = 2 * content::kZndFileEntryBytes;
  constexpr std::size_t kEnemies =
      4 + (2 * (content::kZndFileEntryBytes + content::kZndTemplateBytes));
  // Four table sizes, the count, and each payload after its size.
  constexpr std::size_t kTextures = 16 + 4 + (4 + 8) + (4 + 4);
  REQUIRE(bytes.size() ==
          content::kZndHeaderBytes + kRooms + kEnemies + kTextures);
  const std::vector<std::uint32_t> header{0x20,
                                          kRooms,
                                          0x20 + kRooms,
                                          kEnemies,
                                          0x20 + kRooms + kEnemies,
                                          kTextures,
                                          54,
                                          0};
  for (std::size_t word = 0; word < header.size(); ++word) {
    CAPTURE(word);
    CHECK(LittleWord(bytes, 4 * word) == header.at(word));
  }
  const std::size_t textures_at = 0x20 + kRooms + kEnemies;
  CHECK(LittleWord(bytes, textures_at) == kTextures - 16);
  CHECK(LittleWord(bytes, textures_at + 16) == 2);
  CHECK(content::DecodeZndFile(bytes) == zone);
}

TEST_CASE("ZND files preserve empty sections and empty texture tables",
          "[content-tables][znd]") {
  // A zone with nothing is its header, a zero count and the empty texture
  // section: 68 bytes, as ZONE207 on the disc.
  const content::ZndFile empty;
  const Bytes header_only = Encoded(empty);
  CHECK(header_only.size() == 68);
  CHECK(header_only == Packed({}, kNoEnemies, kNoTextures));
  CHECK(content::DecodeZndFile(header_only) == empty);
  // An empty table is a table, not the empty section.
  content::ZndFile no_tims;
  no_tims.textures.emplace();
  CHECK(content::DecodeZndFile(Encoded(no_tims)) == no_tims);
}

TEST_CASE("ZND decoding names the bytes it rejects", "[content-tables][znd]") {
  struct Refused {
    Bytes bytes;
    std::string_view error;
  };
  const Bytes bytes = Encoded(SampleZone());
  const std::size_t textures_at = LittleWord(bytes, 0x10);
  Bytes short_header(bytes.begin(), bytes.begin() + 31);
  Bytes reserved = bytes;
  reserved.at(kReservedAt) = std::byte{1};
  Bytes trailing = bytes;
  trailing.push_back(std::byte{0});
  Bytes gap = bytes;
  PutWord(gap, kEnemiesOffsetAt, LittleWord(bytes, kEnemiesOffsetAt) + 4);
  Bytes second_table = bytes;
  PutWord(second_table, textures_at + 4, 1);
  Bytes table_size = bytes;
  PutWord(table_size, textures_at, LittleWord(bytes, textures_at) - 1);
  Bytes overrun = bytes;
  PutWord(overrun, textures_at + 16 + 4 + 12, 5);
  Bytes untextured = Packed({}, kNoEnemies, kNoTextures);
  untextured.back() = std::byte{1};
  Bytes long_empty(kNoTextures.begin(), kNoTextures.end());
  long_empty.push_back(std::byte{0});
  Bytes miscounted = Packed({}, kNoEnemies, kNoTextures);
  PutWord(miscounted, content::kZndHeaderBytes, 1);
  const std::vector<Refused> refusals{
      {short_header, "31 bytes are too short for the 32-byte header"},
      {reserved, "the reserved header word is 0x1, not 0"},
      {trailing, "1 bytes follow the texture section"},
      {gap,
       "the enemy section starts at 0x34, not 0x30 where the one before it "
       "ends"},
      {Packed(Bytes(7), kNoEnemies, kNoTextures),
       "the room table's 7 bytes are not whole 8-byte entries"},
      {miscounted, "the enemy section's 4 bytes do not hold its 1 enemies"},
      {second_table, "texture table 1 is not empty; only the first is read"},
      {table_size,
       "the texture table's size 23 does not fill the 24 bytes after the "
       "table sizes"},
      {overrun, "texture 1's 5 bytes run past the texture table"},
      {untextured, "a texture section without a table holds nonzero bytes"},
      {Packed({}, kNoEnemies, long_empty),
       "a texture section without a table is 33 bytes, not 32"},
  };
  for (const Refused& refused : refusals) {
    CAPTURE(refused.error);
    CHECK(ErrorOf(content::DecodeZndFile(refused.bytes)) == refused.error);
  }
}

TEST_CASE("Extracted ZND files decode and rebuild their exact bytes",
          "[content-tables][znd][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  ZoneCounts counts;
  for (const auto& entry :
       fs::directory_iterator(models->parent_path() / "MAP")) {
    if (entry.path().extension() != fs::path(content::kZndExtension)) {
      continue;
    }
    counts.Add(CheckedZone(entry.path()));
  }
  CHECK(counts.zones == kExtractedZoneCount);
  CHECK(counts.enemies == kExtractedEnemyCount);
  CHECK(counts.rooms == kExtractedRoomCount);
  CHECK(counts.empty_rooms == kExtractedEmptyRoomSlots);
  CHECK(counts.textured == kExtractedTexturedZones);
  CHECK(counts.textures == kExtractedTextureCount);
}

VS::Extract::SourceFile AiSourceFixture() {
  VS::Extract::SourceFile source{.path = "BATTLE/BATTLE.PRG",
                                 .bytes = Bytes(0x88FDC)};
  for (std::size_t index = 0; index < 8; ++index) {
    PutWord(source.bytes, 0x141C + index * 4,
            static_cast<std::uint32_t>(0x10000 * (index + 1)));
    PutWord(source.bytes, 0x143C + index * 6,
            static_cast<std::uint32_t>((400 + index * 7) << 16U) |
                static_cast<std::uint32_t>(100 + index));
    source.bytes[0x1440 + index * 6] =
        static_cast<std::byte>(0xE0U | (index + 1));
    source.bytes[0x1441 + index * 6] = std::byte{0xAA};
  }
  for (std::size_t index = 0; index < 4; ++index) {
    PutWord(source.bytes, 0x88FB8 + index * 4,
            0xFFFF0000U | static_cast<std::uint32_t>(60 + index * 61));
    PutWord(source.bytes, 0x88FC8 + index * 4,
            0xFFFF0000U | static_cast<std::uint32_t>(128 + index * 32));
    source.bytes[0x88FD8 + index] = static_cast<std::byte>(index * 9);
    source.bytes[0x1418 + index] = static_cast<std::byte>(index + 1);
  }
  return source;
}

VS::Battle::Ai::ActorAiSettingsTables SourceSettingsTables(const Bytes& bytes) {
  if (bytes.size() < 0x88FDC) FAIL("missing source AI tables");
  VS::Battle::Ai::ActorAiSettingsTables tables;
  for (std::size_t index = 0; index < tables.wander_presets.size(); ++index) {
    const auto periods = LittleWord(bytes, 0x143C + index * 6);
    tables.wander_presets[index] = {
        .move_period = static_cast<std::uint16_t>(periods),
        .rest_period = static_cast<std::uint16_t>(periods >> 16U),
        .rate = std::to_integer<std::uint8_t>(bytes[0x1440 + index * 6])};
    tables.perception_ranges_squared[index] =
        LittleWord(bytes, 0x141C + index * 4);
  }
  for (std::size_t index = 0; index < tables.view_angles.size(); ++index) {
    tables.view_angles[index] =
        static_cast<std::uint16_t>(LittleWord(bytes, 0x88FB8 + index * 4));
    tables.step_heights[index] =
        static_cast<std::uint16_t>(LittleWord(bytes, 0x88FC8 + index * 4));
    tables.facing_delay_scales[index] =
        std::to_integer<std::uint8_t>(bytes[0x88FD8 + index]);
    tables.terrain_reject_masks[index] =
        std::to_integer<std::uint8_t>(bytes[0x1418 + index]);
  }
  return tables;
}

content::EnemyAiParameters NativeParameters(
    const VS::Battle::Ai::ActorAiSettings& state) {
  if (!state.terrain_reject_mask) FAIL("missing native terrain policy");
  return {.facing_turn_scale = state.facing_delay / 8U,
          .wander_move_period = state.wander.move_period,
          .wander_rest_period = state.wander.rest_period,
          .wander_restart_exponent = state.wander.rate & 31U,
          .step_height = state.step_height,
          .tile_step_limit = state.tile_step_limit,
          .view_angle = state.view_angle,
          .perception_range_squared = state.far_distance_squared,
          .relation_category = state.relation_category,
          .flee_rule = state.settings_bits28,
          .avoided_trap_marks = *state.terrain_reject_mask,
          .approaches_target_point = state.settings_bit7,
          .walks_to_waypoints = state.action_movement_mask != 0,
          .chases_lost_target = state.settings_bit13,
          .area_lock = state.area_lock,
          .ignores_line_of_sight = state.settings_bit15,
          .decays_hostility = state.settings_bit23,
          .shares_ally_hostility = state.settings_bit24,
          .hostile_on_harm = state.settings_bit25,
          .hostile_on_unprovoked_harm = state.settings_bit26,
          .can_ally_with_ashley = state.settings_bit27,
          .orbiting_boss = state.orbiting_boss};
}

void CheckAiImport(const VS::Extract::SourceFile& battle,
                   const VS::Battle::Ai::ActorAiSettingsTables& tables,
                   std::uint32_t settings, std::uint16_t kind) {
  CAPTURE(settings, kind);
  const auto parameters =
      VS::Extract::ImportEnemyAiParameters(battle, settings, kind);
  if (!parameters) FAIL(parameters.error());
  VS::Battle::Ai::ActorAiSettingsSource source{
      .settings = settings,
      .sub_type = kind,
      .collision_radius = 128,
      .room_waypoints =
          std::array<std::uint16_t, VS::Battle::Ai::kRoomWaypointCount>{
              0x8000}};
  const auto applied = VS::Battle::Ai::ApplyActorAiSettings(source, tables);
  CHECK(*parameters == NativeParameters(applied));
}

TEST_CASE("Enemy AI import agrees with native settings for every selector bit",
          "[enemy-ai-import]") {
  const auto kind = GENERATE(std::uint16_t{0xAB}, std::uint16_t{0xAC},
                             std::uint16_t{0xAD}, std::uint16_t{0xAE});
  const auto battle = AiSourceFixture();
  const auto tables = SourceSettingsTables(battle.bytes);
  CheckAiImport(battle, tables, 0, kind);
  CheckAiImport(battle, tables, 0xFFFFFFFFU, kind);
  for (unsigned bit = 0; bit < 32; ++bit) {
    const auto settings = std::uint32_t{1} << bit;
    CheckAiImport(battle, tables, settings, kind);
    CheckAiImport(battle, tables, ~settings, kind);
  }
}

TEST_CASE("Enemy AI import refuses truncated module tables",
          "[enemy-ai-import]") {
  const auto size = GENERATE(0U, 0x146CU, 0x88FDBU);
  auto battle = AiSourceFixture();
  battle.bytes.resize(size);
  const auto result = VS::Extract::ImportEnemyAiParameters(battle, 0, 0);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().contains("BATTLE/BATTLE.PRG"));
  CHECK(result.error().contains("too short"));
}

TEST_CASE("Every original zone enemy imports its actual native AI parameters",
          "[enemy-ai-import][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const VS::Extract::SourceFile battle{
      .path = "BATTLE/BATTLE.PRG",
      .bytes = ReadModel(models->parent_path() / "BATTLE" / "BATTLE.PRG")};
  const auto tables = SourceSettingsTables(battle.bytes);
  std::size_t zones = 0;
  std::size_t enemies = 0;
  for (const auto& entry :
       fs::directory_iterator(models->parent_path() / "MAP")) {
    if (entry.path().extension() != fs::path(content::kZndExtension)) continue;
    CAPTURE(entry.path().filename().string());
    const auto zone = VS::test_support::Required(
        content::DecodeZndFile(ReadModel(entry.path())));
    ++zones;
    for (const auto& enemy : zone.enemies) {
      ++enemies;
      CheckAiImport(battle, tables, LittleWord(enemy.data, 0x2C),
                    static_cast<std::uint16_t>(LittleWord(enemy.data, 0)));
    }
  }
  CHECK(zones == kExtractedZoneCount);
  CHECK(enemies == kExtractedEnemyCount);
}

TEST_CASE("Enemy actor import preserves template identity and bare policy",
          "[enemy-actor-import]") {
  const auto model =
      GENERATE(std::uint8_t{0}, std::uint8_t{0x7F}, std::uint8_t{0xFF});
  VS::Extract::SourceFile executable{.path = "SLUS_010.40",
                                     .bytes = Bytes(0x40788)};
  // Bare actors skip the secondary request even when the allocation flag
  // selects a secondary-shaped compatibility record.
  executable.bytes[0x40688 + 0x7F] = std::byte{1};
  const auto imported =
      VS::test_support::Required(VS::Extract::ImportEnemyActorBinding(
          {.path = "BATTLE/BATTLE.PRG", .bytes = {}}, executable, {}, model));
  CHECK(imported.actor.legacy_model_id == model);
  CHECK(imported.actor.model_less == (model == 0x7F));
  CHECK_FALSE(imported.actor.secondary_body.has_value());
  CHECK_FALSE(imported.secondary_source.has_value());
}

TEST_CASE("Enemy actor import refuses missing policy and required model tables",
          "[enemy-actor-import]") {
  auto battle = AiSourceFixture();
  VS::Extract::SourceFile executable{.path = "SLUS_010.40",
                                     .bytes = Bytes(0x40788)};
  SECTION("incomplete executable policy") {
    executable.bytes.pop_back();
    const auto result =
        VS::Extract::ImportEnemyActorBinding(battle, executable, {}, 3);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().contains("SLUS_010.40"));
  }
  SECTION("incomplete required SHP tables") {
    executable.bytes[0x40688 + 3] = std::byte{1};
    battle.bytes.resize(0x80160);
    const auto result =
        VS::Extract::ImportEnemyActorBinding(battle, executable, {}, 3);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().contains("BATTLE/BATTLE.PRG"));
  }
  SECTION("empty source model and empty explicit model-zero substitute") {
    executable.bytes[0x40688 + 3] = std::byte{1};
    const auto result =
        VS::Extract::ImportEnemyActorBinding(battle, executable, {}, 3);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().contains("no SHP source read"));
  }
}

TEST_CASE("Enemy actor import requires the actual SHP source range",
          "[enemy-actor-import]") {
  const auto mismatch = GENERATE(0, 1, 2, 3);
  auto battle = AiSourceFixture();
  VS::Extract::SourceFile executable{.path = "SLUS_010.40",
                                     .bytes = Bytes(0x40788)};
  executable.bytes[0x40688 + 3] = std::byte{1};
  battle.bytes[0x80060 + 4] = std::byte{2};
  PutWord(battle.bytes, 0x7FE60 + 4 * 2, 7);
  content::DataStore::Entry file{
      .path = "OBJ/A4.SHP", .lba = 95007, .size = 4096, .form = "raw"};
  if (mismatch == 0) ++file.lba;
  if (mismatch == 1) file.size = 2048;
  if (mismatch == 2) file.path = "OBJ/A4.WEP";
  if (mismatch == 3) file.form = "gltf";
  const auto result = VS::Extract::ImportEnemyActorBinding(
      battle, executable, std::span{&file, 1}, 3);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().contains("no extracted .SHP file's read"));
}
