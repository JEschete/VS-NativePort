#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeImage.hpp"

// The staff roll's images (ENDING.PRG, #62, #498; ASSET_PIPELINE.md §6.4.2).
// Twelve TIMs sit back to back inside ENDING.PRG's data (the credits font,
// the parchment background, the copyright line, an undrawn Japanese end
// caption, the title logo, the "Fin." caption, the Phantom Pain title and
// the first five illustrations); the ending-art-png converter cuts them out at
// the offsets below. The other eleven illustrations are the compressed
// ENDING/ILLUST06-16.BIN files, which the ending-illust-png converter decodes
// with the original codec. Every image becomes one native image under
// textures\ending, and the staff roll loads them by id. The registry fixes each
// image's VRAM placement, as the original TIM headers did; the converters
// refuse a source whose header disagrees. The staff roll uses the origins
// to map its draw records to image-local coordinates and palette bindings.
namespace VS::Content {

inline constexpr std::string_view kEndingArtConverterName = "ending-art-png";
inline constexpr std::uint32_t kEndingArtConverterVersion = 2;
inline constexpr std::string_view kEndingIllustrationConverterName{
    "ending-illust-png",
};
inline constexpr std::uint32_t kEndingIllustrationConverterVersion = 2;
inline constexpr std::string_view kEndingArtSource = "ENDING/ENDING.PRG";
inline constexpr std::string_view kEndingIllustrationPrefix = "ENDING/ILLUST";
inline constexpr std::string_view kEndingIllustrationExtension = ".BIN";
inline constexpr std::string_view kEndingArtDirectory = "textures/ending";
// The TIMs inside ENDING.PRG, the illustrations they include, and every
// illustration the staff roll shows.
inline constexpr std::size_t kEndingEmbeddedArtCount = 12;
inline constexpr std::size_t kEndingEmbeddedIllustrationCount = 5;
inline constexpr std::size_t kEndingIllustrationCount = 16;
inline constexpr std::size_t kEndingArtCount{
    kEndingEmbeddedArtCount + kEndingIllustrationCount -
        kEndingEmbeddedIllustrationCount,
};
// A decoded illustration is a whole 8-bit 320x224 TIM with its CLUT.
inline constexpr std::size_t kEndingIllustrationBytes = 72224;

struct EndingArtIdentity {
  std::string source;      // ENDING/ENDING.PRG or ENDING/ILLUSTnn.BIN
  std::size_t offset = 0;  // the TIM's first byte in ENDING.PRG; 0 otherwise
  std::string id;          // e.g. image.ending.armored-giant
  std::string stem;        // under kEndingArtDirectory
  std::string display_name;
  ImageDepth depth = ImageDepth::kIndexed4;
  // The TIM's id and flag words and its VRAM rectangles (CLUT and image).
  TimOrigin origin;
};

// Every staff-roll image in upload order: ENDING.PRG's twelve TIMs in the
// order the staff roll uploads them, then ILLUST06-16.BIN.
[[nodiscard]] std::span<const EndingArtIdentity> EndingArtImages();
// Null when no staff-roll image has `id`.
[[nodiscard]] const EndingArtIdentity* EndingArtById(std::string_view id);
// Illustration `index` (0-15; ILLUST06.BIN is 5); null past the last.
[[nodiscard]] const EndingArtIdentity* EndingIllustration(std::size_t index);
// The images `source` holds: 12 for ENDING.PRG, 1 for an illustration file,
// else 0.
[[nodiscard]] std::size_t EndingArtCount(std::string_view source);
// Empty when the image fits both upload rectangles.
[[nodiscard]] std::string EndingImageRefusal(const EndingArtIdentity& art,
                                             const NativeImage& image);

// An illustration file decoded: the TIM bytes and the input bytes the codec
// read, up to and including the end code.
struct DecodedIllustration {
  std::vector<std::byte> bytes;
  std::size_t consumed = 0;
};

// The illustration codec, every read and write bounded by the input and
// `capacity` output bytes. Each opcode byte is one of: bit 7 set, a
// back-reference of ((op >> 4) & 7) + 3 bytes from ((op & 0xF) << 8) + next + 1
// bytes back, repeated once for each 0x7C after it; 0x7F, the end; 0x7D n b,
// n + 1 copies of b; 0x7E n a b, n + 1 copies of a b; any other op, the op + 1
// literal bytes after it. The error names the reason and both cursors.
[[nodiscard]] std::expected<DecodedIllustration, std::string>
DecodeEndingIllustration(std::span<const std::byte> input,
                         std::size_t capacity = kEndingIllustrationBytes);

}  // namespace VS::Content
