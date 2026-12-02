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
#include "Input/ControllerLiveState.hpp"
#include "Input/Pad.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/DetailDispatchLiveSupport.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/EquipmentDetailControllersLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemDetailDispatch.hpp"
#include "Menu/Inventory/ItemDetailLiveSupport.hpp"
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

void RequireRows() {
  if (VS::Menu::Framework::menuItems == nullptr) {
    Refuse("missing menu row workspace");
  }
}

void RequireRow(DetailRowId row) {
  RequireRows();
  if (row.index < 0 ||
      static_cast<std::size_t>(row.index) >= Framework::kRowCount) {
    Refuse("item detail row outside its menu workspace");
  }
}

Framework::MenuRow& Row(DetailRowId row) {
  RequireRow(row);
  return Framework::LiveMenuRow(row.index);
}

template <typename Record, std::size_t Count>
Record& Referenced(std::array<Record, Count>& table, InventorySlot slot) {
  if (slot.one_based == 0 || slot.one_based > Count) {
    Refuse("item detail reference outside its inventory table");
  }
  return table[slot.one_based - 1];
}

template <typename Record, std::size_t Count>
void RequireBoundTable(const Record* bound,
                       const std::array<Record, Count>& table) {
  if (bound != table.data()) {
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
  if (buffer && VS::Menu::Framework::stringBuf == nullptr) {
    Refuse("missing current item description workspace");
  }
}

class LiveItemWorld final : public LiveDetailWorld<ItemDetailWorld> {
 public:
  explicit LiveItemWorld(Category category)
      : LiveDetailWorld(RequireRows), category_(category) {}

  InventorySlot CurrentItem(DetailPage page) override {
    const std::span<const std::uint8_t> order =
        category_ == Category::kArmor
            ? std::span<const std::uint8_t>{VS::Items::inventoryIndices.armor}
            : std::span<const std::uint8_t>{VS::Items::inventoryIndices.gems};
    if (page.index < 0 ||
        static_cast<std::size_t>(page.index) >= order.size()) {
      Refuse("current item detail page outside its direct display order");
    }
    return InventorySlot{order[static_cast<std::size_t>(page.index)]};
  }
  void SetStatistics(InventorySlot slot) override {
    if (category_ == Category::kArmor) {
      if (slot.one_based != 0) {
        RequireBoundTable(VS::Menu::Framework::armor,
                          VS::Items::inventory.armor);
        const auto armor = Referenced(VS::Items::inventory.armor, slot);
        if (armor.limb >= 1 && armor.limb <= Items::kLimbCount &&
            (VS::Battle::characterState == nullptr ||
             VS::Battle::characterState->stats == nullptr)) {
          Refuse("missing equipped limb armor statistics");
        }
      }
      Framework::SetLiveArmorStats(slot.one_based);
    } else {
      RequireBoundTable(VS::Menu::Framework::gems, VS::Items::inventory.gems);
      (void)Referenced(VS::Items::inventory.gems, slot);
      Framework::SetLiveGemStats(slot.one_based);
    }
  }
  bool ArmorShowsDp(InventorySlot slot) override {
    return Referenced(VS::Items::inventory.armor, slot).category !=
           kAccessoryCategory;
  }
  void OpenDpBar() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kDp);
  }
  void Exit(bool clear_dp_pp) override {
    ExitLiveDetailsView(clear_dp_pp ? 1 : 0);
  }
  void SetBattleReturnIntent(BattleReturnIntent intent) override {
    VS::Menu::Inventory::exitToBattle =
        intent == BattleReturnIntent::kBattle ? Input::Triangle : 0;
  }
  DetailPage PollPaging(DetailPage page) override {
    return {PollLiveDetailsPaging(static_cast<int>(category_), page.index)};
  }
  InventorySlot SelectItem(DetailPage page) override {
    return {static_cast<std::uint8_t>(
        SelectLiveDetailsItem(static_cast<int>(category_), page.index))};
  }
  DetailRowView FormatItem(InventorySlot slot) override {
    std::array<char*, 2> text{};
    int row_type = 0;
    char* const buffer = VS::Menu::Framework::stringBuf;
    const std::span<char> borrowed_buffer{
        buffer, buffer == nullptr ? 0 : Framework::kStringBufferBytes};
    if (category_ == Category::kArmor) {
      auto& record = Referenced(VS::Items::inventory.armor, slot);
      const auto armor = record;
      if (armor.category == 0 || armor.category > kAccessoryCategory) {
        Refuse("used armor row category outside its help entries");
      }
      RequireRowText(armor.category != kAccessoryCategory);
      Framework::FormatLiveInventoryArmorRow(&record, text.data(), &row_type,
                                             buffer);
    } else {
      auto& record = Referenced(VS::Items::inventory.gems, slot);
      RequireRowText(true);
      Framework::FormatLiveGemRow(&record, text.data(), &row_type, buffer);
    }
    return {.name = TextView(text[0], borrowed_buffer),
            .description = TextView(text[1], borrowed_buffer),
            .row_type = static_cast<std::uint32_t>(row_type)};
  }
  void ChangePage(DetailRowId row, const DetailRowView& text,
                  DetailPage page) override {
    RequireRow(row);
    std::array<char*, 2> borrowed{text.name.data(), text.description.data()};
    Framework::UpdateLiveItemDetailsSelection(row.index, borrowed.data(),
                                              text.row_type, page.index);
  }

 private:
  Category category_;
};

class LiveIconWorld final : public CategoryIconWorld {
 public:
  std::uint8_t CurrentCategory() override {
    return VS::Menu::Framework::menuMemory.inventory_cursors.category;
  }
  void DrawListTabNavigation() override {
    RequireFrame(true);
    Framework::DrawLiveTabNavigation(0);
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(kCategoryHeaderRow);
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
};

class LiveDispatcherWorld final
    : public Framework::LiveDetailDispatcherWorld<ItemDetailDispatcherWorld,
                                                  RequireRows, RequireFrame> {
  using Base = Framework::LiveDetailDispatcherWorld<ItemDetailDispatcherWorld,
                                                    RequireRows, RequireFrame>;

 public:
  LiveDispatcherWorld() : Base("used detail cursor outside its elements") {}
  void SetHeaderPlacement(DetailHeaderPlacement placement) override {
    VS::Menu::Inventory::selectedItemCategoryIconOnTop =
        static_cast<std::uint8_t>(placement);
  }
  void SetBattleReturnIntent(BattleReturnIntent intent) override {
    VS::Menu::Inventory::exitToBattle =
        intent == BattleReturnIntent::kBattle ? Input::Triangle : 0;
  }
  Framework::MenuRow& CategoryHeader() override {
    return Row(kCategoryHeaderRow);
  }
  void SetCommand(DetailCommand command) override {
    Framework::SetLiveDetailCommand(command == DetailCommand::kMenu);
  }
  std::int32_t RunController(
      Category category, std::optional<DetailSelection> selection) override {
    const int command = ControllerCommand(selection);
    static constexpr std::array kControllers{
        UpdateLiveWeaponDetails, UpdateLiveBladeDetails, UpdateLiveGripDetails,
        UpdateLiveShieldDetails, UpdateLiveArmorDetails, UpdateLiveGemDetails};
    const auto result = Framework::RunLiveDetailController(
        static_cast<std::uint8_t>(category), command, kControllers);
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
  LiveIconWorld world;
  DrawItemCategoryIcons(world, animation_step, highlight_selected);
}

// decomp: armorStatusView (src/MENU/items1.h:469-549; was _armorStatusView).
int UpdateLiveArmorDetails(int item_info) {
  LiveItemWorld world(Category::kArmor);
  return UpdateArmorDetails(armorState, world, Selection(item_info));
}

// decomp: gemStatusView (src/MENU/items1.h:559-635; was _gemStatusView).
int UpdateLiveGemDetails(int item_info) {
  LiveItemWorld world(Category::kGem);
  return UpdateGemDetails(gemState, world, Selection(item_info));
}

// decomp: itemStatusDispatcher (src/MENU/items1.h:645-693; was
// _itemStatusDispatcher).
int UpdateLiveItemDetails(int item_info) {
  LiveDispatcherWorld world;
  return UpdateItemDetails(detailDispatcher, world, DispatchEntry(item_info));
}

void ResetLiveItemDetailDispatch() {
  armorState = {};
  gemState = {};
  detailDispatcher = {};
}
}  // namespace VS::Menu::Inventory
