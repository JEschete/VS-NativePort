#include "Extract/MenuImageConversion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/MenuImages.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
namespace {
constexpr std::size_t kColorBytes = 2;
constexpr unsigned kByteBits = 8;
constexpr unsigned kNibbleBits = 4;
constexpr unsigned kNibbleMask = 15;
constexpr std::size_t kChoicePaletteOffset = 0x8130;

std::uint16_t Halfword(std::span<const std::byte> bytes, std::size_t offset) {
  const auto low = std::to_integer<unsigned>(bytes[offset]);
  const auto high = std::to_integer<unsigned>(bytes[offset + 1]);
  return static_cast<std::uint16_t>(low | (high << kByteBits));
}

void ReadPalettes(Content::NativeImage& image,
                  std::span<const std::byte> bytes) {
  const auto entries = Content::PaletteCapacity(image.depth);
  for (std::size_t at = 0; at < bytes.size();) {
    auto& row = image.palettes.emplace_back();
    row.reserve(entries);
    for (std::size_t i = 0; i < entries; ++i) {
      row.push_back(Halfword(bytes, at));
      at += kColorBytes;
    }
  }
}

std::expected<ConvertedImage, std::string> EncodeMenuImage(
    const Content::MenuImage& spec, const SourceFile& source,
    Content::ImageDocument document) {
  document.id = spec.id;
  document.material = spec.material;
  document.provenance.source = source.path;
  document.provenance.source_sha256 = HashOf(source);
  auto files =
      EncodeNamedImageFiles(document, spec.stem, spec.display_name, source);
  if (!files) return std::unexpected(files.error());
  Content::ConversionOutput output;
  output.id = document.id;
  output.source = source.path;
  output.source_sha256 = document.provenance.source_sha256;
  output.converter = spec.converter.name;
  for (const auto& dependency : document.provenance.dependencies) {
    output.dependencies.push_back({.source = dependency.source,
                                   .source_sha256 = dependency.source_sha256});
  }
  return ListConvertedImage(
      std::move(output),
      {.directory = "textures/ui", .stem = std::string(spec.stem)},
      std::move(files->files));
}

std::expected<void, std::string> PrepareImage(
    const std::filesystem::path& root, const RunStart& start,
    const Content::MenuImage& spec, bool force, ConverterBatch& batch,
    std::vector<ConvertedImage>& converted, ImageConversionReport& report) {
  const auto entry = std::ranges::find(start.entries, spec.source,
                                       &Content::DataStore::Entry::path);
  const auto* previous = start.previous.Find(spec.id);
  if (entry == start.entries.end()) {
    if (previous)
      return std::unexpected(
          std::format("{}: missing source for {}", spec.source, spec.id));
    return {};
  }
  if (entry->form != "raw")
    return std::unexpected(entry->path + ": expected raw data");
  const auto source = ReadSource(root, entry->path);
  if (!source) return std::unexpected(source.error());
  std::optional<SourceFile> palette;
  std::vector<Content::SourceDependency> dependencies;
  if (spec.id == Content::kGameOverImage.id) {
    const auto program =
        std::ranges::find(start.entries, Content::kGameOverPaletteSource,
                          &Content::DataStore::Entry::path);
    if (program == start.entries.end() || program->form != "raw") {
      return std::unexpected(
          "Game Over choices require MENU/MENU7.PRG for their palettes");
    }
    auto loaded = ReadSource(root, program->path);
    if (!loaded) return std::unexpected(loaded.error());
    palette = std::move(*loaded);
    dependencies.push_back(
        {.source = palette->path, .source_sha256 = HashOf(*palette)});
  }
  if (previous && !force) {
    if (!batch.reuse || previous->source_sha256 != HashOf(*source) ||
        previous->dependencies != dependencies) {
      return std::unexpected(
          std::format("{}: source, dependencies or converter version changed; "
                      "preserve authored edits or explicitly use --force",
                      spec.id));
    }
    auto kept = Content::LoadMenuImage(root, start.previous, spec);
    if (!kept) return std::unexpected(kept.error());
    batch.outputs.push_back(*previous);
    ++report.unchanged;
    return {};
  }
  auto image = palette ? ConvertGameOverImage(*source, *palette)
                       : ConvertMenuBackground(*source);
  if (!image) return std::unexpected(image.error());
  auto owned =
      CheckAuthoringOwnership(start.previous, root, image->output, force);
  if (!owned) return std::unexpected(owned.error());
  batch.outputs.push_back(image->output);
  converted.push_back(std::move(*image));
  return {};
}
}  // namespace

std::expected<ConverterBatch, std::string> PrepareMenuImages(
    const std::filesystem::path& root, const RunStart& start,
    Content::ConverterVersion converter, bool force,
    std::vector<ConvertedImage>& converted, ImageConversionReport& report) {
  auto batch =
      StartBatch(start.previous, converter.name, converter.version, force);
  for (const auto* spec : {&Content::kMainMenuImage, &Content::kAreaMapImage,
                           &Content::kGameOverImage}) {
    if (spec->converter.name != converter.name) continue;
    auto planned =
        PrepareImage(root, start, *spec, force, batch, converted, report);
    if (!planned) return std::unexpected(planned.error());
  }
  return batch;
}

std::expected<ConvertedImage, std::string> ConvertMenuBackground(
    const SourceFile& source) {
  if (source.path == Content::kAreaMapImage.source) {
    return ConvertMapBackground(source);
  }
  constexpr auto& kMain = Content::kMainMenuImage;
  constexpr std::size_t kWord = sizeof(std::uint32_t);
  constexpr auto kPaletteBytes =
      Content::PaletteCapacity(kMain.depth) * kColorBytes;
  constexpr auto kPixels = kMain.width * kMain.height;
  const std::span<const std::byte> data(source.bytes);
  if (source.path != kMain.source || data.size() <= kPaletteBytes ||
      data.size() % kWord != 0) {
    return std::unexpected(std::format(
        "{}: expected MENUBG palette and whole run words", source.path));
  }
  Content::ImageDocument document;
  auto& image = document.image;
  image.depth = kMain.depth;
  image.width = kMain.width;
  image.height = kMain.height;
  ReadPalettes(image, data.first(kPaletteBytes));
  image.indices.reserve(kPixels);
  for (std::size_t at = kPaletteBytes; at < data.size();) {
    const auto zeros = Halfword(data, at) * kWord;
    const auto copies = Halfword(data, at + kColorBytes) * kWord;
    if (zeros + copies == 0 ||
        zeros + copies > kPixels - image.indices.size()) {
      return std::unexpected(std::format(
          "{}: invalid menu image run at byte {}", source.path, at));
    }
    at += kWord;
    if (copies > data.size() - at) {
      return std::unexpected(std::format(
          "{}: truncated menu image run at byte {}", source.path, at));
    }
    image.indices.resize(image.indices.size() + zeros, 0);
    for (const auto value : data.subspan(at, copies)) {
      image.indices.push_back(std::to_integer<std::uint8_t>(value));
    }
    at += copies;
  }
  if (image.indices.size() != kPixels) {
    return std::unexpected(
        std::format("{}: incomplete menu background", source.path));
  }
  document.provenance.note =
      "Menu background: 256 palette words, then zero and literal runs of four "
      "pixels.";
  return EncodeMenuImage(kMain, source, std::move(document));
}

std::expected<ConvertedImage, std::string> ConvertMapBackground(
    const SourceFile& source) {
  constexpr auto& kMap = Content::kAreaMapImage;
  constexpr auto kPaletteBytes =
      Content::PaletteCapacity(kMap.depth) * kColorBytes;
  constexpr auto kPixels = kMap.width * kMap.height;
  if (source.path != kMap.source ||
      source.bytes.size() != kPaletteBytes + kPixels) {
    return std::unexpected(std::format(
        "{}: expected a 256-color palette and 320x240 indices", kMap.source));
  }
  Content::ImageDocument document;
  auto& image = document.image;
  image.depth = kMap.depth;
  image.width = kMap.width;
  image.height = kMap.height;
  const std::span<const std::byte> data(source.bytes);
  ReadPalettes(image, data.first(kPaletteBytes));
  image.indices.reserve(kPixels);
  for (auto value : data.subspan(kPaletteBytes)) {
    image.indices.push_back(std::to_integer<std::uint8_t>(value));
  }
  document.provenance.note =
      "Area map: one 256-color palette followed by row-major 8-bit pixels.";
  return EncodeMenuImage(kMap, source, std::move(document));
}

std::expected<ConvertedImage, std::string> ConvertGameOverImage(
    const SourceFile& source, const SourceFile& menu) {
  constexpr auto& kChoices = Content::kGameOverImage;
  constexpr auto kPaletteBytes = Content::PaletteCapacity(kChoices.depth) *
                                 kChoices.palettes * kColorBytes;
  constexpr auto kPixels = kChoices.width * kChoices.height;
  if (source.path != kChoices.source || source.bytes.size() != kPixels / 2) {
    return std::unexpected(
        "MENU/GAMEOVER.BIN: expected 96x128 four-bit indices");
  }
  if (menu.path != Content::kGameOverPaletteSource ||
      menu.bytes.size() < kChoicePaletteOffset + kPaletteBytes) {
    return std::unexpected(
        "MENU/MENU7.PRG: missing Game Over choice palettes at 0x8130");
  }
  Content::ImageDocument document;
  auto& image = document.image;
  image.depth = kChoices.depth;
  image.width = kChoices.width;
  image.height = kChoices.height;
  ReadPalettes(
      image,
      std::span(menu.bytes).subspan(kChoicePaletteOffset, kPaletteBytes));
  image.indices.reserve(kPixels);
  for (const auto pixel : source.bytes) {
    const auto byte = std::to_integer<std::uint8_t>(pixel);
    image.indices.push_back(byte & kNibbleMask);
    image.indices.push_back(byte >> kNibbleBits);
  }
  document.provenance.dependencies.push_back(
      {.source = menu.path,
       .source_sha256 = HashOf(menu),
       .role = "Game Over text palettes at 0x8130: Continue, Title, common "
               "highlight and glow endpoint."});
  document.provenance.note =
      "Four 96x32 panels: Continue, Title, Continue highlight, Title "
      "highlight.";
  return EncodeMenuImage(kChoices, source, std::move(document));
}
}  // namespace VS::Extract
