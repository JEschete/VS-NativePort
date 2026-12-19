#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "Battle/Actor.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/Controller.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/ContainerTransfersLiveFixture.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Container/ContainerListTransferLive.hpp"
#include "Menu/Container/ContainerMenuDialogsLive.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/EquipmentMenusLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxUpdateLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/Timers.hpp"

namespace container_dialog_live_tests {
namespace dialogs = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace equipment = equipment_detail_tests;
inline constexpr std::size_t kDialogHeapBytes = 0x40000;
inline constexpr int kDialogFrames = 48;
inline constexpr int kQuantityRow = 34;
inline constexpr int kQuantityY = 130;
inline constexpr std::size_t kMenuTextOffset = 0x6D2C;
inline constexpr std::size_t kVisitLimit = 1024;
inline constexpr int kMiscItemId = 321;
inline constexpr int kOtherMiscItemId = 322;
inline constexpr int kMiscSortMenu = 7;
inline constexpr int kLargeMiscCount = 99;
inline constexpr int kLastMiscToken = 256;
inline constexpr int kInformationWaitMultiplier = 4;
inline constexpr int kInformationBox = 7;
using TickFunction = int (*)(int);
using DiscardTickFunction = int (*)(std::optional<dialogs::DiscardEntry>);

struct DialogLiveFixture : equipment::LiveFixture {
  container_transfers_tests::LiveFixture containers;
  std::vector<std::byte> heap_bytes = std::vector<std::byte>(kDialogHeapBytes);
  VS::Core::Memory::ScopedLiveGameHeap heap{heap_bytes};
  equipment::ValueRestore<std::uint32_t> saved_previous{
      VS::Input::LiveControllerState().buttons.previous};
  equipment::ValueRestore<decltype(VS::State::tickSpeed)> saved_tick{
      VS::State::tickSpeed};
  equipment::ArrayRestore<std::uint32_t, VS::Input::kButtonCount> saved_held{
      VS::Input::LiveControllerState().buttons.held_ticks};
  equipment::ArrayRestore<std::uint16_t,
                          std::size(VS::Menu::container::menuText)>
      saved_container_text{VS::Menu::container::menuText};
  equipment::ValueRestore<std::uint8_t> saved_direction{
      VS::Menu::container::browsingGadgetBag};
  equipment::ValueRestore<std::uint8_t> saved_controls{
      VS::Menu::container::controlsPanelMode};
  equipment::ValueRestore<std::uint8_t> saved_freeze{
      VS::Menu::Inventory::FreezeTabArrows()};
  equipment::ValueRestore<std::uint8_t> saved_animation{
      VS::Menu::Framework::SessionState().main_menu.items_list_row};
  equipment::ValueRestore<VS::Menu::TextBoxOrdering> saved_text_ordering{
      VS::Menu::SessionTextBoxOrdering()};
  VS::Items::ItemHandle quantity_item;

  DialogLiveFixture() {
    framework::ResetLiveMainMenuStatics();
    dialogs::ResetLiveContainerDialogSession();
    LoadDialogTexts();
    VS::Menu::container::containerData = &containers.storage->container;
    VS::Menu::container::otherStorage = &containers.storage->gadget_bag;
    VS::Menu::container::browsingGadgetBag = 0;
    VS::Input::LiveControllerState().buttons.previous = 0;
    std::ranges::fill(VS::Input::LiveControllerState().buttons.held_ticks, 0U);
    VS::State::tickSpeed = 2;
    VS::Menu::SessionTextBoxOrdering().Begin(0);
    VS::Input::ResetLivePadLinks();
    Buttons(0);
  }
  ~DialogLiveFixture() {
    framework::ResetLiveMainMenuStatics();
    dialogs::ResetLiveContainerDialogSession();
    VS::Input::ResetLivePadLinks();
  }
  static std::vector<unsigned char> ReadData(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("missing real dialog text input");
    return {std::istreambuf_iterator<char>(stream), {}};
  }
  void LoadDialogTexts() {
    const auto text = ReadData(R"(Native\data\disc\MENU\ITEMHELP.BIN)");
    auto output = std::as_writable_bytes(std::span(help));
    if (text.size() > output.size()) {
      throw std::runtime_error(
          "original help exceeds the production allocation");
    }
    std::ranges::fill(output, std::byte{0});
    std::ranges::transform(text, output.begin(),
                           [](unsigned char byte) { return std::byte{byte}; });
    const auto module = ReadData(R"(Native\data\disc\MENU\MENUD.PRG)");
    auto menu =
        std::as_writable_bytes(std::span(VS::Menu::container::menuText));
    if (kMenuTextOffset + menu.size() > module.size()) {
      throw std::runtime_error("short original container dialog text");
    }
    std::ranges::transform(
        std::span(module).subspan(kMenuTextOffset, menu.size()), menu.begin(),
        [](unsigned char byte) { return std::byte{byte}; });
  }
  static void Buttons(std::uint32_t buttons) {
    VS::Input::SubmitLivePad(VS::Input::ControllerPort::kFirst,
                             VS::Input::PadState{.held = buttons, .sticks = {}},
                             true);
    VS::Input::SubmitLivePad(VS::Input::ControllerPort::kSecond, {}, false);
    VS::Input::UpdateLiveControllers();
  }
  int Frame(TickFunction update, std::uint32_t buttons = 0) {
    ResetFrame();
    Buttons(buttons);
    const int result = update(0);
    framework::UpdateLiveScreen();
    VS::Menu::UpdateLiveTextBoxes();
    return result;
  }
  int Frame(DiscardTickFunction update, std::uint32_t buttons = 0) {
    ResetFrame();
    Buttons(buttons);
    const int result = update(std::nullopt);
    framework::UpdateLiveScreen();
    VS::Menu::UpdateLiveTextBoxes();
    return result;
  }
  template <typename Function>
  int RunFrames(Function update, int frames = kDialogFrames) {
    int result = 0;
    for (int tick = 0; tick < frames; ++tick) {
      const auto current = Frame(update);
      if (current != 0) result = current;
    }
    return result;
  }
  void OpenMiscSort() {
    auto& owner = containers.storage->container;
    VS::Items::InventoryState state;
    state.misc = {
        {0, container_test_models::Misc(1, kMiscItemId)},
        {255, container_test_models::Misc(kLargeMiscCount, kOtherMiscItemId)}};
    owner = container_test_models::Storage(VS::Items::kStoragePolicy, state);
    if (dialogs::UpdateLiveSortMenu(kMiscSortMenu) != 0) {
      throw std::runtime_error("sort initializer unexpectedly completed");
    }
    RunFrames(dialogs::UpdateLiveSortMenu);
  }
  void OpenQuantity(std::uint8_t count, int one_based = kLastMiscToken) {
    auto& owner = *VS::Menu::container::containerData;
    VS::Items::InventoryState state;
    const auto slot = static_cast<std::uint16_t>(one_based - 1);
    state.misc.push_back(
        {slot, container_test_models::Misc(count, kMiscItemId)});
    owner = container_test_models::Storage(owner.items.Policy(), state);
    quantity_item = container_test_models::Handle(
        owner.items, VS::Items::InventoryTable::kMisc, slot);
    if (dialogs::UpdateLiveDiscardMenu(
            dialogs::DiscardEntry{quantity_item, 1}) != 0) {
      throw std::runtime_error(
          "discard initializer returned a completed result");
    }
    for (int tick = 0; tick < kDialogFrames * kInformationWaitMultiplier;
         ++tick) {
      Frame(dialogs::UpdateLiveDiscardMenu);
      if (static_cast<std::uint8_t>(rows[kQuantityRow].text[2]) ==
          VS::Render::kTextSpaceGlyph) {
        return;
      }
    }
    throw std::runtime_error(
        "actual information/row progression did not open quantity input");
  }
  std::vector<std::vector<std::uint32_t>> Packets() const {
    std::vector<std::vector<std::uint32_t>> packets;
    const void* packet = &ordering.back();
    for (std::size_t count = 0; packet != nullptr && count < kVisitLimit;
         ++count) {
      const auto* words = static_cast<const std::uint32_t*>(packet);
      if (!OwnsWords(words, 1)) {
        throw std::runtime_error(
            "ordering tag is outside its real frame owner");
      }
      const auto length = static_cast<const VS::Legacy::P_TAG*>(packet)->len;
      if (!OwnsWords(words, static_cast<std::size_t>(length) + 1U)) {
        throw std::runtime_error(
            "declared packet payload exceeds its real owner");
      }
      packets.emplace_back(words, words + length + 1U);
      packet = VS::Legacy::isendprim(packet) ? nullptr
                                             : VS::Legacy::nextPrim(packet);
    }
    if (packet != nullptr) throw std::runtime_error("cyclic ordering chain");
    return packets;
  }
  bool OwnsWords(const std::uint32_t* pointer, std::size_t words) const {
    const auto first = reinterpret_cast<std::uintptr_t>(pointer);
    const auto primitive =
        reinterpret_cast<std::uintptr_t>(primitives.data() + 1);
    const auto cursor = reinterpret_cast<std::uintptr_t>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const auto table = reinterpret_cast<std::uintptr_t>(ordering.data());
    const auto text_tables = VS::Menu::SessionTextBoxOrdering().Tables();
    const auto text_table =
        reinterpret_cast<std::uintptr_t>(text_tables.data());
    const auto bytes = words * sizeof(std::uint32_t);
    if (first >= primitive && first <= cursor && bytes <= cursor - first) {
      return true;
    }
    if (first >= table && first <= table + sizeof ordering &&
        bytes <= table + sizeof ordering - first) {
      return true;
    }
    return first >= text_table &&
           first <= text_table + text_tables.size_bytes() &&
           bytes <= text_table + text_tables.size_bytes() - first;
  }
};

struct EquippedFixture : DialogLiveFixture {
  equipment::ValueRestore<VS::Battle::Actor*> saved_actor{
      VS::Battle::characterState};
  equipment::ValueRestore<std::span<int>> saved_types{
      VS::Menu::Framework::SessionWorkspace().row_types};
  std::array<int, framework::kRowTypeCount> row_types{};
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};

  EquippedFixture() {
    actor.stats = &stats;
    VS::Battle::characterState = &actor;
    VS::Menu::Framework::SessionWorkspace().row_types = row_types;
    AddWeapon();
    const auto module = ReadData(R"(Native\data\disc\MENU\MENU3.PRG)");
    const auto entries = VS::Content::ModuleDataEntries();
    const auto text = std::ranges::find_if(entries, [](const auto& entry) {
      return entry.target ==
                 static_cast<void*>(VS::Menu::Inventory::menuText) &&
             std::string_view(entry.module) == "MENU/MENU3.PRG";
    });
    if (text == entries.end() ||
        !VS::Content::CopyModuleDataEntry(*text, module)) {
      throw std::runtime_error(
          "missing original inventory equipment-menu text");
    }
  }
  void EquipThroughProductionMenu() {
    if (VS::Menu::Inventory::UpdateLiveWeaponMenu(1) != 0) {
      throw std::runtime_error(
          "weapon menu initializer unexpectedly completed");
    }
    RunFrames(VS::Menu::Inventory::UpdateLiveWeaponMenu);
    Frame(VS::Menu::Inventory::UpdateLiveWeaponMenu, VS::Input::Down);
    Frame(VS::Menu::Inventory::UpdateLiveWeaponMenu);
    Frame(VS::Menu::Inventory::UpdateLiveWeaponMenu, VS::Input::Circle);
    const auto weapon = VS::Items::LiveInventory().HandleAt(
        VS::Items::InventoryTable::kWeapon, 0);
    if (!weapon || !VS::Items::LiveInventory().Weapon(*weapon)->equipped) {
      throw std::runtime_error(
          "real equipment-menu input did not equip the weapon");
    }
    VS::Items::SnapshotLiveGadgetBag();
  }
  void OpenEquippedContainerActions() {
    framework::ClearLiveMenuExcept(framework::kNoRow);
    if (VS::Menu::container::LiveUpdateItemList(2) != 0) {
      throw std::runtime_error(
          "container list initializer unexpectedly completed");
    }
    RunFrames(VS::Menu::container::LiveUpdateItemList);
    Frame(VS::Menu::container::LiveUpdateItemList, VS::Input::Right);
    RunFrames(VS::Menu::container::LiveUpdateItemList);
    Frame(VS::Menu::container::LiveUpdateItemList, VS::Input::Circle);
    RunFrames(VS::Menu::container::LiveUpdateItemList);
    Frame(VS::Menu::container::LiveUpdateItemList, VS::Input::Circle);
    RunFrames(VS::Menu::container::LiveUpdateItemList);
  }
};
}  // namespace container_dialog_live_tests
