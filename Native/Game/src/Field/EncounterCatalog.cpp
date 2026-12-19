#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <future>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Actors/CharacterInit.hpp"
#include "Actors/Spawning.hpp"
#include "Audio/SoundState.hpp"
#include "Battle/Encounter.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/DataStore.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/EncounterCatalogCache.hpp"
#include "Field/EncounterSpawnProfile.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoading.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/Sha256.hpp"

namespace VS::Game {
namespace {
using Bytes = std::span<const std::uint8_t>;
constexpr int kFirstEnemySlot = 2;
constexpr int kEnemySlotEnd = 10;
constexpr int kSecondarySlotOffset = 4;
// A zone file's room and enemy model tables: one sector and size per record.
constexpr std::size_t kFileRecordBytes = 8;

struct SpawnProfile {
  std::string asset;
  int index;
  Content::RoomEnemyPlacement placement;
};

template <typename Offset, typename Length>
Bytes Section(Bytes bytes, Offset offset, Length length) {
  if (!std::in_range<std::size_t>(offset) ||
      !std::in_range<std::size_t>(length) ||
      static_cast<std::size_t>(offset) > bytes.size() ||
      static_cast<std::size_t>(length) >
          bytes.size() - static_cast<std::size_t>(offset)) {
    throw std::runtime_error("content section is outside its file");
  }
  return bytes.subspan(static_cast<std::size_t>(offset),
                       static_cast<std::size_t>(length));
}

template <typename T>
T Read(Bytes bytes, std::size_t offset = 0) {
  T value{};
  const auto source = Section(bytes, offset, sizeof(T));
  std::memcpy(&value, source.data(), sizeof(T));
  return value;
}

std::string EnemyName(std::span<const char> encoded) {
  constexpr unsigned char kEnd = 0xE7;
  constexpr unsigned char kSpacing = 0xFA;
  constexpr unsigned char kFont = 0xFB;
  constexpr unsigned char kPadding = 0xE5;
  constexpr unsigned char kSpace = 0x8F;
  constexpr unsigned char kUpperStart = 10;
  constexpr unsigned char kLowerStart = 36;
  constexpr unsigned char kAlphabetEnd = 62;
  std::string result;
  for (std::size_t index = 0; index < encoded.size(); ++index) {
    const auto glyph = static_cast<unsigned char>(encoded[index]);
    if (glyph == kEnd) break;
    if (glyph == kSpacing || glyph == kFont) {
      if (++index == encoded.size()) break;
      if (glyph == kSpacing) result += ' ';
      continue;
    }
    if (glyph == kPadding) continue;
    if (glyph < kUpperStart) {
      result += static_cast<char>('0' + glyph);
    } else if (glyph < kLowerStart) {
      result += static_cast<char>('A' + glyph - kUpperStart);
    } else if (glyph < kAlphabetEnd) {
      result += static_cast<char>('a' + glyph - kLowerStart);
    } else if (glyph == kSpace) {
      result += ' ';
    } else {
      result += '?';
    }
  }
  return result;
}

EncounterDoor EncounterDoorOf(const Content::RoomDoor& room_door, int index) {
  const VS::Field::DoorRecord door = VS::Field::RoomDoorRecord(room_door);
  return {.index = index,
          .destination_zone = door.destination_zone_id,
          .destination_room = door.destination_room_id,
          .tile_x = door.tile_x,
          .tile_z = door.tile_z,
          .layer = door.floor_layer,
          .destination = {.x = door.entry_tile_x,
                          .z = door.entry_tile_z,
                          .facing = door.entry_facing,
                          .surface = door.entry_surface},
          .required_flag = door.required_flag_id,
          .required_value = door.required_flag_value,
          .door_id = door.door_id,
          .entry_step = door.has_entry_step};
}

// The room's doors, floor and hostile placements, from its records.
void ReadRoomRecords(EncounterRoom& room,
                     const Content::ConvertedRoomRecords& records,
                     std::vector<SpawnProfile>& profiles) {
  const auto& doors = records.gameplay.doors;
  for (std::size_t i = 0; i < doors.size(); ++i) {
    room.doors.push_back(EncounterDoorOf(doors[i], static_cast<int>(i)));
  }
  if (!records.navigation.collision) {
    throw std::runtime_error("room has no collision grid");
  }
  const auto floor = ReadEncounterFloor(records.navigation);
  if (!floor) throw std::runtime_error(floor.error());
  room.width = static_cast<int>(records.navigation.collision->columns);
  room.depth = static_cast<int>(records.navigation.collision->rows);
  room.entrance.x = room.width / 2;
  room.entrance.z = room.depth / 2;
  room.floor = *floor;
  const auto& placements = records.gameplay.placements;
  for (std::size_t i = 0; i < placements.size(); ++i) {
    const auto* const enemy =
        std::get_if<Content::RoomEnemyPlacement>(&placements[i]);
    if (enemy != nullptr && IsEncounterHostileSpawn(*enemy)) {
      profiles.push_back({room.asset, static_cast<int>(i), *enemy});
    }
  }
}

// The room asset ReadZone's room table names at `sector`, if it is one.
const Content::DataStore::Entry* RoomEntryAt(const Content::DataStore& store,
                                             std::uint32_t sector) {
  const auto* entry = store.FindBySector(sector);
  if (entry == nullptr || entry->lba != sector ||
      !entry->path.ends_with(Content::kRoomExtension)) {
    return nullptr;
  }
  return entry;
}

// The sectors of a zone file's room table, in table order.
std::vector<std::uint32_t> RoomSectors(Bytes bytes) {
  const auto header = Read<VS::Field::ZoneFileHeader>(bytes);
  const auto rooms =
      Section(bytes, header.room_files_offset, header.room_files_size);
  if (rooms.size() % kFileRecordBytes != 0) {
    throw std::runtime_error("invalid zone room table stride");
  }
  std::vector<std::uint32_t> sectors;
  for (std::size_t offset = 0; offset < rooms.size();
       offset += kFileRecordBytes) {
    sectors.push_back(Read<std::uint32_t>(rooms, offset));
  }
  return sectors;
}

EncounterRoom ReadRoom(const Content::DataStore& store,
                       Content::RoomRecordsReader& reader, int index,
                       std::uint32_t sector,
                       std::vector<SpawnProfile>& profiles) {
  EncounterRoom room;
  room.index = index;
  const auto* entry = RoomEntryAt(store, sector);
  if (entry == nullptr) {
    room.unavailable_reason = "room asset is missing";
    return room;
  }
  room.asset = entry->path;
  const auto id = Content::ConvertedRoomIdOf(store, *entry);
  if (!id) {
    room.unavailable_reason = id.error();
    return room;
  }
  const auto records = reader.Load(*id);
  if (!records) {
    room.unavailable_reason = records.error();
    return room;
  }
  try {
    ReadRoomRecords(room, *records, profiles);
  } catch (const std::exception& error) {
    room.unavailable_reason = error.what();
  }
  return room;
}

EncounterZone ReadZone(const Content::DataStore& store,
                       Content::RoomRecordsReader& reader,
                       const Content::DataStore::Entry& entry, int id,
                       Bytes bytes, Bytes secondary_models) {
  EncounterZone zone;
  zone.id = id;
  zone.asset = entry.path;
  std::vector<SpawnProfile> profiles;
  const auto header = Read<VS::Field::ZoneFileHeader>(bytes);
  zone.music = header.music_id;
  const auto sectors = RoomSectors(bytes);
  for (std::size_t index = 0; index < sectors.size(); ++index) {
    zone.rooms.push_back(ReadRoom(store, reader, static_cast<int>(index),
                                  sectors[index], profiles));
  }
  // Preserve the profile choice for already supported enemies; retained boss
  // records are a fallback when no ordinary hostile placement exists.
  std::stable_partition(profiles.begin(), profiles.end(), [](const auto& p) {
    return !p.placement.retain_after_defeat;
  });
  if (header.enemies_size == 0) return zone;
  const auto enemies =
      Section(bytes, header.enemies_offset, header.enemies_size);
  const auto count = Read<std::uint32_t>(enemies);
  const std::uint64_t records_offset =
      sizeof(count) + count * std::uint64_t{kFileRecordBytes};
  Section(enemies, records_offset,
          count * std::uint64_t{sizeof(VS::Actors::CharacterInit)});
  for (std::uint32_t index = 0; index < count; ++index) {
    const auto definition = Read<VS::Actors::CharacterInit>(
        enemies, static_cast<std::size_t>(records_offset) +
                     index * sizeof(VS::Actors::CharacterInit));
    EncounterEnemy enemy;
    enemy.index = static_cast<int>(index);
    enemy.name = EnemyName(definition.name);
    enemy.hp = definition.hp;
    enemy.mp = definition.mp;
    const auto kind = definition.model_id;
    if (index >= EncounterLimits::kEnemyIdEnd || definition.hp <= 0) {
      enemy.unavailable_reason = "not a supported combat actor definition";
    } else {
      enemy.secondary_model = secondary_models[kind] != 0;
    }
    const auto* asset = store.FindBySector(
        Read<std::uint32_t>(enemies, sizeof(count) + index * kFileRecordBytes));
    if (asset == nullptr || !asset->path.ends_with(".ZUD")) {
      enemy.unavailable_reason = "enemy model archive is missing";
    }
    if (definition.zud_index < 0 ||
        static_cast<std::uint32_t>(definition.zud_index) >= count) {
      enemy.unavailable_reason = "enemy model index is outside its zone";
    }
    const auto profile = std::ranges::find_if(profiles, [index](const auto& p) {
      return p.placement.enemy == index;
    });
    if (profile == profiles.end()) {
      if (enemy.unavailable_reason.empty()) {
        enemy.unavailable_reason = "no hostile spawn record in this zone";
      }
    } else {
      enemy.spawn_asset = profile->asset;
      enemy.spawn_index = profile->index;
    }
    // func_800E5A9C / func_800E7660: these subtypes require the special arena
    // orbit state, whose initialization is not implemented by the native port.
    constexpr std::uint16_t kFirstOrbitingSubtype = 172;
    constexpr std::uint16_t kLastOrbitingSubtype = 173;
    if (definition.sub_type >= kFirstOrbitingSubtype &&
        definition.sub_type <= kLastOrbitingSubtype) {
      enemy.unavailable_reason = "requires unsupported orbiting boss arena";
    }
    zone.enemies.push_back(std::move(enemy));
  }
  return zone;
}

struct ZoneRead {
  const Content::DataStore::Entry* entry;
  int id;
  std::vector<std::uint8_t> bytes;
  Core::Sha256Digest digest;  // of bytes
  std::optional<EncounterZone> zone;
  std::exception_ptr error;
};

std::expected<Core::Sha256Digest, std::string> CaptureZones(
    const Content::DataStore& store, std::span<ZoneRead> reads) {
  std::vector<std::uint8_t> identity;
  std::optional<std::string> failure;
  for (auto& read : reads) {
    auto bytes = store.ReadAll(*read.entry);
    if (!bytes) {
      read.error = std::make_exception_ptr(std::runtime_error(bytes.error()));
      failure = bytes.error();
      continue;
    }
    read.bytes = *std::move(bytes);
    auto digest = Platform::Sha256Of(std::as_bytes(std::span(read.bytes)));
    if (!digest) {
      failure = digest.error();
      continue;
    }
    read.digest = *digest;
    identity.insert(identity.end(), digest->begin(), digest->end());
  }
  if (failure) return std::unexpected(*failure);
  return Platform::Sha256Of(std::as_bytes(std::span(identity)));
}

// The digest of everything ReadZone reads for `read`: the captured reference
// context, the secondary-body policy, the zone file and the captured files of
// the rooms its table names. Empty when the room table cannot be read, which
// fails ReadZone as well.
std::optional<Core::Sha256Digest> ZoneKey(
    const Content::DataStore& store, const Content::RoomRecordsReader& reader,
    const ZoneRead& read, Bytes secondary_models) {
  const auto context = reader.CapturedContext();
  if (read.error || !context) return std::nullopt;
  std::vector<std::uint8_t> identity(context->begin(), context->end());
  identity.insert(identity.end(), secondary_models.begin(),
                  secondary_models.end());
  identity.insert(identity.end(), read.digest.begin(), read.digest.end());
  const auto append = [&identity](char kind, std::string_view text) {
    constexpr std::size_t kBitsPerByte = 8;
    identity.push_back(static_cast<std::uint8_t>(kind));
    const auto size = static_cast<std::uint32_t>(text.size());
    for (std::size_t at = 0; at < sizeof(size); ++at) {
      identity.push_back(
          static_cast<std::uint8_t>(size >> (at * kBitsPerByte)));
    }
    identity.insert(identity.end(), text.begin(), text.end());
  };
  std::vector<std::uint32_t> sectors;
  try {
    sectors = RoomSectors(read.bytes);
  } catch (const std::runtime_error&) {
    return std::nullopt;
  }
  for (const auto sector : sectors) {
    const auto* entry = RoomEntryAt(store, sector);
    if (entry == nullptr) {
      append('-', {});
      continue;
    }
    const auto id = Content::ConvertedRoomIdOf(store, *entry);
    if (!id) {
      append('!', id.error());
      continue;
    }
    const auto inputs = reader.CapturedRoomInputs(*id);
    if (!inputs) {
      append('?', inputs.error());
      continue;
    }
    append('r', *id);
    identity.insert(identity.end(), inputs->begin(), inputs->end());
  }
  const auto digest = Platform::Sha256Of(std::as_bytes(std::span(identity)));
  if (!digest) return std::nullopt;
  return *digest;
}

std::optional<Core::Sha256Digest> CaptureCatalog(
    const Content::DataStore& store, Content::RoomRecordsReader& reader,
    std::span<ZoneRead> reads, Bytes secondary_models) {
  auto zones = std::async(std::launch::async,
                          [&] { return CaptureZones(store, reads); });
  const auto rooms = reader.Capture();
  const auto zone_identity = zones.get();
  if (!rooms || !zone_identity) {
    Core::LogWarn("encounter.catalog", "uncached inputs: {}",
                  !rooms ? rooms.error() : zone_identity.error());
    return std::nullopt;
  }
  std::vector<std::uint8_t> identity(rooms->begin(), rooms->end());
  identity.insert(identity.end(), zone_identity->begin(), zone_identity->end());
  identity.insert(identity.end(), secondary_models.begin(),
                  secondary_models.end());
  const auto digest = Platform::Sha256Of(std::as_bytes(std::span(identity)));
  if (!digest) {
    Core::LogWarn("encounter.catalog", "uncached inputs: {}", digest.error());
    return std::nullopt;
  }
  return *digest;
}

// The zone a catalog lists for `path`: MAP/ZONEnnn.ZND, zones 1..kLastZone.
std::optional<int> CatalogZoneId(std::string_view path) {
  constexpr std::string_view kPrefix = "MAP/ZONE";
  constexpr std::string_view kSuffix = ".ZND";
  if (!path.starts_with(kPrefix) || !path.ends_with(kSuffix)) {
    return std::nullopt;
  }
  const auto number = path.substr(
      kPrefix.size(), path.size() - kPrefix.size() - kSuffix.size());
  int id = 0;
  const auto parsed =
      std::from_chars(number.data(), number.data() + number.size(), id);
  if (parsed.ec != std::errc() || parsed.ptr != number.data() + number.size() ||
      id < 1 || id > EncounterLimits::kLastZone) {
    return std::nullopt;
  }
  return id;
}

// Reads every zone of `reads` not already read, each whole through one copy
// of `reader`, so each zone's result is the one a sequential read gives.
// Release builds read zones on worker threads.
void ReadZones(const Content::DataStore& store,
               const Content::RoomRecordsReader& reader,
               std::span<ZoneRead> reads, Bytes secondary_models) {
#ifdef _DEBUG
  // The debug CRT's heap and checked iterators take process-wide locks, so
  // workers there read slower than one thread.
  constexpr bool kWorkerThreads = false;
#else
  constexpr bool kWorkerThreads = true;
#endif
  std::atomic<std::size_t> next{0};
  const auto work = [&store, &next, reads,
                     secondary_models](Content::RoomRecordsReader own) {
    for (std::size_t at = next++; at < reads.size(); at = next++) {
      ZoneRead& read = reads[at];
      if (read.error || read.zone) continue;
      try {
        read.zone = ReadZone(store, own, *read.entry, read.id, read.bytes,
                             secondary_models);
      } catch (...) {
        read.error = std::current_exception();
      }
    }
  };
  const std::size_t workers =
      kWorkerThreads ? std::min<std::size_t>(
                           std::thread::hardware_concurrency(), reads.size())
                     : 0;
  if (workers <= 1) {
    work(reader);
    return;
  }
  std::vector<std::jthread> threads;
  threads.reserve(workers);
  for (std::size_t worker = 0; worker < workers; ++worker) {
    threads.emplace_back(work, reader);
  }
}

// The cached catalog when the cache holds `identity`. A cache for other inputs
// leaves its zones in `previous` instead.
std::optional<std::vector<EncounterZone>> CachedCatalog(
    const std::filesystem::path& path, const Core::Sha256Digest& identity,
    std::vector<encounter_cache::CachedZone>& previous) {
  auto cached = encounter_cache::Read(path, identity);
  if (!cached) {
    Core::LogWarn("encounter.catalog", "rebuilding cache: {}", cached.error());
    return std::nullopt;
  }
  if (!*cached) return std::nullopt;
  if (!(*cached)->current) {
    previous = std::move((*cached)->zones);
    return std::nullopt;
  }
  Core::LogInfo("encounter.catalog", "content cache hit");
  std::vector<EncounterZone> zones;
  zones.reserve((*cached)->zones.size());
  for (auto& cached_zone : (*cached)->zones) {
    zones.push_back(std::move(cached_zone.zone));
  }
  return zones;
}

struct ZoneReuse {
  std::vector<std::optional<Core::Sha256Digest>> keys;  // one per read
  std::size_t reused = 0;
};

// Keys every read and moves in the zone `previous` holds under the same key,
// so an edit rereads only the zones whose own inputs it changes.
ZoneReuse ReuseZones(const Content::DataStore& store,
                     const Content::RoomRecordsReader& reader,
                     std::span<ZoneRead> reads,
                     std::vector<encounter_cache::CachedZone>& previous,
                     Bytes secondary_models) {
  ZoneReuse reuse;
  reuse.keys.reserve(reads.size());
  for (ZoneRead& read : reads) {
    const auto& key =
        reuse.keys.emplace_back(ZoneKey(store, reader, read, secondary_models));
    const auto match = std::ranges::find_if(previous, [&](const auto& zone) {
      return key && zone.key == *key && zone.zone.id == read.id;
    });
    if (match != previous.end()) {
      read.zone = std::move(match->zone);
      ++reuse.reused;
    }
  }
  return reuse;
}

void PublishZones(const std::filesystem::path& path,
                  const Core::Sha256Digest& identity,
                  std::vector<encounter_cache::CachedZone> zones,
                  std::size_t reused) {
  std::ranges::sort(zones, {},
                    [](const auto& cached) { return cached.zone.id; });
  if (auto written = encounter_cache::Write(path, identity, zones); !written) {
    Core::LogWarn("encounter.catalog", "cannot publish cache: {}",
                  written.error());
    return;
  }
  Core::LogInfo("encounter.catalog",
                "content cache rebuilt ({} of {} zones reused)", reused,
                zones.size());
}

EncounterFloor ClassifyFloor(const VS::Field::CollisionHeightMap& collision,
                             const Content::RoomTileCell& tile, int x, int z) {
  constexpr int kSamplesPerTile = 4;
  // func_800A8D64 (40564.c:139) checks passability; func_800A6EE8
  // (3A1A0.c:2175) handles pits. The lab conservatively requires full tiles,
  // excluding diagonal partial cells and dynamic platform/gimmick support.
  if (tile.passability != Content::RoomPassability::kOpen) {
    return EncounterFloor::kBlocked;
  }
  if (tile.pit) return EncounterFloor::kPit;
  for (int sample_z = 0; sample_z < kSamplesPerTile; ++sample_z) {
    for (int sample_x = 0; sample_x < kSamplesPerTile; ++sample_x) {
      const auto code = collision.Sample(
          static_cast<std::uint32_t>(x * kSamplesPerTile + sample_x),
          z * kSamplesPerTile + sample_z, VS::Field::kCollisionFloorLayer);
      if ((code & VS::Field::kCollisionHeightInvalid) != 0) {
        return EncounterFloor::kNoFloor;
      }
    }
  }
  return EncounterFloor::kSupported;
}
}  // namespace

std::expected<std::vector<EncounterFloor>, std::string> ReadEncounterFloor(
    const Content::RoomNavigation& navigation) {
  if (!navigation.collision) {
    return std::unexpected("room has no collision grid");
  }
  const Content::RoomCollision& grid = *navigation.collision;
  constexpr auto kTiles = static_cast<std::uint32_t>(EncounterLimits::kTiles);
  if (grid.columns == 0 || grid.rows == 0 || grid.columns > kTiles ||
      grid.rows > kTiles) {
    return std::unexpected("unsupported collision grid dimensions");
  }
  const std::size_t count = std::size_t{grid.columns} * grid.rows;
  if (navigation.tiles.size() != count) {
    return std::unexpected("room tile cells do not cover its collision grid");
  }
  const auto collision = VS::Field::CollisionHeightMap::FromRecords(grid);
  if (!collision) return std::unexpected(collision.error());
  std::vector<EncounterFloor> floor(count, EncounterFloor::kSupported);
  const auto columns = static_cast<int>(grid.columns);
  for (std::size_t index = 0; index < count; ++index) {
    const auto at = static_cast<int>(index);
    floor[index] = ClassifyFloor(*collision, navigation.tiles[index],
                                 at % columns, at / columns);
  }
  return floor;
}

bool IsEncounterHostileSpawn(const Content::RoomEnemyPlacement& source) {
  // VS::Field::SpawnRoomActors (146C.c:14901): a hostile disposition selects
  // hostile AI; retain_after_defeat instead controls retention after defeat,
  // not activation.
  return source.disposition == Content::RoomDisposition::kHostile;
}

bool UsesConfiguredEncounterPlacements(const EncounterSetup& setup, int zone,
                                       int room, bool external_event_started) {
  return setup.room_policy == EncounterRoomPolicy::kIsolatedCombat &&
         setup.zone == zone && setup.room == room &&
         !(setup.external_event && external_event_started);
}

bool UsesEncounterRoomEvents(const EncounterSetup& setup,
                             bool external_event_started) {
  return setup.room_policy == EncounterRoomPolicy::kOriginalRoom ||
         (setup.external_event && external_event_started);
}

std::expected<Content::RoomEnemyPlacement, std::string>
ReadEncounterSpawnProfile(const EncounterEnemy& enemy) {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr || enemy.spawn_asset.empty() || enemy.spawn_index < 0) {
    return std::unexpected("source spawn profile is missing");
  }
  const auto* const entry = store->Find(enemy.spawn_asset);
  if (entry == nullptr) {
    return std::unexpected(
        std::format("{} is not in the extracted data", enemy.spawn_asset));
  }
  const auto id = Content::ConvertedRoomIdOf(*store, *entry);
  if (!id) return std::unexpected(id.error());
  auto reader = Content::RoomRecordsReader::Open(*store);
  if (!reader) return std::unexpected(reader.error());
  const auto records = reader->Load(*id);
  if (!records) return std::unexpected(records.error());
  const auto& placements = records->gameplay.placements;
  const auto index = static_cast<std::size_t>(enemy.spawn_index);
  const auto* const spawn =
      index < placements.size()
          ? std::get_if<Content::RoomEnemyPlacement>(&placements[index])
          : nullptr;
  if (spawn == nullptr || !IsEncounterHostileSpawn(*spawn) ||
      std::cmp_not_equal(spawn->enemy, enemy.index)) {
    return std::unexpected("source spawn record changed or is not hostile");
  }
  return *spawn;
}

std::expected<Content::RoomEnemyPlacement, std::string> PrepareEncounterSpawn(
    const Content::RoomEnemyPlacement& source, const EncounterSpawn& instance,
    std::size_t index) {
  constexpr std::size_t kPrimaryCapacity = kEnemySlotEnd - kFirstEnemySlot;
  constexpr int kTileLimit = 32;
  constexpr int kFacingLimit = 4;
  if (!IsEncounterHostileSpawn(source) ||
      std::cmp_not_equal(source.enemy, instance.enemy) || instance.enemy < 0 ||
      instance.enemy >= EncounterLimits::kEnemyIdEnd ||
      index >= kPrimaryCapacity) {
    return std::unexpected("unsupported hostile spawn record");
  }
  const auto& position = instance.position;
  if (position.x < 0 || position.x >= kTileLimit || position.z < 0 ||
      position.z >= kTileLimit || position.facing < 0 ||
      position.facing >= kFacingLimit || position.surface < 0 ||
      position.surface > 1) {
    return std::unexpected("placement exceeds the production encoding");
  }
  auto placement = source;
  placement.tile_x = static_cast<std::uint32_t>(position.x);
  placement.tile_z = static_cast<std::uint32_t>(position.z);
  placement.facing_quadrant = static_cast<std::uint32_t>(position.facing);
  placement.surface = static_cast<std::uint32_t>(position.surface);
  // VS::Field::SpawnRoomActors (146C.c:14901) allocates slots when slot is
  // zero.
  // Membership is explicit, not story-gated. AI, hostility, loot and variant
  // remain from the source record; no progression flags are modified. The
  // placement's index in the encounter's list is its spawn index.
  placement.slot = 0;
  placement.flag_test = Content::RoomFlagTest::kNone;
  placement.stat_test = Content::RoomStatTest::kNone;
  placement.scene_test = Content::RoomSceneTest::kNone;
  // func_80076F24 (146C.c:6367) maps this byte to retainAfterDefeat.
  // Isolated encounters have no story death event: use ordinary production
  // defeat/removal instead, without changing the original room or its actor.
  placement.retain_after_defeat = false;
  return placement;
}

std::expected<std::vector<EncounterZone>, std::string> ReadEncounterCatalog(
    bool strict) {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) return std::unexpected("extracted data is not open");
  auto reader = Content::RoomRecordsReader::Open(*store);
  if (!reader) return std::unexpected(reader.error());
  std::vector<ZoneRead> reads;
  for (const auto& entry : store->Entries()) {
    if (const auto id = CatalogZoneId(entry.path)) {
      reads.push_back({.entry = &entry,
                       .id = *id,
                       .bytes = {},
                       .digest = {},
                       .zone = {},
                       .error = {}});
    }
  }
  const auto secondary_models = VS::Actors::usesSecondaryBodyModel;
  const auto identity =
      CaptureCatalog(*store, *reader, reads, secondary_models);
  const auto path = store->Root() / ".cache" / "encounter-catalog.bin";
  ZoneReuse reuse;
  if (identity) {
    std::vector<encounter_cache::CachedZone> previous;
    if (auto zones = CachedCatalog(path, *identity, previous)) return *zones;
    reuse = ReuseZones(*store, *reader, reads, previous, secondary_models);
  }
  ReadZones(*store, *reader, reads, secondary_models);
  std::vector<EncounterZone> zones;
  std::vector<encounter_cache::CachedZone> published;
  for (std::size_t at = 0; at < reads.size(); ++at) {
    ZoneRead& read = reads[at];
    try {
      if (read.error) std::rethrow_exception(read.error);
      if (read.zone) {
        if (at < reuse.keys.size() && reuse.keys[at]) {
          published.push_back({.key = *reuse.keys[at], .zone = *read.zone});
        }
        zones.push_back(*std::move(read.zone));
      }
    } catch (const std::exception& error) {
      if (strict) {
        return std::unexpected(read.entry->path + ": " + error.what());
      }
      VS::Core::LogWarn("encounter.catalog", "{}: {}", read.entry->path,
                        error.what());
    }
  }
  std::ranges::sort(zones, {}, &EncounterZone::id);
  if (zones.empty()) return std::unexpected("no readable room catalogs found");
  const bool complete =
      std::ranges::none_of(
          reads, [](const auto& read) { return read.error != nullptr; }) &&
      published.size() == reads.size();
  if (identity && complete) {
    PublishZones(path, *identity, std::move(published), reuse.reused);
  }
  return zones;
}

bool EncounterStatOverrides::Valid() const {
  for (const auto value : {max_hp, max_mp, strength, intelligence, agility}) {
    if (value && (*value < EncounterLimits::kMinPlayerStat ||
                  *value > EncounterLimits::kMaxPlayerStat)) {
      return false;
    }
  }
  return true;
}

std::expected<VS::Items::WeaponSpawnLoadout, std::string> ReadEncounterWeapon(
    EncounterWeapon weapon) {
  struct Source {
    int zone, actor, blade, grip, model, grip_category;
  };
  // Original ZND CharacterInit weapon records, not manufactured item stats.
  constexpr auto kSources = std::to_array<Source>({
      {9, 10, 1, 96, 1, 1},
      {1, 0, 15, 96, 15, 1},
      {13, 18, 25, 96, 28, 1},
      {9, 1, 35, 105, 35, 2},
      {15, 8, 51, 106, 55, 2},
      {24, 2, 60, 111, 60, 2},
      {12, 0, 70, 105, 68, 2},
      {13, 11, 71, 115, 71, 3},
      {9, 9, 83, 121, 83, 4},
  });
  if (weapon < EncounterWeapon::kDagger ||
      weapon > EncounterWeapon::kCrossbow) {
    return std::unexpected("weapon choice has no source equipment record");
  }
  const auto& source = kSources[static_cast<std::size_t>(weapon) - 1];
  const auto path = std::format("MAP/ZONE{:03}.ZND", source.zone);
  const auto* store = Content::DataStore::Get();
  const auto* entry = store ? store->Find(path) : nullptr;
  if (entry == nullptr) return std::unexpected("missing weapon source " + path);
  const auto bytes = store->ReadAll(*entry);
  if (!bytes) return std::unexpected(bytes.error());
  try {
    const auto header = Read<VS::Field::ZoneFileHeader>(*bytes);
    const auto enemies =
        Section(*bytes, header.enemies_offset, header.enemies_size);
    const auto count = Read<std::uint32_t>(enemies);
    constexpr std::uint64_t kFileRecordBytes = 8;
    const auto offset = sizeof(count) + count * kFileRecordBytes;
    const auto records =
        Section(enemies, offset,
                count * std::uint64_t{sizeof(VS::Actors::CharacterInit)});
    auto result = Read<VS::Actors::CharacterInit>(
                      records, source.actor * sizeof(VS::Actors::CharacterInit))
                      .weapon;
    constexpr unsigned kDamageTypes = 4, kCostTypes = 8, kMaterials = 8;
    if (result.blade.category != static_cast<int>(weapon) ||
        result.blade.id != source.blade || result.grip.id != source.grip ||
        result.blade.weapon_model_id != source.model ||
        result.grip.category != source.grip_category ||
        result.blade.damage_type >= kDamageTypes ||
        result.blade.cost_type >= kCostTypes ||
        static_cast<unsigned char>(result.material) >= kMaterials ||
        std::ranges::any_of(result.gems,
                            [](const auto& gem) { return gem.id != 0; })) {
      return std::unexpected("weapon source record changed: " + path);
    }
    VS::Core::LogInfo("encounter.weapon",
                      "choice={} source={} actor={} blade={} grip={} model={}",
                      EncounterWeaponId(weapon), path, source.actor,
                      source.blade, source.grip, source.model);
    return VS::Items::records::Decode(result);
  } catch (const std::runtime_error& error) {
    return std::unexpected(path + ": " + error.what());
  }
}

namespace {
std::vector<std::string> ValidateEncounterOptions(const EncounterSetup& setup) {
  std::vector<std::string> errors;
  if (setup.room_policy != EncounterRoomPolicy::kIsolatedCombat &&
      setup.room_policy != EncounterRoomPolicy::kOriginalRoom) {
    errors.emplace_back("unsupported encounter room policy");
  }
  if (setup.room_policy == EncounterRoomPolicy::kOriginalRoom &&
      !setup.enemies.empty()) {
    errors.emplace_back("production rooms cannot override original actors");
  }
  if (setup.external_event) {
    if (*setup.external_event < 0 ||
        *setup.external_event > EncounterLimits::kLastExternalEvent) {
      errors.emplace_back("external event must be a four-digit asset number");
    }
    if (!setup.enemies.empty()) {
      errors.emplace_back(
          "external event components cannot use enemy overrides");
    }
  }
  if (setup.room_local_event) {
    if (*setup.room_local_event < 0 ||
        *setup.room_local_event > EncounterLimits::kLastRoomLocalEvent) {
      errors.emplace_back("room-local event selector must be in 0..15");
    }
    if (setup.room_policy != EncounterRoomPolicy::kOriginalRoom ||
        setup.external_event) {
      errors.emplace_back(
          "room-local events require production room events and no external "
          "event");
    }
  }
  if (setup.inherited_music &&
      (*setup.inherited_music < 1 ||
       *setup.inherited_music > EncounterLimits::kLastMusic ||
       VS::Audio::kWaveBankFileMap[*setup.inherited_music] == 0)) {
    errors.emplace_back("inherited music has no mapped wave bank");
  }
  if (!setup.stat_overrides.Valid()) {
    errors.emplace_back("ASHLEY STAT OVERRIDES MUST BE IN 1..999");
  }
  if (setup.profile < EncounterProfile::kPrologue ||
      setup.profile >= EncounterProfile::kCount) {
    errors.emplace_back("unsupported Ashley profile");
  }
  if (setup.weapon < EncounterWeapon::kDefault ||
      setup.weapon >= EncounterWeapon::kCount) {
    errors.emplace_back("unsupported Ashley weapon");
  }
  return errors;
}
}  // namespace

std::vector<std::string> ValidateEncounter(const EncounterSetup& setup,
                                           const EncounterZone& zone) {
  auto errors = ValidateEncounterOptions(setup);
  if (setup.zone != zone.id) errors.emplace_back("zone does not match catalog");
  if (setup.inherited_music && zone.music != 0) {
    errors.emplace_back(
        "inherited music requires a zone that keeps the previous wave bank");
  }
  const auto room =
      std::ranges::find(zone.rooms, setup.room, &EncounterRoom::index);
  if (room == zone.rooms.end()) return {"room is not in the selected zone"};
  if (!room->unavailable_reason.empty()) {
    errors.push_back(room->unavailable_reason);
  }
  std::set<std::tuple<int, int, int>> positions;
  const auto check_position = [&](const EncounterPosition& position,
                                  std::string_view actor) {
    if (position.x < 0 || position.x >= room->width || position.z < 0 ||
        position.z >= room->depth || position.facing < 0 ||
        position.facing >= EncounterLimits::kFacings || position.surface < 0 ||
        position.surface > 1) {
      errors.emplace_back("placement is outside supported room coordinates");
      return;
    }
    // Facing only turns an actor in place; two starts share a tile when their
    // tile and collision surface match.
    if (!positions.emplace(position.x, position.z, position.surface).second) {
      errors.emplace_back("two actors occupy the same starting tile");
    }
    const auto index =
        static_cast<std::size_t>(position.z) * room->width + position.x;
    std::string_view reason;
    if (index >= room->floor.size()) {
      reason = "FLOOR DATA UNAVAILABLE";
    } else {
      switch (room->floor[index]) {
        case EncounterFloor::kSupported:
          break;
        case EncounterFloor::kBlocked:
          reason = "BLOCKED OR PARTIAL TILE";
          break;
        case EncounterFloor::kPit:
          reason = "PIT TILE";
          break;
        case EncounterFloor::kNoFloor:
          reason = "NO COMPLETE FLOOR SUPPORT";
          break;
      }
    }
    if (!reason.empty()) {
      errors.push_back(std::format("{} TILE ({},{}): {}", actor, position.x,
                                   position.z, reason));
    }
  };
  check_position(setup.player, "ASHLEY");
  std::array<bool, EncounterLimits::kActorSlots> slots{};
  for (std::size_t index = 0; index < setup.enemies.size(); ++index) {
    const auto& spawn = setup.enemies[index];
    check_position(spawn.position, std::format("ENEMY {}", index + 1));
    const auto enemy =
        std::ranges::find(zone.enemies, spawn.enemy, &EncounterEnemy::index);
    if (enemy == zone.enemies.end()) {
      errors.emplace_back("enemy is not in the selected zone");
      continue;
    }
    if (!enemy->unavailable_reason.empty()) {
      errors.push_back(enemy->unavailable_reason);
    }
    // Mirrors VS::Field::SpawnRoomActors' primary and secondary slot
    // reservations.
    int slot = kFirstEnemySlot;
    for (; slot < kEnemySlotEnd; ++slot) {
      if (!slots[slot] &&
          (!enemy->secondary_model || !slots[slot + kSecondarySlotOffset])) {
        slots[slot] = true;
        if (enemy->secondary_model) slots[slot + kSecondarySlotOffset] = true;
        break;
      }
    }
    if (slot == kEnemySlotEnd) {
      errors.emplace_back("enemy actor slots exhausted");
    }
  }
  return errors;
}

}  // namespace VS::Game
