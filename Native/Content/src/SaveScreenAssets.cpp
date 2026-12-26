#include "Content/SaveScreenAssets.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {
constexpr unsigned kByteBits = 8;
constexpr std::size_t kLowByteMask = 0xFF;

std::expected<std::vector<std::byte>, std::string> ReadText(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = DirectoryFileReader(root)(std::string(path));
  if (!bytes) {
    return std::unexpected(std::string(path) +
                           ": missing save-screen text; run VS.Extract "
                           "save-screen <datadir>");
  }
  return std::move(*bytes);
}

// The output `id` of the save-screen converter, made from `source`, listing
// `file` when it is given.
std::expected<void, std::string> Registered(const ConversionManifest& manifest,
                                            std::string_view id,
                                            std::string_view source,
                                            std::string_view file = {}) {
  const ConversionOutput* output = manifest.Find(id);
  if (output == nullptr || output->converter != kSaveScreenConverter.name ||
      output->source != source ||
      (!file.empty() &&
       std::ranges::find(output->files, file) == output->files.end())) {
    return std::unexpected(std::string(id) +
                           ": missing registered save-screen output; run "
                           "VS.Extract save-screen <datadir>");
  }
  return {};
}

std::expected<NativeImage, std::string> Image(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    std::string_view id, std::string_view source) {
  if (auto registered = Registered(manifest, id, source); !registered) {
    return std::unexpected(registered.error());
  }
  auto document = LoadConvertedImageById(root, manifest, id);
  if (!document) return std::unexpected(document.error());
  if (id == kSaveScreenImageId) {
    const auto* owner = manifest.Find(kSaveLocationPalettesId);
    const auto* output = manifest.Find(id);
    const auto& provenance = document->provenance;
    const PreviewPalette preview{std::string(kSaveLocationPalettesId), 0, 0};
    if (!owner || !output || output->dependencies.size() != 1 ||
        output->dependencies.front().source != kSaveScreenDataSource ||
        output->dependencies.front().source_sha256 != owner->source_sha256 ||
        provenance.preview_palette != preview ||
        provenance.dependencies.size() != 1 ||
        provenance.dependencies.front().source != kSaveScreenDataSource ||
        provenance.dependencies.front().source_sha256 != owner->source_sha256) {
      return std::unexpected(
          "save-screen artwork requires the registered location palettes");
    }
  }
  return std::move(document->image);
}
}  // namespace

std::string SaveScreenMessageId(std::size_t entry) {
  return entry < kSaveScreenMessages.size()
             ? std::string(kSaveScreenMessagePrefix) +
                   std::string(kSaveScreenMessages.at(entry))
             : std::string();
}

std::expected<std::vector<std::string>, std::string> ParseSaveScreenStrings(
    std::span<const std::byte> json) {
  auto document = ParseJsonText(json, kSaveScreenTextPath);
  if (!document) return std::unexpected(document.error());
  if (!document->is_object()) {
    return std::unexpected(std::string(kSaveScreenTextPath) +
                           ": not a JSON object");
  }
  const JsonMembers members(*document, std::string(kSaveScreenTextPath));
  if (auto only = members.Only({"schema", "schema_version", "strings"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto schema = CheckJsonSchema(members, kSaveScreenTextPath,
                                    kSaveScreenStringsSchema, 1);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto strings = members.Get("strings");
  if (!strings) return std::unexpected(strings.error());
  if (!(*strings)->is_object()) {
    return std::unexpected(members.Where("strings") + ": not an object");
  }
  std::vector<std::string> messages(kSaveScreenMessageCount);
  std::set<std::string, std::less<>> known;
  for (std::size_t entry = 0; entry < kSaveScreenMessageCount; ++entry) {
    known.insert(SaveScreenMessageId(entry));
  }
  for (const auto& [id, value] : (*strings)->items()) {
    if (!known.contains(id)) {
      return std::unexpected(members.Where("strings") + ": unknown id " + id);
    }
    if (!value.is_string()) {
      return std::unexpected(members.Where("strings") + "." + id +
                             ": not a string");
    }
  }
  for (std::size_t entry = 0; entry < kSaveScreenMessageCount; ++entry) {
    const std::string id = SaveScreenMessageId(entry);
    const auto found = (*strings)->find(id);
    if (found == (*strings)->end()) {
      return std::unexpected(members.Where("strings") + ": missing " + id);
    }
    messages[entry] = found->get<std::string>();
  }
  return messages;
}

std::expected<SaveScreenTextTable, std::string> BuildSaveScreenTextTable(
    std::span<const std::string> messages, std::size_t* used_halfwords) {
  if (messages.size() > kSaveScreenTableEntries) {
    return std::unexpected(
        std::format("save-screen text: {} messages exceed the {}-entry index",
                    messages.size(), kSaveScreenTableEntries));
  }
  std::vector<std::byte> bytes(kSaveScreenTableEntries * 2);
  const auto put_offset = [&bytes](std::size_t entry) -> bool {
    const std::size_t halfword = bytes.size() / 2;
    if (halfword > UINT16_MAX) return false;
    bytes[entry * 2] = static_cast<std::byte>(halfword & kLowByteMask);
    bytes[(entry * 2) + 1] = static_cast<std::byte>(halfword >> kByteBits);
    return true;
  };
  for (std::size_t entry = 0; entry < messages.size(); ++entry) {
    const std::string id = SaveScreenMessageId(entry);
    auto encoded = EncodeGameText(messages[entry], id);
    if (!encoded) return std::unexpected(encoded.error());
    if (!put_offset(entry)) break;
    bytes.insert(bytes.end(), encoded->begin(), encoded->end());
    if (bytes.size() % 2 != 0) bytes.push_back(std::byte{0});
  }
  // Every entry past the messages shares one empty string.
  if (messages.size() < kSaveScreenTableEntries) {
    auto empty = EncodeGameText("", "save-screen empty entry");
    if (!empty) return std::unexpected(empty.error());
    for (std::size_t entry = messages.size(); entry < kSaveScreenTableEntries;
         ++entry) {
      if (!put_offset(entry)) break;
    }
    bytes.insert(bytes.end(), empty->begin(), empty->end());
    if (bytes.size() % 2 != 0) bytes.push_back(std::byte{0});
  }
  if (bytes.size() > kSaveScreenTextHalfwords * 2) {
    return std::unexpected(std::format(
        "save-screen text: {} encoded bytes exceed the {}-byte table",
        bytes.size(), kSaveScreenTextHalfwords * 2));
  }
  SaveScreenTextTable table{};
  for (std::size_t halfword = 0; halfword < bytes.size() / 2; ++halfword) {
    table.at(halfword) = static_cast<std::uint16_t>(
        std::to_integer<unsigned>(bytes[halfword * 2]) |
        (std::to_integer<unsigned>(bytes[(halfword * 2) + 1]) << kByteBits));
  }
  if (used_halfwords != nullptr) *used_halfwords = bytes.size() / 2;
  return table;
}

std::expected<void, std::string> ReadSaveScreenPalettes(
    const NativeImage& palettes, SaveScreenAssets& assets) {
  if (palettes.depth != ImageDepth::kDirect16 ||
      palettes.width != kSaveLocationPaletteColors ||
      palettes.height != kSaveLocationPaletteCount ||
      palettes.texels.size() !=
          kSaveLocationPaletteColors * kSaveLocationPaletteCount) {
    return std::unexpected(std::format(
        "{}: expected a 16-bit {}x{} image", kSaveLocationPalettesId,
        kSaveLocationPaletteColors, kSaveLocationPaletteCount));
  }
  for (std::size_t row = 0; row < kSaveLocationPaletteCount; ++row) {
    std::copy_n(
        palettes.texels.begin() +
            static_cast<std::ptrdiff_t>(row * kSaveLocationPaletteColors),
        kSaveLocationPaletteColors, assets.location_palettes.at(row).begin());
  }
  return {};
}

std::expected<void, std::string> ReadSaveScreenIcons(const NativeImage& icons,
                                                     SaveScreenAssets& assets) {
  if (icons.depth != ImageDepth::kIndexed4 ||
      icons.width != kSaveFileIconSize ||
      icons.height != kSaveFileIconSize * kSaveFileIconCount ||
      icons.palettes.size() != kSaveFileIconCount ||
      icons.PaletteEntries() != kSaveFileIconColors) {
    return std::unexpected(std::format(
        "{}: expected a 4-bit {}x{} image with {} palettes of {} colours",
        kSaveFileIconsId, kSaveFileIconSize,
        kSaveFileIconSize * kSaveFileIconCount, kSaveFileIconCount,
        kSaveFileIconColors));
  }
  const std::vector<std::uint16_t> words = PackedWords(icons);
  constexpr std::size_t kIconWords = kSaveFileIconBitmapBytes / 2;
  if (words.size() != kIconWords * kSaveFileIconCount) {
    return std::unexpected(std::string(kSaveFileIconsId) +
                           ": icon bitmap size mismatch");
  }
  for (std::size_t icon = 0; icon < kSaveFileIconCount; ++icon) {
    std::ranges::copy(icons.palettes.at(icon),
                      assets.icon_palettes.at(icon).begin());
    auto& bitmap = assets.icon_bitmaps.at(icon);
    for (std::size_t word = 0; word < kIconWords; ++word) {
      const std::uint16_t value = words.at((icon * kIconWords) + word);
      bitmap.at(word * 2) = static_cast<std::byte>(value & kLowByteMask);
      bitmap.at((word * 2) + 1) = static_cast<std::byte>(value >> kByteBits);
    }
  }
  return {};
}

std::expected<SaveScreenAssets, std::string> LoadSaveScreenAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest) {
  if (auto current = CheckRequiredConverters(manifest, kSaveScreenConverters);
      !current) {
    return std::unexpected(current.error() +
                           "; run VS.Extract save-screen <datadir>");
  }
  SaveScreenAssets assets;
  auto image =
      Image(root, manifest, kSaveScreenImageId, kSaveScreenImageSource);
  if (!image) return std::unexpected(image.error());
  if (image->depth != ImageDepth::kIndexed8 ||
      image->width != kSaveScreenImageWidth ||
      image->height != kSaveScreenImageHeight || image->palettes.size() != 1 ||
      image->PaletteEntries() != kSaveLocationPaletteColors) {
    return std::unexpected(std::format(
        "{}: expected an 8-bit {}x{} image with one preview palette",
        kSaveScreenImageId, kSaveScreenImageWidth, kSaveScreenImageHeight));
  }
  assets.image = std::move(*image);
  if (auto loaded = LoadSaveScreenCompanions(root, manifest, assets); !loaded) {
    return std::unexpected(loaded.error());
  }
  return assets;
}

std::expected<void, std::string> LoadSaveScreenCompanions(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    SaveScreenAssets& assets) {
  auto palettes =
      Image(root, manifest, kSaveLocationPalettesId, kSaveScreenDataSource);
  if (!palettes) return std::unexpected(palettes.error());
  if (auto read = ReadSaveScreenPalettes(*palettes, assets); !read) {
    return std::unexpected(read.error());
  }
  auto icons = Image(root, manifest, kSaveFileIconsId, kSaveScreenDataSource);
  if (!icons) return std::unexpected(icons.error());
  if (auto read = ReadSaveScreenIcons(*icons, assets); !read) {
    return std::unexpected(read.error());
  }
  if (auto registered = Registered(manifest, kSaveScreenTextId,
                                   kSaveScreenTextSource, kSaveScreenTextPath);
      !registered) {
    return std::unexpected(registered.error());
  }
  auto json = ReadText(root, kSaveScreenTextPath);
  if (!json) return std::unexpected(json.error());
  auto messages = ParseSaveScreenStrings(*json);
  if (!messages) return std::unexpected(messages.error());
  auto table = BuildSaveScreenTextTable(*messages, &assets.text_halfwords);
  if (!table) return std::unexpected(table.error());
  assets.text = *table;
  return {};
}

}  // namespace VS::Content
