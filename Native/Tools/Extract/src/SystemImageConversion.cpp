#include "Extract/SystemImageConversion.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/SystemImages.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
namespace {
using enum Content::SystemImage;
using Bytes = std::span<const std::byte>;
using Content::SystemImage;
using Content::SystemImageSpec;

constexpr std::size_t kLoadingHeader = 0x39950;
constexpr std::size_t kLoadingPixels = kLoadingHeader + 4;
constexpr std::size_t kSystemBytes = 186736;
constexpr std::array<std::uint32_t, 8> kSections{
    32, 28712, 59440, 59476, 67676, 75876, 108652, 109168,
};
constexpr std::size_t kRectBytes = 8;
constexpr std::size_t kSizeBytes = 4;
constexpr std::size_t kPaletteEntries = 16;
constexpr std::size_t kFontPageBytes = 0x7000;
constexpr std::size_t kFontPaletteBytes = 16 * kPaletteEntries * 2;
constexpr std::size_t kPrimary = kSections[7];
constexpr std::size_t kSecondary = kPrimary + kFontPageBytes;
constexpr std::size_t kDebug = kSecondary + kFontPageBytes;
constexpr std::size_t kInterfaceColors = kSections[2] + kSizeBytes;
constexpr std::size_t kEffectColors = kSections[6] + kSizeBytes;
constexpr unsigned kIndexBits = 4;
constexpr unsigned kIndexMask = 15;

template <typename T, std::size_t N>
bool HeaderMatches(Bytes bytes, std::size_t offset,
                   const std::array<T, N>& header) {
  static_assert(std::endian::native == std::endian::little);
  const auto expected = std::as_bytes(std::span(header));
  return offset <= bytes.size() && expected.size() <= bytes.size() - offset &&
         std::ranges::equal(bytes.subspan(offset, expected.size()), expected);
}

// This importer owns the original layout, not sector padding or a relocated
// variant. Validate the directory and placements before taking any subspan.
std::expected<void, std::string> CheckSource(const SourceFile& source) {
  const Bytes bytes(source.bytes);
  using Size = std::array<std::uint16_t, 2>;
  using Rect = std::array<std::uint16_t, 4>;
  if (source.path == Content::kLoadingArtSource) {
    if (!HeaderMatches(bytes, kLoadingHeader, Size{126, 20}) ||
        bytes.size() < kLoadingPixels + 126 * 20 * 2) {
      return std::unexpected(
          "SLUS_010.40: missing or invalid Now Loading image");
    }
    return {};
  }
  if (source.path != Content::kSystemArtSource ||
      bytes.size() != kSystemBytes || !HeaderMatches(bytes, 0, kSections)) {
    return std::unexpected(source.path +
                           ": invalid SYSTEM.DAT size or section directory");
  }
  if (!HeaderMatches(bytes, kSections[0], Rect{768, 0, 64, 224}) ||
      !HeaderMatches(bytes, kSections[1], Rect{448, 256, 64, 240}) ||
      !HeaderMatches(bytes, kSections[2], Size{128, 1}) ||
      !HeaderMatches(bytes, kSections[3], Rect{32, 256, 32, 128}) ||
      !HeaderMatches(bytes, kSections[4], Rect{160, 256, 32, 128}) ||
      !HeaderMatches(bytes, kSections[5], Rect{512, 256, 64, 256}) ||
      !HeaderMatches(bytes, kSections[6], Size{256, 1})) {
    return std::unexpected(
        "SYSTEM.DAT: unexpected image placement or palette size");
  }
  return {};
}

struct Plane {
  std::size_t offset;
  std::size_t preview_offset = 0;
  std::optional<Content::PreviewPalette> preview{};
};

std::optional<Plane> PlaneOf(SystemImage role) {
  switch (role) {
    case kHud:
      return Plane{kSections[0] + kRectBytes,
                   kSecondary - kFontPaletteBytes +
                       Content::kCompactFontPaletteRow * kPaletteEntries * 2,
                   Content::SystemImagePreview(role)};
    case kMenu:
      return Plane{kSections[1] + kRectBytes,
                   kDebug - kFontPaletteBytes +
                       Content::kSystemMenuPaletteRow * kPaletteEntries * 2,
                   Content::SystemImagePreview(role)};
    case kInterfacePalette:
      return Plane{.offset = kInterfaceColors};
    case kLeftGrid:
    case kRightGrid:
      return Plane{kSections[role == kLeftGrid ? 3 : 4] + kRectBytes,
                   kInterfaceColors, Content::SystemImagePreview(role)};
    case kEffects:
      return Plane{kSections[5] + kRectBytes, kEffectColors,
                   Content::SystemImagePreview(role)};
    case kEffectPalette:
      return Plane{.offset = kEffectColors};
    case kPrimaryFont:
      return Plane{.offset = kPrimary};
    case kSecondaryFont:
      return Plane{.offset = kSecondary};
    case kDebugFont:
      return Plane{.offset = kDebug};
    case kLoading:
      return Plane{.offset = kLoadingPixels};
  }
  return std::nullopt;
}

std::vector<std::uint16_t> Words(Bytes bytes) {
  static_assert(std::endian::native == std::endian::little);
  std::vector<std::uint16_t> words(bytes.size() / sizeof(std::uint16_t));
  std::memcpy(words.data(), bytes.data(), bytes.size());
  return words;
}

Content::NativeImage DecodePlane(const SystemImageSpec& spec,
                                 const Plane& plane, Bytes bytes) {
  Content::NativeImage image;
  image.depth = spec.depth;
  image.width = spec.width;
  image.height = spec.height;
  const auto pixels = std::size_t{spec.width} * spec.height;
  if (spec.depth == Content::ImageDepth::kDirect16) {
    image.texels = Words(bytes.subspan(plane.offset, pixels * 2));
    return image;
  }
  image.indices.reserve(pixels);
  for (const auto pair : bytes.subspan(plane.offset, pixels / 2)) {
    const auto value = std::to_integer<std::uint8_t>(pair);
    image.indices.push_back(value & kIndexMask);
    image.indices.push_back(value >> kIndexBits);
  }
  std::size_t start =
      plane.preview ? plane.preview_offset : plane.offset + pixels / 2;
  for (std::size_t row = 0; row < spec.palettes; ++row) {
    image.palettes.push_back(Words(bytes.subspan(start, kPaletteEntries * 2)));
    start += kPaletteEntries * 2;
  }
  return image;
}

std::expected<ConvertedImage, std::string> EncodePlane(
    const SourceFile& source, const std::string& hash,
    const SystemImageSpec& spec) {
  const auto plane = PlaneOf(spec.role);
  const auto bytes = std::size_t{spec.width} * spec.height * 2 /
                     Content::PixelsPerHalfword(spec.depth);
  const auto palette_bytes = std::size_t{spec.palettes} * kPaletteEntries * 2;
  if (!plane || plane->offset > source.bytes.size() ||
      bytes > source.bytes.size() - plane->offset) {
    return std::unexpected(std::format("{}: missing image plane", spec.id));
  }
  const auto palette =
      plane->preview ? plane->preview_offset : plane->offset + bytes;
  if (palette > source.bytes.size() ||
      palette_bytes > source.bytes.size() - palette) {
    return std::unexpected(std::format("{}: missing palette", spec.id));
  }
  Content::ImageDocument document;
  document.id = spec.id;
  document.image = DecodePlane(spec, *plane, source.bytes);
  document.provenance.source = source.path;
  document.provenance.source_sha256 = hash;
  document.provenance.offset = plane->offset;
  document.provenance.preview_palette = plane->preview;
  if (spec.role == kInterfacePalette) {
    document.provenance.note =
        "The 128-color transfer includes 112 words overlapping the next "
        "section. "
        "This palette and the left grid are independent after import.";
  } else if (spec.role == kLoading) {
    document.material = Content::kLoadingMaterial;
    document.provenance.note = "Direct display image; size header at 0x39950.";
  }
  auto named =
      EncodeNamedImageFiles(document, spec.stem, spec.display_name, source);
  if (!named) return std::unexpected(named.error());
  const auto& decoded = named->decoded.image;
  auto words = Content::PackedWords(decoded);
  if (!plane->preview && Content::IsIndexed(spec.depth)) {
    const auto palettes = Content::PaletteWords(decoded);
    words.insert(words.end(), palettes.begin(), palettes.end());
  }
  const auto raw = std::as_bytes(std::span(words));
  if (!std::ranges::equal(
          raw, Bytes(source.bytes).subspan(plane->offset, raw.size()))) {
    return std::unexpected(
        std::format("{}: image round trip differs from source", spec.id));
  }
  Content::ConversionOutput output;
  output.id = spec.id;
  output.converter = Content::kSystemImageConverter.name;
  output.source = source.path;
  output.source_sha256 = hash;
  return ListConvertedImage(
      std::move(output),
      {.directory = spec.role == kLoading ? "textures/ui" : "textures/system",
       .stem = std::string(spec.stem)},
      std::move(named->files));
}
}  // namespace

std::expected<ConverterBatch, std::string> PrepareSystemImages(
    const std::filesystem::path& root, const RunStart& start, bool force,
    std::vector<ConvertedImage>& converted, ImageConversionReport& report) {
  const auto converter = Content::kSystemImageConverter;
  auto batch =
      StartBatch(start.previous, converter.name, converter.version, force);
  for (const auto path :
       {Content::kSystemArtSource, Content::kLoadingArtSource}) {
    const auto specs = Content::SystemImageSpecs(path);
    const auto entry = std::ranges::find(start.entries, path,
                                         &Content::DataStore::Entry::path);
    if (entry == start.entries.end()) {
      for (const auto& spec : specs) {
        if (start.previous.Find(spec.id)) {
          return std::unexpected(
              std::format("{}: missing source for {}", path, spec.id));
        }
      }
      continue;
    }
    if (entry->form != "raw")
      return std::unexpected(entry->path + ": expected raw data");
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    if (auto check = CheckSource(*source); !check) {
      return std::unexpected(check.error());
    }
    const auto hash = HashOf(*source);
    for (const auto& spec : specs) {
      if (const auto* old = start.previous.Find(spec.id); old && !force) {
        if (!batch.reuse || old->source_sha256 != hash) {
          return std::unexpected(
              std::format("{}: source or converter changed; preserve edits "
                          "before using --force",
                          spec.id));
        }
        auto kept = Content::LoadSystemImage(root, start.previous, spec);
        if (!kept) return std::unexpected(kept.error());
        batch.outputs.push_back(*old);
        ++report.unchanged;
        continue;
      }
      auto image = EncodePlane(*source, hash, spec);
      if (!image) return std::unexpected(image.error());
      auto owned =
          CheckAuthoringOwnership(start.previous, root, image->output, force);
      if (!owned) return std::unexpected(owned.error());
      batch.outputs.push_back(image->output);
      converted.push_back(std::move(*image));
    }
  }
  return batch;
}
}  // namespace VS::Extract
