#include "Content/HelpIllustrations.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace VS::Content {
namespace {
constexpr std::size_t kHelpPageHeaderBytes = 16;
constexpr std::size_t kHelpPageSectionWordBytes = 4;
constexpr std::size_t kHelpIllustrationListCountBytes = 2;
constexpr std::size_t kRecordHalfwords = kHelpIllustrationFixedHalfwords;
constexpr std::size_t kRecordBytes = kRecordHalfwords * sizeof(std::int16_t);
constexpr std::int16_t kFourBitColorCount = 16;
constexpr std::int16_t kEightBitColorCount = 256;
constexpr std::size_t kTileHeight = 16;
constexpr std::size_t kFourBitTileWidth = 16;
constexpr std::size_t kEightBitTileWidth = 8;
// An 8-bit palette's 256 colors span this many 16-color CLUTs.
constexpr std::uint32_t kEightBitPaletteCluts = 256 / 16;
constexpr unsigned kByteBits = 8U;
constexpr unsigned kHalfBits = 16U;

std::uint16_t ReadU16(std::span<const std::byte> bytes, std::size_t offset) {
  const auto low = std::to_integer<std::uint8_t>(bytes[offset]);
  const auto high = std::to_integer<std::uint8_t>(bytes[offset + 1]);
  return static_cast<std::uint16_t>(
      low | (static_cast<std::uint16_t>(high) << kByteBits));
}

std::int16_t ReadI16(std::span<const std::byte> bytes, std::size_t offset) {
  return std::bit_cast<std::int16_t>(ReadU16(bytes, offset));
}

std::uint32_t ReadU32(std::span<const std::byte> bytes, std::size_t offset) {
  const auto low = ReadU16(bytes, offset);
  const auto high = ReadU16(bytes, offset + sizeof(std::uint16_t));
  return static_cast<std::uint32_t>(low) |
         (static_cast<std::uint32_t>(high) << kHalfBits);
}

bool Fits(std::size_t offset, std::size_t size, std::size_t limit) {
  return offset <= limit && size <= limit - offset;
}

std::expected<std::size_t, std::string> IllustrationCellCount(
    std::int16_t width, std::int16_t height, std::int16_t colors) {
  if (width <= 0 || height <= 0) return 0;
  if (colors != kFourBitColorCount && colors != kEightBitColorCount) {
    return std::unexpected(
        std::format("unsupported illustration color count {}", colors));
  }
  const std::size_t tile_width =
      colors == kFourBitColorCount ? kFourBitTileWidth : kEightBitTileWidth;
  const std::size_t columns =
      (static_cast<std::size_t>(width) + tile_width - 1) / tile_width;
  const std::size_t rows =
      (static_cast<std::size_t>(height) + kTileHeight - 1) / kTileHeight;
  if (columns != 0 &&
      rows > std::numeric_limits<std::size_t>::max() / columns) {
    return std::unexpected("illustration tile count overflows");
  }
  return rows * columns;
}

}  // namespace

std::expected<HelpPageArtContext, std::string> DecodeHelpPageArtContext(
    std::span<const std::byte> bytes) {
  if (bytes.size() < kHelpPageHeaderBytes) {
    return std::unexpected("HF0 ends before its 16-byte header");
  }
  const std::uint32_t text_size = ReadU32(bytes, 0);
  const std::uint32_t illustration_size = ReadU32(bytes, 4);
  const std::size_t text_words =
      static_cast<std::size_t>(text_size / kHelpPageSectionWordBytes);
  if (text_words >
      (std::numeric_limits<std::size_t>::max() - kHelpPageHeaderBytes) /
          kHelpPageSectionWordBytes) {
    return std::unexpected("HF0 text section size overflows");
  }
  const std::size_t list_start =
      kHelpPageHeaderBytes + text_words * kHelpPageSectionWordBytes;
  if (!Fits(list_start, illustration_size, bytes.size())) {
    return std::unexpected("HF0 illustration section exceeds the file");
  }
  const std::size_t section_end = list_start + illustration_size;
  if (!Fits(list_start, kHelpIllustrationListCountBytes, section_end)) {
    return std::unexpected("HF0 illustration list has no count");
  }
  const std::int16_t signed_count = ReadI16(bytes, list_start);
  if (signed_count < 0) {
    return std::unexpected(
        std::format("HF0 illustration count {} is negative", signed_count));
  }
  const auto count = static_cast<std::size_t>(signed_count);
  const std::size_t table_bytes =
      kHelpIllustrationListCountBytes + count * sizeof(std::uint16_t);
  if (!Fits(list_start, table_bytes, section_end)) {
    return std::unexpected("HF0 illustration offset table exceeds its section");
  }
  const std::size_t table_end = list_start + table_bytes;

  HelpPageArtContext context{.text_section_bytes = text_size,
                             .illustration_section_bytes = illustration_size,
                             .illustrations = {}};
  context.illustrations.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t offset_entry = list_start +
                                     kHelpIllustrationListCountBytes +
                                     index * sizeof(std::uint16_t);
    const std::size_t record_start =
        list_start + static_cast<std::size_t>(ReadU16(bytes, offset_entry)) *
                         sizeof(std::uint16_t);
    if (record_start < table_end ||
        !Fits(record_start, kRecordBytes, section_end)) {
      return std::unexpected(std::format(
          "HF0 illustration {} has a header outside its section", index));
    }

    HelpIllustrationReference reference;
    reference.record_byte_offset = record_start;
    for (std::size_t field = 0; field < kHelpIllustrationAnimationHalfwords;
         ++field) {
      reference.animation[field] =
          ReadI16(bytes, record_start + field * sizeof(std::int16_t));
    }
    const std::size_t fields_start =
        record_start +
        kHelpIllustrationAnimationHalfwords * sizeof(std::int16_t);
    std::size_t field_at = fields_start;
    const auto next_field = [&] {
      const std::int16_t value = ReadI16(bytes, field_at);
      field_at += sizeof(std::int16_t);
      return value;
    };
    reference.x = next_field();
    reference.y = next_field();
    reference.width = next_field();
    reference.height = next_field();
    reference.declared_tile_count = next_field();
    reference.source_color_count = next_field();
    reference.palette_index = next_field();

    auto cells = IllustrationCellCount(reference.width, reference.height,
                                       reference.source_color_count);
    if (!cells) {
      return std::unexpected(
          std::format("HF0 illustration {}: {}", index, cells.error()));
    }
    if (*cells >
        (section_end - record_start - kRecordBytes) / sizeof(std::uint16_t)) {
      return std::unexpected(std::format(
          "HF0 illustration {} tile list exceeds its section", index));
    }
    reference.tile_indices.reserve(*cells);
    const std::size_t tile_start = record_start + kRecordBytes;
    for (std::size_t tile = 0; tile < *cells; ++tile) {
      reference.tile_indices.push_back(
          ReadU16(bytes, tile_start + tile * sizeof(std::uint16_t)));
    }
    context.illustrations.push_back(std::move(reference));
  }
  return context;
}

std::expected<HelpAsset, std::string> DecodeHelpAsset(
    std::span<const std::byte> bytes) {
  if (bytes.size() < kHelpAssetHeaderBytes) {
    return std::unexpected("HF1 ends before its 8-byte header");
  }
  const std::uint32_t sprite_tile_count = ReadU32(bytes, 0);
  const std::uint32_t clut_count = ReadU32(bytes, sizeof(std::uint32_t));
  if (sprite_tile_count > kHelpSpriteTileLimit) {
    return std::unexpected(
        std::format("HF1 has {} tiles; the manual atlas holds at most {}",
                    sprite_tile_count, kHelpSpriteTileLimit));
  }
  if (clut_count > kHelpClutLimit) {
    return std::unexpected(std::format(
        "HF1 has {} CLUTs; the manual palette grid holds at most {}",
        clut_count, kHelpClutLimit));
  }
  const std::size_t tile_bytes =
      static_cast<std::size_t>(sprite_tile_count) * kHelpSpriteTileBytes;
  const std::size_t clut_bytes =
      static_cast<std::size_t>(clut_count) * kHelpClutBytes;
  if (tile_bytes >
          std::numeric_limits<std::size_t>::max() - kHelpAssetHeaderBytes ||
      clut_bytes > std::numeric_limits<std::size_t>::max() -
                       kHelpAssetHeaderBytes - tile_bytes) {
    return std::unexpected("HF1 section sizes overflow");
  }
  const std::size_t expected_bytes =
      kHelpAssetHeaderBytes + tile_bytes + clut_bytes;
  if (bytes.size() != expected_bytes) {
    return std::unexpected(
        std::format("HF1 has {} bytes; its header requires {}", bytes.size(),
                    expected_bytes));
  }

  HelpAsset asset{.sprite_tile_count = sprite_tile_count,
                  .clut_count = clut_count,
                  .sprite_tile_bytes = {},
                  .clut_words = {}};
  const std::size_t tile_start = kHelpAssetHeaderBytes;
  asset.sprite_tile_bytes.assign(
      bytes.begin() + static_cast<std::ptrdiff_t>(tile_start),
      bytes.begin() + static_cast<std::ptrdiff_t>(tile_start + tile_bytes));
  asset.clut_words.reserve(static_cast<std::size_t>(clut_count) *
                           (kHelpClutBytes / 2));
  const std::size_t clut_start = tile_start + tile_bytes;
  for (std::size_t word = 0;
       word < static_cast<std::size_t>(clut_count) * (kHelpClutBytes / 2);
       ++word) {
    asset.clut_words.push_back(
        ReadU16(bytes, clut_start + word * sizeof(std::uint16_t)));
  }
  return asset;
}

std::expected<void, std::string> ValidateHelpAssetContext(
    const HelpAsset& asset, const HelpPageArtContext& context) {
  if (asset.sprite_tile_bytes.size() !=
      static_cast<std::size_t>(asset.sprite_tile_count) *
          kHelpSpriteTileBytes) {
    return std::unexpected("HF1 tile bytes do not match its tile count");
  }
  if (asset.clut_words.size() !=
      static_cast<std::size_t>(asset.clut_count) * (kHelpClutBytes / 2)) {
    return std::unexpected("HF1 CLUT words do not match its CLUT count");
  }
  if (context.illustrations.empty()) {
    if (asset.sprite_tile_count != 0 || asset.clut_count != 0) {
      return std::unexpected(
          "HF1 contains artwork but paired HF0 has no sprite references");
    }
    return {};
  }

  bool uses_eight_bit = false;
  bool has_tile_references = false;
  for (std::size_t index = 0; index < context.illustrations.size(); ++index) {
    const HelpIllustrationReference& illustration =
        context.illustrations[index];
    if (illustration.tile_indices.empty()) continue;
    has_tile_references = true;
    if (illustration.source_color_count != kFourBitColorCount &&
        illustration.source_color_count != kEightBitColorCount) {
      return std::unexpected(
          std::format("HF0 illustration {} has unsupported color count {}",
                      index, illustration.source_color_count));
    }
    if (illustration.palette_index < 0) {
      return std::unexpected(std::format(
          "HF0 illustration {} has a negative palette index", index));
    }
    const auto palette = static_cast<std::uint32_t>(illustration.palette_index);
    if (illustration.source_color_count == kFourBitColorCount) {
      if (palette >= asset.clut_count) {
        return std::unexpected(
            std::format("HF0 illustration {} references CLUT {}; HF1 has {}",
                        index, palette, asset.clut_count));
      }
    } else {
      uses_eight_bit = true;
      if (palette % kEightBitPaletteCluts != 0 ||
          palette + kEightBitPaletteCluts > asset.clut_count) {
        return std::unexpected(std::format(
            "HF0 illustration {} references an incomplete 8-bit palette at "
            "CLUT {}; HF1 has {}",
            index, palette, asset.clut_count));
      }
    }
    for (const std::uint16_t tile : illustration.tile_indices) {
      if (tile >= asset.sprite_tile_count) {
        return std::unexpected(
            std::format("HF0 illustration {} references tile {}; HF1 has {}",
                        index, tile, asset.sprite_tile_count));
      }
    }
  }
  if (!has_tile_references &&
      (asset.sprite_tile_count != 0 || asset.clut_count != 0)) {
    return std::unexpected(
        "HF1 contains artwork but paired HF0 has no sprite references");
  }
  if (uses_eight_bit && asset.clut_count % kEightBitPaletteCluts != 0) {
    return std::unexpected(
        "HF1 has trailing 4-bit CLUTs outside the 8-bit palette groups");
  }
  return {};
}

}  // namespace VS::Content
