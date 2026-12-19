#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstdint>

#include "Content/EquipmentAssembly.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Setup/SetupScreen.hpp"

// MENUC.PRG's weapon assembly and gem attachment (168.c:56-2374): the part
// selection history, assembling and taking apart weapons in Ashley's
// inventory, the blade, grip and gem lists and the attachment screens.
namespace VS::Menu::Setup {
// _isValidGrip: per grip category, the blade categories it holds.
using Content::kGripBladeCategories;
// _assembleMenu's cursor positions: the weapon row, the blade, the grip and
// the gem rows.
inline constexpr std::array<std::uint32_t, 7> kAssemblyCursorPositions{
    Framework::PackXy(141, 10),  Framework::PackXy(148, 26),
    Framework::PackXy(148, 42),  Framework::PackXy(155, 58),
    Framework::PackXy(155, 74),  Framework::PackXy(155, 90),
    Framework::PackXy(155, 106),
};

void RecordSlotSelection(Context& context, int index);
int PopSlotSelection(Context& context, int index);
bool DisassembleWeapon(Context& context, Items::ItemHandle weapon);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
bool AssembleWeapon(Context& context, Items::ItemHandle blade,
                    Items::ItemHandle grip, const GemSelection& gems);
bool DetachShieldGems(Context& context, Items::ItemHandle shield);
// A missing part fits anything.
[[nodiscard]] bool IsGripCompatible(Context& context,
                                    const Items::BladeItem* blade,
                                    const Items::GripItem* grip);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void SetAssemblyStats(Context& context, ItemSelection blade,
                      ItemSelection grip);
void SetAssemblyHeader(Context& context, int text);
int SelectAssemblyBlade(
    Context& context,
    std::optional<PartSelectionRequest> request = std::nullopt);
int SelectAssemblyGrip(
    Context& context,
    std::optional<PartSelectionRequest> request = std::nullopt);
int SelectGem(Context& context,
              std::optional<PartSelectionRequest> request = std::nullopt);
int CancelAssembly(Context& context);
int UpdateAssembly(Context& context, bool initialize);
void CreateEmptyGemSlotRow(Context& context, int row);
int RestoreGemsAndLeaveSelection(Context& context, const GemSelection& gems,
                                 bool is_shield);
int UpdateGemAttachment(Context& context, int category);
int UpdateGemCategoryMenu(Context& context, bool initialize);
}  // namespace VS::Menu::Setup
