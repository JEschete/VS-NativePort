#include "Menu/Container/ContainerPendingRowsLive.hpp"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <vector>

#include "Core/Diagnostics.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTransfersLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerPendingRows.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/Container/Storage.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Render/EncodedText.hpp"

namespace VS::Menu::container {
namespace {
[[noreturn]] void Refuse(std::string_view reason) {
  VS::Core::Errorf("menu.container",
                   "Container pending/item rows refused: %.*s",
                   static_cast<int>(reason.size()), reason.data());
  std::abort();
}

class LiveWorld final : public ContainerItemRowsWorld {
 public:
  explicit LiveWorld(ItemRowsWorkspace* rows = nullptr) : rows_(rows) {}

  std::vector<Items::ItemHandle>& PendingTransfers() override {
    auto* const owner = Framework::SessionContainer().storage;
    if (owner == nullptr) Refuse("missing pending-transfer owner");
    return owner->items_to_transfer;
  }
  Items::ContainerWorld& StagingRecords() override {
    auto* const owner = Framework::SessionContainer().storage;
    if (owner == nullptr) Refuse("missing staged inventory owner");
    staged_owner_ = &owner->staged_transfer;
    return staged_.emplace(staged_owner_);
  }
  std::vector<Items::ItemHandle> CaptureOrder(
      Items::ItemCategory category) override {
    return Items::LiveContainerCategoryOrder(category, containerData);
  }
  Items::ContainerWorld& ActiveRecords() override {
    if (containerData == nullptr) Refuse("missing container inventory owner");
    active_owner_ = &containerData->items;
    return active_.emplace(active_owner_);
  }
  Framework::ItemTextHost& TextHost(
      const Items::InventoryModel& inventory) override {
    return host_.emplace(nullptr, &inventory);
  }
  std::span<std::uint8_t> Description(std::size_t row) override {
    auto& rows = Rows(row);
    return std::span(rows.descriptions)
        .subspan(row * Framework::kRowDescriptionBufferBytes,
                 Framework::kRowDescriptionBufferBytes);
  }
  void StoreRow(const ContainerRowOutput& output) override {
    auto& rows = Rows(output.row);
    const auto* const owner = output.storage == ItemRowStorage::kStaged
                                  ? staged_owner_
                                  : active_owner_;
    if (owner == nullptr || !owner->Check(output.item)) {
      Refuse("container row has a stale or foreign inventory owner");
    }
    auto& target = rows.texts[output.row];
    auto& label = rows.labels[output.row];
    target = {};
    label = {};
    rows.types[output.row] = static_cast<int>(output.text.row_type);
    if (output.label) {
      label.name = output.label->name;
      target.name_id = label.name;
      target.help_id = label.help.emplace(output.label->help);
      return;
    }
    if (!output.text.name_id.empty()) {
      label.name = output.text.name_id;
      target.name_id = label.name;
    }
    if (output.text.help_id) {
      target.help_id = label.help.emplace(*output.text.help_id);
      target.detail = output.text.DetailLine();
    }
    if (output.text.name &&
        output.text.name->source != Framework::TextSource::kNone) {
      const auto source =
          ResolveText(*output.text.name, *owner, Description(output.row));
      auto& name = rows.names[output.row];
      name.fill(Render::kTextTerminator);
      std::copy_n(source.begin(),
                  std::min(source.size(), Framework::kRowNameCopyBytes),
                  name.begin());
      target.name = name;
    }
    if (output.text.description &&
        output.text.description->source != Framework::TextSource::kNone) {
      auto buffer = Description(output.row);
      const auto source = ResolveText(*output.text.description, *owner, buffer);
      std::array<std::uint8_t, Framework::kRowDescriptionBufferBytes>
          description;
      description.fill(Render::kTextTerminator);
      std::copy_n(source.begin(),
                  std::min(source.size(), Framework::kRowDescriptionCopyBytes),
                  description.begin());
      std::ranges::copy(description, buffer.begin());
      target.description = buffer;
    }
  }
  void AddRowFlags(std::size_t row, std::uint32_t flags) override {
    auto& type = Rows(row).types[row];
    type = static_cast<int>(static_cast<std::uint32_t>(type) | flags);
  }
  void ReportItemStatus(Items::ItemsStatus status) override {
    Items::Live::WarnRefusal("BuildContainerWeaponRow", status);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    container::Refuse(reason);
  }

 private:
  std::span<const std::uint8_t> ResolveText(
      Framework::TextRef text, const Items::InventoryModel& owner,
      std::span<const std::uint8_t> buffer) {
    if (!host_) Refuse("missing native container text host");
    std::span<const std::uint8_t> source;
    switch (text.source) {
      case Framework::TextSource::kNone:
      case Framework::TextSource::kEmpty:
        return {};
      case Framework::TextSource::kHelp:
        source = host_->HelpText();
        break;
      case Framework::TextSource::kNames:
        source = host_->NameText();
        break;
      case Framework::TextSource::kBuffer:
        source = buffer;
        break;
      case Framework::TextSource::kWeaponName: {
        const auto* weapon = text.item ? owner.Weapon(*text.item) : nullptr;
        if (weapon == nullptr) Refuse("missing native weapon row name");
        source = {reinterpret_cast<const std::uint8_t*>(weapon->name.data()),
                  weapon->name.size()};
        break;
      }
    }
    if (text.offset >= source.size()) {
      Refuse("container row text outside its owner");
    }
    source = source.subspan(text.offset);
    if (text.source == Framework::TextSource::kNames) {
      source =
          source.first(std::min(source.size(), Framework::kItemNameRowBytes));
    }
    return source;
  }

  ItemRowsWorkspace& Rows(std::size_t row) {
    if (rows_ == nullptr || row >= rows_->types.size() ||
        row >= rows_->names.size() || row >= rows_->texts.size() ||
        row >= rows_->labels.size() ||
        rows_->descriptions.size() / Framework::kRowDescriptionBufferBytes <=
            row) {
      Refuse("container row outside its native workspace");
    }
    return *rows_;
  }
  ItemRowsWorkspace* rows_;
  Items::InventoryModel* active_owner_ = nullptr;
  Items::InventoryModel* staged_owner_ = nullptr;
  std::optional<Items::LiveContainerWorld> active_;
  std::optional<Items::LiveContainerWorld> staged_;
  std::optional<Framework::LiveItemRowsHost> host_;
};
}  // namespace

// decomp: func_801069B0 (src/MENU/MENUD.PRG/234.c:2062), 801069B0.
int FindLivePendingTransfer(Items::ItemHandle item) {
  LiveWorld world;
  return FindPendingTransfer(item, world);
}

// decomp: func_80106A04 (src/MENU/MENUD.PRG/234.c:2074), 80106A04.
void AppendLivePendingTransfer(Items::ItemHandle item) {
  LiveWorld world;
  AppendPendingTransfer(item, world);
}

// decomp: func_80106A50 (src/MENU/MENUD.PRG/234.c:2089), 80106A50.
void RebuildLivePendingTransfers() {
  LiveWorld world;
  RebuildPendingTransfers(world);
}

// decomp: func_80106C64 (src/MENU/MENUD.PRG/234.c:2146), 80106C64.
int BuildLiveItemRows(int category, ItemRowsWorkspace& rows) {
  if (category < 0 ||
      static_cast<std::size_t>(category) >= Items::kItemCategoryCount) {
    Refuse("item row category outside container categories");
  }
  LiveWorld world(&rows);
  return BuildItemRows(static_cast<Items::ItemCategory>(category), world);
}
}  // namespace VS::Menu::container
