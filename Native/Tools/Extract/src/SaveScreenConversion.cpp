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

#include "Content/GameTextCodec.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Extract/ImageFilesWriter.hpp"

namespace VS::Extract {
namespace {
namespace screen = Content;
constexpr std::string_view kImportSchema = "vs.save-screen-import";
constexpr std::size_t kImageBytes{
    std::size_t{screen::kSaveScreenImageWidth} *
        screen::kSaveScreenImageHeight * 2,
};
// MCDATA.BIN: the location palettes, the icon palettes, the icon bitmaps,
// then seven reserved 0x80-byte records.
constexpr std::size_t kPalettesOffset = 0;
constexpr std::size_t kIconPalettesOffset = 0x400;
constexpr std::size_t kIconBitmapsOffset = 0x4E0;
constexpr std::size_t kReservedOffset = 0x860;
constexpr std::size_t kReservedBytes = std::size_t{7} * 0x80;
constexpr std::size_t kDataBytes = 0xBE0;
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
    const SourceFile& source) {
  if (source.bytes.size() != kImageBytes) {
    return std::unexpected(std::format("{}: {} bytes, expected {}", source.path,
                                       source.bytes.size(), kImageBytes));
  }
  Content::ImageDocument image;
  image.id = screen::kSaveScreenImageId;
  image.image.depth = Content::ImageDepth::kDirect16;
  image.image.width = screen::kSaveScreenImageWidth;
  image.image.height = screen::kSaveScreenImageHeight;
  for (std::size_t at = 0; at < source.bytes.size(); at += 2) {
    image.image.texels.push_back(WordAt(source.bytes, at));
  }
  image.material = Content::ImageMaterial{Content::ZeroWord::kTransparent,
                                          Content::SemiTransparency::kOff};
  Provenance(image, source, 0,
             "The save screens' 224x256 halfword rectangle, uploaded at VRAM "
             "(800, 256): 8-bit artwork pages from x 832 and the 4-bit frame, "
             "cursor, caution and placeholder images, kept as the words the "
             "upload writes.");
  return image;
}

struct DataImages {
  Content::ImageDocument palettes;
  Content::ImageDocument icons;
};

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
  icons.image.depth = Content::ImageDepth::kIndexed4;
  icons.image.width = screen::kSaveFileIconSize;
  icons.image.height = screen::kSaveFileIconSize * screen::kSaveFileIconCount;
  for (std::size_t icon = 0; icon < screen::kSaveFileIconCount; ++icon) {
    auto& palette = icons.image.palettes.emplace_back();
    const std::size_t at =
        kIconPalettesOffset + (icon * screen::kSaveFileIconColors * 2);
    for (std::size_t color = 0; color < screen::kSaveFileIconColors; ++color) {
      palette.push_back(WordAt(source.bytes, at + (color * 2)));
    }
  }
  for (std::size_t at = kIconBitmapsOffset; at < kReservedOffset; ++at) {
    const auto byte = std::to_integer<std::uint8_t>(source.bytes[at]);
    icons.image.indices.push_back(byte & kNibbleMask);
    icons.image.indices.push_back(byte >> kNibbleBits);
  }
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
  constexpr std::size_t kIndexBytes = screen::kSaveScreenTableEntries * 2;
  if (bytes.size() < kIndexBytes || bytes.size() % 2 != 0 ||
      WordAt(bytes, 0) != screen::kSaveScreenTableEntries) {
    return std::unexpected(std::format("{}: expected a {}-entry halfword index",
                                       source.path,
                                       screen::kSaveScreenTableEntries));
  }
  std::vector<std::size_t> starts;
  for (std::size_t entry = 0; entry < screen::kSaveScreenTableEntries;
       ++entry) {
    const std::size_t start = std::size_t{WordAt(bytes, entry * 2)} * 2;
    if (start < kIndexBytes || start >= bytes.size() ||
        (!starts.empty() && start <= starts.back())) {
      return std::unexpected(std::format(
          "{}: entry {} starts at byte {}, outside the ascending strings",
          source.path, entry, start));
    }
    starts.push_back(start);
  }
  TextImport import{.strings = Content::JsonDocument::object(),
                    .entries = Content::JsonDocument::array()};
  for (std::size_t entry = 0; entry < starts.size(); ++entry) {
    const std::size_t end =
        entry + 1 < starts.size() ? starts[entry + 1] : bytes.size();
    const auto span = bytes.subspan(starts[entry], end - starts[entry]);
    Content::JsonDocument record{{"entry", entry},
                                 {"halfword_offset", starts[entry] / 2},
                                 {"bytes", source_bytes::Hex(span)}};
    const bool message = entry < screen::kSaveScreenMessageCount;
    const std::string id = message ? screen::SaveScreenMessageId(entry)
                                   : std::format("mcman.entry.{}", entry);
    auto decoded = Content::DecodeGameText(span, id);
    if (!decoded) {
      if (message) return std::unexpected(decoded.error());
      record["markup"] = nullptr;
      import.entries.push_back(std::move(record));
      continue;
    }
    record["markup"] = decoded->markup;
    record["consumed_bytes"] = decoded->consumed;
    if (message) {
      auto exact = Content::EncodeGameText(*decoded, id);
      const auto original = span.first(decoded->consumed);
      if (!exact || !std::ranges::equal(*exact, original)) {
        return std::unexpected(
            id + ": the decoded markup does not rebuild its bytes");
      }
      Content::JsonDocument ignored = Content::JsonDocument::array();
      for (const auto& bits : decoded->ignored_font_bits) {
        ignored.push_back(
            {{"markup_offset", bits.markup_offset}, {"bits", bits.bits}});
      }
      if (!ignored.empty()) record["ignored_font_bits"] = std::move(ignored);
      record["id"] = id;
      import.strings[id] = decoded->markup;
    }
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

  // Whether `files` must be written; the output is recorded either way.
  std::expected<bool, std::string> Add(std::string_view id,
                                       const SourceFile& source,
                                       std::vector<std::string> files,
                                       std::string note) const {
    Content::ConversionOutput output{
        .id = std::string(id),
        .source = source.path,
        .source_sha256 = HashOf(source),
        .converter = std::string(screen::kSaveScreenConverter.name),
        .files = std::move(files),
        .dependencies = {},
        .unreferenced = false,
        .note = std::move(note),
        .alias_of = {}};
    auto expected = output;
    expected.files.clear();
    const auto* old = MatchingOutput(previous, root, expected);
    if (batch.reuse && old != nullptr && old->files == output.files) {
      batch.outputs.push_back(*old);
      return false;
    }
    if (auto owned = CheckAuthoringOwnership(previous, root, output, force);
        !owned) {
      return std::unexpected(owned.error());
    }
    batch.outputs.push_back(std::move(output));
    return true;
  }
};

constexpr std::array<std::string_view, 3> kImageStems{
    "save-screen",
    "save-location-palettes",
    "save-file-icons",
};
}  // namespace

std::expected<SaveScreenImport, std::string> DecodeSaveScreen(
    const SourceFile& image, const SourceFile& data, const SourceFile& text) {
  auto screen_image = ScreenImage(image);
  if (!screen_image) return std::unexpected(screen_image.error());
  auto data_images = DataImagesOf(data);
  if (!data_images) return std::unexpected(data_images.error());
  auto text_import = TextOf(text);
  if (!text_import) return std::unexpected(text_import.error());
  SaveScreenImport import;
  import.image = std::move(*screen_image);
  import.palettes = std::move(data_images->palettes);
  import.icons = std::move(data_images->icons);
  import.strings = {{"schema", screen::kSaveScreenStringsSchema},
                    {"schema_version", 1},
                    {"strings", std::move(text_import->strings)}};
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
  const std::string strings_text = Content::FormatJsonText(import.strings);
  auto messages =
      Content::ParseSaveScreenStrings(std::as_bytes(std::span(strings_text)));
  if (!messages) return std::unexpected(messages.error());
  if (auto table = Content::BuildSaveScreenTextTable(*messages); !table) {
    return std::unexpected(table.error());
  }
  auto rebuilt_data = RebuildSaveScreenData(import);
  if (!rebuilt_data) return std::unexpected(rebuilt_data.error());
  if (*rebuilt_data != data.bytes) {
    return std::unexpected(data.path + ": the outputs do not rebuild it");
  }
  auto rebuilt_text = RebuildSaveScreenText(import);
  if (!rebuilt_text) return std::unexpected(rebuilt_text.error());
  if (*rebuilt_text != text.bytes) {
    return std::unexpected(text.path + ": the provenance does not rebuild it");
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
  return bytes;
}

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

  const std::array<const Content::ImageDocument*, 3> documents{
      &import->image, &import->palettes, &import->icons};
  const std::array<const SourceFile*, 3> sources{&*image, &*data, &*data};
  auto batch = StartBatch(start->previous, screen::kSaveScreenConverter.name,
                          screen::kSaveScreenConverter.version, force);
  const ScreenOutputs outputs{root, start->previous, batch, force};
  std::vector<Content::ImageFile> files;
  for (std::size_t at = 0; at < documents.size(); ++at) {
    auto encoded = EncodeImageFiles(*documents.at(at), kImageStems.at(at));
    if (!encoded) return std::unexpected(encoded.error());
    auto decoded = Content::DecodeImageFiles(kImageStems.at(at),
                                             Content::FileListReader(*encoded));
    if (!decoded || *decoded != *documents.at(at)) {
      return std::unexpected(documents.at(at)->id +
                             ": image round trip failed");
    }
    std::vector<std::string> paths;
    for (auto& file : *encoded) {
      file.name =
          std::string(screen::kSaveScreenImageDirectory) + "/" + file.name;
      paths.push_back(file.name);
    }
    auto write = outputs.Add(documents.at(at)->id, *sources.at(at), paths,
                             documents.at(at)->provenance.note);
    if (!write) return std::unexpected(write.error());
    if (*write) {
      for (auto& file : *encoded) files.push_back(std::move(file));
    }
  }
  auto write_text = outputs.Add(
      screen::kSaveScreenTextId, *text,
      {std::string(screen::kSaveScreenTextPath),
       std::string(screen::kSaveScreenImportPath)},
      "MCMAN entries 0-40 as game text markup; every entry's bytes, padding "
      "and the 96 location names (47 unsupported Japanese labels among them) "
      "kept in the import provenance.");
  if (!write_text) return std::unexpected(write_text.error());
  if (*write_text) {
    files.push_back({std::string(screen::kSaveScreenTextPath),
                     Bytes(Content::FormatJsonText(import->strings) + "\n")});
    files.push_back(
        {std::string(screen::kSaveScreenImportPath),
         Bytes(Content::FormatJsonText(import->provenance) + "\n")});
  }
  std::vector<OutputBytes> written;
  for (const auto& file : files) written.push_back({file.name, file.bytes});
  if (!written.empty()) {
    if (auto wrote = WriteOutputFiles(root, written); !wrote) {
      return wrote;
    }
  }
  const std::array batches{batch};
  auto published = PublishBatches(root, start->previous, batches);
  if (!published) return std::unexpected(published.error());
  return {};
}

}  // namespace VS::Extract
