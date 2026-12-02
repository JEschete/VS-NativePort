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
#include "Input/ControllerLiveState.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ContainerMenuDialogs.hpp"
#include "Menu/Container/ContainerSortingLive.hpp"
#include "Menu/Container/ItemView.hpp"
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

class LiveMenuDialogWorld final : public MenuDialogWorld,
                                  public ItemRowRestoreWorld {
 public:
  std::int32_t RowsReady() override {
    RequireRows();
    return Framework::AreLiveMenuRowsIdle();
  }
  void InitializeInformationBox() override {
    VS::Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
  }
  bool InformationDone() override {
    return textBoxes[kInformationBox].flags.done != 0;
  }
  std::span<const std::uint8_t> HelpText() override {
    Framework::LiveItemRowsHost texts;
    return texts.HelpText();
  }
  std::span<const std::uint8_t> ContainerText() override {
    return {reinterpret_cast<const std::uint8_t*>(menuText), sizeof menuText};
  }
  void SetInformation(std::span<const std::uint8_t> text) override {
    Framework::SetLiveInformationMessageText(text);
  }
  void CreateActions(std::int32_t menu,
                     std::span<const Framework::RowText> rows) override {
    const std::array<std::int32_t, kMaximumActions> types{};
    if (rows.size() > types.size()) Refuse("too many container dialog actions");
    Framework::CreateLiveActionRowsText(menu, rows,
                                        std::span(types).first(rows.size()));
  }
  void UpdateActions() override {
    RequireRows();
    RequirePresentationFrame();
    Framework::UpdateLiveActionMenu();
  }
  std::int32_t ActionResult() override {
    return Framework::LiveActionSelectionResult();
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
    return Framework::SetLiveMenuItemText(
        {.row = kQuantityRow, .x = x, .y = kQuantityY, .w = kQuantityWidth},
        text);
  }
  std::uint32_t PressedButtons() override { return VS::Input::buttonsPressed; }
  std::uint32_t RepeatedButtons() override { return VS::Input::buttonRepeat; }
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
    return Framework::DrawLiveCursor(animation, position);
  }
  std::uint8_t TransferDirection() override { return browsingGadgetBag; }
  void PrepareTransferControls() override {
    controlsPanelMode = kTransferControls;
    VS::Menu::Inventory::FreezeTabArrows() = 0;
  }
  void FlyOutAction(std::int32_t row) override {
    RequireRows();
    Framework::FlyOutLiveRowLeft(row);
  }
  void ClearTransferRows() override {
    RequireRows();
    Framework::ClearLiveMenuExcept(0);
  }
  void HideTransferPanels() override { SetLivePanelVisibility(0); }
  std::uint8_t ListAnimationRow() override {
    return VS::Menu::Framework::SessionState().main_menu.items_list_row;
  }
  void AdvanceListRows() override {
    RequireRows();
    RequirePresentationFrame();
    Framework::UpdateLiveRowSelection();
  }
  Framework::MenuRow& Row(std::int32_t index) override {
    RequireRows();
    if (index < 0 || static_cast<std::size_t>(index) >= Framework::kRowCount) {
      Refuse("restored row outside the current container menu");
    }
    return Framework::LiveMenuRow(index);
  }
  std::span<const std::uint8_t> CursorMemory() override {
    return Framework::LiveMenuCursorMemory();
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }

 private:
  std::optional<Items::LiveContainerWorld> active_;
};
}  // namespace

// decomp: displaySortMenu (src/MENU/MENUD.PRG/234.c:1602; was
// _displaySortMenu), 80105ACC.
int UpdateLiveSortMenu(int category_selection) {
  LiveMenuDialogWorld world;
  const auto entry =
      category_selection == 0
          ? std::optional<Items::ItemCategory>{}
          : static_cast<Items::ItemCategory>(static_cast<std::uint8_t>(
                Core::Math::WrappingSubtract(category_selection, 1)));
  return UpdateSortMenu(sortMenu, world, entry);
}

// decomp: discardMenu (src/MENU/MENUD.PRG/234.c:1681; was _discardMenu),
// 80105D24.
int UpdateLiveDiscardMenu(int packed_selection) {
  LiveMenuDialogWorld world;
  std::optional<DiscardEntry> entry;
  if (packed_selection != 0) {
    const auto command = static_cast<std::uint32_t>(packed_selection);
    entry = DiscardEntry{static_cast<Items::ItemCategory>(
                             (command >> kCategoryShift) & kCategoryMask),
                         static_cast<std::uint8_t>(command - 1U),
                         static_cast<std::uint8_t>(command >> kKindShift)};
  }
  return UpdateDiscardMenu(
      discardMenu,
      Framework::ProgramState<DialogProgramState>().discard_presentation, world,
      entry);
}

// decomp: func_801071D8 (src/MENU/MENUD.PRG/234.c:2310), 801071D8.
void RestoreLiveItemRows(int category) {
  LiveMenuDialogWorld world;
  RestoreItemRows(world, category);
}

// decomp: func_801072B0 (src/MENU/MENUD.PRG/234.c:2333), 801072B0.
int UpdateLiveTransferConfirmation(int initialize) {
  LiveMenuDialogWorld world;
  return UpdateTransferConfirmation(transferMenu, world, initialize != 0);
}

void ResetLiveContainerDialogSession() {
  sortMenu = {};
  discardMenu = {};
  transferMenu = {};
  Framework::ProgramState<DialogProgramState>().discard_presentation = {};
}
}  // namespace VS::Menu::container
