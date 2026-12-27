// Hand-maintained tests for the typed workshop menu (MENUC.PRG, #276 row
// 49): its cores through a recording host, and the live recipe books.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Setup/Assembly.hpp"
#include "Menu/Setup/Combination.hpp"
#include "Menu/Setup/SetupLive.hpp"
#include "Menu/Setup/SetupScreen.hpp"
#include "Menu/Sounds.hpp"
#include "Menu/WorkshopInventory.hpp"
#include "Render/EncodedText.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/WorkshopRecipeRoot.hpp"

namespace {
namespace fw = VS::Menu::Framework;
namespace items = VS::Items;
namespace setup = VS::Menu::Setup;
namespace Content = VS::Content;
using Strings = std::vector<std::string>;

constexpr std::uint8_t kTerminator = 0xE7;

setup::MaterialBonuses TestBonuses() {
  setup::MaterialBonuses bonuses;
  for (const auto id : Content::kMaterialIds) {
    bonuses.emplace(id, setup::MaterialBonus{});
  }
  return bonuses;
}

template <typename Record>
Record Combined(setup::CombinationResult<Record> built) {
  if (!built) FAIL(built.error());
  if (!*built) FAIL("expected an available directed recipe");
  return std::move(**built);
}

// No numbered text tables; record the workshop's catalog labels.
class StubItemRows final : public fw::ItemRowsHost {
 public:
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  std::span<const std::uint8_t> HelpText() override { return {}; }
  std::span<const std::uint8_t> NameText() override { return {}; }
  std::span<const std::uint8_t> WeaponHands() override { return {}; }
  VS::Render::EncodedTextArguments TextArguments() override { return {}; }
  void SetStringArgument(std::size_t /*slot*/,
                         std::span<const std::uint8_t> /*text*/) override {}
  const items::InventoryModel* Inventory() override { return inventory; }
  std::span<std::uint8_t> StringBuffer() override { return buffer; }
  void DeactivateRow(int /*row*/) override {}
  fw::MenuRow* SetMenuItem(const fw::RowPlacement& /*placement*/,
                           fw::TextRef /*text*/) override {
    return nullptr;
  }
  fw::MenuRow* SetMenuItemLabel(const fw::RowPlacement& placement,
                                std::string_view name_id) override {
    if (refuse_label) {
      Refuse("unavailable item label");
      return nullptr;
    }
    labels.emplace_back(placement.row, name_id);
    return &menu_rows[static_cast<std::size_t>(placement.row)];
  }

  std::span<fw::MenuRow> menu_rows;
  bool refuse_label = false;
  std::vector<std::pair<int, std::string>> labels;
  Strings refusals;
  const items::InventoryModel* inventory = nullptr;
  std::array<std::uint8_t, fw::kRowDescriptionBufferBytes> buffer{};
};

// Records the refusals, the recipe reads and Ashley's model reloads; the
// drawing and the details panels do nothing.
class FakeHost final : public setup::Host {
 public:
  explicit FakeHost(
      const items::InventoryPolicy& policy = items::kCarriedPolicy)
      : inventory(workshop_tests::Inventory(policy)) {
    rows_.inventory = &inventory;
    rows_.menu_rows = menu_rows_;
  }
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  fw::Buttons Input() override { return buttons; }
  void PlaySound(VS::Menu::MenuSound /*sound*/) override {}
  void PlaySoundEffect(int /*effect*/) override {}

  fw::MenuRow& MenuItem(int row) override { return Row(row); }
  std::span<fw::RowTextState> RowLabels() override { return row_labels_; }
  fw::MenuRow& SetMenuItem(const fw::RowPlacement& placement,
                           std::span<const std::uint8_t> /*text*/) override {
    return Row(placement.row);
  }
  bool RowsIdle() override { return true; }
  void ClearMenuExcept(int /*row*/) override {}
  void FlyOutRowLeft(int /*row*/) override {}
  void FlyOutRowRight(int /*row*/) override {}
  void FlyOutRowsAndHoistSelection(int /*row*/, int /*offset*/) override {}
  void DeactivateRow(int /*row*/) override {}
  void CreateMenuRows(int /*row_info*/, std::span<const fw::RowText> /*texts*/,
                      std::span<const std::int32_t> /*row_types*/) override {}
  int SelectedRow() override { return selected_row; }
  int SelectedMenuRow() override { return selected_menu_row; }
  int HighlightedRow() override { return highlighted_row; }
  int DrawCursor(int /*step*/, std::uint32_t /*position*/) override {
    return 0;
  }
  int DrawMainMenuCursor(int /*step*/, int /*position*/) override { return 0; }
  void DrawConfirmationText(std::uint32_t /*position*/,
                            std::uint32_t /*color*/) override {}
  void SetMenuCommandLabel() override {}
  void SetBackgroundPriority(int /*ot_offset*/, int /*brightness*/) override {}
  void SetCursorColor(int /*color*/) override {}
  int ItemsListRow() override { return 0; }
  std::span<std::int32_t> RowTypes() override { return row_types_; }
  std::span<std::uint8_t> StringBuffer() override { return rows_.buffer; }
  int CursorMemory() override { return 0; }
  void SetCursorMemory(int /*value*/) override {}

  void InitInformationTextBox(int /*header*/) override {}
  void InitializeInformationBox() override {}
  void DismissInformationBox() override {}
  void CloseInformationTextBox() override {}
  void SetInformationMessage(std::span<const std::uint8_t> /*text*/) override {}
  void ShowItemHelp(std::string_view id,
                    std::span<const std::uint8_t> detail) override {
    shown_help = id;
    shown_detail.assign(detail.begin(), detail.end());
  }
  void UpdateInformationVisibility(int row, int /*state*/) override {
    information_rows.push_back(row);
  }
  void ReturnFromSetup(int /*return_state*/) override {}
  void OpenMenu(int /*menu*/) override {}
  bool RequestRename(VS::Menu::Rename::Request request) override {
    if (inventory.Weapon(request.weapon) == nullptr) return false;
    rename_request = request;
    return true;
  }

  void ResetEquipmentStats() override {}
  void SetWeaponStats(setup::ItemSelection item) override { shown = item; }
  void SetBladeStats(setup::ItemSelection item) override { shown = item; }
  void SetGripStats(setup::ItemSelection item) override { shown = item; }
  void SetShieldStats(setup::ItemSelection item) override { shown = item; }
  void SetArmorStats(setup::ItemSelection item) override { shown = item; }
  void SetGemStats(setup::ItemSelection item) override { shown = item; }
  void SetEnabledStatPages(int /*pages*/) override {}
  void UpdateEquipmentStatPages(int /*command*/) override {}
  void SetRangeAndRisk(int /*range*/, int /*risk*/, int /*unused*/,
                       int /*shown*/) override {}
  void SetPrimaryStats(int /*strength*/, int /*intelligence*/, int /*agility*/,
                       int /*shown*/) override {}
  void UpdatePrimaryStatPanel(int /*command*/) override {}
  void SetDpPp(int /*current_dp*/, int /*max_dp*/, int /*current_pp*/,
               int /*max_pp*/) override {}
  void UpdateDpPpBars(int /*flags*/) override {}
  void SetEquipmentSubtype(int /*subtype*/) override {}
  void SetEquipmentStat(std::size_t /*index*/, int /*value*/) override {}
  void SetPrimaryStatValue(std::size_t /*index*/, int /*value*/) override {}

  std::span<const std::uint8_t> Menu12() override { return menu12_bytes; }
  StubItemRows& ItemRows() override { return rows_; }
  void SetTextInteger(std::size_t /*slot*/, int /*value*/) override {}

  items::InventoryModel& Inventory() override { return inventory; }
  void UnequipWeapon() override { ++unequipped_weapons; }
  void UnequipShield() override { ++unequipped_shields; }
  void EquipWeapon(items::ItemHandle /*item*/) override {}
  void EquipShield(items::ItemHandle /*item*/) override {}
  void EquipArmor(int /*body_part*/, setup::ItemSelection /*item*/) override {}
  std::expected<setup::MaterialBonuses, std::string> Materials() override {
    if (!material_error.empty()) return std::unexpected(material_error);
    return bonuses;
  }
  int CurrentWorkshop() override { return 0; }

  void StartRecipeLoad(setup::RecipeKind kind) override {
    started.push_back(kind);
  }
  std::optional<bool> RecipeLoaded() override { return loaded; }
  void ReleaseRecipeRequest() override { ++released; }
  const setup::RecipeBook* Recipes() override { return recipes; }
  void FreeRecipes() override {}

  std::optional<int> AshleySequenceModel() override { return ashley_model; }
  void ReleaseWeaponModel(int slot) override {
    released_models.push_back(slot);
  }
  std::optional<Content::ActorAssetTicket> QueueWeaponAnimations(
      int sequence_model) override {
    queued_model = sequence_model;
    if (!queue_asset) return std::nullopt;
    return static_cast<Content::ActorAssetTicket>(next_ticket++);
  }
  void UpdateAssetQueue() override {
    ++pumps;
    if (load_on_pump) asset_outcome = Content::ActorAssetOutcome::kLoaded;
  }
  Content::ActorAssetOutcome AssetOutcome(
      Content::ActorAssetTicket /*ticket*/) override {
    return asset_outcome;
  }
  void ForgetAsset(Content::ActorAssetTicket ticket) override {
    forgotten_assets.push_back(ticket);
  }
  void ResetEquipmentPose() override { ++pose_resets; }
  int EquipmentModelLoadStep() override { return load_step; }
  void SetEquipmentModelLoadStep(int step) override { load_step = step; }

  Strings refusals;
  std::vector<std::uint8_t> menu12_bytes;
  fw::Buttons buttons{};
  int selected_row = setup::kNoRow;
  int selected_menu_row = setup::kDetailRow;
  int highlighted_row = 0;
  std::vector<int> information_rows;
  std::optional<std::string> shown_help;
  std::vector<std::uint8_t> shown_detail;
  items::InventoryModel inventory;
  setup::MaterialBonuses bonuses = TestBonuses();
  setup::ItemSelection shown;
  std::optional<VS::Menu::Rename::Request> rename_request;
  int unequipped_weapons = 0;
  int unequipped_shields = 0;
  std::vector<setup::RecipeKind> started;
  std::optional<bool> loaded;
  int released = 0;
  std::optional<int> ashley_model;
  std::vector<int> released_models;
  int queued_model = 0;
  bool queue_asset = true;
  bool load_on_pump = false;
  int pumps = 0;
  Content::ActorAssetOutcome asset_outcome =
      Content::ActorAssetOutcome::kPending;
  std::uint32_t next_ticket = 1;
  std::vector<Content::ActorAssetTicket> forgotten_assets;
  int pose_resets = 0;
  int load_step = 0;
  std::string material_error;
  const setup::RecipeBook* recipes = nullptr;

 private:
  static constexpr std::size_t kMenuRows = 64;
  static constexpr std::size_t kRowTypes = 64;

  fw::MenuRow& Row(int row) {
    return menu_rows_.at(static_cast<std::size_t>(row));
  }

  StubItemRows rows_;
  std::array<fw::MenuRow, kMenuRows> menu_rows_{};
  std::array<fw::RowTextState, kMenuRows> row_labels_{};
  std::array<std::int32_t, kRowTypes> row_types_{};
};

// A fresh State over a FakeHost.
struct Workshop {
  explicit Workshop(
      const items::InventoryPolicy& policy = items::kCarriedPolicy)
      : host(policy) {}
  FakeHost host;
  setup::State state{};
  setup::Context context{.state = state, .host = host};
};

// Two native shield definitions make the first record with bronze + iron.
constexpr std::uint8_t kCombinedMaterial = 3;
constexpr std::uint8_t kRecordModel = 7;
constexpr std::uint8_t kRecordCategory = 1;
constexpr std::uint8_t kRecordGemSlots = 1;
constexpr std::uint8_t kArmorIdOffset = 126;
constexpr std::size_t kShieldPairSide = 17;

VS::Content::WorkshopRecipeTable ShieldTable() {
  constexpr auto kShield = VS::Content::WorkshopKind::kShield;
  auto table = workshop_tests::RecipeTable(kShield);
  VS::Content::PieceResult& record = table.pieces.at(1);
  record.category = kRecordCategory;
  record.gem_slots = kRecordGemSlots;
  table.pairs.push_back({.first = workshop_tests::Definition(127),
                         .second = workshop_tests::Definition(128),
                         .result = workshop_tests::Definition(127)});
  table.materials.push_back({.first_material = "material.bronze",
                             .first_category = 0,
                             .second_material = "material.iron",
                             .second_category = 0,
                             .material = "material.bronze"});
  return table;
}

setup::RecipeBook ShieldBook() {
  auto book = setup::BuildRecipeBook(ShieldTable());
  INFO(book.error_or(""));
  REQUIRE(book.has_value());
  return std::move(*book);
}

// Why BuildRecipeBook refuses `table`, or empty.
std::string BookRefusal(const VS::Content::WorkshopRecipeTable& table) {
  const auto book = setup::BuildRecipeBook(table);
  return book ? std::string{} : book.error();
}

// Shields of materials bronze and `material`, sub ids 1 and `sub_id`; the error
// when the recipe lookup refuses them.
std::string ShieldRefusal(const setup::RecipeBook& book, std::uint16_t material,
                          std::uint8_t sub_id) {
  auto first = workshop_tests::Armor(127, 1, 3);
  auto second = workshop_tests::Armor(126U + sub_id, 1, 4);
  second.material = material < Content::kMaterialIds.size()
                        ? Content::kMaterialIds[material]
                        : "material.unknown";
  const auto built = setup::BuildCombinedShield(
      first, second, book, TestBonuses(), *workshop_tests::Catalog());
  return built ? std::string{} : built.error();
}

TEST_CASE("Workshop recipe books hold directed semantic recipes",
          "[menu][menu-setup]") {
  const setup::RecipeBook shield = ShieldBook();
  CHECK(shield.kind == setup::RecipeKind::kShield);
  CHECK(shield.results.size() == 1);
  CHECK(shield.results.at({workshop_tests::Definition(127),
                           workshop_tests::Definition(128)}) ==
        workshop_tests::Definition(127));
  CHECK(shield.materials.size() == 1);
  CHECK(shield.materials.at({"material.bronze", 0, "material.iron", 0}) ==
        "material.bronze");
  CHECK(shield.armor.size() == kShieldPairSide);
  CHECK(shield.blades.empty());
}

TEST_CASE("Workshop recipe books reject malformed semantic graphs",
          "[menu][menu-setup]") {
  VS::Content::WorkshopRecipeTable mixed = ShieldTable();
  mixed.blades.emplace_back().id = "blade-000";
  CHECK(BookRefusal(mixed) == "shield tables hold another kind's results");
  VS::Content::WorkshopRecipeTable repeated = ShieldTable();
  repeated.pairs.push_back(repeated.pairs.front());
  CHECK(BookRefusal(repeated).find("repeats the key") != std::string::npos);
  VS::Content::WorkshopRecipeTable unnamed = ShieldTable();
  unnamed.pairs[0].result = "shield-999";
  CHECK(BookRefusal(unnamed).find("'shield-999' names no row") !=
        std::string::npos);
  VS::Content::WorkshopRecipeTable bad_category = ShieldTable();
  bad_category.materials[0].first_category = 2;
  CHECK(BookRefusal(bad_category) ==
        "shield material rules do not have categories");
  auto sparse = ShieldTable();
  sparse.pieces.erase(sparse.pieces.begin());
  sparse.pieces.back().legacy_id = 1000;
  CHECK(BookRefusal(sparse).empty());
}

TEST_CASE(
    "Workshop recipe lookups refuse unknown identities and missing records",
    "[menu][menu-setup]") {
  const setup::RecipeBook shield = ShieldBook();
  CHECK(
      ShieldRefusal(shield, 64, 2) ==
      "workshop material 'material.unknown' has no native material definition");
  setup::RecipeBook unknown_result = shield;
  unknown_result.results.begin()->second = "shield.unknown";
  CHECK(ShieldRefusal(unknown_result, 4, 2) ==
        "workshop item 'shield.unknown' has no native item definition");
  setup::RecipeBook bonusless = shield;
  bonusless.materials.begin()->second = "material.unknown";
  CHECK(
      ShieldRefusal(bonusless, 4, 2) ==
      "workshop material 'material.unknown' has no native material definition");
  setup::RecipeBook short_records = shield;
  short_records.armor.erase(workshop_tests::Definition(127));
  CHECK(ShieldRefusal(short_records, 4, 2) ==
        "missing recipe result 'workshop.item-127'");
  setup::RecipeBook armor = shield;
  armor.kind = setup::RecipeKind::kArmor;
  CHECK(ShieldRefusal(armor, 4, 2) ==
        "recipe book 3 loaded where book 2 belongs");
}

TEST_CASE("Workshop shield combination builds the looked-up recipe record",
          "[menu][menu-setup]") {
  const setup::RecipeBook shield = ShieldBook();
  auto first = workshop_tests::Armor(127, 1, 3);
  first.model = 12;
  const auto second = workshop_tests::Armor(128, 1, 4);
  const auto built = Combined(setup::BuildCombinedShield(
      first, second, shield, TestBonuses(), workshop_tests::RecipeCatalog()));
  CHECK(built.definition == workshop_tests::Definition(1 + kArmorIdOffset));
  CHECK(built.material == Content::kMaterialIds[kCombinedMaterial]);
  CHECK(built.model == kRecordModel);
  CHECK(built.category == kRecordCategory);
  CHECK(built.gem_capacity == kRecordGemSlots);
}

TEST_CASE("Workshop previews propagate material catalog failures and recover",
          "[menu][menu-setup][material-catalog]") {
  Workshop shop;
  const auto recipes = ShieldBook();
  shop.host.recipes = &recipes;
  shop.state.combination.workshop = 6;
  const auto first = shop.host.inventory.Deliver(
      items::ShieldDelivery{.base = workshop_tests::Armor(127, 1, 3)});
  const auto second = shop.host.inventory.Deliver(
      items::ShieldDelivery{.base = workshop_tests::Armor(128, 1, 4)});
  REQUIRE(first.has_value());
  REQUIRE(second.has_value());
  shop.state.combination.shield_ids = {*first, *second};
  shop.host.material_error = "invalid native material catalog";
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK(shop.state.combination.refused);
  CHECK(shop.state.combination.shield.base.definition.empty());
  CHECK(shop.host.refusals == Strings{shop.host.material_error});
  shop.host.material_error.clear();
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK_FALSE(shop.state.combination.refused);
  CHECK(shop.state.combination.shield.base.definition ==
        workshop_tests::Definition(127));
}

items::InventoryModel::Catalog NativeMaterials() {
  auto materials = Content::OriginalMaterialDefinitions();
  materials.push_back({.id = "material.adamant",
                       .legacy_id = std::nullopt,
                       .strength = 70000,
                       .intelligence = -40000,
                       .agility = 11,
                       .name = "Adamant",
                       .appearance = "material.wood"});
  auto catalog = workshop_tests::Catalog()->WithMaterials(std::move(materials));
  if (!catalog) FAIL(catalog.error());
  return std::make_shared<const Content::ItemCatalog>(std::move(*catalog));
}

void UseNativeMaterials(FakeHost& host) {
  const auto catalog = NativeMaterials();
  auto inventory =
      items::InventoryModel::FromState(catalog, items::kCarriedPolicy, {});
  if (!inventory) FAIL(inventory.error());
  host.inventory = std::move(*inventory);
  host.bonuses.clear();
  for (const auto& material : catalog->Materials()) {
    host.bonuses.emplace(
        material.id,
        setup::MaterialBonus{material.strength, material.intelligence,
                             material.agility});
  }
}

setup::RecipeBook NativeShieldBook() {
  auto table = ShieldTable();
  table.pieces.at(1).legacy_id = 900;
  table.pieces.at(1).stats = {
      .strength = 40000, .intelligence = -30000, .agility = 256};
  table.pieces.at(3).category = 1;
  table.pieces.at(3).stats.strength = 17;
  table.pairs.push_back({workshop_tests::Definition(128),
                         workshop_tests::Definition(127),
                         workshop_tests::Definition(129)});
  table.materials = {
      {"material.adamant", 0, "material.silver", 0, "material.adamant"},
      {"material.silver", 0, "material.adamant", 0, "material.bronze"}};
  auto built = setup::BuildRecipeBook(table);
  if (!built) FAIL(built.error());
  return std::move(*built);
}

TEST_CASE(
    "Native blade recipe output retains uint16 delay and int32 attributes",
    "[menu][menu-setup][workshop][recipes][material-catalog]") {
  auto table = workshop_tests::RecipeTable(Content::WorkshopKind::kBlade);
  table.blades.at(3).category = 1;
  table.blades.at(3).stats.strength = 40000;
  table.blades.at(3).recovery_delay = UINT16_MAX;
  table.blades.at(3).legacy_id = 1000;
  table.pairs = {{workshop_tests::Definition(1), workshop_tests::Definition(2),
                  workshop_tests::Definition(3)}};
  table.materials = {
      {"material.adamant", 1, "material.wood", 1, "material.adamant"}};
  const auto book = setup::BuildRecipeBook(table);
  if (!book) FAIL(book.error());
  auto first = workshop_tests::Blade(1);
  auto second = workshop_tests::Blade(2);
  first.material = "material.adamant";
  second.material = "material.wood";
  first.classes = {20, 10, -20, 0, 0, 0, 0, 0};
  second.classes = first.classes;
  first.durability = {.max_dp = UINT16_MAX, .pp = 7, .max_pp = 11};
  second.durability = {.max_dp = UINT16_MAX - 1, .pp = 10, .max_pp = 12};
  const auto catalog = NativeMaterials();
  const setup::MaterialBonuses bonuses{
      {"material.adamant", {70000, -40000, 11}}};
  const auto result = Combined(
      setup::BuildCombinedBlade(first, second, *book, bonuses, *catalog));
  CHECK(result.definition == workshop_tests::Definition(3));
  CHECK(result.material == "material.adamant");
  CHECK(result.attributes.strength == 110000);
  CHECK(result.recovery_delay == UINT16_MAX);
  CHECK(result.classes[1] == 14);
  CHECK(result.durability ==
        items::Durability{UINT16_MAX - 1, UINT16_MAX - 1, 8, 11});
}

items::InventoryModel::Catalog NamedShieldCatalog() {
  constexpr auto kShield = Content::ItemKind::kShield;
  auto catalog = Content::ItemCatalog::Create({
      {.id = "shield.one",
       .kind = kShield,
       .name = "text.shield.one",
       .model = "model.weapon.first"},
      {.id = "shield.two",
       .kind = kShield,
       .name = "text.shield.two",
       .model = "model.weapon.second"},
      {.id = "shield.result",
       .kind = kShield,
       .name = "text.shield.result",
       .model = "model.weapon.third"},
  });
  if (!catalog) FAIL(catalog.error());
  return std::make_shared<const Content::ItemCatalog>(std::move(*catalog));
}

items::ArmorItem CombinedNamedShield(const Content::ItemCatalog& catalog) {
  Content::WorkshopRecipeTable table;
  table.kind = Content::WorkshopKind::kShield;
  for (const auto& item : catalog.Definitions()) {
    table.pieces.push_back(
        {.id = item.id, .category = 1, .gem_slots = 2, .stats = {}});
  }
  table.pairs = {{"shield.one", "shield.two", "shield.result"}};
  table.materials = {
      {"material.bronze", 0, "material.iron", 0, "material.bronze"}};
  const auto book = setup::BuildRecipeBook(table);
  if (!book) FAIL(book.error());
  const items::ArmorItem first{
      .definition = "shield.one", .category = 1, .material = "material.bronze"};
  const items::ArmorItem second{
      .definition = "shield.two", .category = 1, .material = "material.iron"};
  return Combined(
      setup::BuildCombinedShield(first, second, *book, TestBonuses(), catalog));
}

TEST_CASE("Combining native shields binds the result's own item appearance",
          "[menu-setup][workshop][native-item-identity]") {
  const auto catalog = NamedShieldCatalog();
  const auto combined = CombinedNamedShield(*catalog);
  CHECK(combined.definition == "shield.result");
  CHECK(combined.gem_capacity == 2);
  const auto ref = catalog->Find(combined.definition);
  if (!ref) FAIL("result did not name a shared item");
  const auto appearance = catalog->Appearance(*ref, combined.material);
  if (!appearance) FAIL(appearance.error());
  CHECK(appearance->model == "model.weapon.third");
  CHECK(appearance->palette == "material.bronze");
}

TEST_CASE("An unnumbered combination result is named and available",
          "[menu-setup][workshop][named-parts]") {
  Workshop shop;
  const auto catalog = NamedShieldCatalog();
  auto inventory =
      items::InventoryModel::Create(catalog, items::kCarriedPolicy);
  if (!inventory) FAIL(inventory.error());
  shop.host.inventory = std::move(*inventory);
  shop.host.menu12_bytes.resize(fw::kMenu12Bytes, kTerminator);
  auto& state = shop.state.combination;
  state.shield_menu.step = 1;
  state.shield_menu.row = 1;
  state.shield.base = CombinedNamedShield(*catalog);
  CHECK(setup::UpdateShieldCombination(shop.context, false) == 0);
  CHECK(shop.host.ItemRows().labels ==
        std::vector<std::pair<int, std::string>>{{0, "text.shield.result"}});
  CHECK(shop.host.MenuItem(0).target0 == 155);
  CHECK(setup::UpdateShieldCombination(shop.context, false) == 0);
  CHECK(shop.host.RowTypes()[0] == 0);
  CHECK(shop.host.refusals.empty());
  CHECK(shop.host.ItemRows().refusals.empty());
}

TEST_CASE("An unknown combination result is not an empty recipe placeholder",
          "[menu-setup][workshop][named-parts]") {
  Workshop shop;
  shop.host.menu12_bytes.resize(fw::kMenu12Bytes, kTerminator);
  CHECK(setup::SetCombinationResultRow(shop.context, 0, {}) ==
        &shop.host.MenuItem(0));
  CHECK_FALSE(setup::SetCombinationResultRow(shop.context, 0, "blade.missing"));
  CHECK(shop.host.ItemRows().refusals.size() == 1);
  CHECK(shop.host.ItemRows().labels.empty());
}

TEST_CASE("Workshop slot history pops the latest selection first",
          "[menu][menu-setup]") {
  constexpr int kLatest = static_cast<int>(setup::kSlotHistoryCount);
  Workshop shop;
  for (const int slot : {2, 0, 4}) {
    setup::RecordSlotSelection(shop.context, slot);
  }
  CHECK(setup::PopSlotSelection(shop.context, kLatest) == 5);
  // Clearing slot 0 directly leaves slot 2 the latest.
  CHECK(setup::PopSlotSelection(shop.context, 0) == 0);
  CHECK(setup::PopSlotSelection(shop.context, kLatest) == 3);
  // An empty history pops nothing, without a refusal.
  CHECK(setup::PopSlotSelection(shop.context, kLatest) == 0);
  CHECK(shop.host.refusals.empty());

  setup::RecordSlotSelection(shop.context, 1);
  setup::RecordSlotSelection(shop.context, kLatest);
  CHECK(shop.state.slot_history ==
        std::array<std::uint32_t, setup::kSlotHistoryCount>{});
  setup::RecordSlotSelection(shop.context, -1);
  CHECK(setup::PopSlotSelection(shop.context, -1) == 0);
  CHECK(shop.host.refusals ==
        Strings{"selection history slot -1", "selection history slot -1"});
}

// Weapon 1 holds blade 1 and grip 1 (one gem slot, holding gem 1); blade 2
// lies loose.
struct WeaponStock {
  items::ItemHandle weapon;
  items::ItemHandle blade;
  items::ItemHandle other_blade;
  items::ItemHandle grip;
  items::ItemHandle gem;
};

WeaponStock StockWeapon(FakeHost& host) {
  auto& inventory = host.inventory;
  const auto delivered =
      inventory.Deliver(items::WeaponDelivery{.blade = workshop_tests::Blade(),
                                              .grip = workshop_tests::Grip(1),
                                              .gems = {workshop_tests::Gem()}});
  const auto other = inventory.Add(workshop_tests::Blade());
  REQUIRE(delivered.has_value());
  REQUIRE(other.has_value());
  return {*delivered,
          workshop_tests::At(inventory, items::InventoryTable::kBlade, 0),
          *other,
          workshop_tests::At(inventory, items::InventoryTable::kGrip, 0),
          workshop_tests::At(inventory, items::InventoryTable::kGem, 0)};
}

void CheckReassembledWeapon(const items::InventoryModel& inventory,
                            const WeaponStock& stock) {
  const auto* weapon = inventory.Weapon(stock.weapon);
  REQUIRE(weapon != nullptr);
  CHECK(weapon->blade == stock.other_blade.slot);
  CHECK(weapon->grip == stock.grip.slot);
  CHECK(inventory.Parent(stock.blade).value() == std::nullopt);
  CHECK(inventory.Parent(stock.other_blade).value() == stock.weapon);
  CHECK(inventory.Parent(stock.gem).value() == stock.weapon);
  CHECK(static_cast<std::uint8_t>(weapon->name[0]) == kTerminator);
}

TEST_CASE("Workshop assembly moves the chosen parts onto the weapon",
          "[menu][menu-setup]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.assembly.weapon = stock.weapon;
  REQUIRE(setup::AssembleWeapon(shop.context, stock.other_blade, stock.grip,
                                {stock.gem, std::nullopt, std::nullopt}));
  CheckReassembledWeapon(shop.host.inventory, stock);
  CHECK(shop.state.assembly.weapon == stock.weapon);
  CHECK(shop.host.refusals.empty());
}

TEST_CASE("Workshop assembly refuses a stale blade selection",
          "[menu][menu-setup]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.assembly.weapon = stock.weapon;
  REQUIRE(shop.host.inventory.Remove(stock.other_blade).has_value());
  const auto replacement = shop.host.inventory.Add(workshop_tests::Blade());
  REQUIRE(replacement.has_value());
  REQUIRE(replacement->slot == stock.other_blade.slot);
  const auto before = shop.host.inventory.State();
  CHECK_FALSE(
      setup::AssembleWeapon(shop.context, stock.other_blade, stock.grip, {}));
  CHECK(shop.host.inventory.State() == before);
  CHECK(shop.state.assembly.weapon == stock.weapon);
  REQUIRE(shop.host.refusals.size() == 1);
  CHECK(shop.host.refusals[0].find("stale") != std::string::npos);
}

TEST_CASE("Workshop assembly refuses gems beyond the grip capacity atomically",
          "[menu][menu-setup]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.assembly.weapon = stock.weapon;
  const auto extra = shop.host.inventory.Add(workshop_tests::Gem(262));
  REQUIRE(extra.has_value());
  const auto before = shop.host.inventory.State();
  CHECK_FALSE(setup::AssembleWeapon(shop.context, stock.other_blade, stock.grip,
                                    {stock.gem, *extra, std::nullopt}));
  CHECK(shop.host.inventory.State() == before);
  CHECK(shop.host.inventory.Parent(*extra).value() == std::nullopt);
  CHECK(shop.state.assembly.weapon == stock.weapon);
  CHECK_FALSE(shop.host.refusals.empty());
}

TEST_CASE("Workshop assembly rejects another owner's parts without mutation",
          "[menu][menu-setup][workshop][native-inventory]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.assembly.weapon = stock.weapon;
  const auto other_owner = shop.host.inventory;
  const auto foreign_grip = workshop_tests::At(
      other_owner, items::InventoryTable::kGrip, stock.grip.slot);
  const auto before = shop.host.inventory.State();
  CHECK_FALSE(
      setup::AssembleWeapon(shop.context, stock.other_blade, foreign_grip, {}));
  CHECK(shop.host.inventory.State() == before);
  CHECK(shop.state.assembly.weapon == stock.weapon);
  CHECK(shop.host.inventory.Check(stock.weapon).has_value());
}

void OpenBladeList(Workshop& shop, items::ItemHandle grip) {
  REQUIRE(setup::SelectAssemblyBlade(
              shop.context, setup::PartSelectionRequest{.partner = grip}) == 0);
  REQUIRE(setup::SelectAssemblyBlade(shop.context) == 0);
  REQUIRE(shop.state.available_items.size() == 2);
}

void ChooseListedBlade(Workshop& shop, items::ItemHandle blade) {
  CHECK(shop.state.available_items[1] == blade);
  shop.state.item_list.step = 17;
  shop.state.item_list.selection = 1;
  shop.host.buttons.pressed = setup::pad::kCircle;
  REQUIRE(setup::SelectAssemblyBlade(shop.context) == 0);
  CHECK(shop.host.shown == blade);
  CHECK(setup::SelectAssemblyBlade(shop.context) == 1);
  CHECK(shop.state.blade_selection.chosen == blade);
}

void CheckWideAssembly(Workshop& shop, const items::WeaponAssembly& parts) {
  const setup::GemSelection gems{parts.gems.at(0)};
  REQUIRE(setup::AssembleWeapon(shop.context, parts.blade, parts.grip, gems));
  const auto weapon = shop.state.assembly.weapon;
  REQUIRE(weapon.has_value());
  const auto& inventory = shop.host.inventory;
  CHECK(inventory.Weapon(*weapon)->blade == 300);
  CHECK(inventory.Weapon(*weapon)->grip == 301);
  CHECK(inventory.Weapon(*weapon)->gems[0] == 302);
  REQUIRE(setup::AssembleWeapon(shop.context, parts.blade, parts.grip, gems));
  CHECK(shop.state.assembly.weapon == weapon);
}

TEST_CASE("Workshop part selection retains native handles past slot 255",
          "[menu][menu-setup][workshop][native-inventory]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities.fill(512);
  Workshop shop(policy);
  items::InventoryState stock;
  stock.blades.push_back({300, workshop_tests::Blade()});
  stock.grips.push_back({301, workshop_tests::Grip(1)});
  stock.gems.push_back({302, workshop_tests::Gem()});
  shop.host.inventory = workshop_tests::Inventory(policy, std::move(stock));
  auto& inventory = shop.host.inventory;
  REQUIRE(inventory.RebuildOrder(items::InventoryTable::kBlade).has_value());
  const auto blade =
      workshop_tests::At(inventory, items::InventoryTable::kBlade, 300);
  const auto grip =
      workshop_tests::At(inventory, items::InventoryTable::kGrip, 301);
  const auto gem =
      workshop_tests::At(inventory, items::InventoryTable::kGem, 302);
  OpenBladeList(shop, grip);
  ChooseListedBlade(shop, blade);
  CheckWideAssembly(shop, {.blade = blade, .grip = grip, .gems = {gem}});
}

TEST_CASE("Workshop equipment settlement rejects a replaced selected instance",
          "[menu][menu-setup][workshop][native-inventory]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.available_items = {std::nullopt, stock.weapon};
  shop.host.selected_row = 0;
  auto& screen = shop.state.rename;
  screen.step = setup::kScreenPick;
  REQUIRE(setup::PickEquipmentRow(shop.context, screen) == 0);
  REQUIRE(screen.item == stock.weapon);
  REQUIRE(shop.host.inventory.Remove(stock.weapon).has_value());
  const auto replacement = shop.host.inventory.Deliver(items::WeaponDelivery{
      .blade = workshop_tests::Blade(), .grip = workshop_tests::Grip()});
  REQUIRE(replacement.has_value());
  REQUIRE(replacement->slot == stock.weapon.slot);
  shop.state.available_items[1] = *replacement;
  const auto before = shop.host.inventory.State();
  CHECK_FALSE(
      setup::SettleEquipmentRow(shop.context, screen, setup::kWeaponIcon)
          .has_value());
  CHECK_FALSE(shop.state.combining_item.has_value());
  CHECK(shop.host.inventory.State() == before);
}

TEST_CASE("Workshop rename requests carry a wide weapon handle out of band",
          "[menu][menu-setup][workshop][native-inventory]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities.fill(512);
  Workshop shop(policy);
  items::InventoryState stock;
  stock.blades.push_back({300, workshop_tests::Blade()});
  stock.grips.push_back({301, workshop_tests::Grip()});
  stock.weapons.push_back({400, {.blade = 300, .grip = 301}});
  shop.host.inventory = workshop_tests::Inventory(policy, std::move(stock));
  const auto weapon = workshop_tests::At(shop.host.inventory,
                                         items::InventoryTable::kWeapon, 400);
  shop.state.rename.step = 6;
  shop.state.combining_item = weapon;
  const auto buffer = shop.host.StringBuffer();
  std::ranges::fill(buffer, 0x5A);
  REQUIRE(setup::UpdateWeaponRename(shop.context, false) == 1);
  const auto request = shop.host.rename_request;
  REQUIRE(request.has_value());
  if (!request) return;
  CHECK(request->edit_existing);
  CHECK(request->weapon == weapon);
  CHECK(std::ranges::all_of(buffer, [](auto byte) { return byte == 0x5A; }));
}

void CheckReleasedParts(const items::InventoryModel& inventory,
                        const WeaponStock& stock) {
  CHECK_FALSE(inventory.Check(stock.weapon).has_value());
  CHECK(inventory.Check(stock.blade).has_value());
  CHECK(inventory.Check(stock.other_blade).has_value());
  CHECK(inventory.Parent(stock.grip).value() == std::nullopt);
  CHECK(inventory.Parent(stock.gem).value() == std::nullopt);
}

TEST_CASE("Workshop assembly re-entry releases only its unfinished assembly",
          "[menu][menu-setup][workshop][native-inventory]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  shop.state.assembly.weapon = stock.weapon;
  shop.state.assembly.blade = stock.other_blade;
  shop.state.assembly.grip = stock.grip;
  shop.state.assembly.gems = {stock.gem};
  REQUIRE(setup::AssembleWeapon(shop.context, stock.other_blade, stock.grip,
                                {stock.gem}));
  setup::UpdateAssembly(shop.context, true);
  CheckReleasedParts(shop.host.inventory, stock);
  CHECK_FALSE(shop.state.assembly.weapon.has_value());
  CHECK_FALSE(shop.state.assembly.blade.has_value());
  CHECK(shop.state.assembly.gems == setup::GemSelection{});
  setup::UpdateAssembly(shop.context, true);
  CHECK(shop.host.inventory.State().weapons.empty());
}

items::ItemHandle StageReplacementGem(Workshop& shop,
                                      const WeaponStock& stock) {
  const auto extra = shop.host.inventory.Add(workshop_tests::Gem(262));
  REQUIRE(extra.has_value());
  REQUIRE(shop.host.inventory.SetGems(stock.weapon, {*extra}).has_value());
  auto& attachment = shop.state.gem_attachment;
  attachment.active = true;
  attachment.screen.item = stock.weapon;
  attachment.screen.step = 8;
  attachment.gem_slots = 1;
  attachment.target = {stock.gem};
  attachment.staged = {*extra};
  shop.state.combining_item = stock.weapon;
  return *extra;
}

void CheckGemSwap(const items::InventoryModel& inventory,
                  const WeaponStock& stock, items::ItemHandle extra,
                  bool confirmed) {
  const setup::ItemSelection owner = stock.weapon;
  CHECK(inventory.Parent(stock.gem).value() ==
        (confirmed ? std::nullopt : owner));
  CHECK(inventory.Parent(extra).value() == (confirmed ? owner : std::nullopt));
}

TEST_CASE(
    "Workshop gem re-entry restores drafts but retains confirmed attachments",
    "[menu][menu-setup][workshop][native-inventory]") {
  Workshop shop;
  const auto stock = StockWeapon(shop.host);
  const auto extra = StageReplacementGem(shop, stock);
  SECTION("re-entering cancels a draft") {
    REQUIRE(setup::UpdateGemAttachment(shop.context, 1) == 0);
    CheckGemSwap(shop.host.inventory, stock, extra, false);
  }
  SECTION("a confirmed attachment is not undone on re-entry") {
    shop.state.three_choice.step = 4;
    shop.host.buttons.pressed = setup::pad::kCircle;
    REQUIRE(setup::UpdateGemAttachment(shop.context, 0) == 1);
    REQUIRE(setup::UpdateGemAttachment(shop.context, 1) == 0);
    CheckGemSwap(shop.host.inventory, stock, extra, true);
  }
  CHECK_FALSE(shop.state.gem_attachment.active);
}

struct ShieldCombinationFixture {
  Workshop shop;
  setup::RecipeBook recipes = ShieldBook();
  std::array<items::ItemHandle, 2> ingredients{};

  explicit ShieldCombinationFixture(bool with_gem = false,
                                    bool native = false) {
    if (native) {
      UseNativeMaterials(shop.host);
      recipes = NativeShieldBook();
    }
    shop.host.recipes = &recipes;
    items::ShieldDelivery delivery{.base = workshop_tests::Armor(127, 1, 3)};
    if (native) delivery.base.material = "material.adamant";
    if (with_gem) {
      delivery.base.gem_capacity = 1;
      delivery.gems = {workshop_tests::Gem()};
    }
    const auto first = shop.host.inventory.Deliver(std::move(delivery));
    const auto second = shop.host.inventory.Deliver(items::ShieldDelivery{
        .base = workshop_tests::Armor(128, 1, native ? 6 : 4)});
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(shop.host.inventory.SetEquipped(*first, true).has_value());
    ingredients = {*first, *second};
    shop.state.combination.shield_ids = {*first, *second};
    shop.state.combination.workshop = native ? 4 : 6;
  }

  int Confirm() {
    shop.state.combination.shield_menu.step = 5;
    shop.state.three_choice.step = 4;
    shop.host.buttons.pressed = setup::pad::kCircle;
    return setup::UpdateShieldCombination(shop.context, false);
  }

  void CheckConsumed() const {
    CHECK(shop.host.unequipped_shields == 1);
    CHECK_FALSE(shop.host.inventory.Check(ingredients[0]).has_value());
    CHECK_FALSE(shop.host.inventory.Check(ingredients[1]).has_value());
    CHECK(shop.host.inventory.State().shields.size() == 1);
  }

  void ReplaceSecondIngredient() {
    REQUIRE(shop.host.inventory.Remove(ingredients[1]).has_value());
    const auto replacement = shop.host.inventory.Deliver(
        items::ShieldDelivery{.base = workshop_tests::Armor(128, 1, 4)});
    REQUIRE(replacement.has_value());
    REQUIRE(replacement->slot == ingredients[1].slot);
  }
};

TEST_CASE("A ninth material previews and commits independently of appearance",
          "[menu][menu-setup][workshop][recipes][native-inventory]") {
  ShieldCombinationFixture fixture(true, true);
  auto& shop = fixture.shop;
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK(shop.state.combination.shield.base.material == "material.adamant");
  CHECK(shop.state.combination.shield.base.attributes.strength == 110000);
  CHECK(fixture.Confirm() == 0);
  fixture.CheckConsumed();
  const auto handle =
      workshop_tests::At(shop.host.inventory, items::InventoryTable::kShield,
                         fixture.ingredients[0].slot);
  const auto* result = shop.host.inventory.Shield(handle);
  if (result == nullptr) FAIL("missing combined shield");
  CHECK(result->base.material == "material.adamant");
  CHECK(result->base.attributes.strength == 110000);
}

TEST_CASE("Native material and item recipe directions remain independent",
          "[menu][menu-setup][workshop][recipes][material-catalog]") {
  const auto book = NativeShieldBook();
  const auto catalog = NativeMaterials();
  auto first = workshop_tests::Armor(127, 1, 3);
  const auto second = workshop_tests::Armor(128, 1, 6);
  first.material = "material.adamant";
  auto bonuses = TestBonuses();
  bonuses.emplace("material.adamant", setup::MaterialBonus{70000, -40000, 11});
  const auto forward = Combined(
      setup::BuildCombinedShield(first, second, book, bonuses, *catalog));
  const auto reverse = Combined(
      setup::BuildCombinedShield(second, first, book, bonuses, *catalog));
  CHECK(forward.definition == workshop_tests::Definition(127));
  CHECK(forward.material == "material.adamant");
  CHECK(forward.attributes.strength == 110000);
  CHECK(reverse.definition == workshop_tests::Definition(129));
  CHECK(reverse.material == "material.bronze");
  CHECK(reverse.attributes.strength == 17);
}

TEST_CASE("Unavailable native recipes cannot be confirmed",
          "[menu][menu-setup][workshop][recipes][native-inventory]") {
  ShieldCombinationFixture fixture(true, true);
  auto& shop = fixture.shop;
  shop.host.menu12_bytes.resize(fw::kMenu12Bytes, kTerminator);
  const auto before = shop.host.inventory.State();
  SECTION("missing directed material rule") {
    fixture.recipes.materials.clear();
  }
  SECTION("missing directed item pair") { fixture.recipes.results.clear(); }
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK_FALSE(shop.state.combination.refused);
  CHECK(shop.state.combination.shield.base.definition.empty());
  shop.state.combination.shield_menu.step = 2;
  shop.host.buttons.pressed = setup::pad::kStart;
  CHECK(setup::UpdateShieldCombination(shop.context, false) == 0);
  CHECK(shop.state.combination.shield_menu.step == 2);
  CHECK(shop.host.inventory.State() == before);
}

TEST_CASE("Unavailable native recipes stay cancellable and recover on re-entry",
          "[menu][menu-setup][workshop][recipes][native-inventory]") {
  ShieldCombinationFixture fixture(true, true);
  auto& shop = fixture.shop;
  shop.host.menu12_bytes.resize(fw::kMenu12Bytes, kTerminator);
  const auto before = shop.host.inventory.State();
  SECTION("missing directed material rule") {
    fixture.recipes.materials.clear();
  }
  SECTION("missing directed item pair") { fixture.recipes.results.clear(); }
  setup::PreviewShieldCombination(shop.context, 0);
  shop.state.combination.shield_menu.step = 2;
  shop.host.buttons.pressed = setup::pad::kTriangle;
  CHECK(setup::UpdateShieldCombination(shop.context, false) == -2);
  static_cast<void>(setup::UpdateShieldCombination(shop.context, true));
  CHECK(shop.state.combination.shield_ids ==
        std::array<setup::ItemSelection, 2>{});
  fixture.recipes = NativeShieldBook();
  shop.state.combination.shield_ids = {fixture.ingredients[0],
                                       fixture.ingredients[1]};
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK(shop.state.combination.shield.base.material == "material.adamant");
  CHECK(shop.host.refusals.empty());
  CHECK(shop.host.inventory.State() == before);
}

TEST_CASE("Native recipe refusal retains ingredients gems and equipment owners",
          "[menu][menu-setup][workshop][recipes][native-inventory]") {
  ShieldCombinationFixture fixture(true, true);
  auto& shop = fixture.shop;
  SECTION("overflow") {
    fixture.recipes.armor.at(workshop_tests::Definition(127)).strength =
        INT32_MAX;
  }
  SECTION("unknown material reference") {
    fixture.recipes.materials.at(
        {"material.adamant", 0, "material.silver", 0}) = "material.unknown";
  }
  SECTION("missing native bonus") {
    shop.host.bonuses.erase("material.adamant");
  }
  const auto before = shop.host.inventory.State();
  CHECK(fixture.Confirm() == 0);
  CHECK(shop.state.combination.refused);
  CHECK(shop.host.inventory.State() == before);
  CHECK(shop.host.unequipped_shields == 0);
}

TEST_CASE("Authored native-only material recipes work at every active workshop",
          "[menu][menu-setup][workshop][recipes][material-catalog]") {
  Workshop shop;
  UseNativeMaterials(shop.host);
  auto book = NativeShieldBook();
  book.materials = {
      {{"material.adamant", 0, "material.adamant", 0}, "material.adamant"}};
  shop.host.recipes = &book;
  auto first = workshop_tests::Armor(127, 1);
  auto second = workshop_tests::Armor(128, 1);
  first.material = second.material = "material.adamant";
  const auto one =
      shop.host.inventory.Deliver(items::ShieldDelivery{.base = first});
  const auto two =
      shop.host.inventory.Deliver(items::ShieldDelivery{.base = second});
  if (!one || !two) FAIL("could not deliver native materials");
  shop.state.combination.shield_ids = {*one, *two};
  for (std::size_t workshop = 0; workshop < setup::kWorkshopMaterials.size();
       ++workshop) {
    CAPTURE(workshop);
    shop.state.combination.workshop = static_cast<std::uint8_t>(workshop);
    setup::PreviewShieldCombination(shop.context, 0);
    CHECK(shop.state.combination.shield.base.definition.empty() ==
          (workshop == 0));
  }
  CHECK(shop.host.refusals.empty());
}

TEST_CASE(
    "Original workshop material restrictions still control native previews",
    "[menu][menu-setup][workshop][recipes]") {
  ShieldCombinationFixture fixture;
  auto& shop = fixture.shop;
  shop.state.combination.workshop = 4;
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK(shop.state.combination.shield.base.definition.empty());
  CHECK_FALSE(shop.state.combination.refused);
  shop.state.combination.workshop = 6;
  setup::PreviewShieldCombination(shop.context, 0);
  CHECK(shop.state.combination.shield.base.material == "material.bronze");
}

TEST_CASE("Workshop shield combination commits native output and releases gems",
          "[menu][menu-setup][workshop][native-inventory]") {
  ShieldCombinationFixture fixture(true);
  auto& shop = fixture.shop;
  shop.host.bonuses["material.bronze"].strength = 40000;
  const auto gem =
      workshop_tests::At(shop.host.inventory, items::InventoryTable::kGem, 0);
  CHECK(fixture.Confirm() == 0);
  fixture.CheckConsumed();
  CHECK(shop.host.inventory.Parent(gem).value() == std::nullopt);
  const auto result =
      workshop_tests::At(shop.host.inventory, items::InventoryTable::kShield,
                         fixture.ingredients[0].slot);
  CHECK(shop.host.inventory.Shield(result)->base.attributes.strength == 40000);
  CHECK_FALSE(shop.host.inventory.Shield(result)->equipped);
}

TEST_CASE(
    "Workshop failed combination leaves ingredients and loadouts untouched",
    "[menu][menu-setup][workshop][native-inventory]") {
  ShieldCombinationFixture fixture;
  auto& shop = fixture.shop;
  SECTION("a reused ingredient slot cannot replace the saved selection") {
    fixture.ReplaceSecondIngredient();
  }
  SECTION("checked primary arithmetic rejects int32 overflow") {
    fixture.recipes.armor.at(workshop_tests::Definition(127)).strength = 1;
    shop.host.bonuses["material.bronze"].strength =
        std::numeric_limits<std::int32_t>::max();
  }
  const auto before = shop.host.inventory.State();
  CHECK(fixture.Confirm() == 0);
  CHECK(shop.host.inventory.State() == before);
  CHECK(shop.host.unequipped_shields == 0);
  CHECK(shop.host.inventory.Check(fixture.ingredients[0]).has_value());
  CHECK(shop.state.combination.refused);
}

items::WeaponAssembly StockLiveWeaponParts() {
  auto& inventory = items::LiveInventory();
  const auto blade = inventory.Add(workshop_tests::Blade());
  const auto grip = inventory.Add(workshop_tests::Grip());
  REQUIRE(blade.has_value());
  REQUIRE(grip.has_value());
  return {.blade = *blade, .grip = *grip};
}

items::ItemHandle AssembleLiveFrame(setup::Session& session,
                                    const items::WeaponAssembly& parts) {
  const int result = setup::RunLiveSetup(session, [&](setup::Context& context) {
    CHECK(&context.host.Inventory() == &items::LiveInventory());
    return setup::AssembleWeapon(context, parts.blade, parts.grip, {}) ? 1 : 0;
  });
  REQUIRE(result == 1);
  const auto weapon = session.state.assembly.weapon;
  REQUIRE(weapon.has_value());
  CHECK(items::LiveInventory().Check(parts.blade).has_value());
  return *weapon;
}

TEST_CASE("Live workshop frames share the owner and retire only their draft",
          "[menu][menu-setup][workshop][native-inventory][setup-owner]") {
  workshop_tests::LiveInventory live;
  auto& inventory = items::LiveInventory();
  const auto parts = StockLiveWeaponParts();
  items::ItemHandle draft;
  setup::ItemSelection replacement;
  {
    setup::Session session;
    draft = AssembleLiveFrame(session, parts);
    CHECK(AssembleLiveFrame(session, parts) == draft);
    SECTION("the session releases its own unfinished weapon") {}
    SECTION("a replacement live owner is not altered by old session cleanup") {
      auto changed_owner =
          workshop_tests::Inventory(inventory.Policy(), inventory.State());
      items::ReplaceLiveInventory(std::move(changed_owner));
      replacement = workshop_tests::At(
          items::LiveInventory(), items::InventoryTable::kWeapon, draft.slot);
      CHECK_FALSE(items::LiveInventory().Check(draft).has_value());
    }
  }
  if (replacement) {
    CHECK(items::LiveInventory().Check(*replacement).has_value());
  } else {
    CHECK_FALSE(items::LiveInventory().Check(draft).has_value());
    CHECK(items::LiveInventory().Parent(parts.blade).value() == std::nullopt);
    CHECK(items::LiveInventory().Parent(parts.grip).value() == std::nullopt);
  }
}

TEST_CASE("Workshop grip checks refuse categories outside the tables",
          "[menu][menu-setup]") {
  constexpr std::uint8_t kGripKinds = 5;
  constexpr std::uint8_t kCategoryBits = 32;
  Workshop shop;
  items::BladeItem blade{};
  blade.category = 1;
  items::GripItem grip{};
  grip.category = 1;
  CHECK(setup::IsGripCompatible(shop.context, &blade, &grip));
  CHECK(setup::IsGripCompatible(shop.context, nullptr, &grip));
  CHECK(setup::IsGripCompatible(shop.context, &blade, nullptr));
  grip.category = 2;
  CHECK_FALSE(setup::IsGripCompatible(shop.context, &blade, &grip));
  CHECK(shop.host.refusals.empty());

  grip.category = kGripKinds;
  CHECK_FALSE(setup::IsGripCompatible(shop.context, &blade, &grip));
  grip.category = 1;
  blade.category = kCategoryBits;
  CHECK_FALSE(setup::IsGripCompatible(shop.context, &blade, &grip));
  CHECK(shop.host.refusals ==
        Strings{"grip category 5 outside the 5 kinds",
                "blade category 32 past the category bits"});
}

void CheckItemListRows(const setup::ItemListState& list,
                       std::span<const std::uint8_t> name, std::size_t capacity,
                       std::int32_t row_type) {
  CHECK(list.count == capacity);
  CHECK(list.open);
  CHECK(list.items.back().name[0] == name[0]);
  CHECK(list.items[0].flags == row_type);
  CHECK(list.items[0].description[0] == kTerminator);
}

void CheckInvalidItemLists(Workshop& shop, std::span<const fw::RowText> texts,
                           std::span<const std::int32_t> types) {
  setup::BuildItemList(shop.context, texts.first(2), types.first(1));
  const auto& list = shop.state.item_list;
  CHECK(list.count == 2);
  CHECK(list.items[1].flags == 0);
  CHECK(shop.host.refusals ==
        Strings{"item list with fewer row types than texts"});
  std::vector<fw::RowText> too_many(texts.size() + 1);
  setup::BuildItemList(shop.context, too_many, {});
  CHECK_FALSE(shop.state.item_list.open);
  CHECK(shop.state.item_list.items.empty());
}

TEST_CASE("Hoisted workshop labels survive reuse of the selected list slot",
          "[menu-setup][named-equipment]") {
  Workshop shop;
  auto& host = shop.host;
  host.MenuItem(11).native_text_slot = 12;
  host.RowLabels()[11].scroll_start = 7;
  setup::MoveMenuRow(shop.context, 11, 10);
  host.RowLabels()[11] = {};
  CHECK(host.MenuItem(10).native_text_slot == 11);
  CHECK(host.MenuItem(11).native_text_slot == 0);
  CHECK(host.RowLabels()[10].scroll_start == 7);
}

void OpenNamedList(Workshop& shop) {
  const std::string name = "text.blade.axe";
  const std::string help = "text.help.axe";
  const std::array<std::uint8_t, 3> detail{0xE8, 0x0A, kTerminator};
  std::array<fw::RowText, 8> rows{};
  for (auto& row : rows) {
    row = {.name = {}, .description = detail, .name_id = name, .help_id = help};
  }
  rows.back().name_id = "text.blade.last";
  rows.back().help_id = "";
  rows.back().description = {};
  const std::array<std::int32_t, 8> flags{};
  setup::BuildItemList(shop.context, rows, flags);
}

void CheckPickerHelp(const FakeHost& host) {
  CHECK(host.shown_help == "text.help.axe");
  REQUIRE(host.shown_detail.size() >= 3);
  CHECK(host.shown_detail.at(1) == 0x0A);
}

TEST_CASE("Workshop picker owns part labels and detail text through scrolling",
          "[menu-setup][named-picker]") {
  Workshop shop;
  OpenNamedList(shop);
  auto& list = shop.state.item_list;
  for (int i = 0; i < setup::kItemListVisibleRows; ++i) {
    setup::UpdateItemList(shop.context, 0);
  }
  CheckPickerHelp(shop.host);
  shop.host.buttons.repeat = setup::pad::kDown;
  for (int i = 0; i < 7; ++i) setup::UpdateItemList(shop.context, 0);
  CHECK(list.window + list.selection == 7);
  const auto& labels = shop.host.ItemRows().labels;
  CHECK((!labels.empty() && labels.back().second == "text.blade.last"));
  shop.host.buttons = {.pressed = setup::pad::kCross};
  setup::UpdateItemList(shop.context, 0);
  CHECK(shop.host.shown_help == "");
  CHECK(shop.host.shown_detail.empty());
  CHECK_FALSE(list.open);
  CHECK(list.labels.empty());
}

TEST_CASE("A refused workshop label cancels without selecting a stale part",
          "[menu-setup][named-picker]") {
  Workshop shop;
  OpenNamedList(shop);
  shop.host.ItemRows().refuse_label = true;
  setup::UpdateItemList(shop.context, 0);
  CHECK(setup::GetSelectedItemRow(shop.state) == -2);
  CHECK(shop.state.item_list.labels.empty());
  CHECK_FALSE(shop.host.ItemRows().refusals.empty());
  shop.host.ItemRows().refuse_label = false;
  OpenNamedList(shop);
  CHECK(shop.state.item_list.open);
  CHECK(shop.state.item_list.selection == 0);
}

TEST_CASE("Workshop item lists use native policy capacity and wide windows",
          "[menu][menu-setup]") {
  constexpr std::int32_t kRowType = 0x1000;
  constexpr std::size_t kCapacity = 321;
  const std::array<std::uint8_t, 3> name{0x0A, 0x0B, kTerminator};
  const std::vector<fw::RowText> texts(
      kCapacity, fw::RowText{.name = name, .description = {}});
  const std::vector<std::int32_t> types(kCapacity, kRowType);
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(items::InventoryTable::kGem)] =
      320;
  Workshop shop(policy);
  setup::BuildItemList(shop.context, texts, types);
  CheckItemListRows(shop.state.item_list, name, kCapacity, kRowType);
  shop.state.item_list.step = 17;
  shop.state.item_list.window = 300;
  shop.state.item_list.selection = 4;
  shop.host.buttons.pressed = setup::pad::kCircle;
  setup::UpdateItemList(shop.context, 0);
  CHECK(setup::GetSelectedItemRow(shop.state) == 304);

  CheckInvalidItemLists(shop, texts, types);
}

TEST_CASE("Workshop recipe loading polls the host's read",
          "[menu][menu-setup]") {
  constexpr int kPoll = 0;
  constexpr int kShieldFile = 2;
  Workshop shop;
  CHECK(setup::LoadCombinationRecipes(shop.context, 4) == 0);
  CHECK(setup::LoadCombinationRecipes(shop.context, kShieldFile) == 0);
  CHECK(shop.host.started ==
        std::vector<setup::RecipeKind>{setup::RecipeKind::kShield});
  shop.host.loaded = false;
  CHECK(setup::LoadCombinationRecipes(shop.context, kPoll) == 0);
  shop.host.loaded = true;
  CHECK(setup::LoadCombinationRecipes(shop.context, kPoll) == 1);
  CHECK(shop.host.released == 1);
  // Nothing loading: done at once.
  CHECK(setup::LoadCombinationRecipes(shop.context, kPoll) == 1);

  shop.state.combination.recipes_loading = true;
  shop.host.loaded.reset();
  CHECK(setup::LoadCombinationRecipes(shop.context, kPoll) == 1);
  CHECK(shop.host.refusals ==
        Strings{"recipe book 4 outside 1-3",
                "recipe book loading without a pending load"});
}

TEST_CASE("Workshop weapon reloads refuse a missing Ashley actor",
          "[menu][menu-setup]") {
  constexpr int kWeaponReload = 0;
  Workshop shop;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 0);
  CHECK(shop.host.refusals ==
        Strings{"no Ashley actor to reload the weapon onto"});
}

TEST_CASE("Workshop weapon reload waits on its animation ticket",
          "[menu][menu-setup]") {
  constexpr int kWeaponReload = 0;
  constexpr int kFieldModel = 3;
  constexpr int kMenuModel = 10;
  Workshop shop;
  shop.host.ashley_model = kFieldModel;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 1);
  CHECK(shop.host.queued_model == kMenuModel);
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 1);
  shop.host.asset_outcome = Content::ActorAssetOutcome::kLoaded;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 0);
  CHECK(shop.host.load_step == 0);
  CHECK(shop.host.forgotten_assets.size() == 1);
}

TEST_CASE("Workshop weapon reload runs the asset queue while it waits",
          "[menu][menu-setup]") {
  constexpr int kWeaponReload = 0;
  constexpr int kFieldModel = 3;
  Workshop shop;
  shop.host.ashley_model = kFieldModel;
  shop.host.load_on_pump = true;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 1);
  CHECK(shop.host.pumps == 0);
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 0);
  CHECK(shop.host.pumps == 1);
  CHECK(shop.host.load_step == 0);
  CHECK(shop.host.forgotten_assets.size() == 1);
}

TEST_CASE("Workshop shield reload keeps its original release and pose behavior",
          "[menu][menu-setup]") {
  constexpr int kShieldReload = 1;
  Workshop shop;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kShieldReload) == 0);
  CHECK(shop.host.released_models == std::vector<int>{1});
  CHECK(shop.host.pose_resets == 1);
}

TEST_CASE("Workshop weapon reload refuses a failed animation ticket",
          "[menu][menu-setup]") {
  constexpr int kWeaponReload = 0;
  constexpr int kFieldModel = 3;
  Workshop shop;
  shop.host.ashley_model = kFieldModel;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 1);
  shop.host.asset_outcome = Content::ActorAssetOutcome::kFailed;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 0);
  CHECK(shop.host.load_step == 0);
  CHECK(shop.host.pose_resets == 1);
  CHECK(shop.host.forgotten_assets.size() == 1);
  CHECK(shop.host.refusals ==
        Strings{"Ashley's weapon animation request failed"});
}

TEST_CASE("Workshop weapon reload refuses an unsubmitted animation ticket",
          "[menu][menu-setup]") {
  constexpr int kWeaponReload = 0;
  constexpr int kFieldModel = 3;
  Workshop shop;
  shop.host.ashley_model = kFieldModel;
  shop.host.queue_asset = false;
  CHECK(setup::ReloadAshleyEquipment(shop.context, kWeaponReload) == 0);
  CHECK(shop.host.load_step == 0);
  CHECK(shop.host.pose_resets == 1);
  CHECK(shop.host.refusals ==
        Strings{"Ashley's weapon animation request failed"});
}

void StockCombinationIngredients(items::InventoryModel& inventory) {
  constexpr std::uint8_t kBodyArmor = 2;
  constexpr std::uint8_t kAccessory = 7;
  REQUIRE(inventory.Add(workshop_tests::Blade()).has_value());
  REQUIRE(inventory.Add(workshop_tests::Blade()).has_value());
  REQUIRE(
      inventory
          .Deliver(items::ShieldDelivery{.base = workshop_tests::Armor(127, 1)})
          .has_value());
  REQUIRE(inventory.Add(workshop_tests::Armor(143, kBodyArmor)).has_value());
  REQUIRE(inventory.Add(workshop_tests::Armor(207, kAccessory)).has_value());
}

TEST_CASE("Workshop ingredient counts leave accessories out",
          "[menu][menu-setup]") {
  Workshop shop;
  StockCombinationIngredients(shop.host.inventory);
  CHECK(setup::CountCombinationIngredients(shop.context, 0) == 2);
  CHECK(setup::CountCombinationIngredients(shop.context, 1) == 1);
  CHECK(setup::CountCombinationIngredients(shop.context, 2) == 1);
  CHECK(setup::CountCombinationIngredients(shop.context, 3) == 0);
  CHECK(shop.host.refusals == Strings{"combination category 3 outside 0-2"});
}

// A closed list's SelectedRow, which HighlightedRow then also gives on the
// first page: Rdown cancels (-2), Rup goes back (-3) (Framework.cpp
// kListCancelled, kListBack).
constexpr std::array kClosedLists{-2, -3};
constexpr int kHighlightedRow = 4;

TEST_CASE("Closed workshop top list keeps the information box",
          "[menu][menu-setup]") {
  for (const int closed : kClosedLists) {
    CAPTURE(closed);
    Workshop shop;
    shop.host.highlighted_row = kHighlightedRow;
    std::uint8_t step = 0;
    // The title, the rows, then a frame of the open list.
    for (int frame = 0; frame < 3; ++frame) {
      setup::Update(shop.context, step);
    }
    REQUIRE(shop.host.information_rows == std::vector{kHighlightedRow});
    shop.host.selected_row = closed;
    shop.host.highlighted_row = closed;
    setup::Update(shop.context, step);
    // Cancel returns to the main menu; back leaves through kTopLeave.
    if (closed == kClosedLists[1]) {
      setup::Update(shop.context, step);
    }
    CHECK(step == 0);
    CHECK(shop.host.information_rows == std::vector{kHighlightedRow});
  }
}

TEST_CASE("Closed workshop combination list keeps the information box",
          "[menu][menu-setup]") {
  for (const int closed : kClosedLists) {
    CAPTURE(closed);
    Workshop shop;
    shop.state.combination.category.step = setup::kCategoryChoose;
    shop.host.highlighted_row = kHighlightedRow;
    CHECK(setup::UpdateCombinationCategory(shop.context, false) == 0);
    shop.host.selected_row = closed;
    shop.host.highlighted_row = closed;
    CHECK(setup::UpdateCombinationCategory(shop.context, false) == closed + 1);
    CHECK(shop.host.information_rows == std::vector{kHighlightedRow});
  }
}

// The live workshop over its own data store (none until Open) and its own
// session; the recipe books and state go with it.
class LiveRecipes {
 public:
  LiveRecipes() = default;
  LiveRecipes(const LiveRecipes&) = delete;
  LiveRecipes& operator=(const LiveRecipes&) = delete;
  LiveRecipes(LiveRecipes&&) = delete;
  LiveRecipes& operator=(LiveRecipes&&) = delete;
  ~LiveRecipes() = default;

  int Load(int id) {
    return setup::RunLiveSetup(session_, [id](setup::Context& context) {
      return setup::LoadCombinationRecipes(context, id);
    });
  }

  [[nodiscard]] const setup::RecipeBook* Book() const {
    return session_.recipes.book ? &*session_.recipes.book : nullptr;
  }

 private:
  VS::Content::DataStore::ScopedOverride store_;
  setup::Session session_;
};

constexpr int kRecipePoll = 0;
constexpr int kShieldRecipeBook = 2;

TEST_CASE("Live workshop recipe loads refuse without recipe tables",
          "[menu][menu-setup]") {
  LiveRecipes live;
  VS::test_support::ChannelWarnings warnings{"menu.setup"};
  CHECK(live.Load(kShieldRecipeBook) == 0);
  CHECK(live.Load(kRecipePoll) == 1);
  CHECK(live.Book() == nullptr);
  CHECK(warnings.messages ==
        Strings{"no workshop recipe tables are loaded (run VS.Extract tables "
                "<datadir>)",
                "recipe book loading without a pending load"});
}

// Checks the live recipe book is ShieldTable's.
void CheckLiveShieldBook(const LiveRecipes& live) {
  const setup::RecipeBook* const book = live.Book();
  REQUIRE(book != nullptr);
  CHECK(book->kind == setup::RecipeKind::kShield);
  CHECK(book->materials.size() == 1);
  CHECK(book->materials.at({"material.bronze", 0, "material.iron", 0}) ==
        "material.bronze");
  REQUIRE(book->armor.size() == kShieldPairSide);
  CHECK(book->armor.at("shield-001").gem_slots == kRecordGemSlots);
}

// Converts ShieldTable's recipe files under `root` and opens a data store
// over it.
void OpenShieldRecipes(VS::test_support::WorkshopRecipeRoot& root) {
  root.Table(VS::Content::WorkshopKind::kShield) = ShieldTable();
  root.WriteSources();
  CHECK(root.Convert(false).converted == VS::Content::kWorkshopKindCount);
  const auto opened = VS::Content::DataStore::Open(root.Root());
  INFO(opened.error_or(""));
  REQUIRE(opened.has_value());
}

TEST_CASE("Live workshop recipe loads build the book from the data store",
          "[menu][menu-setup]") {
  VS::test_support::WorkshopRecipeRoot root;
  LiveRecipes live;
  OpenShieldRecipes(root);
  VS::test_support::ChannelWarnings warnings{"menu.setup"};
  CHECK(live.Load(kShieldRecipeBook) == 0);
  // A second load while the first is pending keeps the first.
  CHECK(live.Load(kShieldRecipeBook) == 0);
  CHECK(live.Load(kRecipePoll) == 1);
  CheckLiveShieldBook(live);
  CHECK(warnings.messages ==
        Strings{"recipe book load while the previous load was pending"});
}

TEST_CASE("Live workshop recipe loads over a held book free it first",
          "[menu][menu-setup]") {
  VS::test_support::WorkshopRecipeRoot root;
  LiveRecipes live;
  OpenShieldRecipes(root);
  CHECK(live.Load(kShieldRecipeBook) == 0);
  CHECK(live.Load(kRecipePoll) == 1);
  REQUIRE(live.Book() != nullptr);
  VS::test_support::ChannelWarnings warnings{"menu.setup"};
  CHECK(live.Load(kShieldRecipeBook) == 0);
  CHECK(live.Book() == nullptr);
  CHECK(live.Load(kRecipePoll) == 1);
  CHECK(live.Book() != nullptr);
  CHECK(warnings.messages ==
        Strings{"recipe book load while the previous book was held; freed "
                "it"});
}

TEST_CASE("MENUC.PRG keeps no module symbol entries", "[menu][menu-setup]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(std::ranges::none_of(
      symbols, [](const VS::Content::ModuleSymbol& symbol) {
        return std::string_view(symbol.module) == "MENU/MENUC.PRG";
      }));
}
}  // namespace
