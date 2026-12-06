#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/MpdFields.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomReferences.hpp"

// Doors, environment, containers and the tiled background: fixed-size
// records (Field/Mpd.hpp, Items/ItemRecords.hpp TreasureChest).
namespace VS::Content::room_gameplay {
namespace {

using mpd::PutU16;
using mpd::PutU32;
using mpd::PutU8;
using mpd::S16;
using mpd::S32;
using mpd::U16;
using mpd::U32;
using mpd::U8;

// MpdDoorRecord.
constexpr std::size_t kDoorBytes = 12;
constexpr std::size_t kDoorTileAt = 2;
constexpr std::size_t kDoorEntryAt = 4;
constexpr std::size_t kDoorFlagAt = 6;
constexpr std::size_t kDoorMinimapAt = 8;
constexpr unsigned kTileBits = 5;
constexpr unsigned kTileZShift = 5;
constexpr unsigned kLayerShift = 10;
constexpr unsigned kLayerBits = 3;
constexpr unsigned kSurfaceShift = 13;
constexpr unsigned kSurfaceBits = 3;
constexpr unsigned kFlagValueBits = 8;
constexpr unsigned kEntryXShift = 8;
constexpr unsigned kFacingShift = 13;
constexpr unsigned kFacingBits = 2;
constexpr unsigned kStepShift = 15;
constexpr unsigned kFlagIdBits = 10;
constexpr unsigned kEntryZShift = 10;
constexpr unsigned kWalksInShift = 15;
constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kSignedHalfMin = -0x8000;
constexpr std::int64_t kSignedHalfMax = 0x7FFF;
constexpr std::int64_t kSignedWordMax = 0x7FFFFFFF;
constexpr std::int64_t kSignedWordMin = -0x80000000LL;

// MpdEnvironment.
constexpr std::size_t kEnvironmentBytes = 0x58;
constexpr std::size_t kSkyRotationAt = 0x14;
constexpr std::size_t kFreezeAt = 0x2C;
constexpr std::size_t kWorkshopAt = 0x30;
constexpr std::size_t kTrapLevelAt = 0x32;
constexpr std::size_t kWeatherKindAt = 0x34;
constexpr std::size_t kWindDirectionAt = 0x36;
constexpr std::size_t kIntensityAt = 0x3C;
constexpr std::size_t kWindElevationAt = 0x42;
// Origin x, origin z, end x and end z.
constexpr std::size_t kWeatherAreaAt = 0x48;
constexpr std::size_t kWeatherOriginZAt = kWeatherAreaAt + mpd::kHalfBytes;
constexpr std::size_t kWeatherEndXAt = kWeatherAreaAt + (2 * mpd::kHalfBytes);
constexpr std::size_t kWeatherEndZAt = kWeatherAreaAt + (3 * mpd::kHalfBytes);
constexpr std::size_t kSceneAt = 0x50;
constexpr std::size_t kFallZoneAt = 0x52;
constexpr std::size_t kFallRoomAt = 0x54;
constexpr std::size_t kFlightCeilingAt = 0x56;
constexpr std::uint8_t kLastWeatherKind = 4;
constexpr std::int32_t kNoFall = -1;

// TreasureChest.
constexpr std::size_t kContainerBytes = 0x234;
constexpr std::size_t kContainerLidAt = 0x06;
constexpr std::size_t kContainerOpenAt = 0x08;
constexpr std::size_t kContainerLockAt = 0x0C;
constexpr std::size_t kContainerItemAt = 0x0E;
constexpr std::size_t kContainerFlagAt = 0x10;
constexpr std::size_t kContainerFacingAt = 0x12;
constexpr std::size_t kContainerLootAt = 0x14;
constexpr std::uint8_t kLastLockLevel = 3;
constexpr std::size_t kContainerFields = 8;

// The tiled background section: the FAR layout's disc file entry.
constexpr std::size_t kTiledBackgroundBytes = 0x8C;
constexpr std::size_t kFarFileAt = 0x84;
constexpr std::int64_t kFarBytesMask = 0xFFFFFFFF;

std::string DoorWhere(std::size_t index) {
  return std::format("doors record {}", index);
}

RoomDoor DoorAt(ByteSpan record) {
  const std::uint32_t tile = U16(record, kDoorTileAt);
  const std::uint32_t entry = U16(record, kDoorEntryAt);
  const std::uint32_t flag = U16(record, kDoorFlagAt);
  return {.tile_x = Field(tile, 0, kTileBits),
          .tile_z = Field(tile, kTileZShift, kTileBits),
          .floor_layer = Field(tile, kLayerShift, kLayerBits),
          .target = {.zone = U8(record, 0), .slot = U8(record, 1)},
          .required_flag = Field(flag, 0, kFlagIdBits),
          .required_flag_value = Field(entry, 0, kFlagValueBits),
          .entry_tile_x = Field(entry, kEntryXShift, kTileBits),
          .entry_tile_z = Field(flag, kEntryZShift, kTileBits),
          .entry_surface = Field(tile, kSurfaceShift, kSurfaceBits),
          .entry_facing = Field(entry, kFacingShift, kFacingBits),
          .entry_step = Field(entry, kStepShift, 1) != 0,
          .walks_in = Field(flag, kWalksInShift, 1) != 0,
          .minimap_door = U8(record, kDoorMinimapAt)};
}

std::expected<void, std::string> CheckDoor(const RoomDoor& door,
                                           const std::string& where) {
  constexpr std::int64_t kTileMax = (1 << kTileBits) - 1;
  const struct {
    std::string_view name;
    std::uint32_t value;
    std::int64_t max;
  } fields[] = {
      {"tile x", door.tile_x, kTileMax},
      {"tile z", door.tile_z, kTileMax},
      {"floor layer", door.floor_layer, (1 << kLayerBits) - 1},
      {"target zone", door.target.zone, kByteMax},
      {"target slot", door.target.slot, kByteMax},
      {"required flag", door.required_flag, (1 << kFlagIdBits) - 1},
      {"required flag value", door.required_flag_value, kByteMax},
      {"entry tile x", door.entry_tile_x, kTileMax},
      {"entry tile z", door.entry_tile_z, kTileMax},
      {"entry surface", door.entry_surface, (1 << kSurfaceBits) - 1},
      {"entry facing", door.entry_facing, (1 << kFacingBits) - 1},
      {"minimap door", door.minimap_door, kByteMax},
  };
  for (const auto& field : fields) {
    if (auto fits = CheckFits(where, field.name, field.value, 0, field.max);
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutDoor(const RoomDoor& door, std::span<std::byte> record) {
  PutU8(record, 0, static_cast<std::uint8_t>(door.target.zone));
  PutU8(record, 1, static_cast<std::uint8_t>(door.target.slot));
  PutU16(record, kDoorTileAt,
         static_cast<std::uint16_t>(door.tile_x | (door.tile_z << kTileZShift) |
                                    (door.floor_layer << kLayerShift) |
                                    (door.entry_surface << kSurfaceShift)));
  PutU16(record, kDoorEntryAt,
         static_cast<std::uint16_t>(
             door.required_flag_value | (door.entry_tile_x << kEntryXShift) |
             (door.entry_facing << kFacingShift) |
             (static_cast<std::uint32_t>(door.entry_step) << kStepShift)));
  PutU16(record, kDoorFlagAt,
         static_cast<std::uint16_t>(
             door.required_flag | (door.entry_tile_z << kEntryZShift) |
             (static_cast<std::uint32_t>(door.walks_in) << kWalksInShift)));
  PutU8(record, kDoorMinimapAt, static_cast<std::uint8_t>(door.minimap_door));
}

RoomWeatherDrift DriftAt(ByteSpan section, std::size_t at) {
  return {.base = S16(section, at),
          .limit = S16(section, at + mpd::kHalfBytes),
          .interval = static_cast<std::uint32_t>(static_cast<std::uint16_t>(
              S16(section, at + 2 * mpd::kHalfBytes)))};
}

std::expected<void, std::string> CheckDrift(const RoomWeatherDrift& drift,
                                            std::string_view name) {
  const std::string where = std::format("environment {}", name);
  if (auto fits =
          CheckFits(where, "base", drift.base, kSignedHalfMin, kSignedHalfMax);
      !fits) {
    return fits;
  }
  if (auto fits = CheckFits(where, "limit", drift.limit, kSignedHalfMin,
                            kSignedHalfMax);
      !fits) {
    return fits;
  }
  return CheckFits(where, "interval", drift.interval, 0, kSignedHalfMax);
}

void PutDrift(const RoomWeatherDrift& drift, std::span<std::byte> section,
              std::size_t at) {
  PutU16(section, at, static_cast<std::uint16_t>(drift.base));
  PutU16(section, at + mpd::kHalfBytes,
         static_cast<std::uint16_t>(drift.limit));
  PutU16(section, at + 2 * mpd::kHalfBytes,
         static_cast<std::uint16_t>(drift.interval));
}

std::expected<std::optional<RoomSlotRef>, std::string> FallAt(
    ByteSpan section) {
  const std::int32_t zone = S16(section, kFallZoneAt);
  const std::int32_t room = S16(section, kFallRoomAt);
  // RoomFallDestination: (zone << 16) | room, none when 0 or -1.
  if ((zone == 0 && room == 0) || room == kNoFall) return std::nullopt;
  if (zone < 0 || room < 0) {
    return std::unexpected(std::format(
        "environment: fall destination ({}, {}) is not a room", zone, room));
  }
  return RoomSlotRef{.zone = static_cast<std::uint32_t>(zone),
                     .slot = static_cast<std::uint32_t>(room)};
}

std::expected<RoomEnvironment, std::string> EnvironmentAt(ByteSpan section) {
  RoomEnvironment environment;
  for (std::size_t band = 0; band < kRoomSkyBands; ++band) {
    const std::size_t at = band * mpd::kWordBytes;
    environment.sky.at(band) = {.red = U8(section, at),
                                .green = U8(section, at + 1),
                                .blue = U8(section, at + 2)};
  }
  for (std::size_t axis = 0; axis < environment.sky_rotation.size(); ++axis) {
    environment.sky_rotation.at(axis) =
        S32(section, kSkyRotationAt + axis * mpd::kWordBytes);
  }
  if (const std::int32_t freeze = S32(section, kFreezeAt); freeze >= 0) {
    environment.freeze_effect = static_cast<std::uint32_t>(freeze);
  }
  environment.workshop = U8(section, kWorkshopAt);
  environment.trap_level = U8(section, kTrapLevelAt);
  const std::int32_t weather = S16(section, kWeatherKindAt);
  if (weather < 0 || weather > kLastWeatherKind) {
    return std::unexpected(
        std::format("environment: weather kind {} is unknown", weather));
  }
  environment.weather = static_cast<RoomWeatherKind>(weather);
  environment.wind_direction = DriftAt(section, kWindDirectionAt);
  environment.intensity = DriftAt(section, kIntensityAt);
  environment.wind_elevation = DriftAt(section, kWindElevationAt);
  environment.weather_area = {.origin_x = S16(section, kWeatherAreaAt),
                              .origin_z = S16(section, kWeatherOriginZAt),
                              .end_x = S16(section, kWeatherEndXAt),
                              .end_z = S16(section, kWeatherEndZAt)};
  environment.area_map_scene = S16(section, kSceneAt);
  auto fall = FallAt(section);
  if (!fall) return std::unexpected(fall.error());
  environment.fall_to = *fall;
  environment.flight_ceiling = S16(section, kFlightCeilingAt);
  return environment;
}

std::expected<void, std::string> CheckEnvironment(
    const RoomEnvironment& environment) {
  constexpr std::string_view kWhere = "environment";
  const auto& area = environment.weather_area;
  const struct {
    std::string_view name;
    std::int64_t value;
    std::int64_t min;
    std::int64_t max;
  } fields[] = {
      {"sky rotation x", environment.sky_rotation[0], kSignedWordMin,
       kSignedWordMax},
      {"sky rotation y", environment.sky_rotation[1], kSignedWordMin,
       kSignedWordMax},
      {"sky rotation z", environment.sky_rotation[2], kSignedWordMin,
       kSignedWordMax},
      {"freeze effect", environment.freeze_effect.value_or(0), 0,
       kSignedWordMax},
      {"workshop", environment.workshop, 0, kByteMax},
      {"trap level", environment.trap_level, 0, kByteMax},
      {"weather area origin x", area.origin_x, kSignedHalfMin, kSignedHalfMax},
      {"weather area origin z", area.origin_z, kSignedHalfMin, kSignedHalfMax},
      {"weather area end x", area.end_x, kSignedHalfMin, kSignedHalfMax},
      {"weather area end z", area.end_z, kSignedHalfMin, kSignedHalfMax},
      {"area map scene", environment.area_map_scene, kSignedHalfMin,
       kSignedHalfMax},
      {"fall zone", environment.fall_to ? environment.fall_to->zone : 0, 0,
       kSignedHalfMax},
      {"fall slot", environment.fall_to ? environment.fall_to->slot : 0, 0,
       kSignedHalfMax},
      {"flight ceiling", environment.flight_ceiling, kSignedHalfMin,
       kSignedHalfMax},
  };
  for (const auto& field : fields) {
    if (auto fits =
            CheckFits(kWhere, field.name, field.value, field.min, field.max);
        !fits) {
      return fits;
    }
  }
  if (auto drift = CheckDrift(environment.wind_direction, "wind direction");
      !drift) {
    return drift;
  }
  if (auto drift = CheckDrift(environment.intensity, "intensity"); !drift) {
    return drift;
  }
  return CheckDrift(environment.wind_elevation, "wind elevation");
}

void PutEnvironment(const RoomEnvironment& environment,
                    std::span<std::byte> section) {
  for (std::size_t band = 0; band < kRoomSkyBands; ++band) {
    const RoomSkyColor& color = environment.sky.at(band);
    const std::size_t at = band * mpd::kWordBytes;
    PutU8(section, at, color.red);
    PutU8(section, at + 1, color.green);
    PutU8(section, at + 2, color.blue);
  }
  for (std::size_t axis = 0; axis < environment.sky_rotation.size(); ++axis) {
    PutU32(section, kSkyRotationAt + axis * mpd::kWordBytes,
           static_cast<std::uint32_t>(environment.sky_rotation.at(axis)));
  }
  PutU32(section, kFreezeAt,
         environment.freeze_effect ? *environment.freeze_effect
                                   : static_cast<std::uint32_t>(kNoFall));
  PutU8(section, kWorkshopAt, static_cast<std::uint8_t>(environment.workshop));
  PutU8(section, kTrapLevelAt,
        static_cast<std::uint8_t>(environment.trap_level));
  PutU16(section, kWeatherKindAt,
         static_cast<std::uint16_t>(environment.weather));
  PutDrift(environment.wind_direction, section, kWindDirectionAt);
  PutDrift(environment.intensity, section, kIntensityAt);
  PutDrift(environment.wind_elevation, section, kWindElevationAt);
  const RoomWeatherArea& area = environment.weather_area;
  PutU16(section, kWeatherAreaAt, static_cast<std::uint16_t>(area.origin_x));
  PutU16(section, kWeatherOriginZAt, static_cast<std::uint16_t>(area.origin_z));
  PutU16(section, kWeatherEndXAt, static_cast<std::uint16_t>(area.end_x));
  PutU16(section, kWeatherEndZAt, static_cast<std::uint16_t>(area.end_z));
  PutU16(section, kSceneAt,
         static_cast<std::uint16_t>(environment.area_map_scene));
  const auto& fall = environment.fall_to;
  PutU16(section, kFallZoneAt,
         static_cast<std::uint16_t>(fall ? fall->zone : kNoFall));
  PutU16(section, kFallRoomAt,
         static_cast<std::uint16_t>(fall ? fall->slot : kNoFall));
  PutU16(section, kFlightCeilingAt,
         static_cast<std::uint16_t>(environment.flight_ceiling));
}

std::expected<RoomContainer, std::string> ContainerAt(ByteSpan record,
                                                      std::size_t index) {
  const std::string where = std::format("containers record {}", index);
  for (std::size_t at = kContainerOpenAt; at < kContainerLockAt; ++at) {
    if (U8(record, at) != 0) {
      return std::unexpected(std::format(
          "{}: open and toggle state are runtime state, not authored", where));
    }
  }
  for (std::size_t at = kContainerLootAt; at < kContainerBytes; ++at) {
    if (U8(record, at) != 0) {
      return std::unexpected(
          std::format("{}: embedded loot is not authored", where));
    }
  }
  const std::int32_t lock = S16(record, kContainerLockAt);
  if (lock < 0 || lock > kLastLockLevel) {
    return std::unexpected(
        std::format("{}: lock level {} is unknown", where, lock));
  }
  const std::int32_t item = S16(record, kContainerItemAt);
  const std::int32_t flag = S16(record, kContainerFlagAt);
  const std::int32_t lid = S16(record, mpd::kHalfBytes * 3);
  if (item < 0 || flag < 0 || lid < 0) {
    return std::unexpected(std::format(
        "{}: lid rotation, required item and opened flag must not be "
        "negative",
        where));
  }
  const auto kind = static_cast<RoomContainerLock>(lock);
  const bool keyed =
      kind == RoomContainerLock::kKey || kind == RoomContainerLock::kSigil;
  return RoomContainer{
      .tile_x = S16(record, 0),
      .tile_z = S16(record, mpd::kHalfBytes),
      .layer = S16(record, 2 * mpd::kHalfBytes),
      .lid_rotation = static_cast<std::uint32_t>(lid),
      .lock = kind,
      .required_item = keyed ? static_cast<std::uint32_t>(item) : 0,
      .kind = static_cast<std::uint32_t>(flag) < kRoomFirstStorageLocation
                  ? RoomContainerKind::kLootChest
                  : RoomContainerKind::kStorage,
      .opened_flag = static_cast<std::uint32_t>(flag),
      .facing = S16(record, kContainerFacingAt)};
}

struct ContainerField {
  std::string_view name;
  std::int64_t value;
  std::int64_t min;
  std::size_t at;
};

std::array<ContainerField, kContainerFields> ContainerFields(
    const RoomContainer& container) {
  return {{
      {"tile x", container.tile_x, kSignedHalfMin, 0},
      {"tile z", container.tile_z, kSignedHalfMin, mpd::kHalfBytes},
      {"layer", container.layer, kSignedHalfMin, 2 * mpd::kHalfBytes},
      {"lid rotation", container.lid_rotation, 0, kContainerLidAt},
      {"lock", static_cast<std::int64_t>(container.lock), 0, kContainerLockAt},
      {"required item", container.required_item, 0, kContainerItemAt},
      {"opened flag", container.opened_flag, 0, kContainerFlagAt},
      {"facing", container.facing, kSignedHalfMin, kContainerFacingAt},
  }};
}

// The chest's fields are signed halfwords (Items::TreasureChest).
std::expected<void, std::string> CheckContainer(const RoomContainer& container,
                                                std::size_t index) {
  const std::string where = std::format("containers record {}", index);
  for (const ContainerField& field : ContainerFields(container)) {
    if (auto fits = CheckFits(where, field.name, field.value, field.min,
                              kSignedHalfMax);
        !fits) {
      return fits;
    }
  }
  return {};
}

void PutContainer(const RoomContainer& container, std::span<std::byte> record) {
  for (const ContainerField& field : ContainerFields(container)) {
    PutU16(record, field.at, static_cast<std::uint16_t>(field.value));
  }
}

}  // namespace

std::expected<void, std::string> CheckRecordDomains(
    const RoomGameplay& records) {
  for (std::size_t index = 0; index < records.doors.size(); ++index) {
    if (auto fits = CheckDoor(records.doors[index], DoorWhere(index)); !fits) {
      return fits;
    }
  }
  if (records.environment) {
    if (auto fits = CheckEnvironment(*records.environment); !fits) {
      return fits;
    }
  }
  for (std::size_t index = 0; index < records.containers.size(); ++index) {
    if (auto fits = CheckContainer(records.containers[index], index); !fits) {
      return fits;
    }
  }
  return {};
}

std::expected<std::vector<RoomDoor>, std::string> DecodeDoors(
    ByteSpan section) {
  if (section.size() % kDoorBytes != 0) {
    return std::unexpected(std::format(
        "doors: {} bytes are not whole 12-byte records", section.size()));
  }
  std::vector<RoomDoor> doors;
  for (std::size_t at = 0; at < section.size(); at += kDoorBytes) {
    doors.push_back(DoorAt(section.subspan(at, kDoorBytes)));
  }
  return doors;
}

std::expected<Bytes, std::string> EncodeDoors(std::span<const RoomDoor> doors) {
  Bytes section(doors.size() * kDoorBytes);
  for (std::size_t index = 0; index < doors.size(); ++index) {
    if (auto fits = CheckDoor(doors[index], DoorWhere(index)); !fits) {
      return std::unexpected(fits.error());
    }
    PutDoor(doors[index],
            std::span(section).subspan(index * kDoorBytes, kDoorBytes));
  }
  return section;
}

std::expected<std::optional<RoomEnvironment>, std::string> DecodeEnvironment(
    ByteSpan section) {
  if (section.empty()) return std::nullopt;
  if (section.size() != kEnvironmentBytes) {
    return std::unexpected(std::format(
        "environment: {} bytes are not one 0x58-byte record", section.size()));
  }
  auto environment = EnvironmentAt(section);
  if (!environment) return std::unexpected(environment.error());
  return *environment;
}

std::expected<Bytes, std::string> EncodeEnvironment(
    const std::optional<RoomEnvironment>& environment) {
  if (!environment) return Bytes{};
  if (auto fits = CheckEnvironment(*environment); !fits) {
    return std::unexpected(fits.error());
  }
  Bytes section(kEnvironmentBytes);
  PutEnvironment(*environment, section);
  return section;
}

std::expected<std::vector<RoomContainer>, std::string> DecodeContainers(
    ByteSpan section) {
  if (section.size() % kContainerBytes != 0) {
    return std::unexpected(
        std::format("containers: {} bytes are not whole 0x234-byte records",
                    section.size()));
  }
  std::vector<RoomContainer> containers;
  for (std::size_t at = 0; at < section.size(); at += kContainerBytes) {
    auto container =
        ContainerAt(section.subspan(at, kContainerBytes), containers.size());
    if (!container) return std::unexpected(container.error());
    containers.push_back(*container);
  }
  return containers;
}

std::expected<Bytes, std::string> EncodeContainers(
    std::span<const RoomContainer> containers) {
  Bytes section(containers.size() * kContainerBytes);
  for (std::size_t index = 0; index < containers.size(); ++index) {
    if (auto fits = CheckContainer(containers[index], index); !fits) {
      return std::unexpected(fits.error());
    }
    PutContainer(
        containers[index],
        std::span(section).subspan(index * kContainerBytes, kContainerBytes));
  }
  return section;
}

std::expected<std::optional<RoomTiledBackground>, std::string>
DecodeTiledBackground(ByteSpan section,
                      std::span<const RoomBackgroundId> backgrounds) {
  if (section.empty()) return std::nullopt;
  if (section.size() != kTiledBackgroundBytes) {
    return std::unexpected(
        std::format("tiled_background: {} bytes are not one 0x8C-byte record",
                    section.size()));
  }
  const std::uint32_t sector = U32(section, kFarFileAt);
  const std::uint32_t bytes = U32(section, kFarFileAt + mpd::kWordBytes);
  const auto found = std::ranges::find(
      backgrounds, RoomBackgroundKey(sector, bytes), &RoomBackgroundId::first);
  if (found == backgrounds.end()) {
    return std::unexpected(std::format(
        "tiled_background: no converted layout is the FAR file at sector {} "
        "({} bytes); run VS.Extract backgrounds",
        sector, bytes));
  }
  return RoomTiledBackground{.id = found->second};
}

std::expected<Bytes, std::string> EncodeTiledBackground(
    const std::optional<RoomTiledBackground>& background,
    std::span<const RoomBackgroundId> backgrounds) {
  if (!background) return Bytes{};
  const auto found =
      std::ranges::find(backgrounds, background->id, &RoomBackgroundId::second);
  if (found == backgrounds.end()) {
    return std::unexpected(
        std::format("tiled_background: background {} is no converted FAR file",
                    background->id));
  }
  Bytes section(kTiledBackgroundBytes);
  PutU32(section, kFarFileAt,
         static_cast<std::uint32_t>(found->first >> kRoomFarSectorShift));
  PutU32(section, kFarFileAt + mpd::kWordBytes,
         static_cast<std::uint32_t>(found->first & kFarBytesMask));
  return section;
}

}  // namespace VS::Content::room_gameplay
