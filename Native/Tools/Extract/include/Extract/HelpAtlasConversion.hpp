#pragma once

#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Content/DataStore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageConversion.hpp"

namespace VS::Extract {

struct HelpAtlasSource {
  SourceFile assets;
  SourceFile page;
};

// Plans the paired HELPnn.HF1/HF0 sources listed by files.tsv.
[[nodiscard]] std::expected<std::vector<HelpAtlasSource>, std::string>
PlanHelpAtlasConversions(std::span<const Content::DataStore::Entry> entries,
                         const SourceReader& read);

// Converts the source-depth atlas and every palette variant referenced by the
// paired HF0 page. Empty, unreferenced placeholders produce no image output.
[[nodiscard]] std::expected<std::vector<ConvertedImage>, std::string>
ConvertHelpAtlas(const HelpAtlasSource& source);

}  // namespace VS::Extract
