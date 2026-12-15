#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>
#include <string_view>

#include "Render/GimImages.hpp"

// Live binding for the event scripts' GIM images (GimImages.cpp): one set at
// a time, loaded from manifest-backed native content, lent texture pages as
// owner 6 and drawn into the current frame's ordering tables. An unknown
// image, a layer past the third, a missing native composition, a missing
// ordering-table entry or invalid assets are counted and reported; the set's
// phases still advance, so the scripts waiting on it continue.
namespace VS::Render {
// Loads a manifest-backed native composition; nothing happens while a set
// exists.
void QueueLiveGimImage(std::string_view asset_id, int first_page);
// BATTLE.PRG func_800C86AC (5BF94.c:2422): frees a ready set.
void ReleaseLiveGimImages();
// BATTLE.PRG func_800C8778 (5BF94.c:2440): advances the load, then draws the
// enabled layers each frame.
void UpdateLiveGimImages();
// BATTLE.PRG func_800CA9C0 (5BF94.c:3484): discards the set on reset.
void ForgetLiveGimImages();

[[nodiscard]] bool LiveGimImagesPresent();
// BATTLE.PRG func_800B6724 (4A0A8.c:609): 1 while assets upload. The
// original read through a missing set; 0 is returned and reported.
[[nodiscard]] int LiveGimImageLoading();
// BATTLE.PRG func_800B7014 (4A0A8.c:857): values truncate to the layer's
// fields as the original's stores did. Without a set nothing happens.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the script's order.
void ConfigureLiveGimLayer(int layer, int routine, int offset_x, int offset_y,
                           int scale_and_order, int brightness);
// The layer's placement, or nothing without a set or past the third layer.
[[nodiscard]] std::optional<GimPlacement> LiveGimLayerPlacement(int layer);
// BATTLE.PRG func_800BB9B0 (4A0A8.c:2971): the tweened placement, truncated
// as the original's stores did. Without a set nothing happens.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the field order.
void PlaceLiveGimLayer(int layer, int offset_x, int offset_y,
                       int scale_and_order, int brightness);

// The set, for tests and diagnostics; null when none exists.
[[nodiscard]] const GimImageSet* LiveGimImages();
// Requests refused since start-up.
[[nodiscard]] std::uint64_t RefusedLiveGimRequestCount();
}  // namespace VS::Render
