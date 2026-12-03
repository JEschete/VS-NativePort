#include "Save/NativeFilePresentation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Battle/Feedback.hpp"
#include "Content/DataStore.hpp"
#include "Content/StringTables.hpp"
#include "Core/Text/TextCode.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/Mpd.hpp"
#include "Field/RoomLoading.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Render/UiPackets.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Save/MenuAssetsLive.hpp"
#include "Save/NativeFileText.hpp"
#include "Title/SaveFiles.hpp"

using VS::Legacy::getTPage;

namespace mcman_text = VS::Content::text::mcman_bin;

namespace VS::Game::Save {
namespace {
using Bytes = std::span<const std::uint8_t>;
using FileLabel = VS::Menu::Files::Label;
using FileStat = VS::Menu::Files::Stat;
using FileState = VS::Menu::Files::State;
constexpr std::size_t kMaximumContentBytes = 4ull * 1024 * 1024;
constexpr std::size_t kRoomSectionCount = 24;
constexpr std::size_t kFloorTriggerSection = 8;
constexpr unsigned kSavePointKind = 16;
constexpr unsigned kArtworkCount = 48;
constexpr unsigned kLastScene = 31;
constexpr int kVisibleRows = 3;
constexpr int kCardLeft = 64;
constexpr int kCardTop = 72;
constexpr int kCardStride = 40;
constexpr int kCardWidth = 256;
constexpr int kCardHeight = 32;
constexpr int kGlyphExtent = 12;
constexpr int kNameRight = 170;
constexpr int kControlsTop = 2;
constexpr int kScreenWidth = 320;
constexpr int kGenericElementId = 255;
constexpr int kSelectedBlend = 8;
constexpr int kDimTextClut = 3;
constexpr unsigned kNegativeSpacingFloor = 0xF0;
constexpr int kByteValues = 256;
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

struct SpriteAsset {
  int uv_clut;
  int size;
  int page;
};

using EncodedRoomName = decltype(NativeFileSummary::room_name);
constexpr int kCursorUv = VS::Render::PackUvClutWord(32, 48, 896, 223);
constexpr int kCursorSize = VS::Render::PackScreenWord(16, 16);
constexpr int kCursorPage = getTPage(0, 0, 768, 0);
constexpr SpriteAsset kCursorSprite{kCursorUv, kCursorSize, kCursorPage};
constexpr Point kPalettePosition{768, 227};
constexpr int kPaletteSize = VS::Render::PackScreenWord(256, 1);
constexpr std::size_t kPaletteColors = 256;
constexpr int kArtworkSize = VS::Render::PackScreenWord(64, 32);

Point AtRow(Point position, int top) { return {position.x, position.y + top}; }

std::expected<std::vector<std::uint8_t>, std::string> ReadAsset(
    const Content::DataStore& store, std::string_view path) {
  const auto* entry = store.Find(path);
  if (entry == nullptr) {
    return std::unexpected(std::format("save summary: missing {}", path));
  }
  if (entry->form != "raw" || entry->size > kMaximumContentBytes) {
    return std::unexpected(std::format("save summary: unsupported {}", path));
  }
  return store.ReadAll(*entry);
}

template <typename T>
std::expected<T, std::string> Record(Bytes bytes, std::size_t offset = 0) {
  if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) {
    return std::unexpected("save summary: truncated content record");
  }
  T value{};
  std::memcpy(&value, bytes.data() + offset, sizeof(value));
  return value;
}

std::expected<Bytes, std::string> Slice(Bytes bytes, std::size_t offset,
                                        std::size_t size) {
  if (offset > bytes.size() || size > bytes.size() - offset) {
    return std::unexpected("save summary: content section exceeds file");
  }
  return bytes.subspan(offset, size);
}

bool IsRoomName(std::span<const char> name) {
  bool visible = false;
  for (std::size_t index = 0; index < name.size(); ++index) {
    const auto glyph = static_cast<unsigned char>(name[index]);
    if (glyph == VS::Core::TextCode::kTerminator) return visible;
    if (glyph == VS::Core::TextCode::kSpacing ||
        glyph == VS::Core::TextCode::kChunkSize ||
        glyph == VS::Core::TextCode::kFontTable) {
      if (++index == name.size()) return false;
    } else if (glyph >= VS::Core::TextCode::kNonPrinting) {
      return false;
    } else if (glyph != VS::Core::TextCode::kSpace) {
      visible = true;
    }
  }
  return false;
}

std::expected<EncodedRoomName, std::string> RoomName(
    const Content::DataStore& store, const Location& location) {
  if (location.scene > kLastScene) {
    return std::unexpected("save summary: unsupported map scene");
  }
  const auto path = location.scene == 0
                        ? std::string("SMALL/DUMMY.ARM")
                        : std::format("SMALL/SCEN{:03}.ARM", location.scene);
  auto bytes = ReadAsset(store, path);
  if (!bytes) return std::unexpected(bytes.error());
  const auto count = Record<std::uint32_t>(*bytes);
  if (!count) return std::unexpected(count.error());

  // F00774 vs_battle_initSceneAndGetRoomNames, BATTLE/2EA3C.s:2085-2103;
  // MENU5/4D8.c consumes the resulting ARM names by matching zone/map records.
  std::size_t names_offset = 0;
  try {
    names_offset = VS::Field::ResolveSceneRoomData(
        std::as_writable_bytes(std::span(bytes->data(), bytes->size())));
  } catch (const std::runtime_error& error) {
    return std::unexpected(
        std::format("save summary: {}: {}", path, error.what()));
  }
  const auto table =
      Slice(*bytes, names_offset,
            static_cast<std::size_t>(*count) * sizeof(VS::Field::MapRoomName));
  if (!table) return std::unexpected(table.error());
  EncodedRoomName name{};
  bool found = false;
  for (std::uint32_t index = 0; index < *count; ++index) {
    const auto room = Record<VS::Field::MapRoomRecord>(
        *bytes, sizeof(*count) + index * sizeof(VS::Field::MapRoomRecord));
    if (!room) return std::unexpected(room.error());
    if (room->zone_id != location.zone ||
        room->map_id != static_cast<int>(location.room) + 1) {
      continue;
    }
    if (found) return std::unexpected("save summary: ambiguous ARM room");
    const auto entry = Record<VS::Field::MapRoomName>(
        *table, index * sizeof(VS::Field::MapRoomName));
    if (!entry) return std::unexpected(entry.error());
    std::copy_n(entry->name.begin(), name.size(), name.begin());
    found = true;
  }
  if (!found) return std::unexpected("save summary: room absent from ARM");
  if (!IsRoomName(name)) {
    return std::unexpected("save summary: invalid encoded ARM room name");
  }
  return name;
}

std::expected<std::vector<std::uint8_t>, std::string> RoomAsset(
    const Content::DataStore& store, const Location& location) {
  const auto zone =
      ReadAsset(store, std::format("MAP/ZONE{:03}.ZND", location.zone));
  if (!zone) return std::unexpected(zone.error());
  const auto zone_header = Record<VS::Field::ZoneFileHeader>(*zone);
  if (!zone_header) return std::unexpected(zone_header.error());
  if (zone_header->room_files_offset < 0 || zone_header->room_files_size < 0) {
    return std::unexpected("save summary: invalid zone room table");
  }
  const auto rooms = Slice(*zone, zone_header->room_files_offset,
                           zone_header->room_files_size);
  if (!rooms) return std::unexpected(rooms.error());
  using DiscFile = std::array<std::uint32_t, 2>;
  if (rooms->size() % sizeof(DiscFile) != 0) {
    return std::unexpected("save summary: invalid zone room stride");
  }
  const auto file = Record<DiscFile>(*rooms, location.room * sizeof(DiscFile));
  if (!file) return std::unexpected(file.error());
  const auto* entry = store.FindBySector((*file)[0]);
  if (entry == nullptr || entry->lba != (*file)[0] ||
      !entry->path.ends_with(".MPD")) {
    return std::unexpected("save summary: room does not identify an MPD");
  }
  const auto allocation = static_cast<std::uint64_t>(entry->SectorCount()) *
                          Content::DataStore::kDataSectorBytes;
  if ((*file)[1] == 0 ||
      ((*file)[1] != entry->size && (*file)[1] != allocation)) {
    return std::unexpected("save summary: invalid MPD request size");
  }
  return ReadAsset(store, entry->path);
}

std::expected<int, std::string> LocationArtwork(const Content::DataStore& store,
                                                const Location& location) {
  const auto mpd = RoomAsset(store, location);
  if (!mpd) return std::unexpected(mpd.error());
  const auto header = Record<VS::Field::MpdHeader>(*mpd);
  if (!header) return std::unexpected(header.error());
  if (header->room_section_offset < 0) {
    return std::unexpected("save summary: invalid MPD room section");
  }
  using Lengths = std::array<std::uint32_t, kRoomSectionCount>;
  const auto lengths = Record<Lengths>(*mpd, header->room_section_offset);
  if (!lengths) return std::unexpected(lengths.error());
  std::size_t cursor =
      static_cast<std::size_t>(header->room_section_offset) + sizeof(Lengths);
  Bytes triggers;
  for (std::size_t section = 0; section < lengths->size(); ++section) {
    const auto data = Slice(*mpd, cursor, (*lengths)[section]);
    if (!data) return std::unexpected(data.error());
    if (section == kFloorTriggerSection) triggers = *data;
    cursor += data->size();
  }
  if (triggers.size() % sizeof(VS::Field::MpdFloorTrigger) != 0) {
    return std::unexpected("save summary: invalid floor-trigger stride");
  }
  int artwork = -1;
  // F00547 Field_CurrentSavePointId, BATTLE/146C.c:15530: kind16 activation is
  // the original saveLocations/artwork ID. F02756/F03623 subtract one; chest
  // IDs and arbitrary rooms have no image.
  for (std::size_t offset = 0; offset < triggers.size();
       offset += sizeof(VS::Field::MpdFloorTrigger)) {
    const auto trigger = Record<VS::Field::MpdFloorTrigger>(triggers, offset);
    if (!trigger) return std::unexpected(trigger.error());
    if (trigger->kind != kSavePointKind) continue;
    const auto id = static_cast<unsigned char>(trigger->activation);
    if (id == 0 || id > kArtworkCount) continue;
    const int candidate = id - 1;
    if (artwork != -1 && artwork != candidate) return -1;
    artwork = candidate;
  }
  return artwork;
}

class Frontend {
 public:
  explicit Frontend(bool title, FileState* state = nullptr)
      : title_(title), state_(state) {}

  int Glyph(unsigned glyph, Point position, int clut = 0) const {
    // TITLE.PRG's file-screen drawing is the MENU7.PRG code over the same
    // VRAM, so both screens draw through the one binding.
    return VS::Menu::Files::DrawLiveGlyph(glyph, position.x, position.y, clut);
  }

  void Sprite(Point position, SpriteAsset asset) const {
    const int xy = VS::Render::PackScreenWord(position.x, position.y);
    VS::Render::DrawLiveImmediateSprite(xy, asset.uv_clut, asset.size,
                                        asset.page);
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
    element.text[0] = static_cast<std::uint8_t>(kGenericElementId);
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

  void Encoded(std::span<const char> text, Point position, int clut = 0,
               int right = kScreenWidth) const {
    for (std::size_t index = 0; index < text.size(); ++index) {
      const auto glyph = static_cast<unsigned char>(text[index]);
      if (glyph == VS::Core::TextCode::kTerminator ||
          glyph == VS::Core::TextCode::kPrintString) {
        return;
      }
      if (glyph == VS::Core::TextCode::kSpacing) {
        if (++index == text.size()) return;
        const auto spacing = static_cast<unsigned char>(text[index]);
        position.x += spacing >= kNegativeSpacingFloor
                          ? static_cast<int>(spacing) - kByteValues
                          : spacing;
      } else if (glyph == VS::Core::TextCode::kChunkSize ||
                 glyph == VS::Core::TextCode::kFontTable) {
        if (++index == text.size()) return;
      } else if (glyph < VS::Core::TextCode::kNonPrinting) {
        if (position.x + kGlyphExtent > right) return;
        position.x = Glyph(glyph, position, clut);
      } else {
        return;
      }
    }
  }

  void Ascii(std::string_view text, Point position, int clut = 0) const {
    for (const unsigned char character : text) {
      unsigned glyph = VS::Core::TextCode::kSpace;
      if (character >= 'A' && character <= 'Z') {
        glyph = character - 'A' + kGlyphUppercase;
      } else if (character >= 'a' && character <= 'z') {
        glyph = character - 'a' + kGlyphLowercase;
      }
      position.x = Glyph(glyph, position, clut);
    }
  }

 private:
  bool title_;
  FileState* state_;
};

// The save-screen text table's message of `entry` (#62: the loaded
// save-screen assets, StringTables.hpp mcman_bin::index).
std::span<const char> OriginalText(std::size_t entry) {
  const VS::Content::SaveScreenAssets* const assets =
      VS::Save::MemoryCard::LiveSaveScreenAssets();
  if (assets == nullptr || entry >= VS::Content::kSaveScreenTableEntries) {
    return {};
  }
  const auto& table = assets->text;
  const std::size_t offset = table[entry];
  if (offset >= std::size(table)) return {};
  return {reinterpret_cast<const char*>(table.data() + offset),
          (std::size(table) - offset) * sizeof(table[0])};
}

void Integer(Point position, unsigned value, unsigned divisor) {
  VS::Menu::Files::DrawLiveInteger(
      VS::Render::PackScreenWord(position.x, position.y), value, divisor);
}

unsigned MapPercent(const VS::State::RoomVisitFlags& visits) {
  return FileMapCompletion(visits, VS::Field::LiveCountableRooms());
}

void Artwork(const Frontend& frontend, int artwork, int y, bool selected) {
  constexpr int kFirstPaletteImages = 32;
  constexpr int kDimmingShift = 19;
  constexpr int kImageRowShift = 13;
  constexpr int kPlaceholderPage = 0x9C;
  constexpr int kImagePage = 0x90;
  constexpr int kImageColumnBit = 8;
  constexpr int kImageRowMask = 7;
  constexpr int kImageBankMask = 0x30;
  constexpr int kBankStride = 4;
  constexpr int kTextureBase = 832;
  constexpr int kVramXMask = 0x3FF;
  constexpr int kPageShift = 6;
  constexpr int kPlaceholderUv = VS::Render::PackUvClutWord(64, 0, 768, 227);
  constexpr int kImageUv = VS::Render::PackUvClutWord(0, 0, 768, 227);
  const int palette_xy =
      VS::Render::PackScreenWord(kPalettePosition.x, kPalettePosition.y);
  std::array<std::uint16_t, kPaletteColors> previous{};
  VS::Render::ReadLiveImageRectangle(palette_xy, previous.data(), kPaletteSize);
  const unsigned palette =
      artwork >= 0 && artwork < kFirstPaletteImages ? 0 : 1;
  VS::Render::UploadLiveImageRectangle(
      palette_xy,
      VS::Save::MemoryCard::LiveSaveScreenAssets()
          ->location_palettes[palette]
          .data(),
      kPaletteSize);
  const int dimming = (selected ? 0 : kSelectedBlend) << kDimmingShift;
  if (artwork < 0) {
    frontend.Sprite({0, y}, {(~artwork << kImageRowShift) | kPlaceholderUv,
                             kArtworkSize, dimming | kPlaceholderPage});
  } else {
    const int uv = ((artwork & kImageColumnBit) * kImageColumnBit) |
                   ((artwork & kImageRowMask) << kImageRowShift) | kImageUv;
    const int page =
        ((((artwork & kImageBankMask) * kBankStride) + kTextureBase) &
         kVramXMask) >>
        kPageShift;
    frontend.Sprite({0, y}, {uv, kArtworkSize, dimming | kImagePage | page});
  }
  VS::Render::UploadLiveImageRectangle(palette_xy, previous.data(),
                                       kPaletteSize);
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
      VS::Render::PackUvClutWord(240, 16, 912, 223),
      VS::Render::PackScreenWord(16, 16), getTPage(0, 0, 768, 0)};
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
    frontend.Encoded(OriginalText(screen.save ? mcman_text::index::kNew
                                              : mcman_text::index::kEmpty),
                     AtRow(kEmptyText, y), screen.save ? 0 : kDimTextClut);
  } else if (file.status == FileStatus::kInvalid) {
    Artwork(frontend, kInvalidArtwork, y, selected);
    frontend.Ascii("Invalid save data", AtRow(kInvalidText, y));
  } else if (!file.document || row >= screen.summaries.size() ||
             !IsRoomName(screen.summaries[row].room_name)) {
    frontend.Ascii("Summary unavailable", AtRow(kUnavailableText, y));
  } else {
    const auto& summary = screen.summaries[row];
    if (summary.location_artwork >= 0 &&
        summary.location_artwork < static_cast<int>(kArtworkCount)) {
      Artwork(frontend, summary.location_artwork, y, selected);
    }
    frontend.Encoded(summary.room_name, AtRow(kRoomName, y), 0, kNameRight);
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

void Controls(const Frontend& frontend) {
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
    const Document& document) {
  if (document.new_game_entry) {
    NativeFileSummary summary;
    constexpr std::string_view kClearName = "CLEAR GAME";
    for (std::size_t index = 0; index < kClearName.size(); ++index) {
      const auto c = kClearName[index];
      summary.room_name[index] = static_cast<char>(
          c == ' ' ? VS::Core::TextCode::kSpace : c - 'A' + kGlyphUppercase);
    }
    summary.room_name[kClearName.size()] =
        static_cast<char>(VS::Core::TextCode::kTerminator);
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
  if (VS::Save::MemoryCard::LiveSaveScreenAssets() == nullptr ||
      (screen.title ? VS::Title::saveMenuText : VS::Menu::Files::textTable) ==
          nullptr) {
    return;
  }
  const Frontend frontend(screen.title, state);
  // F02756/F03623 _drawFileMenuElement: original gradient, 64x32 artwork,
  // NO.xx, label/digit sprites and HP/MP bars; no PS1 card-summary backend.
  frontend.Panel(kOperationHeader, kHeaderSize, false, true);
  frontend.Encoded(OriginalText(screen.save ? mcman_text::index::kSave
                                            : mcman_text::index::kLoad),
                   kOperationText);
  frontend.Panel(kLocalHeader, kHeaderSize, false, true);
  frontend.Ascii("LOCAL SAVES", kLocalText);
  const auto count =
      std::min(screen.files.size(), static_cast<std::size_t>(kVisibleRows));
  for (std::size_t row = 0; row < count; ++row) Card(frontend, screen, row);
  // The third card covers y=181..183 of the frame's earlier caution bitmap.
  constexpr SpriteAsset kCaution{VS::Render::PackUvClutWord(64, 145, 848, 223),
                                 VS::Render::PackScreenWord(33, 7),
                                 getTPage(0, 0, 768, 0)};
  constexpr Point kCautionPosition{10, 181};
  frontend.Sprite(kCautionPosition, kCaution);
  Controls(frontend);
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
