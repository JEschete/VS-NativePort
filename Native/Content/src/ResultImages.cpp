#include "Content/ResultImages.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace VS::Content {
namespace {

constexpr std::string_view kAtlasSource = "SMALL/END.DIS";

struct AtlasPageName {
  std::string_view stem;
  std::string_view display_name;
};
constexpr std::array<AtlasPageName, kResultsAtlasPageCount> kAtlasPages{{
    {"labels", "Results labels and digits"},
    {"rank-titles-1", "Riskbreaker rank title words 1"},
    {"rank-titles-2", "Riskbreaker rank title words 2"},
}};

std::vector<ResultsImageIdentity> Build() {
  std::vector<ResultsImageIdentity> images;
  for (std::size_t page = 0; page < kAtlasPages.size(); ++page) {
    const AtlasPageName& name = kAtlasPages.at(page);
    images.push_back({.source = std::string(kAtlasSource),
                      .tim = page,
                      .tims = kAtlasPages.size(),
                      .id = std::format("image.results.{}", name.stem),
                      .stem = std::string(name.stem),
                      .display_name = std::string(name.display_name)});
  }
  for (std::size_t rank = 0; rank < kResultsRankScreenCount; ++rank) {
    const std::string stem = std::format("rank-screen-{:02}", rank);
    images.push_back(
        {.source = std::format("SMALL/ENDSCR{:02}.DIS", rank),
         .tim = 0,
         .tims = 1,
         .id = std::format("image.results.{}", stem),
         .stem = stem,
         .display_name = std::format("Results background of rank {}", rank)});
  }
  return images;
}

const std::vector<ResultsImageIdentity>& All() {
  static const std::vector<ResultsImageIdentity> images = Build();
  return images;
}

}  // namespace

std::span<const ResultsImageIdentity> ResultsImages() { return All(); }

std::size_t ResultsImageCount(std::string_view source) {
  const auto found =
      std::ranges::find(All(), source, &ResultsImageIdentity::source);
  return found == All().end() ? 0 : found->tims;
}

const ResultsImageIdentity* ResultsImageById(std::string_view id) {
  const auto found = std::ranges::find(All(), id, &ResultsImageIdentity::id);
  return found == All().end() ? nullptr : &*found;
}

std::span<const ResultsImageIdentity> ResultsAtlasPages() {
  return std::span(All()).first(kResultsAtlasPageCount);
}

const ResultsImageIdentity* ResultsRankScreen(std::size_t rank) {
  return rank < kResultsRankScreenCount
             ? &All().at(kResultsAtlasPageCount + rank)
             : nullptr;
}

}  // namespace VS::Content
