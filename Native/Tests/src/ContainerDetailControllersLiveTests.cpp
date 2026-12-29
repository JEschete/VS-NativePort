#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/ContainerDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Sprites.hpp"

namespace {
namespace detail = container_detail_controllers_tests::detail;
namespace fw = container_detail_controllers_tests::fw;
namespace model = container_test_models;
namespace items = VS::Items;
using Table = items::InventoryTable;
using container_detail_controllers_tests::kChangedStrength;
using container_detail_controllers_tests::kContainerFrames;
using container_detail_controllers_tests::kContainerGem;
using container_detail_controllers_tests::kContainerPart;
using container_detail_controllers_tests::kContainerRow;
using container_detail_controllers_tests::kContainerWeapon;
using container_detail_controllers_tests::kWeaponStrength;
using LiveFixture = container_detail_controllers_tests::ContainerLiveFixture;
namespace input = VS::Input;
constexpr int kCategoryCount = 8;
constexpr int kFirstIconU = 120;
constexpr int kIconPitch = 16;
constexpr int kIconX = 32;
constexpr int kHeader = 31;
constexpr int kGemTextX = 280;
constexpr int kGemTextY = 36;
constexpr int kGemIconX = 256;
constexpr int kGemIconY = 32;
constexpr int kGemIcon = 0x116;
constexpr int kIconLayer = 3;
constexpr std::size_t kGemTextBytes = 8;
constexpr std::uint32_t kSelectedPalette = 0x37FD0000;
constexpr std::uint32_t kOtherPalette = 0x37FE0000;
constexpr std::uint32_t kIconTextureV = 128U << fw::kByteShift;
constexpr std::size_t kArmorBoundaryCount = 3;
constexpr std::uint16_t kLastInventoryArmor = 16;
constexpr std::uint16_t kFirstContainerOnlyArmor = 17;
constexpr char kArmorCategory = 2;
constexpr char kAccessoryCategory = 7;

void CheckIcons(std::span<const equipment_detail_tests::DrawnSprite> icons) {
  REQUIRE(icons.size() == kCategoryCount);
  for (int category = 0; category < kCategoryCount; ++category) {
    CAPTURE(category);
    const int x =
        (((category + 1) & (kCategoryCount - 1)) * kIconPitch) + kIconX;
    const auto& icon = icons[kCategoryCount - 1 - category];
    const auto texture =
        static_cast<std::uint32_t>(kFirstIconU + category * kIconPitch) |
        kIconTextureV | (category == 0 ? kSelectedPalette : kOtherPalette);
    CHECK(icon == equipment_detail_tests::DrawnSprite{
                      0x64808080, fw::PackXy(x, -kIconPitch), texture,
                      fw::PackXy(kIconPitch, kIconPitch),
                      VS::Render::kDefaultSpriteDrawMode, false});
  }
}
}  // namespace

TEST_CASE("F02953 live weapon uses container records beyond inventory capacity",
          "[container-detail-controllers-live][F02953]") {
  LiveFixture fixture;
  fixture.AddContainerWeapon();
  fixture.Open(detail::UpdateLiveWeaponDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kContainerWeapon + 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kWeaponStrength);
  fixture.Advance(detail::UpdateLiveWeaponDetails);
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveWeaponDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(fixture.rows[kContainerRow].sub_text == nullptr);
  CHECK(fixture.rows[kHeader].item_page == 2);
}

TEST_CASE(
    "F02954 native blade formatter and stats use the full container table",
    "[container-detail-controllers-live][F02954]") {
  LiveFixture fixture;
  fixture.AddContainerBlade();
  fixture.Open(detail::UpdateLiveBladeDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kContainerPart + 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        equipment_detail_tests::kSecondBladeStrength);
  fixture.Advance(detail::UpdateLiveBladeDetails);
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveBladeDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        equipment_detail_tests::kBladeStrength);
  CHECK(fixture.rows[kHeader].item_page == 2);
}

TEST_CASE(
    "F02955 real glyph queue reads writable owned container grip text",
    "[container-detail-controllers-live][container-detail-controllers-font]"
    "[F02955]") {
  LiveFixture fixture;
  fixture.AddContainerGrip();
  fixture.Open(detail::UpdateLiveGripDetails);
  fixture.Advance(detail::UpdateLiveGripDetails);
  fixture.ResetFrame();
  CHECK(detail::UpdateLiveGripDetails(0) == 0);
  const auto actual = fixture.Sprites();
  CHECK(fixture.CountLabel(actual) == "X     3");
  fixture.ResetFrame();
  std::array<char, kGemTextBytes> expected_text{'X', ' ', ' ', ' ',
                                                ' ', ' ', '3', '\0'};
  fw::DrawLiveRowIcon(kGemIcon, kGemIconX, kGemIconY);
  VS::Render::DrawLiveCompactTextAt(
      VS::Render::OverlayLayer::kMenuFront, expected_text.data(),
      {kGemTextX, kGemTextY}, VS::Render::kCompactTextGray);
  CHECK(actual == fixture.Sprites());
  fixture.ResetFrame();
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveGripDetails(0) == 0);
  CHECK(fixture.CountLabel(fixture.Sprites()) == "X     2");
}

TEST_CASE("F02956 actual shield helpers support unoccupied container gem slots",
          "[container-detail-controllers-live][F02956]") {
  LiveFixture fixture;
  fixture.AddContainerShield();
  fixture.Open(detail::UpdateLiveShieldDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kContainerWeapon + 1);
  fixture.Advance(detail::UpdateLiveShieldDetails);
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveShieldDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(fixture.rows[kHeader].item_page == 2);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kShield);
}

TEST_CASE("F02957 actual armor paging reaches container record sixty four",
          "[container-detail-controllers-live][F02957]") {
  LiveFixture fixture;
  fixture.AddContainerArmor();
  fixture.Open(detail::UpdateLiveArmorDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  fixture.Advance(detail::UpdateLiveArmorDetails);
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveArmorDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kContainerPart + 1);
  CHECK(fixture.rows[kHeader].item_page == 2);
}

TEST_CASE(
    "F02957 actual DP glyphs follow selected container armor not inventory",
    "[container-detail-controllers-live][container-detail-controllers-font]"
    "[F02957][issue366]") {
  constexpr std::array<std::uint16_t, kArmorBoundaryCount> kReferences{
      kLastInventoryArmor,
      kFirstContainerOnlyArmor,
      kContainerPart + 1,
  };
  for (const auto reference : kReferences) {
    for (const bool accessory : {false, true}) {
      LiveFixture fixture;
      fixture.AddContainerArmor();
      auto& owner = fixture.containers.storage->container;
      auto selected =
          *owner.items.Armor(model::Handle(owner.items, Table::kArmor));
      selected.category = accessory ? kAccessoryCategory : kArmorCategory;
      selected.definition = accessory ? "accessory.item-223" : "helm.item-143";
      items::InventoryState state;
      state.armor.push_back(
          {static_cast<std::uint16_t>(reference - 1), selected});
      owner = model::Storage(items::kStoragePolicy, state);
      auto opposite = selected;
      opposite.category = accessory ? kArmorCategory : kAccessoryCategory;
      opposite.definition = accessory ? "helm.item-143" : "accessory.item-223";
      items::InventoryState carried;
      carried.armor.push_back({0, opposite});
      items::ReplaceLiveInventory(model::Model(items::kCarriedPolicy, carried));
      fixture.Open(detail::UpdateLiveArmorDetails);
      for (int tick = 0; tick < kContainerFrames; ++tick) {
        fixture.ResetFrame();
        fw::UpdateLiveDpPpBars(0);
      }
      CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == reference);
      CHECK(fixture.Sprites().empty() == accessory);
      CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
            (accessory ? fw::equipment_subtype::kAccessory
                       : fw::equipment_subtype::kArmor));
    }
  }
}

TEST_CASE("F02957 real reentry resolves replacement container-only armor",
          "[container-detail-controllers-live][F02957][issue366]") {
  LiveFixture fixture;
  fixture.AddContainerArmor();
  auto& previous = fixture.containers.storage->container;
  auto selected =
      *previous.items.Armor(model::Handle(previous.items, Table::kArmor));
  items::InventoryState state;
  state.armor.push_back({kLastInventoryArmor - 1, selected});
  previous = model::Storage(items::kStoragePolicy, state);
  fixture.Open(detail::UpdateLiveArmorDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kLastInventoryArmor);
  auto& next = fixture.containers.replacement->container;
  selected.category = kAccessoryCategory;
  selected.definition = "accessory.item-223";
  selected.attributes.strength = kChangedStrength;
  state.armor = {{kFirstContainerOnlyArmor - 1, selected}};
  next = model::Storage(items::kStoragePolicy, state);
  LiveFixture::Bind(next);
  CHECK(detail::UpdateLiveArmorDetails((kContainerRow << fw::kByteShift) | 1) ==
        0);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveArmorDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kFirstContainerOnlyArmor);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kChangedStrength);
}

TEST_CASE("F02958 gem statistics preserve container reference one ninety two",
          "[container-detail-controllers-live][F02958]") {
  LiveFixture fixture;
  fixture.AddContainerGems();
  fixture.Open(detail::UpdateLiveGemDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item ==
        kContainerGem + 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 9);
  fixture.Advance(detail::UpdateLiveGemDetails);
  VS::Input::LiveControllerState().buttons.repeat = input::R1;
  CHECK(detail::UpdateLiveGemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 5);
  CHECK(fixture.rows[kHeader].item_page == 2);
}

TEST_CASE("F02958 live re-entry resolves the new owner before loading stats",
          "[container-detail-controllers-live][F02958]") {
  LiveFixture fixture;
  fixture.AddContainerGems();
  fixture.Open(detail::UpdateLiveGemDetails);
  auto& next = fixture.containers.replacement->container;
  auto gem = model::Gem();
  gem.attributes.strength = kChangedStrength;
  model::Take(next.items.Add(gem));
  next.RebuildOrders();
  LiveFixture::Bind(next);
  CHECK(detail::UpdateLiveGemDetails((kContainerRow << fw::kByteShift) | 1) ==
        0);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveGemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kChangedStrength);
}

TEST_CASE("F02944 real queue traversal preserves container layer and palettes",
          "[container-detail-controllers-live][F02944]") {
  LiveFixture fixture;
  VS::Menu::Framework::SessionMenuMemory().container_cursors.category = 1;
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category = 2;
  fixture.ResetFrame();
  detail::DrawLiveCategoryIcons(0, 0);
  const auto actual = fixture.Sprites();
  const auto icons = render_tests::ListedItems();
  REQUIRE(icons.size() == kCategoryCount);
  CHECK(std::ranges::all_of(icons, [](const auto& item) {
    return item.slot ==
           equipment_detail_tests::kSceneOrderingEntry - kIconLayer;
  }));
  CHECK(VS::Render::packetScratch.primitive_cursor ==
        fixture.primitives.data() + 1);
  CheckIcons(actual);
}

TEST_CASE("F02944 merged header does not require unused container text owners",
          "[container-detail-controllers-live][F02944]") {
  LiveFixture fixture;
  constexpr int kMergeX = 60;
  constexpr int kFirstCategoryIcon = 24;
  VS::Menu::Framework::SessionMenuMemory().container_cursors.category = 1;
  fixture.rows[kHeader].x = kMergeX;
  VS::Menu::container::containerData = nullptr;
  REQUIRE(VS::Menu::Framework::UnloadLiveItemTextWhenReady());
  fixture.ResetFrame();
  detail::DrawLiveCategoryIcons(0, 1);
  CHECK(fixture.rows[kHeader].row_icon == kFirstCategoryIcon);
  CHECK(fixture.Sprites().size() == kCategoryCount - 1);
}

TEST_CASE(
    "F02959 real dispatcher leaves gem details then restores container UI",
    "[container-detail-controllers-live][F02959]") {
  LiveFixture fixture;
  fixture.AddContainerGems();
  constexpr int kGemCategory = 5;
  constexpr int kCategoryShift = 4;
  const int entry =
      (((kContainerRow << fw::kByteShift) | 1) << kCategoryShift) |
      kGemCategory;
  CHECK(detail::UpdateLiveItemDetails(entry) == 0);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveItemDetails(0) == 0);
  fixture.Advance(detail::UpdateLiveItemDetails);
  VS::Input::LiveControllerState().buttons.pressed = input::Cross;
  CHECK(detail::UpdateLiveItemDetails(0) == 0);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveItemDetails(0) == 1);
  CHECK(VS::Menu::container::detailsViewPhase == 0);
  CHECK(VS::Menu::container::categoryIconsVisible == 1);
  CHECK(VS::Menu::container::controlsPanelMode == 1);
}
