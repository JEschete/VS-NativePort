#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Menu/Container/ContainerListTransferLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/ContainerPendingRowsLiveFixture.hpp"

namespace {
namespace tests = container_pending_rows_live_tests;
namespace data = container_pending_rows_tests;
namespace rows = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace model = container_test_models;
using Table = VS::Items::InventoryTable;
using LiveFixture = tests::PendingRowsLiveFixture;
constexpr int kMiscCategory = 6;
constexpr int kPendingCategory = 7;
constexpr int kLastPendingPosition = 64;
constexpr std::uint16_t kFirstListRowY = 50;
constexpr std::uint32_t kNameGlyphCommand = 0x66;
constexpr std::uint32_t kMenuGlyphSize = 0x000C000C;
constexpr std::uint32_t kMenuGlyphDrawMode = 0xE100002D;

std::vector<std::vector<std::uint32_t>> VariableGlyphs(
    const LiveFixture& fixture) {
  std::vector<std::vector<std::uint32_t>> result;
  for (const auto& packet : fixture.Packets()) {
    if (packet.size() == VS::Render::kSpritePacketWords &&
        packet[VS::Render::kSpriteColorWord] >>
                VS::Render::kPacketLengthShift ==
            kNameGlyphCommand &&
        packet[VS::Render::kSpriteDrawModeWord] == kMenuGlyphDrawMode) {
      result.push_back(packet);
    }
  }
  return result;
}
}  // namespace

TEST_CASE("F02979 live searches the current workspace and all 64 entries",
          "[container-pending-rows-live][F02979]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  for (int row = 0; row < kLastPendingPosition; ++row) {
    storage.items_to_transfer.push_back(
        model::Take(storage.staged_transfer.Add(model::Misc(100))));
  }
  const auto last = storage.items_to_transfer.back();
  REQUIRE(rows::FindLivePendingTransfer(last) == kLastPendingPosition);
  VS::Menu::Framework::SessionContainer().storage =
      fixture.containers.replacement.get();
  auto& replacement = *fixture.containers.replacement;
  const auto first =
      model::Take(replacement.staged_transfer.Add(model::Misc()));
  const auto second =
      model::Take(replacement.staged_transfer.Add(model::Gem()));
  replacement.items_to_transfer = {first, second};
  REQUIRE(rows::FindLivePendingTransfer(second) == 2);
  REQUIRE(rows::FindLivePendingTransfer(first) == 1);
}

TEST_CASE(
    "F02980 live appends to the current owner without clearing its source",
    "[container-pending-rows-live][F02980]") {
  LiveFixture fixture;
  VS::Items::InventoryState state;
  state.misc.push_back({255, model::Misc()});
  fixture.containers.storage->staged_transfer =
      model::Model(VS::Items::kStoragePolicy, state);
  const auto item = model::Handle(fixture.containers.storage->staged_transfer,
                                  Table::kMisc, 255);
  rows::AppendLivePendingTransfer(item);
  REQUIRE(fixture.containers.storage->items_to_transfer[0] == item);
  VS::Menu::Framework::SessionContainer().storage =
      fixture.containers.replacement.get();
  const auto blade = model::Take(
      fixture.containers.replacement->staged_transfer.Add(model::Blade()));
  rows::AppendLivePendingTransfer(blade);
  REQUIRE(fixture.containers.replacement->items_to_transfer[0] == blade);
  REQUIRE(fixture.containers.storage->items_to_transfer[0] == item);
}

TEST_CASE("F02981 live prunes stale entries and appends actual staged records",
          "[container-pending-rows-live][F02981]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  const auto stale = model::Take(storage.staged_transfer.Add(model::Gem()));
  model::Accept(storage.staged_transfer.Remove(stale));
  const auto misc = model::Take(storage.staged_transfer.Add(model::Misc()));
  const auto blade = model::Take(storage.staged_transfer.Add(model::Blade()));
  storage.items_to_transfer = {stale, misc};
  rows::RebuildLivePendingTransfers();
  REQUIRE(storage.items_to_transfer[0] == misc);
  REQUIRE(storage.items_to_transfer[1] == blade);
  REQUIRE(storage.items_to_transfer.size() == 2);
  REQUIRE(storage.staged_transfer.Misc(misc)->definition ==
          model::Misc().definition);
}

TEST_CASE(
    "F02981 live rebuilding and row formatting use replacement workspaces on "
    "reentry",
    "[container-pending-rows-live][F02981][F02982]") {
  LiveFixture fixture;
  auto& replacement = *fixture.containers.replacement;
  const auto item = model::Take(
      replacement.staged_transfer.Add(model::Misc(2, data::kMiscId + 1)));
  VS::Menu::Framework::SessionContainer().storage = &replacement;
  rows::RebuildLivePendingTransfers();
  REQUIRE(fixture.Build(kPendingCategory) == 1);
  REQUIRE(replacement.items_to_transfer[0] == item);
  REQUIRE(fixture.workspace.texts[0].name.size() == framework::kItemNameBytes);
  REQUIRE(std::ranges::equal(
      std::as_bytes(
          fixture.workspace.texts[0].name.first(framework::kItemNameRowBytes)),
      std::as_bytes(
          std::span(VS::Menu::Framework::ItemNames()[data::kMiscId + 1]))));
  REQUIRE(fixture.containers.storage->items_to_transfer.empty());
}

TEST_CASE(
    "F02982 live snapshots bounded weapon names and equipped "
    "restrictions",
    "[container-pending-rows-live][F02982]") {
  LiveFixture fixture;
  data::Records source;
  source.storage = model::Storage(VS::Items::kCarriedPolicy);
  data::Populate(source);
  auto& owner = fixture.containers.storage->gadget_bag;
  owner = std::move(source.storage);
  VS::Menu::container::containerData = &owner;
  const auto weapon = model::Handle(owner.items, Table::kWeapon);
  model::Accept(owner.items.SetEquipped(weapon, true));
  REQUIRE(fixture.Build(0) == 1);
  REQUIRE(fixture.workspace.texts[0].name.data() ==
          fixture.workspace.names[0].data());
  const auto& name = owner.items.Weapon(weapon)->name;
  REQUIRE(fixture.workspace.texts[0].name.size() >= name.size());
  REQUIRE(std::ranges::equal(
      std::as_bytes(fixture.workspace.texts[0].name.first(name.size())),
      std::as_bytes(std::span(name))));
  REQUIRE(fixture.workspace.names[0][name.size()] ==
          VS::Render::kTextTerminator);
  REQUIRE((fixture.workspace.types[0] & data::kRestrictionMask) ==
          data::kEquipped);
  REQUIRE(fixture.workspace.texts[0].description.data() ==
          fixture.workspace.descriptions.data());
}

TEST_CASE(
    "F02982 live pending attachments use staged rather than selected records",
    "[container-pending-rows-live][F02982]") {
  LiveFixture fixture;
  auto& storage = *fixture.containers.storage;
  model::Take(storage.staged_transfer.Deliver(model::Weapon()));
  const auto blade = model::Handle(storage.staged_transfer, Table::kBlade);
  storage.items_to_transfer = {blade};
  REQUIRE(fixture.Build(kPendingCategory) == 1);
  REQUIRE((fixture.workspace.types[0] & data::kRestrictionMask) ==
          data::kPendingAttached);
  REQUIRE(storage.container.items.State().blades.empty());
}

TEST_CASE(
    "F02982 live formats the full 256-row caller workspace with real item "
    "texts",
    "[container-pending-rows-live][F02982]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container;
  for (std::size_t slot = 0; slot < data::kRowCount; ++slot) {
    model::Take(owner.items.Add(model::Misc()));
  }
  owner.RebuildOrders();
  REQUIRE(fixture.Build(kMiscCategory) == data::kRowCount);
  REQUIRE(fixture.workspace.texts.back().name.data() ==
          fixture.workspace.names.back().data());
  REQUIRE(fixture.workspace.texts.back().name.size() ==
          framework::kItemNameBytes);
  REQUIRE(std::ranges::equal(
      std::as_bytes(fixture.workspace.texts.back().name.first(
          framework::kItemNameRowBytes)),
      std::as_bytes(
          std::span(VS::Menu::Framework::ItemNames()[data::kMiscId]))));
  REQUIRE(fixture.workspace.texts.back().description.data() ==
          fixture.workspace.descriptions.data() +
              (data::kRowCount - 1) * framework::kRowDescriptionBufferBytes);
}

namespace {
auto NamedRowCatalog() {
  return std::make_shared<const VS::Content::ItemCatalog>(
      model::Take(VS::Content::ItemCatalog::Create({
          {.id = "consumable.tea",
           .kind = VS::Content::ItemKind::kConsumable,
           .name = "text.tea",
           .help = "text.tea.help"},
          {.id = "gem.amber",
           .kind = VS::Content::ItemKind::kGem,
           .name = "text.amber",
           .help = "text.amber.help"},
          {.id = "accessory.charm",
           .kind = VS::Content::ItemKind::kAccessory,
           .name = "text.charm",
           .help = "text.charm.help"},
          {.id = "grip.oak",
           .kind = VS::Content::ItemKind::kGrip,
           .name = "text.oak",
           .help = "text.oak.help"},
      })));
}
void PopulateNamedRows(LiveFixture& fixture) {
  auto& storage = *fixture.containers.storage;
  const auto catalog = NamedRowCatalog();
  auto& owner = storage.container;
  owner.items = model::Take(
      VS::Items::InventoryModel::Create(catalog, VS::Items::kStoragePolicy));
  model::Take(owner.items.Add(VS::Items::MiscItem{"consumable.tea", 4}));
  owner.RebuildOrders();
  storage.staged_transfer = model::Take(
      VS::Items::InventoryModel::Create(catalog, VS::Items::kStoragePolicy));
  storage.items_to_transfer = {model::Take(storage.staged_transfer.Add(
      VS::Items::GemItem{.definition = "gem.amber"}))};
}
}  // namespace

TEST_CASE("Active and pending container labels keep their native owners",
          "[container-pending-rows-live][named-container-rows][F02982]") {
  LiveFixture fixture;
  PopulateNamedRows(fixture);
  REQUIRE(fixture.Build(kMiscCategory) == 1);
  const auto& text = fixture.workspace.texts.front();
  CHECK(text.name_id == "text.tea");
  CHECK(text.help_id == "text.tea.help");
  CHECK(fixture.workspace.types.front() == 4 << 9);
  REQUIRE(fixture.Build(kPendingCategory) == 1);
  CHECK(text.name_id == "text.amber");
  CHECK(text.help_id == "text.amber.help");
  CHECK((text.name.empty() && text.description.empty()));
}

TEST_CASE("Staged grips keep named help and their own category line",
          "[container-pending-rows-live][named-equipment]") {
  LiveFixture fixture;
  PopulateNamedRows(fixture);
  auto& storage = *fixture.containers.storage;
  storage.items_to_transfer = {model::Take(storage.staged_transfer.Add(
      VS::Items::GripItem{.definition = "grip.oak", .category = 2}))};
  REQUIRE(fixture.Build(kPendingCategory) == 1);
  const auto& text = fixture.workspace.texts.front();
  CHECK(text.name_id == "text.oak");
  CHECK(text.help_id == "text.oak.help");
  CHECK(text.description.empty());
  CHECK(text.detail.grip == "text.equipment.grip.long");
  CHECK(fixture.workspace.types.front() >> 26 == 12);
}

TEST_CASE("Unnumbered accessory rows resolve the icon and reject stale handles",
          "[named-container-rows][inventory-rows]") {
  auto inventory = model::Take(VS::Items::InventoryModel::Create(
      NamedRowCatalog(), VS::Items::kStoragePolicy));
  const auto charm = model::Take(
      inventory.Add(VS::Items::ArmorItem{.definition = "accessory.charm",
                                         .category = 7,
                                         .material = "material.none"}));
  const auto label = model::Take(framework::StandaloneRow(inventory, charm));
  if (!label) FAIL("accessory has no native row");
  CHECK(label->name == "text.charm");
  CHECK(label->help == "text.charm.help");
  CHECK(label->row_type >> 26 == 21);
  model::Accept(inventory.Remove(charm));
  CHECK_FALSE(framework::StandaloneRow(inventory, charm));
}

TEST_CASE("F02985 controller allocates the full native row workspace",
          "[container-pending-rows-live][F02985]") {
  LiveFixture fixture;
  constexpr std::size_t kOutsideBytes = 4096;
  constexpr std::byte kCanary{0xA5};
  std::vector<std::byte> backing(tests::kHeapBytes + kOutsideBytes, kCanary);
  VS::Core::Memory::ScopedLiveGameHeap bounded{
      std::span(backing).first(tests::kHeapBytes)};
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  for (std::size_t row = 0; row < data::kRowCount; ++row) {
    model::Take(
        fixture.containers.storage->container.items.Add(model::Misc(1)));
  }
  REQUIRE(VS::Menu::container::LiveUpdateItemList(1) == 0);
  VS::Menu::Framework::SessionMenuMemory().container_cursors.category = 7;
  const auto guard_before = VS::Core::Memory::DamagedLiveHeapGuardCount();
  REQUIRE(VS::Menu::container::LiveUpdateItemList(0) == 0);
  CHECK(VS::Core::Memory::DamagedLiveHeapGuardCount() == guard_before);
  CHECK(std::ranges::all_of(std::span(backing).subspan(tests::kHeapBytes),
                            [](std::byte value) { return value == kCanary; }));
}

TEST_CASE(
    "F02982 actual menu rows consume formatted data and real controller "
    "selection",
    "[container-pending-rows-live][F02982]") {
  LiveFixture fixture;
  fixture.AddMisc();
  const auto count = fixture.Build(kMiscCategory);
  REQUIRE(count == 2);
  fixture.Show(kMiscCategory, count);
  fixture.Settle();
  REQUIRE(fixture.rows[tests::kFirstListRow].state ==
          VS::Menu::Framework::RowState::kIdle);
  fixture.Frame(VS::Input::Down);
  fixture.Frame();
  REQUIRE(fixture.Frame(VS::Input::Circle) == 1);
  REQUIRE((VS::Input::LiveControllerState().buttons.pressed &
           VS::Input::Circle) != 0);
}

TEST_CASE(
    "F02982 actual font output has bounded physical packet payloads and "
    "ordering links",
    "[container-pending-rows-live][F02982]") {
  LiveFixture fixture;
  fixture.AddMisc();
  fixture.Show(kMiscCategory, fixture.Build(kMiscCategory));
  fixture.Settle();
  const auto glyphs = VariableGlyphs(fixture);
  REQUIRE_FALSE(glyphs.empty());
  REQUIRE(std::ranges::all_of(glyphs, [](const auto& packet) {
    return packet[0] >> VS::Render::kPacketLengthShift ==
               VS::Render::kSpritePacketWords - 1 &&
           packet[VS::Render::kSpriteTextureWord] != 0 &&
           packet[VS::Render::kSpriteSizeWord] == kMenuGlyphSize &&
           packet[VS::Render::kSpriteDrawModeWord] == kMenuGlyphDrawMode;
  }));
  REQUIRE(std::ranges::any_of(glyphs, [](const auto& packet) {
    return static_cast<std::uint16_t>(packet[VS::Render::kSpritePositionWord] >>
                                      framework::kHalfwordShift) ==
           kFirstListRowY;
  }));
}

TEST_CASE(
    "Ordinary MENUD reload retains pending records and current native owners",
    "[container-pending-rows-live][F02979][F02980][F02981][F02982]") {
  LiveFixture fixture;
  fixture.AddMisc();
  auto& storage = *fixture.containers.storage;
  const auto misc = model::Take(storage.staged_transfer.Add(model::Misc()));
  storage.items_to_transfer = {misc};
  const auto* const owner = VS::Menu::container::containerData;
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  REQUIRE(VS::Menu::Framework::SessionContainer().storage == &storage);
  REQUIRE(VS::Menu::container::containerData == owner);
  REQUIRE(rows::FindLivePendingTransfer(misc) == 1);
  const auto extra = model::Take(storage.staged_transfer.Add(model::Misc()));
  rows::AppendLivePendingTransfer(extra);
  model::Accept(storage.staged_transfer.Remove(extra));
  rows::RebuildLivePendingTransfers();
  REQUIRE(fixture.Build(kPendingCategory) == 1);
  REQUIRE(storage.items_to_transfer[0] == misc);
  REQUIRE(storage.items_to_transfer.size() == 1);
}
