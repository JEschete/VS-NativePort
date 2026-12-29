// Converted zone loading (ConvertedZones.hpp).
#include "Content/ConvertedZones.hpp"

#include <algorithm>
#include <array>
#include <charconv>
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
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/AssetHandle.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/TextFile.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kImageIdKind = "image";
constexpr std::string_view kZoneTextureDirectory = "textures/zone";

std::string Upper(std::string_view text) {
  std::string upper(text);
  std::ranges::transform(upper, upper.begin(), [](char value) {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A')
                                        : value;
  });
  return upper;
}

// The zone file's output from the znd-tables converter.
std::expected<ConvertedSource, std::string> ZoneSource(
    const DataStore& store, const DataStore::Entry& entry) {
  return FindConvertedSource(
      store, {.lba = entry.lba,
              .rounded_size = std::uint64_t{entry.SectorCount()} *
                              DataStore::kDataSectorBytes,
              .extension = kZndExtension,
              .converter = kZndTableConverterName});
}

std::expected<TimFile, std::string> TextureTim(const DataStore& store,
                                               std::string_view image_id) {
  auto document = LoadZoneTexture(store, image_id);
  if (!document) return std::unexpected(document.error());
  auto tim = TimFromImage(document->image, *document->provenance.tim);
  if (!tim) {
    return std::unexpected(std::format("{}: {}", image_id, tim.error()));
  }
  return tim;
}

std::expected<std::vector<std::byte>, std::string> TextureBytes(
    const DataStore& store, std::string_view image_id) {
  auto tim = TextureTim(store, image_id);
  if (!tim) return std::unexpected(tim.error());
  auto bytes = EncodeTim(*tim);
  if (!bytes) {
    return std::unexpected(std::format("{}: {}", image_id, bytes.error()));
  }
  return bytes;
}

// The image block the zone loader uploads of a zone texture: the TIM's
// pixels, without its palette.
std::expected<TimBlock, std::string> TextureBlock(const DataStore& store,
                                                  std::string_view image_id) {
  auto tim = TextureTim(store, image_id);
  if (!tim) return std::unexpected(tim.error());
  return std::move(tim->image);
}

// The published zone tables' text, in kPublishedZoneTables order.
struct TableSnapshot {
  std::array<std::string, kPublishedZoneTables.size()> tables;

  bool operator==(const TableSnapshot&) const = default;

  std::expected<std::string, std::string> Read(std::string_view path) const {
    for (std::size_t at = 0; at < kPublishedZoneTables.size(); ++at) {
      if (path == ZoneTablePath(kPublishedZoneTables.at(at))) {
        return tables.at(at);
      }
    }
    return std::unexpected(
        std::format("no captured zone table input {}", path));
  }
};

std::expected<TableSnapshot, std::string> SnapshotOf(const fs::path& root) {
  TableSnapshot snapshot;
  for (std::size_t at = 0; at < kPublishedZoneTables.size(); ++at) {
    const fs::path path =
        root / Platform::Utf8Path(ZoneTablePath(kPublishedZoneTables.at(at)));
    auto text = ReadTextFile(path);
    if (!text) return std::unexpected(text.error());
    snapshot.tables.at(at) = *std::move(text);
  }
  return snapshot;
}

// The zone tables last read, kept while their files are unchanged: a zone
// change reads them, and a later one usually finds them unchanged.
class ZoneTableCache {
 public:
  std::expected<SharedZoneRecords, std::string> Load(const fs::path& root) {
    auto snapshot = SnapshotOf(root);
    if (!snapshot) return std::unexpected(snapshot.error());
    const std::scoped_lock lock(mutex_);
    if (zones_ && root == root_ && *snapshot == snapshot_) {
      return zones_;
    }
    auto zones = ReadZoneTables(
        [&snapshot](std::string_view path) { return snapshot->Read(path); },
        ZoneTableScope::kPublished);
    if (!zones) return std::unexpected(zones.error());
    auto shared =
        std::make_shared<const std::vector<ZoneRecord>>(std::move(*zones));
    root_ = root;
    snapshot_ = *std::move(snapshot);
    zones_ = shared;
    return shared;
  }

 private:
  std::mutex mutex_;
  fs::path root_;
  TableSnapshot snapshot_;
  SharedZoneRecords zones_;
};

ZoneTableCache& Tables() {
  static ZoneTableCache cache;
  return cache;
}

struct FoundZone {
  std::string path;  // the zone file, MAP/ZONE009.ZND
  SharedZoneRecords zones;
  const ZoneRecord* record = nullptr;
};

// The zone record of the extracted zone file starting at `lba`, which must
// have its znd-tables output.
std::expected<FoundZone, std::string> FindZoneRecord(const DataStore& store,
                                                     std::uint32_t lba) {
  const DataStore::Entry* const entry = store.FindBySector(lba);
  if (entry == nullptr || entry->lba != lba ||
      !entry->path.ends_with(kZndExtension)) {
    return std::unexpected(
        std::format("sector {} starts no extracted zone file", lba));
  }
  auto source = ZoneSource(store, *entry);
  if (!source) return std::unexpected(source.error());
  const auto number = ZoneFileNumber(entry->path);
  if (!number) {
    return std::unexpected(
        std::format("{} is not a MAP/ZONE<number>.ZND file", entry->path));
  }
  auto zones = Tables().Load(store.Root());
  if (!zones) return std::unexpected(zones.error());
  const auto zone =
      std::ranges::find(**zones, *number, &ZoneRecord::legacy_zone);
  if (zone == (*zones)->end()) {
    return std::unexpected(
        std::format("{}: no row of {} is zone {}", entry->path,
                    ZoneTablePath(ZoneTable::kZones), *number));
  }
  return FoundZone{.path = entry->path, .zones = *zones, .record = &*zone};
}

}  // namespace

std::string ZoneTextureRoleId(std::string_view zone_id, std::size_t slot,
                              const TimRect& rect) {
  const bool palette = std::cmp_greater_equal(rect.x, kRoomPaletteFirstColumn);
  return std::format("image.{}.{}-{:02}", zone_id,
                     palette ? "palette" : "texels", slot);
}

std::optional<std::size_t> ZoneTextureSlot(std::string_view stem) {
  if (stem.empty()) return std::nullopt;
  std::size_t slot = 0;
  const auto [ptr, error] =
      std::from_chars(stem.data(), stem.data() + stem.size(), slot);
  if (error != std::errc() || ptr != stem.data() + stem.size() ||
      std::format("{:02}", slot) != stem) {
    return std::nullopt;
  }
  return slot;
}

std::string ZoneTextureId(std::uint32_t legacy_zone, std::size_t index) {
  return std::format("{}.map.zone{:03}.{:02}", kImageIdKind, legacy_zone,
                     index);
}

std::expected<ZoneTextureLocation, std::string> ZoneTextureLocationOf(
    std::string_view image_id) {
  const std::size_t last = image_id.rfind('.');
  if (!image_id.starts_with(kImageIdKind) || last == std::string_view::npos ||
      last + 1 == image_id.size() ||
      !std::ranges::all_of(image_id.substr(last + 1), [](char value) {
        return value >= '0' && value <= '9';
      })) {
    return std::unexpected(
        std::format("'{}' is not a zone texture id", image_id));
  }
  const std::string zone_id = std::format(
      "{}{}", kZoneIdKind,
      image_id.substr(kImageIdKind.size(), last - kImageIdKind.size()));
  auto source = DiscPathOfFileId(kZoneIdKind, zone_id, kZndExtension);
  if (!source) {
    return std::unexpected(
        std::format("'{}' is not a zone texture id", image_id));
  }
  const std::string_view path = *source;
  const std::size_t slash = path.rfind('/');
  const std::string_view stem =
      path.substr(slash + 1, path.size() - slash - 1 - kZndExtension.size());
  return ZoneTextureLocation{
      .directory = std::format("{}/{}", kZoneTextureDirectory, Upper(stem)),
      .stem = std::string(image_id.substr(last + 1)),
      .source = *std::move(source)};
}

// Zone texture `image_id` as `decode` reads its files, checked against its
// zone's manifest output.
namespace {

std::expected<ZoneTextureLocation, std::string> LocateZoneImage(
    const DataStore& store, std::string_view image_id) {
  constexpr std::string_view kPrefix = "image.";
  if (!image_id.starts_with("image.zone.")) {
    return ZoneTextureLocationOf(image_id);
  }
  const auto last = image_id.rfind('.');
  const auto zone = image_id.substr(kPrefix.size(), last - kPrefix.size());
  const auto role = image_id.substr(last + 1);
  const auto* manifest = store.Conversions();
  const auto* owner = manifest ? manifest->Find(zone) : nullptr;
  if (!owner || owner->converter != kZndTableConverterName ||
      !owner->alias_of.empty() ||
      !(role.starts_with("texels-") || role.starts_with("palette-"))) {
    return std::unexpected(std::format("unknown zone texture '{}'", image_id));
  }
  const auto number = ZoneFileNumber(owner->source);
  const auto slot = ZoneTextureSlot(role.substr(role.find('-') + 1));
  if (!number || !slot) {
    return std::unexpected(std::format("invalid zone texture '{}'", image_id));
  }
  auto location = ZoneTextureLocationOf(ZoneTextureId(*number, *slot));
  if (!location) return std::unexpected(location.error());
  const auto path = std::format("{}/{}{}", location->directory, location->stem,
                                kImageSidecarSuffix);
  if (!std::ranges::contains(owner->files, path)) {
    return std::unexpected(std::format("{} does not own {}", zone, path));
  }
  return location;
}

bool MatchesZoneImage(const ImageDocument& document, std::string_view requested,
                      const ConversionOutput& owner,
                      const ZoneTextureLocation& location) {
  if (document.id == requested) return true;
  if (!requested.starts_with("image.map.zone") || !document.provenance.tim) {
    return false;
  }
  const auto number = ZoneFileNumber(owner.source);
  const auto slot = ZoneTextureSlot(location.stem);
  return number && slot && requested == ZoneTextureId(*number, *slot) &&
         document.id ==
             ZoneTextureRoleId(owner.id, *slot, document.provenance.tim->image);
}

std::expected<ImageDocument, std::string> CheckedZoneTexture(
    const DataStore& store, std::string_view image_id,
    std::expected<ImageDocument, std::string> (*decode)(
        std::string_view, const ImageFileReader&)) {
  auto location = LocateZoneImage(store, image_id);
  if (!location) return std::unexpected(location.error());
  auto document =
      decode(location->stem,
             DirectoryFileReader(store.Root() /
                                 Platform::Utf8Path(location->directory)));
  if (!document) return std::unexpected(document.error());
  const DataStore::Entry* const zone = store.Find(location->source);
  if (zone == nullptr) {
    return std::unexpected(
        std::format("{}: its zone {} is not in the "
                    "extracted data",
                    image_id, location->source));
  }
  auto source = ZoneSource(store, *zone);
  if (!source) return std::unexpected(source.error());
  if (!MatchesZoneImage(*document, image_id, *source->conversion, *location) ||
      document->provenance.source != location->source ||
      document->provenance.source_sha256 != source->conversion->source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", image_id));
  }
  if (!document->provenance.tim) {
    return std::unexpected(std::format("{} records no source TIM", image_id));
  }
  return document;
}

}  // namespace

std::expected<ImageDocument, std::string> LoadZoneTexture(
    const DataStore& store, std::string_view image_id) {
  return CheckedZoneTexture(store, image_id, DecodeImageFiles);
}

std::expected<TimRect, std::string> LoadZoneTextureRect(
    const DataStore& store, std::string_view image_id) {
  auto document = CheckedZoneTexture(store, image_id, DecodeImageSidecar);
  if (!document) return std::unexpected(document.error());
  const std::optional<TimOrigin>& tim = document->provenance.tim;
  if (!tim) {
    return std::unexpected(std::format("{} records no source TIM", image_id));
  }
  return tim->image;
}

std::expected<SharedZoneRecords, std::string> LoadConvertedZoneTables(
    const DataStore& store) {
  return Tables().Load(store.Root());
}

std::expected<std::string, std::string> ZoneSlotRoomId(const DataStore& store,
                                                       std::uint32_t zone,
                                                       std::size_t slot) {
  auto zones = LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  const auto found = std::ranges::find(**zones, zone, &ZoneRecord::legacy_zone);
  if (found == (*zones)->end()) {
    return std::unexpected(
        std::format("the zone tables hold no zone {}", zone));
  }
  const std::string& id = found->id;
  if (slot >= found->rooms.size()) {
    return std::unexpected(std::format("{} has no room slot {}", id, slot));
  }
  if (found->rooms[slot].empty()) {
    return std::unexpected(std::format("{} room slot {} is empty", id, slot));
  }
  return found->rooms[slot];
}

std::expected<ZndFile, std::string> ZndFileOf(const ZoneRecord& zone,
                                              const ZoneFileResolver& resolve) {
  ZndFile file;
  file.music_id = zone.music_id;
  for (std::size_t slot = 0; slot < zone.rooms.size(); ++slot) {
    const std::string& room = zone.rooms[slot];
    if (room.empty()) {
      file.rooms.push_back({});
      continue;
    }
    auto entry = resolve.room(room);
    if (!entry) {
      return std::unexpected(
          std::format("{} room slot {}: {}", zone.id, slot, entry.error()));
    }
    file.rooms.push_back(*entry);
  }
  for (const ZoneEnemyRecord& enemy : zone.enemies) {
    auto entry = resolve.archetype(enemy.archetype);
    if (!entry) {
      return std::unexpected(std::format("{}: {}", enemy.id, entry.error()));
    }
    file.enemies.push_back({.zud = *entry, .data = enemy.data});
  }
  if (!zone.textures.empty()) {
    std::vector<std::vector<std::byte>> textures;
    for (const std::string& image : zone.textures) {
      auto bytes = resolve.texture(image);
      if (!bytes) {
        return std::unexpected(std::format("{}: {}", zone.id, bytes.error()));
      }
      textures.push_back(*std::move(bytes));
    }
    file.textures = std::move(textures);
  }
  return file;
}

ZoneFileResolver StoreZoneResolver(const DataStore& store) {
  const auto file =
      [&store](
          std::string_view path) -> std::expected<ZndFileEntry, std::string> {
    const DataStore::Entry* const entry = store.Find(path);
    if (entry == nullptr) {
      return std::unexpected(
          std::format("{} is not in the extracted data", path));
    }
    return ZndFileEntry{
        .sector = static_cast<std::int32_t>(entry->lba),
        .bytes = static_cast<std::int32_t>(entry->SectorCount() *
                                           DataStore::kDataSectorBytes)};
  };
  const auto converted = [&store, file](std::string_view id,
                                        std::string_view converter)
      -> std::expected<ZndFileEntry, std::string> {
    const ConversionManifest* const manifest = store.Conversions();
    const ConversionOutput* const output =
        manifest == nullptr ? nullptr : manifest->Find(id);
    if (output == nullptr || output->converter != converter) {
      return std::unexpected(std::format("no {} output is {}", converter, id));
    }
    return file(output->source);
  };
  return {.file = file,
          .room = [converted](std::string_view room_id)
              -> std::expected<ZndFileEntry, std::string> {
            auto entry = converted(room_id, kRoomConverterName);
            if (!entry) {
              return std::unexpected(std::format(
                  "{} (run VS.Extract rooms <dir>)", entry.error()));
            }
            return entry;
          },
          .archetype = [converted](std::string_view archetype_id)
              -> std::expected<ZndFileEntry, std::string> {
            return converted(archetype_id, kZudArchetypeConverterName);
          },
          .texture =
              [&store](std::string_view image_id) {
                return TextureBytes(store, image_id);
              }};
}

namespace {

// The lowest index of `table` that lists asset `id`.
template <std::size_t Count>
std::expected<std::int32_t, std::string> AudioIndexOf(
    const AssetCatalog& catalog, const std::array<AssetHandle, Count>& table,
    std::string_view table_name, std::string_view id) {
  const std::optional<AssetHandle> handle = catalog.Find(id);
  if (!handle) {
    return std::unexpected(
        std::format("the asset catalog has no asset '{}'", id));
  }
  const auto found = std::ranges::find(table, *handle);
  if (found == table.end()) {
    return std::unexpected(std::format(
        "'{}' is not in the audio catalog's {} table", id, table_name));
  }
  return static_cast<std::int32_t>(found - table.begin());
}

}  // namespace

std::expected<ZoneAudio, std::string> ZoneAudioOf(const ZoneRecord& zone,
                                                  const AssetCatalog* catalog) {
  if (zone.music.empty() && zone.wave_bank.empty()) return ZoneAudio{};
  if (zone.music.empty() || zone.wave_bank.empty()) {
    return std::unexpected(std::format(
        "{}: music and wave_bank are both set or both empty", zone.id));
  }
  if (catalog == nullptr) {
    return std::unexpected(
        std::format("{}: no asset catalog resolves its music", zone.id));
  }
  const AudioCatalog& audio = catalog->Audio();
  auto music = AudioIndexOf(*catalog, audio.music, "music", zone.music);
  if (!music) {
    return std::unexpected(std::format("{} music: {}", zone.id, music.error()));
  }
  if (*music == 0) {
    return std::unexpected(std::format(
        "{} music: '{}' is music 0, which plays nothing", zone.id, zone.music));
  }
  auto wave =
      AudioIndexOf(*catalog, audio.wave_banks, "wave_banks", zone.wave_bank);
  if (!wave) {
    return std::unexpected(
        std::format("{} wave_bank: {}", zone.id, wave.error()));
  }
  return ZoneAudio{.music = *music, .wave_bank = *wave};
}

std::expected<ZoneAudio, std::string> LegacyZoneAudio(const DataStore& store,
                                                      std::uint32_t zone) {
  auto zones = LoadConvertedZoneTables(store);
  if (!zones) return std::unexpected(zones.error());
  const auto found = std::ranges::find(**zones, zone, &ZoneRecord::legacy_zone);
  if (found == (*zones)->end()) {
    return std::unexpected(
        std::format("the zone tables hold no zone {}", zone));
  }
  return ZoneAudioOf(*found, store.Catalog());
}

std::expected<SharedLiveZone, std::string> LoadLiveZone(const DataStore& store,
                                                        std::uint32_t lba) {
  auto found = FindZoneRecord(store, lba);
  if (!found) return std::unexpected(found.error());
  const ZoneRecord& record = *found->record;
  const ZoneFileResolver resolve = StoreZoneResolver(store);
  auto zone = std::make_shared<LiveZone>();
  zone->id = record.id;
  zone->music_id = record.music_id;
  auto audio = ZoneAudioOf(record, store.Catalog());
  if (!audio) return std::unexpected(audio.error());
  zone->audio = *audio;
  for (std::size_t slot = 0; slot < record.rooms.size(); ++slot) {
    const std::string& room = record.rooms[slot];
    if (room.empty()) {
      zone->room_files.emplace_back();
      continue;
    }
    auto entry = resolve.room(room);
    if (!entry) {
      return std::unexpected(
          std::format("{} room slot {}: {}", record.id, slot, entry.error()));
    }
    zone->room_files.push_back(
        {.sector = entry->sector, .bytes = entry->bytes});
  }
  for (const std::string& image : record.textures) {
    auto block = TextureBlock(store, image);
    if (!block) {
      return std::unexpected(std::format("{}: {}", record.id, block.error()));
    }
    zone->textures.push_back(*std::move(block));
  }
  return zone;
}

std::expected<SharedLiveZone, std::string> ReadLiveConvertedZone(
    DiscFileExtent file) {
  const DataStore* const store = DataStore::Get();
  if (store == nullptr) {
    return std::unexpected("no extracted data is open");
  }
  if (file.sector <= 0) {
    return std::unexpected(
        std::format("sector {} starts no extracted zone file", file.sector));
  }
  return LoadLiveZone(*store, static_cast<std::uint32_t>(file.sector));
}

}  // namespace VS::Content
