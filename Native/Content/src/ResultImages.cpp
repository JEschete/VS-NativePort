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

// The images of the other DIS files, named by what they show and the screen
// that draws them, in source order, then TIM order.
struct NamedImage {
  std::string_view path;
  std::string_view screen;
  std::string_view name;
  std::string_view display_name;
};
constexpr std::array<NamedImage, 9> kOtherImages{{
    {"SMALL/ATTACK.DIS", "time-attack", "start-labels",
     "Time attack start labels, digits and boss names"},
    {"SMALL/ATTACK.DIS", "time-attack", "countdown",
     "Time attack countdown numerals and GO"},
    {"SMALL/ESC.DIS", "cube-puzzle", "quit-taunt", "Cube puzzle quit taunt"},
    {"SMALL/IQ.DIS", "cube-puzzle", "labels",
     "Cube puzzle labels, ratings and digits"},
    {"SMALL/IQ.DIS", "cube-puzzle", "rank-titles",
     "Cube puzzle food-chain rank titles"},
    {"SMALL/RANK.DIS", "game-clear", "labels",
     "Game clear labels, statistics and digits"},
    {"SMALL/RANK.DIS", "game-clear", "rank-titles-1",
     "Game clear Riskbreaker rank titles 1"},
    {"SMALL/RANK.DIS", "game-clear", "rank-titles-2",
     "Game clear Riskbreaker rank titles 2"},
    {"SMALL/TIME.DIS", "time-attack", "result-labels",
     "Time attack result labels and digits"},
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
  for (std::size_t index = 0; index < kOtherImages.size(); ++index) {
    const NamedImage& image = kOtherImages.at(index);
    const auto same_file = [&image](const NamedImage& other) {
      return other.path == image.path;
    };
    images.push_back(
        {.source = std::string(image.path),
         .tim = static_cast<std::size_t>(std::ranges::count_if(
             std::span(kOtherImages).first(index), same_file)),
         .tims = static_cast<std::size_t>(
             std::ranges::count_if(kOtherImages, same_file)),
         .id = std::format("image.{}.{}", image.screen, image.name),
         .stem = std::format("{}-{}", image.screen, image.name),
         .display_name = std::string(image.display_name)});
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
