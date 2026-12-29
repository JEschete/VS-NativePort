#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/DiscLayout.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/GazetteTerminalLiveFixture.hpp"
#include "Menu/GazetteTerminalPreviewFixture.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/NativeTextDraw.hpp"
#include "State/Progress.hpp"

namespace {
namespace live = gazette_terminal_live_tests;
namespace shared = gazette_times_live_tests;
namespace score = VS::Menu::Score;
namespace fw = VS::Menu::Framework;
namespace content = VS::Content;

void OpenEnemies(live::PreviewFixture& fixture) {
  fixture.LoadSourceActor();
  fixture.SelectPage(3);
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  REQUIRE(score::LiveBestiaryGeneration() != 0);
  REQUIRE(score::LiveBestiaryEnemies().size() >= 78);
}

int SelectedEnemyRow() {
  const auto rows = score::LiveBestiaryEnemies();
  const auto selected = std::ranges::find_if(
      rows, [](const auto& row) { return row.selected != 0; });
  return selected == rows.end()
             ? -1
             : static_cast<int>(std::distance(rows.begin(), selected));
}

void SettleEnemies(live::PreviewFixture& fixture) {
  for (int tick = 0; tick < 16; ++tick) fixture.TickGazette();
}

// Opens the Encyclopaedia, moves its cursor down three rows and leaves it.
void RememberThirdEnemy(live::PreviewFixture& fixture) {
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, -1);
  OpenEnemies(fixture);
  for (int row = 0; row < 3; ++row) {
    live::Fixture::Input(live::kDown, live::kDown);
    SettleEnemies(fixture);
  }
  REQUIRE(SelectedEnemyRow() == 3);
  live::Fixture::Input(live::kCross);
  fixture.TickGazette();
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kPrepareOverview));
  REQUIRE(VS::Battle::menu9CursorMemory.encyclopaedia_row == 3);
}

int ReopenedEnemyRow(live::PreviewFixture& fixture) {
  fixture.SelectPage(3);
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  SettleEnemies(fixture);
  return SelectedEnemyRow();
}

TEST_CASE(
    "Native bestiary information detaches old text and honors its own "
    "visibility",
    "[bestiary][gazette-terminal-live][information]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  VS::Input::LiveSettings().information = 1;
  fw::InitializeLiveInformationBox();
  const std::array<std::uint8_t, 3> old_text{0x10, 0x11, 0xE7};
  fw::SetLiveInformationMessageText(old_text);
  live::Fixture::UnlockAll();
  score::ScoreScreen().selected_enemy = 0;
  score::ShowLiveEnemyDescription();
  auto box = VS::Menu::ReadLiveTextBox(VS::Menu::kInformationTextBox);
  CHECK(box.text == nullptr);
  CHECK_FALSE(score::LiveBestiaryInformationVisible());
  box.state = static_cast<std::int16_t>(box.open_duration + 1);
  VS::Menu::WriteLiveTextBox(VS::Menu::kInformationTextBox, box);
  score::ScoreScreen().hide_ui = 1;
  CHECK(score::LiveBestiaryInformationVisible());
  VS::Input::LiveSettings().information = 0;
  CHECK_FALSE(score::LiveBestiaryInformationVisible());
  VS::Input::LiveSettings().information = 1;
  fw::DismissLiveInformationBox();
  CHECK_FALSE(score::LiveBestiaryInformationVisible());
}

TEST_CASE(
    "F02805 Live copies unlocked and locked descriptions through the real "
    "information box",
    "[gazette-terminal][gazette-terminal-live][F02805]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  fw::InitializeLiveInformationBox();
  score::ScoreScreen().selected_enemy = 0;
  live::Fixture::UnlockAll();
  score::ShowLiveEnemyDescription();
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.zombie.description");
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, 0);
  score::InitializeLiveEnemyList();
  score::ShowLiveEnemyDescription();
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.locked.description");
  CHECK(fixture.GuardsIntact());
}

void CheckDigit(const VS::Render::DrawPolygon& draw, std::size_t index,
                bool dimmed) {
  namespace r = VS::Render;
  const std::array<int, 3> digits{7, 2, 1};
  const auto x = static_cast<std::int16_t>(44 - static_cast<int>(index) * 5);
  const auto right = static_cast<std::int16_t>(x + 6);
  const auto u = static_cast<std::uint16_t>(digits.at(index) * 6);
  const auto end = static_cast<std::uint16_t>(u + 6);
  const std::uint8_t shade = dimmed ? 32 : 128;
  const auto& texture = draw.material.native_texture;
  if (!texture) FAIL("missing digit sheet");
  CHECK(texture->palette_row == (dimmed ? 15 : 12));
  CHECK(texture->blend ==
        (dimmed ? r::BlendMode::kAdd : r::BlendMode::kAverage));
  CHECK(draw.corners == std::array<r::DrawCorner, 4>{
                            {{x, 26, shade, shade, shade, u, 0},
                             {right, 26, shade, shade, shade, end, 0},
                             {x, 36, shade, shade, shade, u, 10},
                             {right, 36, shade, shade, shade, end, 10}}});
}
void CheckUnlockedRing(std::span<const score::GazetteEnemy> rows) {
  REQUIRE(rows.size() >= 78);
  CHECK(rows[0].unlocked == 1);
  CHECK(rows[0].previous == 77);
  CHECK(rows[0].next == 1);
  CHECK(rows[1].next == 77);
  CHECK(rows[77].next == 0);
}
TEST_CASE("F02817 Live submits three complete digits on the front layer",
          "[gazette-terminal][gazette-terminal-live][F02817]") {
  live::Fixture fixture;
  const bool dimmed = GENERATE(false, true);
  const auto refusals = score::LiveGazetteTerminalRefusals();
  score::DrawLiveEnemyNumber(20, 30, 127, dimmed ? 1 : 0);
  REQUIRE(fixture.UsedWords() == 0);
  const auto digits = fixture.Digits();
  REQUIRE(digits.size() == 3);
  for (std::size_t i = 0; i < digits.size(); ++i) {
    CheckDigit(digits[i].polygon, i, dimmed);
  }
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
}

TEST_CASE(
    "F02818 Live applies native defeat ranges without changing definitions",
    "[gazette-terminal][gazette-terminal-live][F02818]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  REQUIRE(store->CatalogTables() != nullptr);
  const auto definitions = content::LoadBestiary(*store->CatalogTables());
  REQUIRE(definitions);
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, 0);
  VS::State::scoreData.enemy_kill_flags[0] = (1 << 2) | (1 << 6);
  VS::State::scoreData.enemy_kill_flags[4] = 1 << 8;
  score::InitializeLiveEnemyList();
  const auto rows = score::LiveBestiaryEnemies();
  CheckUnlockedRing(rows);
  CHECK(content::LoadBestiary(*store->CatalogTables()) == definitions);
}

TEST_CASE(
    "F02819 Live renders eight real rows digits cursor and copied information",
    "[gazette-terminal][gazette-terminal-live][F02819]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  live::Fixture::UnlockAll();
  fw::InitializeLiveInformationBox();
  const auto refusals = score::LiveGazetteTerminalRefusals();
  score::RenderLiveEnemyList(8);
  CHECK(fixture.UsedWords() == 0);
  CHECK(fixture.Digits().size() == 24);
  CHECK(fixture.Cursor().position == fw::PackXy(48, 48));
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.zombie.description");
  CHECK(score::LiveBestiaryEnemies()[0].selected == 1);
  CHECK(score::LiveBestiaryEnemies()[0].highlight_step == 8);
  CHECK(shared::Fixture::Row(0).state == fw::RowState::kInactive);
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
}

TEST_CASE(
    "F02820 Live viewer emits real font controls identification and panels",
    "[gazette-terminal][gazette-terminal-live][F02820]") {
  live::Fixture fixture;
  fixture.BorrowMon();
  live::Fixture::UnlockAll();
  score::ScoreScreen().selected_enemy = 0;
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  const auto refusals = score::LiveGazetteTerminalRefusals();
  score::RenderLiveEnemyViewer(8, 3);
  CHECK_FALSE(fixture.TextRuns().empty());
  CHECK(shared::Fixture::Row(0).state == fw::RowState::kInactive);
  CHECK(VS::Render::GetLiveProjectionScreenOffset().x == projection.x);
  CHECK(VS::Render::GetLiveProjectionScreenOffset().y == projection.y);
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
  CHECK(fixture.GuardsIntact());
}

void CheckNavigationArrow(const live::Fixture& fixture, int direction) {
  const auto draws = render_tests::ListedItems();
  REQUIRE_FALSE(draws.empty());
  const auto& arrow = draws.back();
  CHECK(arrow.slot == 18);
  CHECK(arrow.polygon.material.raw_texture);
  CHECK_FALSE(arrow.polygon.material.semi_transparent);
  CHECK(arrow.polygon.material.native_texture ==
        fixture.Art().Material(
            VS::Render::InterfaceSheet::kHud,
            direction < 2 ? VS::Render::InterfacePalette::kStatus
                          : VS::Render::InterfacePalette::kStatusAlternate));
  CHECK(arrow.polygon.corners.front().u == (direction % 2) * 16);
  CHECK(arrow.polygon.corners.back().v == 64);
}

TEST_CASE("F02834 Live navigation emits its real arrow and directional font",
          "[gazette-terminal][gazette-terminal-live][F02834]") {
  live::Fixture fixture;
  const auto direction = GENERATE(0, 1, 2, 3);
  score::ScoreScreen().hide_ui = 0;
  score::DrawLiveEnemyNavigation(direction);
  CheckNavigationArrow(fixture, direction);
  CHECK_FALSE(fixture.TextRuns().empty());
  fixture.ResetFrame();
  score::ScoreScreen().hide_ui = 1;
  score::DrawLiveEnemyNavigation(direction);
  CHECK(render_tests::ListedItems().empty());
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "F02820 Live viewer draws a genuinely loaded enemy model and restores "
    "projection",
    "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]["
    "F02820]") {
  live::PreviewFixture fixture;
  fixture.BorrowMon();
  live::Fixture::UnlockAll();
  fixture.LoadEnemy(score::LiveBestiaryEnemies()[0].model_id);
  score::ScoreScreen().selected_enemy = 0;
  const auto projection = VS::Render::GetLiveProjectionScreenOffset();
  score::RenderLiveEnemyViewer(8, 0);
  CHECK(VS::Actors::actorRecords[1] != nullptr);
  CHECK_FALSE(fixture.TextRuns().empty());
  CHECK(VS::Render::GetLiveProjectionScreenOffset().x == projection.x);
  CHECK(VS::Render::GetLiveProjectionScreenOffset().y == projection.y);
  CHECK(fixture.GuardsIntact());
}

void CheckNativePreviewEquipment(
    const content::ActorArchetypeDefinition& archetype) {
  const std::array equipment{archetype.weapon, archetype.shield};
  for (std::size_t index = 0; index < equipment.size(); ++index) {
    if (!equipment[index]) continue;
    const auto weapon =
        content::LiveWeaponModelResource(static_cast<int>(index) + 2);
    if (!weapon) FAIL("preview equipment resource is missing");
    CHECK(weapon->NativeDefinition() == equipment[index]);
  }
}

void CheckNativePreviewResources(const score::EnemyPreviewAssets& assets) {
  const auto body = content::LiveActorModelResource(1);
  if (!body || !assets.archetype) FAIL("preview body resource is missing");
  CHECK(body->NativeDefinition() == assets.archetype->body);
  CHECK(body->NativeTextureDefinition() ==
        (assets.body_texture ? assets.body_texture : assets.archetype->body));
  if (assets.companion) {
    const auto companion = content::LiveActorModelResource(16);
    if (!companion) FAIL("preview companion resource is missing");
    CHECK(companion->NativeDefinition() == assets.companion);
    CHECK(companion->NativeTextureDefinition() ==
          (assets.companion_texture ? assets.companion_texture
                                    : assets.companion));
  } else {
    CheckNativePreviewEquipment(*assets.archetype);
  }
  if (assets.archetype->common_animation) {
    CHECK(content::LiveActorSequenceResources(1).native_common != nullptr);
  }
}

void CheckNativePreviewReleased() {
  CHECK(score::LiveEnemyPreviewState() == score::EnemyPreviewState{});
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(VS::Actors::actorRecords[16] == nullptr);
  CHECK(VS::Actors::weaponModels[2] == nullptr);
  CHECK(VS::Actors::weaponModels[3] == nullptr);
}

void FinishPreviewWithoutDisc(live::PreviewFixture& fixture, int model) {
  int loaded = 1;
  for (std::size_t tick = 0; tick < live::kFrameBudget && loaded == 1; ++tick) {
    loaded = fixture.TickEnemyPreview(model, false);
  }
  REQUIRE(loaded == 0);
}

TEST_CASE("Native live encyclopedia previews bind definitions without disc IO",
          "[gazette-terminal-preview][native-encyclopedia]") {
  const int model = GENERATE(7, 31, 33);
  live::PreviewFixture fixture;
  for (int repeat = 0; repeat < 2; ++repeat) {
    CAPTURE(model, repeat);
    REQUIRE(fixture.TickEnemyPreview(model, false) == 1);
    const auto assets = score::LiveEnemyPreviewState().native_assets;
    if (!assets) FAIL("live preview did not resolve native resources");
    CHECK(score::LiveEnemyPreviewState().model_buffer !=
          content::AssetAddress::kNone);
    FinishPreviewWithoutDisc(fixture, model);
    CheckNativePreviewResources(*assets);
    REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
    CheckNativePreviewReleased();
    CHECK(fixture.GuardsIntact());
  }
}

TEST_CASE(
    "Native live preview refuses a missing store and retries after restore",
    "[gazette-terminal-preview][native-encyclopedia]") {
  live::PreviewFixture fixture;
  {
    const content::DataStore::ScopedOverride unavailable;
    CHECK(fixture.TickEnemyPreview(7, false) == score::kEnemyPreviewFailed);
    CHECK(score::LiveEnemyPreviewState() == score::EnemyPreviewState{});
    CHECK(live::AssetsIdle());
  }
  REQUIRE(fixture.TickEnemyPreview(7, false) == 1);
  CHECK(score::LiveEnemyPreviewState().native_assets);
  REQUIRE(score::CleanupLiveEnemyPreviewOwnedState());
  CHECK(fixture.GuardsIntact());
}

TEST_CASE("F02803 Live prepares the real overview rank and actor preview",
          "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]["
          "F02803]") {
  live::PreviewFixture fixture;
  fixture.LoadSourceActor();
  fixture.SettleOverview();
  CHECK(score::ScoreScreen().menu_state ==
        static_cast<int>(score::GazettePhase::kOverview));
  CHECK(VS::Actors::actorRecords[1] != nullptr);
  CHECK_FALSE(live::Fixture::RankText().empty());
  CHECK(score::LiveBestiaryGeneration() == 0);
  CHECK(fixture.GuardsIntact());
  const auto label = live::Fixture::RankText();
  const content::DataStore::ScopedOverride unavailable;
  CHECK(live::Fixture::RankText() == label);
  VS::Menu::DismissLiveTextBox(0);
  CHECK(VS::Menu::LivePageText() == nullptr);
}

TEST_CASE(
    "F02803 Live opens native bestiary and an actual preview through "
    "controller input",
    "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]["
    "F02803]") {
  live::PreviewFixture fixture;
  std::ranges::fill(VS::State::scoreData.enemy_kill_flags, -1);
  OpenEnemies(fixture);
  live::Fixture::Input(live::kCircle);
  fixture.TickGazette();
  live::Fixture::Input();
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kViewer));
  CHECK(VS::Actors::actorRecords[1] != nullptr);
  CHECK(score::ScoreScreen().selected_enemy == 0);
  CHECK(score::LiveBestiaryDescription() == "text.bestiary.zombie.description");
  live::Fixture::Input(live::kCross);
  fixture.TickGazette();
  live::Fixture::Input();
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  CHECK(score::LiveBestiaryGeneration() != 0);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "F02803 Live cancellation releases the native snapshot and permits real "
    "reentry",
    "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]["
    "F02803]") {
  live::PreviewFixture fixture;
  OpenEnemies(fixture);
  const auto first = score::LiveBestiaryGeneration();
  live::Fixture::Input(live::kCross);
  fixture.TickGazette();
  live::Fixture::Input();
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kPrepareOverview));
  CHECK(score::LiveBestiaryGeneration() == 0);
  CHECK(score::LiveBestiaryEnemies().empty());
  fixture.SelectPage(3);
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kEnemies));
  CHECK(score::LiveBestiaryGeneration() > first);
  CHECK(score::LiveBestiaryEnemies()[0].highlight_step == 0);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE("Completed MENU9 reopens the Encyclopaedia on its remembered row",
          "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]"
          "[gazette-enemy-cursor]") {
  live::PreviewFixture fixture;
  const auto refusals = score::LiveGazetteTerminalRefusals();
  RememberThirdEnemy(fixture);
  {
    menu_overlay_tests::Load loaded(
        10, {content::disc::Locate("MENU/MENU9.PRG").lba,
             content::disc::Locate("MENU/MENU9.PRG").size});
    REQUIRE(loaded.Complete() == 1);
  }
  CHECK(score::ScoreScreen().menu_state == 0);
  CHECK(ReopenedEnemyRow(fixture) == 3);
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE("A cleared Encyclopaedia bookmark reopens the list at the top",
          "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]"
          "[gazette-enemy-cursor]") {
  live::PreviewFixture fixture;
  RememberThirdEnemy(fixture);
  VS::Input::LiveSettings().cursor_memory = 0;
  static_cast<void>(score::CalculateLiveProgress());
  VS::Input::LiveSettings().cursor_memory = 1;
  CHECK(VS::Battle::menu9CursorMemory.encyclopaedia_row == 0);
  CHECK(ReopenedEnemyRow(fixture) == 0);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "F02803 Live draws each dependent Gazette page and returns through real "
    "controls",
    "[gazette-terminal][gazette-terminal-live][gazette-terminal-preview]["
    "F02803]") {
  live::PreviewFixture fixture;
  fixture.LoadSourceActor();
  const int page = GENERATE(0, 1, 2);
  fixture.SelectPage(page);
  const int phase = static_cast<int>(score::GazettePhase::kTitles) + page * 3;
  fixture.AdvanceTo(phase);
  fixture.TickGazette();
  if (page == 2) {
    CHECK_FALSE(fixture.TextRuns().empty());
  } else {
    CHECK(
        std::ranges::any_of(render_tests::ListedItems(), [](const auto& item) {
          return item.slot == 4 && item.polygon.material.gouraud;
        }));
  }
  for (std::size_t tick = 0; tick < live::kFrameBudget && !fixture.FindCursor();
       ++tick) {
    fixture.TickGazette();
  }
  CHECK(fixture.Cursor().size == fw::PackXy(16, 16));
  live::Fixture::Input(live::kCross);
  fixture.TickGazette();
  live::Fixture::Input();
  fixture.AdvanceTo(static_cast<int>(score::GazettePhase::kPrepareOverview));
  CHECK(score::LiveBestiaryGeneration() == 0);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Gazette terminal refuses a second native owner and resets both "
    "publication phases",
    "[gazette-terminal][gazette-terminal-live]") {
  live::Fixture fixture;
  const bool ready = GENERATE(false, true);
  REQUIRE(score::BeginLiveBestiary());
  if (ready) REQUIRE(score::FinishLiveBestiary());
  CHECK_FALSE(score::BeginLiveBestiary());
  fw::EndProgramState(fw::MenuProgram::kMenu9);
  CHECK(score::LiveBestiaryGeneration() == 0);
  CHECK(score::LiveBestiaryDescription().empty());
  REQUIRE(score::BeginLiveBestiary());
  CHECK(score::FinishLiveBestiary());
  CHECK_FALSE(score::FinishLiveBestiary());
}

TEST_CASE(
    "Gazette genuine fixture restores its borrowed source and runtime owners",
    "[gazette-terminal][gazette-terminal-live]") {
  const auto* store = content::DataStore::Get();
  const auto before = live::BytesOf(VS::Battle::menu9CursorMemory);
  const std::vector<std::byte> cursor(before.begin(), before.end());
  {
    live::Fixture fixture;
    fixture.BorrowMon();
    live::Fixture::UnlockAll();
    score::RenderLiveEnemyList(8);
    CHECK(score::LiveBestiaryGeneration() != 0);
  }
  CHECK(content::DataStore::Get() == store);
  CHECK(score::LiveBestiaryGeneration() == 0);
  CHECK(std::ranges::equal(before, cursor));
}

TEST_CASE("F02803 Live loads native bestiary with a full foreign disc queue",
          "[gazette-terminal][gazette-terminal-live][F02803]") {
  live::Fixture fixture;
  std::array<content::DiscQueueSlot*, 32> slots{};
  const content::DiscFile file{content::disc::Locate("SMALL/MON.BIN").lba,
                               2048};
  for (auto& slot : slots) {
    slot = content::AllocateLiveDiscRequest(&file);
    REQUIRE(slot != nullptr);
  }
  const auto bytes = live::BytesOf(content::discRequestSlots);
  const std::vector<std::byte> before(bytes.begin(), bytes.end());
  CHECK(score::BeginLiveBestiary());
  CHECK(score::FinishLiveBestiary());
  CHECK(score::ReleaseLiveGazetteEnemyData());
  CHECK(std::ranges::equal(bytes, before));
  for (auto* slot : slots) content::ReleaseLiveDiscRequest(slot);
  CHECK(fixture.GuardsIntact());
}

void PrepareGazetteScreen(live::PreviewFixture& fixture, std::uint8_t& phase) {
  REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  REQUIRE(phase == 4);
  CHECK(VS::Battle::hudHidden == 0);
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
  for (std::size_t tick = 0; tick < live::kFrameBudget && phase != 6; ++tick) {
    fixture.ResetFrame();
    live::fw::UpdateLiveScreen();
    REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  }
  REQUIRE(phase == 6);
}
void CheckScreenProgress() {
  CHECK(score::ScoreScreen().score == 0);
  CHECK(score::ScoreScreen().character_rank == 15);
  CHECK(VS::Battle::hudHidden == 1);
  CHECK(VS::Battle::hudSlideOffset == 0x200000);
  CHECK(VS::Field::isFieldRenderingEnabled == 0);
}
void DrawActiveGazetteScreen(live::PreviewFixture& fixture,
                             std::uint8_t& phase) {
  for (int tick = 0; tick < 40; ++tick) {
    fixture.ResetFrame();
    live::fw::UpdateLiveScreen();
    REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  }
  REQUIRE(score::ScoreScreen().menu_state == 2);
  CHECK(VS::Menu::Framework::SessionState().main_menu.background_fade_step > 0);
  const auto& backdrop = fw::SessionWorkspace().backdrop;
  REQUIRE(backdrop);
  CHECK(std::ranges::any_of(render_tests::ListedItems(), [&](const auto& item) {
    const auto& material = item.polygon.material.native_texture;
    return material && material->texture == backdrop;
  }));
}
void RequestScreenExit(live::PreviewFixture& fixture, std::uint8_t& phase) {
  live::Fixture::Input(live::kTriangle);
  fixture.ResetFrame();
  live::fw::UpdateLiveScreen();
  REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  live::Fixture::Input();
  for (std::size_t tick = 0; tick < live::kFrameBudget && phase != 7; ++tick) {
    fixture.ResetFrame();
    live::fw::UpdateLiveScreen();
    REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  }
  REQUIRE(phase == 7);
}
void CheckScreenRestoredField() {
  CHECK(VS::Actors::actorRecords[1] == nullptr);
  CHECK(VS::Battle::hudHidden == 0);
  CHECK(VS::Battle::hudSlideOffset == 0);
  CHECK(VS::Field::isFieldRenderingEnabled == 1);
}
void BeginScreenFade(std::uint8_t& phase) {
  REQUIRE(score::UpdateLiveGazetteScreen(&phase) == 0);
  REQUIRE(phase == 8);
  const int initial_fade =
      VS::Menu::Framework::SessionState().main_menu.background_fade_step;
  REQUIRE(initial_fade > 0);
}
void FinishScreenFade(live::PreviewFixture& fixture, std::uint8_t& phase) {
  int result = 0;
  for (std::size_t tick = 0; tick < live::kFrameBudget && result == 0; ++tick) {
    fixture.ResetFrame();
    live::fw::UpdateLiveScreen();
    result = score::UpdateLiveGazetteScreen(&phase);
  }
  CHECK(result == 1);
  CHECK(phase == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.background_fade_step ==
        0);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == 9);
  CHECK(VS::Menu::Framework::SessionState().main_menu.hide_menu == 0);
}
TEST_CASE(
    "F04156 Live calculates progress and leaves through real fade and "
    "controller services",
    "[gazette-terminal][gazette-terminal-live][gazette-terminal-screen]["
    "F04156]") {
  live::PreviewFixture fixture;
  fixture.LoadSourceActor();
  VS::Field::isFieldRenderingEnabled = 1;
  VS::Battle::hudHidden = 0;
  std::uint8_t phase = 3;
  const auto refusals = score::LiveGazetteTerminalRefusals();
  PrepareGazetteScreen(fixture, phase);
  CheckScreenProgress();
  DrawActiveGazetteScreen(fixture, phase);
  RequestScreenExit(fixture, phase);
  CheckScreenRestoredField();
  BeginScreenFade(phase);
  FinishScreenFade(fixture, phase);
  CHECK(score::LiveGazetteTerminalRefusals() == refusals);
  CHECK(fixture.GuardsIntact());
}
}  // namespace
