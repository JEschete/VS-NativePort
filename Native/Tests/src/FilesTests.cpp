#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/CdDriveLive.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/FileFonts.hpp"
#include "Content/JsonText.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SystemImages.hpp"
#include "Extract/FileFontConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Input/Settings.hpp"
#include "Items/ContainerTestModels.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Files.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Render/TextureInstance.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace files = VS::Menu::Files;
namespace framework = VS::Menu::Framework;
using framework::PackXy;
using VS::Menu::MenuSound;
using VS::Save::MemoryCard::IntroSnapshotResult;

constexpr std::uint32_t kCircle = 0x20;
constexpr std::uint32_t kCross = 0x40;
constexpr std::uint32_t kDown = 0x4000;
// The former file-screen constant is a test oracle only. Live screens load
// independent tables even when the two imports have identical advances.
constexpr auto kOriginalGlyphWidths = std::to_array<std::uint16_t>({
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  12, 6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  12, 6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 8,
    5,  7,  8,  7,  7,  7,  6,  6,  6,  7,  7,  7,  9,  7,  7,  7,  7,  6,  7,
    7,  6,  8,  7,  8,  8,  9,  8,  8,  4,  7,  5,  7,  7,  6,  8,  7,  7,  7,
    6,  8,  6,  8,  8,  7,  6,  7,  6,  8,  8,  7,  7,  8,  7,  5,  6,  7,  6,
    7,  7,  7,  8,  12, 7,  7,  7,  7,  7,  7,  7,  7,  7,  6,  6,  6,  6,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  12, 7,  7,  7,  7,  7,  8,  8,  8,  8,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  12, 12, 12, 12, 12, 12, 12, 12,
    12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
    6,  12, 12, 12, 12, 12, 12, 8,  12, 6,  5,  4,  12, 12, 12, 12, 4,  6,  6,
    12, 12, 6,  6,  3,  3,  3,  4,  6,  12, 6,  6,  6,  12, 5,  6,  12, 12, 12,
    12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12,
});
static_assert(kOriginalGlyphWidths.size() == files::kGlyphCount);

class FakeTarget final : public files::TextTarget {
 public:
  std::span<const std::uint16_t> widths{kOriginalGlyphWidths};
  std::span<const std::uint16_t> GlyphAdvances() const override {
    return widths;
  }
  std::vector<files::FileSprite> sprites;
  std::vector<VS::Render::DrawPolygon> draws;
  void Submit(const VS::Render::DrawPolygon& draw) override {
    draws.push_back(draw);
  }
  void Sprite(const files::FileSprite& sprite) override {
    sprites.push_back(sprite);
  }
};

// Both screens use the same recording host and scripted card readiness.
template <typename Base>
class FakeCard : public Base {
 public:
  std::vector<files::FileSprite> sprites;
  std::vector<VS::Render::DrawPolygon> draws;
  std::vector<std::string> refusals;
  VS::Content::CardMessages messages{};
  std::vector<std::optional<std::uint16_t>> card_messages;
  std::deque<int> events;
  std::vector<int> started_ports;
  std::vector<int> scanned_ports;
  int found_slot = 0;
  framework::Buttons buttons{};

  void Submit(const VS::Render::DrawPolygon& draw) override {
    draws.push_back(draw);
  }
  void Sprite(const files::FileSprite& sprite) override {
    sprites.push_back(sprite);
  }
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  std::span<const VS::Content::CardMessage> Messages() override {
    return messages;
  }
  void SetCardMessage(std::optional<std::uint16_t> entry) override {
    card_messages.push_back(entry);
  }
  int AdvanceCardReadiness(int port) override {
    if (port != 0) {
      started_ports.push_back(port);
      return 0;
    }
    if (events.empty()) {
      return 0;
    }
    const int event = events.front();
    events.pop_front();
    return event;
  }
  int ScanSaveDirectory(int port) override {
    scanned_ports.push_back(port);
    return 0;
  }
  int FindMatchingSaveSlot() override { return found_slot; }
  framework::Buttons Input() override { return buttons; }
};

class FakeHost final : public FakeCard<files::Host> {
 public:
  std::span<const std::uint16_t> GlyphAdvances() const override {
    return kOriginalGlyphWidths;
  }
  std::vector<VS::Render::DrawPolygon> overlay;
  std::array<framework::MenuRow, framework::kNoRow> rows{};
  VS::Input::Settings settings{};
  std::vector<std::uint16_t> info_messages;
  std::int32_t cursor = -1;
  std::int32_t progress = -1;
  std::uint16_t transfer_target = 0;

  void GameOverOverlay(
      std::span<const VS::Render::DrawPolygon> draws) override {
    overlay.assign(draws.begin(), draws.end());
  }
  std::optional<VS::Content::NativeImage> game_over;
  bool reset_to_title = false;
  void DrawFileOverlay() override {}
  void DrawCompactText(std::string_view, std::uint32_t) override {}
  std::uint32_t InterfaceRandomBits() override { return 0; }
  void SetDisplayMask(bool) override {}
  void ClearScreen() override {}
  std::vector<std::string> choices;
  std::string_view missing_choice;
  bool CardMessageIs(std::uint16_t) override { return false; }
  const VS::Content::CardMessage* CardMessage() override { return nullptr; }
  std::int32_t CursorPosition() override { return cursor; }
  void SetCursorPosition(std::int32_t position) override { cursor = position; }
  std::uint8_t DataNotSaved() override { return 0; }
  void SetDataNotSaved(std::uint8_t) override {}
  std::int32_t ProgressCounter() override { return progress; }
  void SetProgressCounter(std::int32_t counter) override { progress = counter; }
  files::TransferProgress Transfer() override { return {}; }
  void SetTransferTarget(std::uint16_t target) override {
    transfer_target = target;
  }
  files::SlotSummary Summary(int) override { return {}; }
  void ZeroSummary(int) override {}
  void SetSummaryStatus(int, std::uint32_t) override {}
  void LoadWrittenSummary(int) override {}
  void ClearCardDirectory() override {}
  int NewestSaveSlot() override { return 0; }
  int CreateSaveFile(int, int) override { return 0; }
  int FormatCard(int) override { return 0; }
  int WriteSaveStep(int) override { return 0; }
  int ReadSaveStep(int) override { return 0; }
  int ValidateAndApplyLoadedSave(int) override { return 0; }
  void PackageGameSave(int) override {}
  void StashSaveImage() override {}
  void RestoreSaveImage() override {}
  VS::Input::Settings& Settings() override { return settings; }
  void ClearDoorEntered() override {}
  std::uint32_t PlayTime() override { return 0; }
  void SetPlayTime(std::uint32_t) override {}
  void PlaySound(MenuSound) override {}
  void PlaySoundEffect(int) override {}
  framework::MenuRow* SetContainerChoice(
      const framework::RowPlacement& placement, std::string_view id) override {
    if (id == missing_choice) return nullptr;
    choices.emplace_back(id);
    return &rows.at(static_cast<std::size_t>(placement.row));
  }
  framework::MenuRow& MenuItem(int row) override {
    return rows.at(static_cast<std::size_t>(row));
  }
  bool RowsIdle() override { return true; }
  void ClearMenuExcept(int) override {}
  int DrawMainMenuCursor(int step, int) override { return step; }
  void CreateMenuRows(std::span<const framework::RowText>, std::span<int>,
                      int) override {}
  int SelectedRow() override { return 0; }
  int HighlightedRow() override { return 0; }
  void ClearCommandLabel() override {}
  void DismissInformationBox() override {}
  void SetBackgroundFade(int) override {}
  int BackgroundFadeStep() override { return 0; }
  void InitInformationBox(framework::InformationHeader) override {}
  void SetInformationBoxState(int) override {}
  void SetInformationMessage(std::uint16_t offset) override {
    info_messages.push_back(offset);
  }
  int CurrentSavePointId() override { return 0; }
  int SaveLocationId() override { return 0; }
  void SetSaveLocationId(int) override {}
  files::GameFlags flags{};
  int battles = 0;
  int difficulty_sets = 0;
  std::vector<int> checkpoint_steps;
  bool scripted_checkpoint = false;
  files::GameFlags Flags() override { return flags; }
  void SetGameOver(bool) override {}
  void SetDifficulty(std::uint8_t) override { ++difficulty_sets; }
  std::uint8_t CursorMemory() override { return 0; }
  void SetCursorMemory(std::uint8_t) override {}
  VS::Input::SoundOutput CurrentSoundOutput() override {
    return VS::Input::SoundOutput::kStereo;
  }
  int UpdateDataSaveMenu(int) override { return 0; }
  int UpdateDataLoadMenu(int) override { return 0; }
  int StepMenuResources(int) override { return 0; }
  void ReleaseMenuResources() override {}
  void EnterBattle() override { ++battles; }
  void ResetToTitle() override { reset_to_title = true; }
  void SetFieldRendering(bool) override {}
  void FreeMusicSlot(int) override {}
  void FadeMusicSlotVolume(int, int, int) override {}
  void SetSoundOutput(VS::Input::SoundOutput) override {}
  IntroSnapshotResult LoadIntroSnapshotStep(int action) override {
    checkpoint_steps.push_back(action);
    if (scripted_checkpoint) {
      return action == 0 ? IntroSnapshotResult::kApplied
                         : IntroSnapshotResult::kPending;
    }
    return VS::Save::MemoryCard::LoadLiveIntroSnapshotStep(action);
  }
  void SetCurrentMenu(int) override {}
  std::expected<VS::Content::NativeImage, std::string> LoadGameOverImage()
      override {
    if (!game_over) return std::unexpected("missing choice image");
    return *game_over;
  }
};

class FakeTitleHost final : public FakeCard<files::TitleHost> {
 public:
  struct ElementInit {
    int id = 0;
    std::uint32_t position = 0;
    std::uint32_t size = 0;
    std::uint16_t entry = 0;
  };

  std::uint8_t frame_buffer = 7;
  std::vector<std::uint8_t> buffers;
  std::vector<ElementInit> inits;
  std::vector<std::pair<int, std::int16_t>> animations;
  std::vector<std::pair<int, bool>> selections;
  bool animations_complete = true;
  std::int32_t cursor = -1;
  std::vector<MenuSound> sounds;

  std::uint8_t FrameBuffer() override { return frame_buffer; }
  void SetFrameBuffer(std::uint8_t buffer) override { frame_buffer = buffer; }
  void BeginDisplay() override { buffers = {frame_buffer}; }
  void SwapDisplay() override { buffers.push_back(frame_buffer); }
  void InitializeElement(int id, std::uint32_t position, std::uint32_t size,
                         std::uint16_t entry) override {
    inits.push_back({id, position, size, entry});
  }
  void AnimateElement(int id, files::ElementState state,
                      std::int16_t target) override {
    CHECK(state == files::ElementState::kAnimateX);
    animations.emplace_back(id, target);
  }
  void SetElementSelected(int id, bool selected) override {
    selections.emplace_back(id, selected);
  }
  bool AnimationsComplete() override { return animations_complete; }
  void SetCursorPosition(std::int32_t position) override { cursor = position; }
  void PlaySound(MenuSound sound) override { sounds.push_back(sound); }
  void PlaySoundEffect(int /*effect*/) override {}
};

struct FilesFixture {
  files::State state{};
  FakeHost host;
  files::Context ctx{.state = state, .host = host};

  void AdvanceGameOver(files::GameOverScreen& screen, int ticks) {
    for (int tick = 0; tick < ticks; ++tick) {
      files::UpdateGameOver(ctx, screen);
    }
  }
};

VS::Content::NativeImage ChoiceImage() {
  VS::Content::NativeImage image;
  image.depth = VS::Content::ImageDepth::kIndexed4;
  image.width = 96;
  image.height = 128;
  image.indices.resize(std::size_t{image.width} * image.height, 1);
  image.indices[1] = 2;
  for (const std::uint16_t color :
       std::array<std::uint16_t, 4>{0x8001, 0x8020, 0x8400, 0xFFFF}) {
    image.palettes.emplace_back(files::kClutColors, color).front() = 0;
  }
  return image;
}

struct TitleFixture {
  files::State state{};
  FakeTitleHost host;
  files::TitleContext ctx{.state = state, .host = host};

  // Steps the save search until it settles.
  int Search() {
    files::FindCurrentSaveStep(ctx, true);
    int result = 0;
    for (int frame = 0; frame < 16 && result == 0; ++frame) {
      result = files::FindCurrentSaveStep(ctx, false);
    }
    return result;
  }

  // Slides both reminder options in and waits for them.
  void OpenReminder() {
    files::UpdateClearSaveReminder(ctx, true);
    for (int frame = 0; frame < 3; ++frame) {
      files::UpdateClearSaveReminder(ctx, false);
    }
  }

  int Press(std::uint32_t pressed, std::uint32_t repeat = 0) {
    host.buttons = {.pressed = pressed, .repeat = repeat};
    return files::UpdateClearSaveReminder(ctx, false);
  }
};
}  // namespace

TEST_CASE("Game Over binds the native indices and all four palette rows",
          "[game-over][menu-images]") {
  FilesFixture fixture;
  files::GameOverScreen screen;
  fixture.host.game_over = ChoiceImage();
  REQUIRE(files::LoadGameOverAssetsStep(fixture.ctx, screen, true) == 0);
  REQUIRE(files::LoadGameOverAssetsStep(fixture.ctx, screen, false) == 0);
  CHECK(screen.pending_image.has_value());
  CHECK_FALSE(screen.artwork);
  REQUIRE(files::LoadGameOverAssetsStep(fixture.ctx, screen, false) == 0);
  if (!screen.artwork) FAIL("Game Over artwork missing");
  const auto source = ChoiceImage();
  CHECK(screen.artwork->Image().indices == source.indices);
  CHECK(screen.artwork->Image().palettes == source.palettes);
  CHECK(files::LoadGameOverAssetsStep(fixture.ctx, screen, true) == 0);
  CHECK_FALSE(screen.artwork);
}

namespace {
void CheckChoices(const FilesFixture& fixture,
                  const files::GameOverScreen& screen) {
  const auto& overlays = fixture.host.overlay;
  REQUIRE(overlays.size() == 4);
  constexpr std::array kRows{0U, 1U, 2U, 2U};
  for (std::size_t index = 0; index < overlays.size(); ++index) {
    const auto& draw = overlays.at(index);
    const auto& material = draw.material.native_texture;
    if (!material) FAIL("Missing choice artwork");
    CHECK(material->texture == screen.artwork);
    CHECK(material->palette_row == kRows.at(index));
    CHECK(draw.material.semi_transparent == (index >= 2));
    CHECK(draw.corners[0].v == index * 32);
    CHECK(draw.corners[3].u == 96);
    CHECK(draw.corners[0].y == 128 + (index % 2) * 32);
  }
}
}  // namespace

TEST_CASE("Game Over glow survives image release and follows the selected row",
          "[game-over][menu-images]") {
  FilesFixture fixture;
  files::GameOverScreen screen;
  fixture.host.game_over = ChoiceImage();
  fixture.AdvanceGameOver(screen, 4);
  CHECK_FALSE(screen.pending_image);
  CheckChoices(fixture, screen);
  fixture.host.game_over.reset();
  const auto& clut = screen.artwork->Image().palettes;
  CHECK(clut.at(0).at(1) == 0x8001);
  CHECK(clut.at(1).at(1) == 0x8020);
  fixture.AdvanceGameOver(screen, 20);
  CHECK(clut.at(0).at(1) == 0xFFFF);
  CHECK(clut.at(1).at(1) == 0x8020);
  fixture.host.buttons.pressed = kDown;
  files::UpdateGameOver(fixture.ctx, screen);
  fixture.host.buttons.pressed = 0;
  fixture.AdvanceGameOver(screen, 16);
  CHECK(clut.at(0).at(1) == 0x8001);
  CHECK(clut.at(1).at(1) == 0xFFFF);
  CHECK(fixture.host.refusals.empty());
}

TEST_CASE("Invalid Game Over art returns to title without publishing a texture",
          "[game-over][menu-images]") {
  FilesFixture fixture;
  files::GameOverScreen screen;
  SECTION("missing") {}
  SECTION("short glow palette") {
    fixture.host.game_over = ChoiceImage();
    fixture.host.game_over->palettes.back().pop_back();
  }
  for (int tick = 0; tick < 4 && !fixture.host.reset_to_title; ++tick) {
    files::UpdateGameOver(fixture.ctx, screen);
  }
  CHECK(fixture.host.reset_to_title);
  CHECK(fixture.host.refusals.size() == 1);
  CHECK_FALSE(screen.artwork);
  CHECK(fixture.host.overlay.empty());
  CHECK_FALSE(screen.pending_image);
}

namespace {
void ChooseIntro(FilesFixture& fixture, files::GameOverScreen& screen) {
  fixture.host.flags.intro_state = 1;
  fixture.host.game_over = ChoiceImage();
  fixture.AdvanceGameOver(screen, 24);
  fixture.host.buttons.pressed = kCircle;
  fixture.AdvanceGameOver(screen, 1);
  fixture.host.buttons.pressed = 0;
  fixture.AdvanceGameOver(screen, 16);
}

void CheckRejectedPoll(const FakeHost& host) {
  CHECK(host.checkpoint_steps == std::vector<int>{1, 0});
  CHECK(host.refusals.size() == 1);
  CHECK(host.battles == 0);
  CHECK(host.settings.cursor_memory == 1);
  CHECK(host.reset_to_title);
}
}  // namespace

TEST_CASE("Game Over cannot enter battle after checkpoint queue refusal",
          "[game-over][intro-restart]") {
  VS::Content::InitializeLiveDiscQueue();
  for (auto& slot : VS::Content::discRequestSlots) {
    REQUIRE(VS::Content::AllocateLiveDiscRequest({.bytes = 1}) == &slot);
  }
  FilesFixture fixture;
  files::GameOverScreen screen;
  ChooseIntro(fixture, screen);
  fixture.AdvanceGameOver(screen, 2);
  CHECK(fixture.host.checkpoint_steps == std::vector<int>{1});
  CHECK(fixture.host.refusals.size() == 1);
  CHECK(fixture.host.battles == 0);
  CHECK(fixture.host.difficulty_sets == 0);
  CHECK(fixture.host.reset_to_title);
  for (auto& slot : VS::Content::discRequestSlots) {
    CHECK(slot.state == VS::Content::DiscRequestState::kAllocated);
    VS::Content::ReleaseLiveDiscRequest(&slot);
  }
}

TEST_CASE(
    "Game Over exits a failed live checkpoint poll without restoring settings",
    "[game-over][intro-restart]") {
  namespace content = VS::Content;
  content::InitializeLiveDiscQueue();
  FilesFixture fixture;
  files::GameOverScreen screen;
  ChooseIntro(fixture, screen);
  auto& slot = content::discRequestSlots.front();
  REQUIRE(slot.state == content::DiscRequestState::kEnqueued);
  fixture.host.settings.cursor_memory = 1;
  SECTION("Deferred error") {
    slot.file.lba = -1;
    content::UpdateLiveDiscQueue();
    REQUIRE(slot.state == content::DiscRequestState::kError);
  }
  SECTION("Malformed image") {
    --content::discRequestCounts.waiting;
    slot.state = content::DiscRequestState::kLoaded;
  }
  fixture.AdvanceGameOver(screen, 3);
  CheckRejectedPoll(fixture.host);
  CHECK(content::LiveDiscRequestGeneration(&slot) == 0);
}

TEST_CASE("Game Over restores settings and enters battle once only on applied",
          "[game-over][intro-restart]") {
  FilesFixture fixture;
  files::GameOverScreen screen;
  fixture.host.scripted_checkpoint = true;
  fixture.host.settings.cursor_memory = 1;
  ChooseIntro(fixture, screen);
  CHECK(fixture.host.battles == 0);
  fixture.host.settings.cursor_memory = 0;
  fixture.AdvanceGameOver(screen, 3);
  CHECK(fixture.host.checkpoint_steps == std::vector<int>{1, 0});
  CHECK(fixture.host.battles == 1);
  CHECK(fixture.host.settings.cursor_memory == 1);
  CHECK(fixture.host.difficulty_sets == 1);
  CHECK_FALSE(fixture.host.reset_to_title);
}

TEST_CASE("Files digit counts follow the original", "[menu-files][menu]") {
  CHECK(files::DecimalDigitCount(0) == 1);
  CHECK(files::DecimalDigitCount(9) == 1);
  CHECK(files::DecimalDigitCount(10) == 2);
  CHECK(files::DecimalDigitCount(999) == 3);
  CHECK(files::DecimalDigitCount(1000) == 4);
  CHECK(files::DecimalDigitCount(-15) == 2);
}

TEST_CASE(
    "Storage choices use independent labels and refuse an incomplete prompt",
    "[storage-text][menu-files]") {
  FilesFixture fixture;
  auto& host = fixture.host;
  REQUIRE(files::UpdateContainerConfirmation(fixture.ctx, 5) == 0);
  REQUIRE(files::UpdateContainerConfirmation(fixture.ctx, 0) == 0);
  CHECK(host.choices == std::vector<std::string>{"text.storage.choice.yes",
                                                 "text.storage.choice.no"});
  host.missing_choice = "text.storage.choice.no";
  REQUIRE(files::UpdateContainerConfirmation(fixture.ctx, 1) == 0);
  REQUIRE(files::UpdateContainerConfirmation(fixture.ctx, 0) == 0);
  host.buttons.pressed = kCircle;
  CHECK(files::UpdateContainerConfirmation(fixture.ctx, 0) == -1);
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Files container sections follow the original",
          "[menu-files][menu]") {
  CHECK(files::ContainerIndexSection(-1) == 0);
  CHECK(files::ContainerIndexSection(0) == 0);
  CHECK(files::ContainerIndexSection(1) == 32);
  CHECK(files::ContainerIndexSection(3) == 160);
  CHECK(files::ContainerIndexSection(6) == 448);
  CHECK(files::ContainerIndexSection(7) == 704);
  CHECK(files::ContainerIndexSection(8) == 706);
  CHECK(files::ContainerIndexSection(100) == 706);
}

TEST_CASE("Files element colours blend the box gradients",
          "[menu-files][menu]") {
  CHECK(files::ElementBackgroundColor(0, 0) == 0x6B4100U);
  CHECK(files::ElementBackgroundColor(8, 0) == 0x330500U);
  CHECK(files::ElementBackgroundColor(4, 0) == 0x4F2300U);
  CHECK(files::ElementBackgroundColor(0, 8) == 0x6C8219U);
  CHECK(files::ElementBackgroundColor(8, 16) == 0x200808U);
  CHECK(files::ElementBackgroundColor(0, 24) == 0x203840U);
  CHECK_FALSE(files::ElementBackgroundColor(0, 9).has_value());
  CHECK_FALSE(files::ElementBackgroundColor(0, 32).has_value());
}

TEST_CASE("Files game-over text clut blends between two palettes",
          "[menu-files][menu]") {
  std::array<std::uint16_t, files::kClutColors> from{};
  std::array<std::uint16_t, files::kClutColors> to{};
  from.fill(0x0000);
  to.fill(0x7FFF);
  from[0] = 0x1234;
  std::array<std::uint16_t, files::kClutColors> clut{};
  files::BlendGameOverTextClut(clut, 0, from, to);
  CHECK(clut[0] == 0);
  CHECK(clut[1] == 0x8000);
  files::BlendGameOverTextClut(clut, 16, from, to);
  CHECK(clut[0] == 0);
  CHECK(clut[15] == 0xFFFF);
  files::BlendGameOverTextClut(clut, 8, from, to);
  CHECK(clut[1] == (0x8000 | 0xF | (0xF << 5) | (0xF << 10)));
  from[2] = 0x001F;
  to[2] = 0x0000;
  files::BlendGameOverTextClut(clut, 8, from, to);
  // 31 * 16 - 31 * 8 = 248 keeps only 0xF0 after the channel mask.
  CHECK((clut[2] & 0x1F) == 0xF);
}

TEST_CASE("Files glyphs advance by their widths and skip spacing pages",
          "[menu-files][menu]") {
  FakeTarget target;
  CHECK(files::DrawGlyph(target, 0x0E05, 10, 20, 0) == 15);
  CHECK(files::DrawGlyph(target, 377, 10, 20, 0) == 10);
  CHECK(files::DrawGlyph(target, 0x8F, 10, 20, 0) == 16);
  CHECK(target.sprites.empty());
  CHECK(files::DrawGlyph(target, 1, 10, 20, 0) == 16);
  CHECK(files::DrawGlyph(target, 62, 10, 20, 1) == 22);
  REQUIRE(target.sprites.size() == 2);
  CHECK(target.sprites[1] ==
        files::FileSprite{
            files::FileSheet::kGlyphs, {10, 20, 12, 12}, 240, 24, 25});
}

TEST_CASE("Files glyph widths cover the whole original sheet",
          "[menu-files][menu]") {
  FakeTarget target;
  int x = 0;
  for (std::uint32_t glyph = 0; glyph < files::kGlyphCount; ++glyph) {
    x = files::DrawGlyph(target, glyph, x, 0, 0);
  }
  // _printCharacter's 377 widths sum to 2830; only the space draws nothing.
  CHECK(x == 2830);
  CHECK(target.sprites.size() == files::kGlyphCount - 1);
  CHECK(files::DrawGlyph(target, 173, 0, 0, 0) == 6);
  CHECK(files::DrawGlyph(target, 174, 0, 0, 0) == 12);
  CHECK(files::DrawGlyph(target, 189, 0, 0, 0) == 8);
  CHECK(files::DrawGlyph(target, 376, 0, 0, 0) == 12);
}

TEST_CASE("File glyphs use the current screen advance before drawing",
          "[menu-files][file-fonts]") {
  FakeTarget target;
  const std::array<std::uint16_t, 2> widths{6, 300};
  target.widths = widths;
  CHECK(files::DrawGlyph(target, 1, 10, 20, 0) == 310);
  REQUIRE(target.sprites.size() == 1);
  target.widths = {};
  CHECK(files::DrawGlyph(target, 1, 10, 20, 0) == 10);
  CHECK(target.sprites.size() == 1);
}

namespace {
using VS::test_support::ReadTestFile;
using VS::test_support::ScratchDataRoot;
namespace content = VS::Content;
namespace extract = VS::Extract;

void FileFontInputs(const ScratchDataRoot& data) {
  const auto disc = std::filesystem::path("Native") / "data" / "disc";
  if (!std::filesystem::exists(disc / content::kTitleImageSource)) {
    SKIP("No extracted file fonts");
  }
  std::string entries = "lba\tsize\tform\tpath\n";
  std::size_t sector = 100;
  for (const auto path :
       {content::kTitleFileFont.source, content::kDataFileFont.source,
        content::kSystemArtSource, content::kLoadingArtSource}) {
    const auto bytes = ReadTestFile(disc / path);
    data.Write(std::format("disc/{}", path), bytes);
    entries += std::format("{}\t{}\traw\t{}\n", sector, bytes.size(), path);
    sector += (bytes.size() + 2047) / 2048;
  }
  data.Write(content::DataStore::ManifestName, entries);
  const auto images = extract::ConvertDiscImages(data.Root(), false);
  if (!images) FAIL(images.error());
}

content::VariableFontAdvances ReadFileFont(
    const ScratchDataRoot& data, const content::FontMetricsSpec& spec) {
  const auto manifest = content::LoadConversionManifest(data.Root());
  if (!manifest || !*manifest) FAIL("missing file-font manifest");
  auto font = content::LoadVariableFont(data.Root(), **manifest, spec);
  if (!font) FAIL(font.error());
  return *font;
}

void CheckFileWords(const ScratchDataRoot& data,
                    const content::FontMetricsSpec& spec, std::size_t offset) {
  const auto font = ReadFileFont(data, spec);
  CHECK(std::ranges::equal(std::span(font).first(content::kFileFontSlots),
                           kOriginalGlyphWidths));
  const auto words = extract::EncodeFileMetrics(font);
  if (!words) FAIL(words.error());
  const auto source = ReadTestFile(data.Root() / "disc" / spec.source);
  CHECK(
      std::ranges::equal(*words, std::as_bytes(std::span(source))
                                     .subspan(offset, files::kGlyphCount * 4)));
}

void EditFileAdvances(const ScratchDataRoot& data,
                      const content::FontMetricsSpec& spec) {
  const auto file = ReadTestFile(data.Root() / spec.path);
  auto doc = content::ParseJsonText(std::as_bytes(std::span(file)), spec.path);
  if (!doc) FAIL(doc.error());
  // random.Random("498:file-fonts:1").sample(sorted(glyphs), 5).
  auto& glyphs = doc->at("glyphs");
  glyphs.at("\xE2\x80\xBC")["base"] = 9;
  glyphs.at("U")["base"] = 17;
  glyphs.at("{star}")["base"] = 16;
  glyphs.at("A")["base"] = 270;
  glyphs.at("\xC3\x9F")["alternate"] = 10;
  data.Write(spec.path, content::FormatJsonText(*doc));
}
}  // namespace

TEST_CASE("Title and Data file fonts reproduce both original word tables",
          "[file-fonts][extract]") {
  const ScratchDataRoot data("test-file-fonts");
  FileFontInputs(data);
  const auto saved = extract::ConvertFileFonts(data.Root(), false);
  if (!saved) FAIL(saved.error());
  CheckFileWords(data, content::kTitleFileFont,
                 extract::kTitleFileMetricsOffset);
  CheckFileWords(data, content::kDataFileFont, extract::kDataFileMetricsOffset);
  const auto path = data.Root() / content::kConversionManifestName;
  const auto before = ReadTestFile(path);
  REQUIRE(extract::ConvertFileFonts(data.Root(), false));
  CHECK(ReadTestFile(path) == before);
}

TEST_CASE("Five seeded file glyph edits affect only the selected screen",
          "[file-fonts][extract]") {
  const ScratchDataRoot data("test-file-fonts");
  FileFontInputs(data);
  REQUIRE(extract::ConvertFileFonts(data.Root(), false));
  const bool title = GENERATE(false, true);
  const auto& owner = title ? content::kTitleFileFont : content::kDataFileFont;
  const auto& other = title ? content::kDataFileFont : content::kTitleFileFont;
  const auto initial = ReadTestFile(data.Root() / other.path);
  EditFileAdvances(data, owner);
  REQUIRE(extract::ConvertFileFonts(data.Root(), false));
  const auto edited = ReadFileFont(data, owner);
  FakeTarget target;
  target.widths = std::span(edited).first(files::kGlyphCount);
  CHECK(files::DrawGlyph(target, 135, 0, 0, 0) == 9);
  CHECK(files::DrawGlyph(target, 30, 0, 0, 0) == 17);
  CHECK(files::DrawGlyph(target, 183, 0, 0, 0) == 16);
  CHECK(files::DrawGlyph(target, 10, 0, 0, 0) == 270);
  CHECK(files::DrawGlyph(target, 189 + 84, 0, 0, 0) == 10);
  CHECK(ReadTestFile(data.Root() / other.path) == initial);
}

TEST_CASE("Invalid second file font prevents publication of either list",
          "[file-fonts][extract]") {
  const ScratchDataRoot data("test-file-fonts");
  FileFontInputs(data);
  const auto& root = data.Root();
  const auto before = ReadTestFile(root / content::kConversionManifestName);
  SECTION("truncation") { data.Write("disc/MENU/MENU7.PRG", "short"); }
  SECTION("unowned definition") {
    data.Write(content::kDataFileFont.path, "foreign");
  }
  SECTION("out of range advance") {
    const auto path = "disc/MENU/MENU7.PRG";
    auto program = ReadTestFile(root / path);
    program.at(extract::kDataFileMetricsOffset + 3) = 1;
    data.Write(path, program);
  }
  CHECK_FALSE(extract::ConvertFileFonts(root, true));
  CHECK_FALSE(std::filesystem::exists(root / content::kTitleFileFont.path));
  CHECK(ReadTestFile(root / content::kConversionManifestName) == before);
}

TEST_CASE("Files text handles spacing, new lines, the arrow and its end",
          "[menu-files][menu]") {
  FakeTarget target;
  std::uint8_t arrow = 0;
  auto text = VS::Content::ParseNativeText("1{spacing:4}2\n3{spacing:256}",
                                           "file.test");
  if (!text) FAIL(text.error());
  files::DrawText(target, arrow, {*text, true}, 10, 20, 0);
  REQUIRE(target.sprites.size() == 4);
  CHECK(target.sprites[0].area == VS::Render::ScreenRect{10, 20, 12, 12});
  CHECK(target.sprites[1].area == VS::Render::ScreenRect{20, 20, 12, 12});
  CHECK(target.sprites[2].area == VS::Render::ScreenRect{10, 33, 12, 12});
  CHECK(target.sprites[3].area == VS::Render::ScreenRect{272, 33, 12, 12});
  CHECK(arrow == 1);
  arrow = 11;
  files::DrawText(target, arrow, {{}, true}, 10, 20, 0);
  CHECK(arrow == 0);
  CHECK(target.sprites.size() == 5);
}

TEST_CASE("Files integers draw one digit sprite a divisor",
          "[menu-files][menu]") {
  FakeTarget target;
  files::DrawInteger(target, static_cast<std::int32_t>(PackXy(100, 50)), 305,
                     100);
  CHECK(target.sprites.size() == 3);
  files::DrawInteger(target, 0, 7, 1);
  CHECK(target.sprites.size() == 4);
  files::DrawInteger(target, 0, 7, 0);
  CHECK(target.sprites.size() == 4);
  files::DrawBackground(target);
  REQUIRE(target.sprites.size() == 5);
  CHECK(target.sprites.back().area == VS::Render::ScreenRect{0, 0, 320, 176});
  CHECK(target.sprites.back().sheet == files::FileSheet::kBackground);
}

TEST_CASE("Files container snapshots preserve native sparse assemblies",
          "[menu-files][menu]") {
  namespace model = container_test_models;
  const auto source =
      model::Model(VS::Items::kStoragePolicy, model::SparseWeapon());
  auto target = model::Model();
  const auto replaced = model::Take(target.Add(model::Misc()));
  const auto original =
      model::Handle(source, VS::Items::InventoryTable::kWeapon, 31);
  REQUIRE(files::CopySelectedContainerItems(target, source).has_value());
  CHECK(target.State() == source.State());
  CHECK_FALSE(target.Check(replaced).has_value());
  CHECK_FALSE(target.Check(original).has_value());
  const auto weapon =
      model::Handle(target, VS::Items::InventoryTable::kWeapon, 31);
  const auto gem = model::Handle(target, VS::Items::InventoryTable::kGem, 191);
  CHECK(model::Take(target.Parent(gem)) == std::optional{weapon});
}

TEST_CASE(
    "Files container snapshots do not persist UI sorting or narrow values",
    "[menu-files][menu]") {
  namespace model = container_test_models;
  auto source = model::Storage();
  auto gem = model::Gem();
  gem.attributes.strength = -400;
  const auto first = model::Take(source.items.Add(gem));
  const auto second = model::Take(source.items.Add(model::Gem(262)));
  source.SetOrder(VS::Items::ItemCategory::kGem, std::array{second, first});
  auto target = model::Model();
  REQUIRE(files::CopySelectedContainerItems(target, source.items).has_value());
  CHECK(target.State() == source.items.State());
  CHECK(target.State().order.gems.empty());
  CHECK(target.State().gems.front().item.attributes.strength == -400);
}

TEST_CASE("Files container snapshot refusal preserves the target owner",
          "[menu-files][menu][container-rollback]") {
  namespace model = container_test_models;
  auto source = model::Model(VS::Items::kCarriedPolicy);
  auto target = model::Model();
  const auto item = model::Take(target.Add(model::Misc()));
  const auto before = target.State();
  CHECK_FALSE(files::CopySelectedContainerItems(target, source).has_value());
  CHECK(target.State() == before);
  CHECK(target.Check(item).has_value());
}

TEST_CASE("Files animations settle and the statics reset",
          "[menu-files][menu]") {
  files::State state{};
  CHECK(files::AreAnimationsComplete(state));
  state.elements[4].state =
      static_cast<std::uint8_t>(files::ElementState::kAnimateX);
  CHECK_FALSE(files::AreAnimationsComplete(state));
  state.elements[4].state =
      static_cast<std::uint8_t>(files::ElementState::kStatic);
  CHECK(files::AreAnimationsComplete(state));
  state.text_arrow = 5;
  state.container_cursor = 3;
  state.cursor_color = 4;
  files::ResetStatics(state);
  CHECK(state.text_arrow == 0);
  CHECK(state.container_cursor == 0);
  CHECK(state.cursor_color == 4);
}

TEST_CASE("Files elements copy their text within the record",
          "[menu-files][menu]") {
  FilesFixture fixture;
  auto text = VS::Content::ParseNativeText("1{spacing:5}2", "choice");
  if (!text) FAIL(text.error());
  files::Element* element = files::InitializeElement(
      fixture.ctx, 3, PackXy(10, 20), PackXy(30, 40), *text);
  text->clear();
  REQUIRE(element == &fixture.state.elements[3]);
  CHECK(element->state ==
        static_cast<std::uint8_t>(files::ElementState::kStatic));
  CHECK(element->slot_id == 0xFF);
  CHECK(element->x == 10);
  CHECK(element->h == 40);
  CHECK(VS::Content::FormatNativeText(element->text, "choice") ==
        "1{spacing:5}2");
}

TEST_CASE("Files elements bound their text and refuse unknown records",
          "[menu-files][menu]") {
  FilesFixture fixture;
  const VS::Content::NativeText long_text(
      40, {VS::Content::TextTokenKind::kGlyph, "B"});
  const files::Element* element =
      files::InitializeElement(fixture.ctx, 4, 0, 0, long_text);
  REQUIRE(element != nullptr);
  CHECK(element->text == long_text);
  CHECK(files::InitializeElement(fixture.ctx, 10, 0, 0, {}) == nullptr);
  CHECK(fixture.host.refusals.size() == 1);
}

TEST_CASE("Files element clear resets one record", "[menu-files][menu]") {
  FilesFixture fixture;
  REQUIRE(files::InitializeElement(fixture.ctx, 2, 0, 0, {}) != nullptr);
  CHECK(fixture.state.elements[2].text.empty());
  files::ClearElement(fixture.ctx, 2);
  CHECK(fixture.state.elements[2] == files::Element{});
  files::ClearElement(fixture.ctx, -1);
  CHECK(fixture.host.refusals.size() == 1);
}

TEST_CASE("Files element reset clears the records and the frame counters",
          "[menu-files][menu]") {
  FilesFixture fixture;
  REQUIRE(files::InitializeElement(fixture.ctx, 5, 0, 0, {}) != nullptr);
  fixture.state.cursor_color = 3;
  fixture.state.screen_fade = 2;
  files::ResetElements(fixture.ctx);
  CHECK(fixture.state.elements[5] == files::Element{});
  CHECK(fixture.state.cursor_color == 0);
  CHECK(fixture.state.screen_fade == 0);
  CHECK(fixture.host.cursor == 0);
  CHECK(fixture.host.progress == 0);
  CHECK(fixture.host.transfer_target == 0x180);
  CHECK(fixture.host.card_messages ==
        std::vector<std::optional<std::uint16_t>>{std::nullopt});
}

TEST_CASE("Files card checks report each readiness event",
          "[menu-files][menu]") {
  FilesFixture fixture;
  CHECK(files::CheckCardStep(fixture.ctx, 0x31) == 0);
  CHECK(fixture.host.started_ports == std::vector{1});
  CHECK(fixture.state.card_mask == 3);
  fixture.host.events = {0, 1, 2, 3, 4};
  CHECK(files::CheckCardStep(fixture.ctx, 0) == 0);
  CHECK(files::CheckCardStep(fixture.ctx, 0) == 1);
  CHECK(files::CheckCardStep(fixture.ctx, 0) == -1);
  CHECK(files::CheckCardStep(fixture.ctx, 0) == -1);
  CHECK(files::CheckCardStep(fixture.ctx, 0) == -1);
  CHECK(fixture.host.card_messages ==
        std::vector<std::optional<std::uint16_t>>{
            files::kTextInsertError, files::kTextNoData, files::kTextRemoved});
}

TEST_CASE("Files data save search shows each port it accesses",
          "[menu-files][menu]") {
  FilesFixture fixture;
  fixture.host.events = {3, 1};
  fixture.host.found_slot = 4;
  CHECK(files::FindCurrentDataSaveStep(fixture.ctx, true) == 0);
  int result = 0;
  for (int frame = 0; frame < 8 && result == 0; ++frame) {
    result = files::FindCurrentDataSaveStep(fixture.ctx, false);
  }
  CHECK(result == 20);
  // The messages are table entries, whatever their offsets (#62).
  constexpr auto kAccessing0 =
      static_cast<std::uint16_t>(files::kIndexAccessing0);
  CHECK(fixture.host.info_messages ==
        std::vector<std::uint16_t>{kAccessing0, kAccessing0 + 1});
  CHECK(fixture.host.card_messages.size() == 2);
  CHECK(fixture.host.started_ports == std::vector{1, 2});
  CHECK(fixture.host.scanned_ports == std::vector{2});
}

TEST_CASE("Files title save search reports the slot, a timeout or nothing",
          "[menu-files][menu]") {
  TitleFixture fixture;
  fixture.host.events = {1};
  fixture.host.found_slot = 3;
  CHECK(fixture.Search() == 3);
  CHECK(fixture.host.card_messages.back() ==
        std::optional<std::uint16_t>{
            static_cast<std::uint16_t>(files::kIndexAccessing0)});
  fixture.host.found_slot = 0;
  fixture.host.events = {0, 2, 2};
  CHECK(fixture.Search() == -2);
  CHECK(fixture.host.events.empty());
  fixture.host.events = {3, 3};
  CHECK(fixture.Search() == -1);
  CHECK(fixture.state.title_save_search.step == 4);
  fixture.host.events = {1, 1};
  CHECK(fixture.Search() == -1);
  CHECK(fixture.host.scanned_ports.back() == 2);
  CHECK(fixture.host.refusals.empty());
}

TEST_CASE("Files title display set-up swaps buffers and fades out",
          "[menu-files][menu]") {
  FakeTitleHost host;
  files::InitializeDisplay(host);
  CHECK(host.frame_buffer == 0);
  files::SwapBuffers(host);
  files::SwapBuffers(host);
  CHECK(host.buffers == std::vector<std::uint8_t>{0, 1, 0});
  files::DrawExitFade(host);
  REQUIRE(host.draws.size() == 2);
  CHECK(host.draws.front().material.picture ==
        VS::Render::PictureSample{VS::Render::Picture::kDisplayed});
  CHECK(host.draws.front().corners.back().u == 320);
  const auto& fade = host.draws.back();
  CHECK(fade.material.solid_blend == VS::Render::BlendMode::kSubtract);
  CHECK(fade.material.semi_transparent);
  CHECK(fade.corners.back() == VS::Render::DrawCorner{320, 224, 8, 8, 8});
  CHECK(host.refusals.empty());
}

TEST_CASE("Files clear-save reminder slides in two options",
          "[menu-files][menu]") {
  TitleFixture fixture;
  fixture.host.animations_complete = false;
  fixture.OpenReminder();
  REQUIRE(fixture.host.inits.size() == 2);
  CHECK(fixture.host.inits[1].id == 2);
  CHECK(fixture.host.inits[1].position == PackXy(320, 162));
  CHECK(fixture.host.inits[1].size == PackXy(126, 12));
  CHECK(fixture.host.inits[1].entry == files::kIndexYesOption + 1);
  CHECK(fixture.state.reminder_step == 2);
}

TEST_CASE("Files clear-save reminder answers its options",
          "[menu-files][menu]") {
  TitleFixture fixture;
  fixture.host.animations_complete = false;
  fixture.OpenReminder();
  REQUIRE(fixture.state.reminder_step == 2);
  fixture.host.animations_complete = true;
  CHECK(fixture.Press(0) == 0);
  CHECK(fixture.Press(kCross, kDown) == 0);
  CHECK(fixture.state.reminder_confirm == 2);
  CHECK(fixture.host.cursor == static_cast<std::int32_t>(PackXy(180, 154)));
  CHECK(fixture.Press(kCircle) == 0);
  CHECK(fixture.host.sounds == std::vector{MenuSound::kInvalid,
                                           MenuSound::kChange,
                                           MenuSound::kLeave});
  CHECK(fixture.host.animations.back() == std::pair<int, std::int16_t>{2, 320});
  CHECK(fixture.Press(0) == 2);
}

TEST_CASE("Files live statics reset restores the play time",
          "[menu-files][menu]") {
  files::State& live = files::LiveFilesState();
  const files::State saved = live;
  live.text_arrow = 7;
  live.container_cursor = 2;
  live.reminder_step = 3;
  files::ResetLiveFilesStatics();
  CHECK(live.text_arrow == 0);
  CHECK(live.container_cursor == 0);
  CHECK(live.reminder_step == 3);
  CHECK(&files::LiveFilesState() == &live);
  CHECK(&files::LiveFilesHost() == &files::LiveFilesHost());
  CHECK(files::LiveElementBackgroundColor(0, 0) == 0x6B4100U);
  CHECK(files::LiveElementBackgroundColor(0, 32) == 0);
  live = saved;
}

TEST_CASE("Files retires the MENU7.PRG and TITLE.PRG file module symbols",
          "[menu-files][menu]") {
  // MENU7.PRG 260.c (_drawSaveInfoUI .. vs_menu7_dataMenu) and TITLE.PRG
  // 22C.c (_drawInteger .. _saveScreenExitScreen). No module image stores
  // them, so their entries are retired with the generated code.
  constexpr auto kMenu7 = std::to_array<unsigned>(
      {0x80104764, 0x801047A8, 0x80104840, 0x80104870, 0x80104B00, 0x80104C20,
       0x80104D58, 0x80104DB8, 0x80104EC0, 0x80104F04, 0x80104F40, 0x80105080,
       0x801051F4, 0x801052D0, 0x80105458, 0x8010550C, 0x80105BE4, 0x80106080,
       0x801060C8, 0x801062E0, 0x8010639C, 0x80106554, 0x80106E70, 0x8010787C,
       0x80107E98, 0x801086DC, 0x801087F0, 0x801088B4, 0x80108CE8, 0x8010903C,
       0x8010928C, 0x801092C4, 0x80109D64, 0x80109EB8});
  constexpr auto kTitle = std::to_array<unsigned>(
      {0x8006A860, 0x8006A8F8, 0x8006B138, 0x8006B364, 0x8006B4EC, 0x8006C114,
       0x8006E5D0, 0x8006E68C, 0x8006EA70, 0x8006ECF4});
  const auto symbols = VS::Content::ModuleSymbols();
  for (const unsigned address : kMenu7) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENU7.PRG",
                                            address) == nullptr);
  }
  for (const unsigned address : kTitle) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "TITLE/TITLE.PRG",
                                            address) == nullptr);
  }
}
