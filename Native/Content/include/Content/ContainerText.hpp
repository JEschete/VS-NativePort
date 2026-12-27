#pragma once

#include <array>
#include <string_view>

namespace VS::Content {
inline constexpr std::string_view kStoragePromptSource = "MENU/MENU7.PRG";
inline constexpr std::string_view kTransferTextSource = "MENU/MENUD.PRG";

// NativeContainer's opening and discard states surround the file picker.
inline constexpr auto kStoragePromptIds = std::to_array<std::string_view>({
    "text.storage.open",
    "text.storage.choice.yes",
    "text.storage.choice.no",
    "text.storage.heading",
    "text.storage.save-or-discard",
});

// ContainerListTransfer switches between the container and gadget bag.
// Direction rows, pending lists and per-item actions have independent labels.
inline constexpr auto kTransferTextIds = std::to_array<std::string_view>({
    "text.transfer.heading",
    "text.transfer.end.help",
    "text.transfer.reserved.before-restrictions",
    "text.transfer.restriction.prohibited",
    "text.transfer.restriction.equipped",
    "text.transfer.restriction.attached",
    "text.transfer.restriction.selection-full",
    "text.transfer.restriction.capacity",
    "text.transfer.choice.yes",
    "text.transfer.choice.no",
    "text.transfer.remove.confirm",
    "text.transfer.store.confirm",
    "text.transfer.remove",
    "text.transfer.remove.help",
    "text.transfer.store",
    "text.transfer.store.help",
    "text.transfer.remove.heading",
    "text.transfer.store.heading",
    "text.transfer.category.weapons",
    "text.transfer.category.blades",
    "text.transfer.category.grips",
    "text.transfer.category.shields",
    "text.transfer.category.armor",
    "text.transfer.category.gems",
    "text.transfer.category.misc",
    "text.transfer.pending.removed",
    "text.transfer.pending.stored",
    "text.transfer.empty.container",
    "text.transfer.empty.gadget-bag",
    "text.transfer.empty.removed",
    "text.transfer.empty.stored",
    "text.transfer.action.remove",
    "text.transfer.action.remove.help",
    "text.transfer.action.store",
    "text.transfer.action.store.help",
});
}  // namespace VS::Content
