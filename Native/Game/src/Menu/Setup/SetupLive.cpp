// Hand-maintained (tools/port/owned.csv).
#include "Menu/Setup/SetupLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/TargetingState.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/StringTables.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Core/Log.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/RenameLive.hpp"
#include "Menu/Setup/Combination.hpp"  // NOLINT(build/include): typed API
#include "Menu/Setup/SetupScreen.hpp"  // NOLINT(build/include): typed API
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Content::disc::Locate;

namespace menu12_text = VS::Content::text::menu12_bin;

namespace VS::Menu::Setup {
namespace {
// MENU12.BIN's texts and offset-table entries the typed menu names.
static_assert(menu12::kSetup == std::size_t{menu12_text::offset::kSetup});
static_assert(menu12::kAttachGems ==
              std::size_t{menu12_text::offset::kAttachGems});
static_assert(menu12::kDisassemble ==
              std::size_t{menu12_text::offset::kDisassemble});
static_assert(menu12::kRename == std::size_t{menu12_text::offset::kRename});
static_assert(menu12::kCombine == std::size_t{menu12_text::offset::kCombine});
static_assert(menu12::kAssemble == std::size_t{menu12_text::offset::kAssemble});
static_assert(menu12::kInvalidGrip ==
              std::size_t{menu12_text::offset::kInvalidGrip});
static_assert(menu12::kInvalidBlade ==
              std::size_t{menu12_text::offset::kInvalidBlade});
static_assert(menu12::kInvalidBladeMaterial ==
              std::size_t{menu12_text::offset::kInvalidBladeMaterial});
static_assert(menu12::kInvalidShieldMaterial ==
              std::size_t{menu12_text::offset::kInvalidShieldMaterial});
static_assert(menu12::kInvalidArmorMaterial ==
              std::size_t{menu12_text::offset::kInvalidArmorMaterial});
static_assert(menu12::kChooseWeaponRename ==
              std::size_t{menu12_text::offset::kChooseWeaponRename});
static_assert(menu12::kRenamePrompt ==
              std::size_t{menu12_text::offset::kRenamePrompt});
static_assert(menu12::kNoGems == std::size_t{menu12_text::offset::kNoGems});
static_assert(menu12::kChooseWeaponDisassemble ==
              std::size_t{menu12_text::offset::kChooseWeaponDisassemble});
static_assert(menu12::kChooseShieldDisassemble ==
              std::size_t{menu12_text::offset::kChooseShieldDisassemble});
static_assert(menu12::kRepairConfirm ==
              std::size_t{menu12_text::offset::kRepairConfirm});
static_assert(menu12::kRepairComplete ==
              std::size_t{menu12_text::offset::kRepairComplete});
static_assert(menu12::kNotInWorkshop ==
              std::size_t{menu12_text::offset::kNotInWorkshop});
static_assert(menu12::kWeaponsFull ==
              std::size_t{menu12_text::offset::kWeaponsFull});
static_assert(menu12::kNoWeapons ==
              std::size_t{menu12_text::offset::kNoWeapons});
static_assert(menu12::kNoItems == std::size_t{menu12_text::offset::kNoItems});
static_assert(menu12::kSelectGem ==
              std::size_t{menu12_text::offset::kSelectGem});
static_assert(menu12::kPressOk == std::size_t{menu12_text::offset::kPressOk});
static_assert(menu12::kWeapon == std::size_t{menu12_text::offset::kWeapon});
static_assert(menu12::kBlades == std::size_t{menu12_text::offset::kBlades});
static_assert(menu12::kBladesDesc ==
              std::size_t{menu12_text::offset::kBladesDesc});
static_assert(menu12::kGrips == std::size_t{menu12_text::offset::kGrips});
static_assert(menu12::kGripsDesc ==
              std::size_t{menu12_text::offset::kGripsDesc});
static_assert(menu12::kGems == std::size_t{menu12_text::offset::kGems});
static_assert(menu12::kGemsDesc == std::size_t{menu12_text::offset::kGemsDesc});
static_assert(menu12::kAttachmentConfirm ==
              std::size_t{menu12_text::offset::kAttachmentConfirm});
static_assert(menu12::kBlade == std::size_t{menu12_text::offset::kBlade});
static_assert(menu12::kShield == std::size_t{menu12_text::offset::kShield});
static_assert(menu12::kArmor == std::size_t{menu12_text::offset::kArmor});
static_assert(menu12::kSelectBladeToCombine ==
              std::size_t{menu12_text::offset::kSelectBladeToCombine});
static_assert(menu12::kSelectShield ==
              std::size_t{menu12_text::offset::kSelectShield});
static_assert(menu12::kSelectArmor ==
              std::size_t{menu12_text::offset::kSelectArmor});
static_assert(menu12::kCombineBlade ==
              std::size_t{menu12_text::offset::kCombineBlade});
static_assert(menu12::kCombineShield ==
              std::size_t{menu12_text::offset::kCombineShield});
static_assert(menu12::kCombineArmor ==
              std::size_t{menu12_text::offset::kCombineArmor});
static_assert(menu12::kCancelCombine ==
              std::size_t{menu12_text::offset::kCancelCombine});
static_assert(menu12::kCancelCombineConfirm ==
              std::size_t{menu12_text::offset::kCancelCombineConfirm});
static_assert(menu12::kAssembleWeaponsIndex ==
              menu12_text::index::kAssembleWeapons);
static_assert(menu12::kAssembleWeaponsDescIndex ==
              menu12_text::index::kAssembleWeaponsDesc);
static_assert(menu12::kAssembleIndex == menu12_text::index::kAssemble);
static_assert(menu12::kWeaponsIndex == menu12_text::index::kWeapons);
static_assert(menu12::kAttachWeaponIndex == menu12_text::index::kAttachWeapon);
static_assert(menu12::kOptionYesIndex == menu12_text::index::kOptionYes);
static_assert(menu12::kDisassembleWeaponDescIndex ==
              menu12_text::index::kDisassembleWeaponDesc);
static_assert(menu12::kDisassembleWeaponConfirmIndex ==
              menu12_text::index::kDisassembleWeaponConfirm);
static_assert(menu12::kDisassembleWeaponIndex ==
              menu12_text::index::kDisassembleWeapon);
static_assert(menu12::kNoItemsIndex == menu12_text::index::kNoItems);
static_assert(menu12::kSelectBladeToAssembleIndex ==
              menu12_text::index::kSelectBladeToAssemble);
static_assert(menu12::kSelectGemIndex == menu12_text::index::kSelectGem);
static_assert(menu12::kPressOkIndex == menu12_text::index::kPressOk);
static_assert(menu12::kWeaponGemSlotsIndex ==
              menu12_text::index::kWeaponGemSlots);
static_assert(menu12::kWeaponNoGemSlotsIndex ==
              menu12_text::index::kWeaponNoGemSlots);
static_assert(menu12::kBladeIndex == menu12_text::index::kBlade);
static_assert(menu12::kCombineBladesIndex ==
              menu12_text::index::kCombineBlades);
static_assert(menu12::kNewBladeIndex == menu12_text::index::kNewBlade);
static_assert(Framework::kMenu12Bytes == Locate("MENU/MENU12.BIN").size);

static_assert(Content::kMaterialIds.size() == kMaterialCount);
// The information text box _repairMenu and the prompts close.
constexpr std::size_t kInformationTextBox = 7;
// _drawOk's "OK" goes 0xC bytes (three entries) before the scene table.
constexpr int kConfirmationOrderingSlot = -3;
// The action restriction the workshop lifts when it returns.
constexpr int kWorkshopRestriction = 0x200;

void FreeRecipeBlock(RecipeStore& recipes) {
  recipes.pending.reset();
  recipes.book.reset();
}

// A row text the framework copies while it builds the rows: the row
// builders trust kTrustedEncodedTextBytes from each pointer, so each text is
// a terminator-padded copy that long.
using TrustedText = std::array<char, Render::kTrustedEncodedTextBytes>;
void CopyTrusted(TrustedText& copy, std::span<const std::uint8_t> text) {
  copy.fill(static_cast<char>(Render::kTextTerminator));
  const std::size_t bytes = std::min(text.size(), copy.size() - 1);
  std::memcpy(copy.data(), text.data(), bytes);
}

// The framework's copies of a row builder's texts: kTrustedEncodedTextBytes
// from each copy, or no text.
std::vector<Framework::RowText> RowTexts(const std::vector<char*>& pointers) {
  const auto text = [](const char* pointer) -> std::span<const std::uint8_t> {
    if (pointer == nullptr) {
      return {};
    }
    return {reinterpret_cast<const std::uint8_t*>(pointer),
            Render::kTrustedEncodedTextBytes};
  };
  std::vector<Framework::RowText> texts(pointers.size() / 2);
  for (std::size_t row = 0; row < texts.size(); ++row) {
    texts[row] = {.name = text(pointers[row * 2]),
                  .description = text(pointers[(row * 2) + 1])};
  }
  return texts;
}

// Without a framework context each framework call is a Live entry. On the
// framework's context the framework calls run on its State.
class LiveHost final : public Host {
 public:
  LiveHost(RecipeStore& recipes, Framework::Context* framework)
      : recipes_(recipes),
        framework_(framework),
        rows_(framework, Items::LiveInventoryOwner()
                             ? &*Items::LiveInventoryOwner()
                             : nullptr) {}

  void Refuse(std::string_view what) override {
    VS::Core::LogWarn("menu.setup", "{}", what);
  }
  Framework::Buttons Input() override { return Framework::LiveButtons(); }
  void PlaySound(MenuSound sound) override { PlayMenuSound(sound); }
  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(kMenuSoundChannelGroup, effect);
  }

  Framework::MenuRow& MenuItem(int row) override {
    return Route(
        [row](Framework::Context& ctx) -> Framework::MenuRow& {
          return Framework::MenuItem(ctx, row);
        },
        [row]() -> Framework::MenuRow& { return Framework::LiveMenuRow(row); });
  }
  Framework::MenuRow& SetMenuItem(const Framework::RowPlacement& placement,
                                  std::span<const std::uint8_t> text) override {
    return Route(
        [&](Framework::Context& ctx) -> Framework::MenuRow& {
          return Framework::SetMenuItemText(ctx, placement, text);
        },
        [&]() -> Framework::MenuRow& {
          return Framework::SetLiveMenuItemText(placement, text);
        });
  }
  bool RowsIdle() override {
    return Route(
        [](Framework::Context& ctx) { return Framework::AreMenuRowsIdle(ctx); },
        [] { return Framework::AreLiveMenuRowsIdle() != 0; });
  }
  void ClearMenuExcept(int row) override {
    Route(
        [row](Framework::Context& ctx) {
          Framework::ClearMenuExcept(ctx, row);
        },
        [row] { Framework::ClearLiveMenuExcept(row); });
  }
  void FlyOutRowLeft(int row) override {
    Route(
        [row](Framework::Context& ctx) { Framework::FlyOutRowLeft(ctx, row); },
        [row] { Framework::FlyOutLiveRowLeft(row); });
  }
  void FlyOutRowRight(int row) override {
    Route(
        [row](Framework::Context& ctx) { Framework::FlyOutRowRight(ctx, row); },
        [row] { Framework::FlyOutLiveRowRight(row); });
  }
  void FlyOutRowsAndHoistSelection(int row, int offset) override {
    Route(
        [row, offset](Framework::Context& ctx) {
          Framework::FlyOutRowsAndHoistSelection(ctx, row, offset);
        },
        [row, offset] {
          Framework::FlyOutLiveRowsAndHoistSelection(row, offset);
        });
  }
  void DeactivateRow(int row) override {
    Route(
        [row](Framework::Context& ctx) { Framework::DeactivateRow(ctx, row); },
        [row] { Framework::DeactivateLiveRow(row); });
  }
  void CreateMenuRows(int row_info, std::span<const Framework::RowText> texts,
                      std::span<const std::int32_t> row_types) override {
    if (row_types.size() != texts.size()) {
      Refuse("workshop rows without one type a row");
      return;
    }
    std::vector<TrustedText> copies(texts.size() * 2);
    std::vector<char*> pointers(copies.size(), nullptr);
    for (std::size_t row = 0; row < texts.size(); ++row) {
      const std::array<std::span<const std::uint8_t>, 2> parts{
          texts[row].name, texts[row].description};
      for (std::size_t part = 0; part < parts.size(); ++part) {
        const std::size_t index = (row * 2) + part;
        if (parts[part].empty()) {
          continue;
        }
        CopyTrusted(copies[index], parts[part]);
        pointers[index] = copies[index].data();
      }
    }
    std::vector<int> types(row_types.begin(), row_types.end());
    Route(
        [&](Framework::Context& ctx) {
          Framework::CreateMenuRows(ctx, static_cast<int>(texts.size()),
                                    row_info, RowTexts(pointers), row_types);
        },
        [&] {
          Framework::CreateLiveMenuRows(static_cast<int>(texts.size()),
                                        row_info, pointers.data(),
                                        types.data());
        });
  }
  int SelectedRow() override {
    return Route(
        [](Framework::Context& ctx) { return Framework::GetSelectedRow(ctx); },
        [] { return Framework::LiveSelectedRow(); });
  }
  int SelectedMenuRow() override {
    const auto& menu = framework_ != nullptr
                           ? framework_->state.main_menu
                           : Framework::SessionState().main_menu;
    return menu.selected_row - menu.sub_menu_page +
           (menu.sub_menu_row_info * kDetailRow);
  }
  int HighlightedRow() override {
    return Route(
        [](Framework::Context& ctx) { return Framework::HighlightedRow(ctx); },
        [] { return Framework::LiveHighlightedRow(); });
  }
  int DrawCursor(int step, std::uint32_t position) override {
    return Route(
        [=](Framework::Context& ctx) {
          return Framework::DrawCursor(ctx, static_cast<std::uint32_t>(step),
                                       position);
        },
        [=] {
          return Framework::DrawLiveCursor(static_cast<std::uint32_t>(step),
                                           static_cast<int>(position));
        });
  }
  int DrawMainMenuCursor(int step, int position) override {
    return Route(
        [=](Framework::Context& ctx) {
          return Framework::DrawMainMenuCursor(ctx, step, position);
        },
        [=] { return Framework::DrawLiveMainMenuCursor(step, position); });
  }
  void DrawConfirmationText(std::uint32_t position,
                            std::uint32_t color) override {
    std::uint32_t* const chain = Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kConfirmationOrderingSlot);
    if (chain == nullptr) {
      Refuse("workshop OK label outside the frame's ordering table");
      return;
    }
    Render::DrawLiveCompactTextColor("OK", static_cast<int>(position),
                                     static_cast<int>(color), chain);
  }
  void SetMenuCommandLabel() override {
    Route(
        [](Framework::Context& ctx) {
          Framework::SetCommandLabel(ctx, Framework::MenuCommand::kMenu);
        },
        [] { Framework::SetLiveCommandLabel(Framework::MenuCommand::kMenu); });
  }
  void SetBackgroundPriority(int ot_offset, int brightness) override {
    Route(
        [=](Framework::Context& ctx) {
          Framework::SetBackgroundPriority(ctx, ot_offset, brightness);
        },
        [=] { Framework::SetLiveBackgroundPriority(ot_offset, brightness); });
  }
  void SetCursorColor(int color) override {
    if (framework_ != nullptr) {
      framework_->state.main_menu.cursor_color =
          static_cast<std::uint8_t>(color);
      return;
    }
    VS::Menu::Framework::SessionState().main_menu.cursor_color =
        static_cast<std::uint8_t>(color);
  }
  // _itemsListRow is a signed byte.
  int ItemsListRow() override {
    if (framework_ != nullptr) {
      return static_cast<char>(framework_->state.main_menu.items_list_row);
    }
    return static_cast<char>(
        VS::Menu::Framework::SessionState().main_menu.items_list_row);
  }
  std::span<std::int32_t> RowTypes() override {
    return VS::Menu::Framework::SessionWorkspace().row_types;
  }
  std::span<std::uint8_t> StringBuffer() override {
    const std::span<char> strings =
        VS::Menu::Framework::SessionWorkspace().strings;
    return {reinterpret_cast<std::uint8_t*>(strings.data()), strings.size()};
  }
  int CursorMemory() override {
    return VS::Input::LiveSettings().cursor_memory;
  }
  void SetCursorMemory(int value) override {
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(value);
  }

  void InitInformationTextBox(int header) override {
    VS::Menu::InitLiveInformationTextBox(
        static_cast<InformationHeader>(header));
  }
  void InitializeInformationBox() override {
    Route(Framework::InitializeInformationBox,
          Framework::InitializeLiveInformationBox);
  }
  void DismissInformationBox() override {
    Route(Framework::DismissInformationBox,
          Framework::DismissLiveInformationBox);
  }
  void CloseInformationTextBox() override {
    textBoxes[kInformationTextBox].state = 0;
  }
  void SetInformationMessage(std::span<const std::uint8_t> text) override {
    TrustedText copy{};
    CopyTrusted(copy, text);
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetInformationMessage(
              ctx, std::span<const std::uint8_t>(
                       reinterpret_cast<const std::uint8_t*>(copy.data()),
                       copy.size()));
        },
        [&] { Framework::SetLiveInformationMessage(copy.data()); });
  }
  void UpdateInformationVisibility(int row, int state) override {
    Route(
        [=](Framework::Context& ctx) {
          Framework::UpdateInformationVisibility(ctx, row, state);
        },
        [=] { Framework::UpdateLiveInformationVisibility(row, state); });
  }

  void ReturnFromSetup(int return_state) override {
    Framework::MenuControl& control = Control();
    control.current_menu = control.return_state;
    control.return_state = static_cast<std::uint8_t>(return_state);
    if (framework_ != nullptr) {
      framework_->state.action_restrictions &= ~kWorkshopRestriction;
    } else {
      VS::Menu::Framework::SessionState().action_restrictions &=
          ~kWorkshopRestriction;
    }
  }
  void OpenMenu(int menu) override {
    Control().current_menu = static_cast<std::uint8_t>(menu);
  }
  bool RequestRename(Rename::Request request) override {
    if (Inventory().Weapon(request.weapon) == nullptr) {
      Refuse("rename request has no current inventory weapon");
      return false;
    }
    Rename::RequestLiveRename(request);
    return true;
  }

  void ResetEquipmentStats() override {
    Call(Framework::ResetLiveEquipmentStats);
  }
  void SetWeaponStats(ItemSelection weapon) override {
    SetStats(Framework::SetLiveWeaponStats, weapon,
             Items::InventoryTable::kWeapon);
  }
  void SetBladeStats(ItemSelection blade) override {
    SetStats(Framework::SetLiveBladeStats, blade,
             Items::InventoryTable::kBlade);
  }
  void SetGripStats(ItemSelection grip) override {
    SetStats(Framework::SetLiveGripStats, grip, Items::InventoryTable::kGrip);
  }
  void SetShieldStats(ItemSelection shield) override {
    SetStats(Framework::SetLiveShieldStats, shield,
             Items::InventoryTable::kShield);
  }
  void SetArmorStats(ItemSelection armor) override {
    SetStats(Framework::SetLiveArmorStats, armor,
             Items::InventoryTable::kArmor);
  }
  void SetGemStats(ItemSelection gem) override {
    SetStats(Framework::SetLiveGemStats, gem, Items::InventoryTable::kGem);
  }
  void SetEnabledStatPages(int pages) override {
    Call(Framework::SetLiveEnabledStatPages, pages);
  }
  void UpdateEquipmentStatPages(int command) override {
    Call(Framework::UpdateLiveEquipmentStatPages, command);
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  void SetRangeAndRisk(int range, int risk, int unused, int shown) override {
    Call(Framework::SetLiveRangeAndRisk, range, risk, unused, shown);
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  void SetPrimaryStats(int strength, int intelligence, int agility,
                       int shown) override {
    Call(Framework::SetLivePrimaryStats, strength, intelligence, agility,
         shown);
  }
  void UpdatePrimaryStatPanel(int command) override {
    Call(Framework::UpdateLivePrimaryStatPanel, command);
  }
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  void SetDpPp(int current_dp, int max_dp, int current_pp,
               int max_pp) override {
    Call(Framework::SetLiveDpPp, current_dp, max_dp, current_pp, max_pp);
  }
  void UpdateDpPpBars(int flags) override {
    Call(Framework::UpdateLiveDpPpBars, flags);
  }
  void SetEquipmentSubtype(int subtype) override {
    Framework::SessionEquipmentDetails().subtype =
        static_cast<std::uint8_t>(subtype);
  }
  void SetEquipmentStat(std::size_t index, int value) override {
    auto& stats = Framework::SessionEquipmentDetails().stats;
    if (index >= stats.size()) {
      Refuse("workshop equipment stat outside the details table");
      return;
    }
    stats[index] = static_cast<std::int16_t>(value);
  }
  void SetPrimaryStatValue(std::size_t index, int value) override {
    auto& primary = Framework::SessionEquipmentDetails().primary;
    if (index >= primary.size()) {
      Refuse("workshop primary stat outside the details table");
      return;
    }
    primary[index] = value;
  }

  std::span<const std::uint8_t> Menu12() override {
    if (VS::Menu::Framework::menu12Text == nullptr) {
      return {};
    }
    return {
        reinterpret_cast<const std::uint8_t*>(VS::Menu::Framework::menu12Text),
        Framework::kMenu12Bytes};
  }
  Framework::ItemRowsHost& ItemRows() override {
    static_cast<void>(Inventory());
    return rows_;
  }
  void SetTextInteger(std::size_t slot, int value) override {
    if (slot >= std::size(VS::Battle::stringContext.integers)) {
      Refuse("workshop text integer outside the string context");
      return;
    }
    VS::Battle::stringContext.integers[slot] = value;
  }

  Items::InventoryModel& Inventory() override { return Items::LiveInventory(); }
  void UnequipWeapon() override { Items::Inventory::UnequipLiveWeapon(); }
  void UnequipShield() override { Items::Inventory::UnequipLiveShield(); }
  void EquipWeapon(Items::ItemHandle weapon) override {
    Items::EquipLiveAshleyWeapon(weapon);
  }
  void EquipShield(Items::ItemHandle shield) override {
    Items::EquipLiveAshleyShield(shield);
  }
  void EquipArmor(int body_part, ItemSelection armor) override {
    Items::EquipLiveAshleyArmor(body_part, armor);
  }
  std::expected<MaterialBonuses, std::string> Materials() override {
    const auto* store = Content::DataStore::Get();
    const auto* materials = store != nullptr ? store->Materials() : nullptr;
    if (materials == nullptr) {
      return std::unexpected(
          "no native material catalog (run VS.Extract tables <dir>)");
    }
    MaterialBonuses bonuses{};
    for (std::size_t material = 0; material < bonuses.size(); ++material) {
      const auto& modifiers = materials->at(material);
      bonuses[material] = {.strength = modifiers.strength,
                           .intelligence = modifiers.intelligence,
                           .agility = modifiers.agility};
    }
    return bonuses;
  }
  int CurrentWorkshop() override {
    return VS::Field::LiveIsCurrentRoomWorkshop();
  }

  void StartRecipeLoad(RecipeKind kind) override;
  std::optional<bool> RecipeLoaded() override {
    if (!recipes_.pending) {
      return std::nullopt;
    }
    return true;
  }
  void ReleaseRecipeRequest() override;
  const RecipeBook* Recipes() override {
    return recipes_.book ? &*recipes_.book : nullptr;
  }
  void FreeRecipes() override { FreeRecipeBlock(recipes_); }

  std::optional<int> AshleySequenceModel() override {
    const VS::Actors::ActorRecord* const ashley = VS::Actors::actorRecords[0];
    if (ashley == nullptr) {
      return std::nullopt;
    }
    return ashley->sequence_model_id;
  }
  void ReleaseWeaponModel(int slot) override {
    Content::ReleaseLiveWeaponModel(slot);
  }
  std::optional<Content::ActorAssetTicket> QueueWeaponAnimations(
      int sequence_model) override {
    return Framework::SubmitLiveAshleyWeaponAnimations(sequence_model);
  }
  void UpdateAssetQueue() override { Content::UpdateLiveActorAssetQueue(); }
  Content::ActorAssetOutcome AssetOutcome(
      Content::ActorAssetTicket ticket) override {
    return Content::LiveActorAssetCompletion(ticket).outcome;
  }
  void ForgetAsset(Content::ActorAssetTicket ticket) override {
    Content::ForgetLiveActorAsset(ticket);
  }
  void ResetEquipmentPose() override {
    Framework::ResetLiveAshleyEquipmentPose();
  }
  int EquipmentModelLoadStep() override {
    return VS::Content::objectDataLoadStep;
  }
  void SetEquipmentModelLoadStep(int step) override {
    VS::Content::objectDataLoadStep = static_cast<std::uint8_t>(step);
  }

 private:
  template <typename Setter>
  void SetStats(Setter setter, ItemSelection item,
                Items::InventoryTable table) {
    auto& inventory = Inventory();
    if (item) {
      const auto checked = inventory.Check(*item);
      if (!checked) {
        Refuse(checked.error());
        return;
      }
      if (item->table != table) {
        Refuse("workshop statistics requested for another item kind");
        return;
      }
    }
    Framework::SessionShownItems().Show(inventory);
    Call(setter, item ? static_cast<int>(item->slot) + 1 : 0);
  }

  Framework::MenuControl& Control() {
    return framework_ != nullptr ? framework_->state.control
                                 : VS::Menu::Framework::SessionState().control;
  }

  template <typename Typed, typename Live>
  auto Route(Typed&& typed, Live&& live) -> std::invoke_result_t<Live> {
    if (framework_ == nullptr) {
      return std::invoke(std::forward<Live>(live));
    }
    return std::invoke(std::forward<Typed>(typed), *framework_);
  }

  // A call into code that re-enters the framework's Live entries.
  template <typename Function, typename... Arguments>
  auto Call(Function&& function, Arguments&&... arguments)
      -> std::invoke_result_t<Function, Arguments...> {
    return std::invoke(std::forward<Function>(function),
                       std::forward<Arguments>(arguments)...);
  }

  RecipeStore& recipes_;
  Framework::Context* framework_;
  Framework::LiveItemRowsHost rows_;
};

// decomp: MENUC.PRG loadSyd (src/MENU/MENUC.PRG/168.c:2666; was _loadSyd), its
// request: the kind's book from the loaded workshop recipe tables.
void LiveHost::StartRecipeLoad(RecipeKind kind) {
  const auto index = static_cast<std::size_t>(kind);
  if (index >= kRecipeKindCount) {
    Refuse("recipe book outside blade, shield and armor");
    return;
  }
  if (recipes_.pending) {
    Refuse("recipe book load while the previous load was pending");
    return;
  }
  if (recipes_.book) {
    // The original replaced _sydData and lost the earlier block.
    Refuse("recipe book load while the previous book was held; freed it");
    FreeRecipeBlock(recipes_);
  }
  const Content::DataStore* const store = Content::DataStore::Get();
  const Content::WorkshopRecipeCatalog* const catalog =
      store != nullptr ? store->WorkshopRecipes() : nullptr;
  if (catalog == nullptr) {
    Refuse(
        "no workshop recipe tables are loaded (run VS.Extract tables "
        "<datadir>)");
    return;
  }
  auto built = BuildRecipeBook(catalog->Of(
      static_cast<Content::WorkshopKind>(std::to_underlying(kind))));
  if (!built) {
    Refuse(built.error());
    return;
  }
  recipes_.kind = kind;
  recipes_.pending = std::move(*built);
}

void LiveHost::ReleaseRecipeRequest() {
  if (!recipes_.pending) {
    Refuse("recipe book released without a pending load");
    return;
  }
  recipes_.book = std::move(recipes_.pending);
  recipes_.pending.reset();
}

template <typename Call>
int RunWithLiveHost(Session& session, Framework::Context* framework,
                    const Call& call) {
  LiveHost host(session.recipes, framework);
  Context ctx{.state = session.state, .host = host};
  return call(ctx);
}

[[noreturn]] void FailDraftCleanup(const char* reason) {
  std::fputs("menu.setup: unfinished inventory cleanup failed: ", stderr);
  std::fputs(reason, stderr);
  std::fputc('\n', stderr);
  std::abort();
}

void CancelDrafts(State& state) {
  auto& inventory = Items::LiveInventoryOwner();
  if (!inventory) return;
  if (state.assembly.weapon &&
      inventory->Weapon(*state.assembly.weapon) != nullptr) {
    const auto cancelled = inventory->Disassemble(*state.assembly.weapon);
    if (!cancelled) FailDraftCleanup(cancelled.error().c_str());
  }
  const auto& attachment = state.gem_attachment;
  const auto item = attachment.screen.item;
  if (!attachment.active || !item || !inventory->Check(*item)) return;
  const auto* weapon = inventory->Weapon(*item);
  const auto* shield = inventory->Shield(*item);
  const bool equipped = (weapon != nullptr && weapon->equipped) ||
                        (shield != nullptr && shield->equipped);
  const auto restored = inventory->SetGems(
      *item, {attachment.target.begin(), attachment.target.end()});
  if (!restored) {
    FailDraftCleanup(restored.error().c_str());
  }
  if (equipped && VS::Battle::characterState != nullptr &&
      VS::Battle::characterState->stats != nullptr) {
    if (attachment.screen.is_shield) {
      Items::EquipLiveAshleyShield(*item);
    } else {
      Items::EquipLiveAshleyWeapon(*item);
    }
  }
}
}  // namespace

Session::~Session() {
  if (state.equipment_reload_ticket != Content::ActorAssetTicket::kNone) {
    Content::ForgetLiveActorAsset(state.equipment_reload_ticket);
  }
  try {
    CancelDrafts(state);
  } catch (const std::bad_alloc&) {
    FailDraftCleanup("out of memory");
  }
}

// decomp: MENUC.PRG vs_menuC_exec (src/MENU/MENUC.PRG/168.c:4554)
int UpdateLiveSetup(Session& session, std::uint8_t& step) {
  return RunWithLiveHost(session, nullptr,
                         [&step](Context& ctx) { return Update(ctx, step); });
}

int UpdateLiveOwnedSetup(Framework::Context& framework, Session& session,
                         std::uint8_t& step) {
  return RunWithLiveHost(session, &framework,
                         [&step](Context& ctx) { return Update(ctx, step); });
}

int RunLiveSetup(Session& session, const std::function<int(Context&)>& call) {
  return RunWithLiveHost(session, nullptr, call);
}
}  // namespace VS::Menu::Setup
