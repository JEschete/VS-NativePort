#include "Menu/Results/GameClearLifecycleLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Audio/MusicLive.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundState.hpp"
#include "Battle/StatusEffects.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Results/GameClearLifecycle.hpp"
#include "Menu/Results/GameClearScoreLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/ResultsDrawingLive.hpp"
#include "Menu/Results/ResultsStatsLive.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "Render/Display.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/TextureRegionDrawLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiTexturedQuads.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::CVECTOR;

using VS::Legacy::DR_AREA;
using VS::Legacy::RECT;

namespace VS::Menu::Results {
namespace {
constexpr int kOrderingSlot = -7;
constexpr std::int32_t kSoundGroup = 0x7E;
constexpr std::int32_t kMusicSlot = 2;
constexpr std::int32_t kMusicVolume = 0x7F;
constexpr std::int32_t kClosing = 3;
constexpr std::int32_t kCloseFrames = 8;
constexpr std::uint32_t kSelectionMask = 0xFF;
constexpr unsigned kEntryShift = 4;
constexpr std::size_t kAreaCommandWords = 2;
static_assert(std::size(VS::State::roomVisitProgress.room_flags) ==
              Score::kRoomFlagWords);
static_assert(std::size(VS::State::stateFlags.chests_opened) ==
              Score::kChestFlagCount);

std::uint64_t refusals = 0;

void Refuse(const char* reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::Warnf("menu.results", "Game-clear refused: %s", reason);
  }
}

GameClearState LoadState(const ResultsScreenState& state) {
  return {.init_phase = VS::Battle::submenuState,
          .screen = state.screen,
          .clear_count = state.clear_count,
          .rank = state.rank};
}

void StoreState(const GameClearState& game, ResultsScreenState& state) {
  VS::Battle::submenuState = game.init_phase;
  state.screen = game.screen;
  state.clear_count = game.clear_count;
  state.rank = game.rank;
}

void Report(ResultsDrawResult result) {
  if (result == ResultsDrawResult::kInvalidTexture) {
    Refuse("reel or glyph outside its bounded table");
  } else if (result == ResultsDrawResult::kFull) {
    Refuse("reel primitive buffer or ordering entry unavailable");
  }
}

class LiveRows final : public ResultsDrawTarget {
 public:
  bool DrawQuad(const Render::UiTexturedQuad& quad) override {
    auto* const entry = Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kOrderingSlot);
    if (entry == nullptr) return false;
    Render::LivePacketQueue queue(entry);
    auto* const storage =
        Render::ReserveLivePrimitiveWords(Render::kUiTexturedQuadWords);
    if (storage == nullptr) return false;
    Render::UiTexturedQuadPacket previous{};
    std::ranges::copy(std::span(storage, previous.size()), previous.begin());
    return queue.Emit(
        Render::BuildUiTexturedQuadPacket(quad, previous, queue.ChainLink()));
  }
  void DrawText(std::string_view, std::int32_t, std::uint32_t) override {
    Refuse("unexpected text in the texture-row renderer");
  }
};

class LiveReel final : public BonusReelTarget {
 public:
  void Tint(ResultsPoint origin, std::int32_t texture,
            const GameClearColors& colors) override {
    std::array<CVECTOR, 2> vectors{};
    std::ranges::transform(
        colors, vectors.begin(), [](const Render::RegionColor& color) {
          return CVECTOR{
              .r = color.r, .g = color.g, .b = color.b, .cd = color.step};
        });
    Render::DrawLiveTextureTintFade(kDisMap, origin.x, origin.y, texture,
                                    vectors);
  }
  void Animated(ResultsPoint origin, std::int32_t texture) override {
    LiveDrawBonusReelTexture(origin.x, origin.y, texture);
  }
  void Stopped(ResultsPoint origin, std::int32_t texture, std::int32_t timer,
               std::uint16_t clut) override {
    LiveDrawFadingTextureClut(origin.x, origin.y, texture, timer, clut);
  }
  bool SetDrawArea(const Render::ScreenRect& area) override {
    auto* const entry = Render::LiveFrameOrderingEntry(
        Render::LiveOrderingBase::kScene, kOrderingSlot);
    if (entry == nullptr) return false;
    RECT rect{.x = area.x, .y = area.y, .w = area.width, .h = area.height};
    DR_AREA command{};
    VS::Legacy::SetDrawArea(&command, &rect);
    Render::LivePacketQueue queue(entry);
    const std::array<std::uint32_t, kAreaCommandWords + 1> words{
        Render::PackTagWord(kAreaCommandWords, queue.ChainLink()),
        command.code[0], command.code[1]};
    return queue.Emit(words);
  }
};

void DrawLiveReel(ResultsPoint origin, std::int32_t timer, std::int32_t phase,
                  const BonusReelView& view) {
  const auto frame = (static_cast<std::uint32_t>(VS::Render::frameBuf) + 1) & 1;
  const auto& clip = VS::Render::legacyDrawEnvironments[frame].clip;
  const BonusReelScene scene{
      .atlas = kDisMap,
      .reels = kBuffReels,
      .back_clip = {
          .x = clip.x, .y = clip.y, .width = clip.w, .height = clip.h}};
  LiveReel target;
  Report(DrawBonusReel(scene, origin, timer, phase, view, target));
}

// RANK.DIS's three images (dis-png), in its TIM order.
std::span<const std::string_view> RankImages() {
  static constexpr std::array<std::string_view, kGameClearImageCount> kImages{
      "image.game-clear.labels", "image.game-clear.rank-titles-1",
      "image.game-clear.rank-titles-2"};
  return kImages;
}

// Loads into the screen's game-clear owner.
class LiveInit final : public GameClearInitHost {
 public:
  explicit LiveInit(ResultsLoadOwner& owner) : owner_(owner) {}

  bool ReserveTexturePages(const TexturePageLoan& loan) override {
    return ReserveOwnedPages(owner_, loan);
  }
  bool BeginImageLoad() override {
    return LoadOwnedImages(owner_, RankImages());
  }
  bool ImagesLoaded() override { return OwnedImagesLoaded(owner_); }
  std::optional<ResultsImageAreas> ImageAreas(std::size_t index) override {
    return OwnedImageAreas(owner_, index);
  }
  bool UploadPixels(std::size_t index,
                    const Render::ScreenRect& area) override {
    return UploadOwnedPixels(owner_, index, area);
  }
  bool UploadPalette(std::size_t index,
                     const Render::ScreenRect& area) override {
    return UploadOwnedPalette(owner_, index, area);
  }
  void EndImageLoad() override { EndOwnedLoad(owner_); }
  void QueueMusic() override { LiveQueueResultsMusic(); }
  bool MusicLoading() override { return Audio::LivePollMusicLoads() != 0; }
  void PlayMusic() override {
    Audio::LivePlayMusicSlot(kMusicSlot, kMusicVolume, 0);
  }
  bool ReleaseImages() override {
    if (!ReadLiveAshleyResultStats().has_value()) {
      Refuse("completion without character stats; retaining the images");
      return false;
    }
    return ReleaseOwnedImages(owner_);
  }
  std::uint32_t Random() override {
    return static_cast<std::uint32_t>(VS::Core::NextBiosRand());
  }
  std::optional<GameClearWorld> ReadWorld() override {
    const auto stats = ReadLiveAshleyResultStats();
    if (!stats.has_value()) return std::nullopt;
    GameClearWorld world;
    world.record = Score::ReadLiveScoreRecord();
    world.heal_count = VS::State::scoreData.heal_count;
    for (std::size_t index = 0; index < world.room_flags.size(); ++index) {
      world.room_flags.at(index) = static_cast<std::uint32_t>(
          VS::State::roomVisitProgress.room_flags[index]);
    }
    world.countable_rooms = VS::Field::LiveCountableRooms();
    world.ranks = Score::LiveRiskbreakerRanks();
    for (std::size_t index = 0; index < world.chests_opened.size(); ++index) {
      world.chests_opened.at(index) =
          static_cast<std::uint8_t>(VS::State::stateFlags.chests_opened[index]);
    }
    world.clear_count =
        static_cast<std::uint8_t>(VS::State::stateFlags.clear_count);
    world.strength = stats->total_strength;
    world.intelligence = stats->total_intelligence;
    world.agility = stats->total_agility;
    return world;
  }
  void WriteWorld(const GameClearWorld& world) override {
    VS::State::scoreData.misc_score = world.record.misc_score;
    VS::State::scoreData.heal_count = world.heal_count;
    VS::State::scoreData.map_completion = world.record.map_completion;
    VS::State::scoreData.opened_chest_count = world.record.opened_chest_count;
    for (std::size_t index = 0; index < world.room_flags.size(); ++index) {
      VS::State::roomVisitProgress.room_flags[index] =
          std::bit_cast<std::int32_t>(world.room_flags.at(index));
    }
  }

 private:
  ResultsLoadOwner& owner_;
};

// Draws from the record the update runs on; the counting readouts are its own.
class LiveScreen final : public GameClearScreenHost {
 public:
  LiveScreen(const GameClearState& game, ResultsLoadOwner& owner)
      : game_(game), owner_(owner) {}
  void Draw(GameClearLine line, ResultsPoint origin, std::int32_t timer,
            std::int32_t /*phase*/, GameClearReadouts& readouts) override {
    const GameClearScreen& screen = game_.screen;
    switch (line) {
      case GameClearLine::kCongratulations:
        LiveDrawCongratulations(origin.x, origin.y, timer);
        break;
      case GameClearLine::kCountingScore:
        LiveDrawCountingScoreWith(origin.x, origin.y, timer, screen.score,
                                  readouts.score);
        break;
      case GameClearLine::kCountingMap:
        LiveDrawCountingMapCompletionWith(origin.x, origin.y, timer,
                                          screen.map_completion, readouts.map);
        break;
      case GameClearLine::kRankHeading:
        LiveDrawRiskbreakerRankHeading(origin.x, origin.y, timer);
        break;
      case GameClearLine::kRank:
        LiveDrawRiskbreakerRankWith(origin.x, origin.y, timer, game_.rank);
        break;
      case GameClearLine::kScore:
        LiveDrawScoreWith(origin.x, origin.y, timer, screen.score);
        break;
      case GameClearLine::kMap:
        LiveDrawMapCompletionWith(origin.x, origin.y, timer,
                                  screen.map_completion);
        break;
    }
  }
  void Reel(ResultsPoint origin, std::int32_t timer, std::int32_t phase,
            const BonusReelView& view) override {
    DrawLiveReel(origin, timer, phase, view);
  }
  void Prompt(ResultsPoint origin, std::int32_t slide,
              std::int32_t bounce) override {
    LiveDrawPressButtonPrompt(origin.x, origin.y, slide, bounce);
  }
  void Sound(GameClearSound action, std::int32_t effect, std::int32_t value,
             std::int32_t ticks) override {
    switch (action) {
      case GameClearSound::kPlay:
        Audio::LivePlaySfxCentered(kSoundGroup, effect);
        break;
      case GameClearSound::kStop:
        Audio::LiveStopSfx(kSoundGroup, effect);
        break;
      case GameClearSound::kVolume:
        Audio::LiveFadeSfxVolume(kSoundGroup, effect, value, ticks);
        break;
      case GameClearSound::kPitch:
        Audio::LiveFadeSfxPitch(kSoundGroup, effect, value, ticks);
        break;
    }
  }
  void Award(BonusReelStat stat, std::int32_t amount) override {
    switch (stat) {
      case BonusReelStat::kStrength:
        ApplyLiveStrengthBonus(amount);
        break;
      case BonusReelStat::kAgility:
        ApplyLiveAgilityBonus(amount);
        break;
      case BonusReelStat::kIntelligence:
        ApplyLiveIntelligenceBonus(amount);
        break;
      case BonusReelStat::kHp:
        ApplyLiveHpBonus(amount);
        break;
      case BonusReelStat::kMp:
        ApplyLiveMpBonus(amount);
        break;
    }
  }
  void RetireTexturePages(const TexturePageLoan& loan) override {
    static_cast<void>(RetireOwnedPages(owner_, loan));
  }
  void FinishScreen() override { Framework::NoOperation(); }

 private:
  const GameClearState& game_;
  ResultsLoadOwner& owner_;
};

bool CanAward(const GameClearScreen& screen, std::span<const BonusReel> reels) {
  if (screen.phase != kClosing || screen.state_timer < kCloseFrames) {
    return true;
  }
  const auto reel = screen.reel.reel_index;
  if (reel < 0 || static_cast<std::size_t>(reel) >= reels.size()) return false;
  const auto& entry = reels[static_cast<std::size_t>(reel)].at(
      (screen.reel.selection & kSelectionMask) >> kEntryShift);
  if (entry.stat < static_cast<std::int16_t>(BonusReelStat::kStrength) ||
      entry.stat > static_cast<std::int16_t>(BonusReelStat::kMp)) {
    return true;
  }
  return ReadLiveAshleyResultStats().has_value();
}
}  // namespace

// decomp: initCongratulationsScreen, src/MENU/MENUF.PRG/3B8.c:132; was
// _initCongratulationsScreen.
int LiveInitializeGameClearFor(ResultsScreen& screen) {
  auto game = LoadState(screen.record);
  LiveInit host(screen.resources.game_clear);
  const auto step = InitializeGameClear(game, host);
  StoreState(game, screen.record);
  if (step == GameClearStep::kRefused) Refuse("invalid initializer context");
  return step == GameClearStep::kComplete ? 1 : 0;
}

// decomp: renderCongratulationsScreen, src/MENU/MENUF.PRG/3B8.c:769; was
// _renderCongratulationsScreen.
int LiveUpdateGameClearFor(ResultsScreen& screen) {
  auto game = LoadState(screen.record);
  if (!CanAward(game.screen, kBuffReels)) {
    Refuse("award without a valid reel and character stats");
    return 0;
  }
  const bool confirm =
      (VS::Input::LiveButtons().pressed & VS::Input::Circle) != 0;
  LiveScreen host(game, screen.resources.game_clear);
  const auto step = UpdateGameClear(game.screen, kBuffReels, confirm, host);
  StoreState(game, screen.record);
  if (step == GameClearStep::kRefused) Refuse("invalid presentation context");
  return step == GameClearStep::kComplete ? 1 : 0;
}

// decomp: func_80103748, src/MENU/MENUF.PRG/3B8.c:450.
void LiveQueueResultsMusic() {
  class Host final : public ResultsMusicHost {
   public:
    void LoadMusicSlot(std::uint32_t music, std::int32_t slot) override {
      Audio::LiveLoadMusicSlot(std::bit_cast<std::int32_t>(music), slot);
    }
  };
  Host host;
  QueueResultsMusic(VS::Audio::soundState.current_music_id, host);
}

// decomp: renderStatWheel, src/MENU/MENUF.PRG/3B8.c:2008; was _renderStatWheel.
void LiveDrawBonusReelWith(int x, int y, int timer, int screen_state,
                           const BonusReelView& reel) {
  DrawLiveReel({.x = x, .y = y}, timer, screen_state, reel);
}

// decomp: renderAnimatedStatWheel, src/MENU/MENUF.PRG/3B8.c:2179; was
// _renderAnimatedStatWheel.
void LiveDrawBonusReelTexture(int x, int y, int texture_index) {
  LiveRows target;
  Report(
      DrawBonusReelTexture(kDisMap, {.x = x, .y = y}, texture_index, target));
}

// decomp: addHealBonus, src/MENU/MENUF.PRG/3B8.c:2873; was _addHealBonus.
void LiveApplyHealingScoreBonus() {
  const auto healed =
      ApplyHealingScoreBonus({.misc_score = VS::State::scoreData.misc_score,
                              .heal_count = VS::State::scoreData.heal_count});
  VS::State::scoreData.misc_score = healed.misc_score;
  VS::State::scoreData.heal_count = healed.heal_count;
}

bool CleanupLiveGameClearOwnedState(ResultsLiveResources& resources) {
  return CleanupOwnedLoad(resources.game_clear, kGameClearTexturePages);
}

LiveGameClearStatus InspectLiveGameClear(const ResultsScreen& screen) {
  const ResultsLoadOwner& owner = screen.resources.game_clear;
  return {.state_timer = screen.record.screen.state_timer,
          .loading = owner.loading,
          .owns_images = !owner.images.empty(),
          .owns_pages = owner.pages};
}
}  // namespace VS::Menu::Results
