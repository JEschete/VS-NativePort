#include "Save/NativeFilePresentation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Battle/Feedback.hpp"
#include "Content/AreaMap.hpp"
#include "Content/AreaMapLoading.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/StringTables.hpp"
#include "Content/VariableFont.hpp"
#include "Content/VariableLabel.hpp"
#include "Core/Text/TextCode.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Input/Pad.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Render/UiLayout.hpp"
#include "Save/FileMenu.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeFileText.hpp"
#include "Title/SaveFiles.hpp"

namespace mcman_text = VS::Content::text::mcman_bin;

namespace VS::Game::Save {
namespace {
using FileLabel = VS::Menu::Files::Label;
using FileStat = VS::Menu::Files::Stat;
using FileState = VS::Menu::Files::State;
constexpr unsigned kArtworkCount = 48;
constexpr unsigned kLastScene = 31;
constexpr int kVisibleRows = 3;
constexpr int kCardLeft = 64;
constexpr int kCardTop = 72;
constexpr int kCardStride = 40;
constexpr int kCardWidth = 256;
constexpr int kCardHeight = 32;
constexpr int kNameRight = 170;
constexpr int kControlsTop = 2;
constexpr int kScreenWidth = 320;
constexpr int kGenericElementId = 255;
constexpr int kSelectedBlend = 8;
constexpr int kDimTextClut = 3;
constexpr unsigned kDecimalRadix = 10;
constexpr unsigned kPercentScale = 100;
constexpr unsigned kFourDigitDivisor = 1000;
constexpr int kLastSlot = 99;
constexpr unsigned kMaximumStat = 999;
constexpr unsigned kMaximumSaveCount = 9999;
constexpr unsigned kMaximumClearCount = 99;
constexpr std::uint64_t kClockRadix = 60;
constexpr std::uint64_t kMaximumSeconds = 101 * kClockRadix * kClockRadix - 1;
constexpr unsigned kGlyphUppercase = 10;
constexpr unsigned kGlyphLowercase = 36;
// Original font-table symbols, tools/etc/vsString.py: table[0xB0..0xB5].
// These belong to the file-menu font atlas, not MAINMENU's button texture page.
constexpr unsigned kCircleGlyph = 0xB0;
constexpr unsigned kCrossGlyph = 0xB1;
constexpr unsigned kSquareGlyph = 0xAF;
constexpr unsigned kLeftGlyph = 0xB2;
constexpr unsigned kRightGlyph = 0xB3;
constexpr unsigned kUpGlyph = 0xB4;
constexpr unsigned kDownGlyph = 0xB5;

struct Point {
  int x;
  int y;
};

struct Extent {
  std::int16_t width;
  std::int16_t height;
};

using SpriteAsset = VS::Menu::Files::FileSprite;
constexpr SpriteAsset kCursorSprite{
    .area = {0, 0, 16, 16},
    .u = 32,
    .v = 48,
    .palette = 28,
};

Point AtRow(Point position, int top) { return {position.x, position.y + top}; }

std::expected<Content::NativeText, std::string> RoomName(
    const Content::DataStore& store, const Location& location) {
  if (location.scene > kLastScene) {
    return std::unexpected("save summary: unsupported map scene");
  }
  const auto catalog = Content::LoadAreaMaps(store);
  if (!catalog) {
    return std::unexpected(std::format("save summary: {}", catalog.error()));
  }
  const Content::AreaMap* const area = (*catalog)->FindScene(location.scene);
  if (area == nullptr) {
    return std::unexpected("save summary: scene absent from area maps");
  }
  // MENU5/4D8.c names the room whose zone and map number match the save's.
  const Content::AreaMapRoom* match = nullptr;
  for (const Content::AreaMapRoom& room : area->rooms) {
    if (room.zone != location.zone || room.slot != location.room) continue;
    if (match != nullptr) {
      return std::unexpected("save summary: ambiguous area map room");
    }
    match = &room;
  }
  if (match == nullptr) {
    return std::unexpected("save summary: room absent from area map");
  }
  if (!match->name) {
    return std::unexpected("save summary: area map room has no name");
  }
  const auto id = std::format("save summary: {} room name", area->id);
  auto name = Content::ParseNativeText(*match->name, id);
  if (!name) return std::unexpected(name.error());
  if (auto valid = Content::ValidateVariableLabel(*name, id); !valid) {
    return std::unexpected(valid.error());
  }
  return name;
}
int SavePointArtwork(const Content::RoomNavigation& navigation) {
  int artwork = -1;
  // F00547 Field_CurrentSavePointId, BATTLE/146C.c:15530: kind16 activation is
  // the original saveLocations/artwork ID. F02756/F03623 subtract one; chest
  // IDs and arbitrary rooms have no image.
  for (const Content::RoomFloorTrigger& trigger : navigation.floor_triggers) {
    if (trigger.kind != Content::RoomFloorTriggerKind::kSavePoint) continue;
    const std::uint32_t id = trigger.save_point_id;
    if (id == 0 || id > kArtworkCount) continue;
    const int candidate = static_cast<int>(id) - 1;
    if (artwork != -1 && artwork != candidate) return -1;
    artwork = candidate;
  }
  return artwork;
}

std::expected<int, std::string> LocationArtwork(const Content::DataStore& store,
                                                const Location& location) {
  const auto room_id =
      Content::ZoneSlotRoomId(store, location.zone, location.room);
  if (!room_id) {
    return std::unexpected(std::format("save summary: {}", room_id.error()));
  }
  auto reader = Content::RoomRecordsReader::Open(store);
  if (!reader) {
    return std::unexpected(std::format("save summary: {}", reader.error()));
  }
  const auto records = reader->Load(*room_id);
  if (!records) {
    return std::unexpected(std::format("save summary: {}", records.error()));
  }
  return SavePointArtwork(records->navigation);
}

class Frontend {
 public:
  explicit Frontend(bool title, FileState* state = nullptr)
      : title_(title), state_(state) {}

  int Glyph(unsigned glyph, Point position, int clut = 0) const {
    return VS::Menu::Files::DrawLiveGlyph(glyph, position.x, position.y, clut);
  }

  void Sprite(Point position, SpriteAsset asset) const {
    asset.area.x = static_cast<std::int16_t>(position.x);
    asset.area.y = static_cast<std::int16_t>(position.y);
    VS::Menu::Files::DrawLiveSprite(asset);
  }

  void Label(Point position, FileLabel label) const {
    const int xy = VS::Render::PackScreenWord(position.x, position.y);
    VS::Menu::Files::DrawLiveSummaryLabel(xy, label);
  }

  void HpMp(Point position, FileStat stat, int current, int maximum) const {
    const unsigned limit =
        std::clamp(maximum, 0, static_cast<int>(kMaximumStat));
    const unsigned value = std::clamp(current, 0, static_cast<int>(limit));
    const int xy = VS::Render::PackScreenWord(position.x, position.y);
    VS::Menu::Files::DrawLiveHpMpSummary(xy, stat, value, limit);
  }

  void Panel(Point position, Extent size, bool selected,
             bool breadcrumb = false) const {
    VS::Menu::Files::Element element{};
    element.state =
        static_cast<std::uint8_t>(VS::Menu::Files::ElementState::kStatic);
    // 255 takes the generic-background path, without manufacturing
    // VS::Save::CardFileInfoRecord data or file headers.
    element.slot_id = static_cast<std::uint8_t>(kGenericElementId);
    element.x = static_cast<std::int16_t>(position.x);
    element.y = static_cast<std::int16_t>(position.y);
    element.w = size.width;
    element.h = size.height;
    element.selected = selected ? 1 : 0;
    element.inner_blend =
        static_cast<std::uint8_t>(breadcrumb ? kSelectedBlend : 0);
    if (title_) {
      VS::Menu::Files::DrawLiveTitleElement(element);
    } else if (state_ != nullptr) {
      VS::Menu::Files::DrawLiveElement(element, *state_);
    } else {
      VS::Menu::Files::DrawLiveElement(element);
    }
  }

  void Text(std::span<const Content::TextToken> text, Point position,
            int clut = 0, int right = kScreenWidth) const {
    VS::Menu::Files::DrawLiveLabel(text, position.x, position.y, clut, right);
  }

  void Ascii(std::string_view text, Point position, int clut = 0) const {
    for (const unsigned char character : text) {
      unsigned glyph = VS::Core::TextCode::kSpace;
      if (character >= 'A' && character <= 'Z') {
        glyph = character - 'A' + kGlyphUppercase;
      } else if (character >= 'a' && character <= 'z') {
        glyph = character - 'a' + kGlyphLowercase;
      } else if (character >= '0' && character <= '9') {
        glyph = character - '0';
      } else if (character == '.' || character == '-' || character == '+' ||
                 character == '/') {
        const auto mark = Content::VariableFontCell(
            std::string(1, static_cast<char>(character)));
        if (!mark) throw std::logic_error("Missing file legend punctuation");
        glyph = *mark;
      }
      position.x = Glyph(glyph, position, clut);
    }
  }

 private:
  bool title_;
  FileState* state_;
};

void Integer(Point position, unsigned value, unsigned divisor) {
  VS::Menu::Files::DrawLiveInteger(
      VS::Render::PackScreenWord(position.x, position.y), value, divisor);
}

unsigned MapPercent(const VS::State::RoomVisitFlags& visits) {
  return FileMapCompletion(visits, VS::Field::LiveCountableRooms());
}

void Artwork(const Frontend& frontend, int artwork, int y, bool selected) {
  frontend.Sprite({0, y}, VS::Menu::Files::Thumbnail(
                              artwork, {0, 0, kCardLeft, kCardHeight},
                              selected ? kSelectedBlend : 0));
}

void Stats(const Frontend& frontend, const Snapshot& state, int top) {
  constexpr Point kMap{172, 4}, kMapColon{189, 4}, kMapDigits{192, 4};
  constexpr Point kPercent{202, 3}, kHundredPercent{207, 3};
  constexpr Point kSave{217, 4}, kSaveColon{239, 4}, kSaveDigits{242, 4};
  constexpr Point kClear{267, 4}, kClearColon{293, 4}, kClearDigits{296, 4};
  constexpr Point kHp{88, 17}, kMp{158, 17}, kClearIcon{69, 17};
  constexpr Point kTime{240, 17}, kHours{268, 17}, kHundredHours{263, 17};
  constexpr Point kHourColon{279, 17}, kMinuteColon{293, 17};
  constexpr Point kMinutes{282, 17}, kSeconds{296, 17};
  constexpr SpriteAsset kClearSprite{
      .area = {0, 0, 16, 16}, .u = 240, .v = 16, .palette = 29};

  const unsigned percent = MapPercent(state.visits);
  frontend.Label(AtRow(kMap, top), FileLabel::kMap);
  frontend.Label(AtRow(kMapColon, top), FileLabel::kColon);
  Integer(AtRow(kMapDigits, top), percent,
          percent == kPercentScale ? kPercentScale : kDecimalRadix);
  frontend.Label(
      AtRow(percent == kPercentScale ? kHundredPercent : kPercent, top),
      FileLabel::kPercent);
  frontend.Label(AtRow(kSave, top), FileLabel::kSave);
  frontend.Label(AtRow(kSaveColon, top), FileLabel::kColon);
  Integer(AtRow(kSaveDigits, top),
          std::min<unsigned>(state.settings.cumulative_save_count,
                             kMaximumSaveCount),
          kFourDigitDivisor);
  frontend.Label(AtRow(kClear, top), FileLabel::kClear);
  frontend.Label(AtRow(kClearColon, top), FileLabel::kColon);
  // TITLE 22C.c:700 uses the current clear count, not the fastest-run record.
  const unsigned clears = state.script_flags[0];
  Integer(AtRow(kClearDigits, top), std::min(clears, kMaximumClearCount),
          kDecimalRadix);
  if (clears != 0) {
    frontend.Sprite(AtRow(kClearIcon, top), kClearSprite);
  }
  frontend.HpMp(AtRow(kHp, top), FileStat::kHp, state.ashley.current_hp,
                state.ashley.max_hp);
  frontend.HpMp(AtRow(kMp, top), FileStat::kMp, state.ashley.current_mp,
                state.ashley.max_mp);
  const auto seconds =
      std::min(state.play_ticks / kClockRadix, kMaximumSeconds);
  const unsigned hours =
      static_cast<unsigned>(seconds / (kClockRadix * kClockRadix));
  frontend.Label(AtRow(kTime, top), FileLabel::kTime);
  Integer(AtRow(hours == kPercentScale ? kHundredHours : kHours, top), hours,
          hours == kPercentScale ? kPercentScale : kDecimalRadix);
  frontend.Label(AtRow(kHourColon, top), FileLabel::kColon);
  Integer(AtRow(kMinutes, top),
          static_cast<unsigned>(seconds / kClockRadix % kClockRadix),
          kDecimalRadix);
  frontend.Label(AtRow(kMinuteColon, top), FileLabel::kColon);
  Integer(AtRow(kSeconds, top), static_cast<unsigned>(seconds % kClockRadix),
          kDecimalRadix);
}

void Card(const Frontend& frontend, const NativeFileScreen& screen,
          std::size_t row) {
  constexpr Point kEmptyText{70, 10}, kInvalidText{94, 10};
  constexpr Point kUnavailableText{82, 10}, kRoomName{70, 4};
  constexpr Point kRecovered{4, 20}, kCursor{20, -8};
  constexpr int kNewArtwork = -1;
  constexpr int kEmptyArtwork = -5;
  constexpr int kInvalidArtwork = -3;
  constexpr int kNumberX = 42, kHundredNumberX = 37;
  constexpr int kNumberDigitsX = 55, kHundredDigitsX = 50;
  const auto& file = screen.files[row];
  const int y = kCardTop + static_cast<int>(row) * kCardStride;
  const bool selected = static_cast<int>(row) == screen.selected_row;
  frontend.Panel({kCardLeft, y}, {kCardWidth, kCardHeight}, selected);
  if (file.status == FileStatus::kEmpty) {
    Artwork(frontend, screen.save ? kNewArtwork : kEmptyArtwork, y, selected);
    const auto& messages = screen.title ? *VS::Title::fileMessages
                                        : *VS::Menu::Files::dataMessages;
    frontend.Text(messages
                      .at(screen.save ? mcman_text::index::kNew
                                      : mcman_text::index::kEmpty)
                      .text,
                  AtRow(kEmptyText, y), screen.save ? 0 : kDimTextClut);
  } else if (file.status == FileStatus::kInvalid) {
    Artwork(frontend, kInvalidArtwork, y, selected);
    frontend.Ascii("Invalid save data", AtRow(kInvalidText, y));
  } else if (!file.document || row >= screen.summaries.size() ||
             screen.summaries[row].room_name.empty()) {
    frontend.Ascii("Summary unavailable", AtRow(kUnavailableText, y));
  } else {
    const auto& summary = screen.summaries[row];
    if (summary.location_artwork >= 0 &&
        summary.location_artwork < static_cast<int>(kArtworkCount)) {
      Artwork(frontend, summary.location_artwork, y, selected);
    }
    frontend.Text(summary.room_name, AtRow(kRoomName, y), 0, kNameRight);
    Stats(frontend, file.document->state, y);
    if (file.status == FileStatus::kRecovered) {
      frontend.Ascii("Recovered", AtRow(kRecovered, y));
    }
  }
  const unsigned number =
      static_cast<unsigned>(std::clamp(file.slot, 0, kLastSlot)) + 1;
  frontend.Label({number == kPercentScale ? kHundredNumberX : kNumberX, y},
                 FileLabel::kNumber);
  Integer({number == kPercentScale ? kHundredDigitsX : kNumberDigitsX, y},
          number, number == kPercentScale ? kPercentScale : kDecimalRadix);
  if (selected) {
    frontend.Sprite(AtRow(kCursor, y), kCursorSprite);
  }
}

void BoundControls(const Frontend& frontend, bool card_available) {
  using enum Input::Action;
  const auto legend = [card_available](bool compact) {
    const auto key = [compact](Input::Action action) {
      return compact ? Input::CompactPrompt(action)
                     : std::string(Input::PromptName(action));
    };
    auto text = std::format("{}/{} Select   {} Confirm   {} Back", key(kUp),
                            key(kDown), key(kCircle), key(kCross));
    if (card_available) text += std::format("   {} Card", key(kSquare));
    return text;
  };
  constexpr Point kOrigin{8, kControlsTop};
  constexpr std::size_t kMaxLetters = 50;
  const auto text = legend(false);
  frontend.Ascii(text.size() > kMaxLetters ? legend(true) : text, kOrigin);
}

void Controls(const Frontend& frontend, bool card_available) {
  if (Input::DevicePromptsEnabled()) {
    BoundControls(frontend, card_available);
    return;
  }
  constexpr Point kUp{16, kControlsTop}, kDown{28, kControlsTop};
  constexpr Point kSelect{42, kControlsTop}, kConfirm{114, kControlsTop};
  constexpr Point kCircle{100, kControlsTop}, kCross{188, kControlsTop};
  constexpr Point kBack{202, kControlsTop};
  frontend.Glyph(kUpGlyph, kUp);
  frontend.Glyph(kDownGlyph, kDown);
  frontend.Ascii("Select", kSelect);
  frontend.Glyph(kCircleGlyph, kCircle);
  frontend.Ascii("Confirm", kConfirm);
  frontend.Glyph(kCrossGlyph, kCross);
  frontend.Ascii("Back", kBack);
  if (card_available) {
    constexpr Point kSquare{232, kControlsTop}, kCard{246, kControlsTop};
    frontend.Glyph(kSquareGlyph, kSquare);
    frontend.Ascii("Card", kCard);
  }
}

void DrawCardCopy(const Frontend& frontend, const Menu::Files::CardCopy& copy) {
  using Menu::Files::CardCopyStep;
  constexpr int kWidth = 140, kLeft = kScreenWidth - kWidth;
  constexpr int kTop = 34, kPitch = 16, kInset = 6, kHeight = 12;
  constexpr int kArrowOffset = 14, kFarArrow = 26, kPromptRow = 3;
  constexpr Point kFooter{8, 190};
  const bool choosing = copy.step == CardCopyStep::kChoose;
  const bool notice = copy.step == CardCopyStep::kNotice;
  const auto line = [&](int row, std::string_view label, bool selected) {
    const int top = kTop + row * kPitch;
    frontend.Panel({kLeft, top}, {kWidth, kHeight}, selected, row == 0);
    frontend.Ascii(label, {kLeft + kInset, top});
  };
  line(0,
       std::format("{} SLOT {:02}", copy.importing ? "IMPORT TO" : "EXPORT",
                   copy.slot),
       false);
  line(1, copy.srm ? "transfer.srm" : "transfer.mcd", choosing);
  line(2, std::format("Card file   {}", copy.file), choosing);
  if (choosing) {
    frontend.Glyph(kLeftGlyph, {kLeft - kFarArrow, kTop + kPitch});
    frontend.Glyph(kRightGlyph, {kLeft - kArrowOffset, kTop + kPitch});
    frontend.Glyph(kUpGlyph, {kLeft - kFarArrow, kTop + 2 * kPitch});
    frontend.Glyph(kDownGlyph, {kLeft - kArrowOffset, kTop + 2 * kPitch});
  } else if (notice) {
    line(kPromptRow, copy.notice, true);
  } else {
    constexpr int kChoiceWidth = 56, kChoiceX = kScreenWidth - kChoiceWidth;
    constexpr int kCursorRise = 4;
    line(kPromptRow, "Confirm copy", false);
    for (int index = 0; index < 2; ++index) {
      const int top = kTop + (kPromptRow + 1 + index) * kPitch;
      const bool selected = copy.affirmative == (index == 1);
      frontend.Panel({kChoiceX, top}, {kChoiceWidth, kHeight}, selected);
      frontend.Ascii(index == 0 ? "NO" : "YES", {kChoiceX + kInset, top});
      if (selected) {
        frontend.Sprite({kChoiceX - kArrowOffset, top - kCursorRise},
                        kCursorSprite);
      }
    }
  }
  Controls(frontend, false);
  frontend.Ascii(choosing ? "Use empty destinations only"
                 : notice ? "Return to local saves"
                          : "Copy the selected save",
                 kFooter);
}

void Confirmation(const Frontend& frontend, bool affirmative) {
  constexpr int kTop = 18, kStride = 20, kCursorYOffset = -8;
  constexpr Extent kChoiceSize{126, 16};
  // F02759 _promptConfirm, MENU7/260.c:2092; F03629, TITLE/22C.c:2330.
  // Retain the original vertically stacked choices and large selection arrow.
  for (int row = 0; row < 2; ++row) {
    const bool selected = affirmative == (row == 0);
    const int y = kTop + row * kStride;
    frontend.Panel({0, y}, kChoiceSize, selected);
    if (selected) {
      frontend.Sprite({0, y + kCursorYOffset}, kCursorSprite);
    }
  }
}
}  // namespace

unsigned FileMapCompletion(const VS::State::RoomVisitFlags& visits,
                           const Content::CountableRooms& countable) {
  // F00630 vs_battle_getMapCompletion, BATTLE/146C.c:17367. Mirror the
  // special room bit in a local value, not the live or saved visit flags.
  constexpr unsigned kMirrorWord = 1;
  constexpr unsigned kSourceRoom = 0x800000;
  constexpr unsigned kMirroredRoom = 0x400000;
  const std::span<const std::int32_t> words{visits.room_flags};
  Content::FieldLocationBits flags{};
  for (std::size_t index = 0; index < flags.size(); ++index) {
    flags.at(index) = static_cast<unsigned>(words[index]);
    if (index == kMirrorWord && (flags.at(index) & kSourceRoom)) {
      flags.at(index) |= kMirroredRoom;
    }
  }
  return countable.Percent(countable.CountVisited(flags));
}

std::expected<NativeFileSummary, std::string> DescribeNativeFile(
    const Document& document, const Content::RoomNavigation* navigation) {
  if (document.new_game_entry) {
    NativeFileSummary summary;
    constexpr std::string_view kClearName = "CLEAR GAME";
    auto name = Content::ParseNativeText(kClearName, "clear game");
    if (!name) return std::unexpected(name.error());
    summary.room_name = std::move(*name);
    // F03601 sets saveLocation=0x30, outside the ordinary save-point artwork.
    summary.location_artwork = -1;
    return summary;
  }
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) {
    return std::unexpected("save summary: extracted content is not open");
  }
  const auto name = RoomName(*store, document.state.location);
  if (!name) return std::unexpected(name.error());
  if (navigation) {
    return NativeFileSummary{*name, SavePointArtwork(*navigation)};
  }
  const auto artwork = LocationArtwork(*store, document.state.location);
  if (!artwork) return std::unexpected(artwork.error());
  return NativeFileSummary{*name, *artwork};
}

namespace {
void DrawNativeFileScreenImpl(const NativeFileScreen& screen,
                              VS::Menu::Files::State* state,
                              NativeFileTextResources* text) {
  constexpr Point kOperationHeader{180, 34}, kLocalHeader{180, 50};
  constexpr Point kOperationText{186, 34}, kLocalText{186, 50};
  constexpr Extent kHeaderSize{140, 12};
  const auto* messages =
      screen.title ? VS::Title::fileMessages : VS::Menu::Files::dataMessages;
  if (!messages || VS::Save::MemoryCard::LiveSaveScreenAssets() == nullptr) {
    return;
  }
  const Frontend frontend(screen.title, state);
  if (screen.copy) {
    DrawCardCopy(frontend, *screen.copy);
    return;
  }
  // F02756/F03623 _drawFileMenuElement: original gradient, 64x32 artwork,
  // NO.xx, label/digit sprites and HP/MP bars; no PS1 card-summary backend.
  frontend.Panel(kOperationHeader, kHeaderSize, false, true);
  frontend.Text(messages
                    ->at(screen.save ? mcman_text::index::kSave
                                     : mcman_text::index::kLoad)
                    .text,
                kOperationText);
  frontend.Panel(kLocalHeader, kHeaderSize, false, true);
  frontend.Ascii("LOCAL SAVES", kLocalText);
  const auto count =
      std::min(screen.files.size(), static_cast<std::size_t>(kVisibleRows));
  for (std::size_t row = 0; row < count; ++row) Card(frontend, screen, row);
  // The third card covers y=181..183 of the frame's earlier caution bitmap.
  constexpr SpriteAsset kCaution{
      .area = {0, 0, 33, 7}, .u = 64, .v = 145, .palette = 13};
  constexpr Point kCautionPosition{10, 181};
  frontend.Sprite(kCautionPosition, kCaution);
  Controls(frontend, screen.card_available);
  if (screen.confirmation) Confirmation(frontend, screen.affirmative);
  if (text != nullptr) {
    DrawNativeFileText(*text, screen.confirmation);
  } else {
    DrawNativeFileText(screen.confirmation);
  }
}
}  // namespace

void DrawNativeFileScreen(const NativeFileScreen& screen) {
  DrawNativeFileScreenImpl(screen, nullptr, nullptr);
}

void DrawNativeFileScreen(const NativeFileScreen& screen,
                          VS::Menu::Files::State& state) {
  DrawNativeFileScreenImpl(screen, &state, nullptr);
}

void DrawNativeFileScreen(const NativeFileScreen& screen,
                          NativeFileTextResources& text) {
  DrawNativeFileScreenImpl(screen, nullptr, &text);
}

void DrawNativeFileScreen(const NativeFileScreen& screen,
                          VS::Menu::Files::State& state,
                          NativeFileTextResources& text) {
  DrawNativeFileScreenImpl(screen, &state, &text);
}

}  // namespace VS::Game::Save
