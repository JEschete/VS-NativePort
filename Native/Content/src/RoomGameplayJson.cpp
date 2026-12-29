#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"

// The authored "gameplay" member: the top level, doors, environment,
// containers and the tiled background, and the import document.
namespace VS::Content {
namespace room_gameplay_json {
namespace {

constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kWordMax = 0xFFFFFFFF;
constexpr std::int64_t kSignedWordMin = -0x80000000LL;
constexpr std::int64_t kSignedWordMax = 0x7FFFFFFF;
constexpr unsigned kRedShift = 16;
constexpr unsigned kGreenShift = 8;
constexpr std::size_t kColorText = 7;
constexpr int kHexBase = 16;

constexpr std::array<std::string_view, kRoomSkyBands> kSkyBands{
    "zenith", "upper", "middle", "lower", "horizon",
};
constexpr std::array<std::string_view, 5> kWeatherKinds{
    "none", "rain", "snow", "screen", "embers",
};
constexpr std::array<std::string_view, 4> kLockKinds{
    "none",
    "key",
    "breakable",
    "sigil",
};
constexpr std::array<std::string_view, 2> kContainerKinds{"loot", "storage"};

JsonDocument DoorJson(const RoomDoor& door, const RoomReferences& references) {
  JsonDocument gate = nullptr;
  if (door.required_flag != 0 || door.required_flag_value != 0) {
    gate = {{"flag", door.required_flag},
            {"at_least", door.required_flag_value}};
  }
  const bool drops_in = door.entry_surface == kRoomDropInLayer;
  return {
      {"tile",
       {{"x", door.tile_x}, {"z", door.tile_z}, {"layer", door.floor_layer}}},
      {"target", RoomRefJson(references, door.target.zone,
                             static_cast<std::int32_t>(door.target.slot))},
      {"gate", gate},
      {"entry",
       {{"tile",
         {{"x", door.entry_tile_x},
          {"z", door.entry_tile_z},
          {"layer", drops_in ? 0U : door.entry_surface}}},
        {"drops_in", drops_in},
        {"facing_quadrant", door.entry_facing},
        {"step", door.entry_step},
        {"walks_in", door.walks_in}}},
      {"minimap_door", door.minimap_door}};
}

RoomDoor DoorOf(JsonErrors& errors, const JsonDocument& json,
                const RoomReferences& references, const std::string& where) {
  JsonFields fields(errors, json, where,
                    {"tile", "target", "gate", "entry", "minimap_door"});
  RoomDoor door;
  JsonFields tile(errors, fields.Member("tile"), fields.Where("tile"),
                  {"x", "z", "layer"});
  door.tile_x = tile.Unsigned("x", kWordMax);
  door.tile_z = tile.Unsigned("z", kWordMax);
  door.floor_layer = tile.Unsigned("layer", kWordMax);
  const RoomRef target = RoomRefOf(errors, fields.Member("target"), references,
                                   fields.Where("target"), 0);
  door.target = {.zone = target.zone,
                 .slot = static_cast<std::uint32_t>(target.slot)};
  if (!fields.IsNull("gate")) {
    JsonFields gate(errors, fields.Member("gate"), fields.Where("gate"),
                    {"flag", "at_least"});
    door.required_flag = gate.Unsigned("flag", kWordMax);
    door.required_flag_value = gate.Unsigned("at_least", kWordMax);
  }
  JsonFields entry(errors, fields.Member("entry"), fields.Where("entry"),
                   {"tile", "drops_in", "facing_quadrant", "step", "walks_in"});
  JsonFields entry_tile(errors, entry.Member("tile"), entry.Where("tile"),
                        {"x", "z", "layer"});
  door.entry_tile_x = entry_tile.Unsigned("x", kWordMax);
  door.entry_tile_z = entry_tile.Unsigned("z", kWordMax);
  const std::uint32_t layer =
      entry_tile.Unsigned("layer", kRoomDropInLayer - 1);
  const bool drops_in = entry.Boolean("drops_in");
  if (drops_in && layer != 0 && !errors.Failed()) {
    errors.Fail(std::format("{}: a drop in lands on layer 0, not {}",
                            entry.Where("tile"), layer));
  }
  door.entry_surface = drops_in ? kRoomDropInLayer : layer;
  door.entry_facing = entry.Unsigned("facing_quadrant", kWordMax);
  door.entry_step = entry.Boolean("step");
  door.walks_in = entry.Boolean("walks_in");
  door.minimap_door = fields.Unsigned("minimap_door", kWordMax);
  return door;
}

std::string ColorText(const RoomSkyColor& color) {
  return std::format("#{:02x}{:02x}{:02x}", color.red, color.green, color.blue);
}

RoomSkyColor ColorOf(JsonErrors& errors, const JsonDocument& json,
                     const std::string& where) {
  if (errors.Failed()) return {};
  const std::string text = json.is_string() ? json.get<std::string>() : "";
  const bool shaped =
      text.size() == kColorText && text[0] == '#' &&
      text.find_first_not_of("0123456789abcdef", 1) == std::string::npos;
  if (!shaped) {
    errors.Fail(std::format("{} must be a colour #rrggbb", where));
    return {};
  }
  std::uint32_t value = 0;
  std::from_chars(text.data() + 1, text.data() + text.size(), value, kHexBase);
  return {.red = static_cast<std::uint8_t>(value >> kRedShift),
          .green = static_cast<std::uint8_t>(value >> kGreenShift),
          .blue = static_cast<std::uint8_t>(value)};
}

JsonDocument DriftJson(const RoomWeatherDrift& drift) {
  return {{"base", drift.base},
          {"limit", drift.limit},
          {"interval", drift.interval}};
}

RoomWeatherDrift DriftOf(JsonErrors& errors, const JsonDocument& json,
                         const std::string& where) {
  JsonFields fields(errors, json, where, {"base", "limit", "interval"});
  RoomWeatherDrift drift;
  drift.base = fields.Integer("base", kSignedWordMin, kSignedWordMax);
  drift.limit = fields.Integer("limit", kSignedWordMin, kSignedWordMax);
  drift.interval = fields.Unsigned("interval", kWordMax);
  return drift;
}

JsonDocument SkyJson(const RoomEnvironment& environment) {
  JsonDocument sky = JsonDocument::object();
  for (std::size_t band = 0; band < kRoomSkyBands; ++band) {
    sky[std::string(kSkyBands.at(band))] = ColorText(environment.sky.at(band));
  }
  sky["rotation"] = environment.sky_rotation;
  return sky;
}

void SkyOf(JsonErrors& errors, const JsonDocument& json,
           const std::string& where, RoomEnvironment& environment) {
  JsonFields fields(
      errors, json, where,
      {"zenith", "upper", "middle", "lower", "horizon", "rotation"});
  for (std::size_t band = 0; band < kRoomSkyBands; ++band) {
    environment.sky.at(band) =
        ColorOf(errors, fields.Member(kSkyBands.at(band)),
                fields.Where(kSkyBands.at(band)));
  }
  const std::string at = fields.Where("rotation");
  const auto rotation = ArrayOf(errors, fields.Member("rotation"), at);
  if (!errors.Failed() && rotation.size() != environment.sky_rotation.size()) {
    errors.Fail(std::format("{} must hold 3 angles", at));
  }
  for (std::size_t axis = 0; axis < rotation.size() && !errors.Failed();
       ++axis) {
    environment.sky_rotation.at(axis) = IntegerOf(
        errors, rotation[axis], At(at, axis), kSignedWordMin, kSignedWordMax);
  }
}

JsonDocument WeatherJson(const RoomEnvironment& environment) {
  const RoomWeatherArea& area = environment.weather_area;
  return {{"kind", std::string(kWeatherKinds.at(
                       static_cast<std::size_t>(environment.weather)))},
          {"area",
           {{"origin", {area.origin_x, area.origin_z}},
            {"end", {area.end_x, area.end_z}}}},
          {"intensity", DriftJson(environment.intensity)},
          {"wind_direction", DriftJson(environment.wind_direction)},
          {"wind_elevation", DriftJson(environment.wind_elevation)}};
}

std::array<std::int32_t, 2> PointOf(JsonErrors& errors,
                                    const JsonDocument& json,
                                    const std::string& where) {
  const auto point = ArrayOf(errors, json, where);
  if (!errors.Failed() && point.size() != 2) {
    errors.Fail(std::format("{} must hold x and z", where));
  }
  if (errors.Failed()) return {};
  return {
      IntegerOf(errors, point[0], At(where, 0), kSignedWordMin, kSignedWordMax),
      IntegerOf(errors, point[1], At(where, 1), kSignedWordMin,
                kSignedWordMax)};
}

void WeatherOf(JsonErrors& errors, const JsonDocument& json,
               const std::string& where, RoomEnvironment& environment) {
  JsonFields fields(
      errors, json, where,
      {"kind", "area", "intensity", "wind_direction", "wind_elevation"});
  environment.weather =
      static_cast<RoomWeatherKind>(fields.Name("kind", kWeatherKinds));
  JsonFields area(errors, fields.Member("area"), fields.Where("area"),
                  {"origin", "end"});
  const auto origin =
      PointOf(errors, area.Member("origin"), area.Where("origin"));
  const auto end = PointOf(errors, area.Member("end"), area.Where("end"));
  environment.weather_area = {.origin_x = origin[0],
                              .origin_z = origin[1],
                              .end_x = end[0],
                              .end_z = end[1]};
  environment.intensity =
      DriftOf(errors, fields.Member("intensity"), fields.Where("intensity"));
  environment.wind_direction = DriftOf(errors, fields.Member("wind_direction"),
                                       fields.Where("wind_direction"));
  environment.wind_elevation = DriftOf(errors, fields.Member("wind_elevation"),
                                       fields.Where("wind_elevation"));
}

JsonDocument ContainerJson(const RoomContainer& container,
                           const RoomReferences& references) {
  const bool keyed = container.lock == RoomContainerLock::kKey ||
                     container.lock == RoomContainerLock::kSigil;
  return {
      {"tile",
       {{"x", container.tile_x},
        {"z", container.tile_z},
        {"layer", container.layer}}},
      {"facing", container.facing},
      {"lid_rotation", container.lid_rotation},
      {"lock",
       std::string(kLockKinds.at(static_cast<std::size_t>(container.lock)))},
      {"required_item",
       keyed ? RefJson(references, kRoomItemDomain, container.required_item)
             : JsonDocument(nullptr)},
      {"contents",
       {{"kind", std::string(kContainerKinds.at(
                     static_cast<std::size_t>(container.kind)))},
        {"flag", container.opened_flag}}}};
}

RoomContainer ContainerOf(JsonErrors& errors, const JsonDocument& json,
                          const RoomReferences& references,
                          const std::string& where) {
  JsonFields fields(
      errors, json, where,
      {"tile", "facing", "lid_rotation", "lock", "required_item", "contents"});
  RoomContainer container;
  JsonFields tile(errors, fields.Member("tile"), fields.Where("tile"),
                  {"x", "z", "layer"});
  container.tile_x = tile.Integer("x", kSignedWordMin, kSignedWordMax);
  container.tile_z = tile.Integer("z", kSignedWordMin, kSignedWordMax);
  container.layer = tile.Integer("layer", kSignedWordMin, kSignedWordMax);
  container.facing = fields.Integer("facing", kSignedWordMin, kSignedWordMax);
  container.lid_rotation = fields.Unsigned("lid_rotation", kWordMax);
  container.lock =
      static_cast<RoomContainerLock>(fields.Name("lock", kLockKinds));
  if (!fields.IsNull("required_item")) {
    container.required_item = static_cast<std::uint32_t>(
        RefOf(errors, fields.Member("required_item"), references,
              kRoomItemDomain, fields.Where("required_item"), kWordMax));
  }
  JsonFields contents(errors, fields.Member("contents"),
                      fields.Where("contents"), {"kind", "flag"});
  container.kind =
      static_cast<RoomContainerKind>(contents.Name("kind", kContainerKinds));
  container.opened_flag = contents.Unsigned("flag", kWordMax);
  return container;
}

JsonDocument BackgroundJson(
    const std::optional<RoomTiledBackground>& background) {
  if (!background) return nullptr;
  return background->id;
}

// A layout id the references bind: one converted layout the room can draw.
std::optional<RoomTiledBackground> BackgroundOf(
    JsonErrors& errors, const JsonDocument& json,
    const RoomReferences& references, const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  if (!json.is_string()) {
    errors.Fail(std::format("{} must be a background id or null", where));
    return std::nullopt;
  }
  std::string id = json.get<std::string>();
  if (auto bound = references.LegacyOf(kRoomBackgroundDomain, id); !bound) {
    errors.Fail(std::format("{}: {}", where, bound.error()));
    return std::nullopt;
  }
  return RoomTiledBackground{.id = std::move(id)};
}

void ReadMembers(JsonErrors& errors, JsonFields& fields,
                 const RoomReferences& references, const ImageFileReader& read,
                 RoomGameplay& records) {
  records.doors = DoorsOf(errors, fields.Member("doors"), references,
                          fields.Where("doors"));
  records.environment = EnvironmentOf(errors, fields.Member("environment"),
                                      references, fields.Where("environment"));
  records.minimap = MinimapOf(errors, fields.Member("minimap"), references,
                              fields.Where("minimap"));
  records.tiled_background =
      BackgroundOf(errors, fields.Member("tiled_background"), references,
                   fields.Where("tiled_background"));
  records.containers = ContainersOf(errors, fields.Member("containers"),
                                    references, fields.Where("containers"));
  records.sound_effects = SoundOf(errors, fields.Member("sound_effects"),
                                  fields.Where("sound_effects"), read);
  records.triggers = TriggersOf(errors, fields.Member("triggers"), references,
                                fields.Where("triggers"));
  records.entry_script = ScriptOf(errors, fields.Member("entry_script"),
                                  references, fields.Where("entry_script"));
  const std::string where = fields.Where("door_scripts");
  const auto scripts = ArrayOf(errors, fields.Member("door_scripts"), where);
  for (std::size_t index = 0; index < scripts.size(); ++index) {
    records.door_scripts.push_back(
        ScriptOf(errors, scripts[index], references, At(where, index)));
  }
  records.placements = PlacementsOf(errors, fields.Member("placements"),
                                    references, fields.Where("placements"));
  records.loot =
      LootOf(errors, fields.Member("loot"), references, fields.Where("loot"));
}

RoomGameplaySectionImport SectionImportOf(JsonErrors& errors,
                                          const JsonDocument& json,
                                          const std::string& where) {
  JsonFields fields(errors, json, where, {"section", "bytes", "patches"});
  std::array<std::string_view, kRoomGameplaySections> names{};
  for (std::size_t index = 0; index < names.size(); ++index) {
    names.at(index) =
        RoomGameplaySectionName(static_cast<RoomGameplaySection>(index));
  }
  RoomGameplaySectionImport section;
  section.section =
      static_cast<RoomGameplaySection>(fields.Name("section", names));
  section.bytes = fields.Unsigned("bytes", kWordMax);
  const std::string patches_at = fields.Where("patches");
  const auto patches = ArrayOf(errors, fields.Member("patches"), patches_at);
  for (std::size_t index = 0; index < patches.size(); ++index) {
    const std::string at = At(patches_at, index);
    const auto pair = ArrayOf(errors, patches[index], at);
    if (!errors.Failed() && pair.size() != 2) {
      errors.Fail(std::format("{} must be [offset, bits]", at));
    }
    if (errors.Failed()) break;
    RoomGameplayPatch patch;
    patch.offset = UnsignedOf(errors, pair[0], At(at, 0), kWordMax);
    patch.bits = static_cast<std::uint8_t>(
        UnsignedOf(errors, pair[1], At(at, 1), kByteMax));
    section.patches.push_back(patch);
  }
  return section;
}

}  // namespace

JsonDocument DoorsJson(std::span<const RoomDoor> doors,
                       const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const RoomDoor& door : doors) json.push_back(DoorJson(door, references));
  return json;
}

std::vector<RoomDoor> DoorsOf(JsonErrors& errors, const JsonDocument& json,
                              const RoomReferences& references,
                              const std::string& where) {
  std::vector<RoomDoor> doors;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    doors.push_back(DoorOf(errors, array[index], references, At(where, index)));
  }
  return doors;
}

JsonDocument EnvironmentJson(const std::optional<RoomEnvironment>& environment,
                             const RoomReferences& references) {
  if (!environment) return nullptr;
  const auto& fall = environment->fall_to;
  return {{"sky", SkyJson(*environment)},
          {"freeze_effect", environment->freeze_effect
                                ? JsonDocument(*environment->freeze_effect)
                                : JsonDocument(nullptr)},
          {"workshop", environment->workshop},
          {"trap_level", environment->trap_level},
          {"weather", WeatherJson(*environment)},
          {"area_map_scene", environment->area_map_scene},
          {"fall_to", fall ? RoomRefJson(references, fall->zone,
                                         static_cast<std::int32_t>(fall->slot))
                           : JsonDocument(nullptr)},
          {"flight_ceiling", environment->flight_ceiling}};
}

std::optional<RoomEnvironment> EnvironmentOf(JsonErrors& errors,
                                             const JsonDocument& json,
                                             const RoomReferences& references,
                                             const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  JsonFields fields(errors, json, where,
                    {"sky", "freeze_effect", "workshop", "trap_level",
                     "weather", "area_map_scene", "fall_to", "flight_ceiling"});
  RoomEnvironment environment;
  SkyOf(errors, fields.Member("sky"), fields.Where("sky"), environment);
  if (!fields.IsNull("freeze_effect")) {
    environment.freeze_effect = fields.Unsigned("freeze_effect", kWordMax);
  }
  environment.workshop = fields.Unsigned("workshop", kWordMax);
  environment.trap_level = fields.Unsigned("trap_level", kWordMax);
  WeatherOf(errors, fields.Member("weather"), fields.Where("weather"),
            environment);
  environment.area_map_scene =
      fields.Integer("area_map_scene", kSignedWordMin, kSignedWordMax);
  if (!fields.IsNull("fall_to")) {
    const RoomRef fall = RoomRefOf(errors, fields.Member("fall_to"), references,
                                   fields.Where("fall_to"), 0);
    environment.fall_to = RoomSlotRef{
        .zone = fall.zone, .slot = static_cast<std::uint32_t>(fall.slot)};
  }
  environment.flight_ceiling =
      fields.Integer("flight_ceiling", kSignedWordMin, kSignedWordMax);
  return environment;
}

JsonDocument ContainersJson(std::span<const RoomContainer> containers,
                            const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const RoomContainer& container : containers) {
    json.push_back(ContainerJson(container, references));
  }
  return json;
}

std::vector<RoomContainer> ContainersOf(JsonErrors& errors,
                                        const JsonDocument& json,
                                        const RoomReferences& references,
                                        const std::string& where) {
  std::vector<RoomContainer> containers;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    containers.push_back(
        ContainerOf(errors, array[index], references, At(where, index)));
  }
  return containers;
}

JsonDocument GameplayJson(const RoomGameplay& records,
                          const RoomReferences& references) {
  JsonDocument door_scripts = JsonDocument::array();
  for (const auto& script : records.door_scripts) {
    door_scripts.push_back(ScriptJson(script, references));
  }
  return JsonDocument{
      {"doors", DoorsJson(records.doors, references)},
      {"environment", EnvironmentJson(records.environment, references)},
      {"minimap", MinimapJson(records.minimap, references)},
      {"tiled_background", BackgroundJson(records.tiled_background)},
      {"containers", ContainersJson(records.containers, references)},
      {"sound_effects", SoundJson(records.sound_effects)},
      {"triggers", TriggersJson(records.triggers, references)},
      {"entry_script", ScriptJson(records.entry_script, references)},
      {"door_scripts", door_scripts},
      {"placements", PlacementsJson(records.placements, references)},
      {"loot", LootJson(records.loot, references)}};
}

RoomGameplay GameplayOf(JsonErrors& errors, const JsonDocument& json,
                        const RoomReferences& references,
                        std::string_view where, const ImageFileReader& read) {
  JsonFields fields(errors, json, std::string(where),
                    {"doors", "environment", "minimap", "tiled_background",
                     "containers", "sound_effects", "triggers", "entry_script",
                     "door_scripts", "placements", "loot"});
  RoomGameplay records;
  ReadMembers(errors, fields, references, read, records);
  return records;
}

RoomGameplayImport GameplayImportOf(JsonErrors& errors,
                                    const JsonDocument& json,
                                    std::string_view where) {
  JsonFields fields(errors, json, std::string(where), {"sections"});
  RoomGameplayImport import;
  const std::string sections_at = fields.Where("sections");
  const auto sections = ArrayOf(errors, fields.Member("sections"), sections_at);
  for (std::size_t index = 0; index < sections.size(); ++index) {
    import.sections.push_back(
        SectionImportOf(errors, sections[index], At(sections_at, index)));
  }
  return import;
}

}  // namespace room_gameplay_json

std::expected<JsonDocument, std::string> RoomGameplayJson(
    const RoomGameplay& records, const RoomReferences& references) {
  if (auto valid = ValidateRoomGameplay(records); !valid) {
    return std::unexpected(valid.error());
  }
  for (std::size_t index = 0; index < records.placements.size(); ++index) {
    const auto* enemy =
        std::get_if<RoomEnemyPlacement>(&records.placements[index]);
    if (enemy != nullptr && enemy->enemy != kRoomUntemplatedEnemy &&
        enemy->enemy_id.empty()) {
      return std::unexpected(std::format(
          "placements record {}: zone template {} names no enemy definition; "
          "bind the zone's enemy imports first (BindRoomEnemies)",
          index, enemy->enemy));
    }
  }
  return room_gameplay_json::GameplayJson(records, references);
}

std::expected<RoomGameplay, std::string> RoomGameplayOf(
    const JsonDocument& json, const RoomReferences& references,
    std::string_view where, const ImageFileReader& read) {
  room_gameplay_json::JsonErrors errors;
  RoomGameplay records =
      room_gameplay_json::GameplayOf(errors, json, references, where, read);
  if (errors.Failed()) return std::unexpected(errors.Error());
  if (auto valid = ValidateRoomGameplay(records); !valid) {
    return std::unexpected(std::format("{}: {}", where, valid.error()));
  }
  return records;
}

JsonDocument RoomGameplayImportJson(const RoomGameplayImport& import) {
  JsonDocument sections = JsonDocument::array();
  for (const RoomGameplaySectionImport& section : import.sections) {
    JsonDocument patches = JsonDocument::array();
    for (const RoomGameplayPatch& patch : section.patches) {
      patches.push_back(JsonDocument::array({patch.offset, patch.bits}));
    }
    sections.push_back(
        {{"section", std::string(RoomGameplaySectionName(section.section))},
         {"bytes", section.bytes},
         {"patches", patches}});
  }
  return {{"sections", sections}};
}

std::expected<RoomGameplayImport, std::string> RoomGameplayImportOf(
    const JsonDocument& json, std::string_view where) {
  room_gameplay_json::JsonErrors errors;
  RoomGameplayImport import =
      room_gameplay_json::GameplayImportOf(errors, json, where);
  if (errors.Failed()) return std::unexpected(errors.Error());
  return import;
}

}  // namespace VS::Content
