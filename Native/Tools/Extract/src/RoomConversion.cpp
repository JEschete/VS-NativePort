// The mpd-room converter (RoomConversion.hpp).
#include "Extract/RoomConversion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/RoomNaming.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;
using Content::ConversionManifest;
using Content::ConversionOutput;
using Content::DataStore;
using Content::ImageFile;
using Content::SourceDependency;

constexpr std::string_view kRawForm = "raw";

template <typename T>
using Result = std::expected<T, std::string>;

std::string TextOf(std::span<const std::byte> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::vector<std::byte> BytesOf(std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

Result<std::string> ReadText(const fs::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  return TextOf(*bytes);
}

// The catalogs rooms name other assets from, and the disc file each id they
// name comes from.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct Catalogs {
  std::vector<Content::ZoneRecord> zones;
  std::vector<Content::ItemDefinition> items;
  std::vector<Content::RoomBackgroundId> backgrounds;
  Content::ActionIds actions;
  std::vector<Content::RoomEnemyImport> enemy_imports;
  // A zone's rooms and images by their zone's ZND, items by the item source,
  // actions by the executable and tiled backgrounds by their FAR file. A
  // room's enemies come from the enemy catalogs, its templates from its zone.
  std::map<std::string, std::string, std::less<>> sources;
  // The zone whose room table holds each room: its id and number.
  std::map<std::string, std::pair<std::string, std::uint32_t>, std::less<>>
      zone_of;
};

void AddZoneSources(Catalogs& catalogs) {
  for (const Content::ZoneRecord& zone : catalogs.zones) {
    const std::string znd = Content::ZoneFilePath(zone.legacy_zone);
    for (const std::string& room : zone.rooms) {
      if (room.empty()) continue;
      catalogs.sources.emplace(room, znd);
      catalogs.zone_of.emplace(room, std::pair(zone.id, zone.legacy_zone));
    }
    for (const std::string& image : zone.textures) {
      catalogs.sources.emplace(image, znd);
    }
  }
}

Result<Catalogs> LoadCatalogs(const fs::path& root,
                              std::span<const DataStore::Entry> entries,
                              const ConversionManifest& previous) {
  Catalogs catalogs;
  auto zones = Content::ReadZoneTables(
      [&root](std::string_view path) { return ReadText(root, path); },
      Content::ZoneTableScope::kPublished);
  if (!zones) {
    return std::unexpected(std::format(
        "the zone tables: {} (convert the zones first)", zones.error()));
  }
  catalogs.zones = std::move(*zones);
  AddZoneSources(catalogs);
  // Without an item table no room may name an item.
  if (fs::exists(root / Platform::Utf8Path(Content::kItemTablePath))) {
    auto text = ReadText(root, Content::kItemTablePath);
    if (!text) return std::unexpected(text.error());
    auto items = Content::ParseItems(*text);
    if (!items) {
      return std::unexpected(
          std::format("{}: {}", Content::kItemTablePath, items.error()));
    }
    catalogs.items.assign(items->Definitions().begin(),
                          items->Definitions().end());
    for (const Content::ItemDefinition& item : catalogs.items) {
      catalogs.sources.emplace(item.id, Content::kItemSource);
    }
  }
  // Without an action table no room may hold a trap.
  if (fs::exists(root / Platform::Utf8Path(Content::kActionsPath))) {
    auto text = ReadText(root, Content::kActionsPath);
    if (!text) return std::unexpected(text.error());
    auto actions = Content::ReadActionIds(*text);
    if (!actions) return std::unexpected(actions.error());
    catalogs.actions = *std::move(actions);
    for (const std::string& action : catalogs.actions) {
      if (!action.empty()) {
        catalogs.sources.emplace(action, Content::kActionSource);
      }
    }
  }
  // Without an enemy-imports table no room may place a zone's enemy.
  if (fs::exists(root / Platform::Utf8Path(Content::kEnemyImportsPath))) {
    auto text = ReadText(root, Content::kEnemyImportsPath);
    if (!text) return std::unexpected(text.error());
    auto imports =
        Content::ReadRoomEnemyImports(*text, Content::kEnemyImportsPath);
    if (!imports) {
      return std::unexpected(
          std::format("{} (convert the enemies first)", imports.error()));
    }
    catalogs.enemy_imports = *std::move(imports);
  }
  auto backgrounds = Content::RoomBackgroundIdsOf(entries, previous);
  if (!backgrounds) return std::unexpected(backgrounds.error());
  catalogs.backgrounds = std::move(*backgrounds);
  for (const auto& [key, id] : catalogs.backgrounds) {
    const ConversionOutput* output = previous.Find(id);
    if (output != nullptr) catalogs.sources.emplace(id, output->source);
  }
  return catalogs;
}

// A zone's decoded file and texture pages, read once.
struct ZoneTextures {
  Content::ZndFile file;
  std::vector<Content::RoomZoneTexture> textures;
};

class ZoneCache {
 public:
  explicit ZoneCache(fs::path root) : root_(std::move(root)) {}

  Result<const ZoneTextures*> Of(std::uint32_t legacy_zone) {
    if (const auto found = zones_.find(legacy_zone); found != zones_.end()) {
      return &found->second;
    }
    const std::string path = Content::ZoneFilePath(legacy_zone);
    auto source = ReadSource(root_, path);
    if (!source) return std::unexpected(source.error());
    auto file = Content::DecodeZndFile(source->bytes);
    if (!file) {
      return std::unexpected(std::format("{}: {}", path, file.error()));
    }
    auto textures = Content::RoomZoneTexturesOf(*file);
    if (!textures) {
      return std::unexpected(std::format("{}: {}", path, textures.error()));
    }
    ZoneTextures zone{.file = *std::move(file),
                      .textures = *std::move(textures)};
    return &zones_.emplace(legacy_zone, std::move(zone)).first->second;
  }

 private:
  fs::path root_;
  std::map<std::uint32_t, ZoneTextures> zones_;
};

// Every string room.json holds, wherever it is.
void CollectStrings(const Content::JsonDocument& json,
                    std::set<std::string, std::less<>>& strings) {
  if (json.is_string()) {
    strings.insert(json.get<std::string>());
  } else if (json.is_structured()) {
    for (const auto& value : json) CollectStrings(value, strings);
  }
}

// The disc files the room's ids come from, its zone's always.
Result<std::vector<SourceDependency>> DependenciesOf(
    const Content::JsonDocument& json, const Catalogs& catalogs,
    std::string_view room_id, SourceHashes& hashes) {
  std::set<std::string, std::less<>> sources;
  if (const auto zone = catalogs.sources.find(room_id);
      zone != catalogs.sources.end()) {
    sources.insert(zone->second);
  }
  std::set<std::string, std::less<>> strings;
  CollectStrings(json, strings);
  for (const std::string& value : strings) {
    if (value == room_id) continue;
    if (const auto found = catalogs.sources.find(value);
        found != catalogs.sources.end()) {
      sources.insert(found->second);
    }
  }
  std::vector<SourceDependency> dependencies;
  for (const std::string& source : sources) {
    auto hash = hashes.Of(source);
    if (!hash) return std::unexpected(hash.error());
    dependencies.push_back({.source = source, .source_sha256 = *hash});
  }
  return dependencies;
}

// A zone's preview image of page TIM `image` through palette word `clut`.
struct BoundImage {
  std::uint32_t zone = 0;  // the zone's legacy_zone
  std::uint32_t image = 0;
  std::uint16_t clut = 0;
  auto operator<=>(const BoundImage&) const = default;
};

// NOLINTNEXTLINE(bugprone-exception-escape): std::set's noexcept move.
struct ConvertedRoom {
  ConversionOutput output;
  std::string directory;
  Content::RoomEnemyBindings enemy_imports;
  std::vector<ImageFile> files;  // named within `directory`
  std::set<BoundImage> bound;
};

struct RoomContext {
  const Catalogs& catalogs;
  ZoneCache& zones;
  SourceHashes& hashes;
};

// `directory`'s path back to the data root: ../ for each of its parts.
std::string UpToRoot(std::string_view directory) {
  std::string up;
  const auto parts = std::ranges::count(directory, '/') + 1;
  for (std::ptrdiff_t part = 0; part < parts; ++part) up += "../";
  return up;
}

// The bytes the records and import encode back to must be the source's.
Result<void> CheckRebuild(
    const SourceFile& source, const Content::RoomDecoded& decoded,
    std::span<const Content::RoomBackgroundId> backgrounds) {
  auto file = Content::EncodeRoom(decoded.room, &decoded.import, backgrounds);
  if (!file) return std::unexpected(file.error());
  auto bytes = Content::EncodeMpdFile(*file);
  if (!bytes) return std::unexpected(bytes.error());
  if (*bytes != source.bytes) {
    return std::unexpected("the records and import do not rebuild the room");
  }
  return {};
}

// room.json and import/room.json must read back to the records and import.
Result<void> CheckReadBack(const ConvertedRoom& room,
                           const Content::RoomDecoded& decoded,
                           const Content::RoomReferences& references,
                           std::span<const Content::RoomZoneTexture> textures) {
  const auto file = [&room](std::string_view name) -> const ImageFile& {
    return *std::ranges::find(room.files, name, &ImageFile::name);
  };
  const std::string where =
      std::format("{}/{}", room.directory, Content::kRoomFile);
  auto json = Content::ParseJsonText(file(Content::kRoomFile).bytes, where);
  if (!json) return std::unexpected(json.error());
  auto read = Content::RoomOf(
      *json, references, Content::FileListReader(room.files), textures, where);
  if (!read) return std::unexpected(read.error());
  if (read->id != room.output.id || read->room != decoded.room) {
    return std::unexpected(where + " does not read back to the room");
  }
  const std::string import_where =
      std::format("{}/{}", room.directory, Content::kRoomImportFile);
  auto import_json = Content::ParseJsonText(
      file(Content::kRoomImportFile).bytes, import_where);
  if (!import_json) return std::unexpected(import_json.error());
  auto import = Content::RoomImportOf(*import_json, import_where);
  if (!import) return std::unexpected(import.error());
  if (import->import != decoded.import ||
      import->enemy_imports != room.enemy_imports ||
      import->source.source != room.output.source ||
      import->source.source_sha256 != room.output.source_sha256) {
    return std::unexpected(import_where + " does not read back to the import");
  }
  return {};
}

Result<ConvertedRoom> ConvertRoom(const SourceFile& source,
                                  const RoomIdentity& identity,
                                  RoomContext& context) {
  const std::string& id = identity.id;
  auto directory = Content::RoomDirectoryOf(id);
  if (!directory) return std::unexpected(directory.error());
  auto file = Content::DecodeMpdFile(source.bytes);
  if (!file) return std::unexpected(file.error());
  const Catalogs& catalogs = context.catalogs;
  auto decoded = Content::DecodeRoom(*file, catalogs.backgrounds);
  if (!decoded) return std::unexpected(decoded.error());
  if (auto rebuilt = CheckRebuild(source, *decoded, catalogs.backgrounds);
      !rebuilt) {
    return std::unexpected(rebuilt.error());
  }
  auto references =
      Content::RoomReferencesOf({.zones = catalogs.zones,
                                 .items = catalogs.items,
                                 .backgrounds = catalogs.backgrounds,
                                 .actions = catalogs.actions,
                                 .enemy_imports = catalogs.enemy_imports},
                                id);
  if (!references) return std::unexpected(references.error());
  auto bound = Content::BindRoomEnemies(decoded->room, *references,
                                        catalogs.enemy_imports);
  if (!bound) return std::unexpected(bound.error());
  ConvertedRoom room;
  room.directory = *std::move(directory);
  room.enemy_imports = *std::move(bound);
  // A room no zone holds binds no texture page.
  std::span<const Content::RoomZoneTexture> textures;
  Content::RoomGeometryGltfSpec spec;
  const auto zone = catalogs.zone_of.find(id);
  if (zone != catalogs.zone_of.end()) {
    const std::uint32_t legacy_zone = zone->second.second;
    auto cached = context.zones.Of(legacy_zone);
    if (!cached) return std::unexpected(cached.error());
    textures = (*cached)->textures;
    auto bound = Content::RoomBoundImageDirectory(legacy_zone);
    if (!bound) return std::unexpected(bound.error());
    spec.image_uri = [&room, zone_id = legacy_zone,
                      uri = UpToRoot(room.directory) + *bound](
                         std::uint32_t image, std::uint16_t clut) {
      room.bound.insert({.zone = zone_id, .image = image, .clut = clut});
      return std::format("{}/{}", uri,
                         Content::RoomBoundImageName(image, clut));
    };
  }
  spec.textures = textures;
  auto json =
      Content::RoomJson(id, decoded->room, *references, identity.display_name);
  if (!json) return std::unexpected(json.error());
  auto files = Content::RoomFiles(decoded->room, *references, spec);
  if (!files) return std::unexpected(files.error());
  room.output = {.id = id,
                 .source = source.path,
                 .source_sha256 = HashOf(source),
                 .converter = std::string(Content::kRoomConverterName),
                 .files = {},
                 .dependencies = {},
                 .unreferenced = zone == catalogs.zone_of.end(),
                 .note = {},
                 .alias_of = {}};
  room.files = *std::move(files);
  room.files.push_back(
      {.name = std::string(Content::kRoomFile),
       .bytes = BytesOf(Content::FormatJsonText(*json) + "\n")});
  room.files.push_back(
      {.name = std::string(Content::kRoomImportFile),
       .bytes = BytesOf(Content::FormatJsonText(Content::RoomImportJson(
                            {.source = room.output.source,
                             .source_sha256 = room.output.source_sha256},
                            decoded->import, room.enemy_imports)) +
                        "\n")});
  if (auto read = CheckReadBack(room, *decoded, *references, textures); !read) {
    return std::unexpected(read.error());
  }
  auto dependencies = DependenciesOf(*json, catalogs, id, context.hashes);
  if (!dependencies) return std::unexpected(dependencies.error());
  room.output.dependencies = *std::move(dependencies);
  for (const ImageFile& each : room.files) {
    room.output.files.push_back(
        std::format("{}/{}", room.directory, each.name));
  }
  return room;
}

// The preview images' paths and bytes, by directory.
using BoundFiles = std::map<std::string, std::vector<ImageFile>>;

Result<BoundFiles> BoundImagesOf(std::span<ConvertedRoom> rooms,
                                 ZoneCache& zones) {
  std::set<BoundImage> wanted;
  for (ConvertedRoom& room : rooms) {
    for (const BoundImage& image : room.bound) {
      auto directory = Content::RoomBoundImageDirectory(image.zone);
      if (!directory) return std::unexpected(directory.error());
      room.output.files.push_back(
          std::format("{}/{}", *directory,
                      Content::RoomBoundImageName(image.image, image.clut)));
      wanted.insert(image);
    }
  }
  BoundFiles files;
  for (const BoundImage& image : wanted) {
    auto zone = zones.Of(image.zone);
    if (!zone) return std::unexpected(zone.error());
    auto png =
        Content::RoomBoundImagePng((*zone)->file, image.image, image.clut);
    if (!png) {
      return std::unexpected(std::format(
          "{}: {}", Content::ZoneFilePath(image.zone), png.error()));
    }
    auto directory = Content::RoomBoundImageDirectory(image.zone);
    if (!directory) return std::unexpected(directory.error());
    files[*directory].push_back(
        {.name = Content::RoomBoundImageName(image.image, image.clut),
         .bytes = *std::move(png)});
  }
  return files;
}

// Refuses a file another converter's output lists.
Result<void> CheckOwnership(const ConversionManifest& previous,
                            std::span<const ConvertedRoom> rooms) {
  std::unordered_set<std::string> foreign;
  for (const ConversionOutput& output : previous.outputs) {
    if (output.converter == Content::kRoomConverterName) continue;
    foreign.insert(output.files.begin(), output.files.end());
  }
  for (const ConvertedRoom& room : rooms) {
    for (const std::string& file : room.output.files) {
      if (foreign.contains(file)) {
        return std::unexpected(std::format(
            "{}: {} belongs to another converter", room.output.id, file));
      }
    }
  }
  return {};
}

Result<void> WriteRooms(const fs::path& root,
                        std::span<const ConvertedRoom> rooms,
                        const BoundFiles& bound) {
  const auto write = [&root](std::string_view directory,
                             std::span<const ImageFile> files) {
    std::vector<OutputBytes> outputs;
    for (const ImageFile& file : files) {
      outputs.push_back({.name = file.name, .bytes = file.bytes});
    }
    return WriteOutputFiles(root / Platform::Utf8Path(directory), outputs);
  };
  for (const ConvertedRoom& room : rooms) {
    if (auto written = write(room.directory, room.files); !written) {
      return written;
    }
  }
  for (const auto& [directory, files] : bound) {
    if (auto written = write(directory, files); !written) {
      return written;
    }
  }
  return {};
}

// The compatibility alias of a room under the id of its disc file
// (room.map.map009), the id version 3 rooms had: an explicit mapping from the
// old key (ASSET_PIPELINE.md §6.3).
Result<ConversionOutput> LegacyAliasOf(const ConversionOutput& canonical) {
  auto legacy = Content::DiscFileId(Content::kRoomIdKind, canonical.source);
  if (!legacy) return std::unexpected(legacy.error());
  ConversionOutput alias = canonical;
  alias.id = *std::move(legacy);
  alias.files.clear();
  alias.alias_of = canonical.id;
  alias.note = "Compatibility alias of " + canonical.id;
  return alias;
}

// Every room id the zone tables name must be a room file's id.
Result<void> CheckZoneRooms(const Catalogs& catalogs,
                            const RoomIdentities& identities) {
  for (const auto& [room, zone] : catalogs.zone_of) {
    if (RoomFileOf(identities, room) == nullptr) {
      return std::unexpected(std::format(
          "{} names room {}, which is no room file's id (VS.Extract authoring "
          "upgrades older room ids)",
          zone.first, room));
    }
  }
  return {};
}

// Whether each enemy-imports row room `id`'s import recorded binding still
// names the enemy it bound; false for an import that does not read.
bool BindingsCurrent(const fs::path& root, std::string_view id,
                     const Catalogs& catalogs) {
  auto directory = Content::RoomDirectoryOf(id);
  if (!directory) return false;
  const std::string path =
      std::format("{}/{}", *directory, Content::kRoomImportFile);
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return false;
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return false;
  auto import = Content::RoomImportOf(*json, path);
  if (!import) return false;
  return std::ranges::all_of(
      import->enemy_imports, [&](const Content::RoomEnemyBinding& bound) {
        const auto row = std::ranges::find(catalogs.enemy_imports, bound.row,
                                           &Content::RoomEnemyImport::id);
        return row != catalogs.enemy_imports.end() && row->enemy == bound.enemy;
      });
}

// Whether every room's output and alias are unchanged, its dependencies and
// the enemy-imports rows it bound too, and its files exist.
bool AllUnchanged(const ConversionManifest& previous, const fs::path& root,
                  std::span<const SourceFile> sources,
                  const RoomIdentities& identities, const Catalogs& catalogs,
                  SourceHashes& hashes, std::vector<ConversionOutput>& kept) {
  for (const SourceFile& source : sources) {
    const auto identity = identities.find(source.path);
    if (identity == identities.end()) return false;
    const std::string& id = identity->second.id;
    const ConversionOutput* recorded = previous.Find(id);
    if (recorded == nullptr) return false;
    ConversionOutput expected{
        .id = id,
        .source = source.path,
        .source_sha256 = HashOf(source),
        .converter = std::string(Content::kRoomConverterName),
        .files = {},
        .dependencies = recorded->dependencies,
        .unreferenced = !catalogs.zone_of.contains(id),
        .note = {},
        .alias_of = {}};
    for (SourceDependency& dependency : expected.dependencies) {
      auto hash = hashes.Of(dependency.source);
      if (!hash) return false;
      dependency.source_sha256 = *hash;
    }
    const ConversionOutput* output = MatchingOutput(previous, root, expected);
    if (output == nullptr || !BindingsCurrent(root, id, catalogs)) {
      return false;
    }
    auto alias = LegacyAliasOf(*output);
    const ConversionOutput* recorded_alias =
        alias ? previous.Find(alias->id) : nullptr;
    if (recorded_alias == nullptr || *recorded_alias != *alias) return false;
    kept.push_back(*output);
    kept.push_back(*recorded_alias);
  }
  return true;
}

}  // namespace

std::expected<RoomConversionReport, std::string> ConvertDiscRooms(
    const fs::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const ConversionManifest& previous = start->previous;
  ConverterBatch batch = StartBatch(previous, Content::kRoomConverterName,
                                    Content::kRoomConverterVersion, force);
  std::vector<SourceFile> sources;
  for (const DataStore::Entry& entry : start->entries) {
    if (entry.form != kRawForm ||
        !entry.path.ends_with(Content::kRoomExtension)) {
      continue;
    }
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    sources.push_back(*std::move(source));
  }
  // A data root without room files needs no zone tables.
  auto catalogs = sources.empty()
                      ? Result<Catalogs>(Catalogs{})
                      : LoadCatalogs(root, start->entries, previous);
  if (!catalogs) return std::unexpected(catalogs.error());
  auto identities = sources.empty() ? Result<RoomIdentities>(RoomIdentities{})
                                    : ReadRoomIdentities(root, start->entries);
  if (!identities) return std::unexpected(identities.error());
  if (auto named = CheckZoneRooms(*catalogs, *identities); !named) {
    return std::unexpected(named.error());
  }
  SourceHashes hashes(root);
  RoomConversionReport report;
  std::vector<ConversionOutput> kept;
  if (batch.reuse && AllUnchanged(previous, root, sources, *identities,
                                  *catalogs, hashes, kept)) {
    report.unchanged = sources.size();
    auto removed = PublishUnchanged(root, previous, batch, std::move(kept));
    if (!removed) return std::unexpected(removed.error());
    report.removed = *removed;
    return report;
  }
  ZoneCache zones(root);
  RoomContext context{.catalogs = *catalogs, .zones = zones, .hashes = hashes};
  std::vector<ConvertedRoom> rooms;
  for (const SourceFile& source : sources) {
    auto room = ConvertRoom(source, identities->at(source.path), context);
    if (!room) {
      return std::unexpected(std::format("{}: {}", source.path, room.error()));
    }
    rooms.push_back(*std::move(room));
  }
  auto bound = BoundImagesOf(rooms, zones);
  if (!bound) return std::unexpected(bound.error());
  for (ConvertedRoom& room : rooms) {
    std::ranges::sort(room.output.files);
    auto alias = LegacyAliasOf(room.output);
    if (!alias) return std::unexpected(alias.error());
    batch.outputs.push_back(room.output);
    batch.outputs.push_back(*std::move(alias));
  }
  if (auto owned = CheckOwnership(previous, rooms); !owned) {
    return std::unexpected(owned.error());
  }
  auto removed = PublishBatch(root, previous, batch,
                              [&] { return WriteRooms(root, rooms, *bound); });
  if (!removed) return std::unexpected(removed.error());
  report.converted = rooms.size();
  report.removed = *removed;
  return report;
}

}  // namespace VS::Extract
