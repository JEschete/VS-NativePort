#include "Menu/Results/TimeAttackTerminalLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <tuple>

#include "Audio/MusicLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Battle/StatusEffects.hpp"
#include "Core/Diagnostics.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Results/CubePuzzleLifecycleLive.hpp"
#include "Menu/Results/GameClearLifecycleLive.hpp"
#include "Menu/Results/ResultsPalette.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttack.hpp"
#include "Menu/Results/TimeAttackHeadingLive.hpp"
#include "Menu/Results/TimeAttackRatingLive.hpp"
#include "Render/FramebufferEffects.hpp"
#include "Render/ScreenOverlayLive.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/TimImage.hpp"
#include "State/Progress.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/StateFlags.hpp"

using VS::Core::Math::CVECTOR;

namespace VS::Menu::Results {
namespace {
constexpr std::int32_t kSoundGroup = 0x7E;
constexpr std::int32_t kMusicSlot = 2;
constexpr std::int32_t kMusicVolume = 127;
constexpr std::uint32_t kConfirmMask = 0x20;
constexpr std::size_t kHalfwordBytes = 2;
constexpr unsigned kRoundShift = 24;
constexpr unsigned kDifficultyShift = 31;
constexpr std::uint32_t kRoundMask = 127;
constexpr std::int32_t kCountdownTickSpeed = 4;
constexpr std::int32_t kNormalTickSpeed = 2;
constexpr std::int32_t kResultsClosingPhase = 2;
static_assert(std::tuple_size_v<decltype(ResultsScreenState::clut)> ==
              kResultsClutWords);
static_assert(std::size(VS::State::scoreData.boss_time_trial_scores) ==
              kTimeAttackCourses);

using LoadOwner = ResultsLoadOwner;
std::uint64_t refusals = 0;

LoadOwner& Owner(ResultsLiveResources& resources, TimeAttackAsset asset) {
  return resources.time_attack.at(static_cast<std::size_t>(asset));
}

void Refuse(const char* reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::Warnf("menu.results", "Time-attack terminal refused: %s", reason);
  }
}

TimeAttackState LoadState(const ResultsScreenState& record) {
  const GameClearScreen& screen = record.screen;
  return {.init_phase = VS::Battle::submenuState,
          .timer = screen.timer,
          .phase = screen.phase,
          .animation = screen.reel.speed,
          .new_slot = record.new_time_slot,
          .time = record.time_trial_time,
          .shown_map = screen.readouts.map.shown,
          .shown_score = screen.readouts.score.shown,
          .selection = screen.reel.selection};
}

void StoreState(const TimeAttackState& state, ResultsScreenState& record) {
  VS::Battle::submenuState = state.init_phase;
  GameClearScreen& screen = record.screen;
  screen.timer = state.timer;
  screen.phase = state.phase;
  screen.reel.speed = state.animation;
  record.new_time_slot = state.new_slot;
  record.time_trial_time = state.time;
  screen.readouts.map.shown = state.shown_map;
  screen.readouts.score.shown = state.shown_score;
  screen.reel.selection = state.selection;
}

bool ValidCourse() {
  if (VS::State::stateFlags.time_attack_boss < kTimeAttackCourses) {
    return true;
  }
  Refuse("course outside the resident score table");
  return false;
}

// Loads into, and publishes the update's state to, the record it runs on.
class LiveLoad final : public TimeAttackLoadHost {
 public:
  LiveLoad(TimeAttackAsset asset, ResultsScreen& screen)
      : asset_(asset),
        owner_(Owner(screen.resources, asset)),
        record_(screen.record) {}

  bool ReserveTexturePages(const TexturePageLoan& loan) override {
    return ReserveOwnedPages(owner_, loan);
  }
  bool BeginTextureRead(TimeAttackAsset asset) override {
    const auto index =
        asset == TimeAttackAsset::kResults ? DisFile::kTime : DisFile::kAttack;
    return BeginOwnedRead(owner_, DiscFileFor(index));
  }
  bool TextureReadLoaded() override { return OwnedReadLoaded(owner_); }
  std::optional<ResultsTimBlocks> ParseTim(std::size_t index) override {
    const auto bytes = TimBytes(index);
    if (!bytes.has_value()) return std::nullopt;
    return ParseOwnedTim(*bytes, tims_.at(index));
  }
  bool UploadPixels(std::size_t index,
                    const Render::ScreenRect& area) override {
    if (index >= tims_.size()) return false;
    const auto& tim = tims_.at(index);
    if (!tim.has_value()) return false;
    return Upload(index, tim->image, area, false);
  }
  bool UploadPalette(const Render::ScreenRect& area) override {
    const auto& tim = tims_.front();
    if (!tim.has_value() || !tim->clut.has_value()) return false;
    return Upload(0, *tim->clut, area, true);
  }
  bool CopyResultPalette() override {
    const auto& tim = tims_.front();
    const auto bytes = TimBytes(0);
    constexpr auto kBytes = kResultsClutWords * kHalfwordBytes;
    if (!bytes.has_value() || !tim.has_value() || !tim->clut.has_value() ||
        tim->clut->pixel_bytes < kBytes ||
        tim->clut->pixel_offset > bytes->size() ||
        kBytes > bytes->size() - tim->clut->pixel_offset) {
      Refuse("result palette exceeds its TIM");
      return false;
    }
    std::memcpy(record_.clut.data(), bytes->data() + tim->clut->pixel_offset,
                kBytes);
    return true;
  }
  void ReleaseTextureRequest() override { ReleaseOwnedRequest(owner_); }
  void QueueMusic() override { LiveQueueResultsMusic(); }
  bool MusicLoading() override { return Audio::LivePollMusicLoads() != 0; }
  void PlayMusic() override {
    Audio::LivePlayMusicSlot(kMusicSlot, kMusicVolume, 0);
  }
  std::optional<TimeAttackRun> ReadRun() override {
    if (!ValidCourse()) return std::nullopt;
    for (std::size_t course = 0; course < records_.size(); ++course) {
      for (std::size_t rank = 0; rank < kTimeAttackRanks; ++rank) {
        const auto& record =
            VS::State::scoreData.boss_time_trial_scores[course][rank];
        records_.at(course).at(rank) = record.time |
                                       (record.round << kRoundShift) |
                                       (record.difficulty << kDifficultyShift);
      }
    }
    const auto& flags = VS::State::stateFlags;
    return TimeAttackRun{
        .course = flags.time_attack_boss,
        .minutes = flags.time_attack_minutes,
        .seconds = flags.time_attack_seconds,
        .hundredths = flags.time_attack_hundredths,
        .round = static_cast<std::uint8_t>(flags.clear_count),
        .difficulty = static_cast<std::uint8_t>(flags.difficulty),
        .records = records_};
  }
  void CommitRun(const TimeAttackRun& run) override {
    for (std::size_t rank = 0; rank < kTimeAttackRanks; ++rank) {
      auto& record =
          VS::State::scoreData.boss_time_trial_scores[run.course][rank];
      const auto word = run.records[run.course].at(rank);
      record.time = word & kTrialScoreTimeMask;
      record.round = (word >> kRoundShift) & kRoundMask;
      record.difficulty = word >> kDifficultyShift;
    }
  }
  bool CompletionReady() override {
    if (!owner_.buffer_bound || !OwnedLoadBuffer(owner_).has_value() ||
        owner_.request != nullptr) {
      Refuse("completion without a loaded buffer; retaining ownership");
      return false;
    }
    return asset_ != TimeAttackAsset::kResults || ValidCourse();
  }
  bool FreeTextureBlock(const TimeAttackState& state) override {
    StoreState(state, record_);
    return FreeOwnedBuffer(owner_);
  }

 private:
  TimeAttackAsset asset_;
  LoadOwner& owner_;
  ResultsScreenState& record_;
  std::array<std::optional<Render::TimImage>, kTimeAttackStartTims> tims_{};
  std::array<TrialScoreRow, kTimeAttackCourses> records_{};

  std::optional<std::span<std::byte>> TimBytes(std::size_t index) const {
    const auto count = asset_ == TimeAttackAsset::kStart ? kTimeAttackStartTims
                                                         : std::size_t{1};
    return OwnedTimBytes(owner_, index, count);
  }
  bool Upload(std::size_t index, const Render::TimBlock& block,
              const Render::ScreenRect& area, bool palette) const {
    const auto bytes = TimBytes(index);
    return bytes.has_value() &&
           UploadOwnedTimBlock(*bytes, block, area, palette);
  }
};

// The original line draws, with the update's completed time and new record
// rank rather than MENUF's statics.
void DrawLine(TimeAttackLine line, ResultsPoint at, std::int32_t timer,
              std::int32_t rank, const TimeAttackState& state) {
  switch (line) {
    case TimeAttackLine::kResultsHeading:
      LiveDrawTimeAttackResultsHeading(at.x, at.y, timer);
      break;
    case TimeAttackLine::kCountingTime:
      LiveDrawCountingTimeAttackTimeWith(at.x, at.y, timer, state.time);
      break;
    case TimeAttackLine::kRatingWipe:
      LiveDrawTimeAttackRatingWipeWith(at.x, at.y, timer, state.time);
      break;
    case TimeAttackLine::kNewRecord:
      LiveDrawNewRecord(at.x, at.y, timer);
      break;
    case TimeAttackLine::kStoredTime:
      LiveDrawLeaderboardEntryWith(at.x, at.y, rank, timer, state.new_slot);
      break;
    case TimeAttackLine::kTime:
      LiveDrawTimeAttackTimeWith(at.x, at.y, timer, state.time);
      break;
    case TimeAttackLine::kRating:
      LiveDrawTimeAttackRatingWith(at.x, at.y, timer, state.time);
      break;
    case TimeAttackLine::kLeaderboard:
      LiveDrawLeaderboardWith(at.x, at.y, timer, state.new_slot);
      break;
    case TimeAttackLine::kStartHeading:
      LiveDrawTimeAttackHeading(at.x, at.y, timer);
      break;
    case TimeAttackLine::kCourse:
      LiveDrawCourseNumber(at.x, at.y, timer);
      break;
    case TimeAttackLine::kBoss:
      LiveDrawBossName(at.x, at.y, timer);
      break;
    case TimeAttackLine::kBestTime:
      LiveDrawBestTime(at.x, at.y, timer);
      break;
    case TimeAttackLine::kCountdown:
      LiveDrawStartCountdown(at.x, at.y, timer);
      break;
  }
}

// Draws and pulses the update's state and the palette of the record it runs
// on.
class LiveScreen final : public TimeAttackScreenHost {
 public:
  LiveScreen(TimeAttackState& state, TimeAttackAsset asset,
             ResultsScreen& screen)
      : state_(state),
        owner_(Owner(screen.resources, asset)),
        countdown_controls_(screen.resources.countdown_controls),
        clut_(screen.record.clut) {}
  void PulsePalette(std::int32_t weight) override {
    LivePulseTimeAttackClutWith(clut_, weight);
  }
  void Draw(TimeAttackLine line, ResultsPoint origin, std::int32_t timer,
            std::int32_t rank) override {
    DrawLine(line, origin, timer, rank, state_);
  }
  void Sound(GameClearSound action, std::int32_t effect) override {
    if (action == GameClearSound::kStop) {
      Audio::LiveStopSfx(kSoundGroup, effect);
    } else {
      Audio::LivePlaySfxCentered(kSoundGroup, effect);
    }
  }
  void SetTickSpeed(std::int32_t speed) override {
    if (speed == kCountdownTickSpeed) countdown_controls_ = true;
    State::SetLiveTickSpeed(speed);
  }
  void SetEffectRotation(std::int32_t angle) override {
    Render::SetLiveFramebufferEffectRotation(angle);
  }
  void SetEffectScale(Render::FramebufferEffectPair scale) override {
    const VS::Render::FramebufferEffectTranslation value{scale.x, scale.y, 0,
                                                         0};
    Render::SetLiveFramebufferEffectScale(&value);
  }
  void SetEffectTint(Render::FramebufferEffectTint tint) override {
    const CVECTOR value{tint.red, tint.green, tint.blue, 0};
    Render::SetLiveFramebufferEffectTint(&value);
  }
  void SetEffectOffset(Render::FramebufferEffectPair offset) override {
    const VS::Render::FramebufferEffectTranslation value{offset.x, offset.y, 0,
                                                         0};
    Render::SetLiveFramebufferEffectOffset(&value);
  }
  void SetEffectBlend(std::int32_t mode) override {
    Render::SetLiveFramebufferEffectBlendMode(mode);
  }
  void SetEffectDepth(std::uint32_t depth) override {
    Render::SetLiveFramebufferEffectDepth(depth);
  }
  void SetPreviousFrame(bool previous) override {
    Render::SetLiveFramebufferPreviousFrame(previous ? 1 : 0);
  }
  bool EnableEffect(bool enabled) override {
    Render::SetLiveFramebufferEffectEnabled(enabled ? 1 : 0);
    if (!enabled) {
      countdown_controls_ = false;
      return true;
    }
    if (Render::IsLiveFramebufferEffectShowing() &&
        Render::HasLiveFramebufferEffectPackets()) {
      return true;
    }
    Refuse("countdown framebuffer allocation refused");
    return false;
  }
  void RetireTexturePages(const TexturePageLoan& loan) override {
    // Completion remains the caller's responsibility, even on a repeated
    // direct call. Failed retirement retains the native loan for cleanup.
    static_cast<void>(RetireOwnedPages(owner_, loan));
  }

 private:
  TimeAttackState& state_;
  LoadOwner& owner_;
  bool& countdown_controls_;
  std::span<std::uint16_t, kResultsClutWords> clut_;
};

int Return(GameClearStep step) {
  if (step == GameClearStep::kRefused) Refuse("invalid state or missing owner");
  return step == GameClearStep::kComplete ? 1 : 0;
}

int Return(std::optional<int> result) {
  if (!result.has_value()) {
    Refuse("missing caller state or unknown presentation selector");
    return 0;
  }
  return *result;
}

// initMenu's and execMenu's presentations, on the record they share.
class LivePresentations final : public ResultsPresentationHost {
 public:
  explicit LivePresentations(ResultsScreen& screen) : screen_(screen) {}
  int Initialize(ResultsPresentation presentation) override {
    switch (presentation) {
      case ResultsPresentation::kGameClear:
        return LiveInitializeGameClearFor(screen_);
      case ResultsPresentation::kTimeAttackStart:
        return LiveInitializeTimeAttackStartFor(screen_);
      case ResultsPresentation::kTimeAttackResults:
        return LiveInitializeTimeAttackResultsFor(screen_);
      case ResultsPresentation::kCubeStart:
        return LiveInitializeCubePuzzleStartFor(screen_);
      case ResultsPresentation::kCubeResults:
        return LiveInitializeCubePuzzleResultsFor(screen_);
      case ResultsPresentation::kCubeQuit:
        return LiveInitializeCubePuzzleQuitFor(screen_);
      case ResultsPresentation::kHealingScoreOnly:
        break;
    }
    return 0;
  }
  int Update(ResultsPresentation presentation) override {
    switch (presentation) {
      case ResultsPresentation::kGameClear:
        return LiveUpdateGameClearFor(screen_);
      case ResultsPresentation::kTimeAttackStart:
        return LiveUpdateTimeAttackStartFor(screen_);
      case ResultsPresentation::kTimeAttackResults:
        return LiveUpdateTimeAttackResultsFor(screen_);
      case ResultsPresentation::kCubeStart:
        return LiveUpdateCubePuzzleStartFor(screen_);
      case ResultsPresentation::kCubeResults:
        return LiveUpdateCubePuzzleResultsFor(screen_);
      case ResultsPresentation::kCubeQuit:
        return LiveUpdateCubePuzzleQuitFor(screen_);
      case ResultsPresentation::kHealingScoreOnly:
        break;
    }
    return 0;
  }
  void ApplyHealingBonus() override { LiveApplyHealingScoreBonus(); }
  void FinishScreen() override { Framework::NoOperation(); }

 private:
  ResultsScreen& screen_;
};

std::uint8_t Selector() {
  return static_cast<std::uint8_t>(VS::State::stateFlags.menu_f_submenu);
}
}  // namespace

// decomp: initTimeAttackEnd, src/MENU/MENUF.PRG/3B8.c:270; was
// _initTimeAttackEnd (0x8010310C).
int LiveInitializeTimeAttackResultsFor(ResultsScreen& screen) {
  auto state = LoadState(screen.record);
  LiveLoad host(TimeAttackAsset::kResults, screen);
  const auto step = InitializeTimeAttackResults(state, host);
  StoreState(state, screen.record);
  return Return(step);
}

// decomp: initTimeAttackStart, src/MENU/MENUF.PRG/3B8.c:386; was
// _initTimeAttackStart (0x80103530).
int LiveInitializeTimeAttackStartFor(ResultsScreen& screen) {
  auto state = LoadState(screen.record);
  LiveLoad host(TimeAttackAsset::kStart, screen);
  const auto step = InitializeTimeAttackStart(state, host);
  StoreState(state, screen.record);
  return Return(step);
}

// decomp: renderTimeAttackEnd, src/MENU/MENUF.PRG/3B8.c:918; was
// _renderTimeAttackEnd (0x80103D88).
int LiveUpdateTimeAttackResultsFor(ResultsScreen& screen) {
  auto state = LoadState(screen.record);
  if (state.phase <= kResultsClosingPhase && !ValidCourse()) return 0;
  LiveScreen host(state, TimeAttackAsset::kResults, screen);
  const auto step = UpdateTimeAttackResults(
      state, (VS::Input::LiveButtons().pressed & kConfirmMask) != 0, host);
  StoreState(state, screen.record);
  return Return(step);
}

// decomp: renderTimeAttackStart, src/MENU/MENUF.PRG/3B8.c:1027; was
// _renderTimeAttackStart (0x8010412C).
int LiveUpdateTimeAttackStartFor(ResultsScreen& screen) {
  auto state = LoadState(screen.record);
  if (state.phase < kResultsClosingPhase && !ValidCourse()) return 0;
  LiveScreen host(state, TimeAttackAsset::kStart, screen);
  const auto step = UpdateTimeAttackStart(
      state, (VS::Input::LiveButtons().pressed & kConfirmMask) != 0, host);
  StoreState(state, screen.record);
  return Return(step);
}

// decomp: initMenu, src/MENU/MENUF.PRG/3B8.c:73; was _initMenu (0x80102C54).
int LiveInitializeResultsScreenFor(ResultsScreen& screen) {
  LivePresentations host(screen);
  return Return(InitializeResultsScreen(Selector(), host));
}

// decomp: execMenu, src/MENU/MENUF.PRG/3B8.c:467; was _execMenu (0x801037A0).
int LiveUpdateResultsPresentationFor(ResultsScreen& screen) {
  LivePresentations host(screen);
  return Return(UpdateResultsPresentation(Selector(), host));
}

// decomp: vs_menuF_exec, src/MENU/MENUF.PRG/3B8.c:32 (0x80102BB8).
int UpdateLiveOwnedResultsScreen(std::uint8_t& phase, ResultsScreen& screen) {
  LivePresentations host(screen);
  return Return(UpdateResultsScreen(std::span(&phase, 1), Selector(), host));
}

// decomp: MAINMENU.PRG vs_mainMenu_exec (src/MENU/MAINMENU.PRG/C48.c:334):
// the results case's call into vs_menuF_exec.
int RunLiveResultsScreen(Framework::Context& ctx,
                         Framework::OwnedScreen<ResultsScreen>& screen,
                         int state_index) {
  if (state_index < 0 || static_cast<std::size_t>(state_index) >=
                             ctx.state.submenu_states.size()) {
    Refuse("a results state outside the menu");
    return 0;
  }
  std::uint8_t& phase =
      ctx.state.submenu_states[static_cast<std::size_t>(state_index)];
  ResultsScreen* current = screen.Get();
  if (current == nullptr) {
    current = &screen.Enter();
  }
  if (UpdateLiveOwnedResultsScreen(phase, *current) == 0) {
    return 0;
  }
  return Framework::ApplyScreenExit(
      ctx, state_index,
      {.outcome = Framework::ScreenOutcome::kReturn,
       .screen = Framework::Submenu::kResults,
       .action = 0,
       .resume_step = 0,
       .selection_kind = 0});
}

bool CleanupLiveTimeAttackOwnedState(ResultsLiveResources& resources) {
  if (resources.countdown_controls) {
    State::SetLiveTickSpeed(kNormalTickSpeed);
    const VS::Render::FramebufferEffectTranslation stopped{};
    Render::SetLiveFramebufferEffectScale(&stopped);
    Render::SetLiveFramebufferEffectEnabled(0);
    resources.countdown_controls = false;
  }
  const bool results = CleanupOwnedLoad(
      Owner(resources, TimeAttackAsset::kResults), kTimeAttackResultPages);
  const bool start = CleanupOwnedLoad(Owner(resources, TimeAttackAsset::kStart),
                                      kTimeAttackStartPages);
  return results && start;
}

LiveTimeAttackLoadStatus InspectLiveTimeAttackLoad(
    const ResultsLiveResources& resources, TimeAttackAsset asset) {
  if (asset != TimeAttackAsset::kResults && asset != TimeAttackAsset::kStart) {
    Refuse("unknown time-attack asset");
    return {};
  }
  const auto& owner = resources.time_attack.at(static_cast<std::size_t>(asset));
  return {.request_bound = owner.request_bound,
          .buffer_bound = owner.buffer_bound,
          .owns_request = owner.request != nullptr,
          .owns_buffer = owner.buffer != nullptr,
          .owns_pages = owner.pages};
}

bool LiveTimeAttackOwnsCountdownControls(
    const ResultsLiveResources& resources) {
  return resources.countdown_controls;
}
}  // namespace VS::Menu::Results
