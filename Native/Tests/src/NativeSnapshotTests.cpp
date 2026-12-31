#include <algorithm>
#include <bit>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Items/InventoryModel.hpp"
#include "Save/NativeSnapshot.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "nlohmann/json.hpp"

namespace {
namespace Save = VS::Game::Save;
namespace Content = VS::Content;
using Json = nlohmann::json;

class SaveCatalogRoot : public VS::test_support::ScratchDataRoot {
 public:
  SaveCatalogRoot() : ScratchDataRoot("test-native-snapshot-catalog") {
    Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
    Content::ConversionManifest manifest;
    VS::test_support::AddItemCatalog(Root(), VS::test_support::AllItemRows(),
                                     manifest);
    VS::test_support::AddActionCategoryCatalog(
        Root(), VS::test_support::OriginalActionCategories(), manifest);
    auto actions = VS::test_support::SyntheticActions().definitions;
    VS::Content::ActionRule native;
    native.id = "action.native-save";
    native.name = "Native save action";
    actions.native_actions.push_back(std::move(native));
    VS::test_support::AddActionCatalog(Root(), actions, manifest);
    const auto written = VS::Extract::WriteConversionManifest(Root(), manifest);
    if (!written) FAIL(written.error());
    Open();
  }
};

void SetSettings(Save::Snapshot& state) {
  state.settings.mode_flags = 8;
  state.settings.container_empty = 1;
  state.settings.ability_timing_display = 1;
  state.settings.armor_stat_change = 1;
  state.settings.simple_map = 3;
  state.settings.mono_sound = 1;
  state.settings.mapped_chain_abilities[3] = static_cast<char>(255);
  state.settings.slot_state = 0xFEDCBA98u;
  state.settings.key = 0xFFFFFFFFu;
  state.settings.cumulative_save_count = 9999;
  state.settings.current_game_save_count = 9998;
  state.settings.save_file_generation = 0x80000000u;
}

void SetAshley(Save::Snapshot& state) {
  state.ashley.current_hp = 250;
  state.ashley.max_hp = 999;
  state.ashley.current_mp = 20;
  state.ashley.max_mp = 50;
  state.ashley.risk = 99;
  state.ashley.statuses = std::bit_cast<std::int32_t>(0x80000001u);
  state.ashley.status_timers[7] = 255;
  state.ashley.limbs[5].hp = 120;
  state.ashley.limbs[5].max_hp = 200;
  state.ashley.limbs[5].affinities[7] = 65535;
  state.ashley.camera_pitch = -384;
  state.ashley.camera_distance = 1536;
}

VS::Items::BladeItem SampleBlade() {
  VS::Items::BladeItem blade;
  blade.definition = "blade.item-14";
  blade.model = 14;
  blade.category = 2;
  blade.durability = {.dp = 900, .max_dp = 1000, .pp = 10, .max_pp = 100};
  blade.attributes = {.strength = -128, .intelligence = 0, .agility = 127};
  blade.cost = 3;
  // Saturated damage/cost bits and nonzero source bits must round-trip.
  blade.damage_type = 3;
  blade.cost_type = 7;
  blade.source_flags = 5;
  blade.recovery_delay = 0xBEEF;
  blade.range.SetAttackShape(std::numeric_limits<std::uint8_t>::max());
  blade.range.SetAttackShapeAngle(std::numeric_limits<std::uint8_t>::max());
  blade.classes[7] = -128;
  blade.affinities[7] = 127;
  blade.material = "material.damascus";
  return blade;
}

VS::Items::ArmorItem SampleArmor(std::string definition) {
  VS::Items::ArmorItem armor;
  armor.definition = std::move(definition);
  armor.category = 1;
  armor.durability = {.dp = 65535, .max_dp = 65535, .pp = 0, .max_pp = 0};
  armor.gem_capacity = 3;
  armor.material = "material.iron";
  return armor;
}

void SetEquipment(Save::Snapshot& state) {
  auto& inventory = state.inventory;
  inventory.blades.push_back({15, SampleBlade()});
  VS::Items::GripItem grip;
  grip.definition = "grip.item-96";
  grip.category = 1;
  grip.gem_capacity = 3;
  inventory.grips.push_back({15, grip});
  VS::Items::GemItem gem;
  gem.definition = "gem.item-282";
  gem.effects = 1;
  inventory.gems.push_back({46, gem});
  inventory.gems.push_back({47, gem});
  VS::Items::WeaponItem weapon;
  weapon.blade = 15;
  weapon.grip = 15;
  weapon.gems[2] = 47;
  weapon.equipped = true;
  weapon.name.fill(static_cast<char>(0xE7));
  weapon.name[0] = static_cast<char>(0xFA);
  weapon.name[1] = 0;
  weapon.name[23] = static_cast<char>(255);
  inventory.weapons.push_back({7, weapon});
  auto armor = SampleArmor("breast-armor.item-160");
  armor.worn_limb = 2;
  inventory.armor.push_back({15, armor});
  VS::Items::ShieldItem shield;
  shield.base = SampleArmor("shield.item-127");
  shield.gems[2] = 46;
  shield.legacy_index = 8;
  inventory.shields.push_back({7, shield});
  inventory.misc.push_back(
      {63, {.definition = "consumable.item-323", .count = 99}});
  inventory.order.weapons = {7};
  inventory.order.misc = {63};
}

void SetProgress(Save::Snapshot& state) {
  state.storage.misc.push_back(
      {255, {.definition = "consumable.item-383", .count = 255}});
  state.visits.room_flags[15] = std::bit_cast<std::int32_t>(0x80000000u);
  state.visits.area_flags[1] = std::bit_cast<std::int32_t>(0x80000000u);
  state.arts.arts_learned[11] = 255;
  state.arts.kills.weapon_category_kills[9] = 65535;
  state.score.boss_time_trial_scores[7][2].time = 0xFFFFFF;
  state.score.boss_time_trial_scores[7][2].round = 127;
  state.score.boss_time_trial_scores[7][2].difficulty = 1;
  state.score.enemy_kill_flags[25] = std::bit_cast<std::int32_t>(0x80000000u);
  state.room_cache_slot = 3;
  state.room_cache[3].zone = 9;
  state.room_cache[3].map = 20;
  state.room_cache[3].next_slot = 7;
  state.room_cache[3].actors[7].spawn_slot = 32;
  state.room_cache[3].actors[7].current_hp = 40000;
  state.room_cache[3].actors[7].max_hp = 50000;
  state.room_cache[3].actors[7].current_mp = 30000;
  state.room_cache[3].actors[7].max_mp = 60000;
  state.room_cache[3].actors[7].strength = 70000;
  state.room_cache[3].actors[7].intelligence = 80000;
  state.room_cache[3].actors[7].agility = 90000;
  state.room_cache[3].actors[7].limb_hp[5] = 100000;
  state.room_cache[3].actors[7].tile_x = 31;
  state.room_cache[3].actors[7].tile_z = 30;
  state.play_ticks = std::uint64_t{60} * 60 * 60;
  state.scene_timer.mode = 2;
  state.scene_timer.time.frames = 59;
  state.scene_timer.time.seconds = 29;
}

void SetRandom(Save::Snapshot& state) {
  state.random.bios_state = 0xDEADBEEFu;
  state.random.interface_state = 0xFFFFFFFFu;
  state.random.shuffle_index = 96;
  state.random.movement_state = 0xAABBCCDDu;
  for (std::size_t index = 0; index < state.random.shuffle.size(); ++index) {
    state.random.shuffle[index] = static_cast<std::int32_t>(index) * 337;
  }
}

Save::Document SampleDocument() {
  Save::Document result;
  result.generation = 7;
  result.saved_unix_ms = 1792859988000;
  auto& state = result.state;
  state.location.zone = 9;
  state.location.room = 11;
  state.location.scene = 37;
  state.location.position = {448, -128, 1600};
  state.location.facing = 2048;
  state.location.camera_yaw = 1024;
  state.location.floor_layer = 1;
  state.location.previous_tile = {3, 12, 1};
  state.location.previous_facing = 2032;
  state.location.saved_placement = {{3, 12, 1}, 128};
  state.camera.pitch = -768;
  state.camera.distance = 2304;
  state.camera.mode = 7;
  state.camera.rotation_step = 24;
  state.camera.zoom_mode = 3;
  state.camera.zoom_velocity = 64;
  state.camera.tracking_speed = 32;
  state.camera.look_at = {1234567, -7654321, 3456789};
  state.camera.view_angles = {-764, 1024, 0};
  state.script_flags[187] = 28;
  state.script_flags.back() = 255;
  state.learned_actions = {"action.alpha", "action.middle", "action.zeta"};
  SetSettings(state);
  SetAshley(state);
  SetEquipment(state);
  SetProgress(state);
  SetRandom(state);
  return result;
}

std::string HashText(std::string_view text) {
  std::uint64_t hash = 14695981039346656037ull;
  for (const unsigned char byte : text) {
    hash ^= byte;
    hash *= 1099511628211ull;
  }
  return std::format("{:016X}", hash);
}

void Recheck(Json& document) {
  document.erase("checksum");
  document["checksum"] = HashText(document.dump());
}

Json EncodedSample() {
  const auto encoded = Save::Encode(SampleDocument());
  REQUIRE(encoded.has_value());
  return Json::parse(*encoded);
}

void CheckRejected(const Json& document, std::string_view expected) {
  const auto result = Save::Decode(document.dump());
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().find(expected) != std::string::npos);
}

void CheckInventory(const Save::Snapshot& state,
                    const Save::Snapshot& original) {
  CHECK(state.inventory == original.inventory);
  CHECK(state.storage == original.storage);
  const auto& blade = state.inventory.blades.at(0);
  CHECK(blade.slot == 15);
  CHECK(blade.item.attributes.strength == -128);
  CHECK(blade.item.recovery_delay == 0xBEEF);
  CHECK(blade.item.range.AttackShape() == 7);
  CHECK(state.inventory.weapons.at(0).item.gems[2] == 47);
  CHECK(state.inventory.order.misc == std::vector<std::uint16_t>{63});
  CHECK(state.storage.misc.at(0).item.count == 255);
}

void CheckWideEnemyStats(const VS::Actors::RoomActorRecord& actor) {
  CHECK(actor.current_hp == 40000);
  CHECK(actor.max_hp == 50000);
  CHECK(actor.current_mp == 30000);
  CHECK(actor.max_mp == 60000);
  CHECK(actor.strength == 70000);
  CHECK(actor.intelligence == 80000);
  CHECK(actor.agility == 90000);
  CHECK(actor.limb_hp[5] == 100000);
}

void CheckProgress(const Save::Snapshot& state,
                   const Save::Snapshot& original) {
  CHECK(state.script_flags[187] == 28);
  CHECK(state.script_flags.back() == 255);
  CHECK(state.learned_actions == original.learned_actions);
  CHECK(state.location.position == original.location.position);
  CHECK(state.location.scene == original.location.scene);
  CHECK(state.random.shuffle == original.random.shuffle);
  CheckWideEnemyStats(state.room_cache[3].actors[7]);
}

void CheckCameraAndPlacement(const Save::Snapshot& state,
                             const Save::Snapshot& original) {
  CHECK(state.location.floor_layer == original.location.floor_layer);
  CHECK(state.location.previous_tile.layer == 1);
  CHECK(state.location.previous_facing == 2032);
  CHECK(state.location.saved_placement.tile.layer == 1);
  CHECK(state.camera.look_at == original.camera.look_at);
  CHECK(state.camera.pitch == -768);
  CHECK(state.camera.distance == 2304);
  CHECK(state.camera.mode == 7);
  CHECK(state.camera.rotation_step == 24);
  CHECK(state.camera.zoom_velocity == 64);
}

void CheckGlyphNames(const Json& state) {
  const auto& glyphs = state.at("inventory").at("weapons")[0].at("name_glyphs");
  REQUIRE(glyphs.is_array());
  REQUIRE(glyphs.size() == 24);
  CHECK(glyphs[0] == 250);
  CHECK(glyphs[1] == 0);
  CHECK(glyphs[23] == 255);
}

void CheckSourceBits(const Json& state) {
  const auto& blade = state.at("inventory").at("blades")[0];
  CHECK(blade.at("damage_type") == 3);
  CHECK(blade.at("cost_type") == 7);
  CHECK(blade.at("source_flags") == 5);
  CHECK(blade.at("range").at("shape") == 7);
  CHECK(blade.at("range").at("angle") == 31);
  CHECK(state.at("settings").at("ability_timing") == true);
}
}  // namespace

TEST_CASE("Native snapshots encode semantic state rather than native objects",
          "[native-snapshot]") {
  CHECK(HashText("hello") == "A430D84680AABD0B");
  const auto original = SampleDocument();
  const auto encoded = Save::Encode(original);
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  const auto repeated = Save::Encode(*decoded);
  REQUIRE(repeated.has_value());
  CHECK(*repeated == *encoded);
  CheckInventory(decoded->state, original.state);
  CheckProgress(decoded->state, original.state);
  CheckCameraAndPlacement(decoded->state, original.state);
}

TEST_CASE("Native snapshots preserve wide item attributes as semantic numbers",
          "[native-snapshot][inventory-wide-attributes]") {
  auto document = SampleDocument();
  const VS::Items::Attributes attributes{
      .strength = 70000, .intelligence = -500, .agility = 1000};
  document.state.inventory.blades.front().item.attributes = attributes;
  document.state.inventory.shields.front().item.base.attributes = attributes;
  const auto encoded = Save::Encode(document);
  if (!encoded) FAIL(encoded.error());
  const auto decoded = Save::Decode(*encoded);
  if (!decoded) FAIL(decoded.error());
  CHECK(decoded->state.inventory.blades.front().item.attributes == attributes);
  CHECK(decoded->state.inventory.shields.front().item.base.attributes ==
        attributes);
}

TEST_CASE("Native snapshots restore item identities without import aliases",
          "[native-snapshot][native-item-identity]") {
  auto document = SampleDocument();
  document.state.inventory.blades.front().item.definition =
      "blade.practice-knife";
  const auto encoded = Save::Encode(document);
  if (!encoded) FAIL(encoded.error());
  const auto decoded = Save::Decode(*encoded);
  if (!decoded) FAIL(decoded.error());
  const auto original = VS::test_support::InventoryCatalog();
  const auto definitions = original->Definitions();
  std::vector<VS::Content::ItemDefinition> extended(definitions.begin(),
                                                    definitions.end());
  extended.push_back(
      {.id = "blade.practice-knife", .kind = VS::Content::ItemKind::kBlade});
  auto created = VS::Content::ItemCatalog::Create(std::move(extended));
  if (!created) FAIL(created.error());
  const auto catalog =
      std::make_shared<const VS::Content::ItemCatalog>(std::move(*created));
  const auto restored = VS::Items::InventoryModel::FromState(
      catalog, VS::Items::kCarriedPolicy, decoded->state.inventory);
  REQUIRE(restored);
  if (!restored) return;
  CHECK(restored->State() == document.state.inventory);
  CHECK_FALSE(restored->ToInventoryRecords());
  CHECK_FALSE(VS::Items::InventoryModel::FromState(
      original, VS::Items::kCarriedPolicy, decoded->state.inventory));
}

TEST_CASE(
    "Native saves preserve material identity independently of its appearance",
    "[native-snapshot][native-materials]") {
  auto document = SampleDocument();
  document.state.inventory.blades.front().item.material = "material.mithril";
  const auto encoded = Save::Encode(document);
  if (!encoded) FAIL(encoded.error());
  const auto decoded = Save::Decode(*encoded);
  if (!decoded) FAIL(decoded.error());
  CHECK(decoded->state.inventory.blades.front().item.material ==
        "material.mithril");
  const auto catalog = VS::test_support::InventoryCatalogWithMaterial(
      {.id = "material.mithril",
       .legacy_id = std::nullopt,
       .name = "Mithril",
       .appearance = "material.silver"});
  const auto restored = VS::Items::InventoryModel::FromState(
      catalog, VS::Items::kCarriedPolicy, decoded->state.inventory);
  REQUIRE(restored);
  if (!restored) return;
  CHECK(restored->State() == document.state.inventory);
  CHECK_FALSE(VS::Items::InventoryModel::FromState(
      VS::test_support::InventoryCatalog(), VS::Items::kCarriedPolicy,
      decoded->state.inventory));
}

TEST_CASE("Native snapshots retain variable enemy body parts",
          "[save][native-snapshot][dynamic-body-plans]") {
  auto original = SampleDocument();
  auto& limbs = original.state.room_cache[3].actors[7].limb_hp;
  limbs.resize(9);
  limbs[8] = 123456;
  const auto encoded = Save::Encode(original);
  if (!encoded) {
    FAIL(encoded.error());
    return;
  }
  const auto decoded = Save::Decode(*encoded);
  if (!decoded) {
    FAIL(decoded.error());
    return;
  }
  CHECK(decoded->state.room_cache[3].actors[7].limb_hp == limbs);
  CHECK(Save::Encode(*decoded) == encoded);
}

TEST_CASE("Native save identifiers and glyph names have fixed wire shapes",
          "[native-snapshot]") {
  const auto document = EncodedSample();
  CHECK(document.at("version") == 7);
  const auto& state = document.at("state");
  CHECK(state.at("location").at("zone") == "zone/9");
  CHECK(state.at("location").at("room") == "room/11");
  CHECK(state.at("location").at("scene") == "scene/37");
  CHECK(state.at("learned_actions") ==
        Json::array({"action.alpha", "action.middle", "action.zeta"}));
  CHECK(state.at("visits").at("maps") == Json::array({"map/511"}));
  CHECK(state.at("visits").at("areas") == Json::array({"area/63"}));
  CheckGlyphNames(state);
  CheckSourceBits(state);
}

TEST_CASE("Native save inventories name their definitions and slots",
          "[native-snapshot]") {
  const auto document = EncodedSample();
  const auto& state = document.at("state");
  const auto& inventory = state.at("inventory");
  CHECK(inventory.at("blades")[0].at("definition") == "blade.item-14");
  CHECK(inventory.at("blades")[0].at("slot") == 15);
  CHECK(inventory.at("blades")[0].at("model") == "weapon-model/14");
  CHECK(inventory.at("blades")[0].at("material") == "material.damascus");
  CHECK(inventory.at("gems")[1].at("definition") == "gem.item-282");
  CHECK(inventory.at("weapons")[0].at("gem_slots") ==
        Json::array({nullptr, nullptr, 47}));
  CHECK(inventory.at("order").at("misc") == Json::array({63}));
  CHECK(state.at("storage").at("misc")[0].at("slot") == 255);
}

// Upstream builds with -funsigned-char, so saves holding timers above 127
// must still load.
TEST_CASE("Native save status timers are unsigned bytes on the wire",
          "[native-snapshot]") {
  const auto document = EncodedSample();
  CHECK(document.at("state").at("ashley").at("status_timers")[7] == 255);
}

TEST_CASE("Card resumes retain an explicit door without becoming clear saves",
          "[native-snapshot][card-transfer]") {
  auto document = SampleDocument();
  auto& entry = document.card_entry.emplace();
  entry.destination_zone_id = 9;
  entry.destination_room_id = 11;
  entry.entry_tile_x = 3;
  entry.entry_tile_z = 12;
  entry.tile_location.entry_surface = 1;
  const auto encoded = Save::Encode(document);
  if (!encoded) FAIL(encoded.error());
  auto decoded = Save::Decode(*encoded);
  if (!decoded) FAIL(decoded.error());
  CHECK(Save::SameDocument(*decoded, document) == true);
  CHECK_FALSE(decoded->new_game_entry);
  ++entry.entry_tile_x;
  CHECK(Save::SameDocument(*decoded, document) == false);
  auto wire = Json::parse(*encoded);
  SECTION("missing door") { wire.erase("card_entry"); }
  SECTION("different room") { wire["card_entry"]["room"] = 12; }
  SECTION("wrong schema") { wire["version"] = 7; }
  SECTION("invalid layer") { wire["card_entry"]["entry_direction"] = 2; }
  Recheck(wire);
  CHECK_FALSE(Save::Decode(wire.dump()));
}

TEST_CASE("Native save corruption and unsupported formats fail explicitly",
          "[native-snapshot]") {
  auto document = EncodedSample();
  SECTION("integrity") {
    document["state"]["script_flags"][187] = 29;
    CheckRejected(document, "/checksum");
  }
  SECTION("future version") {
    document["version"] = 10;
    Recheck(document);
    CheckRejected(document, "/version");
  }
  SECTION("old schemas lack explicit layer and camera state") {
    const auto version = GENERATE(1, 2);
    document["version"] = version;
    if (version == 1) document["state"]["location"].erase("scene");
    document["state"]["location"].erase("floor_layer");
    document["state"]["location"].erase("previous_tile");
    document["state"]["location"].erase("previous_facing");
    document["state"]["location"].erase("saved_placement");
    document["state"].erase("camera");
    Recheck(document);
    CheckRejected(document, "/version");
  }
  SECTION("foreign source") {
    document["source_game"] = "unsupported-source";
    CheckRejected(document, "source game");
  }
  SECTION("unknown envelope field") {
    document["raw_native_memory"] = Json::array();
    CheckRejected(document, "envelope");
  }
}

namespace {
// The value of an optional a test has established must be present.
template <class Optional>
auto& Engaged(Optional& optional) {
  if (!optional.has_value()) throw std::runtime_error("expected a value");
  return *optional;
}

void FillClearEntry(auto& entry) {
  entry.destination_zone_id = 1;
  entry.tile_location.tile_x = 31;
  entry.tile_location.floor_layer = 7;
  entry.tile_location.entry_surface = 7;
  entry.entry_tile_x = 4;
  entry.entry_tile_z = 2;
  entry.entry_facing = 2;
  entry.has_entry_step = 1;
  entry.required_flag_id = 1023;
  entry.required_flag_value = 255;
  entry.door_id = 255;
  entry.walks_in = 1;
  entry.reserved0b = 255;
}

void CheckClearEntryIdentity(const Save::Document& document,
                             const Save::Document& decoded) {
  const auto& entry = Engaged(decoded.new_game_entry);
  CHECK(entry.required_flag_id == 1023);
  CHECK(entry.entry_tile_x == 4);
  CHECK(entry.tile_location.floor_layer == 7);
  CHECK(entry.reserved0b == 255);
  CHECK(Save::SameDocument(document, decoded) == true);
  auto changed = decoded;
  ++Engaged(changed.new_game_entry).entry_tile_x;
  CHECK(Save::SameDocument(document, changed) == false);
  changed.new_game_entry.reset();
  CHECK(Save::SameDocument(document, changed) == false);
}

void CheckCheckpointHasNoRestartEntry(const Save::Document& document) {
  const auto checkpoint = Save::Encode(document);
  REQUIRE(checkpoint);
  auto normal = Json::parse(*checkpoint);
  CHECK(normal.at("version") == 7);
  CHECK_FALSE(normal.contains("new_game_entry"));
}
}  // namespace

TEST_CASE("Clear saves have an explicit restart contract without schema3 drift",
          "[native-snapshot][save-clear]") {
  auto document = SampleDocument();
  CheckCheckpointHasNoRestartEntry(document);
  FillClearEntry(document.new_game_entry.emplace());
  const auto encoded = Save::Encode(document);
  REQUIRE(encoded);
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded);
  REQUIRE(decoded->new_game_entry);
  CHECK(Save::Encode(*decoded) == encoded);
  CheckClearEntryIdentity(document, *decoded);
  auto wire = Json::parse(*encoded);
  CHECK(wire.at("version") == 8);
  SECTION("missing entry") { wire.erase("new_game_entry"); }
  SECTION("checkpoint cannot carry a restart entry") { wire["version"] = 7; }
  SECTION("entry bit fields cannot truncate") {
    wire["new_game_entry"]["entry_tile_x"] = 32;
  }
  SECTION("foreign start room") { wire["new_game_entry"]["zone"] = 9; }
  Recheck(wire);
  CHECK_FALSE(Save::Decode(wire.dump()));
}

namespace {
std::vector<std::string> LegacyActionIdentities() {
  const auto* actions = VS::Content::DataStore::Get()->Actions();
  REQUIRE(actions != nullptr);
  REQUIRE(actions->Rule(1) != nullptr);
  REQUIRE(actions->Rule(7) != nullptr);
  REQUIRE(actions->Rule(255) != nullptr);
  std::vector<std::string> expected{actions->Rule(1)->id, actions->Rule(7)->id,
                                    actions->Rule(255)->id};
  std::ranges::sort(expected);
  return expected;
}
}  // namespace

TEST_CASE("Native saves preserve action identities",
          "[native-snapshot][action-unlock]") {
  const SaveCatalogRoot store;

  SECTION("authored native-only action round-trips") {
    auto document = SampleDocument();
    document.state.learned_actions = {"action.native-save"};
    const auto encoded = Save::Encode(document);
    REQUIRE(encoded);
    const auto decoded = Save::Decode(*encoded);
    REQUIRE(decoded);
    CHECK(decoded->state.learned_actions ==
          std::vector<std::string>{"action.native-save"});
  }

  SECTION("earlier placeholder unlocks retain sorted semantic IDs") {
    Json wire = EncodedSample();
    wire["state"]["learned_actions"] = {"action.rend", "action.untitled-000"};
    Recheck(wire);
    const auto decoded = Save::Decode(wire.dump());
    REQUIRE(decoded);
    CHECK(decoded->state.learned_actions ==
          std::vector<std::string>{"action.placeholder-empty", "action.rend"});
    wire["state"]["learned_actions"] = {"action.placeholder-empty",
                                        "action.untitled-000"};
    Recheck(wire);
    CHECK_FALSE(Save::Decode(wire.dump()));
  }
}

TEST_CASE("Native saves upgrade legacy action numbers",
          "[native-snapshot][action-unlock][save-legacy]") {
  const SaveCatalogRoot store;
  const auto expected = LegacyActionIdentities();
  const Json legacy_ids = {"action/1", "action/7", "action/255"};
  SECTION("schema five upgrades stock unlocks") {
    Json wire = EncodedSample();
    wire["version"] = 5;
    wire["state"]["learned_actions"] = legacy_ids;
    Recheck(wire);
    const auto decoded = Save::Decode(wire.dump());
    REQUIRE(decoded);
    CHECK(decoded->state.learned_actions == expected);
  }

  SECTION("schema six clear saves upgrade stock unlocks") {
    auto document = SampleDocument();
    FillClearEntry(document.new_game_entry.emplace());
    const auto encoded = Save::Encode(document);
    REQUIRE(encoded);
    Json wire = Json::parse(*encoded);
    wire["version"] = 6;
    wire["state"]["learned_actions"] = legacy_ids;
    Recheck(wire);
    const auto decoded = Save::Decode(wire.dump());
    REQUIRE(decoded);
    REQUIRE(decoded->new_game_entry);
    CHECK(decoded->state.learned_actions == expected);
  }
}

TEST_CASE("Native save scalars reject booleans fractions and signed overflow",
          "[native-snapshot]") {
  auto document = EncodedSample();
  const auto invalid =
      GENERATE(Json(true), Json(1.5), Json(-1),
               Json(std::numeric_limits<std::uint64_t>::max()));
  document["state"]["script_flags"][0] = invalid;
  Recheck(document);
  CheckRejected(document, "/state/script_flags/0");
}

TEST_CASE("Schema3 static layers and camera fields are explicit and bounded",
          "[native-snapshot]") {
  auto document = EncodedSample();
  const auto invalid = GENERATE(0, 1, 2, 3, 4, 5);
  if (invalid == 0) document["state"]["location"]["floor_layer"] = 2;
  if (invalid == 1) document["state"]["location"]["previous_tile"]["layer"] = 2;
  if (invalid == 2) {
    document["state"]["location"]["saved_placement"]["tile"]["layer"] = 2;
  }
  if (invalid == 3) document["state"]["camera"]["pitch"] = true;
  if (invalid == 4) {
    document["state"]["camera"]["view_angles"][0] =
        std::numeric_limits<std::int64_t>::max();
  }
  if (invalid == 5) {
    document["state"]["camera"]["look_at"][0] =
        std::numeric_limits<std::uint64_t>::max();
  }
  Recheck(document);
  CheckRejected(document, "/state/");
}

TEST_CASE("Native unsigned generations cannot wrap negative JSON integers",
          "[native-snapshot]") {
  auto document = EncodedSample();
  const auto key = GENERATE("generation", "saved_unix_ms");
  document[key] = -1;
  Recheck(document);
  CheckRejected(document, std::format("/{}: integer", key));
}

TEST_CASE("Native reference kinds extents and uniqueness are validated",
          "[native-snapshot]") {
  auto document = EncodedSample();
  SECTION("reference kind") {
    document["state"]["inventory"]["blades"][0]["model"] = "gem/14";
  }
  SECTION("reference overflow") {
    document["state"]["inventory"]["blades"][0]["model"] = "weapon-model/256";
  }
  SECTION("reference traversal") {
    document["state"]["location"]["zone"] = "zone/../9";
  }
  SECTION("array extent") {
    document["state"]["inventory"]["blades"][0]["classes"].erase(0);
  }
  SECTION("missing field") { document["state"]["ashley"].erase("hp"); }
  SECTION("missing schema3 camera") { document["state"].erase("camera"); }
  SECTION("missing schema3 floor layer") {
    document["state"]["location"].erase("floor_layer");
  }
  SECTION("unknown field") {
    document["state"]["ashley"]["native_pointer"] = 1234;
  }
  SECTION("duplicate action") {
    document["state"]["learned_actions"].push_back("action.alpha");
  }
  Recheck(document);
  CheckRejected(document, "/state/");
}

TEST_CASE("Native bit fields reject values that would silently truncate",
          "[native-snapshot]") {
  auto document = EncodedSample();
  document["state"]["inventory"]["blades"][0]["damage_type"] = 4;
  Recheck(document);
  CheckRejected(document, "bits out of range");
}

TEST_CASE("Native save parsing rejects duplicate keys deep JSON and truncation",
          "[native-snapshot]") {
  auto document = EncodedSample();
  auto text = document.dump();
  text.insert(1, "\"generation\":7,");
  const auto duplicate = Save::Decode(text);
  REQUIRE_FALSE(duplicate.has_value());
  CHECK(duplicate.error().find("duplicate") != std::string::npos);
  const auto deep =
      Save::Decode(std::string(70, '[') + "0" + std::string(70, ']'));
  REQUIRE_FALSE(deep.has_value());
  CHECK(deep.error().find("nesting") != std::string::npos);
  CHECK_FALSE(Save::Decode(document.dump().substr(0, 100)));
}

TEST_CASE("Native save schema omits padding and transient load markers",
          "[native-snapshot]") {
  auto original = SampleDocument();
  original.state.ashley.is_pending = 1;
  original.state.ashley.action_recovery_timer = 90000;
  original.state.score.reserved_10 = 0x12345678;
  const auto encoded = Save::Encode(original);
  REQUIRE(encoded.has_value());
  const auto decoded = Save::Decode(*encoded);
  REQUIRE(decoded.has_value());
  CHECK(decoded->state.ashley.is_pending == 0);
  CHECK(decoded->state.ashley.action_recovery_timer == 90000);
  CHECK(decoded->state.score.reserved_10 == 0);
}

TEST_CASE("Native save generation location and time domains are bounded",
          "[native-snapshot]") {
  auto document = SampleDocument();
  const int invalid = GENERATE(0, 1, 2, 3, 4);
  switch (invalid) {
    case 0:
      document.generation = 0;
      break;
    case 1:
      document.saved_unix_ms = std::numeric_limits<std::uint64_t>::max();
      break;
    case 2:
      document.state.location.zone = 0;
      break;
    case 3:
      document.state.location.room = 256;
      break;
    case 4:
      document.state.location.facing = -1;
      break;
    default:
      FAIL("Unknown generated location/time case");
  }
  const auto encoded = Save::Encode(document);
  REQUIRE_FALSE(encoded.has_value());
  CHECK_FALSE(encoded.error().empty());
}

TEST_CASE("Native document comparison preserves canonical wire equality",
          "[native-snapshot]") {
  const auto original = SampleDocument();
  auto current = original;
  const int change = GENERATE(0, 1, 2, 3, 4, 5, 6);
  switch (change) {
    case 0:
      break;
    case 1:
      ++current.generation;
      break;
    case 2:
      ++current.saved_unix_ms;
      break;
    case 3:
      current.state.script_flags[0] ^= 1;
      break;
    case 4:
      ++current.state.random.bios_state;
      break;
    case 5:
      ++current.state.location.position[0];
      break;
    case 6:
      current.state.ashley.is_pending = 1;
      current.state.score.reserved_10 = 0x12345678;
      break;
    default:
      FAIL("Unknown semantic comparison case");
  }
  const auto before = Save::Encode(original);
  const auto after = Save::Encode(current);
  REQUIRE(before);
  REQUIRE(after);
  const auto same = Save::SameDocument(original, current);
  REQUIRE(same);
  CHECK(*same == (*before == *after));
  CHECK(*same == (change == 0 || change == 6));
}

TEST_CASE("Native document comparison rejects invalid model metadata",
          "[native-snapshot]") {
  const auto original = SampleDocument();
  auto invalid = original;
  invalid.generation = 0;
  CHECK_FALSE(Save::SameDocument(invalid, original));
  CHECK_FALSE(Save::SameDocument(original, invalid));
}

TEST_CASE("Native save cache and random indices cannot escape native arrays",
          "[native-snapshot]") {
  auto document = SampleDocument();
  const int invalid = GENERATE(0, 1, 2, 3, 4);
  switch (invalid) {
    case 0:
      document.state.room_cache_slot = 4;
      break;
    case 1:
      document.state.room_cache[0].next_slot = 8;
      break;
    case 2:
      document.state.random.shuffle_index = 97;
      break;
    case 3:
      document.state.random.shuffle[0] = -1;
      break;
    case 4:
      document.state.random.shuffle[96] = 32768;
      break;
    default:
      FAIL("Unknown generated cache/random case");
  }
  const auto encoded = Save::Encode(document);
  REQUIRE_FALSE(encoded.has_value());
  CHECK_FALSE(encoded.error().empty());
}

TEST_CASE("Native save inventories reject invalid slots and references",
          "[native-snapshot]") {
  auto document = EncodedSample();
  auto& inventory = document["state"]["inventory"];
  std::string expected = "/state: inventory.";
  SECTION("slot beyond the carried capacity") {
    inventory["blades"][0]["slot"] = 16;
    expected += "blades/slot 17: outside the 16 slots";
  }
  SECTION("repeated slot") {
    inventory["gems"][1]["slot"] = 46;
    expected += "gems/slot 47: slot repeated or out of order";
  }
  SECTION("dangling weapon part") {
    inventory["weapons"][0]["blade_slot"] = 3;
    expected += "weapons/slot 8: blade=4, grip=16: dangling or shared part";
  }
  SECTION("gem set twice") {
    inventory["shields"][0]["gem_slots"][2] = 47;
    expected += "shields/slot 8: gems[2]=48";
  }
  SECTION("malformed material identity") {
    inventory["armor"][0]["material"] = "material invalid";
    expected += "armor/slot 16: unknown material";
  }
  SECTION("list order names an empty slot") {
    inventory["order"]["misc"][0] = 62;
    expected = "/state: inventory_order.misc/slot 1: slot 63 is empty";
  }
  SECTION("storage has no list order") {
    document["state"]["storage"]["order"]["misc"] = Json::array({255});
    expected = "/state: storage_order.misc/slot 1: storage has no list order";
  }
  SECTION("empty definition") {
    inventory["misc"][0]["definition"] = "";
    expected = "/state/inventory/misc/0/definition: empty or overlong string";
  }
  Recheck(document);
  CheckRejected(document, expected);
}

namespace {
// Schema 3 wrote the game's fixed records; these build that wire form.
Json LegacyRange(const VS::Items::WeaponRange& r) {
  return {{"range", r.range},
          {"second_range", r.range_y},
          {"third_range", r.range_z},
          {"shape", r.AttackShape()},
          {"angle", r.AttackShapeAngle()}};
}

Json LegacyRecord(const VS::Items::InventoryArmor& r) {
  return {{"definition", std::format("armor/{}", r.id)},
          {"sub_id", r.sub_id},
          {"model", std::format("weapon-model/{}", r.weapon_model_id)},
          {"category", r.category},
          {"maximum_dp", r.max_dp},
          {"maximum_pp", r.max_pp},
          {"dp", r.current_dp},
          {"pp", r.current_pp},
          {"gem_capacity", r.gem_slots},
          {"strength", r.strength},
          {"intelligence", r.intelligence},
          {"agility", r.agility},
          {"types", r.types},
          {"classes", r.classes},
          {"affinities", r.affinities},
          {"material", r.material},
          {"limb", r.limb},
          {"index", r.index}};
}

Json LegacyRecord(const VS::Items::InventoryWeapon& r) {
  auto glyphs = Json::array();
  for (const char glyph : r.name) {
    glyphs.push_back(static_cast<unsigned char>(glyph));
  }
  return {{"index", r.index},    {"blade_slot", r.blade},
          {"grip_slot", r.grip}, {"equipped", r.is_equipped},
          {"gem_slots", r.gems}, {"name_glyphs", glyphs}};
}

Json LegacyRecord(const VS::Items::InventoryShield& r) {
  return {{"index", r.index},
          {"equipped", r.is_equipped},
          {"base", LegacyRecord(r.base)},
          {"gem_slots", r.gems}};
}

Json LegacyRecord(const VS::Items::InventoryBlade& r) {
  return {{"definition", std::format("blade/{}", r.id)},
          {"sub_id", r.sub_id},
          {"model", std::format("weapon-model/{}", r.weapon_model_id)},
          {"category", r.category},
          {"maximum_dp", r.max_dp},
          {"maximum_pp", r.max_pp},
          {"dp", r.current_dp},
          {"pp", r.current_pp},
          {"strength", r.strength},
          {"intelligence", r.intelligence},
          {"agility", r.agility},
          {"cost", r.cost},
          {"damage_type", r.DamageType()},
          {"cost_type", r.CostType()},
          {"source_flags", r.ReservedBits()},
          {"source_parameter_12", r.recovery_delay},
          {"range", LegacyRange(r.range)},
          {"classes", r.classes},
          {"affinities", r.affinities},
          {"material", r.material},
          {"assembled_weapon_slot", r.assembled_weapon_index},
          {"index", r.index}};
}

Json LegacyRecord(const VS::Items::InventoryGrip& r) {
  return {{"definition", std::format("grip/{}", r.id)},
          {"sub_id", r.sub_id},
          {"category", r.category},
          {"gem_capacity", r.gem_slots},
          {"strength", r.strength},
          {"intelligence", r.intelligence},
          {"agility", r.agility},
          {"types", r.types},
          {"assembled_weapon_slot", r.assembled_weapon_index},
          {"index", r.index}};
}

Json LegacyRecord(const VS::Items::InventoryGem& r) {
  return {{"definition", std::format("gem/{}", r.id)},
          {"sub_id", r.sub_id},
          {"effects", r.gem_effects},
          {"strength", r.strength},
          {"intelligence", r.intelligence},
          {"agility", r.agility},
          {"classes", r.classes},
          {"affinities", r.affinities},
          {"equipped_item_slot", r.set_item_index},
          {"index", r.index}};
}

Json LegacyRecord(const VS::Items::InventoryMisc& r) {
  return {{"definition", std::format("item/{}", r.id)},
          {"count", r.count},
          {"index", r.index}};
}

template <class Records>
Json LegacyTable(const Records& records) {
  auto table = Json::array();
  for (const auto& record : records) table.push_back(LegacyRecord(record));
  return table;
}

template <class Contents>
Json LegacyContents(const Contents& r) {
  return {
      {"weapons", LegacyTable(r.weapons)}, {"shields", LegacyTable(r.shields)},
      {"blades", LegacyTable(r.blades)},   {"grips", LegacyTable(r.grips)},
      {"armor", LegacyTable(r.armor)},     {"gems", LegacyTable(r.gems)},
      {"misc", LegacyTable(r.misc)}};
}

Json LegacyOrder(const VS::Items::InventoryIndices& r) {
  return {{"weapons", r.weapons}, {"shields", r.shields}, {"blades", r.blades},
          {"grips", r.grips},     {"armor", r.armor},     {"gems", r.gems},
          {"misc", r.misc}};
}

// The sample document as schemas 3/4 wrote it.
Json LegacySample(const Save::Document& original) {
  const auto catalog = VS::test_support::AllItemCatalog();
  auto carried = VS::Items::InventoryModel::FromState(
      catalog, VS::Items::kCarriedPolicy, original.state.inventory);
  if (!carried) FAIL(carried.error());
  const auto records = carried->ToInventoryRecords();
  if (!records) FAIL(records.error());
  auto storage = VS::Items::InventoryModel::FromState(
      catalog, VS::Items::kStoragePolicy, original.state.storage);
  if (!storage) FAIL(storage.error());
  const auto container = storage->ToContainerRecords();
  if (!container) FAIL(container.error());
  const auto encoded = Save::Encode(original);
  if (!encoded) FAIL(encoded.error());
  auto document = Json::parse(*encoded);
  document["version"] = original.new_game_entry ? 4 : 3;
  auto& state = document["state"];
  state["inventory"] = LegacyContents(records->items);
  state["inventory_order"] = LegacyOrder(records->order);
  state["storage"] = LegacyContents(*container);
  state["learned_actions"] =
      Json::array({"action/1", "action/7", "action/255"});
  Recheck(document);
  return document;
}
}  // namespace

TEST_CASE(
    "Schema 4 retains the clear entry when migrating records to native "
    "identities",
    "[native-snapshot][save-legacy]") {
  const SaveCatalogRoot store;
  auto original = SampleDocument();
  original.state.learned_actions = LegacyActionIdentities();
  FillClearEntry(original.new_game_entry.emplace());
  const auto decoded = Save::Decode(LegacySample(original).dump());
  if (!decoded) FAIL(decoded.error());
  REQUIRE(decoded->new_game_entry.has_value());
  CHECK(Save::SameDocument(original, *decoded) == true);
  const auto upgraded = Save::Encode(*decoded);
  if (!upgraded) FAIL(upgraded.error());
  CHECK(Json::parse(*upgraded).at("version") == 8);
}

TEST_CASE("Schema 3 saves convert their records through the item catalog",
          "[native-snapshot][save-legacy]") {
  const SaveCatalogRoot store;
  auto original = SampleDocument();
  original.state.learned_actions = LegacyActionIdentities();
  auto document = LegacySample(original);
  SECTION("conversion") {
    const auto decoded = Save::Decode(document.dump());
    if (!decoded) FAIL(decoded.error());
    CHECK(decoded->state.inventory == original.state.inventory);
    CHECK(decoded->state.storage == original.state.storage);
    CHECK(Save::SameDocument(original, *decoded) == true);
    const auto upgraded = Save::Encode(*decoded);
    REQUIRE(upgraded);
    CHECK(Json::parse(*upgraded).at("version") == 7);
  }
  SECTION("records the catalog cannot place") {
    document["state"]["inventory"]["blades"][15]["definition"] = "blade/200";
    Recheck(document);
    CheckRejected(document, "/state: inventory.blades/slot 16");
  }
  SECTION("dangling record reference") {
    document["state"]["inventory"]["weapons"][7]["blade_slot"] = 3;
    Recheck(document);
    CheckRejected(document, "/state: inventory.weapons/slot 8");
  }
  SECTION("schema 3 fields under schema 7") {
    document["version"] = 7;
    Recheck(document);
    CheckRejected(document, "/state/");
  }
}
