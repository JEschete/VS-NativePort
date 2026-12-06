#include "Menu/Container/ContainerListTransferLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Core/Memory/CopyLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Memory/WordCopyLive.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerCapacityLive.hpp"
#include "Menu/Container/ContainerDetailControllersLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ContainerListTransfer.hpp"
#include "Menu/Container/ContainerMenuDialogsLive.hpp"
#include "Menu/Container/ContainerPendingRowsLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Menus.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Sounds.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/UiPacketsLive.hpp"

namespace VS::Menu::container {
namespace {
using Category = Items::ItemCategory;

// The generated callers address the workspace at these byte offsets.
constexpr std::size_t kRowTypesOffset = 0x6000;
constexpr std::size_t kRowTextsOffset = 0x6400;
static_assert(offsetof(ItemRowsWorkspace, types) == kRowTypesOffset);
static_assert(offsetof(ItemRowsWorkspace, texts) == kRowTextsOffset);

constexpr std::size_t kStorageCount = 5;
constexpr std::size_t kTextsPerRow = 2;
// "OK" is linked 0xC bytes in front of the frame's ordering table.
constexpr std::size_t kAboveMenuChainBytes = 0xC;
static_assert(kAboveMenuChainBytes % sizeof(std::uint32_t) == 0);
constexpr auto kChainSlots = kAboveMenuChainBytes / sizeof(std::uint32_t);
constexpr int kAboveMenuChainSlot = -static_cast<int>(kChainSlots);

// The registered MENUD entries' controller state, which lasts while MENUD.PRG
// stays loaded; the framework's transfer screen owns its own
// (LiveUpdateOwnedScreen).
struct ModuleEntryState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenuD};
  TransferScreenState screen{};
};

[[nodiscard]] TransferScreenState& ModuleScreen() {
  return Framework::ProgramState<ModuleEntryState>().screen;
}
std::uint64_t refusals = 0;

struct Refusal {
  std::string_view reason;
};

[[noreturn]] void Refuse(std::string_view reason) { throw Refusal{reason}; }

void Warn(std::string_view entry, std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.container", "{} refused: {} ({} refusals)", entry,
                      reason, refusals);
  }
}

// A record view whose refusals unwind to the Live entry.
class RecordView final : public Items::ContainerWorld {
 public:
  explicit RecordView(VS::Items::ContainerData* owner)
      : owner_(owner), live_(owner) {}
  std::uint16_t Capacity(Category category) override {
    return live_.Capacity(category);
  }
  Items::ContainerRecord Read(Category category, std::size_t index) override {
    if (owner_ == nullptr) Refuse("missing item records");
    return live_.Read(category, index);
  }
  void Write(Category category, std::size_t index,
             const Items::ContainerRecord& item) override {
    if (owner_ == nullptr) Refuse("missing item records");
    live_.Write(category, index, item);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }
  [[nodiscard]] const VS::Items::ContainerData* Owner() const { return owner_; }

 private:
  VS::Items::ContainerData* owner_;
  Items::LiveContainerWorld live_;
};

InventoryStorage& Storage() {
  auto* const storage = VS::Menu::Framework::SessionContainer().storage;
  if (storage == nullptr) Refuse("missing inventory storage");
  return *storage;
}

VS::Items::Container* Container(TransferStorage storage) {
  switch (storage) {
    case TransferStorage::kActive:
      return containerData;
    case TransferStorage::kOther:
      return otherStorage;
    case TransferStorage::kContainer:
      return &Storage().container;
    default:
      return nullptr;
  }
}

VS::Items::ContainerData* Data(TransferStorage storage) {
  switch (storage) {
    case TransferStorage::kStaged:
      return &Storage().staged_transfer;
    case TransferStorage::kPreview:
      return &Storage().transfer_preview;
    default: {
      auto* const container = Container(storage);
      return container == nullptr ? nullptr : &container->items;
    }
  }
}

// The framework's text builders trust kTrustedEncodedTextBytes from each
// pointer; a null pointer is no text.
std::span<const std::uint8_t> TrustedText(const char* text) {
  if (text == nullptr) return {};
  return {reinterpret_cast<const std::uint8_t*>(text),
          Render::kTrustedEncodedTextBytes};
}

// The name and description pairs of `count` rows.
std::vector<Framework::RowText> RowTexts(char* const* texts,
                                         std::size_t count) {
  std::vector<Framework::RowText> rows(count);
  for (std::size_t row = 0; row < count; ++row) {
    rows[row] = {.name = TrustedText(texts[row * kTextsPerRow]),
                 .description = TrustedText(texts[(row * kTextsPerRow) + 1])};
  }
  return rows;
}

char* MenuTextPointer(TransferText text) {
  if (text.table == TransferTextTable::kMenuText) {
    if (text.offset >= std::size(menuText)) {
      Refuse("menu text outside MENUD's text table");
    }
    return reinterpret_cast<char*>(&menuText[text.offset]);
  }
  if (VS::Menu::Framework::itemHelp == nullptr) {
    Refuse("item help text not loaded");
  }
  return reinterpret_cast<char*>(VS::Menu::Framework::itemHelp + text.offset);
}

std::uint8_t* FlagByte(TransferFlag flag) {
  switch (flag) {
    case TransferFlag::kBrowsingGadgetBag:
      return &browsingGadgetBag;
    case TransferFlag::kTitleVisible:
      return &categoryTitleVisible;
    case TransferFlag::kIconsVisible:
      return &categoryIconsVisible;
    case TransferFlag::kControlsMode:
      return &controlsPanelMode;
    case TransferFlag::kTitleSlide:
      return &categoryTitleSlideStep;
    case TransferFlag::kIconsSlide:
      return &categoryIconsSlideStep;
    case TransferFlag::kControlsSlide:
      return &controlsPanelSlideStep;
    case TransferFlag::kDetailsPhase:
      return &detailsViewPhase;
  }
  Refuse("unknown container panel flag");
}

void PlayMenuSoundFor(TransferSound sound) {
  switch (sound) {
    case TransferSound::kLeave:
      PlayLeaveSound();
      break;
    case TransferSound::kInvalid:
      PlayInvalidSound();
      break;
    case TransferSound::kSelect:
      PlaySelectSound();
      break;
    case TransferSound::kChange:
      PlayChangeSound();
      break;
  }
}

class LiveTransferWorld final : public TransferWorld {
 public:
  // Without a framework context each framework call is a Live entry. On the
  // framework's context the framework calls run on its State.
  LiveTransferWorld(TransferScreenState& owned, Framework::Context* framework)
      : owned_(owned), framework_(framework) {}
  LiveTransferWorld(const LiveTransferWorld&) = delete;
  LiveTransferWorld& operator=(const LiveTransferWorld&) = delete;
  LiveTransferWorld(LiveTransferWorld&&) = delete;
  LiveTransferWorld& operator=(LiveTransferWorld&&) = delete;
  ~LiveTransferWorld() override { ReleaseItemRows(); }

  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }

  std::uint8_t Flag(TransferFlag flag) override { return *FlagByte(flag); }
  void SetFlag(TransferFlag flag, std::uint8_t value) override {
    *FlagByte(flag) = value;
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t value) override {
    VS::Input::settings.cursor_memory = static_cast<char>(value);
  }
  void SetContainerEmpty(bool empty) override {
    VS::Input::settings.container_empty = empty ? 1U : 0U;
  }
  void SetFreezeTabArrows(std::uint8_t value) override {
    VS::Menu::Inventory::FreezeTabArrows() = value;
  }
  std::uint8_t CategoryToken() override {
    return VS::Menu::Framework::SessionMenuMemory().container_cursors.category;
  }
  void SetCategoryToken(std::uint8_t token) override {
    VS::Menu::Framework::SessionMenuMemory().container_cursors.category = token;
  }
  void ClearCategoryMemory() override {
    VS::Menu::Framework::SessionMenuMemory().container_cursors = {};
  }
  // The original wrote cursorMemories[(category + 0x51) * 2], past that
  // array's end into container_cursors' position for the category.
  void SetCategoryCursor(Category category, std::uint8_t row,
                         std::uint8_t page) override {
    auto& positions =
        VS::Menu::Framework::SessionMenuMemory().container_cursors.positions;
    const auto index = static_cast<std::size_t>(category);
    if (index >= positions.size()) {
      Refuse("category cursor outside menu memory");
    }
    positions[index] = {.row = row, .page = page};
  }
  std::uint16_t DirectionSelection() override {
    return VS::Menu::Framework::SessionMenuMemory().direction_selection;
  }
  void SetDirectionSelection(std::uint16_t selection) override {
    VS::Menu::Framework::SessionMenuMemory().direction_selection = selection;
  }
  void ReturnFromMenu(std::uint8_t return_state) override {
    Framework::MenuControl& control =
        framework_ != nullptr ? framework_->state.control
                              : VS::Menu::Framework::SessionState().control;
    control.current_menu = control.return_state;
    control.return_state = return_state;
  }
  std::uint32_t PressedButtons() override {
    return static_cast<std::uint32_t>(VS::Input::buttonsPressed);
  }
  std::uint32_t HeldButtons() override {
    return static_cast<std::uint32_t>(VS::Input::buttonsState);
  }
  std::uint32_t RepeatedButtons() override {
    return static_cast<std::uint32_t>(VS::Input::buttonRepeat);
  }
  std::uint16_t MenuTextEntry(std::size_t index) override {
    if (index >= std::size(menuText)) {
      Refuse("menu text entry outside MENUD's text table");
    }
    return menuText[index];
  }
  std::uint16_t ItemHelpEntry(std::size_t index) override {
    if (VS::Menu::Framework::itemHelp == nullptr) {
      Refuse("item help text not loaded");
    }
    return VS::Menu::Framework::itemHelp[index];
  }
  std::uint8_t RowAnimationStep(std::size_t index) override {
    if (index >= std::size(VS::Menu::Framework::rowAnimationSteps)) {
      Refuse("row animation step outside its table");
    }
    return VS::Menu::Framework::rowAnimationSteps[index];
  }
  std::uint8_t InventoryCapacity(Category category) override {
    const auto index = static_cast<std::size_t>(category);
    if (index >= std::size(VS::Items::kCategoryCapacities)) {
      Refuse("inventory capacity outside its table");
    }
    return VS::Items::kCategoryCapacities[index];
  }
  std::uint16_t ContainerCapacity(Category category) override {
    const auto index = static_cast<std::size_t>(category);
    if (index >= Items::kItemCategoryCount) {
      Refuse("container capacity outside its table");
    }
    return ContainerItemCapacities()[index];
  }
  std::uint16_t TransferredMiscCount() override { return transferredMiscCount; }

  Items::ContainerWorld& Records(TransferStorage storage) override {
    const auto index = static_cast<std::size_t>(storage);
    if (index >= kStorageCount) Refuse("unknown record owner");
    auto* const owner = Data(storage);
    auto& records = records_.at(index);
    if (!records || records->Owner() != owner) records.emplace(owner);
    return *records;
  }
  std::span<std::uint16_t> Indices(TransferStorage storage) override {
    auto* const container = Container(storage);
    if (container == nullptr) Refuse("missing container index owner");
    return {reinterpret_cast<std::uint16_t*>(&container->indices),
            Items::kContainerIndexEntries};
  }
  std::span<std::uint16_t> PendingTransfers() override {
    return Storage().items_to_transfer;
  }
  void SelectStorages(bool browsing_gadget_bag) override {
    auto& storage = Storage();
    containerData =
        browsing_gadget_bag ? &storage.gadget_bag : &storage.container;
    otherStorage =
        browsing_gadget_bag ? &storage.container : &storage.gadget_bag;
  }
  void ClearStagedTransfers() override {
    auto& storage = Storage();
    Core::Memory::ZeroLiveWordsBackward(&storage.staged_transfer,
                                        sizeof storage.staged_transfer);
    Core::Memory::ZeroLiveWordsBackward(
        std::as_writable_bytes(
            std::span<std::uint16_t>(storage.items_to_transfer)),
        sizeof storage.items_to_transfer);
  }
  // No storage is browsed until the direction choice selects one
  // (SelectStorages); until then there is nothing to publish.
  void PublishActiveRecords() override {
    auto* const container = containerData;
    if (container == nullptr) return;
    VS::Menu::Framework::SessionShownItems().Show(container->items);
  }
  void StoreContainerSnapshot() override {
    auto& storage = Storage();
    Core::Memory::CopyLiveHalfwordBlocks(&storage.container.items,
                                         &storage.stored_container,
                                         sizeof storage.container.items);
  }
  void SnapshotGadgetBag() override { Items::SnapshotLiveGadgetBag(); }
  void CommitGadgetBag() override { Items::CommitLiveGadgetBag(); }
  void RebuildCategoryIndices(TransferStorage storage,
                              Category category) override {
    auto* const container = Container(storage);
    if (container == nullptr) Refuse("missing container index owner");
    Items::RebuildLiveContainerCategoryIndices(static_cast<int>(category),
                                               container);
  }
  void RebuildPendingTransfers() override { Call(RebuildLivePendingTransfers); }
  void PreviewTransferredMisc() override {
    Items::PreviewLiveTransferredMisc();
  }
  void RefreshMiscTransferCount() override {
    Items::RefreshLiveMiscTransferCount();
  }
  std::int32_t CopyItem(std::int32_t flags, TransferStorage target,
                        std::int32_t slot, TransferStorage source) override {
    auto* const destination = Data(target);
    auto* const origin = Data(source);
    if (destination == nullptr || origin == nullptr) {
      Refuse("missing item copy owner");
    }
    return Items::CopyLiveContainerItem(flags, destination, slot, origin);
  }
  std::int32_t TransferCapacityError(Category category,
                                     std::int32_t slot) override {
    return Call(LiveTransferCapacityError, static_cast<int>(category), slot);
  }
  void StageItemTransfer(Category category, std::int32_t slot) override {
    Call(StageLiveItemTransfer, static_cast<int>(category), slot);
  }
  void UndoPendingTransfer(std::int32_t row) override {
    Call(UndoLivePendingTransfer, row);
  }

  void AcquireItemRows() override {
    ReleaseItemRows();
    auto* const block =
        Core::Memory::AllocateLiveFromHighEnd(sizeof(ItemRowsWorkspace));
    if (block == nullptr) Refuse("item row workspace allocation failed");
    workspace_ = new (block) ItemRowsWorkspace{};
  }
  std::int32_t BuildItemRows(Category category) override {
    auto& rows = Workspace();
    return Call(BuildLiveItemRows, static_cast<int>(category),
                rows.texts.data(), rows.types.data(), rows.descriptions.data());
  }
  void MarkItemRow(std::size_t row, std::uint32_t flags) override {
    auto& rows = Workspace();
    if (row >= rows.types.size()) Refuse("item row outside row workspace");
    rows.types.at(row) = static_cast<int>(
        static_cast<std::uint32_t>(rows.types.at(row)) | flags);
  }
  void CreateItemMenuRows(std::int32_t count, std::int32_t row_info) override {
    auto& rows = Workspace();
    if (count < 0 || static_cast<std::size_t>(count) > rows.types.size()) {
      Refuse("item row count outside row workspace");
    }
    Route(
        [&](Framework::Context& ctx) {
          const auto rows_shown = static_cast<std::size_t>(count);
          Framework::CreateMenuRows(
              ctx, count, row_info, RowTexts(rows.texts.data(), rows_shown),
              std::span<const std::int32_t>(rows.types).first(rows_shown));
        },
        [&] {
          Framework::CreateLiveMenuRows(count, row_info, rows.texts.data(),
                                        rows.types.data());
        });
  }
  void ReleaseItemRows() override {
    if (workspace_ == nullptr) return;
    Core::Memory::FreeLiveFromHighEnd(workspace_);
    workspace_ = nullptr;
  }
  void RestoreItemRows(Category category) override {
    Either(RestoreOwnedItemRows, RestoreLiveItemRows,
           static_cast<int>(category));
  }
  void SetMenuItem(const MenuItemPlacement& placement) override {
    char* const text = MenuTextPointer(placement.text);
    Route(
        [&](Framework::Context& ctx) {
          static_cast<void>(
              Framework::SetMenuItem(ctx,
                                     {.row = placement.row,
                                      .x = placement.x,
                                      .y = placement.y,
                                      .w = placement.width,
                                      .background_width = placement.flags},
                                     TrustedText(text)));
        },
        [&] {
          if (Framework::SetLiveMenuItem(placement.row, placement.x,
                                         placement.y, placement.width,
                                         placement.flags, text) == nullptr) {
            Refuse("menu row outside the current row workspace");
          }
        });
  }
  void SetRowSelected(std::int32_t row, bool selected) override {
    Row(row).selected = selected ? 1U : 0U;
  }
  void ClearRowOutsetIcon(std::int32_t row) override {
    Row(row).outset_icon = 0;
  }
  std::int16_t RowX(std::int32_t row) override { return Row(row).x; }
  void SetRowX(std::int32_t row, std::int16_t x) override { Row(row).x = x; }
  void SlideRow(std::int32_t row, Framework::RowState state,
                std::int16_t target) override {
    auto& item = Row(row);
    item.state = state;
    item.target0 = target;
  }
  void SetRowCounts(std::int32_t row, std::uint16_t count,
                    std::uint16_t max) override {
    auto& item = Row(row);
    item.max = max;
    item.count = count;
  }
  void ClearMenuExcept(std::int32_t row) override {
    Route(
        [&](Framework::Context& ctx) { Framework::ClearMenuExcept(ctx, row); },
        [&] { Framework::ClearLiveMenuExcept(row); });
  }
  void FlyOutRowsLeftExcept(std::int32_t row) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::FlyOutRowsLeftExcept(ctx, row);
        },
        [&] { Framework::FlyOutLiveRowsLeftExcept(row); });
  }
  std::int32_t SelectedRow() override {
    return Route(
        [](Framework::Context& ctx) { return Framework::GetSelectedRow(ctx); },
        [] { return Framework::LiveSelectedRow(); });
  }
  bool RowsIdle() override {
    return Route(
        [](Framework::Context& ctx) { return Framework::AreMenuRowsIdle(ctx); },
        [] { return Framework::AreLiveMenuRowsIdle() != 0; });
  }
  std::int32_t CloseRowsAndRememberCursor() override {
    return Route(
        [](Framework::Context& ctx) {
          return Framework::CloseRowsAndRememberCursor(ctx);
        },
        [] { return Framework::CloseLiveRowsAndRememberCursor(); });
  }
  void CreateActionRows(std::int32_t count, std::int32_t menu,
                        std::span<const TransferText> texts,
                        std::span<const std::int32_t> types) override {
    if (count < 0 || static_cast<std::size_t>(count) > kActionRowCapacity ||
        texts.size() < static_cast<std::size_t>(count) * kTextsPerRow ||
        types.size() > kActionRowCapacity) {
      Refuse("action rows outside their workspace");
    }
    const std::span<int> workspace_types =
        VS::Menu::Framework::SessionWorkspace().row_types;
    if (workspace_types.size() < kActionRowCapacity) {
      Refuse("missing row type buffer");
    }
    std::array<char*, kActionRowCapacity * kTextsPerRow> pointers{};
    for (std::size_t text = 0; text < texts.size() && text < pointers.size();
         ++text) {
      pointers.at(text) = MenuTextPointer(texts[text]);
    }
    const std::span<int> row_types = workspace_types.first(kActionRowCapacity);
    for (std::size_t row = 0; row < kActionRowCapacity; ++row) {
      row_types[row] = row < types.size() ? types[row] : 0;
    }
    Route(
        [&](Framework::Context& ctx) {
          const auto rows_shown = static_cast<std::size_t>(count);
          Framework::CreateActionRows(
              ctx, count, menu, RowTexts(pointers.data(), rows_shown),
              std::span<const std::int32_t>(row_types).first(rows_shown));
        },
        [&] {
          Framework::CreateLiveActionRows(count, menu, pointers.data(),
                                          row_types.data());
        });
  }
  std::int32_t HighlightedActionRow() override {
    return Route(
        [](Framework::Context& ctx) {
          return Framework::HighlightedActionRow(ctx);
        },
        [] { return Framework::LiveHighlightedActionRow(); });
  }
  void ShowActionInformation(std::int32_t row) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::UpdateInformationVisibility(
              ctx, row, ctx.state.main_menu.action_menu_state);
        },
        [&] {
          Framework::UpdateLiveInformationVisibility(
              row,
              VS::Menu::Framework::SessionState().main_menu.action_menu_state);
        });
  }
  void UpdateActionMenu() override {
    Route(Framework::UpdateActionMenu, Framework::UpdateLiveActionMenu);
  }
  std::int32_t ActionSelectionResult() override {
    return Route(Framework::ActionSelectionResult,
                 Framework::LiveActionSelectionResult);
  }

  void InitializeInformationBox() override {
    Route(Framework::InitializeInformationBox,
          Framework::InitializeLiveInformationBox);
  }
  void DismissInformationBox() override {
    Route(Framework::DismissInformationBox,
          Framework::DismissLiveInformationBox);
  }
  void SetInformationMessage(TransferText text) override {
    char* const message = MenuTextPointer(text);
    Route(
        [&](Framework::Context& ctx) {
          Framework::SetInformationMessage(ctx, TrustedText(message));
        },
        [&] { Framework::SetLiveInformationMessage(message); });
  }
  void SetPanelVisibility(std::uint8_t visibility) override {
    Call(SetLivePanelVisibility, static_cast<char>(visibility));
  }
  void PlaySound(TransferSound sound) override { PlayMenuSoundFor(sound); }
  std::int32_t LoadItemText(std::int32_t load) override {
    return Call(Framework::LoadLiveItemText, load);
  }
  bool UnloadItemTextWhenReady() override {
    return Call(Framework::UnloadLiveItemTextWhenReady) != 0;
  }
  std::int32_t UpdateItemDetails(std::int32_t selection) override {
    return Either(UpdateOwnedItemDetailDispatch, UpdateLiveItemDetails,
                  selection);
  }
  std::int32_t UpdateTransferConfirmation(std::int32_t initialize) override {
    return Either(UpdateOwnedTransferConfirmation,
                  UpdateLiveTransferConfirmation, initialize);
  }
  std::int32_t UpdateDiscardMenu(std::int32_t selection) override {
    return Either(UpdateOwnedDiscardMenu, UpdateLiveDiscardMenu, selection);
  }
  std::int32_t UpdateSortMenu(std::int32_t selection) override {
    return Either(UpdateOwnedSortMenu, UpdateLiveSortMenu, selection);
  }
  std::int32_t UpdateItemList(std::int32_t direction) override {
    return container::UpdateItemList(direction, owned_.item_list, *this);
  }
  std::int32_t UpdateTransferDirection(std::int32_t initialize) override {
    return container::UpdateTransferDirection(initialize, owned_.direction,
                                              *this);
  }

  void DrawCompactText(std::string_view text, std::int32_t xy,
                       std::optional<std::uint32_t> color,
                       TransferTextLayer layer) override {
    std::uint32_t* chain = nullptr;
    if (layer == TransferTextLayer::kAboveMenu) {
      chain = Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene,
                                             kAboveMenuChainSlot);
      if (chain == nullptr) Refuse("text chain outside the ordering table");
    }
    const std::string terminated(text);
    if (color) {
      Render::DrawLiveCompactTextColor(terminated.c_str(), xy,
                                       static_cast<int>(*color), chain);
    } else {
      Render::DrawLiveCompactText(terminated.c_str(), xy, chain);
    }
  }
  std::uint8_t DrawCursor(std::uint8_t animation,
                          std::int32_t position) override {
    return static_cast<std::uint8_t>(Route(
        [&](Framework::Context& ctx) {
          return Framework::DrawCursor(ctx, animation,
                                       static_cast<std::uint32_t>(position));
        },
        [&] { return Framework::DrawLiveCursor(animation, position); }));
  }
  void DrawStorageCapacities() override {
    Either(DrawOwnedStorageCapacities, DrawLiveStorageCapacities);
  }
  void DrawCategoryIcons(std::uint8_t step, std::uint8_t phase) override {
    Either(DrawOwnedCategoryIcons, DrawLiveCategoryIcons, int{step},
           int{phase});
  }
  void DrawButtonPromptBackground(std::int32_t x, std::int32_t y,
                                  std::int32_t width,
                                  std::int32_t height) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::DrawButtonPromptBackground(
              ctx, {.x = x, .y = y, .w = width, .h = height});
        },
        [&] {
          Framework::DrawLiveButtonPromptBackground(x, y, width, height);
        });
  }
  // The Live entry's null `before` is the overlay table's head, which is the
  // default Layer.
  void DrawButtonIcon(Framework::ButtonIcon button, std::int32_t x,
                      std::int32_t y) override {
    Route(
        [&](Framework::Context& ctx) {
          Framework::DrawButtonIcon(ctx, button, x, y, Framework::Layer{});
        },
        [&] { Framework::DrawLiveButtonIcon(button, x, y, nullptr); });
  }
  void DrawCapacityCount(std::int32_t limit, std::int32_t xy,
                         std::int32_t count) override {
    Either(DrawOwnedCapacityCount, DrawLiveCapacityCount, limit, xy, count);
  }

 private:
  ItemRowsWorkspace& Workspace() {
    if (workspace_ == nullptr) Refuse("item row workspace not acquired");
    return *workspace_;
  }

  Framework::MenuRow& Row(std::int32_t row) {
    return Route(
        [&](Framework::Context& ctx) -> Framework::MenuRow& {
          return Framework::MenuItem(ctx, row);
        },
        [&]() -> Framework::MenuRow& { return Framework::LiveMenuRow(row); });
  }

  // `live` without a framework context, otherwise `typed` on its State.
  template <typename Typed, typename Live>
  auto Route(Typed&& typed, Live&& live) -> std::invoke_result_t<Live> {
    if (framework_ == nullptr) return std::invoke(std::forward<Live>(live));
    return std::invoke(std::forward<Typed>(typed), *framework_);
  }

  // `live(arguments...)` without a framework context, otherwise
  // `owned(context, arguments...)`.
  template <typename Owned, typename Live, typename... Arguments>
  auto Either(Owned&& owned, Live&& live, Arguments... arguments)
      -> std::invoke_result_t<Live, Arguments...> {
    if (framework_ == nullptr) {
      return std::invoke(std::forward<Live>(live), arguments...);
    }
    return std::invoke(std::forward<Owned>(owned), *framework_, arguments...);
  }

  // A call into copied MENUD code.
  template <typename Function, typename... Arguments>
  auto Call(Function&& function, Arguments&&... arguments)
      -> std::invoke_result_t<Function, Arguments...> {
    return std::invoke(std::forward<Function>(function),
                       std::forward<Arguments>(arguments)...);
  }

  ItemRowsWorkspace* workspace_ = nullptr;
  std::array<std::optional<RecordView>, kStorageCount> records_;
  TransferScreenState& owned_;
  Framework::Context* framework_;
};

struct RowArguments {
  VS::Items::ContainerData* container;
  char** row_strings;
  int* row_types;
  char* buffer;
  int index;
};

std::span<std::uint8_t> RowBuffer(char* buffer) {
  if (buffer == nullptr) return {};
  return {reinterpret_cast<std::uint8_t*>(buffer),
          Framework::kRowDescriptionBufferBytes};
}

void StoreRowText(const Framework::ItemRowText& text,
                  const RowArguments& arguments, char* weapon_name) {
  if (text.name) {
    arguments.row_strings[0] = Framework::ResolveLiveItemRowText(
        *text.name, arguments.buffer, weapon_name);
  }
  if (text.description) {
    arguments.row_strings[1] = Framework::ResolveLiveItemRowText(
        *text.description, arguments.buffer, weapon_name);
  }
  *arguments.row_types = static_cast<int>(text.row_type);
}

template <typename Table>
void RequireRow(const RowArguments& arguments, const Table& table) {
  if (arguments.container == nullptr || arguments.row_strings == nullptr ||
      arguments.row_types == nullptr) {
    Refuse("missing item row output");
  }
  if (arguments.index < 0 ||
      static_cast<std::size_t>(arguments.index) >= std::size(table)) {
    Refuse("item row outside its record table");
  }
}

template <typename Entry>
auto Guard(std::string_view name, Entry&& entry) -> decltype(entry()) {
  try {
    return entry();
  } catch (const Refusal& refusal) {
    Warn(name, refusal.reason);
    if constexpr (!std::is_void_v<decltype(entry())>) return {};
  }
}
}  // namespace

void LiveBuildWeaponRow(VS::Items::ContainerData* container, char** row_strings,
                        int* row_types, char* buffer, int index) {
  Guard("BuildWeaponRow", [&] {
    const RowArguments arguments{container, row_strings, row_types, buffer,
                                 index};
    if (container == nullptr) Refuse("missing item row output");
    RequireRow(arguments, container->weapons);
    auto& legacy = container->weapons[index];
    RecordView records(container);
    Framework::LiveItemRowsHost host;
    const auto row = BuildWeaponRow(host, legacy, records, RowBuffer(buffer));
    Items::Live::WarnRefusal("BuildContainerWeaponRow", row.status);
    StoreRowText(row.text, arguments, legacy.name.data());
  });
}

void LiveBuildShieldRow(VS::Items::ContainerData* container, char** row_strings,
                        int* row_types, char* buffer, int index) {
  Guard("BuildShieldRow", [&] {
    const RowArguments arguments{container, row_strings, row_types, buffer,
                                 index};
    if (container == nullptr) Refuse("missing item row output");
    RequireRow(arguments, container->shields);
    RecordView records(container);
    Framework::LiveItemRowsHost host;
    const auto text = BuildShieldRow(host, container->shields[index], records,
                                     RowBuffer(buffer));
    StoreRowText(text, arguments, nullptr);
  });
}

int LiveUpdateItemList(int transfer_direction_selection) {
  return Guard("UpdateItemList", [&] {
    TransferScreenState& screen = ModuleScreen();
    LiveTransferWorld world(screen, nullptr);
    return UpdateItemList(transfer_direction_selection, screen.item_list,
                          world);
  });
}

int LiveUpdateTransferDirection(int initialize_direction_menu) {
  return Guard("UpdateTransferDirection", [&] {
    TransferScreenState& screen = ModuleScreen();
    LiveTransferWorld world(screen, nullptr);
    return UpdateTransferDirection(initialize_direction_menu, screen.direction,
                                   world);
  });
}

int LiveUpdateScreen(std::uint8_t* screen_step) {
  return Guard("UpdateScreen", [&] {
    if (screen_step == nullptr) Refuse("missing screen step");
    TransferScreenState& screen = ModuleScreen();
    LiveTransferWorld world(screen, nullptr);
    return UpdateScreen(*screen_step, screen.screen, world);
  });
}

int LiveUpdateOwnedScreen(Framework::Context& framework,
                          std::uint8_t& screen_step,
                          TransferScreenState& owned) {
  return Guard("UpdateOwnedScreen", [&] {
    LiveTransferWorld world(owned, &framework);
    return UpdateScreen(screen_step, owned.screen, world);
  });
}

std::uint64_t RefusedLiveContainerTransferCount() { return refusals; }
}  // namespace VS::Menu::container
