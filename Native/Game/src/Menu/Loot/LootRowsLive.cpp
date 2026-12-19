// Hand-maintained (tools/port/owned.csv).
// Live binding for the loot screen's rows (LootRows.hpp): the working
// inventory (stagedInventory), its rows and cursor, the pending loot
// records and Ashley's inventory for the room checks.
#include "Menu/Loot/LootRowsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Loot/LootRows.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootStaging.hpp"
#include "Menu/Loot/Paging.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"

static_assert(static_cast<std::size_t>(VS::Menu::Loot::kRowCapacity) ==
              VS::Menu::Loot::kLootRowCapacity);

namespace VS::Menu::Loot::Live {
namespace {
namespace items = VS::Items;
namespace item_live = VS::Items::Live;

// The batch the current rows came from and the loot records it reads.
struct Paging {
  StagingBatch batch{};
  std::vector<VS::Items::BattleLoot*> sources;
};

Paging& PagingState() {
  static Paging paging;
  return paging;
}

// Ashley's room for each row, checked with the copy the claim makes.
class AshleyClaimCheck final : public ClaimCheck {
 public:
  explicit AshleyClaimCheck(const char* operation) : operation_(operation) {}

  bool Fits(const LootRow& row, const items::InventoryModel& staged) override {
    const auto status = CheckLootRow(row, staged);
    item_live::WarnRefusal(operation_, status);
    return status == items::ItemsStatus::kOk &&
           CanClaimStagedItem(items::LiveInventory(), row.item, staged)
               .has_value();
  }

 private:
  const char* operation_;
};

std::span<LootRow> LiveRows() { return {lootList, lootListCapacity}; }

// The screen owns one row per slot allowed by the staging policy.
std::optional<LootStaging> Load(const char* operation) {
  if (stagedInventory == nullptr || lootList == nullptr) {
    item_live::WarnNullRecord(operation);
    return std::nullopt;
  }
  return LootStaging{.inventory = *stagedInventory,
                     .rows = LiveRows(),
                     .cursor = {.count = lootListCount,
                                .offset = lootListOffset,
                                .selected = selectedLoot},
                     .batch = PagingState().batch,
                     .difficulty = static_cast<std::uint8_t>(
                         VS::State::stateFlags.difficulty)};
}

void Store(const LootStaging& staging) {
  lootListCount = staging.cursor.count;
  lootListOffset = staging.cursor.offset;
  selectedLoot = staging.cursor.selected;
}

// Runs `apply` over the loaded rows with Ashley's room checks.
template <typename Apply>
void Update(const char* operation, Apply&& apply) {
  auto staging = Load(operation);
  if (!staging) return;
  AshleyClaimCheck check(operation);
  std::forward<Apply>(apply)(*staging, check);
  Store(*staging);
}

std::vector<items::BattleLoot> TypedSources() {
  std::vector<items::BattleLoot> records;
  records.reserve(PagingState().sources.size());
  for (const auto* source : PagingState().sources) {
    records.push_back(*source);
  }
  return records;
}
}  // namespace

void RefreshClaimableRows() {
  Update("Menu::Loot::RefreshClaimableRows",
         [](LootStaging& staging, ClaimCheck& check) {
           VS::Menu::Loot::RefreshClaimableRows(staging, check);
         });
}

void AppendLootRow(items::ItemCategory category, items::ItemHandle item) {
  constexpr const char* kOperation = "Menu::Loot::AppendLootRow";
  if (category >= items::ItemCategory::kManage) {
    item_live::WarnRefusal(kOperation, items::ItemsStatus::kCategoryOutOfRange);
    return;
  }
  auto staging = Load(kOperation);
  if (!staging) return;
  if (!VS::Menu::Loot::AppendLootRow(*staging, category, item)) {
    item_live::WarnRefusal(kOperation, items::ItemsStatus::kSlotOutOfRange);
    return;
  }
  Store(*staging);
}

int CountContainedCategory(int counted_category, LootRow* row) {
  constexpr const char* kOperation = "Menu::Loot::CountContainedCategory";
  if (row == nullptr || stagedInventory == nullptr) {
    item_live::WarnNullRecord(kOperation);
    return 0;
  }
  // The original counts nothing for the manage row or a larger category.
  if (counted_category < 0 ||
      counted_category >= static_cast<int>(items::kItemCategoryCount)) {
    return 0;
  }
  const auto count = VS::Menu::Loot::CountContainedCategory(
      static_cast<items::ItemCategory>(counted_category), *row,
      *stagedInventory);
  item_live::WarnRefusal(kOperation, count.status);
  return count.count;
}

int IsDropAllowed(int difficulty_flags) {
  return DropDifficultyMatch(
      difficulty_flags,
      static_cast<std::uint8_t>(VS::State::stateFlags.difficulty));
}

void StageDropRecord(VS::Items::BattleLoot* record) {
  constexpr const char* kOperation = "Menu::Loot::StageDropRecord";
  if (record == nullptr) {
    item_live::WarnNullRecord(kOperation);
    return;
  }
  auto& sources = PagingState().sources;
  std::size_t index = 0;
  while (index < sources.size() && sources[index] != record) ++index;
  if (index == sources.size()) sources.push_back(record);
  Update(kOperation, [record, index](LootStaging& staging, ClaimCheck& check) {
    VS::Menu::Loot::StageDropRecord(*record, index, staging, check);
  });
}

void BuildStagedInventory(VS::Items::LootListNode* node) {
  constexpr const char* kOperation = "Menu::Loot::BuildStagedInventory";
  auto& sources = PagingState().sources;
  sources.clear();
  for (; node != nullptr; node = node->next) sources.push_back(&node->loot);
  if (sources.empty()) {
    if (VS::Menu::Framework::SessionLootEntry() == nullptr) {
      item_live::WarnNullRecord(kOperation);
    } else {
      sources.push_back(VS::Menu::Framework::SessionLootEntry());
    }
  }
  const auto records = TypedSources();
  Update(kOperation, [&records](LootStaging& staging, ClaimCheck& check) {
    VS::Menu::Loot::BuildStagedInventory(records, staging, check);
  });
}

void RecordClaimedKey(int item_id) {
  if (const auto flag = ClaimedKeyFlag(item_id)) {
    VS::State::SetLiveScriptFlag(*flag, 1);
  }
}

void ResetPaging() {
  auto& paging = PagingState();
  paging.batch = {};
  paging.sources.clear();
}

int AdvanceStagedInventory() {
  namespace loot = VS::Menu::Loot;
  auto& paging = PagingState();
  if (!paging.batch.deferred) return 0;
  auto records = TypedSources();
  bool advanced = false;
  Update("Menu::Loot::AdvanceStagedInventory",
         [&records, &advanced](loot::LootStaging& staging,
                               loot::ClaimCheck& check) {
           advanced = loot::AdvanceStagedInventory(records, staging, check);
         });
  for (std::size_t i = 0; i < records.size(); ++i) {
    *paging.sources[i] = records[i];
  }
  return advanced ? 1 : 0;
}
}  // namespace VS::Menu::Loot::Live
