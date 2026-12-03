// The ending-art-png and ending-illust-png converters
// (EndingArtConversion.hpp).
#include "Extract/EndingArtConversion.hpp"

#include <algorithm>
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
#include "Content/EndingArt.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Content/TimFile.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/TimImage.hpp"

namespace VS::Extract {
namespace {
using Content::ConversionOutput;
using Content::DataStore;
using Content::EndingArtIdentity;
using Content::ImageDocument;

constexpr std::string_view kRawForm = "raw";

std::vector<const EndingArtIdentity*> IdentitiesOf(std::string_view source) {
  std::vector<const EndingArtIdentity*> identities;
  for (const EndingArtIdentity& identity : Content::EndingArtImages()) {
    if (identity.source == source) identities.push_back(&identity);
  }
  return identities;
}

bool IsIllustrationFile(std::string_view path) {
  return path.starts_with(Content::kEndingIllustrationPrefix) &&
         path.ends_with(Content::kEndingIllustrationExtension);
}

std::string_view ConverterOf(const EndingArtIdentity& identity) {
  return identity.source == Content::kEndingArtSource
             ? Content::kEndingArtConverterName
             : Content::kEndingIllustrationConverterName;
}

ConversionOutput OutputOf(const EndingArtIdentity& identity,
                          std::string sha256) {
  return {.id = identity.id,
          .source = identity.source,
          .source_sha256 = std::move(sha256),
          .converter = std::string(ConverterOf(identity)),
          .files = {},
          .dependencies = {},
          .unreferenced = false,
          .note = {},
          .alias_of = {}};
}

// The TIM bytes an image converts from and the provenance it records.
struct TimSource {
  std::vector<std::byte> bytes;
  std::size_t offset = 0;
  std::string note;
};

// ENDING.PRG's TIM at the registry's offset, exactly as many bytes as its
// header says.
std::expected<TimSource, std::string> EmbeddedTim(
    const SourceFile& source, const EndingArtIdentity& identity) {
  const std::span<const std::byte> bytes(source.bytes);
  if (identity.offset >= bytes.size()) {
    return std::unexpected(std::format("{}: {} starts at byte {} of {}",
                                       source.path, identity.id,
                                       identity.offset, bytes.size()));
  }
  auto decoded = Content::DecodeTim(bytes.subspan(identity.offset));
  if (!decoded) {
    return std::unexpected(std::format("{}: {} at byte {}: {}", source.path,
                                       identity.id, identity.offset,
                                       decoded.error().message));
  }
  const auto tim = bytes.subspan(identity.offset, decoded->bytes);
  return TimSource{.bytes = {tim.begin(), tim.end()},
                   .offset = identity.offset,
                   .note = {}};
}

// An ILLUST file decoded; only zero bytes may follow its end code.
std::expected<TimSource, std::string> IllustrationTim(
    const SourceFile& source, const EndingArtIdentity& identity) {
  auto decoded = Content::DecodeEndingIllustration(source.bytes);
  if (!decoded) {
    return std::unexpected(std::format("{}: {}: decode refused: {}",
                                       source.path, identity.id,
                                       decoded.error()));
  }
  const auto trailing = std::span(source.bytes).subspan(decoded->consumed);
  if (std::ranges::any_of(trailing,
                          [](std::byte value) { return value != std::byte{}; })) {
    return std::unexpected(std::format(
        "{}: {}: non-zero bytes follow the end code at byte {}", source.path,
        identity.id, decoded->consumed));
  }
  return TimSource{
      .bytes = std::move(decoded->bytes),
      .offset = 0,
      .note = std::format(
          "Decoded with the ILLUST codec from {} of {} bytes; {} zero bytes "
          "follow the end code.",
          decoded->consumed, source.bytes.size(), trailing.size())};
}

// One staff-roll image: its TIM must be the whole of `tim.bytes`, carry the
// registry's origin and depth, and rebuild from its files byte for byte.
std::expected<ConvertedImage, std::string> ConvertArt(
    const SourceFile& source, const std::string& sha256,
    const EndingArtIdentity& identity, TimSource tim) {
  auto decoded = Content::DecodeTim(tim.bytes);
  if (!decoded) {
    return std::unexpected(std::format("{}: {}: {}", source.path, identity.id,
                                       decoded.error().message));
  }
  if (decoded->bytes != tim.bytes.size()) {
    return std::unexpected(std::format(
        "{}: {}: its TIM ends at byte {} of {}", source.path, identity.id,
        decoded->bytes, tim.bytes.size()));
  }
  const Content::TimOrigin origin = Content::OriginOf(decoded->tim);
  if (origin != identity.origin) {
    return std::unexpected(std::format(
        "{}: {}: its TIM header disagrees with the staff roll's placement",
        source.path, identity.id));
  }
  auto image = ImageFromTim(decoded->tim, identity.depth);
  if (!image) {
    return std::unexpected(
        std::format("{}: {}: {}", source.path, identity.id, image.error()));
  }
  const ImageDocument document{.id = identity.id,
                               .image = std::move(*image),
                               .material = std::nullopt,
                               .unreferenced = false,
                               .provenance = {.source = source.path,
                                              .source_sha256 = sha256,
                                              .offset = tim.offset,
                                              .tim = origin,
                                              .texture_page = std::nullopt,
                                              .preview_palette = std::nullopt,
                                              .dependencies = {},
                                              .note = std::move(tim.note)}};
  auto files = EncodeImageFiles(document, identity.stem);
  if (!files) {
    return std::unexpected(std::format("{}: {}", source.path, files.error()));
  }
  if (auto named = NameImageSidecar(*files, identity.display_name); !named) {
    return std::unexpected(named.error());
  }
  auto converted =
      DecodeConvertedFiles(document, identity.stem, *files, source);
  if (!converted) return std::unexpected(converted.error());
  auto rebuilt_tim = Content::TimFromImage(converted->image, origin);
  auto rebuilt = rebuilt_tim ? Content::EncodeTim(*rebuilt_tim)
                             : std::unexpected(rebuilt_tim.error());
  if (!rebuilt) {
    return std::unexpected(
        std::format("{}: {}: {}", source.path, identity.id, rebuilt.error()));
  }
  if (*rebuilt != tim.bytes) {
    return std::unexpected(
        std::format("{}: {}: the converted image does not rebuild its TIM",
                    source.path, identity.id));
  }
  return ListConvertedImage(
      OutputOf(identity, sha256),
      {.directory = std::string(Content::kEndingArtDirectory),
       .stem = identity.stem},
      std::move(*files));
}

}  // namespace

std::vector<ConversionOutput> EndingArtOutputsOf(const SourceFile& source) {
  const auto identities = IdentitiesOf(source.path);
  if (identities.empty()) return {};
  const std::string sha256 = HashOf(source);
  std::vector<ConversionOutput> outputs;
  for (const EndingArtIdentity* identity : identities) {
    outputs.push_back(OutputOf(*identity, sha256));
  }
  return outputs;
}

std::expected<std::vector<ConvertedImage>, std::string> ConvertEndingArtFile(
    const SourceFile& source) {
  const auto identities = IdentitiesOf(source.path);
  if (identities.empty()) {
    return std::unexpected(
        std::format("{}: the staff roll names no image of this file",
                    source.path));
  }
  const std::string sha256 = HashOf(source);
  std::vector<ConvertedImage> images;
  for (const EndingArtIdentity* identity : identities) {
    auto tim = source.path == Content::kEndingArtSource
                   ? EmbeddedTim(source, *identity)
                   : IllustrationTim(source, *identity);
    if (!tim) return std::unexpected(tim.error());
    auto image = ConvertArt(source, sha256, *identity, std::move(*tim));
    if (!image) return std::unexpected(image.error());
    images.push_back(std::move(*image));
  }
  return images;
}

std::expected<std::vector<SourceFile>, std::string> PlanEndingArtConversions(
    std::span<const DataStore::Entry> entries, const SourceReader& read,
    bool illustrations) {
  std::vector<SourceFile> sources;
  for (const DataStore::Entry& entry : entries) {
    const bool wanted = illustrations ? IsIllustrationFile(entry.path)
                                      : entry.path == Content::kEndingArtSource;
    if (!wanted) continue;
    if (Content::EndingArtCount(entry.path) == 0) {
      return std::unexpected(std::format(
          "{}: the staff roll names no image of this file", entry.path));
    }
    if (entry.form != kRawForm) {
      return std::unexpected(
          std::format("{}: a staff-roll image source must be listed raw, not {}",
                      entry.path, entry.form));
    }
    auto source = read(entry.path);
    if (!source) return std::unexpected(source.error());
    sources.push_back(std::move(*source));
  }
  return sources;
}

}  // namespace VS::Extract
