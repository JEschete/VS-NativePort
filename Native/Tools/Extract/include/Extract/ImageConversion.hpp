#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeImage.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/TimImage.hpp"

// The tim-png, fbc-palette-png, fbt-texture-png and gim-composition converters
// (ASSET_PIPELINE.md §6.4, #208, #209, #215, #214): standalone TIMs, effect
// FBC CLUTs, effect FBT texture pages and GIM atlas/composition files become
// native images under textures\, recorded in manifest.json. A background
// TIM's header is not authoritative (it declares 16 bits with a CLUT); its
// layout (BG\<name>.FAR) fixes the depth its tiles draw it at, and is recorded
// as a dependency. The same run converts the TIMs of every configured DIS
// file (dis-png, DisConversion.hpp) and the staff roll's images in ENDING.PRG
// and the ILLUST files (ending-art-png and ending-illust-png,
// EndingArtConversion.hpp). TIMs inside other files (zones, programs) belong
// to their containers' converters, which share DecodeTim.
namespace VS::Extract {
namespace Content = VS::Content;

inline constexpr std::string_view kTimConverterName = "tim-png";
inline constexpr std::uint32_t kTimConverterVersion = 2;
inline constexpr std::string_view kFbcPaletteConverterName = "fbc-palette-png";
inline constexpr std::uint32_t kFbcPaletteConverterVersion = 1;

// Where an image lives under the data root. Known background images use
// verified artwork slugs; other imports retain their existing stems.
struct ImageLocation {
  std::string directory;  // '/'-separated, e.g. textures/bg
  std::string stem;       // e.g. castle-silhouette

  bool operator==(const ImageLocation&) const = default;
};

// image.<directories>.<stem>, lowercase; a file in the disc's root directory
// is image.root.<stem> (DBGFNT.TIM -> image.root.dbgfnt).
// The four backgrounds use the shared semantic BackgroundAssets registry.
[[nodiscard]] std::expected<std::string, std::string> ImageIdForDiscPath(
    std::string_view disc_path);
// textures/<directories> (or textures/root) and the stem.
[[nodiscard]] std::expected<ImageLocation, std::string>
ImageLocationForDiscPath(std::string_view disc_path);
// An FBC's palette image: its image id with ".palette"
// (EFFECT/E001_1.FBC -> image.effect.e001_1.palette).
[[nodiscard]] std::expected<std::string, std::string> FbcPaletteIdForDiscPath(
    std::string_view disc_path);

// The depth a background layout's tiles draw their texture at. Every drawn
// tile must give the same depth; the error names the tile.
[[nodiscard]] std::expected<Content::ImageDepth, std::string>
BackgroundLayoutDepth(std::span<const std::byte> layout);

struct TimConversion {
  SourceFile tim;
  std::optional<SourceFile> layout;  // fixes the depth when present
  std::optional<Content::ImageMaterial> material;
  bool unreferenced = false;
  std::string note;
};

struct ConvertedImage {
  Content::ConversionOutput output;
  ImageLocation location;
  std::vector<Content::ImageFile> files;
};

// The document `files` decode to, which must be `document`; errors name
// `source`.
[[nodiscard]] std::expected<Content::ImageDocument, std::string>
DecodeConvertedFiles(const Content::ImageDocument& document,
                     std::string_view stem,
                     const std::vector<Content::ImageFile>& files,
                     const SourceFile& source);

// `output` listing each of `files` under `location`'s directory.
[[nodiscard]] ConvertedImage ListConvertedImage(
    Content::ConversionOutput output, ImageLocation location,
    std::vector<Content::ImageFile> files);

// `document`'s files named `stem`, their sidecar given the registry's
// `display_name`, and the document those files decode back to
// (DecodeConvertedFiles); errors name `source`.
struct NamedImageFiles {
  std::vector<Content::ImageFile> files;
  Content::ImageDocument decoded;
};
[[nodiscard]] std::expected<NamedImageFiles, std::string> EncodeNamedImageFiles(
    const Content::ImageDocument& document, std::string_view stem,
    std::string_view display_name, const SourceFile& source);

// The image files of one TIM and its manifest entry. The TIM must decode
// strictly with no bytes after it, and the result must rebuild the exact
// source bytes.
[[nodiscard]] std::expected<ConvertedImage, std::string> ConvertTim(
    const TimConversion& conversion);

// Converts one raw FBC file: 256 little-endian 16-bit colour words per row.
[[nodiscard]] std::expected<ConvertedImage, std::string> ConvertFbcPalette(
    const SourceFile& source);

[[nodiscard]] std::expected<ConvertedImage, std::string> ConvertMenuBackground(
    const SourceFile& source);

struct ImageConversionReport {
  std::size_t converted = 0;
  std::size_t unchanged = 0;  // sources, dependencies and versions match
  std::size_t aliased = 0;    // copies recorded as aliases of another output
  std::size_t removed = 0;    // files no current output lists
};

[[nodiscard]] std::expected<ImageConversionReport, std::string>
ConvertDiscMenuImages(const std::filesystem::path& root, bool force);

// Move owned v1 artwork, font bindings and credits holds together without
// decoding the original programs over authored pixels or metrics.
[[nodiscard]] std::expected<void, std::string> UpgradeUiImageAuthoring(
    const std::filesystem::path& root);
[[nodiscard]] std::expected<void, std::string> CheckUiArtwork(
    std::string_view id, const Content::ImageDocument& image);

// Converts every standalone TIM, effect FBC/FBT, GIM, menu and configured DIS
// file files.tsv lists under `root`, then records them in root\manifest.json.
// An output whose source, dependencies and converter version are unchanged
// and whose files exist is kept as it is (so edits to it survive) unless
// `force`. Every image converts before anything is written; the manifest is
// written after the images, and files no output lists any more are removed
// last.
[[nodiscard]] std::expected<ImageConversionReport, std::string>
ConvertDiscImages(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
