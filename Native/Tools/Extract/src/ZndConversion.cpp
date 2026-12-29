// The znd-tables converter (ZndConversion.hpp).
#include "Extract/ZndConversion.hpp"

#include <algorithm>
#include <array>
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
#include <system_error>
#include <utility>
#include <vector>

#include "Audio/SoundBanks.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/TimImage.hpp"
#include "Extract/ZoneAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;
using Content::ConversionManifest;
using Content::ConversionOutput;
using Content::DataStore;
using Content::ImageDocument;
using Content::ImageFile;
using Content::SourceDependency;
using Content::ZndFileEntry;
using Content::ZoneRecord;
using Content::ZoneTable;

constexpr std::string_view kRawForm = "raw";
constexpr std::size_t kWordBytes = 4;
constexpr unsigned kByteBits = 8;
// The texture section's offset word in the zone header, and the bytes before
// its first TIM: the four table sizes, the count and the TIM's size word.
constexpr std::size_t kTexturesOffsetAt = 0x10;
constexpr std::size_t kTextureTableAt = 4 * kWordBytes;
// The note each zone texture's sidecar carries.
std::string ZoneTextureNote() {
  return "A zone texture table TIM, kept as the 16-bit words the zone "
         "uploads. Room texture pages hold packed 4- or 8-bit indices until "
         "the rooms (#198) bind each page's depth and palette.";
}

std::uint32_t ReadWord(std::span<const std::byte> data, std::size_t at) {
  std::uint32_t word = 0;
  for (std::size_t index = 0; index < kWordBytes; ++index) {
    word |= std::to_integer<std::uint32_t>(data[at + index])
            << (kByteBits * index);
  }
  return word;
}

std::uint64_t RoundedSize(const DataStore::Entry& entry) {
  return std::uint64_t{entry.SectorCount()} * DataStore::kDataSectorBytes;
}

ZndFileEntry ReadOf(const DataStore::Entry& entry) {
  return {.sector = static_cast<std::int32_t>(entry.lba),
          .bytes = static_cast<std::int32_t>(RoundedSize(entry))};
}

std::expected<Content::ImageDepth, std::string> DepthOf(
    const Content::TimFile& tim) {
  switch (tim.Mode()) {
    case Content::TimPixelMode::kIndexed4:
      return Content::ImageDepth::kIndexed4;
    case Content::TimPixelMode::kIndexed8:
      return Content::ImageDepth::kIndexed8;
    case Content::TimPixelMode::kDirect15:
      return Content::ImageDepth::kDirect16;
    case Content::TimPixelMode::kDirect24:
      break;
  }
  return std::unexpected("24-bit TIMs have no native image depth");
}

struct ConvertedTexture {
  std::string id;
  Content::ZoneTextureLocation location;
  std::vector<ImageFile> files;
};

// The image files of the texture table's TIM `index`, which starts `offset`
// bytes into the zone.
std::expected<ConvertedTexture, std::string> ConvertTexture(
    const SourceFile& zone, const ZoneRecord& record, std::size_t index,
    std::span<const std::byte> payload, std::size_t offset) {
  const std::string where = std::format("{} texture {}", zone.path, index);
  auto decoded = Content::DecodeTim(payload);
  if (!decoded) {
    return std::unexpected(
        std::format("{}: {}", where, decoded.error().message));
  }
  if (decoded->bytes != payload.size()) {
    return std::unexpected(std::format("{}: {} bytes follow the TIM", where,
                                       payload.size() - decoded->bytes));
  }
  auto depth = DepthOf(decoded->tim);
  if (!depth) {
    return std::unexpected(std::format("{}: {}", where, depth.error()));
  }
  auto image = ImageFromTim(decoded->tim, *depth);
  if (!image) {
    return std::unexpected(std::format("{}: {}", where, image.error()));
  }
  const auto id =
      Content::ZoneTextureRoleId(record.id, index, decoded->tim.image.rect);
  auto location = Content::ZoneTextureLocationOf(
      Content::ZoneTextureId(record.legacy_zone, index));
  if (!location) return std::unexpected(location.error());
  const ImageDocument document{
      .id = id,
      .image = std::move(*image),
      .material = std::nullopt,
      .unreferenced = false,
      .provenance = {.source = zone.path,
                     .source_sha256 = HashOf(zone),
                     .offset = offset,
                     .tim = Content::OriginOf(decoded->tim),
                     .texture_page = std::nullopt,
                     .preview_palette = std::nullopt,
                     .dependencies = {},
                     .note = ZoneTextureNote()}};
  auto files = EncodeImageFiles(document, location->stem);
  if (!files) {
    return std::unexpected(std::format("{}: {}", where, files.error()));
  }
  const SourceFile tim{.path = where,
                       .bytes = {payload.begin(), payload.end()}};
  auto read_back = DecodeConvertedFiles(document, location->stem, *files, tim);
  if (!read_back) return std::unexpected(read_back.error());
  return ConvertedTexture{
      .id = id, .location = *std::move(location), .files = std::move(*files)};
}

// The TIM bytes a converted texture's files rebuild.
std::expected<std::vector<std::byte>, std::string> TextureBytesOf(
    const ConvertedTexture& texture) {
  auto document = Content::DecodeImageFiles(
      texture.location.stem, Content::FileListReader(texture.files));
  if (!document) return std::unexpected(document.error());
  if (!document->provenance.tim) {
    return std::unexpected(std::format("{} records no source TIM", texture.id));
  }
  auto tim = Content::TimFromImage(document->image, *document->provenance.tim);
  if (!tim) {
    return std::unexpected(std::format("{}: {}", texture.id, tim.error()));
  }
  return Content::EncodeTim(*tim);
}

std::vector<std::string> TableFiles() {
  std::vector<std::string> files;
  for (const ZoneTable table : Content::kPublishedZoneTables) {
    files.push_back(Content::ZoneTablePath(table));
    files.push_back(Content::ZoneTableSchemaPath(table));
  }
  return files;
}

class ZoneDependencies {
 public:
  ZoneDependencies(const fs::path& root,
                   std::span<const DataStore::Entry> entries,
                   const ConversionManifest& previous,
                   const PathIdentities& archetypes)
      : root_(root),
        entries_(entries),
        previous_(previous),
        archetypes_(archetypes),
        hashes_(root) {
    for (const auto& entry : entries) {
      if (entry.form == kRawForm) sources_.insert(entry.path);
    }
    for (std::string& path : ZoneIdentitySources(entries)) {
      naming_.insert(std::move(path));
    }
  }

  std::expected<std::vector<SourceDependency>, std::string> Of(
      const SourceFile& source, std::uint32_t legacy_zone) {
    auto zone = Content::DecodeZndFile(source.bytes);
    if (!zone) {
      return std::unexpected(std::format("{}: {}", source.path, zone.error()));
    }
    std::set<std::string, std::less<>> paths;
    for (std::size_t slot = 0; slot < zone->rooms.size(); ++slot) {
      const auto& room = zone->rooms[slot];
      if (room.sector == 0 && room.bytes == 0) continue;
      auto file = ZoneFileRead(entries_, room, Content::kRoomExtension);
      if (!file) {
        return std::unexpected(
            std::format("room slot {}: {}", slot, file.error()));
      }
      paths.insert((*file)->path);
    }
    // Zone and room ids use every zone's rooms and every area map's names,
    // including collision suffixes.
    paths.insert(naming_.begin(), naming_.end());
    for (std::size_t slot = 0; slot < zone->enemies.size(); ++slot) {
      const auto& enemy = zone->enemies[slot];
      auto file = ZoneFileRead(entries_, enemy.zud, ".ZUD");
      if (!file) {
        return std::unexpected(
            std::format("enemy {}'s ZUD: {}", slot, file.error()));
      }
      auto identity = IdentityOf(archetypes_, (*file)->path);
      if (!identity) return std::unexpected(identity.error());
      auto added = AddArchetype((*identity)->id, (*file)->path,
                                Content::ZoneEnemyId(legacy_zone, slot), paths);
      if (!added) return std::unexpected(added.error());
    }
    paths.erase(source.path);
    std::vector<SourceDependency> dependencies;
    for (const auto& path : paths) {
      auto hash = Hash(path);
      if (!hash) return std::unexpected(hash.error());
      dependencies.push_back({.source = path, .source_sha256 = *hash});
    }
    return dependencies;
  }

 private:
  std::expected<std::string, std::string> Hash(std::string_view path) {
    if (!sources_.contains(path)) {
      return std::unexpected(
          std::format("{}: dependency is not a raw files.tsv entry", path));
    }
    return hashes_.Of(path);
  }

  std::expected<void, std::string> AddArchetype(
      std::string_view id, std::string_view path, std::string_view enemy_id,
      std::set<std::string, std::less<>>& paths) {
    const ConversionOutput* output = previous_.Find(id);
    if (output == nullptr ||
        output->converter != Content::kZudArchetypeConverterName ||
        output->source != path) {
      return std::unexpected(std::format(
          "{} loads {}, which the {} converter has not recorded (convert "
          "the models first)",
          enemy_id, id, Content::kZudArchetypeConverterName));
    }
    const auto* files = previous_.FilesOf(*output);
    if (files == nullptr || files->files.empty() ||
        PresentOutput(root_, files) == nullptr) {
      return std::unexpected(
          std::format("{}: archetype output files are missing", id));
    }
    auto checked = CheckRecordedSource(path, output->source_sha256, paths);
    if (!checked) return checked;
    for (const auto& dependency : output->dependencies) {
      checked = CheckRecordedSource(dependency.source, dependency.source_sha256,
                                    paths);
      if (!checked) return checked;
    }
    return {};
  }

  std::expected<void, std::string> CheckRecordedSource(
      std::string_view path, std::string_view recorded,
      std::set<std::string, std::less<>>& paths) {
    auto hash = Hash(path);
    if (!hash) return std::unexpected(hash.error());
    if (*hash != recorded) {
      return std::unexpected(std::format(
          "{}: archetype dependency changed; convert the models first", path));
    }
    paths.insert(std::string(path));
    return {};
  }

  const fs::path& root_;
  std::span<const DataStore::Entry> entries_;
  const ConversionManifest& previous_;
  const PathIdentities& archetypes_;
  SourceHashes hashes_;
  std::set<std::string, std::less<>> sources_;
  std::set<std::string, std::less<>> naming_;
};

struct ZoneInput {
  SourceFile source;
  ConversionOutput expected;
};

std::expected<std::vector<ZoneInput>, std::string> ReadZoneInputs(
    const fs::path& root, const RunStart& start,
    const ZoneIdentities& identities, const PathIdentities& archetypes) {
  ZoneDependencies dependencies(root, start.entries, start.previous,
                                archetypes);
  std::vector<ZoneInput> inputs;
  for (const auto& entry : start.entries) {
    if (entry.form != kRawForm ||
        !entry.path.ends_with(Content::kZndExtension)) {
      continue;
    }
    const auto number = Content::ZoneFileNumber(entry.path);
    const auto identity = number ? identities.find(*number) : identities.end();
    if (identity == identities.end()) {
      return std::unexpected(
          std::format("{} is not a named MAP/ZONE<number>.ZND", entry.path));
    }
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    auto related = dependencies.Of(*source, *number);
    if (!related) {
      return std::unexpected(
          std::format("{}: {}", source->path, related.error()));
    }
    ConversionOutput expected{
        .id = identity->second.id,
        .source = source->path,
        .source_sha256 = HashOf(*source),
        .converter = std::string(Content::kZndTableConverterName),
        .files = {},
        .dependencies = *std::move(related),
        .unreferenced = false,
        .note = {},
        .alias_of = {}};
    inputs.push_back(
        {.source = *std::move(source), .expected = std::move(expected)});
  }
  return inputs;
}

// Whether every dependency `recorded` lists is in `expected` with the same
// hash: a newer converter may depend on more files, but no recorded input
// changed.
bool RecordedDependenciesKept(std::span<const SourceDependency> recorded,
                              std::span<const SourceDependency> expected) {
  return std::ranges::all_of(recorded, [&](const SourceDependency& dependency) {
    return std::ranges::find(expected, dependency) != expected.end();
  });
}

// The zone outputs a manifest records (not their aliases) match their inputs
// by source: a version that named zones by their file has other ids.
std::expected<void, std::string> CheckChangedInputs(
    const ConversionManifest& previous, std::span<const ZoneInput> inputs) {
  const auto recorded_count = std::ranges::count_if(
      previous.outputs, [](const ConversionOutput& value) {
        return value.converter == Content::kZndTableConverterName &&
               value.alias_of.empty();
      });
  if (recorded_count > 0 &&
      static_cast<std::size_t>(recorded_count) != inputs.size()) {
    return std::unexpected(
        "zone source set changed; preserve authored edits or explicitly use "
        "--force");
  }
  for (const auto& recorded : previous.outputs) {
    if (recorded.converter != Content::kZndTableConverterName ||
        !recorded.alias_of.empty()) {
      continue;
    }
    const auto input =
        std::ranges::find_if(inputs, [&](const ZoneInput& value) {
          return value.expected.source == recorded.source;
        });
    if (input == inputs.end() ||
        recorded.source_sha256 != input->expected.source_sha256 ||
        !RecordedDependenciesKept(recorded.dependencies,
                                  input->expected.dependencies)) {
      return std::unexpected(std::format(
          "{}: source or dependencies changed; preserve authored edits or "
          "explicitly use --force",
          recorded.id));
    }
  }
  return {};
}

// The compatibility alias of a zone under the id its file gave it before
// zone ids were semantic (zone.map.zone009): an explicit mapping from the old
// key (ASSET_PIPELINE.md §6.3).
ConversionOutput LegacyAliasOf(const ConversionOutput& canonical,
                               std::uint32_t legacy_zone) {
  ConversionOutput alias = canonical;
  alias.id = Content::LegacyZoneId(legacy_zone);
  alias.files.clear();
  alias.alias_of = canonical.id;
  alias.note = "Compatibility alias of " + canonical.id;
  return alias;
}

// The zone output `previous` records for `source`, not an alias.
const ConversionOutput* RecordedZoneOutput(const ConversionManifest& previous,
                                           std::string_view source) {
  const auto found = std::ranges::find_if(
      previous.outputs, [&](const ConversionOutput& value) {
        return value.converter == Content::kZndTableConverterName &&
               value.alias_of.empty() && value.source == source;
      });
  return found == previous.outputs.end() ? nullptr : &*found;
}

// Whether every zone's recorded output still matches its input, under its
// current id, with its files present. An output recorded under an older id or
// with fewer dependencies is adopted: it keeps its files and takes the
// input's id, dependencies and alias.
bool AllUnchanged(const ConversionManifest& previous, const fs::path& root,
                  std::span<const ZoneInput> inputs,
                  std::vector<ConversionOutput>& kept,
                  ZoneConversionReport& report) {
  for (const auto& input : inputs) {
    const ConversionOutput* recorded =
        RecordedZoneOutput(previous, input.expected.source);
    if (recorded == nullptr || recorded->files.empty() ||
        !RecordedDependenciesKept(recorded->dependencies,
                                  input.expected.dependencies)) {
      return false;
    }
    ConversionOutput compared = *recorded;
    compared.files.clear();
    compared.id = input.expected.id;
    compared.dependencies = input.expected.dependencies;
    if (compared != input.expected ||
        PresentOutput(root, recorded) == nullptr) {
      return false;
    }
    if (recorded->dependencies != input.expected.dependencies) {
      ++report.dependencies_recorded;
    }
    ConversionOutput output = *recorded;
    output.id = input.expected.id;
    output.dependencies = input.expected.dependencies;
    const auto number = Content::ZoneFileNumber(output.source);
    if (!number) return false;
    kept.push_back(LegacyAliasOf(output, *number));
    auto old = PreviousZoneId(*number, output.id);
    if (!old.empty()) kept.push_back(AliasOutputOf(output, std::move(old)));
    kept.push_back(std::move(output));
  }
  return true;
}

std::expected<void, std::string> WriteZones(
    const fs::path& root, std::span<const ConvertedZone> zones,
    const std::array<std::string, Content::kZoneTableCount>& tables) {
  // Without zones no output lists the tables, so none are written.
  if (zones.empty()) return {};
  std::map<std::string, std::vector<std::pair<std::string, std::string>>>
      by_directory;
  for (const ZoneTable table : Content::kPublishedZoneTables) {
    const std::string csv = Content::ZoneTablePath(table);
    const std::string schema = Content::ZoneTableSchemaPath(table);
    const std::string directory = csv.substr(0, csv.rfind('/'));
    by_directory[directory].emplace_back(
        csv.substr(csv.rfind('/') + 1),
        tables.at(static_cast<std::size_t>(table)));
    by_directory[directory].emplace_back(
        schema.substr(schema.rfind('/') + 1),
        Content::FormatTableSchema(Content::ZoneTableSpec(table)));
  }
  for (const auto& [directory, files] : by_directory) {
    std::vector<OutputBytes> outputs;
    for (const auto& [name, text] : files) {
      outputs.push_back(
          {.name = name,
           .bytes = std::as_bytes(std::span(text.data(), text.size()))});
    }
    if (auto written =
            WriteOutputFiles(root / Platform::Utf8Path(directory), outputs);
        !written) {
      return written;
    }
  }
  for (const ConvertedZone& zone : zones) {
    if (zone.image_files.empty()) continue;
    if (auto written = WriteImageFiles(
            root / Platform::Utf8Path(zone.image_directory), zone.image_files);
        !written) {
      return written;
    }
  }
  return {};
}

std::expected<void, std::string> ConvertMembership(
    const ZoneConversion& conversion, const Content::ZndFile& zone,
    ZoneRecord& record) {
  const SourceFile& source = conversion.znd;
  for (std::size_t slot = 0; slot < zone.rooms.size(); ++slot) {
    const ZndFileEntry& room = zone.rooms[slot];
    if (room.sector == 0 && room.bytes == 0) {
      record.rooms.emplace_back();
      continue;
    }
    auto file = ZoneFileRead(conversion.files, room, Content::kRoomExtension);
    if (!file) {
      return std::unexpected(
          std::format("{}: room slot {}: {}", source.path, slot, file.error()));
    }
    const auto identity = conversion.rooms == nullptr
                              ? RoomIdentities::const_iterator{}
                              : conversion.rooms->find((*file)->path);
    if (conversion.rooms == nullptr || identity == conversion.rooms->end()) {
      return std::unexpected(std::format("{}: room slot {}: {} has no room id",
                                         source.path, slot, (*file)->path));
    }
    record.rooms.push_back(identity->second.id);
  }
  if (conversion.archetypes == nullptr) {
    return std::unexpected(
        std::format("{}: the archetype ids are not given", source.path));
  }
  auto enemies = DecodeZoneEnemyRecords(source.path, zone, conversion.files,
                                        *conversion.archetypes);
  if (!enemies) return std::unexpected(enemies.error());
  record.enemies = std::move(*enemies);
  return {};
}

std::expected<std::vector<ConvertedTexture>, std::string> ConvertTextures(
    const SourceFile& source, const Content::ZndFile& zone,
    ZoneRecord& record) {
  std::vector<ConvertedTexture> textures;
  if (zone.textures) {
    if (zone.textures->empty()) {
      return std::unexpected(std::format(
          "{}: an empty texture table has no native form", source.path));
    }
    // Each TIM follows the table sizes, the count and its own size word.
    std::size_t offset = ReadWord(source.bytes, kTexturesOffsetAt) +
                         kTextureTableAt + kWordBytes;
    for (std::size_t index = 0; index < zone.textures->size(); ++index) {
      const std::vector<std::byte>& payload = zone.textures->at(index);
      offset += kWordBytes;
      auto texture = ConvertTexture(source, record, index, payload, offset);
      if (!texture) return std::unexpected(texture.error());
      record.textures.push_back(texture->id);
      textures.push_back(std::move(*texture));
      offset += payload.size();
    }
  }
  return textures;
}

std::expected<void, std::string> CheckZoneRebuild(
    const ZoneConversion& conversion, const ZoneRecord& record,
    std::span<const ConvertedTexture> textures) {
  const SourceFile& source = conversion.znd;
  // The rows and images must rebuild the zone byte for byte.
  const auto file_of =
      [&conversion](
          std::string_view path) -> std::expected<ZndFileEntry, std::string> {
    const auto found =
        std::ranges::find(conversion.files, path, &DataStore::Entry::path);
    if (found == conversion.files.end()) {
      return std::unexpected(std::format("{} is not extracted", path));
    }
    return ReadOf(*found);
  };
  const Content::ZoneFileResolver resolve{
      .file = file_of,
      .room = [&conversion, &file_of](std::string_view room_id)
          -> std::expected<ZndFileEntry, std::string> {
        const std::string* const path = RoomFileOf(*conversion.rooms, room_id);
        if (path == nullptr) {
          return std::unexpected(std::format("no room file is {}", room_id));
        }
        return file_of(*path);
      },
      .archetype = [&conversion, &file_of](std::string_view archetype_id)
          -> std::expected<ZndFileEntry, std::string> {
        const auto found = std::ranges::find_if(
            *conversion.archetypes, [archetype_id](const auto& identity) {
              return identity.second.id == archetype_id;
            });
        if (found == conversion.archetypes->end()) {
          return std::unexpected(
              std::format("no ZUD file is {}", archetype_id));
        }
        return file_of(found->first);
      },
      .texture = [&textures](std::string_view image_id)
          -> std::expected<std::vector<std::byte>, std::string> {
        const auto found =
            std::ranges::find(textures, image_id, &ConvertedTexture::id);
        if (found == textures.end()) {
          return std::unexpected(std::format("no image {}", image_id));
        }
        return TextureBytesOf(*found);
      }};
  auto rebuilt = Content::ZndFileOf(record, resolve);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  auto bytes = Content::EncodeZndFile(*rebuilt);
  if (!bytes) {
    return std::unexpected(std::format("{}: {}", source.path, bytes.error()));
  }
  if (*bytes != source.bytes) {
    return std::unexpected(
        std::format("{}: the converted rows and images do not rebuild the zone",
                    source.path));
  }
  return {};
}

std::expected<Content::ZoneTableText, std::string> CheckedZoneTables(
    const fs::path& root, std::span<const ConvertedZone> zones) {
  std::vector<ZoneRecord> records;
  for (const ConvertedZone& zone : zones) records.push_back(zone.record);
  std::ranges::sort(records, {}, &ZoneRecord::id);
  // The limbs name their actions from the action catalog, which converts
  // before the zones.
  const auto read_catalog =
      [&root](
          std::string_view path) -> std::expected<std::string, std::string> {
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!bytes) return std::unexpected(bytes.error());
    std::string text(bytes->size(), '\0');
    std::ranges::transform(*bytes, text.begin(), [](std::byte value) {
      return static_cast<char>(value);
    });
    return text;
  };
  const auto tables = Content::FormatZoneTables(records, read_catalog);
  if (!tables) return std::unexpected(tables.error());
  auto read_back = Content::ReadZoneTables(
      [&tables, &read_catalog](
          std::string_view path) -> std::expected<std::string, std::string> {
        for (const ZoneTable table : Content::kZoneTables) {
          if (Content::ZoneTablePath(table) == path) {
            return tables->at(static_cast<std::size_t>(table));
          }
        }
        return read_catalog(path);
      },
      Content::ZoneTableScope::kTemplates);
  if (!read_back) return std::unexpected(read_back.error());
  if (*read_back != records) {
    return std::unexpected("the zone tables do not read back to their zones");
  }
  return tables;
}

std::expected<std::vector<ConvertedZone>, std::string> ConvertZoneSources(
    std::span<const ZoneInput> inputs,
    std::span<const DataStore::Entry> entries, const RoomIdentities& rooms,
    const PathIdentities& archetypes, const ZoneIdentities& identities,
    const Content::AssetCatalog* catalog) {
  std::vector<ConvertedZone> zones;
  for (const auto& input : inputs) {
    auto zone = ConvertZone({.znd = input.source,
                             .files = entries,
                             .rooms = &rooms,
                             .archetypes = &archetypes,
                             .zones = &identities,
                             .catalog = catalog});
    if (!zone) return std::unexpected(zone.error());
    zone->output.dependencies = input.expected.dependencies;
    zones.push_back(std::move(*zone));
  }
  return zones;
}

}  // namespace

namespace {

// Whether entry `index` of `table` is the first to list its asset.
template <std::size_t Count>
bool FirstListing(const std::array<Content::AssetHandle, Count>& table,
                  std::size_t index) {
  const auto end = table.begin() + static_cast<std::ptrdiff_t>(index);
  return std::find(table.begin(), end, table.at(index)) == end;
}

}  // namespace

std::expected<ZoneAudioIds, std::string> ZoneAudioIdsOf(
    const Content::AssetCatalog* catalog, std::int32_t music_id) {
  if (music_id == 0) return ZoneAudioIds{};
  const auto file = Audio::WaveBankFileOfMusic(music_id);
  if (music_id < 0 ||
      static_cast<std::size_t>(music_id) >= Content::kMusicAssetCount ||
      !file || *file < 0 ||
      static_cast<std::size_t>(*file) >= Content::kWaveBankAssetCount) {
    return std::unexpected(std::format(
        "music {} is not in the audio catalog's music table", music_id));
  }
  if (catalog == nullptr) {
    return std::unexpected(
        std::format("music {} needs the asset catalog", music_id));
  }
  const Content::AudioCatalog& audio = catalog->Audio();
  const auto music_index = static_cast<std::size_t>(music_id);
  const auto wave_index = static_cast<std::size_t>(*file);
  if (!FirstListing(audio.music, music_index) ||
      !FirstListing(audio.wave_banks, wave_index)) {
    return std::unexpected(std::format(
        "music {} or its wave bank {} lists the asset an earlier entry lists",
        music_id, *file));
  }
  const Content::AssetRecord* music =
      catalog->Record(audio.music.at(music_index));
  const Content::AssetRecord* wave =
      catalog->Record(audio.wave_banks.at(wave_index));
  if (music == nullptr || wave == nullptr) {
    return std::unexpected(std::format(
        "music {} or its wave bank {} is no catalog asset", music_id, *file));
  }
  return ZoneAudioIds{.music = music->id, .wave_bank = wave->id};
}

std::expected<std::optional<Content::AssetCatalog>, std::string>
LoadAudioCatalog(const fs::path& root) {
  const fs::path assets =
      root / Content::kCatalogDirectory / Content::kAssetCatalogFile;
  std::error_code error;
  const bool exists = fs::exists(assets, error);
  if (error) {
    return std::unexpected(Platform::PathText(assets) + ": " + error.message());
  }
  if (!exists) return std::optional<Content::AssetCatalog>{};
  auto catalog = Content::AssetCatalog::Load(root, 1);
  if (!catalog) return std::unexpected(catalog.error());
  return std::optional<Content::AssetCatalog>{*std::move(catalog)};
}

std::expected<std::vector<Content::ZoneEnemyRecord>, std::string>
DecodeZoneEnemyRecords(std::string_view source, const Content::ZndFile& zone,
                       std::span<const Content::DataStore::Entry> files,
                       const PathIdentities& archetypes) {
  const auto number = Content::ZoneFileNumber(source);
  if (!number) {
    return std::unexpected(
        std::format("{} is not a MAP/ZONE<number>.ZND file", source));
  }
  std::vector<Content::ZoneEnemyRecord> records;
  for (std::size_t slot = 0; slot < zone.enemies.size(); ++slot) {
    const Content::ZndEnemy& enemy = zone.enemies[slot];
    auto file = ZoneFileRead(files, enemy.zud, ".ZUD");
    if (!file) {
      return std::unexpected(
          std::format("{}: enemy {}'s ZUD: {}", source, slot, file.error()));
    }
    auto identity = IdentityOf(archetypes, (*file)->path);
    if (!identity) {
      return std::unexpected(
          std::format("{}: enemy {}: {}", source, slot, identity.error()));
    }
    const std::string enemy_id = Content::ZoneEnemyId(*number, slot);
    // The tables keep no reserved byte, so they could not rebuild another.
    if (auto reserved = Content::CheckZoneReservedBytes(enemy.data, slot);
        !reserved) {
      return std::unexpected(
          std::format("{}: {}: {}", source, enemy_id, reserved.error()));
    }
    records.push_back(
        {.id = enemy_id, .archetype = (*identity)->id, .data = enemy.data});
  }
  return records;
}

std::expected<std::vector<ZoneRecord>, std::string> ReadSourceZoneTemplates(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  const auto identities = ReadZoneIdentities(root, entries);
  if (!identities) return std::unexpected(identities.error());
  const auto archetypes = ReadArchetypeIdentities(root, entries);
  if (!archetypes) return std::unexpected(archetypes.error());
  std::vector<ZoneRecord> zones;
  for (const auto& entry : entries) {
    if (entry.form != kRawForm ||
        !entry.path.ends_with(Content::kZndExtension)) {
      continue;
    }
    const auto number = Content::ZoneFileNumber(entry.path);
    const auto identity =
        number ? identities->find(*number) : identities->end();
    if (identity == identities->end()) {
      return std::unexpected(
          std::format("{} is not a named MAP/ZONE<number>.ZND", entry.path));
    }
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    auto zone = Content::DecodeZndFile(source->bytes);
    if (!zone) {
      return std::unexpected(std::format("{}: {}", entry.path, zone.error()));
    }
    auto enemies =
        DecodeZoneEnemyRecords(entry.path, *zone, entries, *archetypes);
    if (!enemies) return std::unexpected(enemies.error());
    zones.push_back({.id = identity->second.id,
                     .legacy_zone = *number,
                     .dummy = identity->second.dummy,
                     .music_id = zone->music_id,
                     .music = {},
                     .wave_bank = {},
                     .rooms = {},
                     .textures = {},
                     .enemies = *std::move(enemies)});
  }
  std::ranges::sort(zones, {}, &ZoneRecord::id);
  return zones;
}

std::expected<ConvertedZone, std::string> ConvertZone(
    const ZoneConversion& conversion) {
  const SourceFile& source = conversion.znd;
  auto zone = Content::DecodeZndFile(source.bytes);
  if (!zone) {
    return std::unexpected(std::format("{}: {}", source.path, zone.error()));
  }
  const auto number = Content::ZoneFileNumber(source.path);
  const auto identity = number && conversion.zones != nullptr
                            ? conversion.zones->find(*number)
                            : ZoneIdentities::const_iterator{};
  if (!number || conversion.zones == nullptr ||
      identity == conversion.zones->end()) {
    return std::unexpected(std::format("{} has no zone id", source.path));
  }
  ConvertedZone converted;
  ZoneRecord& record = converted.record;
  record.id = identity->second.id;
  record.legacy_zone = *number;
  record.dummy = identity->second.dummy;
  record.music_id = zone->music_id;
  auto audio = ZoneAudioIdsOf(conversion.catalog, zone->music_id);
  if (!audio) {
    return std::unexpected(std::format("{}: {}", source.path, audio.error()));
  }
  record.music = std::move(audio->music);
  record.wave_bank = std::move(audio->wave_bank);
  if (auto membership = ConvertMembership(conversion, *zone, record);
      !membership) {
    return std::unexpected(membership.error());
  }
  auto textures = ConvertTextures(source, *zone, record);
  if (!textures) return std::unexpected(textures.error());
  if (auto rebuilt = CheckZoneRebuild(conversion, record, *textures);
      !rebuilt) {
    return std::unexpected(rebuilt.error());
  }
  if (!textures->empty()) {
    converted.image_directory = textures->front().location.directory;
  }
  for (ConvertedTexture& texture : *textures) {
    for (ImageFile& file : texture.files) {
      converted.output.files.push_back(
          std::format("{}/{}", converted.image_directory, file.name));
      converted.image_files.push_back(std::move(file));
    }
  }
  converted.output.id = record.id;
  converted.output.source = source.path;
  converted.output.source_sha256 = HashOf(source);
  converted.output.converter = std::string(Content::kZndTableConverterName);
  return converted;
}

namespace {

// Whether the previous run's zone authoring predates this converter version.
bool NeedsAuthoringUpgrade(const ConversionManifest& previous, bool force) {
  const auto version =
      previous.converters.find(Content::kZndTableConverterName);
  return !force && version != previous.converters.end() &&
         version->second >= 1 &&
         version->second < Content::kZndTableConverterVersion;
}

std::expected<ZoneConversionReport, std::string> ReuseZoneImages(
    const fs::path& root, const ConversionManifest& previous,
    ConverterBatch& batch, std::vector<ConversionOutput> kept,
    ZoneConversionReport report) {
  if (auto images = UpgradeZoneImages(root); !images) {
    return std::unexpected(images.error());
  }
  auto removed = PublishUnchanged(root, previous, batch, std::move(kept));
  if (!removed) return std::unexpected(removed.error());
  report.removed = *removed;
  return report;
}

// Each zone's output, which also writes the shared zone tables, and its
// legacy alias.
void AddZoneOutputs(std::span<const ConvertedZone> zones,
                    ConverterBatch& batch) {
  const std::vector<std::string> table_files = TableFiles();
  for (const ConvertedZone& zone : zones) {
    ConversionOutput output = zone.output;
    output.files.insert(output.files.end(), table_files.begin(),
                        table_files.end());
    std::ranges::sort(output.files);
    batch.outputs.push_back(LegacyAliasOf(output, zone.record.legacy_zone));
    auto old = PreviousZoneId(zone.record.legacy_zone, output.id);
    if (!old.empty()) {
      batch.outputs.push_back(AliasOutputOf(output, std::move(old)));
    }
    batch.outputs.push_back(std::move(output));
  }
}

}  // namespace

std::expected<ZoneConversionReport, std::string> ConvertDiscZones(
    const fs::path& root, bool force) {
  if (auto roles = UpgradeWorldRoles(root); !roles) {
    return std::unexpected(roles.error());
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto identities = ReadZoneIdentities(root, start->entries);
  if (!identities) return std::unexpected(identities.error());
  const auto archetypes = ReadArchetypeIdentities(root, start->entries);
  if (!archetypes) return std::unexpected(archetypes.error());
  const auto inputs = ReadZoneInputs(root, *start, *identities, *archetypes);
  if (!inputs) return std::unexpected(inputs.error());
  const auto rooms = ReadRoomIdentities(root, start->entries);
  if (!rooms) return std::unexpected(rooms.error());
  if (!force) {
    auto checked = CheckChangedInputs(start->previous, *inputs);
    if (!checked) return std::unexpected(checked.error());
  }
  if (NeedsAuthoringUpgrade(start->previous, force)) {
    auto upgraded = UpgradeZoneAuthoring(root);
    if (!upgraded) return std::unexpected(upgraded.error());
    start = StartRun(root);
    if (!start) return std::unexpected(start.error());
  }
  const ConversionManifest& previous = start->previous;
  ConverterBatch batch = StartBatch(previous, Content::kZndTableConverterName,
                                    Content::kZndTableConverterVersion, force);
  ZoneConversionReport report;
  const bool tables_present =
      std::ranges::all_of(TableFiles(), [&root](const std::string& file) {
        return fs::exists(root / Platform::Utf8Path(file));
      });
  std::vector<ConversionOutput> kept;
  if (batch.reuse && tables_present &&
      AllUnchanged(previous, root, *inputs, kept, report)) {
    report.unchanged = inputs->size();
    return ReuseZoneImages(root, previous, batch, std::move(kept), report);
  }
  report.dependencies_recorded = 0;
  auto catalog = LoadAudioCatalog(root);
  if (!catalog) return std::unexpected(catalog.error());
  auto zones = ConvertZoneSources(*inputs, start->entries, *rooms, *archetypes,
                                  *identities,
                                  catalog->has_value() ? &**catalog : nullptr);
  if (!zones) return std::unexpected(zones.error());
  const auto tables = CheckedZoneTables(root, *zones);
  if (!tables) return std::unexpected(tables.error());
  AddZoneOutputs(*zones, batch);
  auto removed = PublishBatch(
      root, previous, batch, [&] { return WriteZones(root, *zones, *tables); });
  if (!removed) return std::unexpected(removed.error());
  report.converted = zones->size();
  report.removed = *removed;
  return report;
}

}  // namespace VS::Extract
