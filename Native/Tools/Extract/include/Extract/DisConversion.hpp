#pragma once

#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"

// The dis-png converter (ASSET_PIPELINE.md §6.4, #62): the clear results
// screen's DIS files (Content/ResultImages.hpp) become native images under
// textures\results, one per TIM, with the ids and names the registry gives
// them. A file must hold exactly the TIMs the registry names, back to back
// with nothing after them, and its images must rebuild every source byte.
// The other DIS files hold other layouts and stay raw (#211).
namespace VS::Extract {

// The manifest entries of `source`'s images without their files, in TIM
// order; none when `source` is not a results DIS file.
[[nodiscard]] std::vector<Content::ConversionOutput> DisOutputsOf(
    const SourceFile& source);

// The image files of every TIM of one results DIS file and their manifest
// entries, in TIM order.
[[nodiscard]] std::expected<std::vector<ConvertedImage>, std::string>
ConvertDisFile(const SourceFile& source);

// Every results DIS file `entries` lists, read with `read`. Each must be
// listed raw, and a listed SMALL/END*.DIS file the registry does not name is
// refused, since the content store requires a dis-png output for it.
[[nodiscard]] std::expected<std::vector<SourceFile>, std::string>
PlanDisConversions(std::span<const Content::DataStore::Entry> entries,
                   const SourceReader& read);

}  // namespace VS::Extract
