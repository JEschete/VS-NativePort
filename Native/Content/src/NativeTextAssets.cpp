#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/NativeText.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
std::expected<std::vector<std::byte>, std::string> Read(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = DirectoryFileReader(root)(std::string(path));
  if (!bytes) {
    return std::unexpected("cannot read native text " + std::string(path));
  }
  return std::move(*bytes);
}

std::expected<void, std::string> Registered(const DataStore& store,
                                            std::string_view id,
                                            std::string_view path,
                                            std::string_view source) {
  const auto* manifest = store.Conversions();
  const auto* output = manifest == nullptr ? nullptr : manifest->Find(id);
  const auto source_id = AssetIdForDiscPath(source);
  if (output == nullptr || output->converter != kSaveTextConverter ||
      output->source != source || !source_id || store.Catalog() == nullptr ||
      !store.Catalog()->Find(*source_id) ||
      std::ranges::find(output->files, path) == output->files.end()) {
    return std::unexpected(std::string(id) +
                           ": missing registered native text output; run "
                           "VS.Extract text <datadir>");
  }
  return {};
}
}  // namespace

std::expected<void, std::string> CheckNativeTextCatalogOwnership(
    const ConversionManifest& manifest, std::string_view owner) {
  for (const auto& output : manifest.outputs) {
    if (output.id != owner &&
        std::ranges::find(output.files, kSaveTextPath) != output.files.end()) {
      return std::unexpected(std::string(kSaveTextPath) + ": also claimed by " +
                             output.id);
    }
  }
  return {};
}

namespace {
std::expected<void, std::string> RegisteredCatalog(const DataStore& store) {
  const auto* manifest = store.Conversions();
  const auto* shared =
      manifest == nullptr ? nullptr : manifest->Find(kNativeTextCatalogId);
  if (manifest != nullptr) {
    auto ownership = CheckNativeTextCatalogOwnership(
        *manifest, shared == nullptr ? kSaveTextId : kNativeTextCatalogId);
    if (!ownership) return std::unexpected(ownership.error());
  }
  if (shared == nullptr) {
    if (auto registered =
            Registered(store, kSaveTextId, kSaveTextPath, "MENU/MCMAN.BIN");
        !registered) {
      return std::unexpected(registered.error());
    }
  } else if (shared->converter != kNativeTextCatalogConverter ||
             std::ranges::find(shared->files, kSaveTextPath) ==
                 shared->files.end()) {
    return std::unexpected("native text: invalid shared catalog registration");
  }
  return Registered(store, kSaveFontId, kSaveFontPath, "TITLE/TITLE.PRG");
}
std::expected<NativeTextAssets, std::string> LoadAssets(
    const DataStore& store, std::span<const std::byte> json) {
  auto catalog = ParseNativeStrings(json);
  if (!catalog) return std::unexpected(catalog.error());
  auto layers = LoadCatalogLayerRoots(store.Root());
  if (!layers) return std::unexpected(layers.error());
  for (const auto& root : *layers) {
    auto layer_bytes = DirectoryFileReader(root)(std::string(kSaveTextPath));
    if (!layer_bytes) {
      std::error_code error;
      if (std::filesystem::exists(root / Platform::Utf8Path(kSaveTextPath),
                                  error) ||
          error) {
        return std::unexpected("unreadable text layer");
      }
      continue;
    }
    auto layer = ParseNativeStrings(*layer_bytes);
    if (!layer) return std::unexpected(layer.error());
    if (layer->font != catalog->font) {
      return std::unexpected("text layer: mismatched font reference");
    }
    catalog->scale = layer->scale;
    for (auto& [id, value] : layer->dialog) {
      catalog->dialog.insert_or_assign(id, std::move(value));
    }
    for (auto& [id, value] : layer->strings) {
      catalog->strings.insert_or_assign(id, std::move(value));
    }
  }
  auto font_bytes = Read(store.Root(), kSaveFontPath);
  if (!font_bytes) return std::unexpected(font_bytes.error());
  auto image = LoadConvertedImageById(store.Root(), *store.Conversions(),
                                      kSaveFontImageId);
  if (!image) return std::unexpected(image.error());
  auto font = ParseNativeFont(*font_bytes, image->image);
  if (!font) return std::unexpected(font.error());
  if (font->image != image->id || catalog->font != font->id) {
    return std::unexpected("native text: unresolved font/image reference");
  }
  for (const auto& [id, tokens] : catalog->strings) {
    for (std::size_t index = 0; index < tokens.size(); ++index) {
      const auto& token = tokens[index];
      if (token.kind == TextTokenKind::kGlyph &&
          !font->glyphs.contains(token.identity)) {
        return std::unexpected(std::format(
            "{}: token {}: missing font glyph {}", id, index, token.identity));
      }
      if (token.kind == TextTokenKind::kPalette &&
          token.palette >= image->image.palettes.size()) {
        return std::unexpected(
            std::format("{}: token {}: selected palette slot is missing from "
                        "the font image",
                        id, index));
      }
    }
  }
  return NativeTextAssets{std::move(*catalog), std::move(*font),
                          std::move(*image)};
}
}  // namespace

std::expected<NativeTextAssets, std::string> LoadSaveTextAssets(
    const DataStore& store) {
  if (auto registered = RegisteredCatalog(store); !registered) {
    return std::unexpected(registered.error());
  }
  auto text = Read(store.Root(), kSaveTextPath);
  if (!text) return std::unexpected(text.error());
  return LoadAssets(store, *text);
}

std::expected<NativeTextAssets, std::string> PreviewNativeTextAssets(
    const DataStore& store, std::span<const std::byte> json) {
  if (auto registered =
          Registered(store, kSaveFontId, kSaveFontPath, "TITLE/TITLE.PRG");
      !registered) {
    return std::unexpected(registered.error());
  }
  return LoadAssets(store, json);
}
}  // namespace VS::Content
