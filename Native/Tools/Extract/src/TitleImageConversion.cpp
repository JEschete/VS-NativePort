// The title-png converter (TitleImageConversion.hpp).
#include "Extract/TitleImageConversion.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TitleImages.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"

namespace VS::Extract {
namespace {
using Content::ConversionOutput;
using Content::DataStore;
using Content::ImageDocument;
using Content::ImageFile;
using Content::TitleImageIdentity;
using Content::TitleImageLayout;
using Content::TitleImagePart;

constexpr std::string_view kRawForm = "raw";
constexpr std::size_t kHalfwordBytes = 2;

ConversionOutput OutputOf(const TitleImageIdentity& identity,
                          std::string sha256) {
  return {.id = std::string(identity.id),
          .source = std::string(Content::kTitleImageSource),
          .source_sha256 = std::move(sha256),
          .converter = std::string(Content::kTitleImageConverterName),
          .files = {},
          .dependencies = {},
          .unreferenced = false,
          .note = {},
          .alias_of = {}};
}

// Gives the image's sidecar the registry's name.
std::expected<void, std::string> NameSidecar(std::vector<ImageFile>& files,
                                             std::string_view display_name) {
  for (ImageFile& file : files) {
    if (!file.name.ends_with(Content::kImageSidecarSuffix)) continue;
    auto json = Content::ParseJsonText(file.bytes, file.name);
    if (!json) return std::unexpected(json.error());
    (*json)[Content::kDisplayName] = std::string(display_name);
    const auto text = Content::FormatJsonText(*json) + "\n";
    const auto bytes = std::as_bytes(std::span(text));
    file.bytes.assign(bytes.begin(), bytes.end());
  }
  return {};
}

// The halfwords the module holds where `identity`'s source is (the decoded
// run for the background images).
std::vector<std::uint16_t> SourceWords(const TitleImageIdentity& identity,
                                       const SourceFile& source,
                                       std::span<const std::uint16_t> decoded) {
  const std::size_t count = Content::TitleImageSourceHalfwords(identity);
  if (identity.layout == TitleImageLayout::kEncodedDirect) {
    const auto words = decoded.subspan(identity.decoded_start, count);
    return {words.begin(), words.end()};
  }
  std::vector<std::uint16_t> words(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t at = identity.offset + (index * kHalfwordBytes);
    words[index] = static_cast<std::uint16_t>(
        std::to_integer<unsigned>(source.bytes[at]) |
        (std::to_integer<unsigned>(source.bytes[at + 1]) << 8U));
  }
  return words;
}

std::string NoteOf(const TitleImageIdentity& identity) {
  if (identity.layout == TitleImageLayout::kEncodedDirect) {
    return std::format(
        "run-length encoded with the title background ({} words at {:#x}); "
        "{}",
        Content::kTitleBackgroundEncodedWords, identity.offset,
        identity.placement);
  }
  return std::string(identity.placement);
}

std::expected<ConvertedImage, std::string> ConvertTitleImage(
    const SourceFile& source, const std::string& sha256,
    const TitleImageIdentity& identity,
    std::span<const std::uint16_t> decoded) {
  auto image = Content::TitleImageFromModule(identity, source.bytes);
  if (!image) {
    return std::unexpected(std::format("{}: {}", source.path, image.error()));
  }
  std::optional<Content::PreviewPalette> preview;
  if (identity.layout == TitleImageLayout::kPixelsOnly) {
    preview = Content::PreviewPalette{.image = std::string(identity.preview_image),
                                      .row = identity.preview_row,
                                      .entry = 0};
  }
  const ImageDocument document{.id = std::string(identity.id),
                               .image = std::move(*image),
                               .material = std::nullopt,
                               .unreferenced = false,
                               .provenance = {.source = source.path,
                                              .source_sha256 = sha256,
                                              .offset = identity.offset,
                                              .tim = std::nullopt,
                                              .texture_page = std::nullopt,
                                              .preview_palette = preview,
                                              .dependencies = {},
                                              .note = NoteOf(identity)}};
  auto files = EncodeImageFiles(document, identity.stem);
  if (!files) {
    return std::unexpected(std::format("{}: {}", source.path, files.error()));
  }
  if (auto named = NameSidecar(*files, identity.display_name); !named) {
    return std::unexpected(named.error());
  }
  auto converted = DecodeConvertedFiles(document, identity.stem, *files, source);
  if (!converted) return std::unexpected(converted.error());
  if (Content::TitleImageWords(identity, converted->image,
                               TitleImagePart::kModule) !=
      SourceWords(identity, source, decoded)) {
    return std::unexpected(
        std::format("{}: {} does not give back the module's halfwords",
                    source.path, identity.id));
  }
  return ListConvertedImage(
      OutputOf(identity, sha256),
      {.directory = std::string(Content::kTitleImageDirectory),
       .stem = std::string(identity.stem)},
      std::move(*files));
}

}  // namespace

std::vector<ConversionOutput> TitleImageOutputsOf(const SourceFile& source) {
  if (source.path != Content::kTitleImageSource) return {};
  const std::string sha256 = HashOf(source);
  std::vector<ConversionOutput> outputs;
  for (const TitleImageIdentity& identity : Content::TitleImages()) {
    outputs.push_back(OutputOf(identity, sha256));
  }
  return outputs;
}

std::expected<std::vector<ConvertedImage>, std::string> ConvertTitleImages(
    const SourceFile& source) {
  if (source.path != Content::kTitleImageSource) {
    return std::unexpected(
        std::format("{}: the title images name no image of this file",
                    source.path));
  }
  auto decoded = Content::DecodeTitleBackgroundOf(source.bytes);
  if (!decoded) {
    return std::unexpected(std::format("{}: {}", source.path, decoded.error()));
  }
  const std::string sha256 = HashOf(source);
  std::vector<ConvertedImage> images;
  for (const TitleImageIdentity& identity : Content::TitleImages()) {
    auto image = ConvertTitleImage(source, sha256, identity, *decoded);
    if (!image) return std::unexpected(image.error());
    images.push_back(std::move(*image));
  }
  return images;
}

std::expected<std::optional<SourceFile>, std::string> PlanTitleImageConversion(
    std::span<const DataStore::Entry> entries, const SourceReader& read) {
  for (const DataStore::Entry& entry : entries) {
    if (entry.path != Content::kTitleImageSource) continue;
    if (entry.form != kRawForm) {
      return std::unexpected(std::format(
          "{}: the title module must be listed raw, not {}", entry.path,
          entry.form));
    }
    auto source = read(entry.path);
    if (!source) return std::unexpected(source.error());
    return std::optional<SourceFile>(std::move(*source));
  }
  return std::optional<SourceFile>();
}

}  // namespace VS::Extract
