// Hand-maintained (tools/port/owned.csv).
// Binds the typed cube-puzzle start, results and quit screens
// (CubePuzzleLifecycle.cpp) to the Results module state, the disc queue, the
// heap, LoadImage, the texture pages, the sound effects and the live draws.
#include "Menu/Results/CubePuzzleLifecycleLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

#include "Audio/SfxLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DiscQueue.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/Room.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Results/CubePuzzle.hpp"
#include "Menu/Results/CubePuzzleLifecycle.hpp"
#include "Menu/Results/CubePuzzleText.hpp"
#include "Menu/Results/CubePuzzleTextLive.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawing.hpp"
#include "Menu/Results/ResultsDrawingLive.hpp"
#include "Menu/Results/ResultsPalette.hpp"
#include "Menu/Results/TimeAttack.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/TexturePagesLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;

namespace VS::Menu::Results {
namespace {
static_assert(std::size(clutBuf) == kResultsClutWords);

// Refusals so far; each warning repeats at each power of two.
std::uint64_t refusals = 0;

void RefuseCall(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.results", "Cube-puzzle {} refused {} ({} refusals)",
                      call, reason, refusals);
  }
}

[[nodiscard]] std::string_view Describe(CubePuzzleRefusal refusal) {
  switch (refusal) {
    case CubePuzzleRefusal::kImage:
      return "an image the asset cannot hold";
    case CubePuzzleRefusal::kPalette:
      return "a palette shorter than 160 colors";
    case CubePuzzleRefusal::kRecords:
      return "an asset too short for the puzzle records";
    case CubePuzzleRefusal::kRoom:
      return "the record lookup without a minimap room";
  }
  return "an unknown refusal";
}

// The original's per-initializer statics: the request and the file buffer.
struct AssetLoad {
  VS::Content::DiscQueueSlot* request = nullptr;
  void* buffer = nullptr;
};

AssetLoad iqLoad;
AssetLoad escLoad;

class LiveCubePuzzleLoad final : public CubePuzzleLoadHost {
 public:
  LiveCubePuzzleLoad(std::string_view call, AssetLoad& load,
                     const VS::Content::DiscFile& file)
      : call_(call), load_(load), file_(file) {}

  void ReserveTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                           std::int32_t owner) override {
    Render::ReserveLiveTexturePageRange(first_page, page_count, owner);
  }
  void BeginAssetRead(CubePuzzleAsset /*asset*/) override {
    load_.buffer = Core::Memory::AllocateLiveFromHighEnd(
        static_cast<std::size_t>(file_.size));
    if (load_.buffer == nullptr) {
      RefuseCall(call_, "a read without a buffer");
      load_.request = nullptr;
      return;
    }
    load_.request = Content::AllocateLiveDiscRequest(&file_);
    if (load_.request != nullptr) {
      Content::EnqueueLiveDiscRequest(load_.request, load_.buffer);
    } else {
      load_.request =
          Content::CompleteLiveRefusedDiscRequest(&file_, load_.buffer);
    }
  }
  bool AssetReadLoaded() override {
    if (load_.request == nullptr) {
      // Nothing can arrive; the initializer goes on with no asset.
      RefuseCall(call_, "a poll without a read");
      return true;
    }
    return load_.request->state == VS::Content::DiscRequestState::kLoaded;
  }
  std::span<std::byte> LoadedAsset() override {
    if (load_.buffer == nullptr || load_.request == nullptr) {
      return {};
    }
    const std::expected<std::size_t, Core::Memory::HeapError> capacity =
        Core::Memory::LivePayloadCapacity(load_.buffer);
    if (!capacity.has_value()) {
      RefuseCall(call_, "a buffer outside the heap");
      return {};
    }
    const std::size_t bytes =
        std::min(static_cast<std::size_t>(std::max(file_.size, 0)), *capacity);
    return {static_cast<std::byte*>(load_.buffer), bytes};
  }
  void UploadImage(const Render::ScreenRect& area,
                   std::span<const std::byte> pixels) override {
    RECT rect{};
    setRECT(&rect, area.x, area.y, area.width, area.height);
    // LoadImage only reads the pixels.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                         const_cast<std::byte*>(pixels.data())));
  }
  // The original read the scene's first room without checking the scene.
  std::optional<CubePuzzleRoom> CurrentRoom() override {
    if (VS::Field::roomData.minimap_scene == nullptr) {
      return std::nullopt;
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const scene =
        reinterpret_cast<const std::byte*>(VS::Field::roomData.minimap_scene);
    const std::optional<Field::SceneRoomAddress> room =
        Field::CurrentSceneRoomAddress(
            {scene, VS::Field::roomData.header.minimap_scene_length});
    if (!room.has_value()) {
      return std::nullopt;
    }
    return CubePuzzleRoom{.zone_id = room->zone_id, .map_id = room->map_id};
  }
  void ReleaseAssetRead() override {
    Content::ReleaseLiveDiscRequest(load_.request);
    load_.request = nullptr;
  }
  void FreeAssetBuffer() override {
    if (load_.buffer == nullptr) {
      RefuseCall(call_, "a free without a buffer");
      return;
    }
    Core::Memory::FreeLiveFromHighEnd(load_.buffer);
    load_.buffer = nullptr;
  }
  void Refuse(CubePuzzleRefusal refusal) override {
    RefuseCall(call_, Describe(refusal));
  }

 private:
  std::string_view call_;
  AssetLoad& load_;
  const VS::Content::DiscFile& file_;
};

class LiveClutTarget final : public ResultsClutTarget {
 public:
  void Upload(const Render::ScreenRect& area,
              std::span<const std::uint16_t> colors) override {
    RECT rect{};
    setRECT(&rect, area.x, area.y, area.width, area.height);
    // LoadImage only reads the colors.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                         const_cast<std::uint16_t*>(colors.data())));
  }
};

void PulseClut(std::span<std::uint16_t, kResultsClutWords> clut,
               int blend_weight) {
  LiveClutTarget target;
  PulseCubePuzzleClut(clut, blend_weight, target);
}

// Draws and pulses the record the update runs on.
class LiveCubePuzzleScreen final : public CubePuzzleScreenHost {
 public:
  explicit LiveCubePuzzleScreen(ResultsScreenState& record) : record_(record) {}
  void PlaySfx(std::int32_t group, std::int32_t effect) override {
    Audio::LivePlaySfxCentered(group, effect);
  }
  void StopSfx(std::int32_t group, std::int32_t effect) override {
    Audio::LiveStopSfx(group, effect);
  }
  void RetireTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                          std::int32_t owner) override {
    Render::RetireLiveTexturePageRange(first_page, page_count, owner);
  }
  void PulsePalette(std::int32_t blend_weight) override {
    PulseClut(record_.clut, blend_weight);
  }
  void DrawMessage(CubePuzzleMessage message, ResultsPoint origin,
                   std::int32_t timer) override {
    switch (message) {
      case CubePuzzleMessage::kEvolveOrDie:
        LiveDrawEvolveOrDie(origin.x, origin.y, timer);
        break;
      case CubePuzzleMessage::kAverageTime:
        LiveDrawAverageTimeHeading(origin.x, origin.y, timer);
        break;
      case CubePuzzleMessage::kParTime:
        LiveDrawCubePuzzleParTimeWith(origin.x, origin.y, timer,
                                      record_.par_seconds);
        break;
      case CubePuzzleMessage::kCountingTime:
        LiveDrawCountingCubePuzzleTime(origin.x, origin.y, timer);
        break;
      case CubePuzzleMessage::kFoodChain:
        LiveDrawFoodChain(origin.x, origin.y, timer);
        break;
      case CubePuzzleMessage::kGivingUp:
        LiveDrawGivingUp(origin.y, timer);
        break;
      case CubePuzzleMessage::kChicken:
        LiveDrawChicken(origin.y, timer);
        break;
    }
  }
  void DrawRank(ResultsPoint origin, std::int32_t timer,
                std::int32_t rank) override {
    LiveDrawCubePuzzleRank(origin.x, origin.y, timer, rank);
  }
  void DrawPrompt(ResultsPoint origin, std::int32_t slide_timer,
                  std::int32_t bounce_timer) override {
    LiveDrawPressButtonPrompt(origin.x, origin.y, slide_timer, bounce_timer);
  }

 private:
  ResultsScreenState& record_;
};

[[nodiscard]] CubePuzzleScreen LiveScreen(const ResultsScreenState& record) {
  const GameClearScreen& screen = record.screen;
  return {.load_step = VS::Battle::submenuState,
          .timer = screen.timer,
          .screen_state = screen.phase,
          .animation = screen.reel.speed,
          .on_screen_map_completion = screen.readouts.map.shown,
          .on_screen_score = screen.readouts.score.shown,
          .buff_reel_selection = screen.reel.selection};
}

void StoreScreen(const CubePuzzleScreen& cube, ResultsScreenState& record) {
  VS::Battle::submenuState = cube.load_step;
  GameClearScreen& screen = record.screen;
  screen.timer = cube.timer;
  screen.phase = cube.screen_state;
  screen.reel.speed = cube.animation;
  screen.readouts.map.shown = cube.on_screen_map_completion;
  screen.readouts.score.shown = cube.on_screen_score;
  screen.reel.selection = cube.buff_reel_selection;
}

[[nodiscard]] CubePuzzleRating LiveRating(const ResultsScreenState& record) {
  return {.par_seconds = record.par_seconds, .rank_cap = record.rank_cap};
}

void StoreRating(CubePuzzleRating rating, ResultsScreenState& record) {
  record.par_seconds = rating.par_seconds;
  record.rank_cap = rating.rank_cap;
}

// The flags' fields are plain char; the original loads them unsigned.
[[nodiscard]] CubePuzzleClock LiveClock() {
  return {
      .minutes =
          static_cast<std::uint8_t>(VS::State::stateFlags.puzzle_timer_minutes),
      .seconds =
          static_cast<std::uint8_t>(VS::State::stateFlags.puzzle_timer_seconds),
      .hundredths = static_cast<std::uint8_t>(
          VS::State::stateFlags.puzzle_timer_hundredths)};
}

[[nodiscard]] bool LiveConfirmPressed() {
  return (VS::Input::buttonsPressed & VS::Input::Circle) != 0;
}

[[nodiscard]] int Finished(CubePuzzleLoad load) {
  return load == CubePuzzleLoad::kFinished ? 1 : 0;
}

[[nodiscard]] int Finished(CubePuzzleScreenStep step) {
  return step == CubePuzzleScreenStep::kShowing ? 0 : 1;
}

// A registered entry's frame on MENUF's statics.
template <typename Entry>
int OnStatics(Entry entry) {
  auto record = ReadLiveResultsStatics();
  const int result = entry(record);
  WriteLiveResultsStatics(record);
  return result;
}
}  // namespace

int LiveInitializeCubePuzzleStartFor(ResultsScreenState& record) {
  LiveCubePuzzleLoad host("start", iqLoad, DiscFileFor(DisFile::kIq));
  CubePuzzleScreen screen = LiveScreen(record);
  CubePuzzleRating rating = LiveRating(record);
  const CubePuzzleLoad load =
      InitializeCubePuzzleStart(screen, rating, std::span(record.clut), host);
  StoreScreen(screen, record);
  StoreRating(rating, record);
  return Finished(load);
}

int LiveInitializeCubePuzzleResultsFor(ResultsScreenState& record) {
  LiveCubePuzzleLoad host("results", iqLoad, DiscFileFor(DisFile::kIq));
  CubePuzzleScreen screen = LiveScreen(record);
  CubePuzzleRating rating = LiveRating(record);
  CubePuzzleTimer timer{.clock = LiveClock(),
                        .show_maximum = static_cast<std::uint8_t>(
                            VS::State::stateFlags.puzzle_set_max_timer)};
  const CubePuzzleLoad load = InitializeCubePuzzleResults(
      screen, rating, timer, std::span(record.clut), host);
  StoreScreen(screen, record);
  StoreRating(rating, record);
  VS::State::stateFlags.puzzle_timer_minutes =
      static_cast<char>(timer.clock.minutes);
  VS::State::stateFlags.puzzle_timer_seconds =
      static_cast<char>(timer.clock.seconds);
  VS::State::stateFlags.puzzle_timer_hundredths =
      static_cast<char>(timer.clock.hundredths);
  VS::State::stateFlags.puzzle_set_max_timer =
      static_cast<char>(timer.show_maximum);
  return Finished(load);
}

int LiveInitializeCubePuzzleQuitFor(ResultsScreenState& record) {
  LiveCubePuzzleLoad host("quit", escLoad, DiscFileFor(DisFile::kEsc));
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleLoad load =
      InitializeCubePuzzleQuit(screen, std::span(record.clut), host);
  StoreScreen(screen, record);
  return Finished(load);
}

int LiveUpdateCubePuzzleStartFor(ResultsScreenState& record) {
  LiveCubePuzzleScreen host(record);
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleScreenStep step =
      UpdateCubePuzzleStart(screen, LiveConfirmPressed(), host);
  StoreScreen(screen, record);
  return Finished(step);
}

int LiveUpdateCubePuzzleResultsFor(ResultsScreenState& record) {
  LiveCubePuzzleScreen host(record);
  CubePuzzleScreen screen = LiveScreen(record);
  std::uint32_t points = VS::State::scoreData.misc_score;
  const CubePuzzleScreenStep step =
      UpdateCubePuzzleResults(screen, LiveRating(record), LiveClock(),
                              LiveConfirmPressed(), points, host);
  StoreScreen(screen, record);
  VS::State::scoreData.misc_score = points;
  if (step == CubePuzzleScreenStep::kFinishedRankOutsideTable) {
    // Issue #409: no points for a rank the table does not have.
    RefuseCall("results", "points for a rank outside the table");
  }
  return Finished(step);
}

int LiveUpdateCubePuzzleQuitFor(ResultsScreenState& record) {
  LiveCubePuzzleScreen host(record);
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleScreenStep step =
      UpdateCubePuzzleQuit(screen, LiveConfirmPressed(), host);
  StoreScreen(screen, record);
  return Finished(step);
}

// decomp: MENUF.PRG pulseCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:1307; was
// _pulseCubePuzzleEnd), 0x80104A50
void LivePulseCubePuzzleClut(int blend_weight) {
  PulseClut(std::span(clutBuf), blend_weight);
}

// decomp: MENUF.PRG initCubePuzzleStart (src/MENU/MENUF.PRG/3B8.c:2268; was
// _initCubePuzzleStart), 0x80107A8C
int LiveInitializeCubePuzzleStart() {
  return OnStatics(LiveInitializeCubePuzzleStartFor);
}

// decomp: MENUF.PRG initCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:2359; was
// _initCubePuzzleEnd), 0x80107D4C
int LiveInitializeCubePuzzleResults() {
  return OnStatics(LiveInitializeCubePuzzleResultsFor);
}

// decomp: MENUF.PRG initCubePuzzleQuit (src/MENU/MENUF.PRG/3B8.c:2371; was
// _initCubePuzzleQuit), 0x80107D98
int LiveInitializeCubePuzzleQuit() {
  return OnStatics(LiveInitializeCubePuzzleQuitFor);
}

// decomp: MENUF.PRG renderCubePuzzleStart (src/MENU/MENUF.PRG/3B8.c:2440; was
// _renderCubePuzzleStart), 0x80107FC0
int LiveUpdateCubePuzzleStart() {
  return OnStatics(LiveUpdateCubePuzzleStartFor);
}

// decomp: MENUF.PRG renderCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:2485; was
// _renderCubePuzzleEnd), 0x801080E4
int LiveUpdateCubePuzzleResults() {
  return OnStatics(LiveUpdateCubePuzzleResultsFor);
}

// decomp: MENUF.PRG renderCubePuzzleQuit (src/MENU/MENUF.PRG/3B8.c:2574; was
// _renderCubePuzzleQuit), 0x801083AC
int LiveUpdateCubePuzzleQuit() {
  return OnStatics(LiveUpdateCubePuzzleQuitFor);
}

void ResetLiveCubePuzzleLifecycleStatics() {
  iqLoad = {};
  escLoad = {};
}
}  // namespace VS::Menu::Results
