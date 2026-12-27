#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/DetailTransitionsLive.hpp"
#include "Menu/StatusTransitionsWorld.hpp"

namespace {
namespace status = VS::Menu::Status;
namespace fw = VS::Menu::Framework;
namespace data = vs_test::status_transitions;
using equipment_detail_tests::ValueRestore;

struct LiveTransitionFixture : equipment_detail_tests::LiveFixture {
  VS::Content::DataStore::ScopedOverride store;
  ValueRestore<decltype(fw::SessionState().row_text)> saved_labels{
      fw::SessionState().row_text};
  VS::Items::WeaponLoadout weapon = data::Weapon();
  VS::Items::ShieldLoadout shield = data::Shield();

  LiveTransitionFixture() {
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) throw std::runtime_error(opened.error());
    if (fw::LoadLiveItemText(1) != 1 || !fw::LiveItemTextReady()) {
      throw std::runtime_error("missing status transition catalogs");
    }
    const auto catalog = VS::Content::DataStore::Get()->ItemsShared();
    VS::Items::ReplaceLiveInventory(VS::test_support::InventoryValue(
        VS::Items::InventoryModel::Create(catalog, VS::Items::kCarriedPolicy)));
    BindInventory();
    const auto bind = [&](VS::Items::EquipmentPart& part, std::uint16_t id) {
      const auto ref = catalog->FindLegacy(id);
      const auto* item = ref ? catalog->Get(*ref) : nullptr;
      if (!item || item->kind != part.kind || item->name.empty()) {
        throw std::runtime_error("missing named status component");
      }
      part.id = id;
      part.definition = item->id;
    };
    bind(weapon.blade, 17);
    bind(weapon.grip, 101);
    bind(weapon.gems[0], 261);
    bind(weapon.gems[2], 262);
    shield.gems = weapon.gems;
    fw::SessionState().row_text = {};
    VS::Battle::stringContext = {};
  }
  ~LiveTransitionFixture() { fw::UnloadLiveItemTextWhenReady(); }

  static void CheckLabel(int row) {
    const auto slot = static_cast<std::size_t>(row);
    CHECK(fw::SessionState().row_text.at(slot).label);
    CHECK(fw::LiveMenuRow(row).native_text_slot == slot + 1);
  }
};

template <typename Entry>
Entry ModuleEntry(unsigned address, Entry expected) {
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "MENU/MENU4.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved == nullptr) {
    throw std::runtime_error("missing status transition module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}
}  // namespace

TEST_CASE("Status navigation module entry reads the current framework map",
          "[status-transitions-live][F02655]") {
  LiveTransitionFixture fixture;
  auto& link = VS::Menu::Framework::StatusViewNavigationTable()[3][0];
  ValueRestore saved_link{link};
  link = 9;
  VS::Input::LiveControllerState().buttons.repeat = 0x1000;
  auto entry = ModuleEntry(0x801034BC, &status::NavigateLiveDetailElements);
  CHECK(entry(3, 0x76) == 9);
  VS::Input::LiveControllerState().buttons.repeat = 0;
  CHECK(entry(9, 0) == 9);
  CHECK(entry(21, 0) == 21);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status hoist module entry preserves text and flies the name row out",
          "[status-transitions-live][F02669]") {
  LiveTransitionFixture fixture;
  auto& row = fw::LiveMenuRow(13);
  row = {.state = fw::RowState::kIdle,
         .x = 41,
         .text = {1, 0xE7},
         .sub_text = fixture.description.data()};
  fw::LiveMenuRow(4).state = fw::RowState::kIdle;
  ModuleEntry(0x80104AEC, &status::HoistLiveEquipmentRow)(3);
  CHECK(row.state == fw::RowState::kSlideX);
  CHECK(row.target0 == 155);
  CHECK(row.selected == 1);
  CHECK(row.sub_text == nullptr);
  CHECK(row.text[0] == 1);
  CHECK(row.x == 41);
  CHECK(fw::LiveMenuRow(4).target0 == 320);
}

TEST_CASE("Status title module entry creates real category and equipment rows",
          "[status-transitions-live][F02670]") {
  LiveTransitionFixture fixture;
  const int selected = GENERATE(0, 1, 2);
  const std::array icons{24, 27, 28};
  ModuleEntry(0x80104B38, &status::BeginLiveDetailTransition)(selected);
  const auto& title = fw::LiveMenuRow(32);
  CHECK(title.state == fw::RowState::kDismiss);
  CHECK(title.row_icon == icons[static_cast<std::size_t>(selected)]);
  fixture.CheckLabel(32);
  CHECK(title.x == -164);
  CHECK(title.target0 == 16);
  CHECK(fw::LiveMenuRow(selected + 10).state == fw::RowState::kSlideY);
  CHECK(fw::LiveMenuRow(selected + 10).target0 == 18);
}

TEST_CASE("Status initialization module entry binds actual stat page ownership",
          "[status-transitions-live][F02671]") {
  LiveTransitionFixture fixture;
  VS::Menu::Framework::SessionEquipmentDetails().enabled_pages = 0;
  ModuleEntry(0x80104C0C, &status::InitializeLiveDetailPanel)(1, 5);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 5);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().page ==
        fw::stat_page::kClass);
  CHECK(fw::LiveMenuRow(32).row_icon == 27);
  CHECK(fw::LiveMenuRow(11).target0 == 18);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status weapon module entry formats real parts and empty sockets",
          "[status-transitions-live][F02672]") {
  LiveTransitionFixture fixture;
  const int component = GENERATE(1, 2, 3, 4, 5);
  const int init = GENERATE(0, 1);
  const auto typed = fixture.weapon;
  auto weapon = typed;
  ModuleEntry(0x80104C40, &status::SetLiveWeaponComponentRow)(component,
                                                              &weapon, init);
  const auto& row = fw::LiveMenuRow(component + 20);
  fixture.CheckLabel(component + 20);
  CHECK(row.row_icon == (component == 1 ? 9 : component == 2 ? 14 : 22));
  CHECK(row.material == (component == 1 ? typed.blade.material : 0));
  CHECK(row.unselectable == (component == 4));
  CHECK(row.x == (init != 0 ? 320 : component < 3 ? 162 : 169));
  CHECK(weapon == typed);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status shield module entry masks slide flags and preserves loadouts",
          "[status-transitions-live][F02673]") {
  LiveTransitionFixture fixture;
  const int component = GENERATE(1, 2, 3);
  const int init = GENERATE(2, 3);
  const auto typed = fixture.shield;
  auto shield = typed;
  ModuleEntry(0x80104DFC, &status::SetLiveShieldGemRow)(component, &shield,
                                                        init);
  const auto& row = fw::LiveMenuRow(component + 20);
  fixture.CheckLabel(component + 20);
  CHECK(row.row_icon == 22);
  CHECK(row.unselectable == (component == 2));
  CHECK(row.x == ((init & 1) != 0 ? 320 : 169));
  CHECK(row.state ==
        ((init & 1) != 0 ? fw::RowState::kSlideX : fw::RowState::kIdle));
  CHECK(shield == typed);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status exit module entry drives real rows and optional DP PP hiding",
          "[status-transitions-live][F02674]") {
  LiveTransitionFixture fixture;
  const bool clear = GENERATE(false, true);
  fw::LiveMenuRow(3).state = fw::RowState::kIdle;
  auto& title = fw::LiveMenuRow(fw::kActionRowBase);
  title = {.state = fw::RowState::kIdle, .w = 80};
  fw::SetLiveDpPp(100, 200, 40, 100);
  fw::UpdateLiveDpPpBars(fw::dp_pp_bars::kBoth | fw::dp_pp_bars::kStatic);
  fw::UpdateLiveDpPpBars(0);
  REQUIRE_FALSE(fixture.Sprites().empty());
  ModuleEntry(0x80104F2C, &status::ExitLiveEquipmentDetails)(clear ? 1 : 0);
  CHECK(fw::LiveMenuRow(3).target0 == 320);
  CHECK(title.state == fw::RowState::kDismiss);
  CHECK(title.target0 == -80);
  for (int step = 0; step < 5; ++step) {
    fixture.ResetFrame();
    fw::UpdateLiveDpPpBars(0);
  }
  CHECK(fixture.Sprites().empty() == clear);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status Live transitions refuse absent workspace without text writes",
          "[status-transitions-live]") {
  LiveTransitionFixture fixture;
  auto weapon = fixture.weapon;
  auto shield = fixture.shield;
  fixture.description.fill('Q');
  const auto before = fixture.description;
  VS::Menu::Framework::SessionWorkspace().rows = {};
  status::HoistLiveEquipmentRow(0);
  status::BeginLiveDetailTransition(0);
  status::InitializeLiveDetailPanel(0, 7);
  status::SetLiveWeaponComponentRow(1, &weapon, 1);
  status::SetLiveShieldGemRow(1, &shield, 1);
  status::ExitLiveEquipmentDetails(1);
  CHECK(fixture.description == before);
  CHECK(VS::Menu::Framework::SessionWorkspace().rows.data() == nullptr);
}
