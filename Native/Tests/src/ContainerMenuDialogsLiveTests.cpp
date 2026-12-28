#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/ContainerMenuDialogsLiveFixture.hpp"

namespace {
using LiveFixture = container_dialog_live_tests::DialogLiveFixture;
namespace dialogs = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace input = VS::Input;
namespace model = container_test_models;
namespace items = VS::Items;
using Table = items::InventoryTable;
constexpr std::uint8_t kMaximumQuantity = 255;
constexpr std::uint8_t kSmallStack = 10;
constexpr char kReplacementStack = 20;
constexpr std::uint16_t kReplacementItem = 322;
constexpr int kContainerListInfo = 81 | 0x19200;
constexpr auto kQuantityPositions = std::to_array<std::uint32_t>({
    54,
    60,
    66,
    72,
    78,
    84,
    90,
});
constexpr auto kForegroundPositions = std::to_array<std::uint32_t>({
    54,
    60,
    66,
});
struct QuantityDraws {
  std::vector<std::uint32_t> positions;
  std::vector<std::uint32_t> foreground_textures;
  bool shapes_valid = true;
};

QuantityDraws ReadQuantityDraws(const LiveFixture& fixture) {
  namespace r = VS::Render;
  QuantityDraws result;
  static_cast<void>(fixture.Packets());
  const auto atlas =
      fixture.scene.field.Art()
          .Material(r::InterfaceSheet::kVariable, r::InterfacePalette::kDigits)
          .texture;
  for (const auto& item : render_tests::ListedItems()) {
    const auto& draw = item.polygon;
    const auto& first = draw.corners.front();
    const auto& last = draw.corners.back();
    const auto& material = draw.material.native_texture;
    if (!material || material->texture != atlas ||
        first.y != container_dialog_live_tests::kQuantityY) {
      continue;
    }
    const auto x = static_cast<std::uint32_t>(first.x);
    result.positions.push_back(x);
    result.shapes_valid &= draw.corner_count == 4 &&
                           last.x - first.x == r::kVariableFontCellSize &&
                           last.y - first.y == r::kVariableFontCellSize &&
                           material->blend == r::BlendMode::kAdd;
    if (std::ranges::find(kForegroundPositions, x) !=
        kForegroundPositions.end()) {
      result.foreground_textures.push_back(framework::PackUv(first.u, first.v));
      result.shapes_valid &= item.slot == 2 && material->palette_row == 25;
    } else {
      result.shapes_valid &= item.slot == 4;
    }
  }
  std::ranges::sort(result.positions);
  std::ranges::sort(result.foreground_textures);
  return result;
}
}  // namespace

TEST_CASE("F02969 live uses actual controller edges and halfword misc slot 256",
          "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container;
  fixture.OpenMiscSort();
  REQUIRE(fixture.Frame(dialogs::UpdateLiveSortMenu, input::Down) == 0);
  REQUIRE((VS::Input::LiveControllerState().buttons.pressed & input::Down) !=
          0);
  fixture.Frame(dialogs::UpdateLiveSortMenu);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveSortMenu, input::Circle) == 2);
  REQUIRE(owner.Order(items::ItemCategory::kMisc)[0].slot == 255);
  REQUIRE(owner.Order(items::ItemCategory::kMisc)[1].slot == 0);
}

TEST_CASE(
    "F02970 live advances real information text and preserves encoded spacing",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  fixture.OpenQuantity(kMaximumQuantity);
  const auto& row = fixture.rows[container_dialog_live_tests::kQuantityRow];
  REQUIRE(VS::Menu::textBoxes[7].flags.done != 0);
  REQUIRE(static_cast<std::uint8_t>(row.text[0]) == VS::Render::kTextSpacing);
  REQUIRE(static_cast<std::uint8_t>(row.text[1]) == 48);
  REQUIRE(static_cast<std::uint8_t>(row.text[2]) ==
          VS::Render::kTextSpaceGlyph);
  REQUIRE(static_cast<std::uint8_t>(row.text[5]) == 0xA1);
  REQUIRE(static_cast<std::uint8_t>(row.text[6]) == 2);
  REQUIRE(static_cast<std::uint8_t>(row.text[7]) == 5);
  REQUIRE(static_cast<std::uint8_t>(row.text[8]) == 5);
}

TEST_CASE("F02970 live layers bounded foreground digits over the quantity row",
          "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  fixture.OpenQuantity(kMaximumQuantity);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  const auto glyphs = ReadQuantityDraws(fixture);
  REQUIRE(glyphs.shapes_valid);
  REQUIRE(glyphs.positions ==
          std::vector<std::uint32_t>(kQuantityPositions.begin(),
                                     kQuantityPositions.end()));
  REQUIRE(glyphs.foreground_textures == std::vector<std::uint32_t>{0, 0, 12});
}

TEST_CASE(
    "F02970 live confirms a real selected quantity and cancels without "
    "mutation",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  fixture.OpenQuantity(kMaximumQuantity);
  auto& inventory = fixture.containers.storage->container.items;
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu,
                        input::Triangle | input::Circle | input::Cross) == -2);
  REQUIRE(inventory.Misc(fixture.quantity_item)->count == 255);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle) == 0);
  fixture.RunFrames(dialogs::UpdateLiveDiscardMenu);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle) == 1);
  REQUIRE(inventory.Misc(fixture.quantity_item)->count == 254);
  REQUIRE(inventory.Misc(fixture.quantity_item)->definition ==
          model::Misc(254, 321).definition);
}

TEST_CASE(
    "F02983 live builds production list rows before restoring their cursor",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  framework::WithLiveContext([](framework::Context& ctx) {
    const std::array<framework::RowText, 2> texts{
        {{.name = {},
          .description = {},
          .name_id = "text.equipment.choice.yes",
          .help_id = "text.equipment.discard.ask"},
         {.name = {},
          .description = {},
          .name_id = "text.equipment.choice.no",
          .help_id = "text.equipment.discard.ask"}}};
    framework::CreateMenuRows(ctx, 2, kContainerListInfo, texts,
                              std::array<int, 2>{});
  });
  dialogs::RestoreLiveItemRows(0);
  REQUIRE(static_cast<std::uint8_t>(
              VS::Menu::Framework::SessionState().main_menu.items_list_row) >=
          16);
  REQUIRE(fixture.rows[20].state == VS::Menu::Framework::RowState::kIdle);
  REQUIRE(fixture.rows[20].x == fixture.rows[20].target0);
  REQUIRE(fixture.rows[20].selected == 1);
  REQUIRE(fixture.rows[21].selected == 0);
}

TEST_CASE(
    "F02984 live builds real prompts and waits for actual flyout completion",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  REQUIRE(dialogs::UpdateLiveTransferConfirmation(1) == 0);
  REQUIRE(VS::Menu::container::controlsPanelMode == 5);
  REQUIRE(VS::Menu::Inventory::FreezeTabArrows() == 0);
  fixture.RunFrames(dialogs::UpdateLiveTransferConfirmation);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveTransferConfirmation,
                        input::Circle) == 0);
  REQUIRE(fixture.RunFrames(dialogs::UpdateLiveTransferConfirmation) == 1);
  REQUIRE(VS::Menu::container::categoryTitleVisible == 0);
  REQUIRE(VS::Menu::container::categoryIconsVisible == 0);
}

TEST_CASE(
    "Ordinary MENUD load retains active sort BSS but resets presentation data",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  auto& owner = fixture.containers.storage->container;
  fixture.OpenMiscSort();
  fixture.Frame(dialogs::UpdateLiveSortMenu, input::Down);
  fixture.Frame(dialogs::UpdateLiveSortMenu);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveSortMenu, input::Circle) == 2);
  REQUIRE(owner.Order(items::ItemCategory::kMisc)[0].slot == 255);
}

TEST_CASE("F02970 production-equipped gadget-bag weapons cannot select discard",
          "[container-menu-dialogs-live]") {
  container_dialog_live_tests::EquippedFixture fixture;
  fixture.EquipThroughProductionMenu();
  const auto carried_weapon =
      model::Handle(items::LiveInventory(), Table::kWeapon);
  REQUIRE(items::LiveInventory().Weapon(carried_weapon)->equipped);
  fixture.OpenEquippedContainerActions();
  auto& bag = fixture.containers.storage->gadget_bag.items;
  const auto weapon = model::Handle(bag, Table::kWeapon);
  const auto before = *bag.Weapon(weapon);
  REQUIRE(before.equipped);
  REQUIRE(fixture.rows[33].unselectable != 0);
  fixture.Frame(VS::Menu::container::LiveUpdateItemList, input::Down);
  fixture.Frame(VS::Menu::container::LiveUpdateItemList);
  REQUIRE(fixture.Frame(VS::Menu::container::LiveUpdateItemList,
                        input::Circle) == 0);
  REQUIRE(framework::LiveActionSelectionResult() == -1);
  REQUIRE(*bag.Weapon(weapon) == before);
}

TEST_CASE(
    "F02970 live cancels a stale discard rather than modifying a foreign owner",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  fixture.OpenQuantity(kSmallStack);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle);
  fixture.RunFrames(dialogs::UpdateLiveDiscardMenu);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  auto& replacement = fixture.containers.replacement->container;
  items::InventoryState state;
  state.misc.push_back({255, model::Misc(kReplacementStack, kReplacementItem)});
  replacement = model::Storage(items::kStoragePolicy, state);
  const auto item = model::Handle(replacement.items, Table::kMisc, 255);
  VS::Menu::container::containerData = &replacement;
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle) == -1);
  REQUIRE(replacement.items.Misc(item)->count == 20);
  REQUIRE(
      fixture.containers.storage->container.items.Misc(fixture.quantity_item)
          ->count == 10);
}

TEST_CASE(
    "Ordinary MENUD reload retains quantity selection and confirmation BSS",
    "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  fixture.OpenQuantity(kSmallStack);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle) == 0);
  REQUIRE(fixture.rows[34].text[4] == 1);
  REQUIRE(fixture.rows[34].text[6] == 0);
  fixture.RunFrames(dialogs::UpdateLiveDiscardMenu);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Up);
  fixture.Frame(dialogs::UpdateLiveDiscardMenu);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveDiscardMenu, input::Circle) == 1);
  REQUIRE(
      fixture.containers.storage->container.items.Misc(fixture.quantity_item)
          ->count == 9);
}

TEST_CASE("F02984 live cancellation retains the full triangle result",
          "[container-menu-dialogs-live]") {
  LiveFixture fixture;
  REQUIRE(dialogs::UpdateLiveTransferConfirmation(1) == 0);
  fixture.RunFrames(dialogs::UpdateLiveTransferConfirmation);
  REQUIRE(fixture.Frame(dialogs::UpdateLiveTransferConfirmation,
                        input::Triangle) == 0);
  REQUIRE(fixture.RunFrames(dialogs::UpdateLiveTransferConfirmation) == -2);
}
