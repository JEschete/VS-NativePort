#pragma once

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"

// The title-png converter (ASSET_PIPELINE.md §6.4.3, #62, #498): the images
// of TITLE\TITLE.PRG (Content/TitleImages.hpp) become native images under
// textures\title with the ids and names the registry gives them. Each image
// records the byte its source starts at and the VRAM rectangles the title
// uploads it to, and its files must give back the module's halfwords (the
// decoded run for the background and the menu strip).
namespace VS::Extract {

// The manifest entries of `source`'s images without their files, in module
// order; none when `source` is not the title module.
[[nodiscard]] std::vector<Content::ConversionOutput> TitleImageOutputsOf(
    const SourceFile& source);

// The image files of every title image and their manifest entries.
[[nodiscard]] std::expected<std::vector<ConvertedImage>, std::string>
ConvertTitleImages(const SourceFile& source);

// The title module when `entries` lists it, read with `read`; nothing when
// it is not listed. It must be listed raw.
[[nodiscard]] std::expected<std::optional<SourceFile>, std::string>
PlanTitleImageConversion(std::span<const Content::DataStore::Entry> entries,
                         const SourceReader& read);

}  // namespace VS::Extract
