// Hand-maintained (tools/port/owned.csv).
// Live binding for ENDING.PRG's staff roll (Credits/StaffRollCore.cpp) and
// clear results (ClearResultsCore.cpp): the native targets,
// image materials, the shared projection and the
// ripple's captured view, the XA stream, the staff roll's and the results'
// converted images, the results' catalog, the progress records a clear
// commits and the field's countable rooms. A clear is resolved
// from a snapshot of the game's records and written back by ApplyClear alone;
// the run's progress is published to liveRun at every frame yield, where the
// session and test harnesses read it (LiveEndingInspection).
#include "Ending/EndingLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Audio/SfxLive.hpp"
#include "Audio/StreamLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/EndingArt.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Log.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/Projection.hpp"
#include "Ending/ClearResultsCore.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Ending/EndingScene.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Field/Mpd.hpp"
#include "Input/ControllerLive.hpp"
#include "Platform/LogicalTicks.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/NativeRenderer.hpp"
#include "State/GameClockLive.hpp"
#include "State/Location.hpp"
#include "State/PlayTime.hpp"
#include "State/Progress.hpp"
#include "State/StateFlags.hpp"

namespace VS::Ending {
namespace {
constexpr const char* kChannel = "ending";
constexpr int kSoundGroup = 0x7E;
// The playthrough flags after the clear count, difficulty and normal-mode
// clear's block are cleared by a clear.
constexpr std::size_t kRetainedFlagBytes = 0x10;
static_assert(offsetof(VS::State::StateFlags, text_box_selection) ==
              kRetainedFlagBytes);

// The last ending run's progress (LiveEndingInspection).
EndingInspection liveRun;

// The two hosts share their targets through the credits-to-results handoff.
template <typename Host>
class LiveDisplay : public Host {
 public:
  explicit LiveDisplay(EndingScene& scene) : scene_(scene) {}
  virtual void PublishState() = 0;

  void DrawSprite(const SpriteDraw& sprite) override { scene_.Submit(sprite); }
  void DrawGlyph(const GlyphDraw& glyph) override { scene_.Submit(glyph); }
  void DrawTexturedQuad(const TexturedQuadDraw& quad) override {
    scene_.Submit(quad);
  }
  void DrawGradientQuad(const GradientQuadDraw& quad) override {
    scene_.Submit(quad);
  }
  void DrawTile(const TileDraw& tile) override { scene_.Submit(tile); }
  void ChangeTexturePage(const TexturePageChange& change) override {
    scene_.Select(change);
  }
  void SetDisplayEnabled(bool enabled) override { scene_.SetVisible(enabled); }
  void SetGeometryOffset(int x, int y) override {
    Render::LiveFrameProjection().SetScreenOffset(x, y);
  }
  void SetProjectionDistance(int distance) override {
    Render::LiveFrameProjection().SetDistance(distance);
  }
  void ApplyDisplayLayout(const DisplayLayout& layout) override {
    scene_.Configure(layout);
  }
  void ApplyDrawEnvironment(int buffer,
                            const DrawEnvironment& environment) override {
    scene_.Environment(buffer, environment);
  }
  void SetInterlaced(int /*buffer*/, bool interlaced) override {
    if (interlaced) throw std::invalid_argument("interlaced ending display");
  }
  void BindImage(const ImageBinding& binding,
                 const Content::NativeImage& image) override {
    scene_.Bind(binding, image);
  }
  void ShowFrameBuffer(int buffer) override { scene_.Show(buffer); }
  [[nodiscard]] int FrameBuffer() const override {
    return Render::LiveFrameIndex();
  }
  void SetFrameBuffer(int buffer) override {
    Render::SetLiveFrameIndex(buffer);
  }
  void DrawFrame(int deepest) override { scene_.Finish(deepest); }
  void AdvanceFrameClock() override {
    PublishState();
    State::UpdateLivePlayTimeAndLoading();
  }
  void UpdateControllers() override { Input::UpdateLiveControllers(); }
  [[nodiscard]] std::uint32_t ButtonsPressed() const override {
    return Input::LiveButtons().pressed;
  }
  void BeginDraws(int buffer) override { scene_.Begin(buffer); }
  void ResetHeap() override { Boot::ResetLiveSessionHeap(); }
  void WaitTick() override {
    PublishState();
    Platform::WaitTicks();
  }

 protected:
  EndingScene& Scene() { return scene_; }

 private:
  EndingScene& scene_;
};

// ---- progress records

ScoreRecord LoadScore() {
  const VS::State::ScoreData& source = VS::State::scoreData;
  ScoreRecord score{.titles = static_cast<std::uint32_t>(source.titles),
                    .max_chain = source.max_chain,
                    .clear_count = source.clear_count,
                    .completion_time_minutes = source.completion_time_minutes,
                    .map_completion = source.map_completion,
                    .opened_chest_count = source.opened_chest_count,
                    .streak_score = source.streak_score,
                    .misc_score = source.misc_score};
  static_assert(std::size(source.enemy_kills) == kEnemyClassCount);
  static_assert(std::size(source.weapon_attacks) == kWeaponCategoryCount);
  static_assert(std::size(source.boss_time_trial_scores) == kBossTrialCount);
  std::ranges::copy(source.enemy_kills, score.enemy_kills.begin());
  std::ranges::copy(source.weapon_attacks, score.weapon_attacks.begin());
  for (std::size_t boss = 0; boss < kBossTrialCount; ++boss) {
    score.boss_trial_times[boss] = source.boss_time_trial_scores[boss][0].time;
  }
  return score;
}

PlaythroughFlags LoadFlags() {
  const VS::State::StateFlags& source = VS::State::stateFlags;
  PlaythroughFlags flags{
      .clear_count = static_cast<std::uint8_t>(source.clear_count),
      .difficulty = static_cast<std::uint8_t>(source.difficulty),
      .normal_mode_cleared =
          static_cast<std::uint8_t>(source.normal_mode_cleared),
      .magic_used = source.magic_used != 0,
      .battle_abilities_used = source.battle_abilities_used != 0,
      .break_arts_used = source.break_arts_used != 0,
      .bosses_defeated = {source.damascus_golem_defeated != 0,
                          source.damascus_crab_defeated != 0,
                          source.ravana_defeated != 0,
                          source.dragon_zombie_defeated != 0,
                          source.death_and_ogre_zombie_defeated != 0,
                          source.asura_defeated != 0},
      .gold_key_obtained = source.gold_key_obtained != 0,
      .chest_key_obtained = source.chest_key_obtained != 0};
  static_assert(std::size(source.chests_opened) == kChestCount);
  std::ranges::transform(
      source.chests_opened, flags.chests_opened.begin(),
      [](char opened) { return static_cast<std::uint8_t>(opened); });
  return flags;
}

ClearProgress LoadProgress() {
  ClearProgress progress{
      .play_time = {.hours = VS::State::playTime.hours,
                    .minutes = VS::State::playTime.minutes},
      .score = LoadScore(),
      .flags = LoadFlags(),
      .save_count = VS::Input::LiveSettings().current_game_save_count,
      .entry_zone = VS::State::savedEntryDoor.destination_zone_id,
      .entry_room = VS::State::savedEntryDoor.destination_room_id};
  static_assert(std::size(VS::State::roomVisitProgress.room_flags) ==
                kRoomFlagWords);
  std::ranges::transform(
      VS::State::roomVisitProgress.room_flags, progress.visited_rooms.begin(),
      [](int bits) { return static_cast<std::uint32_t>(bits); });
  static_assert(VS::Content::kActionCount == kActionCount);
  for (std::size_t action = 0; action < progress.unlocked_actions.size();
       ++action) {
    const auto* rule = VS::Battle::LiveActionRule(static_cast<int>(action));
    progress.unlocked_actions[action] =
        rule != nullptr && VS::State::IsActionUnlocked(rule->id);
  }
  return progress;
}

// Writes a resolved clear back to the game's records in one step: the score
// records it raised, the playthrough flags reset to the clear count,
// difficulty and normal-mode clear's block, no room visits and the clear's
// entry room.
void ApplyClear(const ClearProgress& progress) {
  VS::State::ScoreData& score = VS::State::scoreData;
  score.titles = static_cast<int>(progress.score.titles);
  score.clear_count = progress.score.clear_count;
  score.completion_time_minutes = progress.score.completion_time_minutes;
  score.map_completion = progress.score.map_completion;
  score.opened_chest_count = progress.score.opened_chest_count;
  VS::State::StateFlags& flags = VS::State::stateFlags;
  std::ranges::fill(
      std::as_writable_bytes(std::span(&flags, 1)).subspan(kRetainedFlagBytes),
      std::byte{0});
  flags.clear_count = progress.flags.clear_count;
  flags.difficulty = progress.flags.difficulty;
  flags.normal_mode_cleared = progress.flags.normal_mode_cleared;
  VS::State::roomVisitProgress = {};
  VS::State::savedEntryDoor.destination_zone_id = progress.entry_zone;
  VS::State::savedEntryDoor.destination_room_id = progress.entry_room;
}

// ---- clear results

// The open data store's results catalog over the field's countable rooms.
std::expected<ResultsTables, std::string> LiveResultsTables() {
  const auto* store = VS::Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->EndingResults() : nullptr;
  if (catalog == nullptr) {
    return std::unexpected(std::string(
        "no ending results catalog is loaded (run VS.Extract ending-results "
        "<datadir>)"));
  }
  const auto* locations = VS::Field::LiveFieldLocations();
  if (locations == nullptr) {
    return std::unexpected(
        std::string("no field locations catalog is loaded (run VS.Extract "
                    "field-locations <datadir>)"));
  }
  return ResultsTablesFrom(*catalog, locations->Countable());
}

// decomp: ENDING.PRG fadeIn (src/ENDING/ENDING.PRG/D4.c:2013; was
// func_8006C3CC)
class LiveResultsHost final : public LiveDisplay<ResultsHost> {
 public:
  LiveResultsHost(EndingScene& scene, const ResultsState& state)
      : LiveDisplay(scene), state_(state) {}

  void PublishState() override {
    liveRun.results_frame = state_.animation_frame;
    liveRun.results_leaving = state_.is_leaving;
  }

  void Draw(const Render::RegionQuad& quad) override { Scene().Submit(quad); }

  void PlaySound(int sound) override {
    Audio::LivePlaySfxCentered(kSoundGroup, sound);
  }
  void StopSound(int sound) override { Audio::LiveStopSfx(kSoundGroup, sound); }

  // Loads from the open data store's converted images (dis-png); the disc
  // read's latency is not emulated, so each load completes in its frame.
  void LoadResultsImage(std::string_view id) override {
    const auto* store = VS::Content::DataStore::Get();
    const auto* manifest = store != nullptr ? store->Conversions() : nullptr;
    if (manifest == nullptr) {
      VS::Core::LogWarn(kChannel,
                        "Results image {} refused: no extracted-data store "
                        "with converted images is open",
                        id);
      return;
    }
    auto document =
        VS::Content::LoadConvertedImageById(store->Root(), *manifest, id);
    if (!document) {
      VS::Core::LogWarn(kChannel, "Results image {} refused: {}", id,
                        document.error());
      return;
    }
    images_.insert_or_assign(std::string(id), std::move(document->image));
  }
  [[nodiscard]] const VS::Content::NativeImage* ResultsImage(
      std::string_view id) const override {
    const auto found = images_.find(id);
    return found != images_.end() ? &found->second : nullptr;
  }
  void ReleaseResultsImages() override { images_.clear(); }

 private:
  const ResultsState& state_;
  std::map<std::string, VS::Content::NativeImage, std::less<>> images_;
};

void RunLiveClearResults(EndingScene& scene, const ClearResults& results) {
  const auto tables = LiveResultsTables();
  if (!tables) {
    VS::Core::LogWarn(kChannel, "Clear results skipped: {}", tables.error());
    return;
  }
  ResultsState state;
  LiveResultsHost host(scene, state);
  ShowClearResults(state, results, *tables, host);
  host.PublishState();
}

// ---- staff roll

// The open data store's credits font metrics; null when none are loaded.
const VS::Content::CreditsFont* LiveCreditsFont() {
  const auto* store = VS::Content::DataStore::Get();
  return store != nullptr ? store->CreditsFontMetrics() : nullptr;
}

class LiveCreditsHost final : public LiveDisplay<Credits::StaffRollHost> {
 public:
  LiveCreditsHost(EndingScene& scene, Credits::State& state)
      : LiveDisplay(scene), state_(state) {}

  void PublishState() override;

  void BeginRippleProjection(int depth) override { ripple_.Begin(depth); }

  [[nodiscard]] std::array<ScreenPoint, kQuadCorners> ProjectQuad(
      const std::array<Credits::ModelVertex, kQuadCorners>& vertices) override {
    return ripple_.Project(vertices);
  }

  void StartEndingMusic(const Audio::XaStreamRequest& music) override {
    if (auto started = Audio::LiveBeginXaTrack(music); !started) {
      VS::Core::LogWarn(kChannel, "Ending music did not start: {}",
                        started.error());
    }
  }
  void StopMusic() override { Audio::LiveRequestXaStreamStop(); }

  // Loads every staff-roll image from the open data store's converted images
  // (ending-art-png, ending-illust-png); an image that does not load is
  // logged and left absent, so RunStaffRoll refuses the roll.
  void LoadStaffRollImages() override;
  [[nodiscard]] const VS::Content::NativeImage* StaffRollImage(
      std::string_view id) const override {
    const auto found = images_.find(id);
    return found != images_.end() ? &found->second : nullptr;
  }
  void ReleaseStaffRollImages() override { images_.clear(); }

  [[nodiscard]] const VS::Content::CreditsTimeline* Timeline() override {
    const auto* store = VS::Content::DataStore::Get();
    return store == nullptr ? nullptr : store->StaffRollTimeline();
  }
  [[nodiscard]] const VS::Content::CreditsFont* Font() override {
    return LiveCreditsFont();
  }
  [[nodiscard]] bool UpdateClearProgress() override {
    results_ = LiveCommitClearProgress();
    return results_.has_value();
  }
  void ShowClearResults() override {
    if (results_) RunLiveClearResults(Scene(), *results_);
  }
  // The committed clear's results; nothing before the commit or when refused.
  [[nodiscard]] const std::optional<ClearResults>& Results() const {
    return results_;
  }

 private:
  Credits::State& state_;
  std::map<std::string, VS::Content::NativeImage, std::less<>> images_;
  std::optional<ClearResults> results_;
  LiveRippleProjection ripple_;
};

void LiveCreditsHost::PublishState() {
  liveRun.credits_finished = state_.has_finished;
  liveRun.credits_skip_requested = state_.was_skip_requested;
}

void LiveCreditsHost::LoadStaffRollImages() {
  images_.clear();
  const auto* store = VS::Content::DataStore::Get();
  const auto* manifest = store != nullptr ? store->Conversions() : nullptr;
  if (manifest == nullptr) {
    VS::Core::LogWarn(kChannel,
                      "Staff roll images refused: no extracted-data store "
                      "with converted images is open");
    return;
  }
  for (const Content::EndingArtIdentity& art : Content::EndingArtImages()) {
    auto document =
        VS::Content::LoadConvertedImageById(store->Root(), *manifest, art.id);
    if (!document) {
      VS::Core::LogWarn(kChannel, "Staff roll image {} refused: {}", art.id,
                        document.error());
      continue;
    }
    images_.insert_or_assign(std::string(art.id), std::move(document->image));
  }
}
}  // namespace

EndingInspection LiveEndingInspection() { return liveRun; }

// decomp: ENDING.PRG vs_ending_exec (src/ENDING/ENDING.PRG/D4.c:999)
std::optional<ClearResults> LiveRunStaffRoll() {
  liveRun = {};
  Credits::State state;
  auto* renderer = Render::LiveNativeRenderer();
  if (!renderer) throw std::runtime_error("ending requires a native renderer");
  EndingScene scene(*renderer);
  LiveCreditsHost host(scene, state);
  if (host.Font() == nullptr) {
    VS::Core::LogError(kChannel,
                       "Staff roll refused: no credits font metrics are "
                       "loaded (run VS.Extract credits-font <datadir>)");
  }
  const bool committed = Credits::RunStaffRoll(state, host);
  host.PublishState();
  if (!committed) return std::nullopt;
  return host.Results();
}

// decomp: ENDING.PRG do_updateClearGameStats (src/ENDING/ENDING.PRG/D4.c:1560;
// was _do_updateClearGameStats)
std::optional<ClearResults> LiveCommitClearProgress() {
  const auto tables = LiveResultsTables();
  if (!tables) {
    VS::Core::LogError(kChannel, "Clear refused: {}", tables.error());
    return std::nullopt;
  }
  auto outcome = ResolveClear(LoadProgress(), *tables);
  if (!outcome) {
    VS::Core::LogError(kChannel, "Clear refused: {}", outcome.error());
    return std::nullopt;
  }
  ApplyClear(outcome->progress);
  return outcome->results;
}

void LiveRippleProjection::Begin(int depth) {
  view_ = {.rotation = Core::Math::BuildRotationXyz({}),
           .translation = {0, 0, depth}};
  projection_ = Render::LiveFrameProjection();
}

std::array<ScreenPoint, kQuadCorners> LiveRippleProjection::Project(
    const std::array<Credits::ModelVertex, kQuadCorners>& vertices) const {
  std::array<ScreenPoint, kQuadCorners> points{};
  std::ranges::transform(
      vertices, points.begin(), [this](const Credits::ModelVertex& vertex) {
        const auto projected = Core::Math::ProjectVertex(
            view_, projection_, {vertex.x, vertex.y, vertex.z});
        return ScreenPoint{projected.screen_x, projected.screen_y};
      });
  return points;
}
}  // namespace VS::Ending
