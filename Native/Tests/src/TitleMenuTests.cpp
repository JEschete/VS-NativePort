#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Boot/SessionLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Content/TitleImages.hpp"
#include "Core/Text/TextCode.hpp"
#include "Field/Mpd.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Settings.hpp"
#include "Menu/FilesLive.hpp"
#include "Render/Display.hpp"
#include "Save/FileMenuLive.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "State/Location.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/TitleArtFixture.hpp"
#include "Title/SaveFiles.hpp"
#include "Title/TitleArt.hpp"
#include "Title/TitleMenu.hpp"
#include "Title/TitleMenuLive.hpp"

namespace {
namespace title = VS::Title;
using title::MenuItemMotion;
using VS::Input::Action;
using VS::Input::DeviceSettings;
using VS::Input::SoundOutput;
using VS::Input::Vibration;
using VS::Render::ScreenRect;

// The menu capture: two 160x64 strips of the background, then the copyright
// area's background and the copyright itself, each 180x24.
constexpr std::size_t kCaptureHalfwords = 70080;
constexpr std::size_t kStripHalfwords = 20480;
constexpr std::size_t kCopyrightSource = 61440;
constexpr std::size_t kCopyrightHalfwords = 4320;

// Strip pixels that blend half and half into kStripBlended.
constexpr std::uint16_t kStripTarget = 0x001F;
constexpr std::uint16_t kStripSource = 0x7C00;
constexpr std::uint16_t kStripBlended = 0xBC0F;

constexpr int kClippedTextWidth = 112;

constexpr int kChangeSound = 4;
constexpr int kSelectSound = 5;
constexpr int kLeaveSound = 6;

struct LoadRecord {
  ScreenRect area;
  std::size_t size = 0;
  std::vector<std::uint16_t> pixels;
};

struct StoreRecord {
  ScreenRect area;
  std::ptrdiff_t offset = 0;
  std::size_t size = 0;

  friend bool operator==(const StoreRecord&, const StoreRecord&) = default;
};

struct UploadRecord {
  title::Image image = title::Image::kSaveUiPageZero;
  ScreenRect area;

  friend bool operator==(const UploadRecord&, const UploadRecord&) = default;
};

int Next(std::deque<int>& results, int fallback) {
  if (results.empty()) {
    return fallback;
  }
  const int result = results.front();
  results.pop_front();
  return result;
}

VS::Input::ActionState Held(Action action) {
  return {.held = {action}, .pressed = {}};
}

VS::Input::ActionState Pressed(Action action) {
  return {.held = {action}, .pressed = {action}};
}

// A scripted title host: it records what the title asked for and answers
// from its fields. Per-frame events are logged only while log_frames is set.
class FakeHost final : public title::Host,
                       public VS::Render::ImmediatePacketTarget {
 public:
  static constexpr int kPollLimit = 200000;
  static constexpr int kTickLimit = 100000;
  static constexpr int kClockLimit = 100000;
  static constexpr std::uint16_t kCopyrightPixel = 0x4321;

  std::vector<std::string> events;
  bool log_frames = true;
  bool record_packets = true;
  bool record_pixels = true;

  std::vector<std::string> refusals;
  std::vector<int> sounds;
  DeviceSettings settings{};
  std::optional<SoundOutput> sound_output;
  std::uint32_t disc_volume = 0;
  std::vector<int> presets;

  std::deque<VS::Input::ActionState> script;
  VS::Input::ActionState idle{};
  VS::Input::ActionState actions{};
  bool script_running = true;
  int polls = 0;
  int vibration_updates = 0;

  int ticks = 0;
  int tick_limit = kTickLimit;
  int clock_advances = 0;
  int logo_runs = 0;
  int logo_ends = 0;

  std::vector<std::vector<std::uint32_t>> packets;
  std::vector<title::MenuSprite> sprites;
  int packet_count = 0;
  int tiles = 0;
  std::vector<UploadRecord> uploads;
  std::vector<LoadRecord> loads;
  std::vector<StoreRecord> stores;
  std::vector<ScreenRect> clears;
  std::vector<title::DisplaySetup> displays;
  std::vector<title::GameDisplayLayout> layouts;
  int frame_buffer = 0;

  std::size_t heap_limit = std::numeric_limits<std::size_t>::max();
  std::deque<std::vector<std::uint16_t>> blocks;
  std::vector<std::size_t> freed;
  std::vector<std::uint16_t> copyright =
      std::vector<std::uint16_t>(kCopyrightHalfwords, kCopyrightPixel);
  // When set, uploads and the copyright come from the title's images.
  title::TitleArt* art = nullptr;
  std::vector<std::vector<std::uint16_t>> upload_words;

  bool movie_plays = false;
  bool movie_playing = false;
  int audio_tails = 0;
  int last_audio_tick = 0;
  int longest_audio_gap = 0;

  int visit_count = 1;
  bool clear_save_pending = false;
  int initial_selection = 0;

  std::deque<int> card_steps;
  std::deque<int> load_results;
  std::deque<int> save_results;
  std::deque<int> reminder_results;
  std::vector<int> load_menu_calls;
  std::vector<int> save_menu_calls;
  std::vector<int> reminder_calls;
  int file_swaps = 0;
  int cipher_steps = 0;
  int file_draws = 0;
  int file_frame_draws = 0;
  int exit_fades = 0;

  title::TimeTrialScore trial{};
  std::size_t ashley_bytes = 0;
  int tick_speed = 0;
  title::EntryDoor door{};
  title::GameModes modes{};
  std::vector<title::ExitPlan> exits;

  [[nodiscard]] std::ptrdiff_t Count(std::string_view name) const {
    return std::ranges::count(events, name);
  }

  // The first event named `name`, or -1.
  [[nodiscard]] std::ptrdiff_t Find(std::string_view name) const {
    const auto found = std::ranges::find(events, name);
    return found == events.end() ? -1 : found - events.begin();
  }

  // Whether `first` was logged, and before `second` was.
  [[nodiscard]] bool Precedes(std::string_view first,
                              std::string_view second) const {
    const std::ptrdiff_t first_index = Find(first);
    const std::ptrdiff_t second_index = Find(second);
    return first_index >= 0 && second_index > first_index;
  }

  void Submit(std::span<const std::uint32_t> packet) override {
    Frame("Submit");
    ++packet_count;
    if (record_packets) {
      packets.emplace_back(packet.begin(), packet.end());
    }
  }

  void Submit(const title::MenuSprite& sprite) override {
    Frame("Submit");
    ++packet_count;
    if (record_packets) sprites.push_back(sprite);
  }
  void FinishMenuField() override {}
  void Darken(title::MenuFade) override {
    Frame("Submit");
    ++packet_count;
    ++tiles;
  }
  void EndMenu() noexcept override {}
  void PresentMenu() override {
    PutDisplay({.display = {512, 16, 512, 480},
                .screen = {0, 8, 0, 224},
                .interlaced = true,
                .draw = {512, 0, 512, 480}});
  }
  void LoadMenuArt() override {
    UploadImage(title::Image::kTitleBackground, {480, 0, 544, 512});
    UploadImage(title::Image::kMenuStrip, {0, 448, 544, 64});
  }
  void SetPalette(std::size_t slot, const title::MenuPalette& colors) override {
    LoadImage({480, static_cast<std::int16_t>(384 + slot), 16, 1}, colors);
  }
  static ScreenRect Plane(title::MenuPlane plane) {
    switch (plane) {
      case title::MenuPlane::kUpperStrip:
        return {192, 448, 160, 64};
      case title::MenuPlane::kLowerStrip:
        return {352, 448, 160, 64};
      case title::MenuPlane::kBackdrop:
        return {688, 256, 160, 128};
      case title::MenuPlane::kCopyright:
        return {678, 376, 180, 24};
    }
    throw std::logic_error("unknown test plane");
  }
  void ReadMenuPlane(title::MenuPlane plane,
                     std::span<std::uint16_t> pixels) override {
    StoreImage(Plane(plane), pixels);
  }
  void UpdateMenuPlane(title::MenuPlane plane,
                       std::span<const std::uint16_t> pixels) override {
    LoadImage(Plane(plane), pixels);
  }

  // Isolated compatibility comparison: the production logo API never builds
  // these packets, page addresses or display environments.
  void BeginLogos() override {
    ++logo_runs;
    ClearImage({0, 0, 320, 512});
    UploadImage(title::Image::kPublisherPalette, {320, 64, 16, 1});
    UploadImage(title::Image::kPublisherPixels, {320, 0, 64, 48});
    UploadImage(title::Image::kDeveloperLogo, {0, 240, 32, 14});
    PresentLogoFrame(1);
  }
  void DrawLogo(title::Logo logo, std::uint8_t brightness) override {
    VS::Render::DrawImmediateSprite(
        *this, VS::test_support::CompatibilityLogoSprite(logo, brightness));
  }
  void PresentLogoFrame(std::size_t buffer) override {
    PutDisplay(VS::test_support::CompatibilityLogoDisplay(buffer));
  }
  void EndLogos() noexcept override { ++logo_ends; }

  void Refuse(std::string_view what) override {
    Log("Refuse");
    refusals.emplace_back(what);
  }
  void PlaySoundEffect(int effect) override { sounds.push_back(effect); }
  DeviceSettings Settings() override {
    Log("Settings");
    return settings;
  }
  void SetSettings(DeviceSettings value) override {
    Log("SetSettings");
    settings = value;
  }
  void ResetPlayerSettings() override { Log("ResetPlayerSettings"); }
  void SetSoundOutput(SoundOutput output) override {
    Log("SetSoundOutput");
    sound_output = output;
  }
  void SetDiscMixVolume(std::uint32_t volume) override {
    Log("SetDiscMixVolume");
    disc_volume = volume;
  }

  void UpdateControllers() override {
    Frame("UpdateControllers");
    if (++polls > kPollLimit) {
      throw std::runtime_error("the title never stopped polling");
    }
    if (!script_running) {
      actions = {};
    } else if (script.empty()) {
      actions = idle;
    } else {
      actions = script.front();
      script.pop_front();
    }
  }
  VS::Input::ActionState Actions() override { return actions; }
  void InvalidateControllerConnections() override {
    Log("InvalidateControllerConnections");
    script_running = true;
  }
  void UpdateVibrationPatterns() override {
    Frame("UpdateVibrationPatterns");
    ++vibration_updates;
  }
  void PlayVibrationPreset(int preset) override { presets.push_back(preset); }

  void WaitTick() override {
    Frame("WaitTick");
    AddTicks(1);
  }
  void WaitTicks(int count) override {
    Frame("WaitTicks " + std::to_string(count));
    AddTicks(count);
  }
  int ElapsedTicks() override { return ticks; }
  void AdvanceFrameClock(int frame_ticks) override {
    Log("AdvanceFrameClock " + std::to_string(frame_ticks));
    if (++clock_advances > kClockLimit) {
      throw std::runtime_error("the title never stopped its frame clock");
    }
  }

  void UploadImage(title::Image image, const ScreenRect& area) {
    Log("UploadImage");
    uploads.push_back({.image = image, .area = area});
    if (art == nullptr) {
      return;
    }
    const auto words = art->UploadWords(image, area);
    if (!words) {
      refusals.push_back(words.error());
      return;
    }
    upload_words.emplace_back(words->begin(), words->end());
  }
  void LoadImage(const ScreenRect& area,
                 std::span<const std::uint16_t> pixels) {
    Frame("LoadImage");
    LoadRecord record{.area = area, .size = pixels.size(), .pixels = {}};
    if (record_pixels) {
      record.pixels.assign(pixels.begin(), pixels.end());
    }
    loads.push_back(std::move(record));
  }
  void StoreImage(const ScreenRect& area, std::span<std::uint16_t> pixels) {
    Log("StoreImage");
    std::ptrdiff_t offset = -1;
    if (!blocks.empty()) {
      offset = pixels.data() - blocks.back().data();
    }
    stores.push_back({.area = area, .offset = offset, .size = pixels.size()});
  }
  void ClearImage(const ScreenRect& area) {
    Log("ClearImage");
    clears.push_back(area);
  }
  void SetDisplayEnabled(bool enabled) override {
    Log(enabled ? "DisplayOn" : "DisplayOff");
    if (!enabled) {
      script_running = false;
    }
  }
  void PutDisplay(const title::DisplaySetup& setup) {
    Frame("PutDisplay");
    displays.push_back(setup);
  }
  void SetGeometryOffset(int x, int y) override {
    Log("GeometryOffset " + std::to_string(x) + "," + std::to_string(y));
  }
  void SetProjectionDistance(int distance) override {
    Log("Projection " + std::to_string(distance));
  }
  void ApplyGameDisplay(const title::GameDisplayLayout& layout) override {
    Log("ApplyGameDisplay");
    layouts.push_back(layout);
    ClearImage({0, 0, 1024, 512});
  }
  int FrameBuffer() override { return frame_buffer; }
  void SetFrameBuffer(int buffer) override {
    Log("SetFrameBuffer " + std::to_string(buffer));
    frame_buffer = buffer;
  }
  void ShowFrameBuffer(int buffer) override {
    Log("ShowFrameBuffer " + std::to_string(buffer));
  }

  std::span<std::uint16_t> AllocateLow(std::size_t halfwords) override {
    const std::size_t size = std::min(halfwords, heap_limit);
    if (size == 0) {
      return {};
    }
    return blocks.emplace_back(size);
  }
  void FreeLow(std::span<std::uint16_t> block) override {
    Log("FreeLow");
    freed.push_back(block.size());
  }
  std::span<const std::uint16_t> CopyrightPixels() override {
    if (art != nullptr) {
      const auto words = art->Words(title::Image::kCopyright);
      return words ? *words : std::span<const std::uint16_t>{};
    }
    return copyright;
  }

  void StartIntroMovie() override {
    Log("StartIntroMovie");
    movie_playing = movie_plays;
  }
  void PlayIntroMovie() override {
    Log("PlayIntroMovie");
    last_audio_tick = ticks;
  }
  void StopIntroMovie() override {
    Log("StopIntroMovie");
    movie_playing = false;
  }
  void StopIntroMovieAfterAudioTail() override {
    Frame("AudioTail");
    if (movie_playing) {
      longest_audio_gap = std::max(longest_audio_gap, ticks - last_audio_tick);
      last_audio_tick = ticks;
    }
    ++audio_tails;
  }
  bool IntroMoviePlaying() override { return movie_playing; }
  void ClearIntroMoviePlaying() override {
    Log("ClearIntroMoviePlaying");
    movie_playing = false;
  }

  int VisitCount() override { return visit_count; }
  void SetVisitCount(int count) override {
    Log("SetVisitCount " + std::to_string(count));
    visit_count = count;
  }
  bool ClearSavePending() override { return clear_save_pending; }
  void ClearPendingClearSave() override {
    Log("ClearPendingClearSave");
    clear_save_pending = false;
  }
  void StageClearGame() override { Log("StageClearGame"); }
  int InitialTitleSelection() override { return initial_selection; }

  void InitializeFileDisplay() override {
    // Original transfer layout retained only as the title import oracle.
    using enum title::Image;
    UploadImage(kSaveUiPageZero, {768, 0, 64, 224});
    UploadImage(kSaveUiPageOne, {448, 256, 64, 256});
    UploadImage(kSaveFontPageZero, {832, 0, 64, 224});
    UploadImage(kSaveFontPageOne, {896, 0, 64, 224});
    UploadImage(kDebugFont, {960, 66, 64, 158});
    UploadImage(kSaveBackgroundPalette, {768, 227, 256, 1});
    UploadImage(kSaveBackgroundPixels, {672, 256, 96, 240});
    ClearImage({640, 256, 32, 240});
    ClearImage({768, 256, 32, 240});
    Log("InitializeFileDisplay");
  }
  void SwapFileBuffers() override { ++file_swaps; }
  int StepCardResources(int init) override {
    Log("StepCardResources " + std::to_string(init));
    return init != 0 ? 0 : Next(card_steps, 1);
  }
  void ReleaseCardResources() override { Log("ReleaseCardResources"); }
  void AdvanceCardCipher() override { ++cipher_steps; }
  void ResetFileElements() override { Log("ResetFileElements"); }
  int UpdateLoadMenu(int init) override {
    load_menu_calls.push_back(init);
    return init != 0 ? 0 : Next(load_results, 1);
  }
  int UpdateSaveMenu(int init) override {
    save_menu_calls.push_back(init);
    return init != 0 ? 0 : Next(save_results, 1);
  }
  void ShowSavePrompt() override { Log("ShowSavePrompt"); }
  int UpdateClearSaveReminder(int init) override {
    reminder_calls.push_back(init);
    return init != 0 ? 0 : Next(reminder_results, 2);
  }
  void DrawFileBackground() override { ++file_draws; }
  void DrawFileFrame() override { ++file_frame_draws; }
  void DrawExitFade() override { ++exit_fades; }

  void ResetSession() override { Log("ResetSession"); }
  void ClearStateFlags() override { Log("ClearStateFlags"); }
  void RestoreInitialLearnedActions() override {
    Log("RestoreInitialLearnedActions");
  }
  void ClearProgressRecords() override { Log("ClearProgressRecords"); }
  void SetBossTimeTrialScores(const title::TimeTrialScore& score) override {
    Log("SetBossTimeTrialScores");
    trial = score;
  }
  void ClearAshleySnapshot(std::size_t bytes) override {
    Log("ClearAshleySnapshot");
    ashley_bytes = bytes;
  }
  void ClearSavedEntryDoor() override { Log("ClearSavedEntryDoor"); }
  void RestoreNewGameInventory() override { Log("RestoreNewGameInventory"); }
  void SetTickSpeed(int speed) override {
    Log("SetTickSpeed");
    tick_speed = speed;
  }
  void SetEntryDoor(const title::EntryDoor& value) override {
    Log("SetEntryDoor");
    door = value;
  }
  void ClearInventoryIndices() override { Log("ClearInventoryIndices"); }
  void SetGameModes(const title::GameModes& value) override {
    Log("SetGameModes");
    modes = value;
  }
  void ApplyExit(const title::ExitPlan& plan) override {
    Log("ApplyExit");
    exits.push_back(plan);
  }

 private:
  void Log(std::string event) { events.push_back(std::move(event)); }
  void Frame(std::string event) {
    if (log_frames) {
      Log(std::move(event));
    }
  }
  void AddTicks(int count) {
    ticks += count;
    if (ticks > tick_limit) {
      throw std::runtime_error("the title never stopped waiting");
    }
  }
};

struct Fixture {
  title::State state;
  FakeHost host;
  title::Context context{.state = state, .host = host};
};

// Item `selected` in the middle of the main menu with its neighbours.
void PlaceMainItems(title::State& state, int selected) {
  constexpr std::uint8_t kMiddle = 64;
  constexpr std::uint8_t kBelow = 96;
  constexpr std::uint8_t kAbove = 32;
  title::InitializeMenuItem(state, selected, kMiddle);
  title::InitializeMenuItem(state, (selected + 1) & 3, kBelow);
  title::InitializeMenuItem(state, (selected + 3) & 3, kAbove);
}

// A whole title run: the pad is idle until the menu waits for a selection
// and per-frame records are off.
void PrepareRun(FakeHost& host) {
  host.script_running = false;
  host.log_frames = false;
  host.record_packets = false;
  host.record_pixels = false;
}

void Repeat(std::deque<VS::Input::ActionState>& script, int count,
            VS::Input::ActionState actions = {}) {
  for (int frame = 0; frame < count; ++frame) {
    script.push_back(actions);
  }
}

void Animate(Fixture& fixture, int frames) {
  for (int frame = 0; frame < frames; ++frame) {
    title::UpdateMenuAnimation(fixture.context);
  }
}

// A menu capture with its first strip in kStripTarget and its second in
// kStripSource.
std::vector<std::uint16_t> StripCapture() {
  std::vector<std::uint16_t> capture(kCaptureHalfwords);
  const std::span<std::uint16_t> whole(capture);
  std::ranges::fill(whole.first(kStripHalfwords), kStripTarget);
  std::ranges::fill(whole.subspan(kStripHalfwords, kStripHalfwords),
                    kStripSource);
  return capture;
}

// Items moving up, wrapping, moving down, in a submenu and fading.
void PlaceScrollingItems(title::State& state) {
  auto& items = state.items;
  items[1] = {.is_enabled = 1,
              .motion = MenuItemMotion::kMovingUp,
              .text_position = 96,
              .target_position = 64};
  items[2] = {.is_enabled = 1,
              .motion = MenuItemMotion::kMovingUp,
              .text_position = 2,
              .target_position = 250};
  items[3] = {.is_enabled = 1,
              .motion = MenuItemMotion::kMovingDown,
              .text_position = 32,
              .target_position = 40};
  items[4] = {.is_enabled = 1,
              .motion = MenuItemMotion::kSubmenu,
              .text_position = 64,
              .target_position = 64};
  items[5] = {.is_enabled = 1,
              .text_position = 96,
              .target_position = 96,
              .text_blend_factor = 3};
}

// Item 0 with its text shown and outline half shown, and item 2 above it.
void DrawOutlinedItems(Fixture& fixture) {
  title::State& state = fixture.state;
  title::InitializeMenuItem(state, 0, 64);
  state.items[0].text_saturation = 128;
  state.items[0].outline_saturation = 64;
  title::InitializeMenuItem(state, 2, 0);
  state.items[2].outline_saturation = 16;
  title::DrawMenuItems(fixture.context);
}

// The text line of a fully shown item at `position`.
std::optional<title::MenuSprite> TextLineAt(std::uint8_t position) {
  const title::MenuItem item{.is_enabled = 1,
                             .text_saturation = 128,
                             .text_position = position,
                             .target_position = position};
  return title::TextLineSprite(item, 0, 0);
}

// One menu frame with item 0 selected in the middle of the strip.
void DrawFirstItem(Fixture& fixture) {
  title::InitializeMenuItem(fixture.state, 0, 64);
  title::DrawMenu(fixture.context);
}

// The vibration submenu over main item 2 with vibration off: Up once the
// items settle, then Start.
void ToggleVibration(Fixture& fixture) {
  FakeHost& host = fixture.host;
  host.log_frames = false;
  host.record_packets = false;
  host.settings.vibration = Vibration::kOff;
  PlaceMainItems(fixture.state, 2);
  Repeat(host.script, 24);
  host.script.push_back(Pressed(Action::kUp));
  Repeat(host.script, 6);
  host.script.push_back(Held(Action::kStart));
  host.idle = Held(Action::kCross);
  title::ShowVibrationSettings(fixture.context);
}

// The sound submenu over main item 3: Down once the items settle, then
// Circle.
void SwitchToMono(Fixture& fixture) {
  FakeHost& host = fixture.host;
  host.log_frames = false;
  host.record_packets = false;
  PlaceMainItems(fixture.state, 3);
  Repeat(host.script, 24);
  host.script.push_back(Pressed(Action::kDown));
  Repeat(host.script, 6);
  host.script.push_back(Held(Action::kCircle));
  title::ShowSoundSettings(fixture.context);
}

// A run from an initial selection outside the main menu, with Start held.
int RunNewGame(Fixture& fixture) {
  FakeHost& host = fixture.host;
  PrepareRun(host);
  host.movie_plays = true;
  host.initial_selection = 9;
  host.script = {Held(Action::kStart)};
  return title::Run(fixture.context);
}

// An idle run with a cleared game waiting to be saved.
void PrepareIdleRun(FakeHost& host) {
  PrepareRun(host);
  host.clear_save_pending = true;
  host.visit_count = 5;
}

// The clear-save screen: a refused save, then a save and the reminder.
void SaveThenRemind(FakeHost& host) {
  host.log_frames = false;
  host.save_results = {-1, 1};
  host.reminder_results = {0, 1};
  title::ShowClearSaveScreen(host);
}

int ContinueFromCard(FakeHost& host) {
  host.log_frames = false;
  host.card_steps = {0, 1};
  host.load_results = {0, 3};
  return title::ShowContinueScreen(host);
}

// Presets the live exit's state flags and entry door, and restores them when
// the test ends.
class PresetLiveExit {
 public:
  static constexpr char kFlag = 7;
  static constexpr std::uint8_t kDestination = 9;

  PresetLiveExit() {
    VS::State::stateFlags.opaque_c = kFlag;
    VS::State::stateFlags.opaque_d = kFlag;
    VS::State::stateFlags.opaque_e = kFlag;
    VS::State::savedEntryDoor.destination_zone_id = kDestination;
    VS::State::savedEntryDoor.destination_room_id = kDestination;
  }
  PresetLiveExit(const PresetLiveExit&) = delete;
  PresetLiveExit& operator=(const PresetLiveExit&) = delete;
  PresetLiveExit(PresetLiveExit&&) = delete;
  PresetLiveExit& operator=(PresetLiveExit&&) = delete;
  ~PresetLiveExit() {
    VS::State::stateFlags = flags_;
    VS::State::savedEntryDoor = door_;
  }

 private:
  VS::State::StateFlags flags_ = VS::State::stateFlags;
  VS::Field::MpdDoorRecord door_ = VS::State::savedEntryDoor;
};

// Restores the settings, visits and display environments the live host
// writes when the test ends.
class LiveHostGuard {
 public:
  LiveHostGuard() = default;
  LiveHostGuard(const LiveHostGuard&) = delete;
  LiveHostGuard& operator=(const LiveHostGuard&) = delete;
  LiveHostGuard(LiveHostGuard&&) = delete;
  LiveHostGuard& operator=(LiveHostGuard&&) = delete;
  ~LiveHostGuard() {
    VS::Input::LiveSettings() = settings_;
    VS::Boot::LiveSessionState().title_visits = visits_;
    VS::Render::fieldLayout = layout_;
  }

 private:
  VS::Input::Settings settings_ = VS::Input::LiveSettings();
  int visits_ = VS::Boot::LiveSessionState().title_visits;
  VS::Render::FieldDisplayLayout layout_ = VS::Render::fieldLayout;
};

void ApplyLiveGameDisplay() {
  title::LiveTitleHost().ApplyGameDisplay(title::PlanGameDisplay(
      {.width = 640,
       .height = 240,
       .projection_distance = 512,
       .background = {.red = 1, .green = 2, .blue = 3}}));
}

// Dirties the live TITLE file globals, and restores them when the test ends.
class DirtyLiveTitleFiles {
 public:
  DirtyLiveTitleFiles() {
    std::ranges::copy(VS::Title::fileMenuElements, elements_.begin());
    VS::Title::fileMessages = nullptr;
    VS::Title::fileMenuElements[3].state = 2;
    VS::Title::fileMenuScreenFade = 9;
    VS::Title::selectionCursorColor = 5;
    VS::Title::selectionCursorPosition = 77;
    VS::Title::transferProgressCounter = 4;
    VS::Title::transferProgressTarget = 0;
    VS::Title::memoryCardMessage = VS::Menu::Files::kTextChecking;
  }
  DirtyLiveTitleFiles(const DirtyLiveTitleFiles&) = delete;
  DirtyLiveTitleFiles& operator=(const DirtyLiveTitleFiles&) = delete;
  DirtyLiveTitleFiles(DirtyLiveTitleFiles&&) = delete;
  DirtyLiveTitleFiles& operator=(DirtyLiveTitleFiles&&) = delete;
  ~DirtyLiveTitleFiles() {
    std::ranges::copy(elements_, std::begin(VS::Title::fileMenuElements));
    VS::Title::fileMenuScreenFade = fade_;
    VS::Title::selectionCursorColor = color_;
    VS::Title::selectionCursorPosition = position_;
    VS::Title::transferProgressCounter = counter_;
    VS::Title::transferProgressTarget = target_;
    VS::Title::memoryCardMessage = saved_message_;
    VS::Title::fileMessages = text_;
  }

 private:
  std::array<VS::Menu::Files::Element, VS::Menu::Files::kElementCount>
      elements_{};
  std::uint8_t fade_ = VS::Title::fileMenuScreenFade;
  std::uint8_t color_ = VS::Title::selectionCursorColor;
  std::int32_t position_ = VS::Title::selectionCursorPosition;
  std::int32_t counter_ = VS::Title::transferProgressCounter;
  std::uint16_t target_ = VS::Title::transferProgressTarget;
  decltype(VS::Title::memoryCardMessage) saved_message_ =
      VS::Title::memoryCardMessage;
  const VS::Content::CardMessages* text_ = VS::Title::fileMessages;
};
}  // namespace
TEST_CASE("Title menu sounds play their effects", "[title][title-menu]") {
  FakeHost host;
  title::PlayNewGameSounds(host);
  title::PlayMenuChangeSound(host);
  title::PlayMenuSelectSound(host);
  title::PlayMenuLeaveSound(host);
  CHECK(host.sounds ==
        std::vector<int>{1, 2, 3, kChangeSound, kSelectSound, kLeaveSound});
  CHECK(title::NewGameChoice() == 0);
}

TEST_CASE("Title exits plan their flags and destinations",
          "[title][title-menu]") {
  CHECK(title::PlanExit(0) ==
        title::ExitPlan{.state_flag_0c = 0,
                        .state_flag_0d = 0,
                        .state_flag_0e = std::nullopt,
                        .destination = title::Destination{.zone = 1}});
  CHECK(title::PlanExit(3) ==
        title::ExitPlan{.state_flag_0c = 0,
                        .state_flag_0d = 1,
                        .state_flag_0e = 1,
                        .destination = title::Destination{.zone = 20}});
  CHECK(title::PlanExit(4) == title::ExitPlan{.state_flag_0c = 0,
                                              .state_flag_0d = 1,
                                              .state_flag_0e = 1,
                                              .destination = title::Destination{
                                                  .zone = 2, .room = 1}});
  CHECK(title::PlanExit(1) == title::ExitPlan{});
  CHECK(title::PlanExit(-1) == title::ExitPlan{});

  FakeHost host;
  title::PrepareExit(host, 3);
  title::PrepareExit(host, 1);
  CHECK(host.exits ==
        std::vector<title::ExitPlan>{title::PlanExit(3), title::ExitPlan{}});
}

TEST_CASE("Title game display plans two buffers", "[title][title-menu]") {
  const title::GameDisplayLayout layout =
      title::PlanGameDisplay({.width = 640,
                              .height = 240,
                              .projection_distance = 512,
                              .background = {.red = 1, .green = 2, .blue = 3}});
  const ScreenRect first{.x = 0, .y = 0, .width = 640, .height = 224};
  const ScreenRect second{.x = 640, .y = 0, .width = 640, .height = 224};
  CHECK(layout.draw_areas[0] == first);
  CHECK(layout.draw_areas[1] == second);
  CHECK(layout.display_areas[0] == second);
  CHECK(layout.display_areas[1] == first);
  CHECK(layout.screen ==
        ScreenRect{.x = 0, .y = 8, .width = 256, .height = 224});
  CHECK(layout.background ==
        VS::Render::ClearColor{.red = 1, .green = 2, .blue = 3});

  FakeHost host;
  host.frame_buffer = 1;
  title::InitializeGameDisplay(
      host, {.width = 320, .height = 240, .projection_distance = 256});
  CHECK(host.events ==
        std::vector<std::string>{"DisplayOff", "GeometryOffset 160,120",
                                 "Projection 256", "ApplyGameDisplay",
                                 "ClearImage", "ShowFrameBuffer 1"});
  CHECK(host.clears == std::vector<ScreenRect>{
                           {.x = 0, .y = 0, .width = 1024, .height = 512}});
}

TEST_CASE("Title game frames swap buffers", "[title][title-menu]") {
  FakeHost host;
  title::PresentGameFrame(host);
  CHECK(host.frame_buffer == 1);
  title::PresentGameFrame(host);
  CHECK(host.frame_buffer == 0);
  CHECK(host.events ==
        std::vector<std::string>{"SetFrameBuffer 1", "AdvanceFrameClock 1",
                                 "ShowFrameBuffer 1", "SetFrameBuffer 0",
                                 "AdvanceFrameClock 1", "ShowFrameBuffer 0"});
}

TEST_CASE("Title new game data resets the game state", "[title][title-menu]") {
  FakeHost host;
  title::InitializeNewGameData(host);
  CHECK(host.events ==
        std::vector<std::string>{
            "ResetSession", "DisplayOff", "GeometryOffset 320,120",
            "Projection 512", "ApplyGameDisplay", "ClearImage",
            "ShowFrameBuffer 0", "ClearStateFlags",
            "RestoreInitialLearnedActions", "ClearProgressRecords",
            "SetBossTimeTrialScores", "ClearAshleySnapshot",
            "ClearSavedEntryDoor", "RestoreNewGameInventory", "SetTickSpeed",
            "SetEntryDoor"});
  CHECK(host.trial == title::TimeTrialScore{.time = -8388608});
  CHECK(host.ashley_bytes == 0x50);
  CHECK(host.tick_speed == 2);
  CHECK(host.door ==
        title::EntryDoor{.tile_x = 4, .tile_z = 2, .surface = 0, .facing = 2});
}

TEST_CASE("Title settings start from the logos on the first visit",
          "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  host.visit_count = 0;
  host.settings = {.sound_output = SoundOutput::kMono,
                   .vibration = Vibration::kOff};
  host.record_packets = false;
  title::InitializeSettings(fixture.context);
  // A first visit restores the device defaults: stereo with vibration on.
  CHECK(host.settings == DeviceSettings{});
  CHECK(host.sound_output == std::optional{SoundOutput::kStereo});
  CHECK(host.disc_volume == 0x7F);
  CHECK(host.modes == title::GameModes{.difficulty = 1, .puzzle_mode = 1});
  CHECK(host.packet_count == 728);
  CHECK(host.Count("ClearImage") == 1);
  REQUIRE(host.events.size() >= 5);
  CHECK(std::vector<std::string>(host.events.end() - 5, host.events.end()) ==
        std::vector<std::string>{"SetSettings", "SetSoundOutput",
                                 "SetDiscMixVolume", "ClearInventoryIndices",
                                 "SetGameModes"});
}

TEST_CASE("Title settings keep the player's choices on later visits",
          "[title][title-menu]") {
  const DeviceSettings chosen{.sound_output = SoundOutput::kMono,
                              .vibration = Vibration::kOff};
  Fixture fixture;
  FakeHost& host = fixture.host;
  host.settings = chosen;
  for (const int visit : {3, 4}) {
    host.visit_count = visit;
    host.events.clear();
    title::InitializeSettings(fixture.context);
    CHECK(host.settings == chosen);
    CHECK(host.sound_output == std::optional{SoundOutput::kMono});
    CHECK(host.events == std::vector<std::string>{
                             "Settings", "ResetPlayerSettings", "SetSettings",
                             "SetSoundOutput", "SetDiscMixVolume",
                             "ClearInventoryIndices", "SetGameModes"});
  }
}

TEST_CASE("Title logos clear and upload their images", "[title][title-menu]") {
  FakeHost host;
  title::ShowPublisherAndDeveloper(host);
  CHECK(host.clears ==
        std::vector<ScreenRect>{{.x = 0, .y = 0, .width = 320, .height = 512}});
  CHECK(host.uploads ==
        std::vector<UploadRecord>{
            {.image = title::Image::kPublisherPalette,
             .area = {.x = 320, .y = 64, .width = 16, .height = 1}},
            {.image = title::Image::kPublisherPixels,
             .area = {.x = 320, .y = 0, .width = 64, .height = 48}},
            {.image = title::Image::kDeveloperLogo,
             .area = {.x = 0, .y = 240, .width = 32, .height = 14}}});
  CHECK(host.polls == 364);
  CHECK(host.events.back() == "DisplayOff");
}

TEST_CASE("Title logos fade the publisher and developer in and out",
          "[title][title-menu]") {
  constexpr std::uint32_t kColour = 0xFFFFFF;
  constexpr std::size_t kDeveloperStart = 364;
  FakeHost host;
  title::ShowPublisherAndDeveloper(host);
  REQUIRE(host.packets.size() == 728);
  CHECK((host.packets[0][2] & kColour) == 0x040404);
  CHECK((host.packets[31][2] & kColour) == 0x808080);
  CHECK((host.packets[363][2] & kColour) == 0);
  CHECK((host.packets[kDeveloperStart][2] & kColour) == 0x040404);
  CHECK(host.packets[0][3] == ((88U << 16U) | 32U));
  CHECK(host.packets[kDeveloperStart][3] == ((104U << 16U) | 96U));
}

TEST_CASE("Title logos alternate the display buffers", "[title][title-menu]") {
  FakeHost host;
  title::ShowPublisherAndDeveloper(host);
  CHECK(host.ticks == 729);
  REQUIRE(host.displays.size() == 729);
  CHECK(host.displays[0] ==
        title::DisplaySetup{
            .display = {.x = 0, .y = 256, .width = 320, .height = 240},
            .screen = {.x = 0, .y = 8, .width = 0, .height = 224},
            .interlaced = false,
            .draw = {.x = 0, .y = 0, .width = 320, .height = 240}});
  CHECK(host.displays[1].display.y == 0);
  CHECK(host.displays[1].draw.y == 256);
  CHECK(host.displays[2].display.y == 256);
}

TEST_CASE("Title developer logo skips to its fade on a button",
          "[title][title-menu]") {
  FakeHost host;
  host.idle = Held(Action::kCross);
  host.record_packets = false;
  title::ShowPublisherAndDeveloper(host);
  CHECK(host.packet_count == 429);
  CHECK(host.polls == 65);
  CHECK(host.displays.size() == 430);
}

TEST_CASE("Title logos release their scene when a wait is cancelled",
          "[title][title-menu]") {
  FakeHost host;
  host.tick_limit = 30;
  CHECK_THROWS_AS(title::ShowPublisherAndDeveloper(host), std::runtime_error);
  CHECK(host.logo_runs == 1);
  CHECK(host.logo_ends == 1);
}

TEST_CASE("Title menu captures its strips and copyright",
          "[title][title-menu]") {
  Fixture fixture;
  title::State& state = fixture.state;
  FakeHost& host = fixture.host;
  title::InitializeMenuItem(state, 5, 0);
  const std::span<std::uint16_t> capture =
      title::InitializeMenu(fixture.context, 3);
  CHECK(capture.size() == kCaptureHalfwords);
  CHECK(state.items[5].is_enabled == 0);
  CHECK(state.items[3] == title::MenuItem{.is_enabled = 1,
                                          .motion = MenuItemMotion::kStationary,
                                          .text_saturation = 0,
                                          .outline_saturation = 0,
                                          .text_position = 64,
                                          .target_position = 64,
                                          .outline_position = 64,
                                          .text_blend_factor = 0});
  CHECK(state.items[0].text_position == 96);
  CHECK(state.items[2].text_position == 32);
  CHECK(state.items[1].is_enabled == 0);
  CHECK(host.stores ==
        std::vector<StoreRecord>{
            {.area = {.x = 192, .y = 448, .width = 160, .height = 64},
             .offset = kStripHalfwords,
             .size = 10240},
            {.area = {.x = 352, .y = 448, .width = 160, .height = 64},
             .offset = 30720,
             .size = 10240},
            {.area = {.x = 678, .y = 376, .width = 180, .height = 24},
             .offset = kCopyrightSource,
             .size = kCopyrightHalfwords}});
  title::ReleaseMenuCapture(host, capture);
  title::ReleaseMenuCapture(host, {});
  CHECK(host.freed == std::vector<std::size_t>{kCaptureHalfwords});
}

TEST_CASE("Title menu refuses a heap without room for its capture",
          "[title][title-menu]") {
  constexpr std::size_t kShortHeap = 100;
  Fixture fixture;
  FakeHost& host = fixture.host;
  host.heap_limit = 0;
  CHECK(title::InitializeMenu(fixture.context, 3).empty());
  CHECK(fixture.state.items[0].is_enabled == 1);
  host.heap_limit = kShortHeap;
  CHECK(title::InitializeMenu(fixture.context, 3).empty());
  CHECK(host.refusals ==
        std::vector<std::string>{"no heap for the title menu capture",
                                 "no heap for the title menu capture"});
  CHECK(host.freed == std::vector<std::size_t>{kShortHeap});
  CHECK(host.stores.empty());
}

TEST_CASE("Title background textures upload the background and menu strip",
          "[title][title-menu]") {
  FakeHost host;
  title::LoadBackgroundTextures(host);
  CHECK(host.uploads ==
        std::vector<UploadRecord>{
            {title::Image::kTitleBackground,
             ScreenRect{.x = 480, .y = 0, .width = 544, .height = 512}},
            {title::Image::kMenuStrip,
             ScreenRect{.x = 0, .y = 448, .width = 544, .height = 64}}});
  CHECK(host.blocks.empty());
  CHECK(host.refusals.empty());
}

TEST_CASE("Title background textures load the palettes",
          "[title][title-menu]") {
  constexpr std::size_t kPaletteLoads = 8;
  FakeHost host;
  title::LoadBackgroundTextures(host);
  REQUIRE(host.loads.size() == 9);
  for (std::size_t item = 0; item < kPaletteLoads; ++item) {
    const LoadRecord& load = host.loads[item];
    CHECK(load.area == ScreenRect{.x = 480,
                                  .y = static_cast<std::int16_t>(384 + item),
                                  .width = 16,
                                  .height = 1});
    CHECK(load.pixels[1] == 0x8800);
  }
  CHECK(host.loads[8].area ==
        ScreenRect{.x = 480, .y = 394, .width = 16, .height = 1});
  CHECK(host.loads[8].pixels[15] == 0xFC62);
}
namespace {
// The synthetic title art with the publisher's indices, one of its palette
// colours and the background's first texel authored, shown through a host.
struct AuthoredTitle {
  std::vector<std::byte> module = VS::test_support::SyntheticTitleModule();
  VS::test_support::TitleArtFiles art =
      VS::test_support::ConvertTitleArt(module);
  VS::Content::ImageDocument publisher = AuthorPublisher(art);
  title::TitleArt title_art{
      title::ManifestTitleImageLoader(art.manifest, art.Reader())};
  FakeHost host;

  AuthoredTitle() {
    host.art = &title_art;
    title::ShowPublisherAndDeveloper(host);
    title::LoadBackgroundTextures(host);
  }

  static VS::Content::ImageDocument AuthorPublisher(
      VS::test_support::TitleArtFiles& art) {
    auto publisher = art.Load("image.title.publisher");
    for (std::uint8_t& index : publisher.image.indices) {
      index = static_cast<std::uint8_t>(15 - index);
    }
    publisher.image.palettes[0][3] = 0x7C1F;
    art.Replace(publisher);
    auto background = art.Load("image.title.background");
    background.image.texels[0] = 0x03E0;
    art.Replace(background);
    return publisher;
  }
};

// TITLE.PRG as the extracted data holds it.
std::vector<std::byte> ReadTitleModule(const std::filesystem::path& root) {
  std::ifstream input(root / "disc" / "TITLE" / "TITLE.PRG", std::ios::binary);
  const std::vector<char> chars{std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>()};
  std::vector<std::byte> module(chars.size());
  std::ranges::transform(chars, module.begin(), [](char value) {
    return static_cast<std::byte>(static_cast<unsigned char>(value));
  });
  return module;
}

// The halfwords TITLE.PRG uploads for its images, in upload order.
std::vector<std::vector<std::uint16_t>> ExpectedTitleUploads(
    std::span<const std::byte> module) {
  constexpr std::size_t kBackgroundHalfwords = std::size_t{544} * 512;
  const auto decoded = VS::Content::DecodeTitleBackgroundOf(module);
  if (!decoded) FAIL(decoded.error());
  const auto words = [module](std::size_t offset, std::size_t count) {
    return VS::test_support::ModuleHalfwords(module, offset, count);
  };
  const auto split =
      decoded->begin() + static_cast<std::ptrdiff_t>(kBackgroundHalfwords);
  return {words(0xA70C, 16),
          words(0xA72C, std::size_t{64} * 48),
          words(0xBF2C, std::size_t{32} * 14),
          {decoded->begin(), split},
          {split, decoded->end()},
          words(0x59A68, std::size_t{64} * 224),
          words(0x60A68, std::size_t{64} * 256),
          words(0x46B68, std::size_t{64} * 224),
          words(0x4DB68, std::size_t{64} * 224),
          words(0x54B68, std::size_t{64} * 158),
          words(0x68A68, 256),
          words(0x68C68, std::size_t{96} * 240)};
}

// The title shown from the open data store's images, up to its menu.
struct StoreTitle {
  title::TitleArt title_art{title::StoreTitleImageLoader()};
  FakeHost host;

  StoreTitle() {
    host.art = &title_art;
    title::ShowPublisherAndDeveloper(host);
    title::LoadBackgroundTextures(host);
  }
};
}  // namespace

TEST_CASE("An authored title image reaches the title's upload",
          "[title][title-menu][title-art]") {
  const AuthoredTitle authored;
  const FakeHost& host = authored.host;
  CHECK(host.refusals.empty());
  REQUIRE(host.upload_words.size() == 5);
  std::vector<std::uint16_t> palette(authored.publisher.image.palettes[0]);
  CHECK(host.upload_words[0] == palette);
  CHECK(host.upload_words[1] ==
        VS::Content::PackedWords(authored.publisher.image));
  CHECK(host.upload_words[1] !=
        VS::test_support::ModuleHalfwords(authored.module, 0xA72C,
                                          std::size_t{64} * 48));
}

TEST_CASE("An authored title background reaches the title's upload",
          "[title][title-menu][title-art]") {
  const AuthoredTitle authored;
  const FakeHost& host = authored.host;
  REQUIRE(host.upload_words.size() == 5);
  // The unauthored developer logo uploads as converted.
  CHECK(host.upload_words[2] ==
        VS::test_support::ModuleHalfwords(authored.module, 0xBF2C,
                                          std::size_t{32} * 14));
  CHECK(host.upload_words[3][0] == 0x03E0);
  CHECK(host.upload_words[3][2] == 0xAAAA);
}

TEST_CASE("Title uploads refuse an authored image of another size",
          "[title][title-menu][title-art]") {
  auto art = VS::test_support::ConvertTitleArt(
      VS::test_support::SyntheticTitleModule());
  auto developer = art.Load("image.title.developer");
  developer.image.height = 12;
  developer.image.indices.resize(std::size_t{128} * 12);
  art.Replace(developer);
  title::TitleArt title_art(
      title::ManifestTitleImageLoader(art.manifest, art.Reader()));
  FakeHost host;
  host.art = &title_art;
  title::ShowPublisherAndDeveloper(host);
  CHECK(host.upload_words.size() == 2);
  REQUIRE(host.refusals.size() == 1);
  CHECK(host.refusals[0].starts_with(
      "title image image.title.developer refused: "));
}

TEST_CASE("Title uploads match TITLE.PRG halfword for halfword",
          "[title][title-menu][title-art][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto module = ReadTitleModule(store->Root());
  const auto expected = ExpectedTitleUploads(module);
  StoreTitle shown;
  CHECK(ContinueFromCard(shown.host) == 3);
  CHECK(shown.host.refusals.empty());
  REQUIRE(shown.host.upload_words.size() == expected.size());
  for (std::size_t upload = 0; upload < expected.size(); ++upload) {
    INFO(upload);
    CHECK(shown.host.upload_words[upload] == expected[upload]);
  }
}

TEST_CASE("Title copyright matches TITLE.PRG halfword for halfword",
          "[title][title-menu][title-art][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto module = ReadTitleModule(store->Root());
  StoreTitle shown;
  CHECK(ContinueFromCard(shown.host) == 3);
  const auto copyright = shown.host.CopyrightPixels();
  CHECK(std::vector(copyright.begin(), copyright.end()) ==
        VS::test_support::ModuleHalfwords(module, 0x449A8,
                                          std::size_t{180} * 24));
}

TEST_CASE("Title display shows before waiting a tick", "[title][title-menu]") {
  FakeHost host;
  title::InitializeTitleDisplay(host);
  CHECK(host.displays ==
        std::vector<title::DisplaySetup>{
            {.display = {.x = 512, .y = 16, .width = 512, .height = 480},
             .screen = {.x = 0, .y = 8, .width = 0, .height = 224},
             .interlaced = true,
             .draw = {.x = 512, .y = 0, .width = 512, .height = 480}}});
  CHECK(host.events == std::vector<std::string>{"PutDisplay", "WaitTick"});
}

TEST_CASE("Title pixel blends mix their channels", "[title][title-menu]") {
  CHECK(title::BlendMenuBackgroundPixel(0x001F, 0x7C00, 16) == 0xBC0F);
  CHECK(title::BlendMenuBackgroundPixel(0x7FFF, 0, 0) == 0x8000);
  CHECK(title::BlendMenuBackgroundPixel(0x7FFF, 0, 32) == 0xFFFF);
  CHECK(title::BlendCopyrightPixel(0x1234, 0x4321, 0) == 0x4321);
  CHECK(title::BlendCopyrightPixel(0x1234, 0x4321, 32) == 0x1234);
  CHECK(title::BlendPaletteEntry(0, 0x1F, 16) == 0x801F);
  CHECK(title::BlendPaletteEntry(0, 0x1F, 8) == 0x800F);
  CHECK(title::BlendPaletteEntry(0, 0x1F, 64) == 0x801C);
}

TEST_CASE("Title menu background blends the captured strips",
          "[title][title-menu]") {
  constexpr std::size_t kBlendOffset = 40960;
  std::vector<std::uint16_t> capture = StripCapture();
  FakeHost host;
  title::BlendMenuBackground(host, capture, 16);
  CHECK(capture[kBlendOffset] == kStripBlended);
  CHECK(capture[0] == kStripTarget);
  CHECK(host.events == std::vector<std::string>{"LoadImage", "LoadImage",
                                                "WaitTicks 4",
                                                "UpdateControllers"});
}

TEST_CASE("Title menu background uploads the blended strips",
          "[title][title-menu]") {
  std::vector<std::uint16_t> capture = StripCapture();
  FakeHost host;
  title::BlendMenuBackground(host, capture, 16);
  REQUIRE(host.loads.size() == 2);
  CHECK(host.loads[0].area ==
        ScreenRect{.x = 192, .y = 448, .width = 160, .height = 64});
  CHECK(host.loads[0].size == 10240);
  CHECK(host.loads[1].area ==
        ScreenRect{.x = 352, .y = 448, .width = 160, .height = 64});
  for (const LoadRecord& load : host.loads) {
    CHECK(std::ranges::all_of(load.pixels, [](std::uint16_t pixel) {
      return pixel == kStripBlended;
    }));
  }
}

TEST_CASE("Title menu background refuses a short capture",
          "[title][title-menu]") {
  FakeHost refused;
  std::vector<std::uint16_t> short_capture(100);
  title::BlendMenuBackground(refused, short_capture, 16);
  title::BlendMenuBackground(refused, {}, 16);
  CHECK(refused.refusals.size() == 1);
  CHECK(refused.loads.empty());
  CHECK(refused.ticks == 8);
  CHECK(refused.polls == 2);
}

TEST_CASE("Title copyright blends over its background", "[title][title-menu]") {
  constexpr std::uint16_t kBackground = 0x1234;
  std::vector<std::uint16_t> capture(kCaptureHalfwords);
  std::ranges::fill(
      std::span(capture).subspan(kCopyrightSource, kCopyrightHalfwords),
      kBackground);
  FakeHost host;
  title::BlendCopyright(host, capture, 0);
  title::BlendCopyright(host, capture, 32);
  REQUIRE(host.loads.size() == 2);
  CHECK(host.loads[0].area ==
        ScreenRect{.x = 678, .y = 376, .width = 180, .height = 24});
  CHECK(host.loads[0].size == kCopyrightHalfwords);
  CHECK(host.loads[0].pixels.front() == FakeHost::kCopyrightPixel);
  CHECK(host.loads[1].pixels.back() == kBackground);
  CHECK(host.events == std::vector<std::string>{
                           "WaitTicks 2", "UpdateControllers", "LoadImage",
                           "WaitTicks 2", "UpdateControllers", "LoadImage"});

  host.copyright.resize(10);
  title::BlendCopyright(host, capture, 0);
  CHECK(host.refusals ==
        std::vector<std::string>{"title copyright smaller than 180x24"});
  CHECK(host.loads.size() == 2);
  CHECK(host.ticks == 6);
}

TEST_CASE("Title item palettes blend between their rows",
          "[title][title-menu]") {
  FakeHost host;
  title::BlendMenuItemClut(host, 3, 16, 0, 1);
  title::BlendMenuItemClut(host, 9, 0, 2, 3);
  title::BlendMenuItemClut(host, 0, 16, 2, 3);
  REQUIRE(host.loads.size() == 3);
  CHECK(host.loads[0].area ==
        ScreenRect{.x = 480, .y = 387, .width = 16, .height = 1});
  CHECK(host.loads[0].pixels[0] == 0);
  CHECK(host.loads[0].pixels[15] == 0xCF9F);
  CHECK(host.loads[1].area ==
        ScreenRect{.x = 480, .y = 393, .width = 16, .height = 1});
  CHECK(host.loads[1].pixels[15] == 0xFC62);
  CHECK(host.loads[2].pixels[15] == 0xAAFC);

  title::BlendMenuItemClut(host, 10, 0, 0, 1);
  title::BlendMenuItemClut(host, -1, 0, 0, 1);
  title::BlendMenuItemClut(host, 0, 0, 4, 1);
  title::BlendMenuItemClut(host, 0, 0, 0, -1);
  CHECK(host.refusals.size() == 4);
  CHECK(host.loads.size() == 3);
}

TEST_CASE("Title selected item fades its text in", "[title][title-menu]") {
  Fixture fixture;
  const title::MenuItem& item = fixture.state.items[0];
  title::InitializeMenuItem(fixture.state, 0, 64);
  Animate(fixture, 16);
  CHECK(item.text_saturation == 128);
  CHECK(item.text_blend_factor == 4);
  CHECK(item.outline_saturation == 0);
}

TEST_CASE("Title selected item settles its outline", "[title][title-menu]") {
  Fixture fixture;
  const title::MenuItem& item = fixture.state.items[0];
  title::InitializeMenuItem(fixture.state, 0, 64);
  Animate(fixture, 19);
  CHECK(item.outline_saturation == 176);
  CHECK(item.text_blend_factor == 16);
  Animate(fixture, 3);
  CHECK(item.outline_saturation == 128);
  Animate(fixture, 1);
  CHECK(item.outline_saturation == 128);
  CHECK(item.outline_position == 64);
  CHECK(fixture.host.loads.size() == 23);
}

TEST_CASE("Title menu ignores items outside its table", "[title][title-menu]") {
  title::State state;
  title::InitializeMenuItem(state, 0, 64);
  const title::State before = state;
  title::InitializeMenuItem(state, 10, 0);
  CHECK(state.items == before.items);
}

TEST_CASE("Title items take a step toward their targets",
          "[title][title-menu]") {
  Fixture fixture;
  const auto& items = fixture.state.items;
  PlaceScrollingItems(fixture.state);
  title::UpdateMenuAnimation(fixture.context);
  CHECK(items[1].text_position == 92);
  CHECK(items[2].text_position == 254);
  CHECK(items[3].text_position == 36);
  CHECK(items[5].text_blend_factor == 2);
  CHECK(fixture.host.loads.size() == 4);
}

TEST_CASE("Title items scroll to their targets", "[title][title-menu]") {
  Fixture fixture;
  const auto& items = fixture.state.items;
  PlaceScrollingItems(fixture.state);
  Animate(fixture, 8);
  CHECK(items[1].text_position == 64);
  CHECK(items[2].text_position == 250);
  CHECK(items[3].text_position == 40);
  CHECK(std::ranges::all_of(std::span(items).subspan(1, 3),
                            [](const title::MenuItem& item) {
                              return item.motion == MenuItemMotion::kStationary;
                            }));
  CHECK(items[4].text_saturation == 64);
  CHECK(items[4].motion == MenuItemMotion::kSubmenu);
  CHECK(fixture.host.loads.size() == 32);
}

TEST_CASE("Title menu items draw their outlines first", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawOutlinedItems(fixture);
  REQUIRE(host.sprites.size() == 34);
  CHECK(host.sprites[0] == title::MenuSprite{title::MenuPart::kOutline, 2, 112,
                                             224, 0, 0, 160, 64, 16, true});
  CHECK(host.sprites[1] == title::MenuSprite{title::MenuPart::kOutline, 0, 184,
                                             288, 0, 0, 144, 64, 64, true});
}

TEST_CASE("Title menu items draw text lines after their outlines",
          "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawOutlinedItems(fixture);
  REQUIRE(host.sprites.size() == 34);
  CHECK(host.sprites[2] == title::MenuSprite{title::MenuPart::kText, 0, 192,
                                             304, 0, 0, 128, 1, 128, false});
  CHECK(host.sprites[33].y == 335);
  CHECK(host.sprites[33].v == 31);
}

TEST_CASE("Title text lines clip and fade above the strip",
          "[title][title-menu]") {
  const auto shown = TextLineAt(64);
  const auto above = TextLineAt(32);
  if (!shown || !above) FAIL("missing title scanline");
  CHECK(above->additive);
  CHECK(above->brightness == 0);
  CHECK(above->x == 176);
  CHECK(above->width == kClippedTextWidth);
  CHECK(above->u == shown->u + 16);
}

TEST_CASE("Title text lines clip and fade below the strip",
          "[title][title-menu]") {
  const auto below = TextLineAt(96);
  if (!below) FAIL("missing title scanline");
  CHECK(below->additive);
  CHECK(below->brightness == 124);
  CHECK(below->x == 224);
  CHECK(below->width == kClippedTextWidth);
}

TEST_CASE("Title text lines clip at the strip's right edge",
          "[title][title-menu]") {
  const auto right = TextLineAt(220);
  if (!right) FAIL("missing title scanline");
  CHECK(right->width == -12);
  CHECK_FALSE(TextLineAt(0).has_value());
}

TEST_CASE("Title outlines skip items outside the menu and follow submenus",
          "[title][title-menu]") {
  const title::MenuItem item{.is_enabled = 1, .text_position = 64};
  CHECK_FALSE(title::TextLineSprite(item, 10, 0).has_value());
  CHECK(title::OutlineSprite(item, 10) == title::MenuSprite{});
  const title::MenuItem submenu{.is_enabled = 1,
                                .motion = MenuItemMotion::kSubmenu,
                                .text_position = 64,
                                .outline_position = 32};
  CHECK(title::OutlineSprite(submenu, 0).x == 184);
  CHECK(title::OutlineSprite(submenu, 0).y == 256);
}

TEST_CASE("Title menu draws the strips and items", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawFirstItem(fixture);
  REQUIRE(host.sprites.size() == 68);
  CHECK(host.sprites[0] == title::MenuSprite{title::MenuPart::kStrip, 0, 176,
                                             256, 0, 0, 160, 64, 128});
  CHECK(host.sprites[1] == title::MenuSprite{title::MenuPart::kStrip, 0, 176,
                                             320, 0, 64, 160, 64, 128});
  CHECK(host.sprites[2].brightness == 8);
  CHECK(host.sprites[2].additive);
}

TEST_CASE("Title menu draws both interlaced fields", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawFirstItem(fixture);
  REQUIRE(host.sprites.size() == 68);
  CHECK(std::ranges::equal(std::span(host.sprites).first(34),
                           std::span(host.sprites).subspan(34)));
  CHECK(host.loads.size() == 1);
}

TEST_CASE("Title menu fields wait between their submissions",
          "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawFirstItem(fixture);
  REQUIRE(host.events.size() == 72);
  CHECK(host.events[0] == "LoadImage");
  CHECK(std::ranges::all_of(
      std::span(host.events).subspan(1, 34),
      [](const std::string& event) { return event == "Submit"; }));
  CHECK(host.events[35] == "WaitTick");
  CHECK(host.events[36] == "UpdateVibrationPatterns");
  CHECK(host.events[71] == "AudioTail");
}

TEST_CASE("Title menu polls input after drawing", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  DrawFirstItem(fixture);
  title::DrawMenuAndPollInput(fixture.context);
  CHECK(host.events.back() == "UpdateControllers");
  CHECK(host.events[host.events.size() - 2] == "WaitTick");
}

TEST_CASE("Title transition tile covers the screen", "[title][title-menu]") {
  const title::MenuFade tile = title::TransitionTile();
  CHECK(tile.subtract == 8);
  CHECK(tile.width == 640);
  CHECK(tile.height == 480);
}

TEST_CASE("Title vibration submenu toggles and confirms",
          "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  ToggleVibration(fixture);
  CHECK(host.sounds == std::vector<int>{kChangeSound, kSelectSound});
  CHECK(host.settings.vibration == Vibration::kOn);
  CHECK(host.presets == std::vector<int>{0});
  CHECK(host.polls == 42);
  CHECK(host.script.empty());
}

TEST_CASE("Title vibration submenu closes its choices", "[title][title-menu]") {
  Fixture fixture;
  const auto& items = fixture.state.items;
  ToggleVibration(fixture);
  CHECK(items[5].is_enabled == 0);
  CHECK(items[6].is_enabled == 0);
  CHECK(items[2].motion == MenuItemMotion::kStationary);
  CHECK(items[2].text_position == 64);
  CHECK(items[2].outline_position == 64);
  CHECK(items[2].text_blend_factor == 16);
}

TEST_CASE("Title vibration submenu returns its neighbours",
          "[title][title-menu]") {
  Fixture fixture;
  const auto& items = fixture.state.items;
  ToggleVibration(fixture);
  CHECK(items[1].text_position == 32);
  CHECK(items[1].motion == MenuItemMotion::kStationary);
  CHECK(items[3].text_position == 96);
  CHECK(items[3].motion == MenuItemMotion::kStationary);
}

TEST_CASE("Title vibration submenu leaves on Cross", "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  host.log_frames = false;
  host.record_packets = false;
  host.settings.vibration = Vibration::kOn;
  PlaceMainItems(fixture.state, 2);
  Repeat(host.script, 24);
  host.idle = Held(Action::kCross);
  title::ShowVibrationSettings(fixture.context);
  CHECK(host.sounds == std::vector<int>{kLeaveSound});
  CHECK(host.Count("SetSettings") == 0);
  CHECK(host.presets.empty());
  CHECK(host.polls == 35);
}

TEST_CASE("Title sound submenu switches to mono", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  SwitchToMono(fixture);
  CHECK(host.sounds == std::vector<int>{kChangeSound, kSelectSound});
  CHECK(host.settings.sound_output == SoundOutput::kMono);
  CHECK(host.sound_output == std::optional{SoundOutput::kMono});
  CHECK(host.disc_volume == 0x7F);
}

TEST_CASE("Title sound submenu closes and returns its items",
          "[title][title-menu]") {
  Fixture fixture;
  const auto& items = fixture.state.items;
  SwitchToMono(fixture);
  CHECK(items[4].is_enabled == 0);
  CHECK(items[7].is_enabled == 0);
  CHECK(items[3].text_position == 64);
  CHECK(items[2].text_position == 32);
  CHECK(items[0].text_position == 96);
}

// Each submenu opens at the current setting, so confirming it at once keeps
// that setting.
TEST_CASE("Title submenus open at the current setting", "[title][title-menu]") {
  const DeviceSettings current =
      GENERATE(DeviceSettings{.sound_output = SoundOutput::kStereo,
                              .vibration = Vibration::kOn},
               DeviceSettings{.sound_output = SoundOutput::kMono,
                              .vibration = Vibration::kOff});
  for (const bool sound : {false, true}) {
    Fixture fixture;
    FakeHost& host = fixture.host;
    host.log_frames = false;
    host.record_packets = false;
    host.settings = current;
    PlaceMainItems(fixture.state, sound ? 3 : 2);
    Repeat(host.script, 24);
    host.script.push_back(Held(Action::kCircle));
    if (sound) {
      title::ShowSoundSettings(fixture.context);
      CHECK(host.sound_output == std::optional{current.sound_output});
    } else {
      title::ShowVibrationSettings(fixture.context);
      CHECK(host.presets.size() ==
            (current.vibration == Vibration::kOn ? 1U : 0U));
    }
    CHECK(host.settings == current);
    CHECK(host.sounds == std::vector<int>{kSelectSound});
  }
}

TEST_CASE("Title menu commands confirm and leave on held actions",
          "[title][title-menu][input]") {
  CHECK(title::MenuCommandsFor({}) == title::MenuCommands{});
  CHECK(title::MenuCommandsFor(Held(Action::kSquare)) ==
        title::MenuCommands{.any = true});
  for (const Action confirm : {Action::kStart, Action::kCircle}) {
    CHECK(title::MenuCommandsFor(Held(confirm)) ==
          title::MenuCommands{.any = true, .confirm = true});
  }
  CHECK(title::MenuCommandsFor(Held(Action::kCross)) ==
        title::MenuCommands{.any = true, .back = true});
}

TEST_CASE("Title menu commands toggle on presses and step while held",
          "[title][title-menu][input]") {
  using VS::Input::ActionSet;
  using VS::Input::ActionState;
  // Toggling needs a new press; a held direction only steps.
  CHECK(title::MenuCommandsFor(Held(Action::kUp)) ==
        title::MenuCommands{.any = true, .step = -1});
  CHECK(title::MenuCommandsFor(Pressed(Action::kUp)) ==
        title::MenuCommands{.any = true, .toggle = true, .step = -1});
  CHECK(title::MenuCommandsFor(Pressed(Action::kSelect)) ==
        title::MenuCommands{.any = true, .toggle = true, .step = 1});
  CHECK(title::MenuCommandsFor(Held(Action::kRight)).step == 1);
  CHECK(title::MenuCommandsFor(Held(Action::kLeft)).step == -1);
  CHECK_FALSE(title::MenuCommandsFor(Pressed(Action::kLeft)).toggle);
  // Previous and next together cancel out.
  const ActionState both{.held = ActionSet{Action::kLeft, Action::kDown},
                         .pressed = {}};
  CHECK(title::MenuCommandsFor(both).step == 0);
}

TEST_CASE("Title run starts a new game", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  CHECK(RunNewGame(fixture) == 0);
  CHECK(host.refusals ==
        std::vector<std::string>{"title selection outside the main menu"});
  CHECK(host.sounds == std::vector<int>{1, 2, 3});
  CHECK(host.exits == std::vector<title::ExitPlan>{title::PlanExit(0)});
  CHECK(host.visit_count == 2);
  CHECK(host.events.back() == "DisplayOff");
}

TEST_CASE("Title run fades out and releases its captures",
          "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  CHECK(RunNewGame(fixture) == 0);
  CHECK(host.tiles == 64);
  CHECK(host.blocks.size() == 1);
  CHECK(host.freed.size() == 1);
  REQUIRE(host.stores.size() == 4);
  CHECK(host.stores[3] ==
        StoreRecord{.area = {.x = 688, .y = 256, .width = 160, .height = 128},
                    .offset = 0,
                    .size = kStripHalfwords});
}

TEST_CASE("Title run sets a new game up in order", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  CHECK(RunNewGame(fixture) == 0);
  CHECK(host.Count("StopIntroMovie") == 1);
  CHECK(host.Precedes("ResetSession", "SetGameModes"));
  CHECK(host.Precedes("SetGameModes", "ClearIntroMoviePlaying"));
  CHECK(host.Precedes("StartIntroMovie", "DisplayOn"));
}

TEST_CASE("Returning from the command menu opens title without the movie",
          "[title-menu][preset]") {
  Fixture fixture;
  fixture.context.direct_menu = true;
  CHECK(RunNewGame(fixture) == 0);
  CHECK(fixture.host.Count("StartIntroMovie") == 0);
  CHECK(fixture.host.Count("PlayIntroMovie") == 0);
  CHECK(fixture.host.Precedes("ResetSession", "DisplayOn"));
  CHECK(fixture.host.exits == std::vector<title::ExitPlan>{title::PlanExit(0)});
}

TEST_CASE("Title fade services the soundtrack before its 100 ms queue runs dry",
          "[title][title-menu][intro-audio]") {
  Fixture fixture;
  REQUIRE(RunNewGame(fixture) == 0);
  constexpr int kMaxRefillTicks = 4;  // Two ticks of headroom for presentation.
  CHECK(fixture.host.audio_tails > 0);
  CHECK(fixture.host.longest_audio_gap <= kMaxRefillTicks);
}

TEST_CASE("Title run plays an opening cutscene after idling",
          "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  PrepareIdleRun(host);
  CHECK(title::Run(fixture.context) == 3);
  CHECK_FALSE(host.clear_save_pending);
  CHECK(host.exits == std::vector<title::ExitPlan>{title::PlanExit(3)});
  CHECK(host.sounds.empty());
  CHECK(host.visit_count == 1);
  CHECK(host.clears.size() == 4);
}

TEST_CASE("Title run stages the cleared game before its cutscene",
          "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  PrepareIdleRun(host);
  CHECK(title::Run(fixture.context) == 3);
  CHECK(host.Precedes("StageClearGame", "ClearPendingClearSave"));
  CHECK(host.Precedes("SetVisitCount 0", "InitializeFileDisplay"));
  CHECK(host.Precedes("InitializeFileDisplay", "ResetSession"));
}

TEST_CASE("Title run plays the second cutscene on the next idle",
          "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  PrepareIdleRun(host);
  CHECK(title::Run(fixture.context) == 3);
  CHECK(title::Run(fixture.context) == 4);
  CHECK(host.exits.back() == title::PlanExit(4));
  CHECK(host.visit_count == 2);
  CHECK(host.clears.size() == 5);
}

namespace {

// Chooses Continue and loads a game on the third poll.
int RunContinueFromLoadedGame(Fixture& fixture) {
  FakeHost& host = fixture.host;
  PrepareRun(host);
  host.script = {Held(Action::kDown)};
  Repeat(host.script, 10);
  host.script.push_back(Held(Action::kStart));
  host.card_steps = {0, 1};
  host.load_results = {0, 0, 1};
  return title::Run(fixture.context);
}

}  // namespace

TEST_CASE("Title run continues from a loaded game", "[title][title-menu]") {
  Fixture fixture;
  const FakeHost& host = fixture.host;
  CHECK(RunContinueFromLoadedGame(fixture) == 1);
  CHECK(host.sounds == std::vector<int>{kChangeSound, kSelectSound});
  CHECK(host.load_menu_calls == std::vector<int>{2, 0, 0, 0});
  CHECK(host.exits == std::vector<title::ExitPlan>{title::ExitPlan{}});
  CHECK(fixture.state.items[1].text_position == 64);
  CHECK(fixture.state.items[2].is_enabled == 1);
}

TEST_CASE("Enhanced title exit needs a fresh confirmation after choosing Yes",
          "[title-menu][title-exit]") {
  Fixture fixture;
  auto& host = fixture.host;
  PrepareRun(host);
  fixture.context.enhanced = true;
  fixture.context.direct_menu = GENERATE(false, true);
  host.initial_selection = GENERATE(0, 1);
  for (int up = 0; up <= host.initial_selection; ++up) {
    host.script.push_back(Pressed(Action::kUp));
    Repeat(host.script, 10);
  }
  host.script.push_back(Pressed(Action::kCircle));
  Repeat(host.script, 5, Held(Action::kCircle));
  host.script.push_back(Pressed(Action::kCircle));  // Default No.
  host.script.push_back(Pressed(Action::kCircle));
  host.script.push_back(Pressed(Action::kDown));
  host.script.push_back(Pressed(Action::kCross));
  host.script.push_back(Pressed(Action::kStart));
  host.script.push_back(Pressed(Action::kUp));
  host.script.push_back(Pressed(Action::kCircle));
  CHECK(title::Run(fixture.context) ==
        static_cast<int>(title::MenuItemId::kExitDesktop));
  CHECK(host.script.empty());
  CHECK(host.exits.empty());
  CHECK(host.load_menu_calls.empty());
  CHECK(host.save_menu_calls.empty());
}

TEST_CASE("Title run uploads its images before continuing a loaded game",
          "[title][title-menu]") {
  constexpr std::size_t kDebugFontUpload = 6;
  Fixture fixture;
  const FakeHost& host = fixture.host;
  CHECK(RunContinueFromLoadedGame(fixture) == 1);
  REQUIRE(host.uploads.size() == 9);
  CHECK(host.uploads[0].image == title::Image::kTitleBackground);
  CHECK(host.uploads[1].image == title::Image::kMenuStrip);
  CHECK(host.uploads[kDebugFontUpload] ==
        UploadRecord{.image = title::Image::kDebugFont,
                     .area = {.x = 960, .y = 66, .width = 64, .height = 158}});
}

TEST_CASE("Title run shows the menu again after leaving Continue",
          "[title][title-menu]") {
  Fixture fixture;
  FakeHost& host = fixture.host;
  PrepareRun(host);
  host.initial_selection = 1;
  host.script = {Held(Action::kStart)};
  Repeat(host.script, 64);
  host.script.push_back(Held(Action::kStart));
  host.load_results = {-1, 1};
  CHECK(title::Run(fixture.context) == 1);
  CHECK(host.Count("StartIntroMovie") == 2);
  CHECK(host.sounds == std::vector<int>{kSelectSound, kSelectSound});
  CHECK(host.load_menu_calls == std::vector<int>{2, 0, 2, 0});
  CHECK(host.blocks.size() == 2);
  CHECK(host.freed.size() == 2);
  CHECK(host.exits == std::vector<title::ExitPlan>{title::ExitPlan{}});
  CHECK(host.script.empty());
}

TEST_CASE("Title clear-save screen saves then reminds", "[title][title-menu]") {
  FakeHost host;
  SaveThenRemind(host);
  CHECK(host.save_menu_calls == std::vector<int>{1, 0, 1, 0});
  CHECK(host.reminder_calls == std::vector<int>{1, 0, 0});
  CHECK(host.Count("ShowSavePrompt") == 1);
  CHECK(host.Count("ReleaseCardResources") == 1);
  CHECK(host.events.back() == "DisplayOff");
  CHECK(host.uploads.size() == 7);
}

TEST_CASE("Title clear-save screen runs a frame per menu step",
          "[title][title-menu]") {
  FakeHost host;
  SaveThenRemind(host);
  CHECK(host.clock_advances == 36);
  CHECK(host.file_swaps == 36);
  CHECK(host.cipher_steps == 36);
  CHECK(host.polls == 36);
  CHECK(host.exit_fades == 31);
  CHECK(host.file_draws == 3);
}

TEST_CASE("Title clear-save screen leaves when saving is declined",
          "[title][title-menu]") {
  FakeHost host;
  host.log_frames = false;
  host.save_results = {0, -1};
  host.reminder_results = {3};
  title::ShowClearSaveScreen(host);
  CHECK(host.clock_advances == 35);
  CHECK(host.exit_fades == 31);
  CHECK(host.file_draws == 2);
  CHECK(host.save_menu_calls == std::vector<int>{1, 0, 0});
  CHECK(host.reminder_calls == std::vector<int>{1, 0});
  CHECK(host.Precedes("StepCardResources 1", "StepCardResources 0"));
}

TEST_CASE("Title continue screen returns the load menu's result",
          "[title][title-menu]") {
  FakeHost host;
  CHECK(ContinueFromCard(host) == 3);
  using title::Image;
  CHECK(host.uploads ==
        std::vector<UploadRecord>{
            {Image::kSaveUiPageZero, {768, 0, 64, 224}},
            {Image::kSaveUiPageOne, {448, 256, 64, 256}},
            {Image::kSaveFontPageZero, {832, 0, 64, 224}},
            {Image::kSaveFontPageOne, {896, 0, 64, 224}},
            {Image::kDebugFont, {960, 66, 64, 158}},
            {Image::kSaveBackgroundPalette, {768, 227, 256, 1}},
            {Image::kSaveBackgroundPixels, {672, 256, 96, 240}}});
  CHECK(host.clears ==
        std::vector<ScreenRect>{{640, 256, 32, 240}, {768, 256, 32, 240}});
  CHECK(host.events.back() == "DisplayOff");
}

TEST_CASE("Title continue screen runs the load menu's frames",
          "[title][title-menu]") {
  FakeHost host;
  CHECK(ContinueFromCard(host) == 3);
  CHECK(host.clock_advances == 5);
  CHECK(host.polls == 5);
  CHECK(host.file_draws == 1);
  CHECK(host.load_menu_calls == std::vector<int>{2, 0, 0});
  CHECK(host.Precedes("InitializeFileDisplay", "AdvanceFrameClock 2"));
  CHECK(host.Precedes("ResetFileElements", "ReleaseCardResources"));
}

TEST_CASE("Title live exit keeps the state for a loaded game",
          "[title][title-menu]") {
  const PresetLiveExit preset;
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  title::PrepareLiveExit(1);
  CHECK(flags.opaque_c == 0);
  CHECK(flags.opaque_d == 0);
  CHECK(flags.opaque_e == PresetLiveExit::kFlag);
  CHECK(VS::State::savedEntryDoor.destination_zone_id ==
        PresetLiveExit::kDestination);
}

TEST_CASE("Title live exit writes the state flags and entry door",
          "[title][title-menu]") {
  const PresetLiveExit preset;
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  const VS::Field::MpdDoorRecord& door = VS::State::savedEntryDoor;
  title::PrepareLiveExit(1);
  title::PrepareLiveExit(4);
  CHECK(flags.opaque_d == 1);
  CHECK(flags.opaque_e == 1);
  CHECK(door.destination_zone_id == 2);
  CHECK(door.destination_room_id == 1);
}

TEST_CASE("Title live exit sends a new game to its first room",
          "[title][title-menu]") {
  const PresetLiveExit preset;
  const VS::State::StateFlags& flags = VS::State::stateFlags;
  const VS::Field::MpdDoorRecord& door = VS::State::savedEntryDoor;
  title::PrepareLiveExit(1);
  title::PrepareLiveExit(4);
  title::PrepareLiveExit(0);
  CHECK(flags.opaque_d == 0);
  CHECK(flags.opaque_e == 1);
  CHECK(door.destination_zone_id == 1);
  CHECK(door.destination_room_id == 0);
}

TEST_CASE("Title live host binds settings and visits", "[title][title-menu]") {
  const LiveHostGuard guard;
  title::Host& host = title::LiveTitleHost();
  CHECK(&title::LiveTitleHost() == &host);
  host.SetSettings(
      {.sound_output = SoundOutput::kMono, .vibration = Vibration::kOff});
  CHECK(VS::Input::LiveSettings().mono_sound == 1);
  CHECK(VS::Input::LiveSettings().vibration_on == 0);
  CHECK(host.Settings() == DeviceSettings{.sound_output = SoundOutput::kMono,
                                          .vibration = Vibration::kOff});
  host.SetVisitCount(5);
  CHECK(VS::Boot::LiveSessionState().title_visits == 5);
  CHECK(host.VisitCount() == 5);
}

TEST_CASE("Title live host draws the game into the second buffer",
          "[title][title-menu]") {
  const LiveHostGuard guard;
  ApplyLiveGameDisplay();
  const auto& layout = VS::Render::fieldLayout;
  CHECK(layout.draw_areas[1] == VS::Render::ScreenRect{640, 0, 640, 224});
  CHECK(layout.clear == VS::Render::ClearColor{1, 2, 3});
}

TEST_CASE("Title live host shows the game from the other buffer",
          "[title][title-menu]") {
  const LiveHostGuard guard;
  ApplyLiveGameDisplay();
  const auto& layout = VS::Render::fieldLayout;
  CHECK(layout.display_areas[0].x == 640);
  CHECK(layout.screen == VS::Render::ScreenRect{0, 8, 256, 224});
  CHECK(layout.display_areas[1].x == 0);
}

TEST_CASE("Title live file elements reset to the title's defaults",
          "[title][title-savefiles]") {
  constexpr std::uint16_t kDefaultTarget = 0x180;
  const DirtyLiveTitleFiles dirty;
  VS::Menu::Files::ResetLiveTitleElements();
  CHECK(std::ranges::all_of(VS::Title::fileMenuElements,
                            [](const VS::Menu::Files::Element& element) {
                              return element.state == 0;
                            }));
  CHECK(VS::Title::fileMenuScreenFade == 0);
  CHECK(VS::Title::selectionCursorColor == 0);
  CHECK(VS::Title::selectionCursorPosition == 0);
  CHECK(VS::Title::transferProgressCounter == 0);
  CHECK(VS::Title::transferProgressTarget == kDefaultTarget);
  CHECK_FALSE(VS::Title::memoryCardMessage);
}

TEST_CASE("Title live file animations complete after a reset",
          "[title][title-savefiles]") {
  namespace files = VS::Menu::Files;
  const DirtyLiveTitleFiles dirty;
  CHECK_FALSE(files::AreLiveTitleAnimationsComplete());
  files::State owned;
  files::ResetLiveTitleElements(owned);
  CHECK(files::AreLiveTitleAnimationsComplete(owned));
  owned.elements[0].state =
      static_cast<std::uint8_t>(files::ElementState::kAnimateX);
  CHECK_FALSE(files::AreLiveTitleAnimationsComplete(owned));
  CHECK(files::AreLiveTitleAnimationsComplete());
  CHECK_FALSE(files::InitializeLiveTitleElement(0, 0, 0, 0));
}

TEST_CASE("Missing title messages cancel before a clear-save choice",
          "[title][title-savefiles][card-refusal]") {
  namespace files = VS::Menu::Files;
  const DirtyLiveTitleFiles dirty;
  files::State owned;
  VS::Game::Save::FileMenuLiveResources resources;
  resources.files_state = &owned;
  REQUIRE(files::UpdateLiveClearSaveReminder(1, owned, resources) == 0);
  CHECK(files::UpdateLiveClearSaveReminder(0, owned, resources) == 2);
  CHECK(files::AreLiveTitleAnimationsComplete(owned));
}

TEST_CASE("Title clear-save reminder keeps its options in the owned state",
          "[title][title-savefiles]") {
  namespace files = VS::Menu::Files;
  constexpr std::int16_t kOffscreenX = 320;
  const DirtyLiveTitleFiles dirty;
  VS::Content::CardMessages text{};
  text[files::kIndexYesOption].text = {
      {VS::Content::TextTokenKind::kGlyph, "Y"}};
  text[files::kIndexYesOption + 1].text = {
      {VS::Content::TextTokenKind::kGlyph, "N"}};
  VS::Title::fileMessages = &text;
  files::State owned;
  files::ResetLiveTitleElements(owned);
  VS::Game::Save::FileMenuLiveResources resources;
  resources.files_state = &owned;

  CHECK(files::UpdateLiveClearSaveReminder(1, owned, resources) == 0);
  CHECK(files::UpdateLiveClearSaveReminder(0, owned, resources) == 0);
  CHECK(files::UpdateLiveClearSaveReminder(0, owned, resources) == 0);
  CHECK(owned.reminder_step == 2);
  for (const std::size_t option : {1U, 2U}) {
    CAPTURE(option);
    CHECK(owned.elements[option].state ==
          static_cast<std::uint8_t>(files::ElementState::kAnimateX));
    CHECK(owned.elements[option].x == kOffscreenX);
    CHECK(owned.elements[option].text ==
          text[files::kIndexYesOption + option - 1].text);
  }
  CHECK_FALSE(files::AreLiveTitleAnimationsComplete(owned));
}

TEST_CASE("Title card readiness restarts and TITLE keeps no module symbols",
          "[title][title-savecard]") {
  CHECK(VS::Save::MemoryCard::AdvanceLiveTitleCardReadiness(1) == 0);
  CHECK(VS::Save::MemoryCard::AdvanceLiveTitleCardReadiness(2) == 0);
  const auto in_title = [](const char* module) {
    return module != nullptr && std::string_view(module) == "TITLE/TITLE.PRG";
  };
  CHECK(std::ranges::none_of(
      VS::Content::ModuleSymbols(),
      [&in_title](const VS::Content::ModuleSymbol& symbol) {
        return in_title(symbol.module);
      }));
  CHECK(std::ranges::none_of(
      VS::Content::ModulePointerTables(),
      [&in_title](const VS::Content::ModulePointerTable& table) {
        return in_title(table.module);
      }));
}
