// Converted room loading (ConvertedRooms.hpp).
#include "Content/ConvertedRooms.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/CdDrive.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/TextFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

template <typename T>
using Result = std::expected<T, std::string>;
namespace fs = std::filesystem;

constexpr std::string_view kRerunRooms = " (run VS.Extract rooms <dir>)";
constexpr std::string_view kRerunEnemies =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    " (run VS.Extract enemies <dir> <bindings.csv>)";

// The enemies rooms may place, and the enemy-imports rows their zones'
// templates bind to; none without an enemy catalog.
struct RoomEnemies {
  std::shared_ptr<const EnemyCatalog> catalog;
  std::vector<RoomEnemyImport> imports;
};

RoomEnemies RoomEnemiesOf(const DataStore& store) {
  RoomEnemies enemies{.catalog = store.EnemiesShared(), .imports = {}};
  if (enemies.catalog != nullptr) {
    enemies.imports = RoomEnemyImportsOf(*enemies.catalog);
  }
  return enemies;
}

// Member `key` of `json`; null when `json` is no object holding it.
const JsonDocument* MemberOf(const JsonDocument& json, std::string_view key) {
  return json.is_object() && json.contains(key) ? &json.at(key) : nullptr;
}

// Refuses room.json `json` when it places an enemy and the data has no enemy
// catalog. It runs before the room is read, whose templates name enemy-imports
// rows only the catalog holds.
Result<void> CheckEnemyCatalog(const JsonDocument& json,
                               const EnemyCatalog* enemies,
                               std::string_view where) {
  const JsonDocument* const gameplay = MemberOf(json, "gameplay");
  const JsonDocument* const placements =
      gameplay == nullptr ? nullptr : MemberOf(*gameplay, "placements");
  if (enemies != nullptr || placements == nullptr || !placements->is_array()) {
    return {};
  }
  for (std::size_t index = 0; index < placements->size(); ++index) {
    const JsonDocument& placement = placements->at(index);
    const JsonDocument* const kind = MemberOf(placement, "kind");
    const JsonDocument* const enemy = MemberOf(placement, "enemy");
    if (kind == nullptr || *kind != "enemy" || enemy == nullptr ||
        !enemy->is_string() || enemy->get_ref<const std::string&>().empty()) {
      continue;
    }
    return std::unexpected(
        std::format("{}: placements record {} places {}, but the data has no "
                    "enemy catalog{}",
                    where, index, enemy->get<std::string>(), kRerunEnemies));
  }
  return {};
}

// Refuses a placement of `gameplay` naming an enemy `enemies` does not define.
// A rooms run binds a placement again when its enemy-imports row changes, but
// not when only enemies.csv renames the enemy its row still names.
Result<void> CheckRoomEnemies(const RoomGameplay& gameplay,
                              const EnemyCatalog* enemies,
                              std::string_view where) {
  // Without a catalog, CheckEnemyCatalog refused any placed enemy.
  if (enemies == nullptr) return {};
  for (std::size_t index = 0; index < gameplay.placements.size(); ++index) {
    const auto* enemy =
        std::get_if<RoomEnemyPlacement>(&gameplay.placements[index]);
    if (enemy == nullptr || enemy->enemy_id.empty()) continue;
    if (!enemies->Find(enemy->enemy_id)) {
      return std::unexpected(std::format(
          "{}: placements record {} places {}, which {} does not define (name "
          "an enemy it defines, or have its {} row name one and rerun "
          "VS.Extract rooms <dir>, replacing the rooms' edits)",
          where, index, enemy->enemy_id, kEnemiesPath, kEnemyImportsPath));
    }
  }
  return {};
}

// Room `room_id`'s mpd-room output, which must be the canonical output of its
// room file (an alias names no room.json).
Result<ConvertedSource> RoomSource(const DataStore& store,
                                   std::string_view room_id) {
  const ConversionManifest* const manifest = store.Conversions();
  const ConversionOutput* const output =
      manifest == nullptr ? nullptr : manifest->Find(room_id);
  if (output == nullptr || output->converter != kRoomConverterName ||
      !output->alias_of.empty()) {
    return std::unexpected(std::format(
        "no {} output is {}{}", kRoomConverterName, room_id, kRerunRooms));
  }
  const DataStore::Entry* const entry = store.Find(output->source);
  if (entry == nullptr) {
    return std::unexpected(
        std::format("{}: its room file {} is not in the extracted data",
                    room_id, output->source));
  }
  auto source = FindConvertedSource(
      store, {.lba = entry->lba,
              .rounded_size = std::uint64_t{entry->SectorCount()} *
                              DataStore::kDataSectorBytes,
              .extension = kRoomExtension,
              .converter = kRoomConverterName});
  if (!source) {
    return std::unexpected(std::format("{}{}", source.error(), kRerunRooms));
  }
  if (source->conversion != output || source->files != source->conversion) {
    return std::unexpected(std::format(
        "{} does not match its conversion manifest{}", room_id, kRerunRooms));
  }
  return source;
}

const ZoneRecord* ZoneHolding(std::span<const ZoneRecord> zones,
                              std::string_view room_id) {
  const auto zone = std::ranges::find_if(zones, [room_id](const ZoneRecord& z) {
    return std::ranges::find(z.rooms, room_id) != z.rooms.end();
  });
  return zone == zones.end() ? nullptr : &*zone;
}

std::span<const ItemDefinition> ItemsOf(const DataStore& store) {
  const ItemCatalog* const items = store.Items();
  return items != nullptr ? items->Definitions()
                          : std::span<const ItemDefinition>{};
}

using SharedActionIds = std::shared_ptr<const ActionIds>;

// Reparse the base action ids only when their contents change. Rooms name
// trap actions from them; without the table no room may hold a trap.
class ActionIdCache {
 public:
  Result<SharedActionIds> Load(const fs::path& root) {
    static const SharedActionIds none = std::make_shared<const ActionIds>();
    const fs::path path = root / Platform::Utf8Path(kActionsPath);
    std::error_code error;
    const bool exists = fs::exists(path, error);
    if (error) {
      return std::unexpected(std::format(
          "cannot inspect {}: {}", Platform::PathText(path), error.message()));
    }
    if (!exists) return none;
    auto read = ReadTextFile(path);
    if (!read) return std::unexpected(read.error());
    std::string text = *std::move(read);
    const std::scoped_lock lock(mutex_);
    if (ids_ && root == root_ && text == text_) {
      return ids_;
    }
    auto ids = ReadActionIds(text);
    if (!ids) return std::unexpected(ids.error());
    auto shared = std::make_shared<const ActionIds>(*std::move(ids));
    root_ = root;
    text_ = std::move(text);
    ids_ = shared;
    return shared;
  }

 private:
  std::mutex mutex_;
  fs::path root_;
  std::string text_;
  SharedActionIds ids_;
};

Result<SharedActionIds> ActionIdsOf(const DataStore& store) {
  static ActionIdCache cache;
  return cache.Load(store.Root());
}

Result<std::vector<RoomBackgroundId>> BackgroundsOf(const DataStore& store,
                                                    std::string_view room_id) {
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected(
        std::format("{}: no conversion manifest{}", room_id, kRerunRooms));
  }
  return RoomBackgroundIdsOf(store.Entries(), *manifest);
}

// Room `room_id`'s room.json, checked against its conversion, and the reader
// of the files beside it.
struct RoomJsonFile {
  JsonDocument json;
  ImageFileReader read;
  std::string where;
};

Result<RoomJsonFile> ReadRoomJson(const DataStore& store,
                                  std::string_view room_id,
                                  const ImageFileReader& files = {}) {
  auto directory = RoomDirectoryOf(room_id);
  if (!directory) return std::unexpected(directory.error());
  if (auto source = RoomSource(store, room_id); !source) {
    return std::unexpected(source.error());
  }
  RoomJsonFile file{.json = {},
                    .read = DirectoryFileReader(store.Root() /
                                                Platform::Utf8Path(*directory)),
                    .where = std::format("{}/{}", *directory, kRoomFile)};
  if (files) {
    file.read = [files, directory = *directory](const std::string& name) {
      return files(directory + "/" + name);
    };
  }
  const ImageFileBytes text = file.read(std::string(kRoomFile));
  if (!text) {
    return std::unexpected(
        std::format("cannot read {}{}", file.where, kRerunRooms));
  }
  auto json = ParseJsonText(*text, file.where);
  if (!json) return std::unexpected(json.error());
  file.json = *std::move(json);
  return file;
}

// The animation set requests room scripts name, none when the store has no
// table: a script naming one then fails to read, naming the id.
std::shared_ptr<const AnimationSetRequests> RequestsOf(const DataStore& store) {
  auto loaded = LoadAnimationSetRequests(store);
  if (!loaded) return nullptr;
  return *std::move(loaded);
}

// The effects room scripts name, none when the store has no conversions.
Result<EffectIds> EffectsOf(const DataStore& store) {
  if (store.Conversions() == nullptr) return EffectIds{};
  return PublishedEffectIds(*store.Conversions());
}

}  // namespace

Result<std::vector<RoomZoneTexture>> LoadZoneRoomTextures(
    const DataStore& store, const ZoneRecord& zone) {
  std::vector<RoomZoneTexture> textures;
  textures.reserve(zone.textures.size());
  for (std::size_t index = 0; index < zone.textures.size(); ++index) {
    auto rect = LoadZoneTextureRect(store, zone.textures[index]);
    if (!rect) return std::unexpected(rect.error());
    textures.push_back(
        {.index = static_cast<std::uint32_t>(index), .rect = *rect});
  }
  return textures;
}

Result<ConvertedRoomSource> ReadConvertedRoomSource(const DataStore& store,
                                                    std::string_view room_id) {
  auto file = ReadRoomJson(store, room_id);
  if (!file) return std::unexpected(file.error());
  auto zones = LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  auto backgrounds = BackgroundsOf(store, room_id);
  if (!backgrounds) return std::unexpected(backgrounds.error());
  auto actions = ActionIdsOf(store);
  if (!actions) return std::unexpected(actions.error());
  auto effects = EffectsOf(store);
  if (!effects) return std::unexpected(effects.error());
  RoomEnemies enemies = RoomEnemiesOf(store);
  const auto requests = RequestsOf(store);
  auto references = RoomReferencesOf({.zones = **zones,
                                      .items = ItemsOf(store),
                                      .backgrounds = *backgrounds,
                                      .actions = **actions,
                                      .enemy_imports = enemies.imports,
                                      .requests = requests.get(),
                                      .assets = store.Catalog(),
                                      .effects = &*effects},
                                     room_id);
  if (!references) {
    return std::unexpected(std::format("{}: {}", room_id, references.error()));
  }
  ConvertedRoomSource source{.id = std::string(room_id),
                             .zone = {},
                             .json = std::move(file->json),
                             .read = std::move(file->read),
                             .where = std::move(file->where),
                             .references = *std::move(references),
                             .textures = {},
                             .enemies = std::move(enemies.catalog)};
  if (const ZoneRecord* const zone = ZoneHolding(**zones, room_id)) {
    source.zone = zone->id;
    auto loaded = LoadZoneRoomTextures(store, *zone);
    if (!loaded) {
      return std::unexpected(std::format("{}: {}", room_id, loaded.error()));
    }
    source.textures = *std::move(loaded);
  }
  return source;
}

Result<SharedRoom> ConvertedRoomOf(const ConvertedRoomSource& source) {
  if (auto catalog =
          CheckEnemyCatalog(source.json, source.enemies.get(), source.where);
      !catalog) {
    return std::unexpected(catalog.error());
  }
  auto document = RoomOf(source.json, source.references, source.read,
                         source.textures, source.where);
  if (!document) return std::unexpected(document.error());
  if (document->id != source.id) {
    return std::unexpected(std::format("{} names {}, not {}", source.where,
                                       document->id, source.id));
  }
  if (auto valid = CheckRoomEnemies(document->room.gameplay,
                                    source.enemies.get(), source.where);
      !valid) {
    return std::unexpected(valid.error());
  }
  return std::make_shared<const ConvertedRoom>(ConvertedRoom{
      .id = source.id, .zone = source.zone, .room = std::move(document->room)});
}

Result<SharedRoom> LoadConvertedRoom(const DataStore& store,
                                     std::string_view room_id) {
  auto source = ReadConvertedRoomSource(store, room_id);
  if (!source) return std::unexpected(source.error());
  return ConvertedRoomOf(*source);
}

Result<SaveRoom> LoadSaveRoom(const DataStore& store,
                              std::string_view room_id) {
  auto file = ReadRoomJson(store, room_id);
  if (!file) return std::unexpected(file.error());
  const auto zones = LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  const auto actions = ActionIdsOf(store);
  if (!actions) return std::unexpected(actions.error());
  const auto references = RoomReferencesOf({.zones = **zones,
                                            .items = ItemsOf(store),
                                            .backgrounds = {},
                                            .actions = **actions,
                                            .enemy_imports = {}},
                                           room_id);
  if (!references) return std::unexpected(references.error());
  auto room = SaveRoomOf(file->json, *references, file->read, file->where);
  if (!room) return std::unexpected(room.error());
  if (room->id != room_id) {
    return std::unexpected(
        std::format("{} names {}, not {}", file->where, room->id, room_id));
  }
  return room;
}

Result<RoomRecordsReader> RoomRecordsReader::Open(const DataStore& store) {
  auto zones = LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  auto backgrounds = BackgroundsOf(store, "room records");
  if (!backgrounds) return std::unexpected(backgrounds.error());
  auto actions = ActionIdsOf(store);
  if (!actions) return std::unexpected(actions.error());
  auto effects = EffectsOf(store);
  if (!effects) return std::unexpected(effects.error());
  RoomRecordsReader reader(store, *std::move(zones), *std::move(backgrounds),
                           *std::move(actions));
  reader.effects_ = *std::move(effects);
  RoomEnemies enemies = RoomEnemiesOf(store);
  reader.enemies_ = std::move(enemies.catalog);
  reader.enemy_imports_ = std::move(enemies.imports);
  reader.requests_ = RequestsOf(store);
  return reader;
}

Result<ConvertedRoomRecords> RoomRecordsReader::Load(std::string_view room_id) {
  auto file = ReadRoomJson(*store_, room_id, files_);
  if (!file) return std::unexpected(file.error());
  if (auto catalog = CheckEnemyCatalog(file->json, enemies_.get(), file->where);
      !catalog) {
    return std::unexpected(catalog.error());
  }
  const ZoneRecord* const zone = ZoneHolding(*zones_, room_id);
  const std::string zone_id = zone != nullptr ? zone->id : std::string();
  auto cached = references_.find(zone_id);
  if (cached == references_.end()) {
    auto references = RoomReferencesOf({.zones = *zones_,
                                        .items = ItemsOf(*store_),
                                        .backgrounds = backgrounds_,
                                        .actions = *actions_,
                                        .enemy_imports = enemy_imports_,
                                        .requests = requests_.get(),
                                        .assets = store_->Catalog(),
                                        .effects = &effects_},
                                       room_id);
    if (!references) {
      return std::unexpected(
          std::format("{}: {}", room_id, references.error()));
    }
    cached = references_.emplace(zone_id, *std::move(references)).first;
  }
  auto document =
      RoomRecordsOf(file->json, cached->second, file->read, file->where);
  if (!document) return std::unexpected(document.error());
  if (document->id != room_id) {
    return std::unexpected(
        std::format("{} names {}, not {}", file->where, document->id, room_id));
  }
  if (auto valid =
          CheckRoomEnemies(document->gameplay, enemies_.get(), file->where);
      !valid) {
    return std::unexpected(valid.error());
  }
  return ConvertedRoomRecords{.id = std::string(room_id),
                              .zone = zone_id,
                              .navigation = std::move(document->navigation),
                              .gameplay = std::move(document->gameplay)};
}

Result<std::string> ConvertedRoomIdOf(const DataStore& store,
                                      const DataStore::Entry& entry) {
  auto source = FindConvertedSource(
      store, {.lba = entry.lba,
              .rounded_size = std::uint64_t{entry.SectorCount()} *
                              DataStore::kDataSectorBytes,
              .extension = kRoomExtension,
              .converter = kRoomConverterName});
  if (!source) {
    return std::unexpected(std::format("{}{}", source.error(), kRerunRooms));
  }
  return source->conversion->id;
}

namespace {

// The extracted room file a read of `file` starts, or null.
const DataStore::Entry* LiveRoomFile(const DataStore* store,
                                     DiscFileExtent file) {
  if (store == nullptr || file.sector <= 0) return nullptr;
  const auto sector = static_cast<std::uint32_t>(file.sector);
  const DataStore::Entry* const entry = store->FindBySector(sector);
  if (entry == nullptr || entry->lba != sector ||
      !entry->path.ends_with(kRoomExtension)) {
    return nullptr;
  }
  return entry;
}

}  // namespace

std::optional<std::string> LiveConvertedRoomId(DiscFileExtent file) {
  const DataStore* const store = DataStore::Get();
  const DataStore::Entry* const entry = LiveRoomFile(store, file);
  if (entry == nullptr) return std::nullopt;
  auto id = ConvertedRoomIdOf(*store, *entry);
  if (!id) return std::nullopt;
  return *std::move(id);
}

Result<SharedRoom> ReadLiveConvertedRoom(DiscFileExtent file) {
  return ReadConvertedRoom(DataStore::Get(), file);
}

Result<SharedRoom> ReadConvertedRoom(const DataStore* store,
                                     DiscFileExtent file) {
  const DataStore::Entry* const entry = LiveRoomFile(store, file);
  if (entry == nullptr) {
    return std::unexpected(std::format(
        "the read of sector {} ({} bytes) starts no extracted room file{}",
        file.sector, file.bytes, kRerunRooms));
  }
  auto room_id = ConvertedRoomIdOf(*store, *entry);
  if (!room_id) return std::unexpected(room_id.error());
  return LoadConvertedRoom(*store, *room_id);
}

}  // namespace VS::Content
