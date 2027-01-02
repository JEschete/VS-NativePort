// Hand-maintained (tools/port/owned.csv).
// Live binding for TITLE.PRG's title (Title/TitleMenu.cpp): the pad and
// player settings, the intro movie, native menu and field display handoff, the
// low end of the heap, the menu sounds, the module images, the file screens
// and the game state a new game starts from, in the legacy globals the rest
// of the game reads.
#include "Title/TitleMenuLive.hpp"  // NOLINT(build/include): typed API

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/XaMixLive.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Boot/PlayerSettings.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/StringTables.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/Memory/WordCopyLive.hpp"
#include "Field/Mpd.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Sounds.hpp"
#include "Movie/Intro/Playback.hpp"
#include "Movie/IntroPlayerLive.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/NativeRenderer.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeMenu.hpp"
#include "Save/NativeResume.hpp"
#include "State/Ashley.hpp"
#include "State/GameClockLive.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/RoomMemory.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"
#include "Title/MenuScene.hpp"
#include "Title/NewGame.hpp"
#include "Title/SaveFiles.hpp"
#include "Title/TitleArt.hpp"
#include "Title/TitleLogos.hpp"
#include "Title/TitleMenu.hpp"  // NOLINT(build/include): typed API

namespace mcman_text = VS::Content::text::mcman_bin;

namespace VS::Title {
namespace {
constexpr const char* kChannel = "title";
constexpr std::size_t kPixelBytes = 2;
constexpr std::uint32_t kTrialTimeMask = 0xFFFFFF;

void Warn(std::string_view what) { VS::Core::LogWarn(kChannel, "{}", what); }

class LiveHost final : public Host {
 public:
  void Refuse(std::string_view what) override { Warn(what); }

  void PlaySoundEffect(int effect) override {
    Audio::LivePlaySfxCentered(Menu::kMenuSoundChannelGroup, effect);
  }
  Input::DeviceSettings Settings() override {
    return Input::LiveDeviceSettings();
  }
  void SetSettings(Input::DeviceSettings settings) override {
    Input::SetLiveDeviceSettings(settings);
  }
  void ResetPlayerSettings() override { VS::Boot::InitializePlayerSettings(); }
  void SetSoundOutput(Input::SoundOutput output) override {
    Audio::LiveSetSoundOutput(output);
  }
  void SetDiscMixVolume(std::uint32_t volume) override {
    if (!Audio::Control::SetLiveDiscMixVolume(volume)) {
      VS::Core::LogWarn(kChannel, "Title disc mix volume {} was refused",
                        volume);
    }
  }

  void UpdateControllers() override { ::VS::Input::UpdateLiveControllers(); }
  Input::ActionState Actions() override { return ::VS::Input::LiveActions(); }
  void InvalidateControllerConnections() override {
    ::VS::Input::InvalidateLiveControllerConnections();
  }
  void UpdateVibrationPatterns() override {
    ::VS::Input::UpdateLiveVibrationPatterns();
  }
  void PlayVibrationPreset(int preset) override {
    ::VS::Input::PlayLiveVibrationPreset(preset);
  }

  void WaitTick() override { ::VS::Platform::WaitTicks(); }
  void WaitTicks(int count) override { ::VS::Platform::WaitTicks(count); }
  // The original's VSync(-1) count was a signed int that wrapped.
  int ElapsedTicks() override {
    return std::bit_cast<int>(::VS::Platform::ElapsedTicks());
  }
  void AdvanceFrameClock(int ticks) override {
    ::VS::State::UpdateLivePlayTimeAndLoading(ticks);
  }

  void BeginLogos() override {
    auto* renderer = Render::LiveNativeRenderer();
    if (renderer == nullptr || logos_) {
      throw std::runtime_error("title logos require an idle native renderer");
    }
    auto logos = std::make_unique<TitleLogos>(*renderer);
    RequireLogos(logos->Load(StoreTitleImageLoader()));
    logos_ = std::move(logos);
  }
  void DrawLogo(Logo logo, std::uint8_t brightness) override {
    RequireLogos(Logos().Draw(logo, brightness));
  }
  void PresentLogoFrame(std::size_t buffer) override {
    RequireLogos(Logos().Present(buffer));
  }
  void EndLogos() noexcept override { logos_.reset(); }

  void LoadMenuArt() override {
    auto* renderer = Render::LiveNativeRenderer();
    if (!renderer || menu_ || logos_) {
      throw std::runtime_error("title menu requires an idle native renderer");
    }
    menu_ =
        std::make_unique<MenuScene>(*renderer, StoreTitleImageLoader(),
                                    Menu::Framework::SessionState().enhanced);
  }
  void SetPalette(std::size_t slot, const MenuPalette& colors) override {
    Scene().SetPalette(slot, colors);
  }
  void ReadMenuPlane(MenuPlane plane,
                     std::span<std::uint16_t> pixels) override {
    Scene().Read(plane, pixels);
  }
  void UpdateMenuPlane(MenuPlane plane,
                       std::span<const std::uint16_t> pixels) override {
    Scene().Update(plane, pixels);
  }
  void Submit(const MenuSprite& sprite) override { Scene().Submit(sprite); }
  void FinishMenuField() override { Scene().FinishField(); }
  void Darken(MenuFade fade) override { Scene().Darken(fade); }
  void EndMenu() noexcept override { menu_.reset(); }
  void PresentMenu() override { Scene().Present(true); }
  void SetDisplayEnabled(bool enabled) override {
    if (logos_) {
      RequireLogos(logos_->SetVisible(enabled));
    } else if (menu_) {
      menu_->Present(enabled);
    } else if (enabled) {
      Render::ShowLiveDisplay();
    } else {
      Render::EndImmediateDisplay();
      Render::HideLiveDisplay();
    }
  }
  void SetGeometryOffset(int x, int y) override {
    Render::LiveFrameProjection().SetScreenOffset(x, y);
  }
  void SetProjectionDistance(int distance) override {
    Render::LiveFrameProjection().SetDistance(distance);
  }
  void ApplyGameDisplay(const GameDisplayLayout& layout) override {
    Render::PrepareLiveGameBuffers({.draw_areas = layout.draw_areas,
                                    .display_areas = layout.display_areas,
                                    .screen = layout.screen,
                                    .clear = layout.background});
  }
  int FrameBuffer() override { return Render::LiveFrameIndex(); }
  void SetFrameBuffer(int buffer) override {
    Render::SetLiveFrameIndex(buffer);
  }
  void ShowFrameBuffer(int buffer) override {
    Render::ShowLiveGameBuffer(buffer);
  }

  std::span<std::uint16_t> AllocateLow(std::size_t halfwords) override {
    void* block = Core::Memory::AllocateLiveFromLowEnd(halfwords * kPixelBytes);
    if (block == nullptr) {
      return {};
    }
    return {static_cast<std::uint16_t*>(block), halfwords};
  }
  void FreeLow(std::span<std::uint16_t> block) override {
    Core::Memory::FreeLiveFromLowEnd(block.data());
  }
  std::span<const std::uint16_t> CopyrightPixels() override {
    auto words = art_.Words(Image::kCopyright);
    if (!words) {
      Warn(words.error());
      return {};
    }
    return *words;
  }

  void StartIntroMovie() override { Movie::Intro::StartLive(); }
  void PlayIntroMovie() override { Movie::Intro::PlayLive(); }
  void StopIntroMovie() override { Movie::Intro::StopLive(); }
  void StopIntroMovieAfterAudioTail() override {
    Movie::Intro::StopLiveAfterAudioTail();
  }
  bool IntroMoviePlaying() override { return VS::Movie::Intro::isPlaying != 0; }
  void ClearIntroMoviePlaying() override { VS::Movie::Intro::isPlaying = 0; }

  int VisitCount() override { return Boot::LiveSessionState().title_visits; }
  void SetVisitCount(int count) override {
    Boot::LiveSessionState().title_visits = count;
  }
  bool ClearSavePending() override { return clear_save_.has_value(); }
  void ClearPendingClearSave() override { clear_save_.reset(); }
  void StageClearGame() override {
    if (clear_save_) VS::Game::Save::StageClearGame(*clear_save_);
  }
  int InitialTitleSelection() override {
    return VS::Game::Save::InitialTitleSelection();
  }

  void InitializeFileDisplay() override {
    Menu::Files::InitializeLiveDisplay();
  }
  void SwapFileBuffers() override { Menu::Files::SwapLiveBuffers(); }
  int StepCardResources(int init) override {
    return Save::MemoryCard::StepLiveTitleResources(init);
  }
  void ReleaseCardResources() override {
    Save::MemoryCard::ReleaseLiveTitleResources();
  }
  void AdvanceCardCipher() override {
    Save::MemoryCard::NextLiveTitleCipherBits(0);
  }
  void ResetFileElements() override {
    Menu::Files::ResetLiveTitleElements(title_file_state_);
  }
  int UpdateLoadMenu(int init) override {
    return Menu::UpdateLiveLoadMenu(init, FileMenuResources());
  }
  int UpdateSaveMenu(int init) override {
    return Menu::UpdateLiveSaveMenu(init, FileMenuResources());
  }
  void ShowSavePrompt() override {
    if (!VS::Title::fileMessages) {
      VS::Title::memoryCardMessage.reset();
      Warn("title save prompt refused: save-screen text is not loaded");
      return;
    }
    VS::Title::memoryCardMessage = mcman_text::index::kSavePrompt;
  }
  int UpdateClearSaveReminder(int init) override {
    return Menu::Files::UpdateLiveClearSaveReminder(init, title_file_state_,
                                                    FileMenuResources());
  }
  void DrawFileBackground() override { Menu::Files::DrawLiveBackground(); }
  void DrawFileFrame() override {
    Menu::Files::DrawLiveTitleFrame(title_file_state_, FileMenuResources());
  }
  void DrawExitFade() override { Menu::Files::DrawLiveExitFade(); }

  void ResetFileMenuResources() {
    VS::Game::Save::ResetFileMenuSession(file_menu_resources_);
  }
  // Drops the title's images when a run of the title ends.
  void ReleaseArt() { art_.Release(); }
  // The clear save this run of the title offers, given by its session.
  void OfferClearSave(std::optional<VS::Boot::ClearSaveOffer> clear_save) {
    clear_save_ = clear_save;
  }
  void ResetSession() override {
    ResetFileMenuResources();
    VS::Game::Save::ResetSession();
  }
  void ClearStateFlags() override {
    std::memset(&VS::State::stateFlags, 0, sizeof VS::State::stateFlags);
  }
  void RestoreInitialLearnedActions() override {
    if (!VS::Battle::InitializeLiveActionUnlocks()) {
      Warn("initial action unlocks could not be restored");
    }
  }
  void ClearProgressRecords() override {
    Core::Memory::ZeroLiveAlignedWords(&VS::State::roomVisitProgress,
                                       sizeof VS::State::roomVisitProgress);
    Core::Memory::ZeroLiveAlignedWords(&VS::State::playTime,
                                       sizeof VS::State::playTime);
    Core::Memory::ZeroLiveAlignedWords(&VS::State::scoreData,
                                       sizeof VS::State::scoreData);
    VS::State::currentRoomStateSlot = 0;
    Core::Memory::ZeroLiveAlignedWords(VS::State::recentRoomEnemyStates,
                                       sizeof VS::State::recentRoomEnemyStates);
    Core::Memory::ZeroLiveAlignedWords(&VS::State::artsStatus,
                                       sizeof VS::State::artsStatus);
  }
  void SetBossTimeTrialScores(const TimeTrialScore& score) override {
    for (auto& boss : VS::State::scoreData.boss_time_trial_scores) {
      for (VS::State::TrialScore& rank : boss) {
        rank.time = static_cast<std::uint32_t>(score.time) & kTrialTimeMask;
        rank.round = score.round;
        rank.difficulty = score.difficulty;
      }
    }
  }
  void ClearAshleySnapshot(std::size_t bytes) override {
    if (bytes > sizeof(VS::State::CardAshleySnapshot)) {
      VS::Core::LogWarn(kChannel,
                        "Title snapshot clear of {} bytes exceeds the {}-byte "
                        "snapshot",
                        bytes, sizeof(VS::State::CardAshleySnapshot));
      return;
    }
    // The original prefix includes the recovery timer before the status fields.
    if (bytes >= offsetof(VS::State::CardAshleyStats, statuses)) {
      bytes += offsetof(VS::State::AshleyStatsSnapshot, statuses) -
               offsetof(VS::State::CardAshleyStats, statuses);
    }
    Core::Memory::ZeroLiveAlignedWords(&VS::State::ashleySnapshot,
                                       static_cast<std::int32_t>(bytes));
  }
  void ClearSavedEntryDoor() override {
    Core::Memory::ZeroLiveAlignedWords(&VS::State::savedEntryDoor,
                                       sizeof VS::State::savedEntryDoor);
  }
  void RestoreNewGameInventory() override {
    const auto* store = Content::DataStore::Get();
    auto catalog = store == nullptr ? nullptr : store->ItemsShared();
    const auto initial = std::bit_cast<Items::InventoryContents>(
        VS::Title::kNewGameInventoryTemplate);
    auto inventory = Items::InventoryModel::FromRecords(
        std::move(catalog), initial, {}, Items::OrderImport::kStrict);
    if (!inventory) {
      Core::Errorf("title", "new-game inventory: %s",
                   inventory.error().c_str());
      throw std::runtime_error(inventory.error());
    }
    Items::ReplaceLiveInventory(std::move(*inventory));
  }
  void SetTickSpeed(int speed) override { VS::State::tickSpeed = speed; }
  void SetEntryDoor(const EntryDoor& door) override {
    VS::State::savedEntryDoor.entry_tile_x = door.tile_x;
    VS::State::savedEntryDoor.entry_tile_z = door.tile_z;
    VS::State::savedEntryDoor.tile_location.entry_surface = door.surface;
    VS::State::savedEntryDoor.entry_facing = door.facing;
  }
  void ClearInventoryIndices() override { Items::ClearLiveInventoryOrder(); }
  void SetGameModes(const GameModes& modes) override {
    VS::State::stateFlags.difficulty = static_cast<char>(modes.difficulty);
    VS::State::stateFlags.puzzle_mode = static_cast<char>(modes.puzzle_mode);
  }
  void ApplyExit(const ExitPlan& plan) override {
    VS::State::stateFlags.opaque_c = static_cast<char>(plan.state_flag_0c);
    VS::State::stateFlags.opaque_d = static_cast<char>(plan.state_flag_0d);
    if (plan.state_flag_0e.has_value()) {
      VS::State::stateFlags.opaque_e = static_cast<char>(*plan.state_flag_0e);
    }
    if (plan.destination.has_value()) {
      VS::State::savedEntryDoor.destination_zone_id = plan.destination->zone;
      VS::State::savedEntryDoor.destination_room_id = plan.destination->room;
    }
  }

 private:
  static void RequireLogos(const std::expected<void, std::string>& result) {
    if (!result) throw std::runtime_error("title logos: " + result.error());
  }
  TitleLogos& Logos() {
    if (!logos_) throw std::logic_error("title logo scene is not open");
    return *logos_;
  }
  MenuScene& Scene() {
    if (!menu_) throw std::logic_error("title menu scene is not open");
    return *menu_;
  }

  VS::Game::Save::FileMenuLiveResources& FileMenuResources() {
    file_menu_resources_.files_state = &title_file_state_;
    return file_menu_resources_;
  }

  VS::Menu::Files::State title_file_state_{};
  VS::Game::Save::FileMenuLiveResources file_menu_resources_{};
  std::optional<VS::Boot::ClearSaveOffer> clear_save_;
  TitleArt art_{StoreTitleImageLoader()};
  std::unique_ptr<TitleLogos> logos_;
  std::unique_ptr<MenuScene> menu_;
};

struct TitleScreenInstance {
  State menu{};
  LiveHost host{};
};

TitleScreenInstance& LiveTitleScreen() {
  static std::optional<TitleScreenInstance> screen;
  if (!screen) {
    screen.emplace();
  }
  return *screen;
}
}  // namespace

int RunLive(std::optional<VS::Boot::ClearSaveOffer> clear_save) {
  TitleScreenInstance& screen = LiveTitleScreen();
  screen.host.OfferClearSave(clear_save);
  Context context{.state = screen.menu,
                  .host = screen.host,
                  .direct_menu = std::exchange(
                      Boot::LiveSessionState().return_to_title_menu, false),
                  .enhanced = Menu::Framework::SessionState().enhanced};
  const int result = Run(context);
  screen.host.ResetFileMenuResources();
  screen.host.ReleaseArt();
  return result;
}

void InitializeLiveNewGameData() {
  InitializeNewGameData(LiveTitleScreen().host);
}

void PrepareLiveExit(int cause) { PrepareExit(LiveTitleScreen().host, cause); }

State& LiveTitleState() { return LiveTitleScreen().menu; }

Host& LiveTitleHost() { return LiveTitleScreen().host; }
}  // namespace VS::Title
