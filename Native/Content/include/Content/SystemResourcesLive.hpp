#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <expected>
#include <string>

#include "Content/SystemImages.hpp"

namespace VS::Content {

[[nodiscard]] std::expected<BattleImages, std::string>
LoadLiveSystemResources();

}  // namespace VS::Content
