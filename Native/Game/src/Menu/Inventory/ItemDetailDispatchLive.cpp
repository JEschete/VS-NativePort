#include "Menu/Inventory/ItemDetailDispatchLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>

#include "Battle/Actor.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Input/Actions.hpp"
#include "Input/Pad.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/DetailDispatchLiveSupport.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentDetailControllersLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemDetailDispatch.hpp"
#include "Menu/Inventory/ItemDetailLiveSupport.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPrimitives.hpp"

namespace VS::Menu::Inventory {
namespace {
using Category = Items::ItemCategory;
constexpr std::uint8_t kAccessoryCategory = 7;
constexpr std::uint32_t kSelectionRowShift = 8;
constexpr std::uint32_t kDispatchCategoryShift = 4;
constexpr std::uint32_t kDispatchCategoryMask = 0xF;
constexpr std::uint32_t kNonzeroSelectionMarker = 1U << 16;
constexpr std::int32_t kIconSize = 16;
constexpr std::uint32_t kFirstIconU = 120;
constexpr std::uint32_t kIconV = 128;
constexpr std::uint32_t kTextureVShift = 8;
constexpr std::uint32_t kSelectedIconPalette = 0x37FD0000;
constexpr std::uint32_t kIdleIconPalette = 0x37FE0000;
EquipmentDetailState armorState;
EquipmentDetailState gemState;
ItemDetailDispatcherState detailDispatcher;

[[noreturn]] void Refuse(const char* reason) {
  VS::Core::Errorf("menu.inventory", "Item details refused: %s", reason);
  std::abort();
}

Framework::MenuRow& Row(Framework::Context& framework, DetailRowId row) {
  RequireLiveDetailRow(row);
  return Framework::MenuItem(framework, row.index);
}

Items::ItemHandle Referenced(Category category, InventorySlot slot) {
  const auto item = Items::Inventory::ReferenceItem(Items::LiveInventory(),
                                                    category, slot.one_based);
  if (!item) Refuse(item.error().c_str());
  return *item;
}

void RequireInventoryShown() {
  if (!VS::Menu::Framework::SessionShownItems().Shows(Items::LiveInventory())) {
    Refuse("item detail table is not the current inventory");
  }
}

void RequireFrame(bool overlay) {
  if (VS::Render::FrameScratchpad().primitive_cursor == nullptr ||
      (overlay ? VS::Render::FrameScratchpad().overlay_ordering_table
               : VS::Render::FrameScratchpad().ordering_table) == nullptr) {
    Refuse("missing current item detail presentation frame");
  }
}

std::optional<DetailSelection> Selection(int item_info) {
  if (item_info == 0) {
    return std::nullopt;
  }
  const auto command = static_cast<std::uint32_t>(item_info);
  return DetailSelection{
      DetailRowId{static_cast<std::uint8_t>(command >> kSelectionRowShift)},
      DetailPage{static_cast<std::uint8_t>(command - 1)}};
}

int ControllerCommand(std::optional<DetailSelection> selection) {
  if (!selection) {
    return 0;
  }
  const auto item = selection.value();
  const auto page =
      static_cast<std::uint8_t>(Core::Math::WrappingAdd(item.page.index, 1));
  const auto command =
      (static_cast<std::uint32_t>(static_cast<std::uint8_t>(item.row.index))
       << kSelectionRowShift) |
      page;
  // A nonzero original command can have zero in both stored entry bytes.
  return static_cast<int>(command != 0 ? command : kNonzeroSelectionMarker);
}

std::optional<DetailDispatchEntry> DispatchEntry(int item_info) {
  if (item_info == 0) {
    return std::nullopt;
  }
  return DetailDispatchEntry{
      static_cast<Category>(static_cast<std::uint32_t>(item_info) &
                            kDispatchCategoryMask),
      Selection(item_info >> kDispatchCategoryShift)};
}

std::span<char> TextView(char* text, std::span<char> borrowed_buffer) {
  if (text == nullptr) {
    Refuse("formatter did not supply a used item row text");
  }
  if (auto view = FindLiveItemDetailText(text, borrowed_buffer);
      !view.empty()) {
    return view;
  }
  Refuse("formatter item row text is outside its current owners");
}

void RequireRowText(bool buffer) {
  if (VS::Menu::Framework::itemHelp == nullptr ||
      VS::Menu::Framework::ItemNames() == nullptr) {
    Refuse("missing current item help or name text");
  }
  if (buffer && VS::Menu::Framework::SessionWorkspace().strings.empty()) {
    Refuse("missing current item description workspace");
  }
}

class LiveItemWorld final : public LiveDetailWorld<ItemDetailWorld> {
 public:
  LiveItemWorld(Framework::Context& framework, Category category)
      : LiveDetailWorld(framework, RequireLiveDetailRows),
        category_(category) {}

  InventorySlot CurrentItem(DetailPage page) override {
    const auto order = CategoryOrder(category_);
    if (page.index < 0 ||
        static_cast<std::size_t>(page.index) >= order.size()) {
      Refuse("current item detail page outside its direct display order");
    }
    return InventorySlot{order[static_cast<std::size_t>(page.index)]};
  }
  void SetStatistics(InventorySlot slot) override {
    if (category_ == Category::kArmor) {
      if (slot.one_based != 0) {
        RequireInventoryShown();
        const auto* armor =
            Items::LiveInventory().Armor(Referenced(category_, slot));
        if (armor == nullptr) Refuse("armor instance is missing");
        if (armor->worn_limb >= 1 && armor->worn_limb <= Items::kLimbCount &&
            (VS::Battle::characterState == nullptr ||
             VS::Battle::characterState->stats == nullptr)) {
          Refuse("missing equipped limb armor statistics");
        }
      }
      Framework::SetLiveArmorStats(slot.one_based);
    } else {
      RequireInventoryShown();
      (void)Referenced(category_, slot);
      Framework::SetLiveGemStats(slot.one_based);
    }
  }
  bool ArmorShowsDp(InventorySlot slot) override {
    const auto* armor =
        Items::LiveInventory().Armor(Referenced(Category::kArmor, slot));
    if (armor == nullptr) Refuse("armor instance is missing");
    return armor->category != kAccessoryCategory;
  }
  void OpenDpBar() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kDp);
  }
  void Exit(bool clear_dp_pp) override {
    ExitOwnedDetailsView(FrameworkContext(), clear_dp_pp ? 1 : 0);
  }
  void SetBattleReturnIntent(BattleReturnIntent intent) override {
    VS::Menu::Inventory::exitToBattle =
        intent == BattleReturnIntent::kBattle ? Input::Triangle : 0;
  }
  DetailPage PollPaging(DetailPage page) override {
    return {PollOwnedDetailsPaging(FrameworkContext(),
                                   static_cast<int>(category_), page.index)};
  }
  InventorySlot SelectItem(DetailPage page) override {
    return {static_cast<std::uint16_t>(SelectOwnedDetailsItem(
        FrameworkContext(), static_cast<int>(category_), page.index))};
  }
  DetailRowView FormatItem(InventorySlot slot) override {
    std::array<char*, 2> text{};
    int row_type = 0;
    const std::span<char> borrowed_buffer =
        VS::Menu::Framework::SessionWorkspace().strings;
    char* const buffer = borrowed_buffer.data();
    if (category_ == Category::kArmor) {
      const auto* armor =
          Items::LiveInventory().Armor(Referenced(category_, slot));
      if (armor == nullptr) Refuse("armor instance is missing");
      if (armor->category == 0 || armor->category > kAccessoryCategory) {
        Refuse("used armor row category outside its help entries");
      }
      RequireRowText(armor->category != kAccessoryCategory);
      Framework::FormatLiveInventoryArmorRow(armor, text.data(), &row_type,
                                             buffer);
    } else {
      const auto* gem = Items::LiveInventory().Gem(Referenced(category_, slot));
      if (gem == nullptr) Refuse("gem instance is missing");
      RequireRowText(true);
      Framework::FormatLiveGemRow(gem, text.data(), &row_type, buffer);
    }
    return {.name = TextView(text[0], borrowed_buffer),
            .description = TextView(text[1], borrowed_buffer),
            .row_type = static_cast<std::uint32_t>(row_type)};
  }
  void ChangePage(DetailRowId row, const DetailRowView& text,
                  DetailPage page) override {
    RequireLiveDetailRow(row);
    const Framework::RowText bounded{
        {reinterpret_cast<const std::uint8_t*>(text.name.data()),
         text.name.size()},
        {reinterpret_cast<const std::uint8_t*>(text.description.data()),
         text.description.size()}};
    Framework::UpdateItemDetailsSelection(FrameworkContext(), row.index,
                                          bounded, text.row_type, page.index);
  }

 private:
  Category category_;
};

class LiveIconWorld final : public CategoryIconWorld {
 public:
  explicit LiveIconWorld(Framework::Context& framework)
      : framework_(framework) {}

  std::uint8_t CurrentCategory() override {
    return VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category;
  }
  void DrawListTabNavigation() override {
    RequireFrame(true);
    Framework::DrawTabNavigation(framework_, 0);
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(framework_, kCategoryHeaderRow);
  }
  void DrawIcon(CategoryIcon icon) override {
    RequireFrame(icon.overlay);
    const auto xy = static_cast<int>(Framework::PackXy(icon.x, icon.y));
    const auto size = static_cast<int>(Framework::PackXy(kIconSize, kIconSize));
    auto* packet = icon.overlay
                       ? Render::QueueLiveDefaultSprite(size, xy)
                       : Render::QueueLiveSpriteWithTexturePage(
                             Render::kDefaultSpriteBrightness, xy, size,
                             static_cast<std::uint32_t*>(
                                 VS::Render::FrameScratchpad().ordering_table));
    packet[Render::kSpriteTextureWord] =
        (kFirstIconU + icon.category * kIconSize) | (kIconV << kTextureVShift) |
        (icon.selected_palette ? kSelectedIconPalette : kIdleIconPalette);
  }

 private:
  Framework::Context& framework_;
};

class LiveDispatcherWorld final
    : public Framework::LiveDetailDispatcherWorld<
          ItemDetailDispatcherWorld, RequireLiveDetailRows, RequireFrame> {
  using Base =
      Framework::LiveDetailDispatcherWorld<ItemDetailDispatcherWorld,
                                           RequireLiveDetailRows, RequireFrame>;

 public:
  explicit LiveDispatcherWorld(Framework::Context& framework)
      : Base(framework, "used detail cursor outside its elements") {}
  void SetHeaderPlacement(DetailHeaderPlacement placement) override {
    VS::Menu::Inventory::selectedItemCategoryIconOnTop =
        static_cast<std::uint8_t>(placement);
  }
  void SetBattleReturnIntent(BattleReturnIntent intent) override {
    VS::Menu::Inventory::exitToBattle =
        intent == BattleReturnIntent::kBattle ? Input::Triangle : 0;
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(FrameworkContext(), kCategoryHeaderRow);
  }
  void SetCommand(DetailCommand command) override {
    Framework::SetOwnedDetailCommand(FrameworkContext(),
                                     command == DetailCommand::kMenu);
  }
  std::int32_t RunController(
      Category category, std::optional<DetailSelection> selection) override {
    const int command = ControllerCommand(selection);
    static constexpr std::array<Framework::OwnedDetailController, 6>
        kControllers{UpdateOwnedWeaponDetails, UpdateOwnedBladeDetails,
                     UpdateOwnedGripDetails,   UpdateOwnedShieldDetails,
                     UpdateOwnedArmorDetails,  UpdateOwnedGemDetails};
    const auto result = Framework::RunOwnedDetailController(
        FrameworkContext(), static_cast<std::uint8_t>(category), command,
        kControllers);
    if (!result.has_value()) {
      Inventory::Refuse("detail dispatcher category outside its controllers");
    }
    return result.value();
  }
  bool ReturnsToBattle() override {
    return VS::Menu::Inventory::exitToBattle != 0;
  }
  void SetCategoryVisibility(std::uint8_t visibility) override {
    VS::Menu::Inventory::itemCategoryIconsEnabled =
        static_cast<std::uint8_t>(visibility);
  }
  void SetCommandVisibility(std::uint8_t visibility) override {
    VS::Menu::Inventory::statusCommandState =
        static_cast<std::uint8_t>(visibility);
  }
  void SetPreviewLayout(PreviewLayout layout) override {
    VS::Menu::Inventory::AshleyPreview().render_state =
        static_cast<int>(layout);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    VS::Core::Errorf("menu.inventory", "Item details refused: %.*s",
                     static_cast<int>(reason.size()), reason.data());
    std::abort();
  }
};
}  // namespace

// decomp: renderItemCategory (src/MENU/items0.h:46-81; was
// _renderItemCategory).
void DrawLiveItemCategoryIcons(int animation_step, int highlight_selected) {
  Framework::WithLiveContext([&](Framework::Context& framework) {
    DrawOwnedItemCategoryIcons(framework, animation_step, highlight_selected);
  });
}

void DrawOwnedItemCategoryIcons(Framework::Context& framework,
                                int animation_step, int highlight_selected) {
  LiveIconWorld world(framework);
  DrawItemCategoryIcons(world, animation_step, highlight_selected);
}

// decomp: armorStatusView (src/MENU/items1.h:469-549; was _armorStatusView).
int UpdateLiveArmorDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedArmorDetails(framework, item_info);
  });
}

int UpdateOwnedArmorDetails(Framework::Context& framework, int item_info) {
  LiveItemWorld world(framework, Category::kArmor);
  return UpdateArmorDetails(armorState, world, Selection(item_info));
}

// decomp: gemStatusView (src/MENU/items1.h:559-635; was _gemStatusView).
int UpdateLiveGemDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedGemDetails(framework, item_info);
  });
}

int UpdateOwnedGemDetails(Framework::Context& framework, int item_info) {
  LiveItemWorld world(framework, Category::kGem);
  return UpdateGemDetails(gemState, world, Selection(item_info));
}

// decomp: itemStatusDispatcher (src/MENU/items1.h:645-693; was
// _itemStatusDispatcher).
int UpdateLiveItemDetails(int item_info) {
  return Framework::WithLiveContext([item_info](Framework::Context& framework) {
    return UpdateOwnedItemDetailDispatch(framework, item_info);
  });
}

int UpdateOwnedItemDetailDispatch(Framework::Context& framework,
                                  int item_info) {
  LiveDispatcherWorld world(framework);
  return UpdateItemDetails(detailDispatcher, world, DispatchEntry(item_info));
}

void ResetLiveItemDetailDispatch() {
  armorState = {};
  gemState = {};
  detailDispatcher = {};
}
}  // namespace VS::Menu::Inventory
