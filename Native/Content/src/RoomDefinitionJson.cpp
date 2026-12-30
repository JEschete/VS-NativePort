#include <algorithm>
#include <cstddef>
#include <expected>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"

namespace VS::Content {
namespace {

// The four family members of a room or room import document.
struct FamilyMembers {
  const JsonDocument* geometry = nullptr;
  const JsonDocument* navigation = nullptr;
  const JsonDocument* effects = nullptr;
  const JsonDocument* gameplay = nullptr;
};

// The object member `key` holds; the error names it.
std::expected<const JsonDocument*, std::string> Object(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if (!(*value)->is_object()) {
    return std::unexpected(
        std::format("{}: expected an object", members.Where(key)));
  }
  return *value;
}

std::expected<FamilyMembers, std::string> FamiliesOf(
    const JsonMembers& members) {
  FamilyMembers families;
  for (auto [key, member] : {std::pair{"geometry", &families.geometry},
                             std::pair{"navigation", &families.navigation},
                             std::pair{"effects", &families.effects},
                             std::pair{"gameplay", &families.gameplay}}) {
    auto object = Object(members, key);
    if (!object) return std::unexpected(object.error());
    *member = *object;
  }
  return families;
}

struct RoomMembers {
  std::string id;
  FamilyMembers families;
};

// room.json's members, schema and id, and its families' objects.
std::expected<RoomMembers, std::string> RoomMembersOf(
    const JsonMembers& members, std::string_view where) {
  if (auto only = members.Only({"schema", "schema_version", "id", "geometry",
                                "navigation", "effects", "gameplay"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto schema =
          CheckJsonSchema(members, where, kRoomSchema, kRoomSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  if (!IsContentId(*id)) {
    return std::unexpected(
        std::format("{}: '{}' is not a content id", members.Where("id"), *id));
  }
  auto families = FamiliesOf(members);
  if (!families) return std::unexpected(families.error());
  return RoomMembers{.id = *std::move(id), .families = *families};
}

// The enemy-imports rows a room import records, each naming its enemy.
std::expected<RoomEnemyBindings, std::string> RoomEnemyBindingsOf(
    const JsonMembers& members) {
  auto object = Object(members, "enemy_imports");
  if (!object) return std::unexpected(object.error());
  RoomEnemyBindings bound;
  for (const auto& [row, enemy] : (*object)->items()) {
    const std::string where =
        std::format("{}.{}", members.Where("enemy_imports"), row);
    if (!IsContentId(row)) {
      return std::unexpected(
          std::format("{}: '{}' is not a content id", where, row));
    }
    if (!enemy.is_string() || !IsContentId(enemy.get<std::string>())) {
      return std::unexpected(
          std::format("{}: expected an enemy definition id", where));
    }
    bound.push_back({.row = row, .enemy = enemy.get<std::string>()});
  }
  std::ranges::sort(bound, {}, &RoomEnemyBinding::row);
  return bound;
}

}  // namespace

std::expected<JsonDocument, std::string> RoomJson(
    std::string_view id, const RoomDefinition& room,
    const RoomReferences& references, std::string_view display_name) {
  if (!IsContentId(id)) {
    return std::unexpected(std::format("'{}' is not a content id", id));
  }
  if (auto valid = ValidateRoom(room); !valid) {
    return std::unexpected(std::format("{}: {}", id, valid.error()));
  }
  auto geometry = RoomGeometryJson(room.geometry, references);
  if (!geometry) return std::unexpected(geometry.error());
  auto navigation = RoomNavigationJson(room.navigation, references);
  if (!navigation) return std::unexpected(navigation.error());
  auto effects = RoomEffectsJson(room.effects, references);
  if (!effects) return std::unexpected(effects.error());
  auto gameplay = RoomGameplayJson(room.gameplay, references);
  if (!gameplay) return std::unexpected(gameplay.error());
  JsonDocument json = JsonDocument::object();
  json["schema"] = kRoomSchema;
  json["schema_version"] = kRoomSchemaVersion;
  json["id"] = id;
  if (!display_name.empty()) json[std::string(kDisplayName)] = display_name;
  json["geometry"] = *std::move(geometry);
  json["navigation"] = *std::move(navigation);
  json["effects"] = *std::move(effects);
  json["gameplay"] = *std::move(gameplay);
  return json;
}

std::expected<RoomDocument, std::string> RoomOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::span<const RoomZoneTexture> textures,
    std::string_view where) {
  const JsonMembers members(json, std::string(where));
  auto header = RoomMembersOf(members, where);
  if (!header) return std::unexpected(header.error());
  const FamilyMembers& families = header->families;

  auto geometry = RoomGeometryOf(*families.geometry, references,
                                 members.Where("geometry"), read, textures);
  if (!geometry) return std::unexpected(geometry.error());
  auto navigation =
      RoomNavigationOf(*families.navigation, references, read,
                       geometry->groups.size(), members.Where("navigation"));
  if (!navigation) return std::unexpected(navigation.error());
  auto effects =
      RoomEffectsOf(*families.effects, references, members.Where("effects"));
  if (!effects) return std::unexpected(effects.error());
  auto gameplay = RoomGameplayOf(*families.gameplay, references,
                                 members.Where("gameplay"), read);
  if (!gameplay) return std::unexpected(gameplay.error());

  RoomDocument document{
      .id = std::move(header->id),
      .room = {.geometry = *std::move(geometry),
               .navigation = *std::move(navigation),
               .effects = *std::move(effects),
               .gameplay = *std::move(gameplay)},
  };
  if (auto valid = ValidateRoom(document.room); !valid) {
    return std::unexpected(std::format("{}: {}", where, valid.error()));
  }
  return document;
}

std::expected<SaveRoom, std::string> SaveRoomOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  auto header = RoomMembersOf(members, where);
  if (!header) return std::unexpected(header.error());
  const JsonMembers gameplay(*header->families.gameplay,
                             members.Where("gameplay"));
  auto field = gameplay.Get("environment");
  if (!field) return std::unexpected(field.error());
  room_gameplay_json::JsonErrors errors;
  auto environment = room_gameplay_json::EnvironmentOf(
      errors, **field, references, gameplay.Where("environment"));
  if (errors.Failed()) return std::unexpected(errors.Error());
  const auto placements = gameplay.Get("placements");
  if (!placements) return std::unexpected(placements.error());
  if (!(*placements)->is_array() ||
      !std::ranges::all_of(**placements, [](const auto& placement) {
        return placement.is_object() && placement.contains("kind") &&
               (placement.at("kind") == "enemy" ||
                placement.at("kind") == "object");
      })) {
    return std::unexpected(gameplay.Where("placements") +
                           ": invalid placement list");
  }
  auto navigation = RoomNavigationOf(
      *header->families.navigation, references, read,
      std::numeric_limits<std::size_t>::max(), members.Where("navigation"));
  if (!navigation) return std::unexpected(navigation.error());
  return SaveRoom{std::move(header->id), *std::move(navigation),
                  std::move(environment), (*placements)->size()};
}

std::expected<RoomRecordsDocument, std::string> RoomRecordsOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  auto header = RoomMembersOf(members, where);
  if (!header) return std::unexpected(header.error());
  const FamilyMembers& families = header->families;
  // No geometry is read, so no group index is out of range here.
  constexpr std::size_t kUncheckedGroups =
      std::numeric_limits<std::size_t>::max();
  auto navigation =
      RoomNavigationOf(*families.navigation, references, read, kUncheckedGroups,
                       members.Where("navigation"));
  if (!navigation) return std::unexpected(navigation.error());
  auto gameplay = RoomGameplayOf(*families.gameplay, references,
                                 members.Where("gameplay"), read);
  if (!gameplay) return std::unexpected(gameplay.error());
  return RoomRecordsDocument{.id = std::move(header->id),
                             .navigation = *std::move(navigation),
                             .gameplay = *std::move(gameplay)};
}

std::expected<std::vector<ImageFile>, std::string> RoomFiles(
    const RoomDefinition& room, const RoomReferences& references,
    const RoomGeometryGltfSpec& spec) {
  auto files = RoomGeometryFiles(room.geometry, references, spec);
  if (!files) return std::unexpected(files.error());
  auto collision = RoomNavigationFiles(room.navigation);
  if (!collision) return std::unexpected(collision.error());
  for (ImageFile& file : *collision) files->push_back(std::move(file));
  return files;
}

JsonDocument RoomImportJson(const JsonSource& source, const RoomImport& import,
                            const RoomEnemyBindings& enemy_imports) {
  JsonDocument json = JsonDocument::object();
  json["schema"] = kRoomImportSchema;
  json["schema_version"] = kRoomImportSchemaVersion;
  json["source"] = source.source;
  json["source_sha256"] = source.source_sha256;
  JsonDocument bound = JsonDocument::object();
  for (const RoomEnemyBinding& binding : enemy_imports) {
    bound[binding.row] = binding.enemy;
  }
  json["enemy_imports"] = std::move(bound);
  json["geometry"] = RoomGeometryImportJson(import.geometry);
  json["navigation"] = RoomNavigationImportJson(import.navigation);
  json["effects"] = RoomEffectsImportJson(import.effects);
  json["gameplay"] = RoomGameplayImportJson(import.gameplay);
  return json;
}

std::expected<RoomImportDocument, std::string> RoomImportOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "source",
                                "source_sha256", "enemy_imports", "geometry",
                                "navigation", "effects", "gameplay"});
      !only) {
    return std::unexpected(only.error());
  }
  auto source =
      JsonSourceOf(members, where, kRoomImportSchema, kRoomImportSchemaVersion);
  if (!source) return std::unexpected(source.error());
  auto enemy_imports = RoomEnemyBindingsOf(members);
  if (!enemy_imports) return std::unexpected(enemy_imports.error());
  auto families = FamiliesOf(members);
  if (!families) return std::unexpected(families.error());

  auto geometry =
      RoomGeometryImportOf(*families->geometry, members.Where("geometry"));
  if (!geometry) return std::unexpected(geometry.error());
  auto navigation = RoomNavigationImportOf(*families->navigation,
                                           members.Where("navigation"));
  if (!navigation) return std::unexpected(navigation.error());
  auto effects =
      RoomEffectsImportOf(*families->effects, members.Where("effects"));
  if (!effects) return std::unexpected(effects.error());
  auto gameplay =
      RoomGameplayImportOf(*families->gameplay, members.Where("gameplay"));
  if (!gameplay) return std::unexpected(gameplay.error());
  return RoomImportDocument{
      .source = *std::move(source),
      .import = {.geometry = *std::move(geometry),
                 .navigation = *std::move(navigation),
                 .effects = *std::move(effects),
                 .gameplay = *std::move(gameplay)},
      .enemy_imports = *std::move(enemy_imports),
  };
}

}  // namespace VS::Content
