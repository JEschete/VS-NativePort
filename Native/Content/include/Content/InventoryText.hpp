#pragma once

#include <array>
#include <string_view>

namespace VS::Content {
inline constexpr std::string_view kInventoryTextSource = "MENU/MENU3.PRG";
inline constexpr std::string_view kLootTextSource = "MENU/MENUB.PRG";
inline constexpr std::array<std::string_view, 1> kMenuItemRole{"item"};

// InventoryTerminal's category and Manage rows, EquipmentMenus' eight
// hint roles and the inventory-specific restrictions.
inline constexpr auto kInventoryTextIds = std::to_array<std::string_view>({
    "text.inventory.category.weapons",
    "text.inventory.category.blades",
    "text.inventory.category.grips",
    "text.inventory.category.shields",
    "text.inventory.category.armor",
    "text.inventory.category.gems",
    "text.inventory.category.misc",
    "text.inventory.category.options",
    "text.inventory.manage.equip",
    "text.inventory.manage.equip.help",
    "text.inventory.manage.setup",
    "text.inventory.manage.setup.help",
    "text.inventory.equip.weapon",
    "text.inventory.equip.shield",
    "text.inventory.equip.right-arm",
    "text.inventory.equip.left-arm",
    "text.inventory.equip.head",
    "text.inventory.equip.body",
    "text.inventory.equip.legs",
    "text.inventory.equip.accessory",
    "text.inventory.equip.none",
    "text.inventory.equip.none.help",
    "text.inventory.reserved.before-restrictions",
    "text.inventory.restriction.tarnished",
    "text.inventory.restriction.insufficient-mp",
});

// The three initial empty slots are not aliases. PromptText and the
// disassembly/organization branches select the messages that follow.
inline constexpr auto kLootTextIds = std::to_array<std::string_view>({
    "text.loot.reserved.first",
    "text.loot.reserved.middle",
    "text.loot.reserved.last",
    "text.loot.chest.empty",
    "text.loot.choose",
    "text.loot.choice.yes",
    "text.loot.choice.no",
    "text.loot.leave.remaining",
    "text.loot.leave.protected",
    "text.loot.leave.confirm",
    "text.loot.action.disassemble",
    "text.loot.action.disassemble.help",
    "text.loot.action.organize",
    "text.loot.action.organize.help",
    "text.loot.action.inventory",
    "text.loot.action.inventory.help",
    "text.loot.disassemble.confirm",
    "text.loot.organize.confirm",
    "text.loot.manage.equip",
    "text.loot.manage.equip.help",
    "text.loot.manage.setup",
    "text.loot.manage.setup.help",
    "text.loot.restriction.use-prohibited",
    "text.loot.category.weapons",
    "text.loot.category.blades",
    "text.loot.category.grips",
    "text.loot.category.shields",
    "text.loot.category.armor",
    "text.loot.category.gems",
    "text.loot.category.misc",
    "text.loot.category.options",
});
}  // namespace VS::Content
