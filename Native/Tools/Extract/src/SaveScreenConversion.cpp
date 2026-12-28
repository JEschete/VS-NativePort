#include "Extract/SaveScreenConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/IndexedText.hpp"
#include "Extract/TextContribution.hpp"

namespace VS::Extract {
namespace {
namespace screen = Content;
constexpr std::string_view kImportSchema = "vs.save-screen-import";
constexpr IndexedText kCardTable{0, 3014, screen::kCardTextIds};
constexpr std::byte kAlignment{0xEB};
constexpr std::size_t kImageBytes{
    std::size_t{screen::kSaveScreenImageWidth} * screen::kSaveScreenImageHeight,
};
constexpr std::string_view kScreenName = "Save locations and slot placeholders";
// MCDATA.BIN: the location palettes, the icon palettes, the icon bitmaps,
// then seven reserved 0x80-byte records.
constexpr std::size_t kPalettesOffset = 0;
constexpr std::size_t kIconPalettesOffset = 0x400;
constexpr std::size_t kIconBitmapsOffset = 0x4E0;
constexpr std::size_t kReservedOffset = 0x860;
constexpr std::size_t kReservedBytes = std::size_t{7} * 0x80;
constexpr std::size_t kDataBytes = 0xBE0;
constexpr std::size_t kSnapshotBytes = 8192;
constexpr std::size_t kCardPalette = 0x60;
constexpr std::size_t kCardBitmap = 0x80;
constexpr unsigned kSingleIcon = 0x11;
struct SnapshotArt {
  std::string_view source;
  std::string_view id;
  std::string_view stem;
  std::string_view label;
};
constexpr std::array kSnapshots{
    SnapshotArt{"MENU/OPMCIMG1.BIN", "image.ui.courtyard-card-icon",
                "courtyard-card-icon", "Courtyard checkpoint card icon"},
    SnapshotArt{"MENU/OPMCIMG2.BIN", "image.ui.dtok-card-icon",
                "dtok-card-icon", "D'tok checkpoint card icon"},
};
static_assert(kIconPalettesOffset ==
                  kPalettesOffset + (screen::kSaveLocationPaletteCount *
                                     screen::kSaveLocationPaletteColors * 2) &&
              kIconBitmapsOffset ==
                  kIconPalettesOffset + (screen::kSaveFileIconCount *
                                         screen::kSaveFileIconColors * 2) &&
              kReservedOffset ==
                  kIconBitmapsOffset + (screen::kSaveFileIconCount *
                                        screen::kSaveFileIconBitmapBytes) &&
              kDataBytes == kReservedOffset + kReservedBytes);
constexpr unsigned kNibbleBits = 4, kNibbleMask = 15;

std::uint16_t WordAt(std::span<const std::byte> bytes, std::size_t at) {
  return static_cast<std::uint16_t>(source_bytes::Read(bytes, at, 2));
}

void AppendWords(std::vector<std::byte>& bytes,
                 std::span<const std::uint16_t> words) {
  for (const std::uint16_t word : words) source_bytes::Append(bytes, word, 2);
}

void Provenance(Content::ImageDocument& image, const SourceFile& source,
                std::size_t offset, std::string note) {
  image.provenance.source = source.path;
  image.provenance.source_sha256 = HashOf(source);
  image.provenance.offset = offset;
  image.provenance.note = std::move(note);
}

std::expected<Content::ImageDocument, std::string> ScreenImage(
    const SourceFile& source, const Content::ImageDocument& palettes) {
  if (source.bytes.size() != kImageBytes) {
    return std::unexpected(std::format("{}: {} bytes, expected {}", source.path,
                                       source.bytes.size(), kImageBytes));
  }
  Content::ImageDocument image;
  image.id = screen::kSaveScreenImageId;
  image.image.depth = Content::ImageDepth::kIndexed8;
  image.image.width = screen::kSaveScreenImageWidth;
  image.image.height = screen::kSaveScreenImageHeight;
  image.image.indices.reserve(kImageBytes);
  for (const auto index : source.bytes) {
    image.image.indices.push_back(std::to_integer<std::uint8_t>(index));
  }
  const auto row = std::span(palettes.image.texels)
                       .first(screen::kSaveLocationPaletteColors);
  image.image.palettes.emplace_back(row.begin(), row.end());
  image.material = Content::ImageMaterial{Content::ZeroWord::kTransparent,
                                          Content::SemiTransparency::kOff};
  Provenance(image, source, 0,
             "64-pixel slot placeholder strip, then three 128-pixel banks of "
             "64x32 location thumbnails. The PNG previews location palette 0.");
  image.provenance.preview_palette = Content::PreviewPalette{palettes.id, 0, 0};
  image.provenance.dependencies.push_back({
      .source = palettes.provenance.source,
      .source_sha256 = palettes.provenance.source_sha256,
      .role = "Location palettes: row 0 for locations 0-31, row 1 for 32-47 "
              "and placeholders.",
  });
  return image;
}

struct DataImages {
  Content::ImageDocument palettes;
  Content::ImageDocument icons;
};

void ReadIcons(Content::NativeImage& image, std::span<const std::byte> bytes,
               std::size_t palettes, std::size_t bitmaps, std::size_t count) {
  image.depth = Content::ImageDepth::kIndexed4;
  image.width = screen::kSaveFileIconSize;
  image.height = static_cast<std::uint32_t>(screen::kSaveFileIconSize * count);
  for (std::size_t icon = 0; icon < count; ++icon) {
    auto& palette = image.palettes.emplace_back();
    const auto at = palettes + icon * screen::kSaveFileIconColors * 2;
    for (std::size_t color = 0; color < screen::kSaveFileIconColors; ++color) {
      palette.push_back(WordAt(bytes, at + color * 2));
    }
  }
  for (auto pair :
       bytes.subspan(bitmaps, count * screen::kSaveFileIconBitmapBytes)) {
    const auto byte = std::to_integer<std::uint8_t>(pair);
    image.indices.push_back(byte & kNibbleMask);
    image.indices.push_back(byte >> kNibbleBits);
  }
}

std::expected<DataImages, std::string> DataImagesOf(const SourceFile& source) {
  if (source.bytes.size() != kDataBytes) {
    return std::unexpected(std::format("{}: {} bytes, expected {}", source.path,
                                       source.bytes.size(), kDataBytes));
  }
  DataImages images;
  auto& palettes = images.palettes;
  palettes.id = screen::kSaveLocationPalettesId;
  palettes.image.depth = Content::ImageDepth::kDirect16;
  palettes.image.width = screen::kSaveLocationPaletteColors;
  palettes.image.height = screen::kSaveLocationPaletteCount;
  for (std::size_t at = kPalettesOffset; at < kIconPalettesOffset; at += 2) {
    palettes.image.texels.push_back(WordAt(source.bytes, at));
  }
  Provenance(palettes, source, kPalettesOffset,
             "The location artwork's two 256-colour palettes, one per row: "
             "row 0 for artwork 0-31, row 1 for the others.");
  auto& icons = images.icons;
  icons.id = screen::kSaveFileIconsId;
  ReadIcons(icons.image, source.bytes, kIconPalettesOffset, kIconBitmapsOffset,
            screen::kSaveFileIconCount);
  icons.material = Content::ImageMaterial{Content::ZeroWord::kTransparent,
                                          Content::SemiTransparency::kOff};
  Provenance(icons, source, kIconPalettesOffset,
             "The seven 16x16 memory-card file icons, stacked; icon i draws "
             "with palette row i. Only the PS1 card adapter writes them.");
  return images;
}

struct TextImport {
  Content::JsonDocument strings;
  Content::JsonDocument entries;
};

std::expected<TextImport, std::string> TextOf(const SourceFile& source) {
  const auto bytes = std::span<const std::byte>(source.bytes);
  auto decoded = DecodeIndexedText(kCardTable, bytes);
  if (!decoded) return std::unexpected(source.path + ": " + decoded.error());
  TextImport import{.strings = std::move(*decoded),
                    .entries = Content::JsonDocument::array()};
  for (std::size_t entry = 0; entry < screen::kSaveScreenTableEntries;
       ++entry) {
    const std::size_t start = std::size_t{WordAt(bytes, entry * 2)} * 2;
    const std::size_t end =
        entry + 1 < kCardTable.ids.size()
            ? std::size_t{WordAt(bytes, (entry + 1) * 2)} * 2
            : bytes.size();
    const auto span = bytes.subspan(start, end - start);
    Content::JsonDocument record{{"entry", entry},
                                 {"id", kCardTable.ids[entry]},
                                 {"halfword_offset", start / 2},
                                 {"bytes", source_bytes::Hex(span)}};
    record["consumed_bytes"] =
        span.size() - (span.back() == kAlignment ? 1 : 0);
    import.entries.push_back(std::move(record));
  }
  return import;
}

Content::JsonDocument SourceJson(const SourceFile& source) {
  return {{"source", source.path},
          {"source_sha256", HashOf(source)},
          {"bytes", source.bytes.size()}};
}

std::vector<std::byte> Bytes(std::string_view value) {
  const auto bytes = std::as_bytes(std::span(value));
  return {bytes.begin(), bytes.end()};
}

// Each output this run records, reusing the previous one when its source,
// converter version and files are unchanged.
struct ScreenOutputs {
  const std::filesystem::path& root;
  const Content::ConversionManifest& previous;
  ConverterBatch& batch;
  bool force = false;
  bool upgrade = false;

  // Whether `files` must be written; the output is recorded either way.
  std::expected<bool, std::string> Add(
      std::string_view id, const SourceFile& source,
      std::vector<std::string> files, std::string note,
      std::span<const Content::ImageDependency> dependencies = {},
      bool unreferenced = false) const {
    Content::ConversionOutput output{
        .id = std::string(id),
        .source = source.path,
        .source_sha256 = HashOf(source),
        .converter = std::string(screen::kSaveScreenConverter.name),
        .files = std::move(files),
        .dependencies = {},
        .unreferenced = unreferenced,
        .note = std::move(note),
        .alias_of = {}};
    for (const auto& input : dependencies) {
      output.dependencies.push_back({input.source, input.source_sha256});
    }
    const auto* old = previous.Find(id);
    if (!force && (old || (upgrade && !unreferenced))) {
      if (!old || old->converter != output.converter ||
          old->source != source.path ||
          old->source_sha256 != output.source_sha256 ||
          old->unreferenced != unreferenced || !old->alias_of.empty() ||
          !PresentOutput(root, old)) {
        return std::unexpected(
            std::format("{}: missing or changed save-screen input; preserve "
                        "authored edits before reimport",
                        id));
      }
      if (id == screen::kSaveScreenTextId &&
          old->files ==
              std::vector<std::string>{
                  std::string(screen::kLegacySaveScreenTextPath),
                  std::string(screen::kSaveScreenImportPath)} &&
          old->dependencies.empty()) {
        batch.outputs.push_back(std::move(output));
        return true;
      }
      if (!upgrade || id != screen::kSaveScreenImageId) {
        if (old->dependencies != output.dependencies ||
            old->files != output.files) {
          return std::unexpected(std::format(
              "{}: changed save-screen dependencies or file list", id));
        }
        batch.outputs.push_back(*old);
        return false;
      }
      // v1 stored direct words and had no preview dependency.
      if (!old->dependencies.empty()) {
        return std::unexpected("unexpected v1 save-screen dependency");
      }
      auto original = output;
      original.dependencies.clear();
      if (auto owned = CheckAuthoringOwnership(previous, root, original, false);
          !owned) {
        return std::unexpected(owned.error());
      }
      batch.outputs.push_back(std::move(output));
      return true;
    }
    return RecordAuthoringOutput(previous, root, batch, std::move(output),
                                 force);
  }
};

std::expected<std::string, std::string> UpgradeScreenImage(
    const std::filesystem::path& root,
    const Content::ConversionManifest& manifest,
    Content::ImageDocument& atlas) {
  const auto old = Content::LoadConvertedImageById(root, manifest,
                                                   screen::kSaveScreenImageId);
  if (!old) return std::unexpected(old.error());
  if (old->image.depth != Content::ImageDepth::kDirect16 ||
      old->image.width * 2 != screen::kSaveScreenImageWidth ||
      old->image.height != screen::kSaveScreenImageHeight ||
      old->material != atlas.material) {
    return std::unexpected(
        "invalid version 1 save-screen rectangle or material");
  }
  Content::SaveScreenAssets saved;
  if (auto read = Content::LoadSaveScreenCompanions(root, manifest, saved);
      !read) {
    return std::unexpected(read.error());
  }
  const auto& row = saved.location_palettes.front();
  atlas.image.palettes.front().assign(row.begin(), row.end());
  atlas.image.indices.clear();
  for (auto word : old->image.texels) {
    atlas.image.indices.push_back(static_cast<std::uint8_t>(word));
    atlas.image.indices.push_back(static_cast<std::uint8_t>(word >> 8));
  }
  constexpr std::string_view kSidecar = "textures/ui/save-screen.image.json";
  const auto bytes = ReadFileBytes(root / kSidecar);
  if (!bytes) return std::unexpected(bytes.error());
  const auto json = Content::ParseJsonText(*bytes, kSidecar);
  if (!json) return std::unexpected(json.error());
  const auto label = json->find(Content::kDisplayName);
  if (label == json->end() ||
      *label == "Asset MENU/SPMCIMG.BIN - texture image.ui.save-screen") {
    return std::string(kScreenName);
  }
  if (!label->is_string())
    return std::unexpected("invalid save-screen display name");
  return label->get<std::string>();
}

constexpr std::array<std::string_view, 3> kImageStems{
    "save-screen",
    "save-location-palettes",
    "save-file-icons",
};

std::expected<void, std::string> RecordImage(
    const ScreenOutputs& outputs, const Content::ImageDocument& image,
    const SourceFile& source, std::string_view stem, std::string_view label,
    std::vector<Content::ImageFile>& files) {
  auto encoded = EncodeImageFiles(image, stem);
  if (!encoded) return std::unexpected(encoded.error());
  if (!label.empty()) {
    if (auto named = NameImageSidecar(*encoded, label); !named) {
      return std::unexpected(named.error());
    }
  }
  auto decoded =
      Content::DecodeImageFiles(stem, Content::FileListReader(*encoded));
  if (!decoded || *decoded != image) {
    return std::unexpected(image.id + ": image round trip failed");
  }
  std::vector<std::string> paths;
  for (auto& file : *encoded) {
    file.name =
        std::string(screen::kSaveScreenImageDirectory) + "/" + file.name;
    paths.push_back(file.name);
  }
  auto write =
      outputs.Add(image.id, source, std::move(paths), image.provenance.note,
                  image.provenance.dependencies, image.unreferenced);
  if (!write) return std::unexpected(write.error());
  if (*write) {
    for (auto& file : *encoded) files.push_back(std::move(file));
  } else if (image.unreferenced) {
    const auto stored = Content::LoadConvertedImageById(
        outputs.root, outputs.previous, image.id);
    if (!stored) return std::unexpected(stored.error());
    if (stored->image.width != image.image.width ||
        stored->image.height != image.image.height ||
        stored->image.depth != image.image.depth ||
        stored->image.palettes.size() != image.image.palettes.size() ||
        stored->image.PaletteEntries() != image.image.PaletteEntries()) {
      return std::unexpected(image.id + ": invalid checkpoint icon");
    }
  }
  return {};
}

std::expected<void, std::string> RecordSnapshotIcons(
    const RunStart& start, const ScreenOutputs& outputs,
    std::vector<Content::ImageFile>& files) {
  for (const auto& art : kSnapshots) {
    const auto entry = std::ranges::find(start.entries, art.source,
                                         &Content::DataStore::Entry::path);
    if (entry == start.entries.end()) {
      if (start.previous.Find(art.id)) {
        return std::unexpected(
            std::format("{}: missing checkpoint source", art.source));
      }
      continue;
    }
    auto source = ReadSource(outputs.root, art.source);
    if (!source) return std::unexpected(source.error());
    const auto& bytes = source->bytes;
    if (entry->form != "raw" || bytes.size() != kSnapshotBytes ||
        std::to_integer<char>(bytes[0]) != 'S' ||
        std::to_integer<char>(bytes[1]) != 'C' ||
        std::to_integer<unsigned>(bytes[2]) != kSingleIcon) {
      return std::unexpected(source->path +
                             ": expected a single-icon checkpoint");
    }
    Content::ImageDocument icon;
    icon.id = art.id;
    icon.unreferenced = true;
    ReadIcons(icon.image, bytes, kCardPalette, kCardBitmap, 1);
    icon.material = Content::ImageMaterial{};
    Provenance(icon, *source, kCardPalette,
               "Card icon only: 16 colors at 0x60 and 16x16 indices at 0x80. "
               "Restoring the checkpoint does not display this icon.");
    if (auto saved =
            RecordImage(outputs, icon, *source, art.stem, art.label, files);
        !saved) {
      return saved;
    }
  }
  return {};
}
}  // namespace

std::expected<SaveScreenImport, std::string> DecodeSaveScreen(
    const SourceFile& image, const SourceFile& data, const SourceFile& text) {
  auto data_images = DataImagesOf(data);
  if (!data_images) return std::unexpected(data_images.error());
  auto screen_image = ScreenImage(image, data_images->palettes);
  if (!screen_image) return std::unexpected(screen_image.error());
  auto text_import = TextOf(text);
  if (!text_import) return std::unexpected(text_import.error());
  SaveScreenImport import;
  import.image = std::move(*screen_image);
  import.palettes = std::move(data_images->palettes);
  import.icons = std::move(data_images->icons);
  import.strings = std::move(text_import->strings);
  import.provenance = {
      {"schema", kImportSchema},
      {"schema_version", 1},
      {"image", SourceJson(image)},
      {"data", SourceJson(data)},
      {"data_reserved",
       {{"offset", kReservedOffset},
        {"bytes",
         source_bytes::Hex(
             std::span(data.bytes).subspan(kReservedOffset, kReservedBytes))}}},
      {"text", SourceJson(text)},
      {"text_entries", std::move(text_import->entries)}};
  auto rebuilt_data = RebuildSaveScreenData(import);
  if (!rebuilt_data) return std::unexpected(rebuilt_data.error());
  if (*rebuilt_data != data.bytes) {
    return std::unexpected(data.path + ": the outputs do not rebuild it");
  }
  auto rebuilt_text = RebuildSaveScreenText(import);
  if (!rebuilt_text) return std::unexpected(rebuilt_text.error());
  if (*rebuilt_text != text.bytes) {
    return std::unexpected(text.path + ": the messages do not rebuild it");
  }
  return import;
}

std::expected<std::vector<std::byte>, std::string> RebuildSaveScreenData(
    const SaveScreenImport& import) {
  Content::SaveScreenAssets assets;
  if (auto read =
          Content::ReadSaveScreenPalettes(import.palettes.image, assets);
      !read) {
    return std::unexpected(read.error());
  }
  if (auto read = Content::ReadSaveScreenIcons(import.icons.image, assets);
      !read) {
    return std::unexpected(read.error());
  }
  std::vector<std::byte> bytes;
  for (const auto& palette : assets.location_palettes) {
    AppendWords(bytes, palette);
  }
  for (const auto& palette : assets.icon_palettes) AppendWords(bytes, palette);
  for (const auto& bitmap : assets.icon_bitmaps) {
    bytes.insert(bytes.end(), bitmap.begin(), bitmap.end());
  }
  const auto* reserved = import.provenance.contains("data_reserved")
                             ? &import.provenance["data_reserved"]
                             : nullptr;
  const auto hex =
      reserved != nullptr && (*reserved)["bytes"].is_string()
          ? source_bytes::Unhex((*reserved)["bytes"].get<std::string>())
          : std::nullopt;
  if (!hex || hex->size() != kReservedBytes) {
    return std::unexpected("save-screen provenance: invalid reserved bytes");
  }
  bytes.insert(bytes.end(), hex->begin(), hex->end());
  return bytes;
}

std::expected<std::vector<std::byte>, std::string> RebuildSaveScreenText(
    const SaveScreenImport& import) {
  if (!import.provenance.contains("text_entries") ||
      !import.provenance["text_entries"].is_array() ||
      import.provenance["text_entries"].size() !=
          screen::kSaveScreenTableEntries) {
    return std::unexpected("save-screen provenance: invalid text entries");
  }
  std::vector<std::byte> bytes;
  std::vector<std::vector<std::byte>> entries;
  for (const auto& record : import.provenance["text_entries"]) {
    if (!record.contains("halfword_offset") || !record.contains("bytes") ||
        !record["bytes"].is_string()) {
      return std::unexpected("save-screen provenance: invalid text entry");
    }
    source_bytes::Append(bytes, record["halfword_offset"].get<std::uint32_t>(),
                         2);
    auto hex = source_bytes::Unhex(record["bytes"].get<std::string>());
    if (!hex) return std::unexpected("save-screen provenance: invalid hex");
    entries.push_back(std::move(*hex));
  }
  for (const auto& entry : entries) {
    bytes.insert(bytes.end(), entry.begin(), entry.end());
  }
  auto encoded = EncodeIndexedText(kCardTable, import.strings);
  if (!encoded) return std::unexpected(encoded.error());
  if (*encoded != bytes) {
    return std::unexpected(
        "save-screen messages differ from import provenance");
  }
  return encoded;
}

namespace {
std::expected<PreparedTextContribution, std::string> PrepareCardText(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, const SourceFile& source,
    Content::JsonDocument strings, bool force) {
  const auto* old = previous.Find(screen::kSaveScreenTextId);
  if (!force && old &&
      std::ranges::find(old->files, screen::kLegacySaveScreenTextPath) !=
          old->files.end()) {
    const auto bytes = ReadFileBytes(root / screen::kLegacySaveScreenTextPath);
    if (!bytes) return std::unexpected(bytes.error());
    auto legacy = screen::ParseSaveScreenStrings(*bytes);
    if (!legacy) return std::unexpected(legacy.error());
    constexpr std::string_view kConfirm = "{confirm}";
    for (std::size_t i = 0; i < legacy->size(); ++i) {
      const auto id = screen::kCardTextIds.at(i);
      auto& markup = legacy->at(i);
      if (screen::CardWaitsForConfirmation(id) && markup.ends_with(kConfirm)) {
        markup.resize(markup.size() - kConfirm.size());
      }
      strings.at(id) = markup;
    }
  }
  auto prepared = PrepareTextContribution(root, previous,
                                          {"save-screen",
                                           "text.save.screen.",
                                           {source.path, HashOf(source)},
                                           std::move(strings)},
                                          force);
  if (!prepared) return std::unexpected(prepared.error());
  auto base = Content::ParseNativeStrings(
      std::as_bytes(std::span(prepared->catalog_json)));
  if (!base) return std::unexpected(base.error());
  if (auto valid = Content::ResolveCardMessages(*base); !valid) {
    return std::unexpected(valid.error());
  }
  if (previous.Find(Content::kSaveFontId)) {
    const auto store = Content::DataStore::LoadResources(root);
    if (!store) return std::unexpected(store.error());
    const auto preview = Content::PreviewNativeTextAssets(
        **store, std::as_bytes(std::span(prepared->catalog_json)));
    if (!preview) return std::unexpected(preview.error());
    if (auto valid = Content::ResolveCardMessages(preview->catalog); !valid) {
      return std::unexpected(valid.error());
    }
  }
  return prepared;
}
}  // namespace

std::expected<void, std::string> ConvertSaveScreen(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto image = ReadSource(root, screen::kSaveScreenImageSource);
  if (!image) return std::unexpected(image.error());
  auto data = ReadSource(root, screen::kSaveScreenDataSource);
  if (!data) return std::unexpected(data.error());
  auto text = ReadSource(root, screen::kSaveScreenTextSource);
  if (!text) return std::unexpected(text.error());
  auto import = DecodeSaveScreen(*image, *data, *text);
  if (!import) return std::unexpected(import.error());

  const auto& versions = start->previous.converters;
  const auto version = versions.find(screen::kSaveScreenConverter.name);
  if (version != versions.end() && version->second != 1 &&
      version->second != screen::kSaveScreenConverter.version) {
    return std::unexpected("unsupported save-screen converter version");
  }
  const bool upgrade =
      !force && version != versions.end() && version->second == 1;
  std::string label(kScreenName);
  if (upgrade) {
    auto upgraded = UpgradeScreenImage(root, start->previous, import->image);
    if (!upgraded) return std::unexpected(upgraded.error());
    label = std::move(*upgraded);
  } else if (!force && version != versions.end()) {
    auto retained = Content::LoadSaveScreenImages(root, start->previous);
    if (!retained) return std::unexpected(retained.error());
  }
  const std::array<const Content::ImageDocument*, 3> documents{
      &import->image, &import->palettes, &import->icons};
  const std::array<std::string_view, 3> labels{label, kLocationPalettesLabel,
                                               kFileIconsLabel};
  const std::array<const SourceFile*, 3> sources{&*image, &*data, &*data};
  auto batch = StartBatch(start->previous, screen::kSaveScreenConverter.name,
                          screen::kSaveScreenConverter.version, force);
  const ScreenOutputs outputs{root, start->previous, batch, force, upgrade};
  std::vector<Content::ImageFile> files;
  for (std::size_t at = 0; at < documents.size(); ++at) {
    const auto& doc = *documents.at(at);
    auto saved = RecordImage(outputs, doc, *sources.at(at), kImageStems.at(at),
                             labels.at(at), files);
    if (!saved) return saved;
  }
  if (auto icons = RecordSnapshotIcons(*start, outputs, files); !icons)
    return icons;
  auto shared = PrepareCardText(root, start->previous, *text,
                                std::move(import->strings), force);
  if (!shared) return std::unexpected(shared.error());
  auto write_text = outputs.Add(
      screen::kSaveScreenTextId, *text,
      {std::string(screen::kSaveScreenImportPath)},
      "All MCMAN messages and location labels are in the shared catalog. "
      "The original bytes and alignment are offline provenance.");
  if (!write_text) return std::unexpected(write_text.error());
  if (*write_text) {
    files.push_back(
        {std::string(screen::kSaveScreenImportPath),
         Bytes(Content::FormatJsonText(import->provenance) + "\n")});
  }
  std::vector<OutputBytes> written;
  for (const auto& file : files) written.push_back({file.name, file.bytes});
  for (const auto& file : shared->files)
    written.push_back({file.name, file.bytes});
  const std::array batches{batch, shared->batch};
  auto published =
      PublishPreparedBatches(root, start->previous, batches, written);
  if (!published) return std::unexpected(published.error());
  return {};
}

}  // namespace VS::Extract
