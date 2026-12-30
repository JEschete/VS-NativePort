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
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/SourceBytes.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Core/Log.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/NamedSources.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/ZoneAuthoring.hpp"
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
  // The catalogs room scripts name (Content/EventReferences.hpp).
  std::optional<Content::AnimationSetRequests> requests;
  std::optional<Content::AssetCatalog> assets;
  Content::EffectIds effects;
  // A zone, its rooms and images by its ZND, items by the item source,
  // actions by the executable, tiled backgrounds by their FAR file, and the
  // animation sets and asset files scripts name by their disc files. A
  // room's enemies come from the enemy catalogs, its templates from its zone.
  NamedSources sources;
  // The zone whose room table holds each room: its id and number.
  std::map<std::string, std::pair<std::string, std::uint32_t>, std::less<>>
      zone_of;
};

void AddZones(Catalogs& catalogs) {
  catalogs.sources.AddZones(catalogs.zones);
  for (const Content::ZoneRecord& zone : catalogs.zones) {
    for (const std::string& room : zone.rooms) {
      if (!room.empty()) {
        catalogs.zone_of.emplace(room, std::pair(zone.id, zone.legacy_zone));
      }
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
  AddZones(catalogs);
  // Without an item table no room may name an item.
  auto items = ReadPublishedItems(root);
  if (!items) return std::unexpected(items.error());
  catalogs.items = *std::move(items);
  catalogs.sources.AddItems(catalogs.items);
  // Without an action table no room may hold a trap.
  if (fs::exists(root / Platform::Utf8Path(Content::kActionsPath))) {
    auto text = ReadText(root, Content::kActionsPath);
    if (!text) return std::unexpected(text.error());
    auto actions = Content::ReadActionIds(*text);
    if (!actions) return std::unexpected(actions.error());
    catalogs.actions = *std::move(actions);
    for (const std::string& action : catalogs.actions) {
      if (!action.empty()) {
        catalogs.sources.Add(action, std::string(Content::kActionSource));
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
  // The animation set requests and asset catalog room scripts name; without
  // them the scripts keep those arguments as numbers.
  auto scripts = ReadScriptCatalogs(root, previous, catalogs.sources);
  if (!scripts) return std::unexpected(scripts.error());
  catalogs.requests = std::move(scripts->requests);
  catalogs.assets = std::move(scripts->assets);
  catalogs.effects = std::move(scripts->effects);
  auto backgrounds = Content::RoomBackgroundIdsOf(entries, previous);
  if (!backgrounds) return std::unexpected(backgrounds.error());
  catalogs.backgrounds = std::move(*backgrounds);
  for (const auto& [key, id] : catalogs.backgrounds) {
    const ConversionOutput* output = previous.Find(id);
    if (output != nullptr) catalogs.sources.Add(id, output->source);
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
  auto file = Content::EncodeRoom(decoded.room, &decoded.import, backgrounds,
                                  Content::FileListReader(decoded.sound_files));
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
  const auto& sounds = read->room.gameplay.sound_effects;
  for (std::size_t i = 0; i < sounds.size(); ++i) {
    if (*sounds[i].sequence !=
        *decoded.room.gameplay.sound_effects[i].sequence) {
      return std::unexpected(where + ": changed sound program " + sounds[i].id);
    }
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
  auto decoded = Content::DecodeRoom(*file, catalogs.backgrounds, id);
  if (!decoded) return std::unexpected(decoded.error());
  if (auto rebuilt = CheckRebuild(source, *decoded, catalogs.backgrounds);
      !rebuilt) {
    return std::unexpected(rebuilt.error());
  }
  auto references = Content::RoomReferencesOf(
      {.zones = catalogs.zones,
       .items = catalogs.items,
       .backgrounds = catalogs.backgrounds,
       .actions = catalogs.actions,
       .enemy_imports = catalogs.enemy_imports,
       .requests = catalogs.requests ? &*catalogs.requests : nullptr,
       .assets = catalogs.assets ? &*catalogs.assets : nullptr,
       .effects = &catalogs.effects},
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
  for (auto& sound : decoded->sound_files) {
    room.files.push_back(std::move(sound));
  }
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
  auto dependencies =
      catalogs.sources.DependenciesOf(*json, id, context.hashes);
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

Result<std::size_t> WriteRooms(const fs::path& root,
                               const ConversionManifest& previous,
                               const ConverterBatch& batch,
                               std::span<const ConvertedRoom> rooms,
                               const BoundFiles& bound, bool force) {
  std::map<std::string, std::span<const std::byte>> pending;
  const auto add = [&pending](
                       std::string_view directory,
                       std::span<const ImageFile> files) -> Result<void> {
    for (const ImageFile& file : files) {
      const auto path = std::format("{}/{}", directory, file.name);
      if (!pending.emplace(path, file.bytes).second) {
        return std::unexpected("duplicate room output " + path);
      }
    }
    return {};
  };
  for (const ConvertedRoom& room : rooms) {
    if (auto added = add(room.directory, room.files); !added) {
      return std::unexpected(added.error());
    }
  }
  for (const auto& [directory, files] : bound) {
    if (auto added = add(directory, files); !added) {
      return std::unexpected(added.error());
    }
  }
  std::vector<OutputBytes> outputs;
  for (const auto& [name, bytes] : pending) outputs.push_back({name, bytes});
  return PublishImports(root, previous, std::span(&batch, 1), outputs, force);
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

Result<void> RecordRoom(ConverterBatch& batch, ConversionOutput& output) {
  std::ranges::sort(output.files);
  auto alias = LegacyAliasOf(output);
  if (!alias) return std::unexpected(alias.error());
  batch.outputs.push_back(output);
  batch.outputs.push_back(*std::move(alias));
  auto old = PreviousRoomId(output.source, output.id);
  if (!old.empty()) {
    batch.outputs.push_back(AliasOutputOf(output, std::move(old)));
  }
  return {};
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
    auto old = PreviousRoomId(source.path, id);
    if (!old.empty()) kept.push_back(AliasOutputOf(*output, std::move(old)));
  }
  return true;
}

// Upgrade the authored v15 fields, including changes to the old programs.
// The MPD import already records any differences from this canonical header.
Result<std::string> UpgradeSound(const Content::JsonDocument& record,
                                 std::string_view room_id, std::size_t slot,
                                 std::vector<ImageFile>& files) {
  constexpr std::size_t kInlineFields = 3;
  constexpr std::uint32_t kBankMask = 0x7FFF;
  constexpr std::uint32_t kMaxSourceSoundEntries = 4;
  const auto where =
      std::format("{}.gameplay.sound_effects[{}]", room_id, slot - 1);
  const Content::JsonMembers members(record, where);
  if (!record.is_object() || record.size() != kInlineFields) {
    return std::unexpected(where + ": expected a v15 sound record");
  }
  auto bank = members.Unsigned("sample_bank", kBankMask);
  if (!bank) return std::unexpected(bank.error());
  auto entries = members.Unsigned("entries", kMaxSourceSoundEntries);
  if (!entries) return std::unexpected(entries.error());
  auto text = members.String("programs");
  if (!text) return std::unexpected(text.error());
  auto programs = Content::source_bytes::Unhex(*text);
  if (!programs) return std::unexpected(where + ": invalid program hex");
  auto sound = Content::room_gameplay::ImportSoundEffect(
      room_id, slot, static_cast<std::uint32_t>(*entries),
      static_cast<std::uint32_t>(*bank), *programs, files);
  if (!sound) return std::unexpected(sound.error());
  return std::move(sound->id);
}

Result<void> PrepareUpgrade(const fs::path& root,
                            const ConversionManifest& previous,
                            ConversionOutput& output,
                            std::vector<ImageFile>& pending) {
  auto directory = Content::RoomDirectoryOf(output.id);
  if (!directory) return std::unexpected(directory.error());
  const auto path = std::format("{}/{}", *directory, Content::kRoomFile);
  if (std::ranges::find(output.files, path) == output.files.end()) {
    return std::unexpected(path + ": missing from the previous output");
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  constexpr std::uint32_t kPreviousSchema = 10;
  if (auto schema =
          Content::CheckJsonSchema(Content::JsonMembers(*json, path), path,
                                   Content::kRoomSchema, kPreviousSchema);
      !schema) {
    return std::unexpected(schema.error());
  }
  if (!json->contains("id") || json->at("id") != output.id ||
      !json->contains("gameplay") ||
      !json->at("gameplay").contains("sound_effects") ||
      !json->at("gameplay").at("sound_effects").is_array()) {
    return std::unexpected(path + ": expected the named room and sound array");
  }
  auto& sounds = json->at("gameplay").at("sound_effects");
  std::vector<ImageFile> files;
  for (std::size_t i = 0; i < sounds.size(); ++i) {
    auto id = UpgradeSound(sounds.at(i), output.id, i + 1, files);
    if (!id) return std::unexpected(id.error());
    sounds.at(i) = *std::move(id);
  }
  json->at("schema_version") = Content::kRoomSchemaVersion;
  // Bound previews are shared; check ownership only for the files we write.
  auto written = output;
  written.files = {path};
  for (auto& file : files) {
    file.name = *directory + "/" + file.name;
    written.files.push_back(file.name);
    output.files.push_back(file.name);
    pending.push_back(std::move(file));
  }
  if (auto owned = CheckAuthoringOwnership(previous, root, written, false);
      !owned) {
    return owned;
  }
  std::ranges::sort(output.files);
  pending.push_back({path, BytesOf(Content::FormatJsonText(*json) + "\n")});
  return {};
}

Result<RoomConversionReport> UpgradeRoomSounds(
    const fs::path& root, const ConversionManifest& previous,
    ConverterBatch& batch) {
  std::vector<ImageFile> pending;
  RoomConversionReport report;
  for (auto& output : batch.outputs) {
    if (!output.alias_of.empty()) continue;
    auto prepared = PrepareUpgrade(root, previous, output, pending);
    if (!prepared) return std::unexpected(prepared.error());
    ++report.converted;
  }
  std::vector<OutputBytes> writes;
  for (const auto& file : pending) writes.push_back({file.name, file.bytes});
  auto removed =
      PublishPreparedBatches(root, previous, std::span(&batch, 1), writes);
  if (!removed) return std::unexpected(removed.error());
  report.removed = *removed;
  return report;
}

Result<std::vector<ConvertedRoom>> ConvertNamedRooms(
    std::span<const SourceFile> sources, const RoomIdentities& identities,
    RoomContext& context) {
  std::vector<ConvertedRoom> rooms;
  rooms.reserve(sources.size());
  for (const SourceFile& source : sources) {
    auto room = ConvertRoom(source, identities.at(source.path), context);
    if (!room) {
      return std::unexpected(std::format("{}: {}", source.path, room.error()));
    }
    rooms.push_back(*std::move(room));
    constexpr std::size_t kProgressInterval = 25;
    if (rooms.size() % kProgressInterval == 0 ||
        rooms.size() == sources.size()) {
      Core::LogDebug("setup", "Rooms: {} of {} processed", rooms.size(),
                     sources.size());
    }
  }
  return rooms;
}

Result<std::vector<SourceFile>> ReadRoomSources(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<SourceFile> sources;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm ||
        !entry.path.ends_with(Content::kRoomExtension)) {
      continue;
    }
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    sources.push_back(*std::move(source));
  }
  return sources;
}

Result<RunStart> StartRoomConversion(const fs::path& root) {
  if (auto roles = UpgradeWorldRoles(root); !roles) {
    return std::unexpected(roles.error());
  }
  if (auto images = UpgradeZoneImages(root); !images) {
    return std::unexpected(images.error());
  }
  return StartRun(root);
}
}  // namespace

std::expected<RoomConversionReport, std::string> ConvertDiscRooms(
    const fs::path& root, bool force) {
  auto start = StartRoomConversion(root);
  if (!start) return std::unexpected(start.error());
  const ConversionManifest& previous = start->previous;
  ConverterBatch batch = StartBatch(previous, Content::kRoomConverterName,
                                    Content::kRoomConverterVersion, force);
  auto read = ReadRoomSources(root, start->entries);
  if (!read) return std::unexpected(read.error());
  const auto& sources = *read;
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
  constexpr std::uint32_t kInlineRoomSounds = 15;
  const auto version = previous.converters.find(Content::kRoomConverterName);
  if (!force && version != previous.converters.end() &&
      version->second == kInlineRoomSounds) {
    const auto recorded =
        std::ranges::count(previous.outputs, Content::kRoomConverterName,
                           &ConversionOutput::converter);
    if (!AllUnchanged(previous, root, sources, *identities, *catalogs, hashes,
                      kept) ||
        !std::cmp_equal(kept.size(), recorded)) {
      return std::unexpected(
          "mpd-room v15 inputs or outputs changed; preserve authored edits "
          "before reconverting with --force");
    }
    batch.outputs = std::move(kept);
    return UpgradeRoomSounds(root, previous, batch);
  }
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
  auto converted = ConvertNamedRooms(sources, *identities, context);
  if (!converted) return std::unexpected(converted.error());
  Core::LogDebug("setup", "Binding zone images and writing room files...");
  auto& rooms = *converted;
  auto bound = BoundImagesOf(rooms, zones);
  if (!bound) return std::unexpected(bound.error());
  for (ConvertedRoom& room : rooms) {
    if (auto recorded = RecordRoom(batch, room.output); !recorded) {
      return std::unexpected(recorded.error());
    }
  }
  if (auto owned = CheckOwnership(previous, rooms); !owned) {
    return std::unexpected(owned.error());
  }
  auto removed = WriteRooms(root, previous, batch, rooms, *bound, force);
  if (!removed) return std::unexpected(removed.error());
  report.converted = rooms.size();
  report.removed = *removed;
  return report;
}

}  // namespace VS::Extract
