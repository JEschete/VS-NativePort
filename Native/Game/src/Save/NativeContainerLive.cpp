// Hand-maintained (tools/port/owned.csv).
#include "Save/NativeContainerLive.hpp"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <utility>

#include "Battle/Hud.hpp"
#include "Battle/HudStateLive.hpp"
#include "Content/StringTables.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/TextBoxes.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/Display.hpp"
#include "Render/Render.hpp"
#include "Save/FileMenu.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeContainer.hpp"
#include "Save/NativeMenu.hpp"
#include "Title/SaveFiles.hpp"

namespace menu7_container = VS::Content::text::menu7_prg::container;

namespace VS::Menu::Files {
namespace {

constexpr int kContainerComparisonActor = 16;
constexpr int kConfirmContainerOpening = 5;
constexpr int kConfirmContainerDiscard = 1;
constexpr int kContainerHeadingX = 320;
constexpr int kContainerHeadingY = 18;
constexpr int kContainerHeadingWidth = 126;
constexpr int kContainerHeadingBackgroundWidth = 8;
constexpr std::int16_t kContainerHeadingTargetX = 180;
constexpr int kContainerInventoryMenu = 14;
constexpr int kContainerHiddenHudOffset = 0x200000;
constexpr int kContainerBackgroundPriority = 2046;
constexpr int kContainerBackgroundAlpha = 128;
constexpr int kContainerRestorePriority = -4;
constexpr int kContainerInformationBox = 7;
std::unique_ptr<VS::Menu::container::InventoryStorage> ownedStorage;

char* ContainerString(int offset) {
  return reinterpret_cast<char*>(&containerStrings[offset]);
}

// The MENU7.PRG container text from `offset` halfwords to the table's end.
std::span<const std::uint8_t> ContainerText(int offset) {
  const std::span<const std::uint16_t> tail =
      std::span<const std::uint16_t>(containerStrings)
          .subspan(static_cast<std::size_t>(offset));
  return {reinterpret_cast<const std::uint8_t*>(tail.data()),
          tail.size_bytes()};
}

VS::Menu::container::InventoryStorage& Storage() {
  if (VS::Menu::Framework::SessionContainer().storage == nullptr) {
    VS::Core::Errorf("save", "Container save submenu used without its storage");
    std::abort();
  }
  return *VS::Menu::Framework::SessionContainer().storage;
}

// With a framework context the host acts on the context's State; without one
// it uses the Live entries.
class LiveContainerSave final : public ContainerSaveHost {
 public:
  explicit LiveContainerSave(
      State* file_state = nullptr,
      VS::Game::Save::FileMenuLiveResources* file_menu_resources = nullptr,
      Framework::Context* framework = nullptr)
      : file_state_(file_state),
        file_menu_resources_(file_menu_resources),
        framework_(framework) {}

  void BeginSession() override {
    if (VS::Menu::Framework::SessionContainer().storage != nullptr) {
      RestoreInventory();
      EndSession();
    }
    VS::Menu::PlayOpenSound();
    VS::Menu::Framework::SessionContainer().empty_backup =
        static_cast<char>(VS::Input::LiveSettings().container_empty);
    VS::Menu::Framework::SessionShownItems().Clear();
    VS::Menu::container::containerData = nullptr;
    VS::Menu::container::otherStorage = nullptr;
    ownedStorage = std::make_unique<VS::Menu::container::InventoryStorage>(
        VS::Items::LiveInventory(),
        VS::Menu::container::EmptyInventory(VS::Items::LiveInventory(),
                                            VS::Items::kStoragePolicy));
    VS::Menu::Framework::SessionContainer().storage = ownedStorage.get();
    VS::Menu::Framework::SetLiveActorComparisonStats(kContainerComparisonActor);
  }

  void OpenInformationBox() override {
    VS::Menu::InitLiveInformationTextBox(InformationHeader::kCaution);
  }

  void ShowPrompt(ContainerPrompt prompt) override {
    const bool opening = prompt == ContainerPrompt::kOpenContainer;
    const int init =
        opening ? kConfirmContainerOpening : kConfirmContainerDiscard;
    const int message = opening ? menu7_container::offset::kCheckContainer
                                : menu7_container::offset::kCancelWarning;
    if (framework_ != nullptr) {
      VS::Menu::Files::UpdateLiveContainerConfirmation(*framework_, init);
      Framework::SetInformationMessage(*framework_, ContainerText(message));
      return;
    }
    VS::Menu::Files::UpdateLiveContainerConfirmation(init);
    VS::Menu::Framework::SetLiveInformationMessage(ContainerString(message));
  }

  int PollPrompt() override {
    if (framework_ != nullptr) {
      return VS::Menu::Files::UpdateLiveContainerConfirmation(*framework_, 0);
    }
    return VS::Menu::Files::UpdateLiveContainerConfirmation(0);
  }

  void ShowContainerHeading() override {
    VS::Save::MemoryCard::StepLiveMenuResources(1);
    const Framework::RowPlacement placement{
        .row = 0,
        .x = kContainerHeadingX,
        .y = kContainerHeadingY,
        .w = kContainerHeadingWidth,
        .background_width = kContainerHeadingBackgroundWidth};
    Framework::MenuRow* row = nullptr;
    if (framework_ != nullptr) {
      Framework::SetBackgroundFade(*framework_, 1);
      Framework::SetCommandLabel(*framework_, Framework::MenuCommand::kMenu);
      row = &Framework::SetMenuItemText(
          *framework_, placement,
          ContainerText(menu7_container::offset::kContainer));
    } else {
      VS::Menu::Framework::SetLiveBackgroundFade(1);
      VS::Menu::Framework::SetLiveCommandLabel(Framework::MenuCommand::kMenu);
      row = VS::Menu::Framework::SetLiveMenuItem(
          placement.row, placement.x, placement.y, placement.w,
          placement.background_width,
          ContainerString(menu7_container::offset::kContainer));
    }
    row->state = VS::Menu::Framework::RowState::kSlideX;
    row->target0 = kContainerHeadingTargetX;
    row->selected = 1;
  }

  bool MenuRowsIdle() override {
    if (framework_ != nullptr) {
      return Framework::AreMenuRowsIdle(*framework_);
    }
    return VS::Menu::Framework::AreLiveMenuRowsIdle() != 0;
  }

  void BeginResourceLoad() override {
    VS::Save::MemoryCard::StepLiveMenuResources(1);
  }

  bool ResourcesReady() override {
    return VS::Save::MemoryCard::StepLiveMenuResources(0) != 0;
  }

  void OpenFilePicker() override {
    VS::Field::LiveSetFieldRenderingEnabled(0);
    VS::Battle::SetLiveHudHidden(1);
    VS::Battle::hudSlideOffset = kContainerHiddenHudOffset;
    SetBackgroundPriority(kContainerBackgroundPriority);
    if (file_state_ != nullptr && file_menu_resources_ != nullptr) {
      file_menu_resources_->files_state = file_state_;
      VS::Menu::Files::ResetLiveElements(*file_state_);
      VS::Game::Save::SelectContainer(1, *file_menu_resources_);
    } else {
      VS::Menu::Files::ResetLiveElements();
      VS::Game::Save::SelectContainer(1);
    }
  }

  int PollFilePicker() override {
    return file_menu_resources_ != nullptr
               ? VS::Game::Save::SelectContainer(0, *file_menu_resources_)
               : VS::Game::Save::SelectContainer(0);
  }

  void DrawFiles() override {
    if (file_state_ != nullptr && file_menu_resources_ != nullptr) {
      VS::Menu::Files::DrawLiveFrame(VS::Render::frameBuf, *file_state_,
                                     *file_menu_resources_);
    } else {
      VS::Menu::Files::DrawLiveFrame(VS::Render::frameBuf);
    }
  }

  void OpenContainerScreen() override {
    VS::Menu::container::InventoryStorage& storage = Storage();
    VS::Items::Inventory::StoreLiveEquippedStats();
    storage.stored_container = VS::Game::Save::ContainerInventory();
    VS::Save::MemoryCard::ReleaseLiveMenuResources();
    Framework::MenuControl& control = Control();
    control.return_state = control.current_menu;
    control.current_menu = kContainerInventoryMenu;
  }

  ContainerScreenResult ContainerScreenOutcome() override {
    switch (Control().return_state) {
      case 0:
        return ContainerScreenResult::kRestore;
      case 1:
        return ContainerScreenResult::kConfirmDiscard;
      default:
        return ContainerScreenResult::kSave;
    }
  }

  void BeginWrite() override {
    VS::Menu::container::InventoryStorage& storage = Storage();
    if (!VS::Menu::Files::CopyLiveSelectedContainerItems(
            &VS::Game::Save::ContainerInventory(), &storage.container.items)) {
      VS::Core::Errorf("save", "Invalid native container snapshot");
      std::abort();
    }
    if (file_menu_resources_ != nullptr) {
      UpdateLiveDataSaveMenu(kContainerSaveInit, *file_menu_resources_);
    } else {
      UpdateLiveDataSaveMenu(kContainerSaveInit);
    }
  }

  int PollWrite() override {
    return file_menu_resources_ != nullptr
               ? UpdateLiveDataSaveMenu(0, *file_menu_resources_)
               : UpdateLiveDataSaveMenu(0);
  }

  bool DataNotSaved() override { return dataNotSaved != 0; }

  void RestoreInventory() override {
    VS::Input::LiveSettings().container_empty =
        VS::Menu::Framework::SessionContainer().empty_backup;
    VS::Items::RestoreLiveGadgetBag();
  }

  void CloseFilePicker() override {
    VS::Field::LiveSetFieldRenderingEnabled(1);
    VS::Battle::SetLiveHudHidden(0);
    VS::Battle::hudSlideOffset = 0;
    if (framework_ != nullptr) {
      Framework::ClearMenuExcept(*framework_, Framework::kNoRow);
    } else {
      VS::Menu::Framework::ClearLiveMenuExcept(VS::Menu::Framework::kNoRow);
    }
    SetBackgroundPriority(kContainerRestorePriority);
  }

  void DismissMenu() override {
    if (framework_ != nullptr) {
      Framework::SetCommandLabel(*framework_, Framework::MenuCommand::kNone);
      Framework::DismissInformationBox(*framework_);
      Framework::SetBackgroundFade(*framework_, 0);
      return;
    }
    VS::Menu::Framework::SetLiveCommandLabel(Framework::MenuCommand::kNone);
    VS::Menu::Framework::DismissLiveInformationBox();
    VS::Menu::Framework::SetLiveBackgroundFade(0);
  }

  void ReleaseResources() override {
    VS::Save::MemoryCard::ReleaseLiveMenuResources();
  }

  bool InformationBoxClosed() override {
    const int fade_step = framework_ != nullptr
                              ? framework_->state.main_menu.background_fade_step
                              : VS::Menu::Framework::SessionState()
                                    .main_menu.background_fade_step;
    return VS::Menu::DismissLiveTextBox(kContainerInformationBox) == 0 &&
           fade_step == 0;
  }

  void EndSession() override {
    VS::Menu::Framework::SessionShownItems().Clear();
    // The browsed storages point into the freed storage; the next session
    // starts with none, as each MENUD.PRG load did.
    VS::Menu::container::containerData = nullptr;
    VS::Menu::container::otherStorage = nullptr;
    const auto* const released =
        VS::Menu::Framework::SessionContainer().storage;
    VS::Menu::Framework::SessionContainer().storage = nullptr;
    if (ownedStorage.get() == released) ownedStorage.reset();
    VS::Game::Save::ReleaseContainer();
  }

  void ReportInvalidState(unsigned state) override {
    VS::Core::Errorf("save", "Invalid container menu state: %u", state);
  }

 private:
  Framework::MenuControl& Control() {
    if (framework_ != nullptr) {
      return framework_->state.control;
    }
    return VS::Menu::Framework::SessionState().control;
  }

  void SetBackgroundPriority(int ot_offset) {
    if (framework_ != nullptr) {
      Framework::SetBackgroundPriority(*framework_, ot_offset,
                                       kContainerBackgroundAlpha);
      return;
    }
    VS::Menu::Framework::SetLiveBackgroundPriority(ot_offset,
                                                   kContainerBackgroundAlpha);
  }

  State* file_state_ = nullptr;
  VS::Game::Save::FileMenuLiveResources* file_menu_resources_ = nullptr;
  Framework::Context* framework_ = nullptr;
};

}  // namespace

int UpdateLiveContainerSave(char& state) {
  auto typed =
      static_cast<ContainerSaveState>(static_cast<std::uint8_t>(state));
  LiveContainerSave host;
  const bool finished = UpdateContainerSave(typed, host);
  state = static_cast<char>(static_cast<std::uint8_t>(typed));
  return finished ? 1 : 0;
}

int UpdateLiveContainerSave(
    char& state, State& file_state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  auto typed =
      static_cast<ContainerSaveState>(static_cast<std::uint8_t>(state));
  LiveContainerSave host(&file_state, &file_menu_resources);
  const bool finished = UpdateContainerSave(typed, host);
  state = static_cast<char>(static_cast<std::uint8_t>(typed));
  return finished ? 1 : 0;
}

int UpdateLiveContainerSave(
    Framework::Context& framework, std::uint8_t& step, State& file_state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources) {
  auto typed = static_cast<ContainerSaveState>(step);
  LiveContainerSave host(&file_state, &file_menu_resources, &framework);
  const bool finished = UpdateContainerSave(typed, host);
  step = static_cast<std::uint8_t>(typed);
  return finished ? 1 : 0;
}

}  // namespace VS::Menu::Files

namespace VS::Game::Save {
void AcceptContainerChanges() {
  auto& session = VS::Menu::Framework::SessionContainer();
  if (!VS::Menu::Files::ownedStorage ||
      session.storage != VS::Menu::Files::ownedStorage.get()) {
    return;
  }
  session.storage->saved_inventory.reset();
  session.empty_backup =
      static_cast<char>(VS::Input::LiveSettings().container_empty);
}

void CancelContainerSession() {
  auto& session = VS::Menu::Framework::SessionContainer();
  if (!VS::Menu::Files::ownedStorage ||
      session.storage != VS::Menu::Files::ownedStorage.get()) {
    return;
  }
  VS::Items::RestoreLiveGadgetBag(false);
  VS::Input::LiveSettings().container_empty = session.empty_backup;
  VS::Menu::Framework::SessionShownItems().Clear();
  VS::Menu::container::containerData = nullptr;
  VS::Menu::container::otherStorage = nullptr;
  session.storage = nullptr;
  VS::Menu::Files::ownedStorage.reset();
}
}  // namespace VS::Game::Save
