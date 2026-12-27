#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// Only a completed round has a numeric output. The no-clear label is a
// catalog role, not a string copied into the numeric buffer.
struct ClearTimeResult {
  std::size_t bytes = 0;
  std::string_view label;
};
ClearTimeResult FormatLiveFastestClearTime(std::span<char> destination,
                                           std::int32_t round_index,
                                           std::int32_t completion_minutes);
void CreateLiveTimeTrialRows();
void LeaveLiveTimeTrialMenu();
void RenderLiveTimeTrialRecords(std::int32_t presentation_step);
// The records on a screen's framework context; the registered entries run them
// on the session's.
void LeaveOwnedTimeTrialMenu(Framework::Context& framework);
void RenderOwnedTimeTrialRecords(Framework::Context& framework,
                                 std::int32_t presentation_step);

[[nodiscard]] std::uint64_t LiveTimeTrialRefusals() noexcept;
}  // namespace VS::Menu::Score
