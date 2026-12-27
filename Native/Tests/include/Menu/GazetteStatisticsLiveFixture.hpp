#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "Menu/GazetteTimesLiveFixture.hpp"
#include "Menu/Score/GazetteRows.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/GazetteStatisticsLive.hpp"

namespace gazette_statistics_live_tests {
namespace shared = gazette_times_live_tests;

using shared::SnapshotBorrowedInputs;

// The shared fixture owns the MENU9 program state (score, progress, rows and
// animations), fonts and frame. Pin advances for the alignment controls.
class StatisticsFixture : public shared::Fixture {
 public:
  VS::Content::VariableFontAdvances widths{};
  VS::Render::ScopedLiveVariableFont variable{widths};
  StatisticsFixture() { widths.fill(6); }
  ~StatisticsFixture() = default;
  StatisticsFixture(const StatisticsFixture&) = delete;
  StatisticsFixture& operator=(const StatisticsFixture&) = delete;
};
}  // namespace gazette_statistics_live_tests
