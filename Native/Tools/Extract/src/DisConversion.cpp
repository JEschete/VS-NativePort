// The dis-png converter (DisConversion.hpp).
#include "Extract/DisConversion.hpp"

#include <cstddef>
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
#include "Content/ResultImages.hpp"
#include "Content/TimFile.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/TimImage.hpp"

namespace VS::Extract {
namespace {
using Content::ConversionOutput;
using Content::DataStore;
using Content::ImageDepth;
using Content::ImageDocument;
using Content::ImageFile;
using Content::ResultsImageIdentity;
using Content::TimFile;
using Content::TimPixelMode;

constexpr std::string_view kRawForm = "raw";

// One TIM of a DIS file and the byte it starts at.
struct DisTim {
  TimFile tim;
  std::size_t offset = 0;
};

std::vector<const ResultsImageIdentity*> IdentitiesOf(std::string_view source) {
  std::vector<const ResultsImageIdentity*> identities;
  for (const ResultsImageIdentity& identity : Content::ResultsImages()) {
    if (identity.source == source) identities.push_back(&identity);
  }
  return identities;
}

ConversionOutput OutputOf(const ResultsImageIdentity& identity,
                          std::string sha256) {
  return {.id = identity.id,
          .source = identity.source,
          .source_sha256 = std::move(sha256),
          .converter = std::string(Content::kResultsImageConverterName),
          .files = {},
          .dependencies = {},
          .unreferenced = false,
          .note = {},
          .alias_of = {}};
}

// Every TIM of `source`, which must be exactly `count` TIMs back to back.
std::expected<std::vector<DisTim>, std::string> SplitTims(
    const SourceFile& source, std::size_t count) {
  const std::span<const std::byte> bytes(source.bytes);
  std::vector<DisTim> tims;
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    if (tims.size() == count) {
      return std::unexpected(std::format("{}: its {} TIMs end at byte {} of {}",
                                         source.path, count, offset,
                                         bytes.size()));
    }
    auto decoded = Content::DecodeTim(bytes.subspan(offset));
    if (!decoded) {
      return std::unexpected(std::format("{}: TIM {} at byte {}: {}",
                                         source.path, tims.size(), offset,
                                         decoded.error().message));
    }
    tims.push_back({.tim = std::move(decoded->tim), .offset = offset});
    offset += decoded->bytes;
  }
  if (tims.size() != count) {
    return std::unexpected(
        std::format("{}: it holds {} TIMs; the results images name {}",
                    source.path, tims.size(), count));
  }
  return tims;
}

std::expected<ImageDepth, std::string> DepthOf(const TimFile& tim) {
  switch (tim.Mode()) {
    case TimPixelMode::kIndexed4:
      return ImageDepth::kIndexed4;
    case TimPixelMode::kIndexed8:
      return ImageDepth::kIndexed8;
    case TimPixelMode::kDirect15:
      return ImageDepth::kDirect16;
    case TimPixelMode::kDirect24:
      break;
  }
  return std::unexpected("24-bit TIMs have no native image depth");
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

// The image of one TIM; appends the TIM its files rebuild to `rebuilt`.
std::expected<ConvertedImage, std::string> ConvertDisTim(
    const SourceFile& source, const std::string& sha256,
    const ResultsImageIdentity& identity, const DisTim& tim,
    std::vector<std::byte>& rebuilt) {
  auto depth = DepthOf(tim.tim);
  auto image =
      depth ? ImageFromTim(tim.tim, *depth) : std::unexpected(depth.error());
  if (!image) {
    return std::unexpected(std::format("{}: TIM {}: {}", source.path,
                                       identity.tim, image.error()));
  }
  const ImageDocument document{.id = identity.id,
                               .image = std::move(*image),
                               .material = std::nullopt,
                               .unreferenced = false,
                               .provenance = {.source = source.path,
                                              .source_sha256 = sha256,
                                              .offset = tim.offset,
                                              .tim = Content::OriginOf(tim.tim),
                                              .texture_page = std::nullopt,
                                              .preview_palette = std::nullopt,
                                              .dependencies = {},
                                              .note = {}}};
  auto files = EncodeImageFiles(document, identity.stem);
  if (!files) {
    return std::unexpected(std::format("{}: {}", source.path, files.error()));
  }
  if (auto named = NameSidecar(*files, identity.display_name); !named) {
    return std::unexpected(named.error());
  }
  auto decoded = DecodeConvertedFiles(document, identity.stem, *files, source);
  if (!decoded) return std::unexpected(decoded.error());
  if (!decoded->provenance.tim) {
    return std::unexpected(
        std::format("{}: TIM {}: the converted files lost its TIM origin",
                    source.path, identity.tim));
  }
  auto rebuilt_tim =
      Content::TimFromImage(decoded->image, *decoded->provenance.tim);
  auto bytes = rebuilt_tim ? Content::EncodeTim(*rebuilt_tim)
                           : std::unexpected(rebuilt_tim.error());
  if (!bytes) {
    return std::unexpected(std::format("{}: TIM {}: {}", source.path,
                                       identity.tim, bytes.error()));
  }
  rebuilt.insert(rebuilt.end(), bytes->begin(), bytes->end());
  return ListConvertedImage(
      OutputOf(identity, sha256),
      {.directory = std::string(Content::kResultsImageDirectory),
       .stem = identity.stem},
      std::move(*files));
}

}  // namespace

std::vector<ConversionOutput> DisOutputsOf(const SourceFile& source) {
  const auto identities = IdentitiesOf(source.path);
  if (identities.empty()) return {};
  const std::string sha256 = HashOf(source);
  std::vector<ConversionOutput> outputs;
  for (const ResultsImageIdentity* identity : identities) {
    outputs.push_back(OutputOf(*identity, sha256));
  }
  return outputs;
}

std::expected<std::vector<ConvertedImage>, std::string> ConvertDisFile(
    const SourceFile& source) {
  const auto identities = IdentitiesOf(source.path);
  if (identities.empty()) {
    return std::unexpected(std::format(
        "{}: the results images name no TIM of this file", source.path));
  }
  auto tims = SplitTims(source, identities.size());
  if (!tims) return std::unexpected(tims.error());
  const std::string sha256 = HashOf(source);
  std::vector<std::byte> rebuilt;
  std::vector<ConvertedImage> images;
  for (std::size_t index = 0; index < identities.size(); ++index) {
    auto image = ConvertDisTim(source, sha256, *identities[index],
                               (*tims)[index], rebuilt);
    if (!image) return std::unexpected(image.error());
    images.push_back(std::move(*image));
  }
  if (rebuilt != source.bytes) {
    return std::unexpected(
        std::format("{}: the converted images do not rebuild the source file",
                    source.path));
  }
  return images;
}

std::expected<std::vector<SourceFile>, std::string> PlanDisConversions(
    std::span<const DataStore::Entry> entries, const SourceReader& read) {
  std::vector<SourceFile> sources;
  for (const DataStore::Entry& entry : entries) {
    if (!entry.path.starts_with(Content::kResultsSourcePrefix) ||
        !entry.path.ends_with(Content::kResultsSourceExtension)) {
      continue;
    }
    if (Content::ResultsImageCount(entry.path) == 0) {
      return std::unexpected(std::format(
          "{}: the results images name no TIM of this file", entry.path));
    }
    if (entry.form != kRawForm) {
      return std::unexpected(
          std::format("{}: a results DIS file must be listed raw, not {}",
                      entry.path, entry.form));
    }
    auto source = read(entry.path);
    if (!source) return std::unexpected(source.error());
    sources.push_back(std::move(*source));
  }
  return sources;
}

}  // namespace VS::Extract
