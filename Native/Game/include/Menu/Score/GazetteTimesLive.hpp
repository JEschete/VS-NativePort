#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// The statistics caller must pass the actual remaining output span, not an
// unbounded pointer. Returns the bytes written including the terminator.
std::size_t FormatLiveFastestClearTime(std::span<char> destination,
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
