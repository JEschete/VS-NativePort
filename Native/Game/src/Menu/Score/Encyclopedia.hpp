#pragma once
// MENU9.PRG's encyclopedia table (src/MENU/MENU9.PRG/592C.c): each enemy's
// palette flag. Its archetype is Content::EnemyPreviewArchetype's (#200).
#include <cstdint>

#include "Menu/Score/EncyclopediaPreview.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// decomp: paletteFlags (src/MENU/MENU9.PRG/592C.c:158; was _paletteFlags)
extern std::uint8_t paletteFlags[kEnemyPreviewFiles];
}  // namespace VS::Menu::Score
