#pragma once

#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"

// The ending-art-png and ending-illust-png converters (ASSET_PIPELINE.md
// §6.4.2, #62, #498): the staff roll's images (Content/EndingArt.hpp) become
// native images under textures\ending. ending-art-png cuts ENDING.PRG's twelve
// TIMs out at the registry's offsets; ending-illust-png decodes each
// ENDING/ILLUST06-16.BIN file with the illustration codec into one TIM. Every
// TIM must carry the registry's id, flags and VRAM rectangles, and its image
// must rebuild the TIM's bytes exactly.
namespace VS::Extract {

// The manifest entries of `source`'s images without their files, in registry
// order; none when the registry names no image of `source`.
[[nodiscard]] std::vector<Content::ConversionOutput> EndingArtOutputsOf(
    const SourceFile& source);

// The image files of every staff-roll image of `source` (ENDING.PRG or an
// ILLUST file) and their manifest entries, in registry order.
[[nodiscard]] std::expected<std::vector<ConvertedImage>, std::string>
ConvertEndingArtFile(const SourceFile& source);

// The staff-roll sources `entries` lists, read with `read`: ENDING.PRG (when
// `illustrations` is false) or every ILLUST file (when true). Each must be
// listed raw, and a listed ILLUST file the registry does not name is refused.
[[nodiscard]] std::expected<std::vector<SourceFile>, std::string>
PlanEndingArtConversions(std::span<const Content::DataStore::Entry> entries,
                         const SourceReader& read, bool illustrations);

}  // namespace VS::Extract
