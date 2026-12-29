#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeText.hpp"
#include "Menu/Rename.hpp"
#include "Menu/RenameLive.hpp"
#include "Render/EncodedText.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace rename = VS::Menu::Rename;
namespace framework = VS::Menu::Framework;
using VS::Menu::MenuSound;

constexpr std::uint8_t kSpace = VS::Render::kTextSpaceGlyph;
constexpr std::uint8_t kEnd = VS::Render::kTextTerminator;
constexpr std::uint32_t kL1 = 0x4;
constexpr std::uint32_t kR1 = 0x8;
constexpr std::uint32_t kTriangle = 0x10;
constexpr std::uint32_t kCircle = 0x20;
constexpr std::uint32_t kCross = 0x40;
constexpr std::uint32_t kSquare = 0x80;
constexpr std::uint32_t kUp = 0x1000;
constexpr std::uint32_t kDown = 0x4000;
constexpr std::uint8_t kGridGlyph = 0x21;
constexpr VS::Items::ItemHandle kWeapon = {
    .table = VS::Items::InventoryTable::kWeapon,
    .slot = 260,
    .generation = 1,
    .owner = 1,
};
constexpr VS::Items::ItemHandle kBlade = {
    .table = VS::Items::InventoryTable::kBlade,
    .slot = 270,
    .generation = 1,
    .owner = 1,
};

constexpr std::uint32_t Xy(int x, int y) {
  return static_cast<std::uint32_t>(x) | (static_cast<std::uint32_t>(y) << 16);
}

class FakeHost final : public rename::Host {
 public:
  std::vector<std::string> choices;
  framework::Buttons buttons{};
  bool rows_idle = true;
  std::array<std::uint8_t, 16> animation_steps{0,  4,  8,  12, 16, 20,
                                               24, 28, 32, 36, 40, 44};
  std::optional<rename::Request> request;
  std::optional<rename::Weapon> weapon;
  VS::Content::NativeTextCatalog catalog;

  std::vector<VS::Render::DrawPolygon> geometry;
  std::vector<VS::Render::InterfaceSample> icons;
  std::array<framework::MenuRow, framework::kNoRow> rows{};
  std::vector<std::string> refusals;
  std::vector<MenuSound> sounds;
  std::vector<int> effects;
  int glyphs = 0;
  std::vector<framework::ButtonIcon> button_icons;
  std::vector<std::pair<int, std::uint32_t>> cursors;
  std::vector<int> main_cursors;
  std::vector<framework::RowPlacement> placements;
  std::vector<int> flown_right;
  std::vector<int> flown_left;
  int dismissed = 0;
  int info_boxes = 0;
  std::vector<std::vector<std::uint8_t>> prompt_names;
  int prompts_dismissed = 0;
  int menu_returns = 0;
  std::vector<std::pair<VS::Items::ItemHandle, std::vector<std::uint8_t>>>
      stored_names;
  std::vector<VS::Items::ItemHandle> equipped;
  bool reject_store = false;

  FakeHost() {
    for (const auto id : VS::Content::kRenameCommands) {
      catalog.strings.emplace(id, VS::Content::NativeText{{.identity = "A"}});
    }
    std::string grid;
    for (int row = 0; row < 9; ++row) {
      if (row != 0) grid += '\n';
      grid += "XXXXXXXXXXXXXX";
    }
    auto tokens = VS::Content::ParseNativeText(grid, VS::Content::kRenameGrid);
    if (!tokens) FAIL(tokens.error());
    catalog.strings.emplace(VS::Content::kRenameGrid, std::move(*tokens));
  }

  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  const VS::Content::NativeTextCatalog* TextCatalog() override {
    return &catalog;
  }
  framework::Buttons Input() override { return buttons; }
  void PlaySound(MenuSound sound) override { sounds.push_back(sound); }
  void PlaySoundEffect(int effect) override { effects.push_back(effect); }
  void DrawGeometry(framework::Layer,
                    const VS::Render::DrawPolygon& draw) override {
    geometry.push_back(draw);
  }
  void DrawSprite(VS::Render::InterfaceSample sample,
                  const VS::Render::InterfaceSprite&) override {
    icons.push_back(sample);
  }
  void DrawGlyph(std::uint8_t /*glyph*/, int /*x*/, int /*y*/,
                 framework::Layer /*layers*/) override {
    ++glyphs;
  }
  void SetFontStyle(int /*style*/) override {}
  void DrawCompactText(std::string_view /*text*/, std::uint32_t /*position*/,
                       std::uint32_t /*color*/) override {}
  void DrawButtonIcon(framework::ButtonIcon button, int /*x*/,
                      int /*y*/) override {
    button_icons.push_back(button);
  }
  std::uint32_t GradientStopColor(std::uint32_t /*gradient*/,
                                  std::uint32_t /*color_index*/,
                                  int /*brightness*/) override {
    return 0;
  }
  int DrawCursor(int step, std::uint32_t position) override {
    cursors.emplace_back(step, position);
    return step + 1;
  }
  int DrawMainMenuCursor(int step, int position) override {
    main_cursors.push_back(position);
    return step + 1;
  }
  framework::MenuRow& SetNameRow(
      const framework::RowPlacement& placement) override {
    placements.push_back(placement);
    framework::MenuRow& row = rows.at(static_cast<std::size_t>(placement.row));
    row = {};
    return row;
  }
  framework::MenuRow* SetChoice(const framework::RowPlacement& placement,
                                std::string_view id) override {
    choices.emplace_back(id);
    return &SetNameRow(placement);
  }
  framework::MenuRow& MenuItem(int row) override {
    return rows.at(static_cast<std::size_t>(row));
  }
  bool RowsIdle() override { return rows_idle; }
  void FlyOutRowRight(int row) override { flown_right.push_back(row); }
  void FlyOutRowLeft(int row) override { flown_left.push_back(row); }
  std::span<const std::uint8_t> RowAnimationSteps() override {
    return animation_steps;
  }
  void DismissInformationBox() override { ++dismissed; }
  void InitializeInformationBox() override { ++info_boxes; }
  bool ShowConfirmPrompt(const rename::WeaponName& name) override {
    prompt_names.emplace_back(name.begin(), name.end());
    return true;
  }
  void DismissConfirmPrompt() override { ++prompts_dismissed; }
  void ReturnToMenu() override { ++menu_returns; }
  std::optional<rename::Request> RenameRequest() override { return request; }
  std::optional<rename::Weapon> LoadWeapon(
      VS::Items::ItemHandle /*weapon*/) override {
    return weapon;
  }
  void SetBladeName(std::string_view markup) {
    auto tokens = VS::Content::ParseNativeText(markup, "text.blade");
    if (!tokens) FAIL(tokens.error());
    catalog.strings["text.blade"] = std::move(*tokens);
  }
  std::expected<rename::WeaponName, std::string> BladeName(
      VS::Items::ItemHandle blade) override {
    if (blade != kBlade) return std::unexpected("stale blade");
    return rename::DefaultWeaponName(catalog, "text.blade");
  }
  bool StoreWeaponName(VS::Items::ItemHandle target,
                       std::span<const std::uint8_t> name) override {
    if (reject_store) {
      Refuse("rename write refused");
      return false;
    }
    stored_names.emplace_back(target, std::vector(name.begin(), name.end()));
    return true;
  }
  void EquipWeapon(VS::Items::ItemHandle target) override {
    equipped.push_back(target);
  }
};

struct RenameFixture {
  rename::State state{};
  FakeHost host;
  rename::Context ctx{.state = state, .host = host};

  RenameFixture() { state.name.fill(kSpace); }

  void SetName(std::initializer_list<std::uint8_t> glyphs) {
    std::ranges::copy(glyphs, state.name.begin());
  }

  int Edit(int position, std::uint32_t repeat, std::uint32_t pressed = 0,
           std::uint32_t held = 0) {
    host.buttons = {.pressed = pressed, .repeat = repeat, .held = held};
    return rename::EditNameAtCursor(ctx, position);
  }

  // Slides the three confirmation rows in and waits for them.
  void OpenConfirmationRows() {
    host.buttons = {};
    while (state.confirmation_step < 4) {
      rename::UpdateConfirmation(ctx, false);
    }
  }

  int Press(std::uint32_t pressed, std::uint32_t repeat = 0) {
    host.buttons = {.pressed = pressed, .repeat = repeat};
    return rename::UpdateNameEditor(ctx, false);
  }

  void StartConfirmation() {
    state.editor_step = rename::EditorStep::kInitConfirmation;
    state.animation_step = 10;
    state.weapon = kWeapon;
    host.buttons = {};
    rename::UpdateNameEditor(ctx, false);
  }

  int ConfirmName(bool yes) {
    StartConfirmation();
    if (state.editor_step != rename::EditorStep::kConfirmation) {
      FAIL("expected a valid rename confirmation");
    }
    OpenConfirmationRows();
    if (!yes) {
      Press(0, kDown);
    }
    return Press(kCircle);
  }

  int CancelChange() {
    StartConfirmation();
    if (state.editor_step != rename::EditorStep::kConfirmation) {
      FAIL("expected a valid rename confirmation");
    }
    OpenConfirmationRows();
    Press(0, kUp);
    return Press(kCircle);
  }
};
}  // namespace

TEST_CASE("Rename inserts a name column at the cursor",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.SetName({0x0A, 0x0B, 0x0C, 0x0D});
  CHECK(fixture.Edit(1, kTriangle) == 1);
  CHECK(fixture.state.name[1] == kSpace);
  CHECK(fixture.state.name[2] == 0x0B);
  CHECK(fixture.state.name[4] == 0x0D);
  CHECK(fixture.state.nav_icon_pulse);
  CHECK(fixture.host.sounds == std::vector{MenuSound::kChange});
  CHECK(fixture.Edit(25, kTriangle) == 25);
  CHECK(fixture.host.refusals.size() == 1);
}

TEST_CASE("Rename deletes the name column at the cursor",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.SetName({0x0A, 0x0B, 0x0C, 0x0D});
  fixture.Edit(1, kTriangle);
  CHECK(fixture.Edit(1, kSquare) == 1);
  CHECK(fixture.state.name[1] == 0x0B);
  CHECK(fixture.state.name[3] == 0x0D);
  CHECK(fixture.state.name[19] == kSpace);
}

TEST_CASE("Rename moves the name cursor with L1 and R1",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  CHECK(fixture.Edit(5, kL1) == 4);
  CHECK(fixture.Edit(0, kL1) == 0);
  CHECK(fixture.Edit(0, kL1, kL1) == 19);
  CHECK(fixture.Edit(19, kR1) == 19);
  CHECK(fixture.Edit(19, kR1, kR1) == 0);
  CHECK(fixture.Edit(7, kR1) == 8);
  CHECK(fixture.Edit(7, kR1, 0, kL1 | kR1) == 7);
  CHECK(fixture.host.sounds.size() == 4);
}

TEST_CASE("Rename trims a name's trailing spaces and zeroes its tail",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  std::array<std::uint8_t, rename::kNameBytes> out{};
  out.fill(0x55);
  fixture.SetName({0x0A, 0x0B, kSpace, kSpace, kEnd});
  CHECK_FALSE(rename::CopyTrimmedName(fixture.ctx, out));
  CHECK(out[0] == 0x0A);
  CHECK(out[1] == 0x0B);
  CHECK(out[2] == kEnd);
  CHECK(out[3] == 0);
  CHECK(out[23] == 0);
}

TEST_CASE("Rename trims a blank name and refuses one that starts at its end",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  std::array<std::uint8_t, rename::kNameBytes> out{};
  out.fill(0x55);
  CHECK(rename::CopyTrimmedName(fixture.ctx, out));
  CHECK(out[0] == kEnd);
  fixture.state.name[0] = kEnd;
  CHECK(rename::CopyTrimmedName(fixture.ctx, out));
  CHECK(fixture.host.refusals.size() == 1);
}

TEST_CASE("Rename confirmation slides in three rows",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  CHECK(rename::UpdateConfirmation(fixture.ctx, true) == 0);
  fixture.host.rows_idle = false;
  for (int frame = 0; frame < 4; ++frame) {
    CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 0);
  }
  CHECK(fixture.state.confirmation_step == 3);
  fixture.host.rows_idle = true;
  fixture.OpenConfirmationRows();
  REQUIRE(fixture.host.placements.size() == 3);
  CHECK(fixture.host.choices ==
        std::vector<std::string>{"text.rename.choice.yes",
                                 "text.rename.choice.no",
                                 "text.rename.choice.cancel"});
  CHECK(fixture.host.placements[2].row == 22);
  CHECK(fixture.host.placements[2].y == 160);
  CHECK(fixture.host.rows[20].state == framework::RowState::kSlideX);
  CHECK(fixture.host.rows[21].target0 == 194);
}

TEST_CASE("Rename confirmation picks an option",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  rename::UpdateConfirmation(fixture.ctx, true);
  fixture.OpenConfirmationRows();
  fixture.host.buttons = {.repeat = kUp};
  CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 0);
  CHECK(fixture.state.confirmation_row == 2);
  CHECK(fixture.host.main_cursors.back() == 9);
  fixture.host.buttons = {.pressed = kCircle};
  CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 3);
  CHECK(fixture.host.flown_right == std::vector{20, 21, 22});
}

TEST_CASE("Rename confirmation treats Cross as No",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  rename::UpdateConfirmation(fixture.ctx, true);
  fixture.OpenConfirmationRows();
  fixture.host.buttons = {};
  CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 0);
  CHECK(fixture.host.rows[20].selected == 1);
  CHECK(fixture.host.rows[21].selected == 0);
  CHECK(fixture.host.main_cursors.back() == 7);
  fixture.host.buttons = {.repeat = kDown};
  CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 0);
  CHECK(fixture.host.sounds == std::vector{MenuSound::kChange});
  fixture.host.buttons = {.pressed = kCross};
  CHECK(rename::UpdateConfirmation(fixture.ctx, false) == 2);
  CHECK(fixture.state.confirmation_row == 1);
}

TEST_CASE("Rename command highlight selects one of the rows after the name",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.rows[33].selected = 1;
  rename::SetCommandHighlight(fixture.ctx, 2);
  CHECK(fixture.state.selected_action == 3);
  CHECK(fixture.host.rows[33].selected == 0);
  CHECK(fixture.host.rows[31].selected == 0);
  rename::SetCommandHighlight(fixture.ctx, 5);
  CHECK(fixture.state.selected_action == 3);
  CHECK(fixture.host.rows[34].selected == 1);
  CHECK(fixture.host.rows[35].selected == 0);
  CHECK(fixture.host.rows[37].selected == 0);
}

TEST_CASE("Rename selection boxes emit additive overlay quads",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  rename::DrawSelectionBox(fixture.ctx, {.x = 10, .y = 20, .w = 30, .h = 40});
  REQUIRE(fixture.host.geometry.size() == 1);
  const auto& box = fixture.host.geometry.front();
  CHECK(box.material ==
        VS::Render::DrawMaterial{.gouraud = true,
                                 .semi_transparent = true,
                                 .solid_blend = VS::Render::BlendMode::kAdd,
                                 .dither = true});
  CHECK(box.corners ==
        std::array<VS::Render::DrawCorner, 4>{{{10, 20, 128, 160, 192},
                                               {40, 20},
                                               {10, 60},
                                               {40, 60, 128, 160, 192}}});
  CHECK(rename::HighlightGridCharacter(fixture.ctx, 5,
                                       {.column = 2, .row = 1}) == 6);
  REQUIRE(fixture.host.geometry.size() == 2);
  CHECK(fixture.host.geometry.back().corners[0] ==
        VS::Render::DrawCorner{152, 92, 128, 160, 192});
  CHECK(fixture.host.geometry.back().corners[3] ==
        VS::Render::DrawCorner{162, 110, 128, 160, 192});
  CHECK(fixture.host.cursors == std::vector{std::pair{5, Xy(136, 82)}});
}

TEST_CASE("Rename editor waits out its delay before its grid",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  CHECK(rename::UpdateNameEditor(fixture.ctx, true) == 0);
  for (int frame = 0; frame < 8; ++frame) {
    fixture.Press(0);
  }
  CHECK(fixture.state.editor_step == rename::EditorStep::kDelay);
  CHECK(fixture.host.cursors.empty());
  fixture.Press(0);
  CHECK(fixture.state.editor_step == rename::EditorStep::kGrid);
  CHECK(fixture.host.cursors.size() == 1);
  CHECK(fixture.host.geometry.size() == 2);
}

TEST_CASE("Rename editor types and erases grid glyphs",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  rename::UpdateNameEditor(fixture.ctx, true);
  for (int frame = 0; frame < 9; ++frame) {
    fixture.Press(0);
  }
  REQUIRE(fixture.state.editor_step == rename::EditorStep::kGrid);
  fixture.Press(kCircle);
  CHECK(fixture.state.name[0] == kGridGlyph);
  CHECK(fixture.state.position == 1);
  CHECK(fixture.host.geometry.back().corners[0] ==
        VS::Render::DrawCorner{167, 48, 128, 160, 192});
  fixture.Press(0, kCross);
  CHECK(fixture.state.position == 0);
  CHECK(fixture.state.name[0] == kSpace);
}

TEST_CASE("Rename confirmation prompt shows the trimmed name",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .equipped = true};
  fixture.SetName({0x0A, 0x0B});
  CHECK(fixture.ConfirmName(true) == 1);
  REQUIRE(fixture.host.prompt_names.size() == 1);
  CHECK(fixture.host.prompt_names[0][1] == 0x0B);
  CHECK(fixture.host.prompt_names[0][2] == kEnd);
  CHECK(fixture.host.prompts_dismissed == 1);
}

TEST_CASE("Rename stores the confirmed name and re-equips the weapon",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .equipped = true};
  fixture.SetName({0x0A, 0x0B});
  CHECK(fixture.ConfirmName(true) == 1);
  CHECK(fixture.host.effects == std::vector{0xD});
  REQUIRE(fixture.host.stored_names.size() == 1);
  CHECK(fixture.host.stored_names[0].first == kWeapon);
  CHECK(fixture.host.stored_names[0].second[0] == 0x0A);
  CHECK(fixture.host.equipped == std::vector{kWeapon});
}

TEST_CASE("Rename offers the blade's name for a blank name",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade};
  fixture.host.SetBladeName("A{spacing:6}B");
  CHECK(fixture.ConfirmName(false) == 0);
  REQUIRE(fixture.host.prompt_names.size() == 1);
  CHECK(fixture.host.prompt_names[0][1] == VS::Render::kTextSpacing);
  CHECK(fixture.host.prompt_names[0][2] == 6);
  CHECK(fixture.host.prompt_names[0][4] == kEnd);
  CHECK(fixture.state.editor_step == rename::EditorStep::kReturnToGrid);
  CHECK(fixture.state.show_interface);
  CHECK(fixture.host.sounds.back() == MenuSound::kLeave);
  CHECK(fixture.host.stored_names.empty());
}

TEST_CASE("Rename refuses to name a weapon without a blade",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{};
  fixture.StartConfirmation();
  CHECK(fixture.host.refusals ==
        std::vector<std::string>{"renamed weapon has no blade"});
  CHECK(fixture.host.prompt_names.empty());
  CHECK(fixture.state.editor_step == rename::EditorStep::kReturnToGrid);
}

TEST_CASE("Blank rename confirms the resolved default and re-equips it",
          "[menu-rename][named-weapon]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .equipped = true};
  fixture.host.SetBladeName("Practice{spacing:6}Axe");
  REQUIRE(fixture.ConfirmName(true) == 1);
  REQUIRE(fixture.host.stored_names.size() == 1);
  REQUIRE(fixture.host.prompt_names.size() == 1);
  CHECK(fixture.host.stored_names.front().second ==
        fixture.host.prompt_names.front());
  CHECK(fixture.host.prompt_names.front()[13] == kEnd);
  CHECK(fixture.host.equipped == std::vector{kWeapon});
}

TEST_CASE("Cancel change defaults only an initially unnamed weapon",
          "[menu-rename][named-weapon]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .name = {kEnd}};
  fixture.SetName({0x0A});
  SECTION("already named") {
    fixture.host.weapon = rename::Weapon{.blade = kBlade, .name = {0x0B, kEnd}};
    CHECK(fixture.CancelChange() == 1);
    CHECK(fixture.host.refusals.empty());
    CHECK(fixture.host.stored_names.empty());
  }
  SECTION("new assembly") {
    fixture.host.SetBladeName("Axe");
    CHECK(fixture.CancelChange() == 1);
    REQUIRE(fixture.host.stored_names.size() == 1);
    CHECK(fixture.host.stored_names.front().second[3] == kEnd);
  }
}

TEST_CASE("Cancel on an unnamed weapon cannot commit a missing default",
          "[menu-rename][named-weapon]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .name = {kEnd}};
  fixture.SetName({0x0A});
  CHECK(fixture.CancelChange() == 0);
  CHECK(fixture.state.editor_step == rename::EditorStep::kReturnToGrid);
  CHECK(fixture.host.refusals.size() == 1);
  CHECK(fixture.host.stored_names.empty());
}

TEST_CASE("Unavailable blade names cannot confirm or overwrite a weapon",
          "[menu-rename][named-weapon]") {
  RenameFixture fixture;
  auto blade = kBlade;
  SECTION("stale blade") {
    ++blade.generation;
    fixture.host.SetBladeName("Axe");
  }
  SECTION("missing name") {}
  SECTION("blank label") { fixture.host.SetBladeName(" {spacing:6} "); }
  SECTION("line break") { fixture.host.SetBladeName("A\nB"); }
  SECTION("too many columns") {
    fixture.host.SetBladeName(std::string(21, 'A'));
  }
  SECTION("spacing exceeds record") {
    fixture.host.SetBladeName(
        "A{spacing:6}A{spacing:6}A{spacing:6}A{spacing:6}ABCDEFGHJKLM");
  }
  fixture.host.weapon = rename::Weapon{.blade = blade, .equipped = true};
  fixture.StartConfirmation();
  CHECK(fixture.host.refusals.size() == 1);
  CHECK(fixture.host.prompt_names.empty());
  CHECK(fixture.host.stored_names.empty());
  CHECK(fixture.host.equipped.empty());
  CHECK(fixture.state.editor_step == rename::EditorStep::kReturnToGrid);
}

TEST_CASE("Default weapon names retain every original blade record",
          "[named-weapon][extract]") {
  namespace content = VS::Content;
  const std::filesystem::path root("Native\\data");
  const auto source = root / "disc" / content::kItemSource;
  if (!std::filesystem::exists(source)) SKIP("No extracted item names");
  REQUIRE(content::DataStore::OpenShared(root));
  const auto* store = content::DataStore::Get();
  if (!store || !store->Items() || !store->SaveText()) {
    FAIL("missing item data");
  }
  const auto names = VS::test_support::ReadTestFile(source);
  const auto bytes = std::as_bytes(std::span(names));
  std::size_t count = 0;
  for (const auto& item : store->Items()->Definitions()) {
    if (item.kind != content::ItemKind::kBlade || !item.legacy_id) continue;
    CAPTURE(item.id);
    const auto name =
        rename::DefaultWeaponName(store->SaveText()->catalog, item.name);
    if (!name) FAIL(name.error());
    const auto offset = *item.legacy_id * rename::kNameBytes;
    REQUIRE(offset + name->size() <= bytes.size());
    CHECK(std::ranges::equal(std::as_bytes(std::span(*name)),
                             bytes.subspan(offset, name->size())));
    ++count;
  }
  CHECK(count == 90);
}

TEST_CASE("Rename screen loads the weapon's name",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.request =
      rename::Request{.edit_existing = true, .weapon = kWeapon};
  rename::Weapon weapon{};
  weapon.name = {0x0A, kSpace, 0x0B, VS::Render::kTextSpacing,
                 0x05, 0x0C,   kEnd};
  fixture.host.weapon = weapon;
  std::uint8_t step = 0;
  CHECK(rename::Update(fixture.ctx, step) == 0);
  CHECK(step == 1);
  CHECK(fixture.state.weapon == kWeapon);
  CHECK(fixture.state.name[0] == 0x0A);
  CHECK(fixture.state.name[1] == kSpace);
  CHECK(fixture.state.name[3] == kSpace);
  CHECK(fixture.state.name[4] == 0x0C);
  CHECK(fixture.host.geometry.empty());
  CHECK(fixture.host.icons.empty());
}

TEST_CASE("Rename screen slides its frame in after loading the name",
          "[menu-files][menu][menu-rename]") {
  RenameFixture fixture;
  fixture.host.request =
      rename::Request{.edit_existing = true, .weapon = kWeapon};
  rename::Weapon weapon{};
  weapon.name = {0x0A, kSpace, 0x0B, VS::Render::kTextSpacing,
                 0x05, 0x0C,   kEnd};
  fixture.host.weapon = weapon;
  std::uint8_t step = 0;
  rename::Update(fixture.ctx, step);
  REQUIRE(step == 1);
  rename::Update(fixture.ctx, step);
  CHECK(step == 2);
  CHECK(fixture.state.animation_step == 9);
  CHECK(fixture.host.geometry.size() == 48 + 4);
  REQUIRE(fixture.host.icons.size() == 1);
  CHECK(fixture.host.icons.front().palette ==
        VS::Render::InterfacePalette::kBadge);
  CHECK(fixture.host.refusals.empty());
}

TEST_CASE("Rename screens own their model and step independently",
          "[menu-files][menu][menu-rename][menu-screen]") {
  FakeHost first_host;
  rename::Screen first{0};
  rename::Screen second{0};

  CHECK(first.Update(first_host) == rename::ScreenFrame::kRunning);
  CHECK(first.Step() == 1);
  CHECK(first.Model().name[0] == kSpace);
  CHECK(second.Step() == 0);
  CHECK(second.Model().name[0] == 0);
}

TEST_CASE("Rename screen reports its return after sliding closed",
          "[menu-files][menu][menu-rename][menu-screen]") {
  FakeHost host;
  rename::Screen screen{static_cast<std::uint8_t>(rename::ScreenStep::kClose)};
  screen.Model().animation_step = 10;

  CHECK(screen.Update(host) == rename::ScreenFrame::kReturnedToWeaponMenu);
  CHECK(screen.Step() == static_cast<std::uint8_t>(rename::ScreenStep::kOpen));
  CHECK(host.menu_returns == 1);
}

TEST_CASE("Rename retires the MENU8.PRG naming module symbols",
          "[menu-files][menu][menu-rename]") {
  // MENU8.PRG 21A0.c: _insertDeleteHandler .. vs_menu8_execRename. No module
  // image stores them, so their entries are retired with the generated code.
  constexpr auto kAddresses = std::to_array<unsigned>(
      {0x801049A0, 0x80104B34, 0x80104BF0, 0x80105268, 0x80105308, 0x80105374,
       0x80105554, 0x801055B8, 0x80105F2C});
  const auto symbols = VS::Content::ModuleSymbols();
  for (const unsigned address : kAddresses) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENU8.PRG",
                                            address) == nullptr);
  }
}

TEST_CASE("A refused rename neither equips nor plays the success sound",
          "[menu-rename][native-inventory]") {
  RenameFixture fixture;
  fixture.host.weapon = rename::Weapon{.blade = kBlade, .equipped = true};
  fixture.host.reject_store = true;
  fixture.SetName({0x0A, 0x0B});
  CHECK(fixture.ConfirmName(true) == 0);
  CHECK(fixture.host.stored_names.empty());
  CHECK(fixture.host.equipped.empty());
  CHECK(fixture.host.effects.empty());
  CHECK(fixture.state.editor_step == rename::EditorStep::kReturnToGrid);
  CHECK(fixture.host.refusals ==
        std::vector<std::string>{"rename write refused"});
}
