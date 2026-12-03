#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// The images of the clear results screen (ENDING.PRG, #62), converted from
// SMALL\END.DIS and SMALL\ENDSCR00-15.DIS by the dis-png converter
// (ASSET_PIPELINE.md §6.4). Each of these DIS files is a run of TIMs with no
// bytes between or after them, and each TIM becomes one native image under
// textures\results. END.DIS holds the three atlas pages the screen's regions
// draw: the labels and digits, then two pages of the words the Riskbreaker
// rank titles are made of. ENDSCR<r>.DIS holds the background of rank r.
// The other DIS files keep other layouts and stay with #211.
namespace VS::Content {

inline constexpr std::string_view kResultsImageConverterName = "dis-png";
inline constexpr std::uint32_t kResultsImageConverterVersion = 1;
// Every disc file SMALL/END*.DIS is a results source.
inline constexpr std::string_view kResultsSourcePrefix = "SMALL/END";
inline constexpr std::string_view kResultsSourceExtension = ".DIS";
inline constexpr std::string_view kResultsImageDirectory = "textures/results";
inline constexpr std::size_t kResultsAtlasPageCount = 3;
inline constexpr std::size_t kResultsRankScreenCount = 16;

struct ResultsImageIdentity {
  std::string source;    // the disc path, e.g. SMALL/END.DIS
  std::size_t tim = 0;   // the TIM's position in its source
  std::size_t tims = 0;  // the TIMs its source holds
  std::string id;        // e.g. image.results.labels
  std::string stem;      // under kResultsImageDirectory
  std::string display_name;
};

// Every results image, by source path, then TIM.
[[nodiscard]] std::span<const ResultsImageIdentity> ResultsImages();
// The TIMs `source` holds; 0 when it is not a results source.
[[nodiscard]] std::size_t ResultsImageCount(std::string_view source);
// Null when no results image has `id`.
[[nodiscard]] const ResultsImageIdentity* ResultsImageById(std::string_view id);
// The kResultsAtlasPageCount atlas pages, in page order.
[[nodiscard]] std::span<const ResultsImageIdentity> ResultsAtlasPages();
// The background of rank `rank`; null from kResultsRankScreenCount on.
[[nodiscard]] const ResultsImageIdentity* ResultsRankScreen(std::size_t rank);

}  // namespace VS::Content
