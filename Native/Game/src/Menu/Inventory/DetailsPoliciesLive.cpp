#include "Menu/Inventory/DetailsPoliciesLive.hpp"

#include <cstddef>
#include <cstdlib>

#include "Core/Diagnostics.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Input/Pad.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/DetailInputLive.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Inventory/DetailsPolicies.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Sounds.hpp"

namespace VS::Menu::Inventory {
namespace {
constexpr std::size_t kIndexedCategories = Items::kItemCategoryCount - 1;

[[noreturn]] void Refuse(const char* reason) {
  VS::Core::Errorf("menu.inventory", "Inventory details refused: %s", reason);
  std::abort();
}

// The detail policies on a screen's framework context.
class LiveWorld final : public Framework::LiveDetailInputWorld<DetailsWorld> {
 public:
  explicit LiveWorld(Framework::Context& framework, int category = -1)
      : framework_(framework), category_(category) {}

  std::int32_t ItemCount() override {
    RequireCategory(Items::kItemCategoryCount);
    return Items::Inventory::CountLiveItems(category_, nullptr);
  }
  void RememberPage(CursorMemory memory) override {
    RequireCategory(kIndexedCategories);
    auto& cursor =
        VS::Menu::Framework::SessionMenuMemory()
            .inventory_cursors.positions[static_cast<std::size_t>(category_)];
    cursor.row = memory.row;
    cursor.page = memory.page;
  }
  std::span<const std::uint8_t> DisplayOrder() override {
    RequireCategory(kIndexedCategories);
    const auto index = static_cast<std::size_t>(category_);
    const auto* order = VS::Menu::Inventory::CategoryOrders()[index];
    if (order == nullptr) {
      Inventory::Refuse("missing current inventory display order");
    }
    return {order, Items::kCategoryCapacities[index]};
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    VS::Core::Errorf("menu.inventory", "Inventory details refused: %.*s",
                     static_cast<int>(reason.size()), reason.data());
    std::abort();
  }
  void ClearRows() override {
    RequireLiveDetailRows();
    Framework::ClearMenuExcept(framework_, Framework::kNoRow);
  }
  Framework::MenuRow& Row(DetailRowId row) override {
    RequireLiveDetailRow(row);
    return Framework::MenuItem(framework_, row.index);
  }
  void SetPreviewLayout(PreviewLayout layout) override {
    VS::Menu::Inventory::AshleyPreview().render_state =
        static_cast<int>(layout);
  }
  void SetCategoryVisibility(std::uint8_t visibility) override {
    VS::Menu::Inventory::itemCategoryIconsEnabled =
        static_cast<std::uint8_t>(visibility);
  }
  void SetCommandVisibility(std::uint8_t visibility) override {
    VS::Menu::Inventory::statusCommandState =
        static_cast<std::uint8_t>(visibility);
  }
  void ContinueTransition(DetailRowId row) override {
    RequireLiveDetailRow(row);
    Framework::ContinueItemDetailsTransition(framework_, row.index);
  }
  void ShowStatPages(std::int32_t pages) override {
    Framework::UpdateOwnedEquipmentStatPages(framework_, pages);
  }
  void MovePrimaryStats(StatPanelMotion motion) override {
    Framework::UpdateOwnedPrimaryStatPanel(framework_,
                                           static_cast<int>(motion));
  }
  void PlayLeaveSound() override { Menu::PlayLeaveSound(); }
  void PlayInvalidSound() override { Menu::PlayInvalidSound(); }
  void DismissCommandRow() override {
    RequireLiveDetailRows();
    Framework::FlyOutRowLeft(framework_, -1);
  }
  void SetHeaderPlacement(CategoryHeaderPlacement placement) override {
    VS::Menu::Inventory::selectedItemCategoryIconOnTop =
        static_cast<std::uint8_t>(placement);
  }
  void SetBattleReturnIntent(BattleReturnIntent intent) override {
    VS::Menu::Inventory::exitToBattle =
        intent == BattleReturnIntent::kBattle ? Input::Triangle : 0;
  }
  void HideDpPpBars() override {
    Framework::UpdateLiveDpPpBars(Framework::dp_pp_bars::kSlideOut);
  }

 private:
  void RequireCategory(std::size_t count) const {
    if (category_ < 0 || static_cast<std::size_t>(category_) >= count) {
      Inventory::Refuse("detail category outside the inventory tables");
    }
  }
  Framework::Context& framework_;
  int category_;
};
}  // namespace

void RequireLiveDetailRows() {
  if (VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    Refuse("missing menu row workspace");
  }
}

void RequireLiveDetailRow(DetailRowId row) {
  RequireLiveDetailRows();
  if (row.index < 0 ||
      static_cast<std::size_t>(row.index) >= Framework::kRowCount) {
    Refuse("detail row outside the menu row workspace");
  }
}

// decomp: _toggleMenuUi (src/MENU/_toggleUi.h:9-14).
void SetLivePanelVisibility(char visibility) {
  PanelVisibility panels;
  SetPanelVisibility(panels, static_cast<std::uint8_t>(visibility));
  VS::Menu::Inventory::secondaryTitleEnabled =
      static_cast<std::uint8_t>(panels.secondary_title);
  VS::Menu::Inventory::itemCategoryIconsEnabled =
      static_cast<std::uint8_t>(panels.category_icons);
  VS::Menu::Inventory::statusCommandState =
      static_cast<std::uint8_t>(panels.status_command);
}

// decomp: itemPaging (src/MENU/items0.h:15-41; was _itemPaging).
int PollLiveDetailsPaging(int category, int page) {
  return Framework::WithLiveContext([&](Framework::Context& framework) {
    return PollOwnedDetailsPaging(framework, category, page);
  });
}

int PollOwnedDetailsPaging(Framework::Context& framework, int category,
                           int page) {
  LiveWorld world(framework, category);
  return PollDetailsPaging(world, DetailPage{page}).index;
}

// decomp: startMenuTransition (src/MENU/items0.h:87-102; was
// _startMenuTransition).
void BeginLiveDetailsTransition(int selected_row) {
  Framework::WithLiveContext([selected_row](Framework::Context& framework) {
    BeginOwnedDetailsTransition(framework, selected_row);
  });
}

void BeginOwnedDetailsTransition(Framework::Context& framework,
                                 int selected_row) {
  LiveWorld world(framework);
  BeginDetailsTransition(world, DetailRowId{selected_row});
}

// decomp: initMenuLayout (src/MENU/items1.h:26-35; was _initMenuLayout).
void InitializeLiveDetailsLayout(int selected_row, int stat_pages) {
  Framework::WithLiveContext([&](Framework::Context& framework) {
    InitializeOwnedDetailsLayout(framework, selected_row, stat_pages);
  });
}

void InitializeOwnedDetailsLayout(Framework::Context& framework,
                                  int selected_row, int stat_pages) {
  LiveWorld world(framework);
  InitializeDetailsLayout(world, DetailRowId{selected_row}, stat_pages);
}

// decomp: getItemIndex (src/MENU/items1.h:59-66; was _getItemIndex).
int SelectLiveDetailsItem(int category, int page) {
  return Framework::WithLiveContext([&](Framework::Context& framework) {
    return SelectOwnedDetailsItem(framework, category, page);
  });
}

int SelectOwnedDetailsItem(Framework::Context& framework, int category,
                           int page) {
  LiveWorld world(framework, category);
  return SelectDetailsItem(world, DetailPage{page}).one_based;
}

// decomp: exitStatusView (src/MENU/items1.h:79-93; was _exitStatusView).
void ExitLiveDetailsView(int clear_dp_pp) {
  Framework::WithLiveContext([clear_dp_pp](Framework::Context& framework) {
    ExitOwnedDetailsView(framework, clear_dp_pp);
  });
}

void ExitOwnedDetailsView(Framework::Context& framework, int clear_dp_pp) {
  LiveWorld world(framework);
  ExitDetailsView(world, clear_dp_pp != 0);
}
}  // namespace VS::Menu::Inventory
