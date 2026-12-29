#pragma once

#include <cstdint>

#include "Render/InterfaceArt.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
struct GazetteSprite;
[[nodiscard]] bool SubmitGazetteSprite(Render::OverlayLayer layer,
                                       const GazetteSprite& sprite);
void CreateLiveTitleRows();
void RenderLiveTitles(std::int32_t presentation_step);
void DrawLiveTitleNumber(std::int32_t x, std::int32_t y, std::int32_t number,
                         std::int32_t dimmed);
void CreateLiveStatisticRows();
void RenderLiveStatistics(std::int32_t presentation_step);
// The pages on a screen's framework context; the registered entries run them
// on the session's.
void RenderOwnedTitles(Framework::Context& framework,
                       std::int32_t presentation_step);
void RenderOwnedStatistics(Framework::Context& framework,
                           std::int32_t presentation_step);

[[nodiscard]] std::uint64_t LiveGazetteStatisticsRefusals() noexcept;
}  // namespace VS::Menu::Score
