// The etm-png converter (EtmConversion.hpp).
#include "Extract/EtmConversion.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AnimationSetRequests.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
using Content::ConversionOutput;
using Content::DataStore;
using Content::EsqEntry;
using Content::EsqFile;
using Content::EtmSheet;
using Content::ImageDependency;
using Content::ImageDepth;
using Content::ImageDocument;
using Content::ImageFile;
using Content::NativeImage;
using Content::SourceDependency;

namespace {
namespace fs = std::filesystem;
using Check = std::expected<void, std::string>;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kActorTextureIdPrefix = "actor-texture.";
// What each input gives a region.
constexpr std::string_view kTableRole = "table";
constexpr std::string_view kBindingRole = "binding";
constexpr std::string_view kPreviewPaletteRole = "preview palette";
constexpr std::uint32_t kByteBits = 8;
constexpr std::size_t kHalfwordBytes = 2;

// BATTLE.PRG's sheet and set file tables, by set number (the original's
// loaders indexed both by the request's model): each file's first sector (a
// halfword from the first sector of its kind) and its sector count (a byte).
struct FileTable {
  std::size_t offsets_at = 0;
  std::size_t sectors_at = 0;
  std::uint32_t first_sector = 0;
  std::string_view kind;
};
// decomp: etmLbaOffsets (src/BATTLE/BATTLE.PRG/30DB0.c:64)
constexpr std::size_t kSheetOffsetsAt = 0x803B0;
// decomp: etmFileSectorSizes (src/BATTLE/BATTLE.PRG/30DB0.c:65)
constexpr std::size_t kSheetSectorsAt = 0x80490;
// decomp: D_800E8A60 (D_800E8A60@BATTLE/BATTLE.PRG)
constexpr std::size_t kSetOffsetsAt = 0x80260;
// decomp: D_800E8B40 (D_800E8B40@BATTLE/BATTLE.PRG)
constexpr std::size_t kSetSectorsAt = 0x80340;
constexpr std::uint32_t kSheetFirstSector = 104351;
constexpr std::uint32_t kSetFirstSector = 0x19797;
constexpr std::size_t kTableEntries = 112;
static_assert(kSheetSectorsAt + kTableEntries <= Content::kSeqEventLengthsAt);
constexpr FileTable kSheetTable = {
    .offsets_at = kSheetOffsetsAt,
    .sectors_at = kSheetSectorsAt,
    .first_sector = kSheetFirstSector,
    .kind = Content::kEtmExtension,
};
constexpr FileTable kSetTable = {
    .offsets_at = kSetOffsetsAt,
    .sectors_at = kSetSectorsAt,
    .first_sector = kSetFirstSector,
    .kind = Content::kEsqExtension,
};

using SectorFiles = std::map<std::uint32_t, const DataStore::Entry*>;

// What the sheets convert from: every ETM files.tsv lists, BATTLE.PRG, and
// where the listed sheets and sets start. Sets and models are read as the
// sheets need them.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct SheetSources {
  std::vector<SourceFile> sheets;
  std::optional<SourceFile> program;
  std::set<std::string, std::less<>> listed;
  SectorFiles sheet_sectors;
  SectorFiles set_sectors;
};

Result<SheetSources> ReadSheetSources(
    const fs::path& root, const std::vector<DataStore::Entry>& entries) {
  SheetSources sources;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    sources.listed.insert(entry.path);
    if (entry.path.ends_with(Content::kEsqExtension)) {
      sources.set_sectors.emplace(entry.lba, &entry);
      continue;
    }
    const bool sheet = entry.path.ends_with(Content::kEtmExtension);
    if (!sheet && entry.path != kBattleProgramPath) continue;
    auto source = ReadSource(root, entry.path);
    if (!source) return std::unexpected(source.error());
    if (sheet) {
      sources.sheet_sectors.emplace(entry.lba, &entry);
      sources.sheets.push_back(std::move(*source));
    } else {
      sources.program = std::move(*source);
    }
  }
  return sources;
}

// Listed files, each read once.
class SourceCache {
 public:
  SourceCache(fs::path root, const SheetSources& sources)
      : root_(std::move(root)), sources_(&sources) {}

  // The file `path`, which `user` needs.
  Result<const SourceFile*> Get(std::string_view path, std::string_view user) {
    if (const auto found = files_.find(path); found != files_.end()) {
      return &found->second;
    }
    if (!sources_->listed.contains(path)) {
      return std::unexpected(std::format(
          "{} needs {}, which files.tsv does not list", user, path));
    }
    auto source = ReadSource(root_, path);
    if (!source) return std::unexpected(source.error());
    return &files_.emplace(std::string(path), std::move(*source)).first->second;
  }

 private:
  fs::path root_;
  const SheetSources* sources_;
  std::map<std::string, SourceFile, std::less<>> files_;
};

std::uint32_t ProgramByte(const SourceFile& program, std::size_t at) {
  return std::to_integer<std::uint32_t>(program.bytes[at]);
}

// The listed file entry `index` of `table` names, or nullptr when the entry
// has no sectors.
Result<const DataStore::Entry*> TableFileOf(const SourceFile& program,
                                            const FileTable& table,
                                            std::size_t index,
                                            const SectorFiles& files) {
  const std::uint32_t sectors = ProgramByte(program, table.sectors_at + index);
  if (sectors == 0) return nullptr;
  const std::size_t at = table.offsets_at + (index * kHalfwordBytes);
  const std::uint32_t lba = table.first_sector + ProgramByte(program, at) +
                            (ProgramByte(program, at + 1) << kByteBits);
  const auto found = files.find(lba);
  if (found == files.end() || found->second->SectorCount() != sectors) {
    return std::unexpected(
        std::format("{}: entry {} names {} sectors at LBA {}, which is no {} "
                    "files.tsv lists",
                    program.path, index, sectors, lba, table.kind));
  }
  return found->second;
}

// Each sheet's set: the one the same table entry names. Every sheet must be
// named by one entry, and that entry must name a set.
Result<std::map<std::string, std::string, std::less<>>> SheetSets(
    const SourceFile& program, const SheetSources& sources) {
  std::map<std::string, std::string, std::less<>> sets;
  for (std::size_t index = 0; index < kTableEntries; ++index) {
    auto sheet =
        TableFileOf(program, kSheetTable, index, sources.sheet_sectors);
    if (!sheet) return std::unexpected(sheet.error());
    if (*sheet == nullptr) continue;
    auto set = TableFileOf(program, kSetTable, index, sources.set_sectors);
    if (!set) return std::unexpected(set.error());
    if (*set == nullptr) {
      return std::unexpected(
          std::format("{}: entry {} names the sheet {} but no set",
                      program.path, index, (*sheet)->path));
    }
    if (!sets.emplace((*sheet)->path, (*set)->path).second) {
      return std::unexpected(
          std::format("{}: {} is named by more than one "
                      "entry, so its regions are ambiguous",
                      program.path, (*sheet)->path));
    }
  }
  for (const SourceFile& sheet : sources.sheets) {
    if (!sets.contains(sheet.path)) {
      return std::unexpected(
          std::format("{} is named by no entry of {}'s sheet table", sheet.path,
                      program.path));
    }
  }
  return sets;
}

ImageDependency DependencyOf(const SourceFile& source, std::string_view role) {
  return {.source = source.path,
          .source_sha256 = HashOf(source),
          .role = std::string(role)};
}

// The depth a model draws its region at and the palette its preview shows:
// the first palette row of the model that owns its texture.
struct ModelTexture {
  ImageDepth depth = ImageDepth::kIndexed8;
  std::string owner;          // the SHP holding the texture
  std::string palette_image;  // the owner's texture image id
  std::vector<std::uint16_t> palette;
  std::vector<ImageDependency> dependencies;  // the model and the owner
};

// A model's region of a sheet: from its texture row, `lines` long.
struct SheetRegion {
  std::int32_t model = 0;
  std::size_t row = 0;
  std::size_t lines = 0;
  std::string name;  // the model's id, model.character.ashley-riot
  ModelTexture texture;
};

struct SheetConversion {
  SourceFile sheet;
  std::string sheet_sha256;
  std::string id;                              // actor-texture.<set>
  std::vector<SheetRegion> regions;            // by row
  std::vector<ImageDependency> shared;         // BATTLE.PRG and the set
  std::vector<SourceDependency> dependencies;  // every input, by source
};

// The regions the set's texture rows cut the sheet into, by row: each from
// its row to the next, the first from line 0 and the last to the end.
Result<std::vector<SheetRegion>> RegionsOf(const SourceFile& sheet,
                                           std::size_t height,
                                           const SourceFile& set,
                                           const EsqFile& file) {
  std::vector<SheetRegion> regions;
  for (const EsqEntry& entry : file.entries) {
    if (!entry.texture_row) continue;
    regions.push_back({.model = static_cast<std::int16_t>(entry.selector),
                       .row = *entry.texture_row,
                       .lines = 0,
                       .name = {},
                       .texture = {}});
  }
  std::ranges::sort(regions, {}, &SheetRegion::row);
  if (regions.empty() || regions.front().row != 0) {
    return std::unexpected(std::format(
        "{}: {} gives no model line 0, so no model draws the sheet's first "
        "lines",
        sheet.path, set.path));
  }
  std::set<std::int32_t> models;
  for (std::size_t index = 0; index < regions.size(); ++index) {
    SheetRegion& region = regions[index];
    if (!models.insert(region.model).second) {
      return std::unexpected(
          std::format("{}: {} gives model {} two texture "
                      "rows",
                      sheet.path, set.path, region.model));
    }
    const bool last = index + 1 == regions.size();
    const std::size_t end = last ? height : regions[index + 1].row;
    if (!last && end == region.row) {
      return std::unexpected(std::format(
          "{}: {} gives models {} and {} the same line {}", sheet.path,
          set.path, region.model, regions[index + 1].model, region.row));
    }
    if (region.row >= height) {
      return std::unexpected(std::format(
          "{}: {} gives model {} line {}, past the sheet's {} lines",
          sheet.path, set.path, region.model, region.row, height));
    }
    region.lines = end - region.row;
  }
  return regions;
}

// Every input of the sheet's regions, once each, by source.
std::vector<SourceDependency> DependenciesOf(
    const SheetConversion& conversion) {
  std::map<std::string_view, std::string_view> inputs;
  for (const ImageDependency& dependency : conversion.shared) {
    inputs.emplace(dependency.source, dependency.source_sha256);
  }
  for (const SheetRegion& region : conversion.regions) {
    for (const ImageDependency& dependency : region.texture.dependencies) {
      inputs.emplace(dependency.source, dependency.source_sha256);
    }
  }
  std::vector<SourceDependency> dependencies;
  for (const auto& [source, hash] : inputs) {
    dependencies.push_back(
        {.source = std::string(source), .source_sha256 = std::string(hash)});
  }
  return dependencies;
}

// Plans the sheets, reading the sets and models they need.
class SheetPlanner {
 public:
  SheetPlanner(const SourceFile& program, SeqEventTable events,
               SourceCache& cache, const PathIdentities& characters)
      : table_(DependencyOf(program, kTableRole)),
        events_(std::move(events)),
        cache_(&cache),
        characters_(&characters) {}

  // The sheet `sheet`, named `id`, cut by the set at `set_path`.
  Result<SheetConversion> Plan(const SourceFile& sheet, std::string id,
                               std::string_view set_path) {
    auto decoded = Content::DecodeEtmFile(sheet.bytes);
    if (!decoded) {
      return std::unexpected(
          std::format("{}: {}", sheet.path, decoded.error()));
    }
    auto set = cache_->Get(set_path, sheet.path);
    if (!set) return std::unexpected(set.error());
    auto file = Content::DecodeEsqFile((*set)->bytes, events_.lengths);
    if (!file) {
      return std::unexpected(std::format("{}: {}", set_path, file.error()));
    }
    auto regions = RegionsOf(sheet, decoded->Height(), **set, *file);
    if (!regions) return std::unexpected(regions.error());
    for (SheetRegion& region : *regions) {
      auto texture = TextureOf(region.model, set_path);
      if (!texture) return std::unexpected(texture.error());
      region.texture = **texture;
      auto identity = IdentityOf(*characters_, ShpLenderPath(region.model));
      if (!identity) return std::unexpected(identity.error());
      region.name = (*identity)->id;
    }
    SheetConversion conversion{
        .sheet = sheet,
        .sheet_sha256 = HashOf(sheet),
        .id = std::move(id),
        .regions = std::move(*regions),
        .shared = {table_, DependencyOf(**set, kBindingRole)},
        .dependencies = {}};
    conversion.dependencies = DependenciesOf(conversion);
    return conversion;
  }

 private:
  // A model's own texture gives its depth and palette; a model that borrows
  // one draws at 8 bits (ActorAssets.cpp BorrowActorTexture) and previews
  // with its lender's palette.
  Result<const ModelTexture*> TextureOf(std::int32_t model,
                                        std::string_view user) {
    if (const auto found = textures_.find(model); found != textures_.end()) {
      return &found->second;
    }
    const std::string path = ShpLenderPath(model);
    auto source = cache_->Get(path, user);
    if (!source) return std::unexpected(source.error());
    auto peek = Content::PeekShpTexture((*source)->bytes);
    if (!peek) {
      return std::unexpected(std::format("{}: {}", path, peek.error()));
    }
    ModelTexture texture;
    texture.dependencies.push_back(
        DependencyOf(**source, Content::kEtmRegionModelRole));
    const SourceFile* owner = *source;
    if (peek->lender) {
      auto lender = cache_->Get(ShpLenderPath(*peek->lender), path);
      if (!lender) return std::unexpected(lender.error());
      owner = *lender;
      texture.dependencies.push_back(DependencyOf(*owner, kPreviewPaletteRole));
    }
    auto shp = Content::DecodeShp(owner->bytes);
    if (!shp) {
      return std::unexpected(std::format("{}: {}", owner->path, shp.error()));
    }
    if (!shp->texture) {
      return std::unexpected(
          std::format("{} borrows the texture of {}, which has none of its own",
                      path, owner->path));
    }
    const Content::ShpTexture& own = *shp->texture;
    texture.depth = peek->lender || own.Is8Bit() ? ImageDepth::kIndexed8
                                                 : ImageDepth::kIndexed4;
    const std::size_t entries =
        std::min<std::size_t>({own.palette_words, own.palettes.size(),
                               Content::PaletteCapacity(texture.depth)});
    texture.palette.assign(
        own.palettes.begin(),
        own.palettes.begin() + static_cast<std::ptrdiff_t>(entries));
    auto identity = IdentityOf(*characters_, owner->path);
    if (!identity) return std::unexpected(identity.error());
    texture.owner = owner->path;
    texture.palette_image = ModelImageId((*identity)->id);
    std::ranges::sort(texture.dependencies, {}, &ImageDependency::source);
    return &textures_.emplace(model, std::move(texture)).first->second;
  }

  ImageDependency table_;  // BATTLE.PRG, which pairs sheets with sets
  SeqEventTable events_;
  SourceCache* cache_;
  const PathIdentities* characters_;  // the models' semantic ids
  std::map<std::int32_t, ModelTexture> textures_;
};

// The region's lines at its model's depth, previewed with the owner's palette
// row, extended with transparent entries to the highest index the lines use.
Result<NativeImage> ImageOf(const SheetConversion& conversion,
                            const EtmSheet& sheet, const SheetRegion& region) {
  const ImageDepth depth = region.texture.depth;
  const std::uint32_t per_halfword = Content::PixelsPerHalfword(depth);
  const std::uint32_t bits = Content::BitsPerPixel(depth);
  const std::uint32_t mask = (1U << bits) - 1U;
  NativeImage image{
      .depth = depth,
      .width =
          static_cast<std::uint32_t>(Content::kEtmLineWords) * per_halfword,
      .height = static_cast<std::uint32_t>(region.lines),
      .indices = {},
      .texels = {},
      .palettes = {}};
  const auto words = std::span(sheet.words)
                         .subspan(region.row * Content::kEtmLineWords,
                                  region.lines * Content::kEtmLineWords);
  image.indices.reserve(words.size() * per_halfword);
  for (const std::uint16_t word : words) {
    for (std::uint32_t pixel = 0; pixel < per_halfword; ++pixel) {
      image.indices.push_back(
          static_cast<std::uint8_t>((word >> (pixel * bits)) & mask));
    }
  }
  const std::size_t used =
      image.indices.empty()
          ? 0
          : std::size_t{*std::ranges::max_element(image.indices)} + 1;
  std::vector<std::uint16_t> palette = region.texture.palette;
  if (palette.size() < used) palette.resize(used, Content::kTransparentWord);
  image.palettes.push_back(std::move(palette));
  if (auto valid = Content::ValidateImage(image); !valid) {
    return std::unexpected(
        std::format("{}: {}", conversion.sheet.path, valid.error()));
  }
  return image;
}

// Indices past the owner's palette draw from the rest of the model's CLUT row,
// which the game fills at run time (ActorAssets.cpp uploads a weapon's CLUT
// from column kWeaponClutFirstColumn of the actor rows).
std::string NoteOf(const SheetRegion& region, const NativeImage& image) {
  const std::size_t own = region.texture.palette.size();
  if (image.PaletteEntries() <= own) return {};
  return std::format(
      "The lines use indices past the {} entries of {}'s palette, which the "
      "game draws from the rest of the model's CLUT row as filled at run time "
      "(a weapon's palette, for example); the preview shows them transparent.",
      own, region.texture.owner);
}

std::vector<ImageDependency> RegionDependencies(
    const SheetConversion& conversion, const SheetRegion& region) {
  std::vector<ImageDependency> dependencies = conversion.shared;
  std::ranges::copy(region.texture.dependencies,
                    std::back_inserter(dependencies));
  std::ranges::sort(dependencies, {}, &ImageDependency::source);
  return dependencies;
}

Result<ImageDocument> RegionDocument(const SheetConversion& conversion,
                                     const EtmSheet& sheet,
                                     const SheetRegion& region) {
  auto image = ImageOf(conversion, sheet, region);
  if (!image) return std::unexpected(image.error());
  std::string note = NoteOf(region, *image);
  return ImageDocument{
      .id = ActorTextureRegionId(conversion.id, region.name),
      .image = std::move(*image),
      .material = std::nullopt,
      .unreferenced = false,
      .provenance = {
          .source = conversion.sheet.path,
          .source_sha256 = conversion.sheet_sha256,
          .offset =
              Content::kEtmHeaderBytes + (region.row * Content::kEtmLineBytes),
          .tim = std::nullopt,
          .texture_page = std::nullopt,
          .preview_palette =
              Content::PreviewPalette{
                  .image = region.texture.palette_image, .row = 0, .entry = 0},
          .dependencies = RegionDependencies(conversion, region),
          .note = std::move(note)}};
}

ConversionOutput SheetOutputOf(const SheetConversion& conversion) {
  return ConversionOutput{
      .id = conversion.id,
      .source = conversion.sheet.path,
      .source_sha256 = conversion.sheet_sha256,
      .converter = std::string(Content::kEtmTextureConverterName),
      .files = {},
      .dependencies = conversion.dependencies,
      .unreferenced = false,
      .note = {},
      .alias_of = {}};
}

// The regions' images, read back from their files, must rebuild the source
// bytes.
Check VerifySheet(const SheetConversion& conversion,
                  std::span<const ImageDocument> decoded) {
  const SourceFile& source = conversion.sheet;
  auto sheet = Content::EtmSheetOfImages(decoded, source.path);
  if (!sheet) {
    return std::unexpected(std::format("{}: {}", source.path, sheet.error()));
  }
  auto bytes = Content::EncodeEtmFile(*sheet);
  if (!bytes || *bytes != source.bytes) {
    return std::unexpected(
        std::format("{}: the converted regions do not rebuild the source bytes",
                    source.path));
  }
  return {};
}

// The directory a sheet named `id` converts to, under textures/actors/
// (actor-texture.entrance-to-darkness -> entrance-to-darkness).
std::string_view SheetDirectoryOf(std::string_view id) {
  if (id.starts_with(kActorTextureIdPrefix)) {
    id.remove_prefix(kActorTextureIdPrefix.size());
  }
  return id;
}

// Each region's files are <set>/<model>.*, so a sheet's regions share a
// directory: the image files take the model as their stem, and the sheet's
// directory is added to their names once they read back.
Result<ConvertedModel> ConvertSheet(const SheetConversion& conversion) {
  const SourceFile& source = conversion.sheet;
  auto sheet = Content::DecodeEtmFile(source.bytes);
  if (!sheet) {
    return std::unexpected(std::format("{}: {}", source.path, sheet.error()));
  }
  const std::string_view directory = SheetDirectoryOf(conversion.id);
  std::vector<ImageDocument> decoded;
  std::vector<ImageFile> files;
  for (const SheetRegion& region : conversion.regions) {
    auto document = RegionDocument(conversion, *sheet, region);
    if (!document) return std::unexpected(document.error());
    const std::string stem = ModelFileStem(region.name);
    auto encoded = EncodeImageFiles(*document, stem);
    if (!encoded) {
      return std::unexpected(
          std::format("{}: {}", source.path, encoded.error()));
    }
    auto read = DecodeConvertedFiles(*document, stem, *encoded, source);
    if (!read) return std::unexpected(read.error());
    decoded.push_back(std::move(*read));
    for (ImageFile& file : *encoded) {
      file.name = std::format("{}/{}", directory, file.name);
      files.push_back(std::move(file));
    }
  }
  if (auto verified = VerifySheet(conversion, decoded); !verified) {
    return std::unexpected(verified.error());
  }
  return ConvertedModelOf(SheetOutputOf(conversion), std::move(files),
                          Content::kActorTextureDirectory);
}

}  // namespace

std::expected<std::string, std::string> LegacyActorTextureId(
    std::string_view disc_path) {
  if (!DiscStemOf(disc_path, Content::kEtmExtension)) {
    return std::unexpected(
        std::format("'{}' is not an ETM effect texture sheet", disc_path));
  }
  auto image = ImageIdForDiscPath(disc_path);
  if (!image) return std::unexpected(image.error());
  // image.<directories>.<stem> -> actor-texture.<directories>.<stem>
  std::string id =
      std::format("{}{}", kActorTextureIdPrefix,
                  std::string_view(*image).substr(image->find('.') + 1));
  if (!Content::IsContentId(id)) {
    return std::unexpected(
        std::format("'{}' gives the actor texture id '{}', which is not valid",
                    disc_path, id));
  }
  return id;
}

std::expected<std::string, std::string> ActorTextureId(
    std::string_view set_id) {
  if (!set_id.starts_with(kAnimationSetIdPrefix)) {
    return std::unexpected(
        std::format("'{}' is not an animation set id", set_id));
  }
  std::string id = std::format("{}{}", kActorTextureIdPrefix,
                               set_id.substr(kAnimationSetIdPrefix.size()));
  if (!Content::IsContentId(id)) {
    return std::unexpected(std::format(
        "the set '{}' gives the actor texture id '{}', which is not valid",
        set_id, id));
  }
  return id;
}

std::string ActorTextureRegionId(std::string_view texture_id,
                                 std::string_view model_id) {
  return std::format("image.{}.{}", texture_id, ModelFileStem(model_id));
}

std::expected<ModelConversionReport, std::string> ConvertDiscActorTextures(
    const fs::path& root, bool force) {
  // Existing outputs move to their semantic ids instead of reconverting.
  if (!force) {
    if (auto upgraded = UpgradeActorTextureIds(root); !upgraded) {
      return std::unexpected(upgraded.error());
    }
    if (auto scenes = UpgradeSceneSetIds(root); !scenes) {
      return std::unexpected(scenes.error());
    }
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto sources = ReadSheetSources(root, start->entries);
  if (!sources) return std::unexpected(sources.error());
  std::vector<ModelJob> jobs;
  if (!sources->sheets.empty()) {
    if (!sources->program) {
      return std::unexpected(
          std::format("{} needs {}, which files.tsv does not list",
                      sources->sheets.front().path, kBattleProgramPath));
    }
    const SourceFile& program = *sources->program;
    auto events = ProgramEventTable(program);
    if (!events) return std::unexpected(events.error());
    auto sets = SheetSets(program, *sources);
    if (!sets) return std::unexpected(sets.error());
    auto identities = ReadModelIdentities(root, start->entries);
    if (!identities) return std::unexpected(identities.error());
    auto set_names = ReadAnimationSetIdentities(root, start->entries);
    if (!set_names) return std::unexpected(set_names.error());
    SourceCache cache(root, *sources);
    SheetPlanner planner(program, std::move(*events), cache,
                         identities->characters);
    for (const SourceFile& sheet : sources->sheets) {
      const auto set = sets->find(sheet.path);
      if (set == sets->end()) continue;
      auto set_name = IdentityOf(*set_names, set->second);
      if (!set_name) return std::unexpected(set_name.error());
      auto id = ActorTextureId((*set_name)->id);
      if (!id) return std::unexpected(id.error());
      auto legacy = LegacyActorTextureId(sheet.path);
      if (!legacy) return std::unexpected(legacy.error());
      auto aliases = SceneSetAliases(set->second, *id, *std::move(legacy));
      if (!aliases) return std::unexpected(aliases.error());
      auto conversion = planner.Plan(sheet, *std::move(id), set->second);
      if (!conversion) return std::unexpected(conversion.error());
      jobs.push_back({.expected = SheetOutputOf(*conversion),
                      .companions = {},
                      .aliases = *std::move(aliases),
                      .companion_aliases = {},
                      .convert = [plan = std::move(*conversion)] {
                        return ConvertSheet(plan);
                      }});
    }
  }
  return RunModelConverter(root, *start,
                           {.name = Content::kEtmTextureConverterName,
                            .version = Content::kEtmTextureConverterVersion,
                            .directory = Content::kActorTextureDirectory,
                            .force = force,
                            .companion = std::nullopt},
                           jobs);
}

namespace {

// The request each table entry that names a set gives: the set's id and the
// id of the sheet the same entry names, if any.
Result<Content::AnimationSetRequests> RequestsOf(
    const SourceFile& program, const SectorFiles& sets,
    const SectorFiles& sheets, const AnimationSetIdentities& identities) {
  Content::AnimationSetRequests table;
  for (std::size_t index = 0; index < kTableEntries; ++index) {
    auto set = TableFileOf(program, kSetTable, index, sets);
    if (!set) return std::unexpected(set.error());
    auto sheet = TableFileOf(program, kSheetTable, index, sheets);
    if (!sheet) return std::unexpected(sheet.error());
    if (*set == nullptr) {
      if (*sheet != nullptr) {
        return std::unexpected(
            std::format("{}: entry {} names the sheet {} but no set",
                        program.path, index, (*sheet)->path));
      }
      continue;
    }
    const auto identity = identities.find((*set)->path);
    if (identity == identities.end()) {
      return std::unexpected(
          std::format("{}: entry {} names {}, which has no "
                      "set id",
                      program.path, index, (*set)->path));
    }
    std::string texture;
    if (*sheet != nullptr) {
      auto texture_id = ActorTextureId(identity->second.id);
      if (!texture_id) return std::unexpected(texture_id.error());
      texture = *std::move(texture_id);
    }
    table.requests.push_back(
        {.legacy_request = static_cast<std::uint16_t>(index),
         .animation_set = identity->second.id,
         .effect_texture = std::move(texture)});
  }
  return table;
}

// Every id the table names is the registered output of its converter.
Check CheckRequestOutputs(const Content::ConversionManifest& manifest,
                          const Content::AnimationSetRequests& table) {
  const auto check = [&](std::string_view id,
                         std::string_view converter) -> Check {
    const ConversionOutput* const output = manifest.Find(id);
    if (output == nullptr || output->converter != converter) {
      return std::unexpected(
          std::format("{} needs the {} output {}; convert the models first",
                      Content::kAnimationSetRequestsOutputId, converter, id));
    }
    if (!output->alias_of.empty()) {
      return std::unexpected(std::format(
          "{} names {}, a compatibility alias of {}; convert the models first",
          Content::kAnimationSetRequestsOutputId, id, output->alias_of));
    }
    return {};
  };
  for (const Content::AnimationSetRequest& request : table.requests) {
    if (auto valid = check(request.animation_set,
                           Content::kEsqAnimationSetConverterName);
        !valid) {
      return valid;
    }
    if (request.effect_texture.empty()) continue;
    if (auto valid =
            check(request.effect_texture, Content::kEtmTextureConverterName);
        !valid) {
      return valid;
    }
  }
  return {};
}

// Writes the table and its schema; an existing file is kept when `preserve`.
Check WriteRequests(const fs::path& root,
                    const Content::AnimationSetRequests& table, bool preserve) {
  const std::string text = Content::FormatAnimationSetRequests(table);
  const std::string schema =
      Content::FormatTableSchema(Content::AnimationSetRequestsSpec());
  const std::array files{OutputBytes{Content::kAnimationSetRequestsPath,
                                     std::as_bytes(std::span(text))},
                         OutputBytes{Content::kAnimationSetRequestsSchemaPath,
                                     std::as_bytes(std::span(schema))}};
  std::vector<OutputBytes> pending;
  for (const OutputBytes& file : files) {
    if (!preserve || !fs::exists(root / fs::path(file.name))) {
      pending.push_back(file);
    }
  }
  if (pending.empty()) return {};
  return WriteOutputFiles(root, pending);
}

}  // namespace

std::expected<TableConversionReport, std::string>
ConvertDiscAnimationSetRequests(const fs::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch =
      StartBatch(start->previous, Content::kAnimationSetRequestsConverter.name,
                 Content::kAnimationSetRequestsConverter.version, force);
  SectorFiles sets;
  SectorFiles sheets;
  bool listed = false;
  for (const DataStore::Entry& entry : start->entries) {
    if (entry.form != kRawForm) continue;
    if (entry.path.ends_with(Content::kEsqExtension)) {
      sets.emplace(entry.lba, &entry);
    } else if (entry.path.ends_with(Content::kEtmExtension)) {
      sheets.emplace(entry.lba, &entry);
    } else if (entry.path == Content::kAnimationSetRequestsSource) {
      listed = true;
    }
  }
  if (sets.empty() || !listed) return TableConversionReport{};
  auto program = ReadSource(root, Content::kAnimationSetRequestsSource);
  if (!program) return std::unexpected(program.error());
  if (program->bytes.size() < kSheetSectorsAt + kTableEntries) {
    return std::unexpected(std::format(
        "{} is too short for its set and sheet file tables", program->path));
  }
  ConversionOutput output{
      .id = std::string(Content::kAnimationSetRequestsOutputId),
      .source = program->path,
      .source_sha256 = HashOf(*program),
      .converter = std::string(Content::kAnimationSetRequestsConverter.name),
      .files = {},
      .dependencies = {},
      .note =
          "G00052-G00055 only: the set file tables at 0x80260 and "
          "0x80340 and the effect texture file tables at 0x803B0 and "
          "0x80490, 112 entries each. Each entry that names a set is a "
          "request row naming the set and texture by stable id; the "
          "sector extents stay in the program. Not whole BATTLE.PRG "
          "conversion.",
      .alias_of = {}};
  if (batch.reuse && MatchingOutput(start->previous, root, output) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  auto identities = ReadAnimationSetIdentities(root, start->entries);
  if (!identities) return std::unexpected(identities.error());
  auto table = RequestsOf(*program, sets, sheets, *identities);
  if (!table) return std::unexpected(table.error());
  if (auto valid = CheckRequestOutputs(start->previous, *table); !valid) {
    return std::unexpected(valid.error());
  }
  auto read = Content::ParseAnimationSetRequests(
      Content::FormatAnimationSetRequests(*table));
  if (!read || *read != *table) {
    return std::unexpected(std::format("{} does not read back as written",
                                       Content::kAnimationSetRequestsPath));
  }
  output.files = {std::string(Content::kAnimationSetRequestsPath),
                  std::string(Content::kAnimationSetRequestsSchemaPath)};
  auto published =
      PublishAuthoredBatch(start->previous, root, batch, output, force,
                           [&] { return WriteRequests(root, *table, !force); });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}

namespace {

// The etm-png version that wrote the ids the disc files suggest
// (actor-texture.obj.e010, image.obj.e010.00 in textures/actors/E010/00.png);
// UpgradeActorTextureIds names its outputs.
constexpr std::uint32_t kLegacyEtmTextureVersion = 1;

using Renamed = std::map<std::string, std::string, std::less<>>;

bool IsIdCharacter(char letter) {
  return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
         (letter >= '0' && letter <= '9') || letter == '.' || letter == '_' ||
         letter == '-';
}

// `text` with every whole id token `from` replaced by `to`; nothing when it
// holds none.
std::optional<std::string> ReplaceIdToken(std::string_view text,
                                          std::string_view from,
                                          std::string_view to) {
  std::string replaced;
  std::size_t copied = 0;
  for (std::size_t at = text.find(from); at != std::string_view::npos;
       at = text.find(from, at + from.size())) {
    const std::size_t end = at + from.size();
    if ((at > 0 && IsIdCharacter(text[at - 1])) ||
        (end < text.size() && IsIdCharacter(text[end]))) {
      continue;
    }
    replaced.append(text.substr(copied, at - copied));
    replaced.append(to);
    copied = end;
  }
  if (copied == 0) return std::nullopt;
  replaced.append(text.substr(copied));
  return replaced;
}

// Replaces the region image id `from` with `to` in the sidecar `file`; whether
// it wrote the file.
Result<bool> RenameRegionImage(const fs::path& root, const std::string& file,
                               std::string_view from, std::string_view to) {
  const fs::path path = root / Platform::Utf8Path(file);
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  const std::string text(reinterpret_cast<const char*>(bytes->data()),
                         bytes->size());
  const auto renamed = ReplaceIdToken(text, from, to);
  if (!renamed) return false;
  const std::string name = path.filename().generic_string();
  const std::array files{
      OutputBytes{.name = name, .bytes = std::as_bytes(std::span(*renamed))}};
  if (auto written = WriteOutputFiles(path.parent_path(), files); !written) {
    return std::unexpected(written.error());
  }
  return true;
}

// The model a version 1 region file's stem numbers (4F in E001/4F.png).
Result<std::int32_t> RegionModelOf(std::string_view stem,
                                   std::string_view file) {
  constexpr int kHex = 16;
  constexpr std::size_t kDigits = 2;
  std::int32_t model = 0;
  const auto [end, error] =
      std::from_chars(stem.data(), stem.data() + stem.size(), model, kHex);
  if (stem.size() != kDigits || error != std::errc() ||
      end != stem.data() + stem.size()) {
    return std::unexpected(
        std::format("{} is not named after a model number", file));
  }
  return model;
}

// What a version 1 sheet output's regions are named after.
struct SheetNaming {
  const PathIdentities* sets;
  const PathIdentities* characters;
};
}  // namespace

std::expected<std::string_view, std::string> SheetSetOf(
    const Content::ConversionOutput& output) {
  std::optional<std::string_view> set;
  for (const SourceDependency& dependency : output.dependencies) {
    if (!dependency.source.ends_with(Content::kEsqExtension)) continue;
    if (set) {
      return std::unexpected(
          std::format("{} depends on more than one set", output.id));
    }
    set = dependency.source;
  }
  if (!set) return std::unexpected(output.id + " depends on no set");
  return *set;
}

namespace {
// Moves one version 1 region file of `output` (<sheet>/<model number>.*)
// into `directory` as <model>.*, renaming its image id in a sidecar; the file's
// new name, and whether anything was written.
Result<std::pair<std::string, bool>> NameRegionFile(
    const fs::path& root, const ConversionOutput& output,
    std::string_view texture_id, std::string_view directory,
    const std::string& file, const PathIdentities& characters) {
  auto sheet = DiscStemOf(output.source, Content::kEtmExtension);
  auto sheet_image = ImageIdForDiscPath(output.source);
  if (!sheet || !sheet_image) {
    return std::unexpected(
        std::format("{}: '{}' is not an ETM sheet", output.id, output.source));
  }
  const std::string old_directory =
      std::format("{}/{}/", Content::kActorTextureDirectory, *sheet);
  if (!file.starts_with(old_directory)) {
    return std::unexpected(
        std::format("{}: {} is not under {}", output.id, file, old_directory));
  }
  const std::string_view name =
      std::string_view(file).substr(old_directory.size());
  const std::size_t dot = std::min(name.find('.'), name.size());
  auto model = RegionModelOf(name.substr(0, dot), file);
  if (!model) return std::unexpected(model.error());
  auto identity = IdentityOf(characters, ShpLenderPath(*model));
  if (!identity) return std::unexpected(identity.error());
  const std::string target = std::format(
      "{}/{}{}", directory, ModelFileStem((*identity)->id), name.substr(dot));
  auto moved = MoveUpgradedFile(root, file, target);
  if (!moved) return std::unexpected(moved.error());
  bool written = *moved;
  if (target.ends_with(Content::kImageSidecarSuffix)) {
    auto renamed = RenameRegionImage(
        root, target, std::format("{}.{:02x}", *sheet_image, *model),
        ActorTextureRegionId(texture_id, (*identity)->id));
    if (!renamed) return std::unexpected(renamed.error());
    written = written || *renamed;
  }
  return std::pair{target, written};
}

// Gives one version 1 sheet output its semantic id, moving its region files
// into its set's directory, recording its old id in `renamed` and adding its
// alias to `aliases`; how many files it moved or rewrote.
Result<std::size_t> NameSheetOutput(const fs::path& root,
                                    ConversionOutput& output,
                                    const SheetNaming& naming, Renamed& renamed,
                                    std::vector<ConversionOutput>& aliases) {
  auto set = SheetSetOf(output);
  if (!set) return std::unexpected(set.error());
  auto set_name = IdentityOf(*naming.sets, *set);
  if (!set_name) return std::unexpected(set_name.error());
  auto id = ActorTextureId((*set_name)->id);
  if (!id) return std::unexpected(id.error());
  const std::string directory = std::format(
      "{}/{}", Content::kActorTextureDirectory, SheetDirectoryOf(*id));
  std::error_code error;
  fs::create_directories(root / Platform::Utf8Path(directory), error);
  if (error) {
    return std::unexpected(std::format("{}: {}", directory, error.message()));
  }
  std::size_t written = 0;
  std::vector<std::string> files;
  for (const std::string& file : output.files) {
    auto named =
        NameRegionFile(root, output, *id, directory, file, *naming.characters);
    if (!named) return std::unexpected(named.error());
    if (named->second) ++written;
    files.push_back(std::move(named->first));
  }
  if (auto sheet = DiscStemOf(output.source, Content::kEtmExtension)) {
    const fs::path old_directory =
        root / Platform::Utf8Path(Content::kActorTextureDirectory) /
        Platform::Utf8Path(*sheet);
    if (fs::is_empty(old_directory, error) && !error) {
      fs::remove(old_directory, error);
    }
  }
  auto legacy = LegacyActorTextureId(output.source);
  if (!legacy) return std::unexpected(legacy.error());
  renamed.emplace(output.id, *id);
  output.files = std::move(files);
  output.id = *std::move(id);
  auto ids = SceneSetAliases(*set, output.id, *std::move(legacy));
  if (!ids) return std::unexpected(ids.error());
  for (auto& alias : *ids) {
    if (alias == output.id) continue;
    renamed.emplace(alias, output.id);
    aliases.push_back(AliasOutputOf(output, std::move(alias)));
  }
  return written;
}

// Names the request rows a current manifest's sheets still have as aliases;
// a request table kept from before the sheets were named (the request
// converter keeps an existing file) still names them.
Result<bool> RenameAliasTextures(const fs::path& root,
                                 const Content::ConversionManifest& manifest) {
  Renamed renamed;
  for (const ConversionOutput& output : manifest.outputs) {
    if (output.converter == Content::kEtmTextureConverterName &&
        !output.alias_of.empty()) {
      renamed.emplace(output.id, output.alias_of);
    }
  }
  return RenameAnimationSetRequestIds(root, "effect_texture", renamed);
}

}  // namespace

std::expected<AnimationAuthoringReport, std::string> UpgradeActorTextureIds(
    const fs::path& root) {
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  AnimationAuthoringReport report;
  if (!*loaded) return report;
  Content::ConversionManifest& manifest = **loaded;
  const auto version =
      manifest.converters.find(Content::kEtmTextureConverterName);
  if (version == manifest.converters.end()) return report;
  if (version->second == Content::kEtmTextureConverterVersion) {
    auto table = RenameAliasTextures(root, manifest);
    if (!table) return std::unexpected(table.error());
    if (*table) ++report.written;
    return report;
  }
  if (version->second != kLegacyEtmTextureVersion) return report;
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto sets = ReadAnimationSetIdentities(root, start->entries);
  if (!sets) return std::unexpected(sets.error());
  auto models = ReadModelIdentities(root, start->entries);
  if (!models) return std::unexpected(models.error());
  const SheetNaming naming{.sets = &*sets, .characters = &models->characters};
  Renamed renamed;
  std::vector<ConversionOutput> outputs;
  std::vector<ConversionOutput> aliases;
  for (ConversionOutput& output : manifest.outputs) {
    if (output.converter != Content::kEtmTextureConverterName ||
        !output.alias_of.empty() || output.files.empty()) {
      outputs.push_back(std::move(output));
      continue;
    }
    auto written = NameSheetOutput(root, output, naming, renamed, aliases);
    if (!written) return std::unexpected(written.error());
    report.written += *written;
    outputs.push_back(std::move(output));
  }
  std::ranges::move(aliases, std::back_inserter(outputs));
  manifest.outputs = std::move(outputs);
  auto table = RenameAnimationSetRequestIds(root, "effect_texture", renamed);
  if (!table) return std::unexpected(table.error());
  if (*table) ++report.written;
  version->second = Content::kEtmTextureConverterVersion;
  if (auto written = WriteConversionManifest(root, manifest); !written) {
    return std::unexpected(written.error());
  }
  ++report.written;
  return report;
}

}  // namespace VS::Extract
