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

struct AtlasPageName {
  std::string_view stem;
  std::string_view display_name;
};
constexpr std::array<AtlasPageName, kResultsAtlasPageCount> kAtlasPages{{
    {"labels", "Results labels and digits"},
    {"rank-titles-1", "Riskbreaker rank title words 1"},
    {"rank-titles-2", "Riskbreaker rank title words 2"},
}};

struct NumberedSource {
  std::string_view path;
  std::string_view stem;
  std::string_view display_name;
  std::size_t tims;
};
constexpr std::array<NumberedSource, 5> kOtherSources{{
    {"SMALL/ATTACK.DIS", "attack", "Attack", 2},
    {"SMALL/ESC.DIS", "escape", "Escape", 1},
    {"SMALL/IQ.DIS", "iq", "Cube puzzle", 2},
    {"SMALL/RANK.DIS", "rank", "Rank", 3},
    {"SMALL/TIME.DIS", "time", "Time attack", 1},
}};
constexpr std::array<std::string_view, kDisSourceCount> kDisSources{{
    "SMALL/ATTACK.DIS",   "SMALL/END.DIS",      "SMALL/ENDSCR00.DIS",
    "SMALL/ENDSCR01.DIS", "SMALL/ENDSCR02.DIS", "SMALL/ENDSCR03.DIS",
    "SMALL/ENDSCR04.DIS", "SMALL/ENDSCR05.DIS", "SMALL/ENDSCR06.DIS",
    "SMALL/ENDSCR07.DIS", "SMALL/ENDSCR08.DIS", "SMALL/ENDSCR09.DIS",
    "SMALL/ENDSCR10.DIS", "SMALL/ENDSCR11.DIS", "SMALL/ENDSCR12.DIS",
    "SMALL/ENDSCR13.DIS", "SMALL/ENDSCR14.DIS", "SMALL/ENDSCR15.DIS",
    "SMALL/ESC.DIS",      "SMALL/IQ.DIS",       "SMALL/RANK.DIS",
    "SMALL/TIME.DIS",
}};

std::vector<DisImageIdentity> Build() {
  std::vector<DisImageIdentity> images;
  for (std::size_t page = 0; page < kAtlasPages.size(); ++page) {
    const AtlasPageName& name = kAtlasPages.at(page);
    images.push_back({.source = "SMALL/END.DIS",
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
  for (const NumberedSource& source : kOtherSources) {
    for (std::size_t tim = 0; tim < source.tims; ++tim) {
      const std::string index = std::format("{:02}", tim);
      images.push_back(
          {.source = std::string(source.path),
           .tim = tim,
           .tims = source.tims,
           .id = std::format("image.dis.{}.{}", source.stem, index),
           .stem = std::format("{}-{}", source.stem, index),
           .display_name =
               std::format("{} DIS image {}", source.display_name, tim)});
    }
  }
  return images;
}

const std::vector<DisImageIdentity>& All() {
  static const std::vector<DisImageIdentity> images = Build();
  return images;
}

}  // namespace

std::span<const DisImageIdentity> DisImages() { return All(); }

std::size_t DisImageCount(std::string_view source) {
  const auto found =
      std::ranges::find(All(), source, &DisImageIdentity::source);
  return found == All().end() ? 0 : found->tims;
}

const DisImageIdentity* DisImageById(std::string_view id) {
  const auto found = std::ranges::find(All(), id, &DisImageIdentity::id);
  return found == All().end() ? nullptr : &*found;
}

std::span<const std::string_view> DisSources() { return kDisSources; }

std::span<const ResultsImageIdentity> ResultsImages() {
  return std::span(All()).first(kResultsImageCount);
}

const ResultsImageIdentity* ResultsImageById(std::string_view id) {
  const auto results = ResultsImages();
  const auto found = std::ranges::find(results, id, &ResultsImageIdentity::id);
  return found == results.end() ? nullptr : &*found;
}

std::span<const ResultsImageIdentity> ResultsAtlasPages() {
  return ResultsImages().first(kResultsAtlasPageCount);
}

const ResultsImageIdentity* ResultsRankScreen(std::size_t rank) {
  return rank < kResultsRankScreenCount
             ? &All().at(kResultsAtlasPageCount + rank)
             : nullptr;
}

}  // namespace VS::Content
