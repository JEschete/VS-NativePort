#include "Content/ZoneDefinition.hpp"

#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {

struct ReferenceList {
  std::string_view key;
  std::string_view prefix;
  ZoneReferenceKind kind;
  std::vector<std::string> ZoneDefinition::* member;
};

constexpr std::array kLists{
    ReferenceList{"rooms", "room.", ZoneReferenceKind::kRoom,
                  &ZoneDefinition::rooms},
    ReferenceList{"enemies", "enemy.", ZoneReferenceKind::kEnemy,
                  &ZoneDefinition::enemies},
    ReferenceList{"textures", "image.", ZoneReferenceKind::kTexture,
                  &ZoneDefinition::textures},
    ReferenceList{"palettes", "image.", ZoneReferenceKind::kPalette,
                  &ZoneDefinition::palettes},
};

struct AudioReference {
  std::string_view key;
  ZoneReferenceKind kind;
  std::optional<std::string> ZoneDefinition::* member;
};

constexpr std::array kAudio{
    AudioReference{"music", ZoneReferenceKind::kMusic, &ZoneDefinition::music},
    AudioReference{"wave_bank", ZoneReferenceKind::kWaveBank,
                   &ZoneDefinition::wave_bank},
};

bool HasPrefix(std::string_view id, std::string_view prefix) {
  return id.starts_with(prefix) && id.size() > prefix.size() && IsContentId(id);
}

std::expected<void, std::string> ValidateZone(const ZoneDefinition& zone,
                                              std::string_view where) {
  if (!HasPrefix(zone.id, "zone.")) {
    return std::unexpected(std::format("{}: id must name a zone", where));
  }
  for (const auto& list : kLists) {
    std::set<std::string_view> seen;
    const auto& ids = zone.*list.member;
    for (std::size_t index = 0; index < ids.size(); ++index) {
      if (!HasPrefix(ids[index], list.prefix)) {
        return std::unexpected(
            std::format("{}.{}[{}]: expected a {} content id", where, list.key,
                        index, list.prefix));
      }
      if (!seen.insert(ids[index]).second) {
        return std::unexpected(std::format("{}.{}[{}]: duplicate reference {}",
                                           where, list.key, index, ids[index]));
      }
    }
  }
  for (const auto& audio : kAudio) {
    const auto& id = zone.*audio.member;
    const bool native_bank = id && audio.kind == ZoneReferenceKind::kWaveBank &&
                             HasPrefix(*id, "audio.bank.");
    if (id && !IsValidAssetId(*id) && !native_bank) {
      return std::unexpected(std::format(
          "{}.{}: expected a {} identity or null", where, audio.key,
          audio.kind == ZoneReferenceKind::kWaveBank ? "wave-bank"
                                                     : "music asset"));
    }
  }
  return {};
}

std::expected<std::vector<std::string>, std::string> ReadList(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if (!(*value)->is_array()) {
    return std::unexpected(
        std::format("{} must be a list", members.Where(key)));
  }
  std::vector<std::string> ids;
  for (std::size_t index = 0; index < (*value)->size(); ++index) {
    const auto& id = (**value)[index];
    if (!id.is_string()) {
      return std::unexpected(
          std::format("{}[{}] must be a string", members.Where(key), index));
    }
    ids.push_back(id.get<std::string>());
  }
  return ids;
}

std::expected<std::optional<std::string>, std::string> ReadAudio(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::nullopt;
  auto id = members.String(key);
  if (!id) return std::unexpected(id.error());
  return std::optional<std::string>{*std::move(id)};
}

std::expected<void, std::string> ResolveReferences(
    const ZoneDefinition& zone, const ZoneReferenceResolver& resolve,
    std::string_view where) {
  if (!resolve) {
    return std::unexpected(
        std::format("{}: a zone resource resolver is required", where));
  }
  for (const auto& list : kLists) {
    const auto& ids = zone.*list.member;
    for (std::size_t index = 0; index < ids.size(); ++index) {
      if (auto result = resolve(list.kind, ids[index]); !result) {
        return std::unexpected(std::format("{}.{}[{}] ({}): {}", where,
                                           list.key, index, ids[index],
                                           result.error()));
      }
    }
  }
  for (const auto& audio : kAudio) {
    const auto& id = zone.*audio.member;
    if (id) {
      if (auto result = resolve(audio.kind, *id); !result) {
        return std::unexpected(std::format("{}.{} ({}): {}", where, audio.key,
                                           *id, result.error()));
      }
    }
  }
  return {};
}

}  // namespace

std::expected<JsonDocument, std::string> ZoneJson(const ZoneDefinition& zone) {
  if (auto valid = ValidateZone(zone, "zone"); !valid) {
    return std::unexpected(valid.error());
  }
  JsonDocument json = {{"schema", kZoneSchema},
                       {"schema_version", kZoneSchemaVersion},
                       {"id", zone.id}};
  for (const auto& list : kLists) {
    json[std::string(list.key)] = zone.*list.member;
  }
  for (const auto& audio : kAudio) {
    const auto& id = zone.*audio.member;
    json[std::string(audio.key)] =
        id ? JsonDocument(*id) : JsonDocument(nullptr);
  }
  return json;
}

std::expected<ZoneDefinition, std::string> ZoneOf(
    const JsonDocument& json, const ZoneReferenceResolver& resolve,
    std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only =
          members.Only({"schema", "schema_version", "id", "rooms", "enemies",
                        "textures", "palettes", "music", "wave_bank"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto schema =
          CheckJsonSchema(members, where, kZoneSchema, kZoneSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  ZoneDefinition zone;
  zone.id = *std::move(id);
  for (const auto& list : kLists) {
    auto ids = ReadList(members, list.key);
    if (!ids) return std::unexpected(ids.error());
    zone.*list.member = *std::move(ids);
  }
  for (const auto& audio : kAudio) {
    auto reference = ReadAudio(members, audio.key);
    if (!reference) return std::unexpected(reference.error());
    zone.*audio.member = *std::move(reference);
  }
  if (auto valid = ValidateZone(zone, where); !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid = ResolveReferences(zone, resolve, where); !valid) {
    return std::unexpected(valid.error());
  }
  return zone;
}

}  // namespace VS::Content
