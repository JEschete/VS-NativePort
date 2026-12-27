#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "Content/NativeText.hpp"

namespace VS::Content {
// Files::StepSaveSearch reads one accessing message per memory card slot.
// The two indented choices belong to card elements, independently of the
// native file picker's text.save.choice.* buttons.
inline constexpr auto kCardTextIds = std::to_array<std::string_view>({
    "text.save.screen.save",
    "text.save.screen.save-description",
    "text.save.screen.load",
    "text.save.screen.load-description",
    "text.save.screen.slot-1",
    "text.save.screen.slot-2",
    "text.save.screen.select-slot",
    "text.save.screen.checking",
    "text.save.screen.insert-error",
    "text.save.screen.empty-card",
    "text.save.screen.save-failed",
    "text.save.screen.load-failed",
    "text.save.screen.select-file",
    "text.save.screen.file-corrupt-description",
    "text.save.screen.saving",
    "text.save.screen.loading",
    "text.save.screen.saved",
    "text.save.screen.loaded",
    "text.save.screen.in-use",
    "text.save.screen.empty",
    "text.save.screen.new",
    "text.save.screen.removed",
    "text.save.screen.accessing-slot-1",
    "text.save.screen.accessing-slot-2",
    "text.save.screen.container-warn",
    "text.save.screen.format-prompt",
    "text.save.screen.yes-option",
    "text.save.screen.no-option",
    "text.save.screen.formatting",
    "text.save.screen.formatted",
    "text.save.screen.format-failed",
    "text.save.screen.format-cancelled",
    "text.save.screen.old-data",
    "text.save.screen.overwrite-prompt",
    "text.save.screen.no-data",
    "text.save.screen.card-full",
    "text.save.screen.yes-indent",
    "text.save.screen.no-indent",
    "text.save.screen.container-warn-data-loss",
    "text.save.screen.save-prompt",
    "text.save.screen.save-disabled",

    // Files::DrawSlotSummary indexes by save location, starting at corrupt
    // location zero. The first 35 named locations follow OriginalSavePoints.
    "text.save.screen.location.corrupt",
    "text.save.screen.location.workers-breakroom",
    "text.save.screen.location.wine-guild-hall",
    "text.save.screen.location.blackmarket-of-wines",
    "text.save.screen.location.hall-of-sworn-revenge",
    "text.save.screen.location.the-withered-spring",
    "text.save.screen.location.workshop-work-of-art",
    "text.save.screen.location.advent-ground",
    "text.save.screen.location.rue-vermillion",
    "text.save.screen.location.workshop-magic-hammer",
    "text.save.screen.location.the-crossing",
    "text.save.screen.location.the-dark-tunnel",
    "text.save.screen.location.rue-bouquet",
    "text.save.screen.location.the-sunless-way",
    "text.save.screen.location.the-faerie-circle",
    "text.save.screen.location.forest-river",
    "text.save.screen.location.the-wood-gate",
    "text.save.screen.location.valdiman-gates",
    "text.save.screen.location.the-warriors-rest",
    "text.save.screen.location.wkshop-keanes-crafts",
    "text.save.screen.location.sinners-corner",
    "text.save.screen.location.the-crumbling-market",
    "text.save.screen.location.treaty-room",
    "text.save.screen.location.bandits-hollow",
    "text.save.screen.location.the-ore-road",
    "text.save.screen.location.the-auction-block",
    "text.save.screen.location.way-down",
    "text.save.screen.location.rue-lejour",
    "text.save.screen.location.kesch-bridge",
    "text.save.screen.location.workshop-metal-works",
    "text.save.screen.location.wkshop-junction-point",
    "text.save.screen.location.the-dark-coast",
    "text.save.screen.location.plateia-lumitar",
    "text.save.screen.location.sin-and-punishment",
    "text.save.screen.location.the-atrium",
    "text.save.screen.location.workshop-godhands",
    "text.save.screen.placeholder.location-36",
    "text.save.screen.placeholder.location-37",
    "text.save.screen.placeholder.location-38",
    "text.save.screen.placeholder.location-39",
    "text.save.screen.placeholder.location-40",
    "text.save.screen.placeholder.location-41",
    "text.save.screen.placeholder.location-42",
    "text.save.screen.placeholder.location-43",
    "text.save.screen.placeholder.location-44",
    "text.save.screen.placeholder.location-45",
    "text.save.screen.placeholder.location-46",
    "text.save.screen.placeholder.location-47",
    "text.save.screen.location.game-clear",
    "text.save.screen.placeholder.location-49",
    "text.save.screen.placeholder.location-50",
    "text.save.screen.placeholder.location-51",
    "text.save.screen.placeholder.location-52",
    "text.save.screen.placeholder.location-53",
    "text.save.screen.placeholder.location-54",
    "text.save.screen.placeholder.location-55",
    "text.save.screen.placeholder.location-56",
    "text.save.screen.placeholder.location-57",
    "text.save.screen.placeholder.location-58",
    "text.save.screen.placeholder.location-59",
    "text.save.screen.placeholder.location-60",
    "text.save.screen.placeholder.location-61",
    "text.save.screen.placeholder.location-62",
    "text.save.screen.placeholder.location-63",

    // Container locations form their own sequence, beginning at zero.
    "text.save.screen.container.wine-guild-hall",
    "text.save.screen.container.hall-of-sworn-revenge",
    "text.save.screen.container.advent-ground",
    "text.save.screen.container.forest-river",
    "text.save.screen.container.the-dark-coast",
    "text.save.screen.container.sin-and-punishment",
    "text.save.screen.container.workshop-work-of-art",
    "text.save.screen.container.workshop-magic-hammer",
    "text.save.screen.container.wkshop-keanes-crafts",
    "text.save.screen.container.workshop-metal-works",
    "text.save.screen.container.wkshop-junction-point",
    "text.save.screen.container.workshop-godhands",
    "text.save.screen.placeholder.container-12",
    "text.save.screen.placeholder.container-13",
    "text.save.screen.placeholder.container-14",
    "text.save.screen.placeholder.container-15",
    "text.save.screen.placeholder.container-16",
    "text.save.screen.placeholder.container-17",
    "text.save.screen.placeholder.container-18",
    "text.save.screen.placeholder.container-19",
    "text.save.screen.placeholder.container-20",
    "text.save.screen.placeholder.container-21",
    "text.save.screen.placeholder.container-22",
    "text.save.screen.placeholder.container-23",
    "text.save.screen.placeholder.container-24",
    "text.save.screen.placeholder.container-25",
    "text.save.screen.placeholder.container-26",
    "text.save.screen.placeholder.container-27",
    "text.save.screen.placeholder.container-28",
    "text.save.screen.placeholder.container-29",
    "text.save.screen.placeholder.container-30",
    "text.save.screen.placeholder.container-31",
});

struct CardMessage {
  NativeText text;
  bool confirm = false;
  bool operator==(const CardMessage&) const = default;
};
using CardMessages = std::array<CardMessage, kCardTextIds.size()>;

// The card renderer draws the animated continuation glyph at the end of
// these prompts. It is presentation, not a literal character in a translation.
[[nodiscard]] constexpr bool CardWaitsForConfirmation(std::string_view id) {
  return id == "text.save.screen.insert-error" ||
         id == "text.save.screen.empty-card" ||
         id == "text.save.screen.save-failed" ||
         id == "text.save.screen.load-failed" ||
         id == "text.save.screen.file-corrupt-description" ||
         id == "text.save.screen.removed" ||
         id == "text.save.screen.format-failed" ||
         id == "text.save.screen.format-cancelled" ||
         id == "text.save.screen.no-data" || id == "text.save.screen.card-full";
}

[[nodiscard]] std::expected<CardMessages, std::string> ResolveCardMessages(
    const NativeTextCatalog& catalog);
}  // namespace VS::Content
