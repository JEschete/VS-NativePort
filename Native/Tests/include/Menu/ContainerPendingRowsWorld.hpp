#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <functional>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Items/ContainerTestModels.hpp"
#include "Menu/Container/ContainerPendingRows.hpp"
#include "Render/EncodedText.hpp"

namespace container_pending_rows_tests {
namespace rows = VS::Menu::container;
namespace items = VS::Items;
namespace framework = VS::Menu::Framework;
inline constexpr auto kRowCount = items::kContainerMisc;
inline constexpr std::uint16_t kMiscId = 323;
inline constexpr std::uint16_t kGemId = 261;
inline constexpr std::uint8_t kGripId = 96;
inline constexpr std::uint8_t kShieldId = 127;
inline constexpr std::uint8_t kArmorId = 143;
inline constexpr std::uint32_t kRestrictionMask = 0xFF01;
inline constexpr std::uint32_t kEquipped = 0xCA00;
inline constexpr std::uint32_t kAttached = 0xCC00;
inline constexpr std::uint32_t kPendingAttached = 0xCC01;
inline constexpr std::size_t kEncodedNameBytes = 24;
inline constexpr std::size_t kHandCategories = 10;
inline constexpr std::size_t kLastMiscSlot = kRowCount - 1;
inline constexpr std::size_t kLastGemSlot = 191;
inline constexpr std::size_t kLastPartSlot = 63;

inline std::vector<std::uint8_t> ReadText(const char* path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) throw std::runtime_error("missing required original item text");
  return {std::istreambuf_iterator<char>(stream), {}};
}

inline void LoadContainerMenuText(std::span<std::byte> target) {
  constexpr std::size_t kMenuTextOffset = 0x6D2C;
  const auto module = ReadText(R"(Native\data\disc\MENU\MENUD.PRG)");
  if (kMenuTextOffset > module.size() ||
      target.size() > module.size() - kMenuTextOffset) {
    throw std::runtime_error("short original container dialog text");
  }
  std::ranges::transform(
      std::span(module).subspan(kMenuTextOffset, target.size()), target.begin(),
      [](std::uint8_t byte) { return std::byte{byte}; });
}

struct RowTextHost final : framework::ItemTextHost {
  std::vector<std::uint8_t> help =
      ReadText(R"(Native\data\disc\MENU\ITEMHELP.BIN)");
  std::vector<std::uint8_t> names =
      ReadText(R"(Native\data\disc\MENU\ITEMNAME.BIN)");
  std::array<std::uint8_t, kHandCategories> hands{0, 0, 1, 0, 1, 0, 1, 1, 1, 0};
  VS::Render::EncodedTextArguments arguments{};
  std::function<void()> on_string;
  const items::InventoryModel* inventory = nullptr;

  void Refuse(std::string_view reason) override {
    throw std::out_of_range(std::string(reason));
  }
  std::span<const std::uint8_t> HelpText() override { return help; }
  std::span<const std::uint8_t> NameText() override { return names; }
  std::span<const std::uint8_t> WeaponHands() override { return hands; }
  VS::Render::EncodedTextArguments TextArguments() override {
    return arguments;
  }
  void SetStringArgument(std::size_t slot,
                         std::span<const std::uint8_t> text) override {
    arguments.strings.at(slot) = text;
    if (on_string) on_string();
  }
  const items::InventoryModel* Inventory() override { return inventory; }
};

struct Records final : items::ContainerWorld {
  items::ContainerStorage storage = container_test_models::Storage();
  std::function<void()> on_read;
  unsigned reads = 0;

  items::InventoryModel& Inventory() override {
    ++reads;
    if (on_read) on_read();
    return storage.items;
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    storage.Refuse(reason);
  }
};

struct StoredRow {
  framework::ItemRowText text{};
  rows::ItemRowStorage storage{};
  items::ItemHandle item;
  Records* records = nullptr;
  bool stored = false;
};

enum class Event : std::uint8_t { kPending, kStaging, kActive, kOrder, kStore };

struct World final : rows::ContainerItemRowsWorld {
  RowTextHost host;
  Records first;
  Records second;
  Records* active = &first;
  Records* staging = &second;
  Records* captured_active = nullptr;
  Records* captured_staging = nullptr;
  std::vector<items::ItemHandle> first_pending;
  std::vector<items::ItemHandle> second_pending;
  std::vector<items::ItemHandle>* pending = &first_pending;
  std::array<std::array<std::uint8_t, framework::kRowDescriptionBufferBytes>,
             kRowCount>
      descriptions{};
  std::array<std::uint32_t, kRowCount> types{};
  std::array<StoredRow, kRowCount> output{};
  std::function<void(Event)> callback;
  std::function<void(std::size_t)> on_store;
  std::size_t short_description = kRowCount;
  unsigned staging_queries = 0;
  unsigned active_queries = 0;
  unsigned order_queries = 0;

  void Call(Event event) {
    if (callback) callback(event);
  }
  std::vector<items::ItemHandle>& PendingTransfers() override {
    Call(Event::kPending);
    return *pending;
  }
  items::ContainerWorld& StagingRecords() override {
    ++staging_queries;
    Call(Event::kStaging);
    captured_staging = staging;
    return *staging;
  }
  std::vector<items::ItemHandle> CaptureOrder(
      items::ItemCategory category) override {
    ++order_queries;
    Call(Event::kOrder);
    return active->storage.Order(category);
  }
  items::ContainerWorld& ActiveRecords() override {
    ++active_queries;
    Call(Event::kActive);
    captured_active = active;
    return *active;
  }
  framework::ItemTextHost& TextHost(
      const items::InventoryModel& inventory) override {
    host.inventory = &inventory;
    return host;
  }
  std::span<std::uint8_t> Description(std::size_t row) override {
    auto buffer = std::span(descriptions.at(row));
    return row == short_description ? buffer.first(buffer.size() - 1) : buffer;
  }
  void StoreRow(const rows::ContainerRowOutput& value) override {
    output.at(value.row) = {
        .text = value.text,
        .storage = value.storage,
        .item = value.item,
        .records = value.storage == rows::ItemRowStorage::kStaged
                       ? captured_staging
                       : captured_active,
        .stored = true};
    types.at(value.row) = value.text.row_type;
    Call(Event::kStore);
    if (on_store) on_store(value.row);
  }
  void AddRowFlags(std::size_t row, std::uint32_t flags) override {
    types.at(row) |= flags;
  }
  void ReportItemStatus(items::ItemsStatus status) override {
    if (status != items::ItemsStatus::kOk) Refuse(items::Describe(status));
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    throw std::out_of_range(std::string(reason));
  }
  void Select(items::ItemCategory category,
              std::span<const items::ItemHandle> handles) {
    first.storage.SetOrder(category, handles);
  }
};

inline void Populate(Records& records) {
  namespace sample = container_test_models;
  auto weapon = sample::Weapon();
  weapon.name[0] = 1;
  weapon.name[1] = static_cast<char>(VS::Render::kTextTerminator);
  sample::Take(records.storage.items.Deliver(std::move(weapon)));
  sample::Take(records.storage.items.Deliver(sample::Shield()));
  sample::Take(records.storage.items.Add(sample::Armor()));
  sample::Take(records.storage.items.Add(sample::Gem()));
  sample::Take(records.storage.items.Add(sample::Misc(1)));
  records.storage.RebuildOrders();
}
}  // namespace container_pending_rows_tests
