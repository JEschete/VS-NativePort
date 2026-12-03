// Hand-maintained (tools/port/owned.csv).
#include "Ending/ClearResultsCore.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Content/ResultImages.hpp"
#include "Core/Log.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "State/GameClock.hpp"

namespace VS::Ending {
namespace {
constexpr int kMinutesPerHour = 60;
constexpr std::uint32_t kTenHoursMinutes = 600;
constexpr std::uint32_t kNineHoursMinutes = 540;
// A clear in nine to ten hours scores a quarter more.
constexpr std::uint32_t kNineHoursBonusDivisor = 4;
constexpr std::uint32_t kFiveHoursMinutes = 300;
constexpr std::uint8_t kFirstClearDifficulty = 1;
constexpr std::uint8_t kClearEntryZone = 1;
constexpr std::uint8_t kClearEntryRoom = 0;

// Title bits.
constexpr std::uint32_t kTitleUnderTenHours = 1U << 1U;
constexpr unsigned kTitleFirstBoss = 4;
constexpr std::uint32_t kTitleGoldKey = 1U << 12U;
constexpr std::uint32_t kTitleChestKey = 1U << 13U;
// Actions 184-223 all unlocked.
constexpr std::uint32_t kTitleUpperActions = 1U << 14U;
// Actions 22-53, except 33, 36, 38 and 39, all unlocked.
constexpr std::uint32_t kTitleLowerActions = 1U << 15U;
constexpr std::uint32_t kTitleNeverSaved = 1U << 16U;
constexpr std::uint32_t kTitleNoMagic = 1U << 17U;
constexpr std::uint32_t kTitleNoBattleAbilities = 1U << 18U;
constexpr std::uint32_t kTitleNoBreakArts = 1U << 19U;
constexpr std::uint32_t kRankedTitleMask = 0xFFFF;
constexpr std::size_t kUpperActionsFirst = 184;
constexpr std::size_t kUpperActionsEnd = 224;
constexpr std::size_t kLowerActionsFirst = 22;
constexpr std::size_t kLowerActionsEnd = 54;
constexpr std::array<std::size_t, 4> kLowerActionsExcluded{33, 36, 38, 39};

constexpr std::array<std::uint32_t, kEnemyClassCount> kEnemyKillPoints{
    20, 20, 40, 80, 100, 60,
};
constexpr std::array<std::uint32_t, kWeaponCategoryCount> kWeaponAttackPoints{
    20, 40, 20, 100, 60, 100, 60, 100, 80, 60,
};
constexpr std::uint32_t kBossTrialPoints = 20000;
constexpr std::uint32_t kClearPoints = 100000;

// Chain points per link: below each limit, the multiplier beside it.
struct ChainBonus {
  std::uint16_t below = 0;
  std::uint32_t points = 0;
};
constexpr std::array<ChainBonus, 7> kChainBonuses{{
    {6, 10},
    {11, 20},
    {16, 40},
    {21, 80},
    {26, 160},
    {31, 320},
    {51, 640},
}};
constexpr std::uint32_t kLongChainPoints = 1280;

constexpr std::uint32_t kPercent = 100;
constexpr std::uint32_t kCountableRooms = 361;

// Load phases.
constexpr int kLoadAtlas = 0;
constexpr int kUploadAtlas = 1;
constexpr int kLoadRankScreen = 2;
constexpr int kUploadRankScreen = 3;
constexpr int kLoadDone = 4;

constexpr std::int16_t kAtlasLeft = 832;
constexpr std::int16_t kAtlasPageWidth = 64;
constexpr std::int16_t kAtlasTop = 0x100;
constexpr std::int16_t kAtlasHeight = 0xFF;
static_assert(static_cast<std::size_t>(kAtlasHeight) ==
              Content::kResultsPageRows);
constexpr Render::ScreenRect kAtlasPaletteArea{0x300, 0x1FF, 0x80, 1};
// How the GPU addresses a texture page (its 64-halfword column, then its
// 256-row band) and a palette (its row, then its 16-halfword column).
constexpr int kTexturePageHeight = 256;
constexpr unsigned kTexturePageBandShift = 4;
constexpr unsigned kClutRowShift = 6;
constexpr unsigned kClutColumnShift = 4;
constexpr auto kAtlasClut = static_cast<std::uint16_t>(
    (static_cast<unsigned>(kAtlasPaletteArea.y) << kClutRowShift) |
    (static_cast<unsigned>(kAtlasPaletteArea.x) >> kClutColumnShift));
// The palette's first two colors are cleared before it is uploaded.
constexpr std::size_t kAtlasPaletteClearedWords = 2;
constexpr std::int16_t kRankScreenLeft = 0;
constexpr std::int16_t kRankScreenTop = 0x100;
constexpr std::int16_t kVramWidth = 1024;
constexpr std::int16_t kVramHeight = 512;

// Screen frames and positions.
constexpr int kRankRevealFrame = 0xD0;
constexpr int kScoreFrame = 0x20;
constexpr int kMapCompletionFrame = 0x70;
constexpr int kRankHeadingFrame = 0xC0;
constexpr int kHeldFrame = 0x1000;
constexpr int kLeaveFrames = 8;
constexpr int kCenterX = 0xA0;
constexpr ScreenPoint kCongratulationsOrigin{kCenterX, 0x28};
constexpr ScreenPoint kScoreOrigin{kCenterX, 0x50};
constexpr ScreenPoint kMapCompletionOrigin{kCenterX, 0x66};
constexpr ScreenPoint kRankHeadingOrigin{kCenterX, 0x8A};
constexpr ScreenPoint kRankOrigin{kCenterX, 0x9A};

constexpr int kSoundCounting = 0x72;
constexpr int kSoundCounted = 0x73;
constexpr int kSoundRankReveal = 0x77;
constexpr int kSoundRankRevealEcho = 0x78;

constexpr int kFadeMaximum = 64;
constexpr int kCountStartFade = 32;
constexpr int kCountShift = 5;
constexpr std::uint32_t kCountSteps = 32;
constexpr int kWipeSpeedShift = 3;

constexpr int kRankBackgroundPanels = 5;
constexpr int kRankBackgroundSlot = 0x7FE;
constexpr std::int16_t kRankBackgroundTop = 8;
constexpr std::int16_t kRankBackgroundBottom = 232;
constexpr std::uint8_t kRankBackgroundTexelBottom = 224;
constexpr std::uint16_t kRankBackgroundFirstPage = 16;
// getTPage(3, 0, 0, 0): the reserved colour depth the original names.
constexpr std::uint16_t kRankBackgroundPageBits = 0x180;

constexpr std::size_t kScoreDigits = 9;
constexpr std::size_t kMapDigits = 3;
// The score's thousands separators follow these digits.
constexpr std::size_t kFirstSeparatorDigit = 2;
constexpr std::size_t kSecondSeparatorDigit = 5;
constexpr int kDigitAdvance = 12;
constexpr int kDigitDrop = 3;
constexpr int kColonDrop = 7;
constexpr int kColonGap = 2;
constexpr int kUnitDrop = 8;
constexpr int kSeparatorDrop = 0xE;
constexpr int kSeparatorGap = 3;
constexpr int kScoreDigitsWidth = 0x74;
constexpr int kMapDigitsWidth = 0x26;

struct Pen {
  int x = 0;
  int y = 0;
};

enum class RegionStyle : std::uint8_t { kTintFade, kFlashFade, kWipe };

void Draw(RegionStyle style, const Render::TextureRegion& region, Pen pen,
          const RegionColorPair& colors, int wipe_edge, ResultsHost& host) {
  switch (style) {
    case RegionStyle::kTintFade:
      Render::DrawTextureTintFade(region, pen.x, pen.y, colors, host);
      break;
    case RegionStyle::kFlashFade:
      Render::DrawTextureFlashFade(region, pen.x, pen.y, colors, host);
      break;
    case RegionStyle::kWipe:
      Render::DrawTextureWipe(region, pen.x, pen.y, colors, wipe_edge, host);
      break;
  }
}

// The texture page of atlas page `page`, uploaded beside the pages before it.
constexpr std::uint16_t AtlasTexturePage(std::size_t page) {
  constexpr auto kFirstColumn =
      static_cast<std::size_t>(kAtlasLeft / kAtlasPageWidth);
  constexpr auto kBand =
      static_cast<std::size_t>(kAtlasTop / kTexturePageHeight);
  return static_cast<std::uint16_t>((kFirstColumn + page) |
                                    (kBand << kTexturePageBandShift));
}

Render::TextureRegion AtlasRegion(const Content::ResultsRegion& region) {
  return {.u = region.x,
          .v = region.y,
          .width = region.width,
          .height = region.height,
          .texture_page = AtlasTexturePage(region.page),
          .clut = kAtlasClut};
}

Render::RegionColor TintOf(const Content::EndingResultsCatalog& catalog,
                           Content::ResultsColorRole role) {
  const Content::ResultsColor& color = catalog.Color(role);
  return {.r = color.red, .g = color.green, .b = color.blue, .step = 0};
}

RegionColorPair TintsOf(const Content::EndingResultsCatalog& catalog,
                        Content::ResultsColorRole left,
                        Content::ResultsColorRole right) {
  return {TintOf(catalog, left), TintOf(catalog, right)};
}

int ClampFade(int frame) { return std::clamp(frame, 0, kFadeMaximum); }

RegionColorPair Faded(RegionColorPair colors, int fade) {
  colors[0].step = static_cast<std::uint8_t>(fade);
  return colors;
}

int CountVisitedRooms(const ClearProgress& progress,
                      std::span<const std::uint32_t> countable_room_bits) {
  if (countable_room_bits.size() < kRoomFlagWords) {
    VS::Core::LogWarn(
        "ending", "Countable rooms table has {} of {} words; counting those",
        countable_room_bits.size(), kRoomFlagWords);
  }
  const std::size_t words =
      std::min(countable_room_bits.size(), progress.visited_rooms.size());
  int count = 0;
  for (std::size_t word = 0; word < words; ++word) {
    count +=
        std::popcount(progress.visited_rooms[word] & countable_room_bits[word]);
  }
  return count;
}

int CountOpenedChests(const PlaythroughFlags& flags) {
  return static_cast<int>(std::ranges::count_if(
      flags.chests_opened, [](std::uint8_t opened) { return opened != 0; }));
}

// Raises the best room and chest counts to this playthrough's.
void RaiseExplorationRecords(ClearProgress& progress,
                             std::span<const std::uint32_t> countable_rooms) {
  const auto rooms =
      static_cast<std::uint32_t>(CountVisitedRooms(progress, countable_rooms));
  const auto chests =
      static_cast<std::uint32_t>(CountOpenedChests(progress.flags));
  ScoreRecord& score = progress.score;
  score.map_completion = std::max(score.map_completion, rooms);
  score.opened_chest_count = std::max(score.opened_chest_count, chests);
}

bool AllActionsUnlocked(const ClearProgress& progress, std::size_t first,
                        std::size_t end,
                        std::span<const std::size_t> excluded) {
  for (std::size_t action = first; action < end; ++action) {
    if (std::ranges::find(excluded, action) != excluded.end()) continue;
    if (!progress.unlocked_actions[action]) return false;
  }
  return true;
}

void ResetPlaythrough(ClearProgress& progress) {
  progress.visited_rooms = {};
  PlaythroughFlags& flags = progress.flags;
  flags = {.clear_count = flags.clear_count,
           .difficulty = flags.difficulty,
           .normal_mode_cleared = flags.normal_mode_cleared};
}

// Why a clear cannot be committed, or nothing when it can: the room table
// must be whole and there must be a rank, the play time a clock time and the
// kept flags the values a clear save accepts (Save::ValidateContent).
std::optional<std::string> ClearRefusal(const ClearProgress& progress,
                                        const ResultsTables& tables) {
  if (tables.countable_room_bits.size() != kRoomFlagWords) {
    return std::format("the countable rooms table has {} of {} words",
                       tables.countable_room_bits.size(), kRoomFlagWords);
  }
  if (tables.ranks.empty()) return "the results tables have no rank";
  const PlayTimeRecord& time = progress.play_time;
  if (time.hours < 0 || time.hours > State::kMaxPlayTimeHours ||
      time.minutes < 0 || time.minutes >= kMinutesPerHour) {
    return std::format("the play time {}:{:02} is not a clock time", time.hours,
                       time.minutes);
  }
  const PlaythroughFlags& flags = progress.flags;
  if (flags.clear_count > kClearCountLimit) {
    return std::format("the clear count {} is over {}", int{flags.clear_count},
                       int{kClearCountLimit});
  }
  if (flags.difficulty > kFirstClearDifficulty ||
      flags.normal_mode_cleared > 1) {
    return std::format(
        "the difficulty {} and normal-mode clear {} are not flags",
        int{flags.difficulty}, int{flags.normal_mode_cleared});
  }
  return std::nullopt;
}

// The results of a committed clear: ENDING.PRG scored the game's records
// again once the commit had stored them, and the reset rooms and chests left
// the exploration records as the commit raised them.
ClearResults ScoreClear(const ClearProgress& committed,
                        const ResultsTables& tables) {
  ResultsState state{.clear_count = committed.flags.clear_count};
  CalculateClearScore(state, committed.score);
  DetermineRiskbreakerRank(state, committed.score, tables);
  return {.clear_count = state.clear_count,
          .final_score = state.final_score,
          .map_completion = static_cast<int>(
              (committed.score.map_completion * kPercent) / kCountableRooms),
          .rank = state.rank};
}

// Uploads the first kAtlasHeight rows of atlas page `page`, a 4-bit image one
// texture page (kAtlasPageWidth halfwords) wide, beside the pages before it.
// The labels page also brings the atlas palette: its first eight 16-color
// rows, with the first two colors cleared.
void UploadAtlasPage(std::size_t page, const Content::NativeImage& image,
                     ResultsHost& host) {
  constexpr auto kWidth =
      static_cast<std::uint32_t>(kAtlasPageWidth) *
      Content::PixelsPerHalfword(Content::ImageDepth::kIndexed4);
  if (image.depth != Content::ImageDepth::kIndexed4 || image.width != kWidth ||
      image.height < static_cast<std::uint32_t>(kAtlasHeight)) {
    VS::Core::LogWarn(
        "ending",
        "Results atlas page {} refused: it is {}-bit and {}x{}; a page is "
        "4-bit, {} pixels wide and at least {} high",
        page, Content::BitsPerPixel(image.depth), image.width, image.height,
        kWidth, kAtlasHeight);
    return;
  }
  const std::vector<std::uint16_t> words = Content::PackedWords(image);
  const auto left = static_cast<std::int16_t>(
      kAtlasLeft + (static_cast<int>(page) * kAtlasPageWidth));
  const auto texels =
      std::span(words).first(static_cast<std::size_t>(kAtlasPageWidth) *
                             static_cast<std::size_t>(kAtlasHeight));
  host.LoadImage({left, kAtlasTop, kAtlasPageWidth, kAtlasHeight},
                 std::as_bytes(texels));
  if (page != 0) return;
  std::vector<std::uint16_t> colors = Content::PaletteWords(image);
  const auto count = static_cast<std::size_t>(kAtlasPaletteArea.width);
  if (colors.size() < count) {
    VS::Core::LogWarn("ending",
                      "Results atlas palette refused: the page has {} "
                      "colors; the atlas palette has {}",
                      colors.size(), count);
    return;
  }
  colors.resize(count);
  std::fill_n(colors.begin(), kAtlasPaletteClearedWords, std::uint16_t{0});
  host.LoadImage(kAtlasPaletteArea, std::as_bytes(std::span(colors)));
}

void UploadAtlas(ResultsHost& host) {
  const auto pages = Content::ResultsAtlasPages();
  for (std::size_t page = 0; page < pages.size(); ++page) {
    if (const auto* image = host.ResultsImage(pages[page].id)) {
      UploadAtlasPage(page, *image, host);
    }
  }
}

// Uploads the rank background `id`, a 16-bit image, at the rank screen's
// origin.
void UploadRankScreen(std::string_view id, ResultsHost& host) {
  const auto* image = host.ResultsImage(id);
  if (image == nullptr) return;
  if (image->depth != Content::ImageDepth::kDirect16 ||
      image->width > static_cast<std::uint32_t>(kVramWidth - kRankScreenLeft) ||
      image->height >
          static_cast<std::uint32_t>(kVramHeight - kRankScreenTop)) {
    VS::Core::LogWarn(
        "ending",
        "Rank screen {} refused: it is {}-bit and {}x{}; a rank screen is "
        "16-bit and at most {}x{}",
        id, Content::BitsPerPixel(image->depth), image->width, image->height,
        kVramWidth - kRankScreenLeft, kVramHeight - kRankScreenTop);
    return;
  }
  const std::vector<std::uint16_t> words = Content::PackedWords(*image);
  host.LoadImage(
      {kRankScreenLeft, kRankScreenTop, static_cast<std::int16_t>(image->width),
       static_cast<std::int16_t>(image->height)},
      std::as_bytes(std::span(words)));
}

void ScoreFile(ResultsState& state, const ClearResults& results,
               const ResultsTables& tables, ResultsHost& host) {
  host.ReleaseResultsImages();
  state.displayed_map_completion = 0;
  state.displayed_score = 0;
  state.animation_frame = 0;
  state.is_leaving = false;
  state.clear_count = results.clear_count;
  state.map_completion = results.map_completion;
  state.final_score = results.final_score;
  state.rank = results.rank;
  if (state.rank >= tables.ranks.size()) {
    VS::Core::LogWarn("ending", "Rank screen {} refused: there are {} ranks",
                      state.rank, tables.ranks.size());
    state.load_phase = kLoadDone;
    return;
  }
  host.LoadResultsImage(tables.ranks[state.rank].background);
  ++state.load_phase;
}

// The digits "%0Nd" prints, cut to N characters.
std::string Digits(std::int64_t value, std::size_t count) {
  std::string text = std::format("{:0{}}", value, count);
  text.resize(count, '0');
  return text;
}

struct NumberLayout {
  const Render::TextureRegion ResultsGlyphs::* label = nullptr;
  const Render::TextureRegion ResultsGlyphs::* unit = nullptr;
  std::size_t digits = 0;
  // The digits' width and separators' allowance in the centring.
  int digits_width = 0;
  bool separators = false;
};

constexpr NumberLayout kScoreLayout{
    .label = &ResultsGlyphs::score_label,
    .unit = &ResultsGlyphs::score_unit,
    .digits = kScoreDigits,
    .digits_width = kScoreDigitsWidth,
    .separators = true,
};
constexpr NumberLayout kMapLayout{
    .label = &ResultsGlyphs::map_label,
    .unit = &ResultsGlyphs::percent_sign,
    .digits = kMapDigits,
    .digits_width = kMapDigitsWidth,
};

// One region's style, colors and wipe for each part of a number.
struct NumberStyle {
  RegionStyle style = RegionStyle::kTintFade;
  RegionColorPair colors{};
  int wipe_edge = 0;
};

// The label, colon, digits (with separators after the third and sixth) and
// unit, centred on origin.x.
void DrawNumber(const NumberLayout& layout, ScreenPoint origin,
                const std::string& digits, const NumberStyle& look,
                const ResultsGlyphs& glyphs, ResultsHost& host) {
  const Render::TextureRegion& label = glyphs.*layout.label;
  const Render::TextureRegion& unit = glyphs.*layout.unit;
  const auto draw = [&](const Render::TextureRegion& region, Pen pen) {
    Draw(look.style, region, pen, look.colors, look.wipe_edge, host);
  };
  int width =
      label.width + glyphs.colon.width + unit.width + layout.digits_width;
  if (layout.separators) width += 2 * glyphs.thousands_separator.width;
  Pen pen{origin.x - (width >> 1), origin.y};
  draw(label, pen);
  pen.x += label.width;
  draw(glyphs.colon, {pen.x, pen.y + kColonDrop});
  pen.x += kColonGap + glyphs.colon.width;
  for (std::size_t index = 0; index < layout.digits; ++index) {
    const char digit = digits[index];
    if (digit >= '0' && digit <= '9') {
      draw(glyphs.digits[static_cast<std::size_t>(digit - '0')],
           {pen.x, pen.y + kDigitDrop});
    }
    pen.x += kDigitAdvance;
    if (layout.separators &&
        (index == kFirstSeparatorDigit || index == kSecondSeparatorDigit)) {
      draw(glyphs.thousands_separator, {pen.x, pen.y + kSeparatorDrop});
      pen.x += kSeparatorGap + glyphs.thousands_separator.width;
    }
  }
  draw(unit, {pen.x, pen.y + kUnitDrop});
}

// Starts the counting sound when a count begins and swaps it for the counted
// sound when the count reaches its target.
void PlayCountSounds(bool counting_started, bool count_reached,
                     bool& is_incrementing, ResultsHost& host) {
  if (counting_started) {
    is_incrementing = true;
    host.PlaySound(kSoundCounting);
  }
  if (count_reached && is_incrementing) {
    is_incrementing = false;
    host.StopSound(kSoundCounting);
    host.PlaySound(kSoundCounted);
  }
}
}  // namespace

ResultsTables ResultsTablesFrom(
    const Content::EndingResultsCatalog& catalog,
    std::span<const std::uint32_t> countable_room_bits) {
  using Content::ResultsColorRole;
  using Content::ResultsGlyph;
  const auto glyph = [&catalog](ResultsGlyph role) {
    return AtlasRegion(catalog.Glyph(role));
  };
  ResultsTables tables;
  tables.countable_room_bits = countable_room_bits;
  ResultsGlyphs& glyphs = tables.glyphs;
  for (std::size_t digit = 0; digit < glyphs.digits.size(); ++digit) {
    glyphs.digits[digit] = glyph(static_cast<ResultsGlyph>(
        static_cast<std::size_t>(ResultsGlyph::kDigit0) + digit));
  }
  glyphs.thousands_separator = glyph(ResultsGlyph::kThousandsSeparator);
  glyphs.colon = glyph(ResultsGlyph::kColon);
  glyphs.score_label = glyph(ResultsGlyph::kScore);
  glyphs.score_unit = glyph(ResultsGlyph::kPoints);
  glyphs.map_label = glyph(ResultsGlyph::kMapCompleted);
  glyphs.percent_sign = glyph(ResultsGlyph::kPercent);
  glyphs.rank_heading = glyph(ResultsGlyph::kRiskbreakerRank);
  glyphs.mission_complete = {glyph(ResultsGlyph::kMissionComplete1),
                             glyph(ResultsGlyph::kMissionComplete2)};
  for (const Content::RiskbreakerRank& rank : catalog.ranks) {
    const auto* screen = Content::ResultsRankScreen(rank.background);
    ResultsRank& entry = tables.ranks.emplace_back(ResultsRank{
        .minimum_titles = rank.minimum_titles,
        .minimum_score = rank.minimum_score,
        .words = {},
        .background = screen != nullptr ? screen->id : std::string()});
    for (const std::size_t word : rank.words) {
      entry.words.push_back(AtlasRegion(catalog.regions.at(word)));
    }
  }
  ResultsTints& tints = tables.tints;
  tints.congratulations = {
      TintOf(catalog, ResultsColorRole::kMissionCompleteLeft),
      TintOf(catalog, ResultsColorRole::kMissionCompleteMiddle),
      TintOf(catalog, ResultsColorRole::kMissionCompleteRight)};
  tints.score = TintsOf(catalog, ResultsColorRole::kScoreLeft,
                        ResultsColorRole::kScoreRight);
  tints.counting_score = TintsOf(catalog, ResultsColorRole::kScoreCountingLeft,
                                 ResultsColorRole::kScoreCountingRight);
  tints.map_completion = TintsOf(catalog, ResultsColorRole::kMapCompletedLeft,
                                 ResultsColorRole::kMapCompletedRight);
  tints.counting_map_completion =
      TintsOf(catalog, ResultsColorRole::kMapCompletedCountingLeft,
              ResultsColorRole::kMapCompletedCountingRight);
  tints.rank_heading = TintsOf(catalog, ResultsColorRole::kRankHeadingLeft,
                               ResultsColorRole::kRankHeadingRight);
  tints.rank_label = TintsOf(catalog, ResultsColorRole::kRankTitleLeft,
                             ResultsColorRole::kRankTitleRight);
  return tables;
}

std::expected<ClearOutcome, std::string> ResolveClear(
    const ClearProgress& progress, const ResultsTables& tables) {
  if (auto refusal = ClearRefusal(progress, tables)) {
    return std::unexpected(std::move(*refusal));
  }
  ClearOutcome outcome{.progress = progress};
  UpdateClearProgress(outcome.progress, tables.countable_room_bits);
  outcome.results = ScoreClear(outcome.progress, tables);
  return outcome;
}

// decomp: ENDING.PRG do_updateClearGameStats (src/ENDING/ENDING.PRG/D4.c:1560;
// was _do_updateClearGameStats)
void CommitClearProgress(ClearProgress& progress,
                         std::span<const std::uint32_t> countable_room_bits) {
  ScoreRecord& score = progress.score;
  const int minutes =
      (progress.play_time.hours * kMinutesPerHour) + progress.play_time.minutes;
  if (score.completion_time_minutes == 0 ||
      static_cast<std::uint32_t>(minutes) < score.completion_time_minutes) {
    score.clear_count = progress.flags.clear_count;
    score.completion_time_minutes = static_cast<std::uint32_t>(minutes);
  }
  AwardClearTitles(progress, countable_room_bits);
  ResetPlaythrough(progress);
  PlaythroughFlags& flags = progress.flags;
  if (flags.difficulty != 0) {
    flags.normal_mode_cleared = 1;
  } else {
    flags.difficulty = kFirstClearDifficulty;
  }
  if (flags.clear_count < kClearCountLimit) ++flags.clear_count;
  progress.entry_zone = kClearEntryZone;
  progress.entry_room = kClearEntryRoom;
}

// decomp: ENDING.PRG updateClearGameStats (src/ENDING/ENDING.PRG/D4.c:1613; was
// _updateClearGameStats)
void UpdateClearProgress(ClearProgress& progress,
                         std::span<const std::uint32_t> countable_room_bits) {
  CommitClearProgress(progress, countable_room_bits);
}

// decomp: ENDING.PRG updateTitles (src/ENDING/ENDING.PRG/D4.c:1648; was
// _updateTitles)
void AwardClearTitles(ClearProgress& progress,
                      std::span<const std::uint32_t> countable_room_bits) {
  ScoreRecord& score = progress.score;
  const PlaythroughFlags& flags = progress.flags;
  if (score.completion_time_minutes < kTenHoursMinutes) {
    score.titles |= kTitleUnderTenHours;
  }
  if (AllActionsUnlocked(progress, kUpperActionsFirst, kUpperActionsEnd, {})) {
    score.titles |= kTitleUpperActions;
  }
  if (AllActionsUnlocked(progress, kLowerActionsFirst, kLowerActionsEnd,
                         kLowerActionsExcluded)) {
    score.titles |= kTitleLowerActions;
  }
  if (progress.save_count == 0) score.titles |= kTitleNeverSaved;
  if (!flags.magic_used) score.titles |= kTitleNoMagic;
  if (!flags.battle_abilities_used) score.titles |= kTitleNoBattleAbilities;
  if (!flags.break_arts_used) score.titles |= kTitleNoBreakArts;
  RaiseExplorationRecords(progress, countable_room_bits);
  for (std::size_t boss = 0; boss < flags.bosses_defeated.size(); ++boss) {
    if (flags.bosses_defeated[boss]) {
      score.titles |= 1U << (kTitleFirstBoss + boss);
    }
  }
  if (flags.gold_key_obtained) score.titles |= kTitleGoldKey;
  if (flags.chest_key_obtained) score.titles |= kTitleChestKey;
}

// decomp: ENDING.PRG congratulationsScreen (src/ENDING/ENDING.PRG/D4.c:1774;
// was func_8006BD78)
void ShowClearResults(ResultsState& state, const ClearResults& results,
                      const ResultsTables& tables, ResultsHost& host) {
  state.load_phase = kLoadAtlas;
  host.SetDisplayEnabled(true);
  bool is_complete = false;
  do {
    Credits::BeginFrame(host);
    is_complete = LoadClearResultsStep(state, results, tables, host);
    Credits::PresentFrame(Credits::kFrameOrderingSlot, host);
  } while (!is_complete);
  do {
    Credits::BeginFrame(host);
    is_complete = DrawClearResults(state, tables, host);
    host.WaitTick();
    Credits::PresentFrame(Credits::kFrameOrderingSlot, host);
  } while (!is_complete);
}

// decomp: ENDING.PRG initCongratulationsScreen
// (src/ENDING/ENDING.PRG/D4.c:1803; was func_8006BE04)
bool LoadClearResultsStep(ResultsState& state, const ClearResults& results,
                          const ResultsTables& tables, ResultsHost& host) {
  switch (state.load_phase) {
    case kLoadAtlas:
      for (const auto& page : Content::ResultsAtlasPages()) {
        host.LoadResultsImage(page.id);
      }
      ++state.load_phase;
      return false;
    case kUploadAtlas:
      UploadAtlas(host);
      ++state.load_phase;
      return false;
    case kLoadRankScreen:
      ScoreFile(state, results, tables, host);
      return false;
    case kUploadRankScreen:
      if (state.rank < tables.ranks.size()) {
        UploadRankScreen(tables.ranks[state.rank].background, host);
      }
      ++state.load_phase;
      return false;
    default:
      state.load_phase = kLoadAtlas;
      host.ReleaseResultsImages();
      return true;
  }
}

// decomp: ENDING.PRG renderCongratulationsScreen
// (src/ENDING/ENDING.PRG/D4.c:1958; was _renderCongratulationsScreen)
bool DrawClearResults(ResultsState& state, const ResultsTables& tables,
                      ResultsHost& host) {
  if (!state.is_leaving) {
    const int frame = state.animation_frame;
    if (frame == kRankRevealFrame) {
      host.PlaySound(kSoundRankReveal);
      host.PlaySound(kSoundRankRevealEcho);
    }
    DrawRankBackground(frame, host);
    DrawCongratulations(kCongratulationsOrigin, frame, tables, host);
    DrawCountingScore(kScoreOrigin, frame - kScoreFrame, state, tables, host);
    DrawCountingMapCompletion(kMapCompletionOrigin, frame - kMapCompletionFrame,
                              state, tables, host);
    DrawRiskbreakerRankHeading(kRankHeadingOrigin, frame - kRankHeadingFrame,
                               tables, host);
    DrawRiskbreakerRank(kRankOrigin, frame - kRankRevealFrame, state, tables,
                        host);
    if (state.animation_frame > kHeldFrame) state.animation_frame = kHeldFrame;
    if (host.ButtonsPressed() != 0) {
      state.is_leaving = true;
      state.animation_frame = 0;
    }
  } else {
    const int fade = kLeaveFrames - state.animation_frame;
    DrawRankBackground(fade, host);
    DrawCongratulations(kCongratulationsOrigin, fade, tables, host);
    DrawScore(kScoreOrigin, fade, state, tables, host);
    DrawMapCompletion(kMapCompletionOrigin, fade, state, tables, host);
    DrawRiskbreakerRankHeading(kRankHeadingOrigin, fade, tables, host);
    DrawRiskbreakerRank(kRankOrigin, fade, state, tables, host);
    if (state.animation_frame >= kLeaveFrames) return true;
  }
  ++state.animation_frame;
  return false;
}

// decomp: ENDING.PRG fadeIn (src/ENDING/ENDING.PRG/D4.c:2013; was
// func_8006C3CC)
void DrawRankBackground(int fade_frame, DisplayHost& host) {
  const int fade = ClampFade(fade_frame);
  if (fade <= 0) return;
  for (int panel = 0; panel < kRankBackgroundPanels; ++panel) {
    const auto left = static_cast<std::int16_t>(panel * kAtlasPageWidth);
    const auto right = static_cast<std::int16_t>(left + kAtlasPageWidth);
    constexpr auto kTexelRight = static_cast<std::uint8_t>(kAtlasPageWidth);
    host.DrawTexturedQuad(
        {.ordering_slot = kRankBackgroundSlot,
         .corners = {{{left, kRankBackgroundTop},
                      {right, kRankBackgroundTop},
                      {left, kRankBackgroundBottom},
                      {right, kRankBackgroundBottom}}},
         .texels = {{{0, 0},
                     {kTexelRight, 0},
                     {0, kRankBackgroundTexelBottom},
                     {kTexelRight, kRankBackgroundTexelBottom}}},
         .texture_page = static_cast<std::uint16_t>(
             (kRankBackgroundFirstPage + panel) | kRankBackgroundPageBits),
         .brightness = static_cast<std::uint8_t>(fade * 2)});
  }
}

// decomp: ENDING.PRG renderCongratulations (src/ENDING/ENDING.PRG/D4.c:2171;
// was _renderCongratulations)
void DrawCongratulations(ScreenPoint origin, int fade_frame,
                         const ResultsTables& tables, ResultsHost& host) {
  const int fade = ClampFade(fade_frame);
  if (fade <= 0) return;
  auto colors = tables.tints.congratulations;
  colors[0].step = static_cast<std::uint8_t>(fade);
  colors[1].step = static_cast<std::uint8_t>(fade);
  const auto& [first, second] = tables.glyphs.mission_complete;
  const int x = origin.x - ((first.width + second.width) >> 1);
  Draw(RegionStyle::kFlashFade, first, {x, origin.y}, {colors[0], colors[1]}, 0,
       host);
  Draw(RegionStyle::kFlashFade, second, {x + first.width, origin.y},
       {colors[1], colors[2]}, 0, host);
}

// decomp: ENDING.PRG renderScore (src/ENDING/ENDING.PRG/D4.c:2197; was
// _renderScore)
void DrawScore(ScreenPoint origin, int fade_frame, const ResultsState& state,
               const ResultsTables& tables, ResultsHost& host) {
  const int fade = ClampFade(fade_frame);
  if (fade <= 0) return;
  DrawNumber(kScoreLayout, origin,
             Digits(static_cast<std::int32_t>(state.final_score), kScoreDigits),
             {.style = RegionStyle::kTintFade,
              .colors = Faded(tables.tints.score, fade)},
             tables.glyphs, host);
}

// decomp: ENDING.PRG renderIncrementalScore (src/ENDING/ENDING.PRG/D4.c:2247;
// was _renderIncrementalScore)
void DrawCountingScore(ScreenPoint origin, int animation_frame,
                       ResultsState& state, const ResultsTables& tables,
                       ResultsHost& host) {
  const int fade = ClampFade(animation_frame);
  if (fade <= 0) return;
  const int wipe_edge = origin.x + (fade << kWipeSpeedShift);
  if (state.final_score != 0 && fade >= kCountStartFade) {
    PlayCountSounds(
        state.displayed_score == 0,
        static_cast<std::uint32_t>(state.displayed_score) == state.final_score,
        state.is_score_incrementing, host);
  }
  if (fade >= kCountStartFade) {
    state.displayed_score = static_cast<std::int32_t>(
        (state.final_score >> kCountShift) *
        static_cast<std::uint32_t>(fade - kCountStartFade));
  }
  if (fade == kFadeMaximum) {
    state.displayed_score = static_cast<std::int32_t>(state.final_score);
  }
  DrawNumber(kScoreLayout, origin, Digits(state.displayed_score, kScoreDigits),
             {.style = RegionStyle::kWipe,
              .colors = tables.tints.counting_score,
              .wipe_edge = wipe_edge},
             tables.glyphs, host);
}

// decomp: ENDING.PRG renderMapCompletion (src/ENDING/ENDING.PRG/D4.c:2319; was
// _renderMapCompletion)
void DrawMapCompletion(ScreenPoint origin, int fade_frame,
                       const ResultsState& state, const ResultsTables& tables,
                       ResultsHost& host) {
  const int fade = ClampFade(fade_frame);
  if (fade <= 0) return;
  DrawNumber(kMapLayout, origin, Digits(state.map_completion, kMapDigits),
             {.style = RegionStyle::kTintFade,
              .colors = Faded(tables.tints.map_completion, fade)},
             tables.glyphs, host);
}

// decomp: ENDING.PRG renderIncrementalMapCompletion
// (src/ENDING/ENDING.PRG/D4.c:2363; was _renderIncrementalMapCompletion)
void DrawCountingMapCompletion(ScreenPoint origin, int fade_frame,
                               ResultsState& state, const ResultsTables& tables,
                               ResultsHost& host) {
  const int fade = ClampFade(fade_frame);
  if (fade <= 0) return;
  const int wipe_edge = origin.x + (fade << kWipeSpeedShift);
  const auto target = static_cast<std::uint32_t>(state.map_completion);
  if (state.map_completion != 0 && fade >= kCountStartFade) {
    PlayCountSounds(state.displayed_map_completion == 0,
                    state.displayed_map_completion == target,
                    state.is_map_completion_incrementing, host);
  }
  if (fade >= kCountStartFade) {
    if (target >= kCountSteps) {
      state.displayed_map_completion =
          static_cast<std::uint32_t>(state.map_completion *
                                     (fade - kCountStartFade)) >>
          kCountShift;
    } else if (state.displayed_map_completion < target) {
      ++state.displayed_map_completion;
    }
  }
  DrawNumber(kMapLayout, origin,
             Digits(static_cast<std::int32_t>(state.displayed_map_completion),
                    kMapDigits),
             {.style = RegionStyle::kWipe,
              .colors = tables.tints.counting_map_completion,
              .wipe_edge = wipe_edge},
             tables.glyphs, host);
}

// decomp: ENDING.PRG renderRiskbreakerRankHeader
// (src/ENDING/ENDING.PRG/D4.c:2430; was _renderRiskbreakerRankHeader)
void DrawRiskbreakerRankHeading(ScreenPoint origin, int timer,
                                const ResultsTables& tables,
                                ResultsHost& host) {
  const int fade = ClampFade(timer);
  if (fade <= 0) return;
  const Render::TextureRegion& heading = tables.glyphs.rank_heading;
  Draw(RegionStyle::kTintFade, heading,
       {origin.x - (heading.width >> 1), origin.y},
       Faded(tables.tints.rank_heading, fade), 0, host);
}

// decomp: ENDING.PRG renderRiskbreakerRank (src/ENDING/ENDING.PRG/D4.c:2449;
// was _renderRiskbreakerRank)
void DrawRiskbreakerRank(ScreenPoint origin, int timer,
                         const ResultsState& state, const ResultsTables& tables,
                         ResultsHost& host) {
  const int fade = ClampFade(timer);
  if (fade <= 0) return;
  if (state.rank >= tables.ranks.size()) {
    VS::Core::LogWarn("ending", "Rank {} title refused: there are {} ranks",
                      state.rank, tables.ranks.size());
    return;
  }
  const auto& words = tables.ranks[state.rank].words;
  int inset = 0;
  for (const Render::TextureRegion& word : words) inset += word.width;
  const auto colors = Faded(tables.tints.rank_label, fade);
  Pen pen{origin.x - (inset / 2), origin.y};
  for (const Render::TextureRegion& word : words) {
    Draw(RegionStyle::kFlashFade, word, pen, colors, 0, host);
    pen.x += word.width;
  }
}

// decomp: ENDING.PRG determineRank (src/ENDING/ENDING.PRG/D4.c:2514; was
// _determineRank)
void DetermineRiskbreakerRank(ResultsState& state, const ScoreRecord& score,
                              const ResultsTables& tables) {
  const int titles = std::popcount(score.titles & kRankedTitleMask);
  for (std::size_t rank = 0; rank < tables.ranks.size(); ++rank) {
    const ResultsRank& entry = tables.ranks[rank];
    if (titles >= entry.minimum_titles &&
        state.final_score >= entry.minimum_score) {
      state.rank = static_cast<std::uint32_t>(rank);
      return;
    }
  }
}

// decomp: ENDING.PRG updateScore (src/ENDING/ENDING.PRG/D4.c:2544; was
// _updateScore)
void CalculateClearScore(ResultsState& state, const ScoreRecord& score) {
  std::uint32_t total = 0;
  for (std::size_t index = 0; index < kEnemyClassCount; ++index) {
    total += score.enemy_kills[index] * kEnemyKillPoints[index];
  }
  for (std::size_t index = 0; index < kWeaponCategoryCount; ++index) {
    total += score.weapon_attacks[index] * kWeaponAttackPoints[index];
  }
  for (const std::uint32_t time : score.boss_trial_times) {
    if (time != kUnsetTrialTime) total += kBossTrialPoints;
  }
  const auto bonus = std::ranges::find_if(
      kChainBonuses,
      [&](const ChainBonus& entry) { return score.max_chain < entry.below; });
  total += score.max_chain *
           (bonus != kChainBonuses.end() ? bonus->points : kLongChainPoints);
  total += static_cast<std::uint32_t>(state.clear_count) * kClearPoints;
  if (state.clear_count != 0 &&
      score.completion_time_minutes < kTenHoursMinutes) {
    if (score.completion_time_minutes >= kNineHoursMinutes) {
      total += total / kNineHoursBonusDivisor;
    } else if (score.completion_time_minutes >= kFiveHoursMinutes) {
      total += total / 2;
    } else {
      total *= 2;
    }
  }
  total += score.streak_score;
  total += score.misc_score;
  state.final_score = std::min(total, kMaximumScore);
}
}  // namespace VS::Ending
