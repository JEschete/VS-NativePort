#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// The native images of every configured SMALL\*.DIS file, imported by
// dis-png (ASSET_PIPELINE.md §6.4, #211). Each TIM has a stable image id and
// becomes a PNG and sidecar under textures\dis. IQ.DIS also carries 64
// challenge records after its two image TIMs. The results-screen helpers below
// expose only END.DIS and ENDSCR00-15.DIS for that existing consumer.
namespace VS::Content {

inline constexpr std::string_view kDisImageConverterName = "dis-png";
inline constexpr std::uint32_t kDisImageConverterVersion = 3;
inline constexpr std::string_view kDisSourcePrefix = "SMALL/";
inline constexpr std::string_view kDisSourceExtension = ".DIS";
inline constexpr std::string_view kDisImageDirectory = "textures/dis";
inline constexpr std::size_t kResultsAtlasPageCount = 3;
inline constexpr std::size_t kResultsRankScreenCount = 16;
inline constexpr std::size_t kResultsImageCount = 19;
inline constexpr std::size_t kDisSourceCount = 22;

struct DisImageIdentity {
  std::string source;    // the disc path, e.g. SMALL/END.DIS
  std::size_t tim = 0;   // the TIM's position in its source
  std::size_t tims = 0;  // the TIMs its source holds
  std::string id;        // a stable image id, e.g. image.results.labels
  std::string stem;      // under kDisImageDirectory
  std::string display_name;
};
using ResultsImageIdentity = DisImageIdentity;

// Every configured DIS image, by source path, then TIM.
[[nodiscard]] std::span<const DisImageIdentity> DisImages();
[[nodiscard]] std::size_t DisImageCount(std::string_view source);
[[nodiscard]] const DisImageIdentity* DisImageById(std::string_view id);
// The source files represented by DisImages, in source order.
[[nodiscard]] std::span<const std::string_view> DisSources();

// The results images, a subset of DisImages, by source path, then TIM.
[[nodiscard]] std::span<const ResultsImageIdentity> ResultsImages();
// Null when no results image has `id`.
[[nodiscard]] const ResultsImageIdentity* ResultsImageById(std::string_view id);
// The kResultsAtlasPageCount atlas pages, in page order.
[[nodiscard]] std::span<const ResultsImageIdentity> ResultsAtlasPages();
// The background of rank `rank`; null from kResultsRankScreenCount on.
[[nodiscard]] const ResultsImageIdentity* ResultsRankScreen(std::size_t rank);

}  // namespace VS::Content
