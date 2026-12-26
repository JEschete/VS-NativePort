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

inline auto AdditionalOwners() {
  return std::array{shared::BytesOf(VS::Menu::Score::titleText),
                    shared::BytesOf(VS::Menu::Score::titleDescriptions),
                    shared::BytesOf(VS::Menu::Score::statHeaders),
                    shared::BytesOf(VS::Menu::Score::statDescriptions)};
}

inline std::vector<std::byte> SnapshotBorrowedInputs() {
  auto result = shared::SnapshotBorrowedInputs();
  for (const auto owner : AdditionalOwners()) {
    result.insert(result.end(), owner.begin(), owner.end());
  }
  return result;
}

class SavedAdditionalInputs {
 public:
  SavedAdditionalInputs() {
    for (const auto owner : AdditionalOwners()) {
      backups_.emplace_back(owner.begin(), owner.end());
    }
  }
  ~SavedAdditionalInputs() {
    const auto owners = AdditionalOwners();
    for (std::size_t index = 0; index < owners.size(); ++index) {
      std::ranges::copy(backups_[index], owners[index].begin());
    }
  }
  SavedAdditionalInputs(const SavedAdditionalInputs&) = delete;
  SavedAdditionalInputs& operator=(const SavedAdditionalInputs&) = delete;

 private:
  std::vector<std::vector<std::byte>> backups_;
};

inline void ReloadAdditionalTables() {
  constexpr std::size_t kAdditionalTables = 4;
  const auto image = shared::ReadImage(R"(Native\data\disc\MENU\MENU9.PRG)");
  const auto entries = VS::Content::ModuleDataEntries();
  const auto owners = AdditionalOwners();
  for (const auto owner : std::span(owners).first(kAdditionalTables)) {
    const auto found =
        std::ranges::find(entries, static_cast<void*>(owner.data()),
                          &VS::Content::ModuleDataEntry::target);
    if (found == entries.end() || found->module == nullptr ||
        std::string_view(found->module) != shared::kGazetteModule ||
        found->capacity != owner.size() || found->size > owner.size() ||
        !VS::Content::CopyModuleDataEntry(*found, image)) {
      throw std::runtime_error(
          "Gazette statistics original table owner/import mismatch");
    }
  }
}

// The shared fixture owns the MENU9 program state (score, progress, rows and
// animations), fonts and frame. Only the statistics tables are added.
class StatisticsFixture : public shared::Fixture {
 private:
  SavedAdditionalInputs saved_;

 public:
  VS::Content::VariableFontAdvances widths{};
  VS::Render::ScopedLiveVariableFont variable{widths};
  StatisticsFixture() {
    ReloadAdditionalTables();
    widths.fill(6);
  }
  ~StatisticsFixture() = default;
  StatisticsFixture(const StatisticsFixture&) = delete;
  StatisticsFixture& operator=(const StatisticsFixture&) = delete;
};
}  // namespace gazette_statistics_live_tests
