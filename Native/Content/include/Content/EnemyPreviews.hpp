#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "Content/CatalogTable.hpp"

// MENU9's enemy preview table: the Gazette's preview code for a bestiary entry
// loads one archetype's ZUD. Each code is the archetype's legacy numeric alias
// in the bestiary's preview_archetype column; codes not listed load the
// default archetype, code 0's. Each archetype is named by its semantic id
// (ModelNaming.hpp, #200); the id its ZUD's disc path suggests
// (archetype.map.z009u16 is MAP/Z009U16.ZUD) is its legacy spelling.
namespace VS::Content {

struct EnemyPreview {
  std::int64_t code;
  std::string_view archetype;
  std::string_view legacy_archetype;
};

// decomp: zudLbas (src/MENU/MENU9.PRG/592C.c:28; was _zudLbas)
inline constexpr auto kEnemyPreviewArchetypes = std::to_array<EnemyPreview>({
    {0, "archetype.mullenkamp-soldier-bronze-spatha", "archetype.map.z003u00"},
    {4, "archetype.zombie-2", "archetype.map.z009u16"},
    {6, "archetype.mummy", "archetype.map.z013u15"},
    {11, "archetype.ghoul", "archetype.map.z009u03"},
    {12, "archetype.ghast", "archetype.map.z048u10"},
    {14, "archetype.zombie-fighter", "archetype.map.z009u01"},
    {18, "archetype.zombie-knight-14", "archetype.map.z040u10"},
    {20, "archetype.zombie-mage-3", "archetype.map.z048u02"},
    {24, "archetype.skeleton-14", "archetype.map.z048u21"},
    {26, "archetype.dark-skeleton-3", "archetype.map.z048u06"},
    {28, "archetype.skeleton-knight", "archetype.map.z015u11"},
    {31, "archetype.ghost", "archetype.map.z013u00"},
    {32, "archetype.wraith", "archetype.map.z053u05"},
    {34, "archetype.goblin", "archetype.map.z050u05"},
    {36, "archetype.goblin-leader", "archetype.map.z050u09"},
    {38, "archetype.orc", "archetype.map.z051u03"},
    {40, "archetype.orc-leader", "archetype.map.z051u10"},
    {43, "archetype.lizardman-2", "archetype.map.z014u01"},
    {45, "archetype.lich-4", "archetype.map.z049u00"},
    {47, "archetype.lich-lord", "archetype.map.z024u02"},
    {49, "archetype.death-3", "archetype.map.z056u05"},
    {50, "archetype.gargoyle-2", "archetype.map.z048u16"},
    {52, "archetype.imp", "archetype.map.z051u17"},
    {54, "archetype.gremlin-7", "archetype.map.z053u11"},
    {56, "archetype.mimic-2", "archetype.map.z051u21"},
    {58, "archetype.shadow", "archetype.map.z055u06"},
    {60, "archetype.hellhound-5", "archetype.map.z028u00"},
    {62, "archetype.bat-5", "archetype.map.z028u01"},
    {64, "archetype.stirge", "archetype.map.z050u01"},
    {67, "archetype.slime-4", "archetype.map.z051u22"},
    {69, "archetype.poison-slime-2", "archetype.map.z051u27"},
    {70, "archetype.blood-lizard-8", "archetype.map.z051u23"},
    {72, "archetype.dark-eye", "archetype.map.z048u13"},
    {74, "archetype.basilisk", "archetype.map.z040u07"},
    {76, "archetype.ichthious", "archetype.map.z040u08"},
    {79, "archetype.harpy", "archetype.map.z049u02"},
    {84, "archetype.quicksilver", "archetype.map.z049u07"},
    {86, "archetype.shrieker", "archetype.map.z056u14"},
    {88, "archetype.air-elemental-4", "archetype.map.z053u13"},
    {91, "archetype.djinn", "archetype.map.z024u00"},
    {92, "archetype.fire-elemental-4", "archetype.map.z053u14"},
    {95, "archetype.ifrit", "archetype.map.z022u01"},
    {96, "archetype.earth-elemental-3", "archetype.map.z053u15"},
    {99, "archetype.dao", "archetype.map.z024u06"},
    {100, "archetype.water-elemental-4", "archetype.map.z053u16"},
    {103, "archetype.marid", "archetype.map.z022u02"},
    {104, "archetype.dark-elemental-3", "archetype.map.z053u20"},
    {107, "archetype.nightmare", "archetype.map.z025u00"},
    {109, "archetype.dullahan", "archetype.map.z011u00"},
    {111, "archetype.nightstalker-2", "archetype.map.z049u01"},
    {113, "archetype.last-crusader", "archetype.map.z030u01"},
    {115, "archetype.minotaur", "archetype.map.z012u00"},
    {117, "archetype.minotaur-lord", "archetype.map.z030u00"},
    {119, "archetype.minotaur-zombie", "archetype.map.z012u01"},
    {121, "archetype.ogre", "archetype.map.z050u03"},
    {123, "archetype.ogre-lord", "archetype.map.z053u01"},
    {125, "archetype.ogre-zombie", "archetype.map.z056u04"},
    {127, "archetype.golem", "archetype.map.z016u00"},
    {129, "archetype.iron-golem", "archetype.map.z055u00"},
    {131, "archetype.damascus-golem", "archetype.map.z054u00"},
    {133, "archetype.kali", "archetype.map.z031u00"},
    {135, "archetype.ravana", "archetype.map.z056u01"},
    {137, "archetype.asura", "archetype.map.z056u00"},
    {139, "archetype.giant-crab", "archetype.map.z048u00"},
    {141, "archetype.iron-crab", "archetype.map.z022u00"},
    {143, "archetype.damascus-crab", "archetype.map.z041u00"},
    {145, "archetype.wyvern-2", "archetype.map.z050u00"},
    {149, "archetype.wyvern-knight", "archetype.map.z055u05"},
    {151, "archetype.wyvern-queen", "archetype.map.z055u04"},
    {153, "archetype.dragon", "archetype.map.z017u00"},
    {155, "archetype.sky-dragon", "archetype.map.z051u01"},
    {157, "archetype.flame-dragon", "archetype.map.z024u05"},
    {159, "archetype.earth-dragon", "archetype.map.z040u00"},
    {161, "archetype.snow-dragon", "archetype.map.z053u02"},
    {163, "archetype.arch-dragon", "archetype.map.z024u01"},
    {165, "archetype.dark-dragon", "archetype.map.z056u02"},
    {167, "archetype.dragon-zombie", "archetype.map.z056u06"},
    {252, "archetype.dark-crusader", "archetype.map.z040u02"},
    {253, "archetype.silver-wolf", "archetype.map.z009u04"},
});
inline constexpr std::int64_t kLastEnemyPreviewCode = 255;

// The preview codes by semantic id, and by the ids the disc paths suggest,
// which the bestiary still reads.
inline constexpr auto kEnemyPreviews = [] {
  std::array<EnumValue, kEnemyPreviewArchetypes.size()> values{};
  for (std::size_t at = 0; at < values.size(); ++at) {
    values.at(at) = {.code = kEnemyPreviewArchetypes.at(at).code,
                     .name = kEnemyPreviewArchetypes.at(at).archetype};
  }
  return values;
}();
inline constexpr auto kLegacyEnemyPreviews = [] {
  std::array<EnumValue, kEnemyPreviewArchetypes.size()> values{};
  for (std::size_t at = 0; at < values.size(); ++at) {
    values.at(at) = {.code = kEnemyPreviewArchetypes.at(at).code,
                     .name = kEnemyPreviewArchetypes.at(at).legacy_archetype};
  }
  return values;
}();

// The archetype preview `code` loads.
[[nodiscard]] constexpr const EnemyPreview& EnemyPreviewOf(
    std::int64_t code) noexcept {
  const auto found =
      std::ranges::find(kEnemyPreviewArchetypes, code, &EnemyPreview::code);
  return found == kEnemyPreviewArchetypes.end()
             ? kEnemyPreviewArchetypes.front()
             : *found;
}
[[nodiscard]] constexpr std::string_view EnemyPreviewArchetype(
    std::int64_t code) noexcept {
  return EnemyPreviewOf(code).archetype;
}

// Whether `code` is the code an archetype is authored by.
[[nodiscard]] constexpr bool IsEnemyPreviewCode(std::int64_t code) noexcept {
  return std::ranges::find(kEnemyPreviewArchetypes, code,
                           &EnemyPreview::code) !=
         kEnemyPreviewArchetypes.end();
}

}  // namespace VS::Content
