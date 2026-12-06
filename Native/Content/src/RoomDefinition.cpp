#include "Content/RoomDefinition.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/BackgroundLayout.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/FieldLocationCatalog.hpp"

namespace VS::Content {
namespace {

// Room sections no reader in the game consumes; the corpus holds none.
constexpr std::array kUnownedSections{
    MpdRoomSection::kSection8,  MpdRoomSection::kRoomCode,
    MpdRoomSection::kSection15, MpdRoomSection::kSection16,
    MpdRoomSection::kSection17,
};

std::expected<void, std::string> CheckRoomSections(const MpdFile& file) {
  if (!file.room) return {};
  if (std::ranges::all_of(*file.room, [](const MpdSectionBytes& section) {
        return section.empty();
      })) {
    return std::unexpected(
        "the room data holds no section; only a placeholder has no room "
        "data, and it has no room sections at all");
  }
  for (const MpdRoomSection section : kUnownedSections) {
    const auto& bytes = file.room->at(static_cast<std::size_t>(section));
    if (!bytes.empty()) {
      return std::unexpected(
          std::format("room section {} holds {} bytes; no record reads it",
                      MpdRoomSectionName(section), bytes.size()));
    }
  }
  return {};
}

std::expected<void, std::string> Bind(RoomReferences& references,
                                      std::string_view domain,
                                      std::int64_t legacy,
                                      const std::string& id) {
  return references.Add(domain, legacy, id);
}

}  // namespace

std::expected<RoomDecoded, std::string> DecodeRoom(
    const MpdFile& file, std::span<const RoomBackgroundId> backgrounds) {
  if (auto sections = CheckRoomSections(file); !sections) {
    return std::unexpected(sections.error());
  }
  auto geometry = DecodeRoomGeometry(file);
  if (!geometry) return std::unexpected(geometry.error());
  auto navigation = DecodeRoomNavigation(file);
  if (!navigation) return std::unexpected(navigation.error());
  auto effects = DecodeRoomEffects(file);
  if (!effects) return std::unexpected(effects.error());
  auto gameplay = DecodeRoomGameplay(file, backgrounds);
  if (!gameplay) return std::unexpected(gameplay.error());
  RoomDecoded decoded{
      .room = {.geometry = std::move(geometry->records),
               .navigation = std::move(navigation->records),
               .effects = std::move(effects->records),
               .gameplay = std::move(gameplay->records)},
      .import = {.geometry = std::move(geometry->import),
                 .navigation = std::move(navigation->import),
                 .effects = std::move(effects->import),
                 .gameplay = std::move(gameplay->import)},
  };
  if (auto valid = ValidateRoom(decoded.room); !valid) {
    return std::unexpected(valid.error());
  }
  return decoded;
}

std::expected<void, std::string> ValidateRoom(const RoomDefinition& room) {
  if (auto valid = ValidateRoomGeometry(room.geometry); !valid) {
    return valid;
  }
  if (auto valid =
          ValidateRoomNavigation(room.navigation, room.geometry.groups.size());
      !valid) {
    return valid;
  }
  const RoomGeometryLayout layout = RoomGeometryLayoutOf(room.geometry);
  if (auto valid = ValidateRoomEffects(room.effects, &layout); !valid) {
    return valid;
  }
  return ValidateRoomGameplay(room.gameplay);
}

std::expected<MpdFile, std::string> EncodeRoom(
    const RoomDefinition& room, const RoomImport* import,
    std::span<const RoomBackgroundId> backgrounds) {
  if (auto valid = ValidateRoom(room); !valid) {
    return std::unexpected(valid.error());
  }
  MpdFile file;
  if (auto put = EncodeRoomGeometry(
          room.geometry, import != nullptr ? &import->geometry : nullptr, file);
      !put) {
    return std::unexpected(put.error());
  }
  if (auto put = EncodeRoomNavigation(
          room.navigation, import != nullptr ? &import->navigation : nullptr,
          file);
      !put) {
    return std::unexpected(put.error());
  }
  if (auto put = EncodeRoomEffects(
          room.effects, import != nullptr ? &import->effects : nullptr,
          RoomGeometryLayoutOf(room.geometry), file);
      !put) {
    return std::unexpected(put.error());
  }
  if (auto put = EncodeRoomGameplay(
          room.gameplay, import != nullptr ? &import->gameplay : nullptr, file,
          backgrounds);
      !put) {
    return std::unexpected(put.error());
  }
  return file;
}

RoomEffectTarget RoomEffectTargetOf(const RoomEffects& effects,
                                    std::uint32_t number) {
  if (number < effects.texture_effects.size()) {
    return {.kind = RoomEffectKind::kTextureEffect, .index = number};
  }
  if (number >= kRoomEffectScriptBase &&
      number - kRoomEffectScriptBase < effects.effect_scripts.size()) {
    return {.kind = RoomEffectKind::kScript,
            .index = number - kRoomEffectScriptBase};
  }
  return {};
}

std::expected<RoomReferences, std::string> RoomReferencesOf(
    const RoomCatalogs& catalogs, std::string_view room_id) {
  RoomReferences references;
  const ZoneRecord* home = nullptr;
  for (const ZoneRecord& zone : catalogs.zones) {
    const auto number = FieldZoneNumber(zone.id);
    if (!number) {
      return std::unexpected(
          std::format("zone {} has no zone number", zone.id));
    }
    for (std::size_t slot = 0; slot < zone.rooms.size(); ++slot) {
      const std::string& room = zone.rooms[slot];
      if (room.empty()) continue;
      if (std::cmp_greater(slot, kRoomSlotLimit)) {
        return std::unexpected(
            std::format("zone {} holds room {} in slot {}, past {}", zone.id,
                        room, slot, kRoomSlotLimit));
      }
      const std::int64_t key =
          RoomZoneRoomKey(*number, static_cast<std::uint32_t>(slot));
      if (auto bound = Bind(references, kRoomZoneRoomDomain, key, room);
          !bound) {
        return std::unexpected(bound.error());
      }
      if (room == room_id) home = &zone;
    }
  }
  for (const ItemDefinition& item : catalogs.items) {
    if (auto bound = Bind(references, kRoomItemDomain, item.legacy_id, item.id);
        !bound) {
      return std::unexpected(bound.error());
    }
  }
  for (const auto& [key, id] : catalogs.backgrounds) {
    if (auto bound = Bind(references, kRoomBackgroundDomain, key, id); !bound) {
      return std::unexpected(bound.error());
    }
  }
  for (std::size_t number = 0; number < catalogs.actions.size(); ++number) {
    const std::string& id = catalogs.actions[number];
    if (id.empty()) continue;
    if (auto bound = Bind(references, kRoomActionDomain,
                          static_cast<std::int64_t>(number), id);
        !bound) {
      return std::unexpected(bound.error());
    }
  }
  if (home == nullptr) return references;
  for (std::size_t slot = 0; slot < home->enemies.size(); ++slot) {
    if (auto bound =
            Bind(references, kRoomEnemyDomain, static_cast<std::int64_t>(slot),
                 home->enemies[slot].id);
        !bound) {
      return std::unexpected(bound.error());
    }
  }
  for (std::size_t index = 0; index < home->textures.size(); ++index) {
    if (auto bound =
            Bind(references, kRoomImageDomain, static_cast<std::int64_t>(index),
                 home->textures[index]);
        !bound) {
      return std::unexpected(bound.error());
    }
  }
  return references;
}

std::expected<std::vector<RoomBackgroundId>, std::string> RoomBackgroundIdsOf(
    std::span<const DataStore::Entry> entries,
    const ConversionManifest& manifest) {
  std::vector<RoomBackgroundId> ids;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter != kFarConverterName || !output.alias_of.empty()) {
      continue;
    }
    const auto entry =
        std::ranges::find(entries, output.source, &DataStore::Entry::path);
    if (entry == entries.end()) {
      return std::unexpected(std::format(
          "background {}: no extracted file is {}", output.id, output.source));
    }
    ids.emplace_back(
        RoomBackgroundKey(entry->lba,
                          entry->SectorCount() * DataStore::kDataSectorBytes),
        output.id);
  }
  return ids;
}

std::expected<std::string, std::string> RoomDirectoryOf(
    std::string_view room_id) {
  const std::string_view slug = room_id.starts_with(kRoomIdPrefix)
                                    ? room_id.substr(kRoomIdPrefix.size())
                                    : std::string_view{};
  const bool valid = !slug.empty() && slug.front() != '-' &&
                     slug.back() != '-' &&
                     std::ranges::all_of(slug, [](char value) {
                       return (value >= 'a' && value <= 'z') ||
                              (value >= '0' && value <= '9') || value == '-';
                     });
  if (!valid) {
    return std::unexpected(std::format("'{}' is not a room id", room_id));
  }
  return std::format("{}/{}", kRoomDirectory, slug);
}

std::expected<std::string, std::string> RoomBoundImageDirectory(
    std::string_view zone_id) {
  auto location = ZoneTextureLocationOf(ZoneTextureId(zone_id, 0));
  if (!location) {
    return std::unexpected(std::format("'{}' is not a zone id", zone_id));
  }
  return std::format("{}/{}", location->directory, kRoomBoundDirectory);
}

}  // namespace VS::Content
