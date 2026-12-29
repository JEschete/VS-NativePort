// Hand-maintained (tools/port/owned.csv).
// Binds the typed cube-puzzle start, results and quit screens
// (CubePuzzleLifecycle.cpp) to converted images, the owned results screen,
// LoadImage, the texture pages, the sound effects and the live draws.
#include "Menu/Results/CubePuzzleLifecycleLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/ResultImages.hpp"
#include "Core/Log.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Results/CubePuzzleLifecycle.hpp"
#include "Menu/Results/CubePuzzleText.hpp"
#include "Menu/Results/CubePuzzleTextLive.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawing.hpp"
#include "Menu/Results/ResultsDrawingLive.hpp"
#include "Menu/Results/ResultsPalette.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/TexturePagesLive.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;

namespace VS::Menu::Results {
namespace {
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
      return "an unsupported or unavailable native image";
    case CubePuzzleRefusal::kPalette:
      return "a palette shorter than 160 colors";
    case CubePuzzleRefusal::kRoom:
      return "the record lookup without a minimap room";
    case CubePuzzleRefusal::kCatalog:
      return "a missing typed challenge catalog";
  }
  return "an unknown refusal";
}

// The native images held while the initializer uploads them.
using AssetLoad = CubePuzzleAssetLoad;

std::span<const std::string_view> ImageIds(CubePuzzleAsset asset) {
  static constexpr std::array<std::string_view, 2> kIqImages{
      "image.cube-puzzle.labels", "image.cube-puzzle.rank-titles"};
  static constexpr std::array<std::string_view, 1> kEscapeImages{
      "image.cube-puzzle.quit-taunt"};
  return asset == CubePuzzleAsset::kIq
             ? std::span<const std::string_view>(kIqImages.data(),
                                                 kIqImages.size())
             : std::span<const std::string_view>(kEscapeImages.data(),
                                                 kEscapeImages.size());
}

class LiveCubePuzzleLoad final : public CubePuzzleLoadHost {
 public:
  LiveCubePuzzleLoad(std::string_view call, AssetLoad& load)
      : call_(call), load_(load) {}

  void ReserveTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                           std::int32_t owner) override {
    Render::ReserveLiveTexturePageRange(first_page, page_count, owner);
  }
  void BeginAssetLoad(CubePuzzleAsset asset) override {
    load_.images.clear();
    load_.art.sheets.clear();
    load_.started = true;
    load_.ready = false;
    const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
    const VS::Content::ConversionManifest* const manifest =
        store == nullptr ? nullptr : store->Conversions();
    if (store == nullptr || manifest == nullptr) {
      FailLoad("no extracted-data store with converted images is open");
      return;
    }

    const auto ids = ImageIds(asset);
    std::array<VS::Content::ConversionRequirement, 2> requirements{};
    for (std::size_t index = 0; index < ids.size(); ++index) {
      requirements[index] = {
          .id = ids[index],
          .converter = {VS::Content::kDisImageConverterName,
                        VS::Content::kDisImageConverterVersion}};
    }
    if (auto valid = store->RequireConversionOutputs(
            std::span(requirements).first(ids.size()));
        !valid) {
      FailLoad(valid.error());
      return;
    }
    for (const std::string_view id : ids) {
      auto document =
          VS::Content::LoadConvertedImageById(store->Root(), *manifest, id);
      if (!document) {
        FailLoad(document.error());
        return;
      }
      load_.images.push_back(std::move(document->image));
    }
    load_.ready = true;
  }
  bool AssetLoadReady() override {
    if (!load_.started) {
      RefuseCall(call_, "a poll without a load");
      return true;
    }
    return load_.ready;
  }
  std::span<const VS::Content::NativeImage> LoadedImages() override {
    return load_.images;
  }
  void UploadImage(const Render::ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    if (area == kResultsClutArea) {
      if (auto bound = load_.art.Bind(load_.images, kResultsClutWords);
          !bound) {
        RefuseCall(call_, bound.error());
        return;
      }
    }
    RECT rect{};
    setRECT(&rect, area.x, area.y, area.width, area.height);
    // LoadImage only reads the pixels.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                         const_cast<std::uint16_t*>(pixels.data())));
  }
  // The original read the scene's first room without checking the scene.
  std::optional<CubePuzzleRoom> CurrentRoom() override {
    const std::optional<Field::SceneRoomAddress> room =
        Field::LiveCurrentSceneRoomAddress();
    if (!room.has_value()) {
      return std::nullopt;
    }
    return CubePuzzleRoom{.zone_id = room->zone_id, .map_id = room->map_id};
  }
  std::optional<CubePuzzleRating> RatingForRoom(CubePuzzleRoom room) override {
    const VS::Content::DataStore* const store = VS::Content::DataStore::Get();
    const VS::Content::PuzzleChallengeCatalog* const catalog =
        store == nullptr ? nullptr : store->PuzzleChallenges();
    if (catalog == nullptr) {
      Refuse(CubePuzzleRefusal::kCatalog);
      return std::nullopt;
    }
    const VS::Content::PuzzleChallenge* const challenge =
        catalog->Find(room.zone_id, room.map_id);
    if (challenge == nullptr) return std::nullopt;
    return CubePuzzleRating{.par_seconds = challenge->par_seconds,
                            .rank_cap = challenge->rank_cap};
  }
  void ReleaseAssetLoad() override {
    load_.images.clear();
    load_.started = false;
    load_.ready = false;
  }
  void Refuse(CubePuzzleRefusal refusal) override {
    RefuseCall(call_, Describe(refusal));
  }

 private:
  void FailLoad(std::string_view reason) {
    RefuseCall(call_, std::format("native image load failed: {}", reason));
    load_.images.clear();
    load_.ready = true;
  }

  std::string_view call_;
  AssetLoad& load_;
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

// decomp: MENUF.PRG pulseCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:1307; was
// _pulseCubePuzzleEnd), 0x80104A50
void PulseClut(std::span<std::uint16_t, kResultsClutWords> clut,
               int blend_weight) {
  LiveClutTarget target;
  PulseCubePuzzleClut(clut, blend_weight, target);
}

// Draws and pulses the record the update runs on.
class LiveCubePuzzleScreen final : public CubePuzzleScreenHost {
 public:
  LiveCubePuzzleScreen(ResultsScreenState& record, ResultsArtwork& art)
      : record_(record), art_(art) {}
  void PlaySfx(std::int32_t group, std::int32_t effect) override {
    Audio::LivePlaySfxCentered(group, effect);
  }
  void StopSfx(std::int32_t group, std::int32_t effect) override {
    Audio::LiveStopSfx(group, effect);
  }
  void RetireTexturePages(std::uint32_t first_page, std::uint32_t page_count,
                          std::int32_t owner) override {
    Render::RetireLiveTexturePageRange(first_page, page_count, owner);
    art_.sheets.clear();
  }
  void PulsePalette(std::int32_t blend_weight) override {
    PulseClut(record_.clut, blend_weight);
    if (auto updated = art_.SetColors(record_.clut); !updated) {
      RefuseCall("pulse", updated.error());
    }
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
  ResultsArtwork& art_;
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
  return (VS::Input::LiveButtons().pressed & VS::Input::Circle) != 0;
}

[[nodiscard]] int Finished(CubePuzzleLoad load) {
  return load == CubePuzzleLoad::kFinished ? 1 : 0;
}

[[nodiscard]] int Finished(CubePuzzleScreenStep step) {
  return step == CubePuzzleScreenStep::kShowing ? 0 : 1;
}

}  // namespace

// decomp: MENUF.PRG initCubePuzzleStart (src/MENU/MENUF.PRG/3B8.c:2268; was
// _initCubePuzzleStart), 0x80107A8C
int LiveInitializeCubePuzzleStartFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleLoad host("start", owned.resources.iq);
  CubePuzzleScreen screen = LiveScreen(record);
  CubePuzzleRating rating = LiveRating(record);
  const CubePuzzleLoad load =
      InitializeCubePuzzleStart(screen, rating, std::span(record.clut), host);
  StoreScreen(screen, record);
  StoreRating(rating, record);
  return Finished(load);
}

// decomp: MENUF.PRG initCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:2359; was
// _initCubePuzzleEnd), 0x80107D4C
int LiveInitializeCubePuzzleResultsFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleLoad host("results", owned.resources.iq);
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

// decomp: MENUF.PRG initCubePuzzleQuit (src/MENU/MENUF.PRG/3B8.c:2371; was
// _initCubePuzzleQuit), 0x80107D98
int LiveInitializeCubePuzzleQuitFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleLoad host("quit", owned.resources.esc);
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleLoad load =
      InitializeCubePuzzleQuit(screen, std::span(record.clut), host);
  StoreScreen(screen, record);
  return Finished(load);
}

// decomp: MENUF.PRG renderCubePuzzleStart (src/MENU/MENUF.PRG/3B8.c:2440; was
// _renderCubePuzzleStart), 0x80107FC0
int LiveUpdateCubePuzzleStartFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleScreen host(record, owned.resources.iq.art);
  const Render::ScopedRegionImages images(owned.resources.iq.art);
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleScreenStep step =
      UpdateCubePuzzleStart(screen, LiveConfirmPressed(), host);
  StoreScreen(screen, record);
  return Finished(step);
}

// decomp: MENUF.PRG renderCubePuzzleEnd (src/MENU/MENUF.PRG/3B8.c:2485; was
// _renderCubePuzzleEnd), 0x801080E4
int LiveUpdateCubePuzzleResultsFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleScreen host(record, owned.resources.iq.art);
  const Render::ScopedRegionImages images(owned.resources.iq.art);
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

// decomp: MENUF.PRG renderCubePuzzleQuit (src/MENU/MENUF.PRG/3B8.c:2574; was
// _renderCubePuzzleQuit), 0x801083AC
int LiveUpdateCubePuzzleQuitFor(ResultsScreen& owned) {
  ResultsScreenState& record = owned.record;
  LiveCubePuzzleScreen host(record, owned.resources.esc.art);
  const Render::ScopedRegionImages images(owned.resources.esc.art);
  CubePuzzleScreen screen = LiveScreen(record);
  const CubePuzzleScreenStep step =
      UpdateCubePuzzleQuit(screen, LiveConfirmPressed(), host);
  StoreScreen(screen, record);
  return Finished(step);
}

}  // namespace VS::Menu::Results
