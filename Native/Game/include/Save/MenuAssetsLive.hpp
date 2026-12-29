#pragma once

#include <cstdint>
#include <span>
// Hand-maintained (tools/port/owned.csv).

#include "Content/SaveScreenAssets.hpp"
#include "Save/MenuAssets.hpp"

// Binds the save screens' asset load to the open data store's save-screen
// assets (#62), retained sheets and the title and Data-menu text tables.
namespace VS::Menu::Files {
struct FileDisplayArt;
}
namespace VS::Save::MemoryCard {
// `init` nonzero begins the load; afterwards returns 1 once the assets are
// loaded.
int StepLiveMenuResources(int init);
void ReleaseLiveMenuResources();
int StepLiveTitleResources(int init);
void ReleaseLiveTitleResources();
[[nodiscard]] MenuAssetPhase LiveMenuAssetPhase();
// The open screen's save-screen assets, or null while none are loaded.
[[nodiscard]] const Content::SaveScreenAssets* LiveSaveScreenAssets();
[[nodiscard]] const Menu::Files::FileDisplayArt* LiveFileArt();
[[nodiscard]] std::span<const std::uint16_t> LiveFileGlyphAdvances();
}  // namespace VS::Save::MemoryCard
