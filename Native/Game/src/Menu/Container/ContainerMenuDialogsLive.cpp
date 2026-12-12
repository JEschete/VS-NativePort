#include "Menu/Container/ContainerMenuDialogsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>

#include "Audio/SfxLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ContainerMenuDialogs.hpp"
#include "Menu/Container/ContainerSortingLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"

namespace VS::Menu::container {
namespace {
constexpr std::size_t kMaximumActions = 24;
constexpr int kInformationBox = 7;
constexpr int kQuantityRow = 34;
constexpr int kQuantityY = 130;
constexpr int kQuantityWidth = 126;
constexpr int kQuantityFont = 5;
constexpr int kDiscardSound = 126;
constexpr int kDiscardSoundArgument = 28;
constexpr unsigned kCategoryShift = 12;
constexpr unsigned kKindShift = 16;
constexpr std::uint32_t kCategoryMask = 15;
constexpr std::uint8_t kTransferControls = 5;
SortMenuState sortMenu;
DiscardMenuState discardMenu;
// The discard dialog's presentation lasts while MENUD.PRG stays loaded; the
// dialogs' other state is the module's BSS, which a reload keeps.
struct DialogProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuD};
  DiscardPresentation discard_presentation{};
};
TransferConfirmationState transferMenu;

[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.container", "Container dialog refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

void RequireRows() {
  if (VS::Menu::Framework::SessionWorkspace().rows.empty()) {
    Refuse("missing current container dialog menu rows");
  }
}

void RequirePresentationFrame() {
  if (VS::Render::FrameScratchpad().primitive_cursor == nullptr ||
      Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0) ==
          nullptr) {
    Refuse("missing current container dialog presentation frame");
  }
}

// Runs on the screen's framework context when one is given; otherwise
// through the Live entries.
class LiveMenuDialogWorld final : public MenuDialogWorld,
                                  public ItemRowRestoreWorld {
 public:
  explicit LiveMenuDialogWorld(Framework::Context* framework = nullptr)
      : framework_(framework) {}

  std::int32_t RowsReady() override {
    RequireRows();
    if (framework_ != nullptr) {
      return Framework::AreMenuRowsIdle(*framework_) ? 1 : 0;
    }
    return Framework::AreLiveMenuRowsIdle();
  }
  void InitializeInformationBox() override {
    VS::Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
  }
  bool InformationDone() override {
    return textBoxes[kInformationBox].flags.done != 0;
  }
  std::span<const std::uint8_t> HelpText() override {
    Framework::LiveItemRowsHost texts(framework_);
    return texts.HelpText();
  }
  std::span<const std::uint8_t> ContainerText() override {
    return {reinterpret_cast<const std::uint8_t*>(menuText), sizeof menuText};
  }
  void SetInformation(std::span<const std::uint8_t> text) override {
    if (framework_ != nullptr) {
      Framework::SetInformationMessage(*framework_, text);
      return;
    }
    Framework::SetLiveInformationMessageText(text);
  }
  void CreateActions(std::int32_t menu,
                     std::span<const Framework::RowText> rows) override {
    const std::array<std::int32_t, kMaximumActions> types{};
    if (rows.size() > types.size()) Refuse("too many container dialog actions");
    const auto row_types = std::span(types).first(rows.size());
    if (framework_ != nullptr) {
      Framework::CreateActionRows(*framework_, static_cast<int>(rows.size()),
                                  menu, rows, row_types);
      return;
    }
    Framework::CreateLiveActionRowsText(menu, rows, row_types);
  }
  void UpdateActions() override {
    RequireRows();
    RequirePresentationFrame();
    if (framework_ != nullptr) {
      Framework::UpdateActionMenu(*framework_);
      return;
    }
    Framework::UpdateLiveActionMenu();
  }
  std::int32_t ActionResult() override {
    return framework_ != nullptr ? Framework::ActionSelectionResult(*framework_)
                                 : Framework::LiveActionSelectionResult();
  }
  void PlaySound(DialogSound sound) override {
    switch (sound) {
      case DialogSound::kSelect:
        Menu::PlaySelectSound();
        break;
      case DialogSound::kLeave:
        Menu::PlayLeaveSound();
        break;
      case DialogSound::kChange:
        Menu::PlayChangeSound();
        break;
      case DialogSound::kDiscard:
        Audio::LivePlaySfxCentered(kDiscardSound, kDiscardSoundArgument);
        break;
    }
  }
  void Sort(Items::ItemCategory category, std::int32_t stat) override {
    if (framework_ != nullptr) {
      SortOwnedCategory(*framework_, category, stat);
      return;
    }
    switch (category) {
      case Items::ItemCategory::kWeapon:
        SortLiveWeapons(stat);
        break;
      case Items::ItemCategory::kShield:
        SortLiveShields(stat);
        break;
      case Items::ItemCategory::kMisc:
        SortLiveMisc(stat);
        break;
      default:
        SortLiveEquipment(static_cast<int>(category), stat);
        break;
    }
  }
  Items::ContainerWorld& ActiveRecords() override {
    return active_.emplace(containerData == nullptr ? nullptr
                                                    : &containerData->items);
  }
  Framework::MenuRow& QuantityRow(std::span<const std::uint8_t> text,
                                  std::int32_t x) override {
    RequireRows();
    const Framework::RowPlacement placement{
        .row = kQuantityRow, .x = x, .y = kQuantityY, .w = kQuantityWidth};
    return framework_ != nullptr
               ? Framework::SetMenuItemText(*framework_, placement, text)
               : Framework::SetLiveMenuItemText(placement, text);
  }
  std::uint32_t PressedButtons() override {
    return VS::Input::LiveButtons().pressed;
  }
  std::uint32_t RepeatedButtons() override {
    return VS::Input::LiveButtons().repeat;
  }
  void SetQuantityFont() override {
    Render::SetLiveMenuFontStyle(kQuantityFont);
  }
  void DrawQuantityDigit(std::uint32_t digit, std::int32_t x) override {
    RequirePresentationFrame();
    if (digit >= Render::LiveVariableFontGlyphWidths().size()) {
      Refuse("discard digit outside the current variable font");
    }
    auto* const foreground =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0);
    if (foreground == nullptr) Refuse("discard digit target outside the frame");
    // The original caller's -3 and font callee's +3 cancel. Borrow the
    // actual foreground target, never a pointer before its native owner.
    Render::LivePacketQueue queue(foreground);
    Render::DrawVariableWidthGlyph(queue, Render::LiveFontStyle(),
                                   Render::LiveVariableFontGlyphWidths(), digit,
                                   x, kQuantityY);
  }
  std::int32_t DrawQuantityCursor(std::uint8_t animation,
                                  std::int32_t position) override {
    RequirePresentationFrame();
    return framework_ != nullptr
               ? Framework::DrawCursor(*framework_, animation,
                                       static_cast<std::uint32_t>(position))
               : Framework::DrawLiveCursor(animation, position);
  }
  std::uint8_t TransferDirection() override { return browsingGadgetBag; }
  void PrepareTransferControls() override {
    controlsPanelMode = kTransferControls;
    VS::Menu::Inventory::FreezeTabArrows() = 0;
  }
  void FlyOutAction(std::int32_t row) override {
    RequireRows();
    if (framework_ != nullptr) {
      Framework::FlyOutRowLeft(*framework_, row);
      return;
    }
    Framework::FlyOutLiveRowLeft(row);
  }
  void ClearTransferRows() override {
    RequireRows();
    if (framework_ != nullptr) {
      Framework::ClearMenuExcept(*framework_, 0);
      return;
    }
    Framework::ClearLiveMenuExcept(0);
  }
  void HideTransferPanels() override { SetLivePanelVisibility(0); }
  std::uint8_t ListAnimationRow() override {
    return VS::Menu::Framework::SessionState().main_menu.items_list_row;
  }
  void AdvanceListRows() override {
    RequireRows();
    RequirePresentationFrame();
    if (framework_ != nullptr) {
      Framework::UpdateRowSelection(*framework_);
      return;
    }
    Framework::UpdateLiveRowSelection();
  }
  Framework::MenuRow& Row(std::int32_t index) override {
    RequireRows();
    if (index < 0 || static_cast<std::size_t>(index) >= Framework::kRowCount) {
      Refuse("restored row outside the current container menu");
    }
    return framework_ != nullptr ? Framework::MenuItem(*framework_, index)
                                 : Framework::LiveMenuRow(index);
  }
  std::span<const std::uint8_t> CursorMemory() override {
    return framework_ != nullptr ? framework_->host.MenuMemory()
                                 : Framework::LiveMenuCursorMemory();
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }

 private:
  Framework::Context* framework_;
  std::optional<Items::LiveContainerWorld> active_;
};

std::optional<Items::ItemCategory> SortEntry(int category_selection) {
  if (category_selection == 0) return {};
  return static_cast<Items::ItemCategory>(static_cast<std::uint8_t>(
      Core::Math::WrappingSubtract(category_selection, 1)));
}

std::optional<DiscardEntry> UnpackDiscard(int packed_selection) {
  if (packed_selection == 0) return {};
  const auto command = static_cast<std::uint32_t>(packed_selection);
  return DiscardEntry{static_cast<Items::ItemCategory>(
                          (command >> kCategoryShift) & kCategoryMask),
                      static_cast<std::uint8_t>(command - 1U),
                      static_cast<std::uint8_t>(command >> kKindShift)};
}

int DiscardMenu(LiveMenuDialogWorld& world, int packed_selection) {
  return UpdateDiscardMenu(
      discardMenu,
      Framework::ProgramState<DialogProgramState>().discard_presentation, world,
      UnpackDiscard(packed_selection));
}
}  // namespace

// decomp: displaySortMenu (src/MENU/MENUD.PRG/234.c:1602; was
// _displaySortMenu), 80105ACC.
int UpdateLiveSortMenu(int category_selection) {
  LiveMenuDialogWorld world;
  return UpdateSortMenu(sortMenu, world, SortEntry(category_selection));
}

int UpdateOwnedSortMenu(Framework::Context& framework, int category_selection) {
  LiveMenuDialogWorld world(&framework);
  return UpdateSortMenu(sortMenu, world, SortEntry(category_selection));
}

// decomp: discardMenu (src/MENU/MENUD.PRG/234.c:1681; was _discardMenu),
// 80105D24.
int UpdateLiveDiscardMenu(int packed_selection) {
  LiveMenuDialogWorld world;
  return DiscardMenu(world, packed_selection);
}

int UpdateOwnedDiscardMenu(Framework::Context& framework,
                           int packed_selection) {
  LiveMenuDialogWorld world(&framework);
  return DiscardMenu(world, packed_selection);
}

// decomp: func_801071D8 (src/MENU/MENUD.PRG/234.c:2310), 801071D8.
void RestoreLiveItemRows(int category) {
  LiveMenuDialogWorld world;
  RestoreItemRows(world, category);
}

void RestoreOwnedItemRows(Framework::Context& framework, int category) {
  LiveMenuDialogWorld world(&framework);
  RestoreItemRows(world, category);
}

// decomp: func_801072B0 (src/MENU/MENUD.PRG/234.c:2333), 801072B0.
int UpdateLiveTransferConfirmation(int initialize) {
  LiveMenuDialogWorld world;
  return UpdateTransferConfirmation(transferMenu, world, initialize != 0);
}

int UpdateOwnedTransferConfirmation(Framework::Context& framework,
                                    int initialize) {
  LiveMenuDialogWorld world(&framework);
  return UpdateTransferConfirmation(transferMenu, world, initialize != 0);
}

void ResetLiveContainerDialogSession() {
  sortMenu = {};
  discardMenu = {};
  transferMenu = {};
  Framework::ProgramState<DialogProgramState>().discard_presentation = {};
}
}  // namespace VS::Menu::container
