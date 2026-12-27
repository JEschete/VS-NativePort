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
#include "Content/JsonText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/VariableLabel.hpp"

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
  auto document = ParseJsonText(json, kLegacySaveScreenTextPath);
  if (!document) return std::unexpected(document.error());
  if (!document->is_object()) {
    return std::unexpected(std::string(kLegacySaveScreenTextPath) +
                           ": not a JSON object");
  }
  const JsonMembers members(*document, std::string(kLegacySaveScreenTextPath));
  if (auto only = members.Only({"schema", "schema_version", "strings"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto schema = CheckJsonSchema(members, kLegacySaveScreenTextPath,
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

std::expected<CardMessages, std::string> ResolveCardMessages(
    const NativeTextCatalog& catalog) {
  CardMessages messages;
  for (std::size_t entry = 0; entry < kCardTextIds.size(); ++entry) {
    const auto id = kCardTextIds.at(entry);
    const auto tokens = catalog.Find(id);
    if (!tokens) return std::unexpected(tokens.error());
    const bool multiline =
        entry < kSaveScreenMessageCount && id != "text.save.screen.save" &&
        id != "text.save.screen.load" && id != "text.save.screen.new" &&
        id != "text.save.screen.empty" && !id.ends_with("-option") &&
        !id.ends_with("-indent");
    if (auto valid = ValidateVariableLabel(*tokens, id, multiline); !valid) {
      return std::unexpected(valid.error());
    }
    auto& message = messages.at(entry);
    message.text.assign(tokens->begin(), tokens->end());
    message.confirm = CardWaitsForConfirmation(id);
  }
  return messages;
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

std::expected<SaveScreenAssets, std::string> LoadSaveScreenImages(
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
  return {};
}

std::expected<SaveScreenAssets, std::string> LoadSaveScreenAssets(
    const std::filesystem::path& root, const ConversionManifest& manifest,
    const NativeTextCatalog* catalog) {
  auto assets = LoadSaveScreenImages(root, manifest);
  if (!assets) return std::unexpected(assets.error());
  if (auto registered =
          Registered(manifest, kSaveScreenTextId, kSaveScreenTextSource,
                     kSaveScreenImportPath);
      !registered) {
    return std::unexpected(registered.error());
  }
  if (!manifest.Find(kNativeTextCatalogId)) {
    return std::unexpected(
        "missing shared text; run VS.Extract save-screen <datadir>");
  }
  NativeTextCatalog base;
  if (!catalog) {
    auto json = ReadText(root, kSaveTextPath);
    if (!json) return std::unexpected(json.error());
    auto parsed = ParseNativeStrings(*json);
    if (!parsed) return std::unexpected(parsed.error());
    base = std::move(*parsed);
    catalog = &base;
  }
  auto messages = ResolveCardMessages(*catalog);
  if (!messages) return std::unexpected(messages.error());
  assets->messages = std::move(*messages);
  return assets;
}

}  // namespace VS::Content
