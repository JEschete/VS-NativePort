#include <process.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Core/Log.hpp"
#include "Items/ContainerGemCountsLive.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Container/ContainerCapacityLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/ContainerCapacityLiveFixture.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Program.hpp"
#include "Platform/App.hpp"
#include "Render/GameFont.hpp"
#include "Render/Sprites.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Legacy::GpuHandle;
using VS::Legacy::GpuPointer;

namespace {
namespace items = VS::Items;
namespace capacity = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace live = container_capacity_live_tests;
namespace equipment = equipment_detail_tests;
namespace model = container_test_models;
using Table = items::InventoryTable;
using live::LiveFixture;

struct LogScope {
  VS::Core::LogObserver previous;
  explicit LogScope(VS::Core::LogObserver observer)
      : previous(VS::Core::SetLogObserver(std::move(observer))) {}
  ~LogScope() { VS::Core::SetLogObserver(std::move(previous)); }
  LogScope(const LogScope&) = delete;
  LogScope& operator=(const LogScope&) = delete;
  LogScope(LogScope&&) = delete;
  LogScope& operator=(LogScope&&) = delete;
};

std::uint32_t GlyphWidth(char letter) {
  const auto glyph = static_cast<std::size_t>(letter - ' ');
  return (VS::Render::compactGlyphWidths[glyph / 2] >>
          ((glyph % 2) * equipment::kNibbleBits)) &
         equipment::kWidthMask;
}
}  // namespace

TEST_CASE("F02971 live emits actual compact packets, colors and palette",
          "[container-capacity-live][F02971]") {
  LiveFixture fixture;
  constexpr auto kPosition = framework::PackXy(112, 100);
  constexpr int kLimit = 8;
  constexpr int kUsed = 3;
  constexpr std::size_t kGlyphCount = 3;
  constexpr std::uint32_t kBelowHalf = 0x804020;
  capacity::DrawLiveCapacityCount(kLimit, static_cast<int>(kPosition), kUsed);
  const auto sprites = fixture.Sprites();
  REQUIRE(sprites.size() == kGlyphCount);
  CHECK(fixture.Line(100) == "3/8");
  CHECK(sprites.front().compact);
  CHECK((sprites.front().color & equipment::kRgbMask) == kBelowHalf);
  CHECK((sprites.front().texture >> framework::kHalfwordShift) ==
        equipment::kCompactClut);
  CHECK(sprites.front().position == kPosition - 32U - GlyphWidth('3'));
  constexpr std::size_t kDrawModeWords = 2;
  const auto* cursor = static_cast<const std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  CHECK(cursor - (fixture.primitives.data() + 1) ==
        kGlyphCount * (equipment::kCompactWords + kDrawModeWords));
}

TEST_CASE("F02971 live half equality is gray on the real overlay chain",
          "[container-capacity-live][F02971]") {
  LiveFixture fixture;
  constexpr auto kPosition = framework::PackXy(112, 100);
  constexpr int kLimit = 8;
  constexpr int kHalf = 4;
  capacity::DrawLiveCapacityCount(kLimit, static_cast<int>(kPosition), kHalf);
  const auto sprites = fixture.Sprites();
  REQUIRE_FALSE(sprites.empty());
  CHECK((sprites.front().color & equipment::kRgbMask) ==
        VS::Render::kCompactTextGray);
  CHECK(GpuPointer(GpuHandle(fixture.primitives.data() + 1)) ==
        fixture.primitives.data() + 1);
}

TEST_CASE("F02972 live measures all seven owners with genuine space glyphs",
          "[container-capacity-live][F02972]") {
  LiveFixture fixture;
  for (std::size_t value = 0; value < live::kRealCategories; ++value) {
    const auto category = static_cast<items::ItemCategory>(value);
    LiveFixture::Fill(fixture.containers.storage->gadget_bag.items, category,
                      value + 1);
    LiveFixture::Fill(fixture.containers.storage->container.items, category,
                      value + 2);
  }
  capacity::DrawLiveStorageCapacities();
  constexpr std::size_t kGlyphCountIncludingSpace = 108;
  CHECK(fixture.Sprites().size() == kGlyphCountIncludingSpace);
  CHECK(fixture.Line(88) == "GADGET BAGCONTAINER");
  CHECK(fixture.Line(100) == "1/8WEAPON2/32");
  CHECK(fixture.Line(172) == "7/64MISC8/256");
  CHECK(std::ranges::all_of(
      fixture.Sprites(), [](const equipment::DrawnSprite& sprite) {
        return sprite.compact &&
               sprite.draw_mode == VS::Render::kDefaultSpriteDrawMode &&
               sprite.texture >> framework::kHalfwordShift ==
                   equipment::kCompactClut;
      }));
}

TEST_CASE(
    "F02972 live reloads the actual workspace after a render-log callback",
    "[container-capacity-live][F02972]") {
  // Render diagnostics are process-wide and report only power-of-two counts.
  const auto arguments = std::to_array<std::string>(
      {(VS::Platform::ExecutableDir() / "VS.Tests.exe").string(),
       "[.container-capacity-owner-rebind]", "--reporter", "compact"});
  const auto output =
      VS::Platform::ExecutableDir() /
      ("container-capacity-owner-rebind-" + std::to_string(_getpid()) + ".log");
  CAPTURE(output);
  const auto result = VS::Platform::RunProcess(arguments, output);
  REQUIRE(result.has_value());
  CHECK(*result == 0);
  if (*result == 0) {
    std::error_code remove_error;
    std::filesystem::remove(output, remove_error);
    CHECK_FALSE(remove_error);
  }
}

TEST_CASE("F02972 isolated callback retains the original workspace and packets",
          "[.container-capacity-owner-rebind]") {
  LiveFixture fixture;
  auto& next = *fixture.containers.replacement;
  model::Take(next.gadget_bag.items.Add(model::Gem()));
  model::Take(next.container.items.Add(model::Blade()));
  const auto before = VS::Render::DroppedLiveUiPacketCount();
  bool replaced = false;
  LogScope observer([&](const VS::Core::LogRecord& record) {
    if (record.channel == "render" && !replaced) {
      replaced = true;
      VS::Menu::Framework::SessionContainer().storage = &next;
      VS::Render::legacyPrimitiveBuffers[0] = fixture.primitives.data() + 1;
    }
  });
  VS::Render::legacyPrimitiveBuffers[0] = nullptr;
  capacity::DrawLiveStorageCapacities();
  CHECK(replaced);
  CHECK(VS::Render::DroppedLiveUiPacketCount() > before);
  CHECK(fixture.Line(112) == "0/16BLADE1/64");
  CHECK(fixture.Line(160) == "1/48GEM0/192");
}

TEST_CASE(
    "F02973 live uses current last-slot records and production stat helpers",
    "[container-capacity-live][F02973]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container.items;
  const auto weapon = LiveFixture::AddWeapon(owner);
  CHECK(items::CountLiveContainerWeaponGems(weapon) == 2);
  VS::Items::WeaponLoadout loadout{};
  capacity::BuildLiveWeaponStats(&loadout, weapon, &owner);
  CHECK(loadout.inventory_item == weapon);
  auto& next = fixture.containers.replacement->container;
  const auto next_weapon = model::Take(next.items.Deliver(model::Weapon()));
  VS::Menu::container::containerData = &next;
  CHECK(items::CountLiveContainerWeaponGems(next_weapon) == 0);
}

TEST_CASE("F02974 live respects unsigned fourth references and changed owners",
          "[container-capacity-live][F02974]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container.items;
  const auto shield = model::Take(owner.Deliver(
      model::Shield({model::Gem(), model::Gem(262), model::Gem(263)})));
  CHECK(items::CountLiveContainerShieldGems(shield) == 3);
  auto& next = fixture.containers.replacement->gadget_bag;
  const auto next_shield =
      model::Take(next.items.Deliver(model::Shield({model::Gem()})));
  VS::Menu::container::containerData = &next;
  CHECK(items::CountLiveContainerShieldGems(next_shield) == 1);
}

TEST_CASE("F02975 live measures stock receiving equality in every category",
          "[container-capacity-live][F02975]") {
  LiveFixture fixture;
  auto& target = fixture.containers.storage->gadget_bag.items;
  for (std::size_t value = 0; value < live::kRealCategories; ++value) {
    const auto category = static_cast<items::ItemCategory>(value);
    const auto limit = items::kCategoryCapacities.at(value);
    LiveFixture::Fill(target, category, limit - 1);
    CHECK(capacity::WouldExceedLiveCapacity(static_cast<int>(value), 1) == 0);
    CHECK(capacity::WouldExceedLiveCapacity(static_cast<int>(value), 2) == 1);
  }
}

TEST_CASE("F02975 live uses nonzero direction, full gems and staging",
          "[container-capacity-live][F02975]") {
  LiveFixture fixture;
  auto& target = fixture.containers.storage->container.items;
  constexpr int kGemCategory = static_cast<int>(items::ItemCategory::kGem);
  constexpr std::uint8_t kNonzeroDirection = 255;
  VS::Menu::container::browsingGadgetBag = kNonzeroDirection;
  VS::Menu::container::otherStorage = &fixture.containers.storage->container;
  LiveFixture::Fill(target, items::ItemCategory::kGem, live::kLastGem);
  CHECK(capacity::WouldExceedLiveCapacity(kGemCategory, 1) == 0);
  model::Take(fixture.containers.storage->staged_transfer.Add(model::Gem()));
  CHECK(capacity::WouldExceedLiveCapacity(kGemCategory, 1) == 1);
  VS::Menu::container::otherStorage =
      &fixture.containers.replacement->gadget_bag;
  CHECK(capacity::WouldExceedLiveCapacity(kGemCategory, 1) == 0);
}

TEST_CASE("F02975 live zero-capacity policies retain actual native owners",
          "[container-capacity-live][F02975]") {
  LiveFixture fixture;
  auto policy = items::kStoragePolicy;
  policy.capacities.fill(0);
  fixture.containers.storage->container = model::Storage(policy);
  VS::Menu::container::otherStorage = &fixture.containers.storage->container;
  VS::Menu::container::browsingGadgetBag = 1;
  constexpr int kMisc = static_cast<int>(items::ItemCategory::kMisc);
  CHECK(capacity::WouldExceedLiveCapacity(kMisc, 0) == 0);
  CHECK(capacity::WouldExceedLiveCapacity(kMisc, 1) == 1);
}

TEST_CASE("F02976 live checks every mandatory weapon component capacity",
          "[container-capacity-live][F02976]") {
  constexpr std::array kCategories{
      items::ItemCategory::kWeapon, items::ItemCategory::kBlade,
      items::ItemCategory::kGrip, items::ItemCategory::kGem};
  for (const auto blocked : kCategories) {
    LiveFixture fixture;
    const auto weapon =
        LiveFixture::AddWeapon(fixture.containers.storage->container.items);
    const auto value = static_cast<std::size_t>(blocked);
    LiveFixture::Fill(fixture.containers.storage->gadget_bag.items, blocked,
                      items::kCategoryCapacities.at(value));
    CHECK(capacity::LiveTransferCapacityError(weapon) == 2);
  }
}

TEST_CASE("F02976 live enforces exactly 64 native pending items",
          "[container-capacity-live][F02976]") {
  LiveFixture fixture;
  auto& staging = fixture.containers.storage->staged_transfer;
  LiveFixture::Fill(staging, items::ItemCategory::kMisc, 64);
  const auto gem = model::Take(
      fixture.containers.storage->container.items.Add(model::Gem()));
  CHECK(capacity::LiveTransferCapacityError(gem) == 1);
  model::Accept(staging.Remove(model::Handle(staging, Table::kMisc, 63)));
  CHECK(capacity::LiveTransferCapacityError(gem) == 0);
  CHECK(staging.State().misc.size() == 63);
}

TEST_CASE("F02976 live shield attached gems enforce real receiving equality",
          "[container-capacity-live][F02976]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container.items;
  const auto shield = model::Take(
      owner.Deliver(model::Shield({model::Gem(), model::Gem(262)})));
  constexpr auto kGem = static_cast<std::size_t>(items::ItemCategory::kGem);
  LiveFixture::Fill(fixture.containers.storage->gadget_bag.items,
                    items::ItemCategory::kGem,
                    items::kCategoryCapacities.at(kGem) - 2);
  CHECK(capacity::LiveTransferCapacityError(shield) == 0);
  model::Take(fixture.containers.storage->staged_transfer.Add(model::Gem()));
  CHECK(capacity::LiveTransferCapacityError(shield) == 2);
}

TEST_CASE("F02977 live restores an equipment tree and production loadout stats",
          "[container-capacity-live][F02977]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  const auto weapon = LiveFixture::AddWeapon(storage.staged_transfer);
  storage.items_to_transfer = {weapon};
  capacity::UndoLivePendingTransfer(0);
  VS::Items::WeaponLoadout loadout{};
  const auto restored = model::Handle(storage.container.items, Table::kWeapon);
  capacity::BuildLiveWeaponStats(&loadout, restored, &storage.container.items);
  CHECK(loadout.inventory_item == restored);
  CHECK(storage.staged_transfer.State().weapons.empty());
  CHECK(storage.staged_transfer.State().grips.empty());
  CHECK(storage.staged_transfer.State().gems.empty());
  CHECK(storage.items_to_transfer.empty());
}

TEST_CASE(
    "F02977 live restores a high-slot gem after its destination has space",
    "[container-capacity-live][F02977]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  items::InventoryState state;
  state.gems.push_back({191, model::Gem(262)});
  storage.staged_transfer = model::Model(items::kStoragePolicy, state);
  const auto gem = model::Handle(storage.staged_transfer, Table::kGem, 191);
  storage.items_to_transfer = {gem};
  LiveFixture::Fill(storage.container.items, items::ItemCategory::kGem,
                    items::kContainerCapacities.at(
                        static_cast<std::size_t>(items::ItemCategory::kGem)));
  const auto first = model::Handle(storage.container.items, Table::kGem);
  model::Accept(storage.container.items.Remove(first));
  capacity::UndoLivePendingTransfer(0);
  const auto restored = model::Handle(storage.container.items, Table::kGem);
  CHECK(storage.container.items.Gem(restored)->definition ==
        model::Gem(262).definition);
  CHECK(storage.staged_transfer.State().gems.empty());
  CHECK_FALSE(storage.staged_transfer.Check(gem).has_value());
  CHECK(storage.items_to_transfer.empty());
}

TEST_CASE("F02978 live stages native-width parts and clears the source tree",
          "[container-capacity-live][F02978]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  const auto weapon = LiveFixture::AddWeapon(storage.container.items);
  capacity::StageLiveItemTransfer(weapon);
  CHECK(storage.staged_transfer.State().weapons.size() == 1);
  CHECK(storage.staged_transfer.State().grips.size() == 1);
  CHECK(storage.staged_transfer.State().gems.size() == 2);
  CHECK(storage.container.items.State().weapons.empty());
  CHECK(storage.container.items.State().grips.empty());
  CHECK(storage.items_to_transfer.size() == 5);
}

TEST_CASE(
    "F02978 live capacity refusal preserves current and replacement sources",
    "[container-capacity-live][F02978]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  const auto gem = model::Take(storage.container.items.Add(model::Gem()));
  LiveFixture::Fill(storage.staged_transfer, items::ItemCategory::kGem,
                    items::kContainerCapacities.at(
                        static_cast<std::size_t>(items::ItemCategory::kGem)));
  VS::Menu::container::otherStorage = &storage.container;
  CHECK(capacity::LiveTransferCapacityError(gem) != 0);
  CHECK(storage.container.items.Check(gem).has_value());
  auto& next = fixture.containers.replacement->container;
  const auto next_gem = model::Take(next.items.Add(model::Gem()));
  VS::Menu::container::containerData = &next;
  CHECK(capacity::LiveTransferCapacityError(next_gem) != 0);
  CHECK(next.items.Check(next_gem).has_value());
  CHECK(storage.staged_transfer.State().gems.size() == items::kContainerGems);
}

TEST_CASE(
    "Ordinary MENUD reload retains capacity/staging BSS without a new hook",
    "[container-capacity-live][container-capacity-reload]"
    "[F02971][F02972][F02973][F02974][F02975][F02976][F02977][F02978]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  const auto gem = model::Take(storage.staged_transfer.Add(model::Gem()));
  storage.items_to_transfer = {gem};
  VS::Menu::container::browsingGadgetBag = 2;
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  CHECK(VS::Menu::container::containerData == &storage.container);
  CHECK(VS::Menu::container::otherStorage == &storage.gadget_bag);
  CHECK(VS::Menu::Framework::SessionContainer().storage == &storage);
  CHECK(VS::Menu::container::browsingGadgetBag == 2);
  CHECK(storage.items_to_transfer == std::vector{gem});
  CHECK(storage.staged_transfer.Check(gem).has_value());
  CHECK(VS::Menu::container::ContainerItemCapacities()[0] ==
        items::kContainerCapacities.front());
}
