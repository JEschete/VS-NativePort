// Hand-maintained (tools/port/owned.csv).
#include "Menu/Files.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ContainerText.hpp"
#include "Content/MenuImages.hpp"
#include "Content/StringTables.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"
#include "Render/UiLayout.hpp"

namespace VS::Menu::Files {
namespace {
using Framework::kByteShift;
using Framework::kHalfwordMask;
using Framework::kHalfwordShift;
using Framework::PackXy;

// libpad's button bits; the first byte holds the face and shoulder buttons.
constexpr std::uint32_t kPadTriangle = 0x10;
constexpr std::uint32_t kPadCircle = 0x20;
constexpr std::uint32_t kPadCross = 0x40;
constexpr std::uint32_t kPadSelect = 0x100;
constexpr std::uint32_t kPadStart = 0x800;
constexpr std::uint32_t kPadUp = 0x1000;
constexpr std::uint32_t kPadDown = 0x4000;
constexpr std::uint32_t kPadFirstByte = 0xFF;
constexpr std::uint32_t kPadUpDown = kPadUp | kPadDown;

constexpr std::uint32_t kGlyphSpace = 0x8F;
constexpr std::uint32_t kGlyphArrow = 0xBC;
// The glyph page whose low byte is a spacing.
constexpr std::uint32_t kSpacingGlyphPage = 14;
constexpr std::uint8_t kNoFileSlot = 0xFF;

constexpr std::uint32_t kHpMpBackColor = 0x402800;
constexpr int kDimStep = 8;
constexpr std::uint32_t kDigitPalette = 12;
constexpr std::uint32_t kWordPalette = 13;
constexpr std::uint32_t kLabelPalette = 14;
constexpr std::uint32_t kCursorPalette = 28;
constexpr std::uint32_t kStarPalette = 29;
constexpr std::uint32_t kGlyphPalette = 24;
constexpr int kScreenWidth = 320;
constexpr int kDecimalBase = 10;
struct Icon {
  std::uint16_t u, v;
  std::int16_t width, height;
  std::uint32_t palette;
};
constexpr std::array<Icon, kLabelCount> kLabels{{
    {248, 8, 3, 8, kDigitPalette},
    {242, 0, 13, 8, kDigitPalette},
    {224, 120, 17, 8, kWordPalette},
    {128, 56, 22, 8, kWordPalette},
    {224, 112, 26, 8, kWordPalette},
    {104, 56, 19, 8, kWordPalette},
    {170, 76, 10, 10, kLabelPalette},
    {144, 0, 16, 9, kLabelPalette},
    {160, 0, 18, 9, kLabelPalette},
    {32, 9, 5, 7, kDigitPalette},
}};
constexpr Icon kCursor{32, 48, 16, 16, kCursorPalette};
constexpr Icon kStar{240, 16, 16, 16, kStarPalette};
constexpr Icon kCaution{64, 145, 33, 7, kWordPalette};

// _renderInteger's and _drawHPMP's digits.
constexpr std::uint32_t kDigitWidth = 6;
constexpr std::int16_t kDigitHeight = 10;
constexpr std::int16_t kLargeDigitWidth = 7;
constexpr std::int16_t kLargeDigitHeight = 12;
constexpr std::uint32_t kDigitAdvance = 5;
constexpr std::uint32_t kLargeDigitShift = 3;
constexpr std::uint32_t kLargeDigitU = 64;
constexpr std::uint32_t kLargeDigitAdvance = 6;
constexpr std::uint32_t kLargeDigitRaise = PackXy(0, 1);
// _drawHPMP's digit divisors by digit count; the original read past the
// table for more than three digits.
constexpr std::size_t kDigitDivisorCount = 4;
constexpr std::array<std::uint8_t, kDigitDivisorCount> kDigitDivisors{
    0,
    1,
    10,
    100,
};

// _drawHPMP's bar: 64 steps, filling from the stat's colour towards
// (255, 240, 158).
constexpr std::uint32_t kBarSteps = 64;
constexpr std::int16_t kBarHeight = 3;
constexpr int kBarShift = 6;
constexpr std::uint32_t kHpColor = 0xCFE02D;
constexpr std::uint32_t kMpColor = 0x9F78DC;
constexpr std::uint32_t kFullRed = 255;
constexpr std::uint32_t kFullGreen = 240;
constexpr std::uint32_t kFullBlue = 2 * 79;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kBarBackOffset = PackXy(0, 8);
constexpr std::uint32_t kBarTop = PackXy(0, 9);
constexpr int kDigitPitch = 6;
constexpr int kMaxDigitPitch = 5;
constexpr int kValueRightEdge = 55;
constexpr std::uint32_t kDotOffset = 1;
constexpr std::uint32_t kMaxValueOffset = 6;

// _fileProcessingAnim and _fileProcessingCompleteAnim.
constexpr std::uint32_t kTransferTrail = 48;
constexpr std::uint32_t kTransferLeftLimit = 64;
constexpr std::uint32_t kLoadColor = 0x00FFE0;
constexpr std::uint32_t kSaveColor = 0x7F00FF;
constexpr std::int16_t kTransferHeight = 32;
constexpr int kTransferStep = 16;
constexpr int kSaveColorShift = 15;
constexpr int kLoadColorShift = 3;
constexpr std::uint32_t kCompleteLeft = 64;
constexpr std::uint32_t kCompleteRight = 320;
constexpr std::int16_t kCompleteFadeHeight = 8;
constexpr std::uint32_t kCompleteBandStep = PackXy(0, 40);
constexpr std::uint16_t kTransferTargetReset = 0x180;

// _printCharacter's sheet: 21 glyphs of 12x12 a row, CLUTs from (896, 222).
constexpr std::uint32_t kGlyphColumns = 21;
constexpr int kGlyphCell = 12;

// _printString's arrow: four frames of three ticks.
constexpr int kArrowTicks = 12;
constexpr int kArrowFrameShift = 2;
constexpr int kLineHeight = 13;

// _intepolateMenuItemBgColour: blended by 0..8, then two flashing pairs
// selected by the factor's eighth less two.
constexpr std::uint32_t kBlendSteps = 8;
constexpr std::uint32_t kBlendStepMask = 7;
constexpr std::uint32_t kLightFrom = 0x6B4100;
constexpr std::uint32_t kLightTo = 0x6C8219;
constexpr std::uint32_t kDarkFrom = 0x330500;
constexpr std::uint32_t kDarkTo = 0x262801;
constexpr int kFlashRowShift = 3;
constexpr std::uint32_t kFlashFirstRow = 2;
constexpr std::array<std::uint32_t, 2> kFlashLight{0x663040, 0x203840};
constexpr std::array<std::uint32_t, 2> kFlashDark{0x200808, 0x081010};

// _drawFileMenuElement: the slot list spans y 72..152; the box text starts
// 6 in.
constexpr int kSlotListTop = 72;
constexpr std::uint32_t kSlotListSpan = 0x51;
constexpr int kTextIndent = 6;
constexpr int kBoxShadow = 2;
constexpr std::size_t kLocationsPerPalette = 32;
constexpr int kLocationCount = 48;
constexpr int kThumbnailWidth = 64;
constexpr int kThumbnailHeight = 32;
constexpr int kImagesPerColumn = 8;
constexpr int kThumbnailInUse = -2;
constexpr int kThumbnailTemporary = -4;
constexpr int kThumbnailUnknown = -3;
constexpr int kThumbnailNew = -1;
constexpr int kThumbnailEmpty = -5;
constexpr int kSlotStatusTextDrop = 10;
constexpr int kInUseClut = 3;
constexpr std::uint32_t kSummaryNameDrop = 4;
constexpr std::uint32_t kSummaryStatsDrop = 13;
constexpr std::uint32_t kPercentRaise = 0x10000;
constexpr std::uint32_t kHundred = 100;
constexpr std::uint32_t kSaveCountDivisor = 1000;
// The summary's columns.
struct SummaryColumns {
  std::uint32_t number = 0;
  std::uint32_t number_value = 0;
  std::uint32_t map = 0;
  std::uint32_t map_colon = 0;
  std::uint32_t map_value = 0;
  std::uint32_t full_percent = 0;
  std::uint32_t percent = 0;
  std::uint32_t save = 0;
  std::uint32_t save_colon = 0;
  std::uint32_t save_value = 0;
  std::uint32_t clear = 0;
  std::uint32_t clear_colon = 0;
  std::uint32_t clear_value = 0;
  std::uint32_t clear_star = 0;
  std::uint32_t time = 0;
  std::uint32_t full_hours = 0;
  std::uint32_t hours = 0;
  std::uint32_t hours_colon = 0;
  std::uint32_t minutes = 0;
  std::uint32_t minutes_colon = 0;
  std::uint32_t seconds = 0;
  std::uint32_t hp = 0;
  std::uint32_t mp = 0;
};
constexpr SummaryColumns kColumns{
    .number = 22,
    .number_value = 9,
    .map = 172,
    .map_colon = 189,
    .map_value = 192,
    .full_percent = 207,
    .percent = 202,
    .save = 217,
    .save_colon = 239,
    .save_value = 242,
    .clear = 267,
    .clear_colon = 293,
    .clear_value = 296,
    .clear_star = 69,
    .time = 240,
    .full_hours = 263,
    .hours = 268,
    .hours_colon = 279,
    .minutes = 282,
    .minutes_colon = 293,
    .seconds = 296,
    .hp = 88,
    .mp = 158,
};

// _cursorFileOpSaturation: the cursor's 16-tick pulse; the completion
// flash reads entries 1..16, the last being MENU7.PRG's next byte (-8 on
// the disc).
constexpr std::size_t kSaturationSteps = 17;
constexpr std::array<int, kSaturationSteps> kSaturation{
    0,   -56, -112, -104, -96, -88, -80, -72, -64,
    -56, -48, -40,  -32,  -24, -16, -8,  -8,
};
constexpr std::uint8_t kCursorColorMask = 0xF;
constexpr int kCompleteFrames = 16;
constexpr int kTransferErrorScale = 20;

// _menuElementStops: the slide's easing; the search stops at entry 16.
constexpr std::size_t kElementStopCount = 20;
constexpr std::array<std::uint8_t, kElementStopCount> kElementStops{
    0,   1,   2,   4,   8,   16,  32,  56,  80,  104,
    128, 152, 176, 200, 224, 248, 255, 255, 255, 255,
};
constexpr std::size_t kStopSearch = 16;
constexpr int kSlideStep = 32;

// _drawFileMenu's frame.
constexpr int kEdgeTop = 187;
constexpr Render::ScreenRect kMessageBox{0, kEdgeTop, kScreenWidth, 52};
constexpr Render::ScreenRect kFooter{0, 176, kScreenWidth, 64};
constexpr Render::ScreenRect kBackground{0, 0, kScreenWidth, kFooter.y};
constexpr int kEdgeLines = 3;
constexpr int kEdgeDimStep = 32;
constexpr std::uint32_t kCautionPosition = PackXy(10, 181);
constexpr int kMessageX = 16;
constexpr int kMessageY = 192;
constexpr std::uint32_t kFadeColorStep = 0x080808;
constexpr Render::ScreenRect kFullScreen{0, 0, 320, 224};

// The prompts' elements (3, 4): 126 wide, sliding in from the left.
constexpr int kFirstPromptElement = 3;
constexpr int kPromptWidth = 126;
constexpr int kPromptHeight = 12;
constexpr int kPromptTop = 18;
constexpr int kPromptPitch = 16;
constexpr int kPromptCursorTop = 10;

// libcard's event results (decomp memcardEventHandler_e,
// src/MENU/memcard.h:56) and maskedHandler's (decomp maskedHandler_e,
// 260.c:1629).
constexpr int kReadinessPending = 0;
constexpr int kReadinessReady = 1;
constexpr int kReadinessTimeout = 2;
constexpr int kReadinessUnformatted = 3;
constexpr int kReadinessMask = 3;
constexpr int kMaskedError = -1;
constexpr int kMaskedPending = 0;
constexpr int kMaskedComplete = 1;
constexpr int kEventMaskShift = 4;
// decomp _findCurrentSave_e (260.c:1561): the search covers both ports, two
// steps each.
constexpr int kFindTimeout = -2;
constexpr int kFindNotFound = -1;
constexpr int kFindPending = 0;
constexpr int kSearchSteps = 4;
constexpr int kSlotsPerPort = 16;

[[nodiscard]] constexpr std::uint32_t Word(int value) noexcept {
  return static_cast<std::uint32_t>(value);
}

[[nodiscard]] constexpr std::int32_t Packed(std::uint32_t value) noexcept {
  return static_cast<std::int32_t>(value);
}

Render::ScreenRect Area(std::uint32_t position, std::int16_t width,
                        std::int16_t height) {
  return {Core::Math::WrapSigned16(position),
          Core::Math::WrapSigned16(position >> kHalfwordShift), width, height};
}

void DrawIcon(DrawTarget& target, std::uint32_t position, Icon icon,
              std::uint8_t brightness = Render::kInterfaceNeutral) {
  target.Sprite({.area = Area(position, icon.width, icon.height),
                 .u = icon.u,
                 .v = icon.v,
                 .palette = icon.palette,
                 .brightness = brightness});
}

Render::DrawPolygon Gradient(Render::ScreenRect area, std::uint32_t first,
                             std::uint32_t last, bool vertical = false) {
  auto draw = Render::SolidRectangle(area, first);
  draw.material.gouraud = true;
  draw.material.dither = true;
  for (std::size_t i = 0; i < draw.corners.size(); ++i) {
    if ((i & (vertical ? 2U : 1U)) == 0) continue;
    auto& corner = draw.corners.at(i);
    corner.red = static_cast<std::uint8_t>(last);
    corner.green = static_cast<std::uint8_t>(last >> kByteShift);
    corner.blue = static_cast<std::uint8_t>(last >> kHalfwordShift);
  }
  return draw;
}

void Translucent(DrawTarget& target, Render::DrawPolygon draw,
                 Render::BlendMode blend) {
  draw.material.semi_transparent = true;
  draw.material.solid_blend = blend;
  target.Submit(draw);
}

[[nodiscard]] const Content::CardMessage* Message(CardHost& host,
                                                  std::size_t entry) {
  const auto messages = host.Messages();
  if (entry >= messages.size()) {
    host.Refuse(std::format("file menu message {} is unavailable", entry));
    return nullptr;
  }
  return &messages[entry];
}

void DrawMessage(Context& ctx, std::size_t entry, int x, int y, int clut) {
  if (const auto* message = Message(ctx.host, entry)) {
    DrawText(ctx.host, ctx.state.text_arrow, *message, x, y, clut);
  }
}

void Play(Host& host, MenuSound sound) { host.PlaySound(sound); }

[[nodiscard]] Element& ElementAt(State& state, int id) {
  return state.elements[static_cast<std::size_t>(id)];
}

[[nodiscard]] bool ValidElement(int id) {
  return id >= 0 && id < static_cast<int>(kElementCount);
}

[[nodiscard]] std::uint32_t FillChannel(std::uint32_t fill, std::uint32_t full,
                                        std::uint32_t empty) {
  return ((fill * full) + (empty * (kBarSteps - fill))) >> kBarShift;
}

// _drawHPMP's bar: the background tile and the gradient filled `fill` of 64.
void DrawHpMpBar(DrawTarget& target, std::uint32_t position, std::uint32_t fill,
                 std::uint32_t empty_color) {
  const std::uint32_t full_color =
      FillChannel(fill, kFullRed, empty_color & kByteMask) |
      (FillChannel(fill, kFullGreen, (empty_color >> kByteShift) & kByteMask)
       << kByteShift) |
      (FillChannel(fill, kFullBlue, empty_color >> kHalfwordShift)
       << kHalfwordShift);
  const std::uint32_t bar = position + 1;
  target.Submit(Render::SolidRectangle(
      Area(position + kBarBackOffset, kBarSteps + 2, kBarHeight + 2),
      kHpMpBackColor));
  target.Submit(
      Gradient(Area(bar + kBarTop, static_cast<std::int16_t>(fill), kBarHeight),
               full_color, empty_color));
}

// _drawFileMenuElement's box: the shadow tile and the gradient.
void DrawElementBox(DrawTarget& target, const Element& element,
                    std::uint32_t light, std::uint32_t dark) {
  const Render::ScreenRect area{element.x, element.y, element.w, element.h};
  auto shadow = area;
  shadow.x += kBoxShadow;
  shadow.y += kBoxShadow;
  target.Submit(Render::SolidRectangle(shadow, 0));
  target.Submit(Gradient(area, light, dark));
}

void DrawRun(TextTarget& target, std::span<const Content::TextToken> text,
             int start, int y, int clut, std::uint8_t* arrow,
             int right = kScreenWidth) {
  int x = start;
  int palette = clut;
  for (const auto& token : text) {
    switch (token.kind) {
      case Content::TextTokenKind::kGlyph: {
        if (x > right - kGlyphCell) return;
        const auto glyph = Content::VariableFontCell(token.identity);
        if (!glyph) {
          Core::LogWarn("menu.files", "Unknown file glyph '{}'",
                        token.identity);
          return;
        }
        x = DrawGlyph(target, *glyph, x, y, palette);
        break;
      }
      case Content::TextTokenKind::kSpacing:
        if (static_cast<std::int64_t>(x) + token.advance > right) return;
        x += static_cast<int>(token.advance);
        break;
      case Content::TextTokenKind::kNewline:
        y += kLineHeight;
        x = start;
        break;
      case Content::TextTokenKind::kPalette:
        palette = token.palette;
        break;
      case Content::TextTokenKind::kArgument:
        Core::LogWarn("menu.files", "Unbound file argument '{}'",
                      token.identity);
        return;
    }
  }
  if (arrow) {
    *arrow = static_cast<std::uint8_t>((*arrow + 1) % kArrowTicks);
    DrawGlyph(target, kGlyphArrow - (*arrow >> kArrowFrameShift), x, y,
              palette);
  }
}

// The slot's thumbnail: the location's picture, or the icon of a missing,
// temporary, unreadable, new or empty file, with the location palettes in
// the slot CLUT row.
void DrawSlotThumbnail(Context& ctx, const Element& element,
                       const SlotSummary& summary) {
  int location = element.save_location - 1;
  if (summary.status < kSlotInUse) {
    if (summary.status == kSlotUnavailable) {
      location = kThumbnailInUse;
    } else if (summary.status == kSlotTemporary) {
      location = kThumbnailTemporary;
    } else {
      location = ctx.state.is_saving ? kThumbnailNew : kThumbnailEmpty;
    }
  } else if (location >= kLocationCount) {
    location = kThumbnailUnknown;
  }
  ctx.host.Sprite(
      Thumbnail(location,
                {static_cast<std::int16_t>(element.x - kThumbnailWidth),
                 element.y, kThumbnailWidth, kThumbnailHeight},
                element.outer_blend));
}

// A used slot's summary: the location, map completion, saves, clears, the
// play time and the HP and MP bars.
void DrawSlotSummary(Context& ctx, const Element& element,
                     const SlotSummary& summary, std::uint32_t top) {
  Host& host = ctx.host;
  std::uint32_t y = top + (kSummaryNameDrop << kHalfwordShift);
  DrawMessage(ctx, element.save_location + kIndexSaveLocations,
              element.x + kTextIndent,
              element.y + static_cast<int>(kSummaryNameDrop), 0);
  DrawSummaryLabel(host, Packed(y | kColumns.map), Label::kMap);
  DrawSummaryLabel(host, Packed(y | kColumns.map_colon), Label::kColon);
  if (Word(summary.map_completion) == kHundred) {
    DrawInteger(host, Packed(y | kColumns.map_value), kHundred, kHundred);
    DrawSummaryLabel(host, Packed((y - kPercentRaise) | kColumns.full_percent),
                     Label::kPercent);
  } else {
    DrawInteger(host, Packed(y | kColumns.map_value), summary.map_completion,
                kDecimalBase);
    DrawSummaryLabel(host, Packed((y - kPercentRaise) | kColumns.percent),
                     Label::kPercent);
  }
  DrawSummaryLabel(host, Packed(y | kColumns.save), Label::kSave);
  DrawSummaryLabel(host, Packed(y | kColumns.save_colon), Label::kColon);
  DrawInteger(host, Packed(y | kColumns.save_value), summary.save_count,
              kSaveCountDivisor);
  DrawSummaryLabel(host, Packed(y | kColumns.clear), Label::kClear);
  DrawSummaryLabel(host, Packed(y | kColumns.clear_colon), Label::kColon);
  DrawInteger(host, Packed(y | kColumns.clear_value), summary.clear_count,
              kDecimalBase);
  y += kSummaryStatsDrop << kHalfwordShift;
  if (summary.clear_count != 0) {
    DrawIcon(host, y | kColumns.clear_star, kStar);
  }
  DrawSummaryLabel(host, Packed(y | kColumns.time), Label::kTime);
  const std::uint32_t hours = Word(summary.hours);
  if (hours == kHundred) {
    DrawInteger(host, Packed(y | kColumns.full_hours), hours, kHundred);
  } else {
    DrawInteger(host, Packed(y | kColumns.hours), hours, kDecimalBase);
  }
  DrawSummaryLabel(host, Packed(y | kColumns.hours_colon), Label::kColon);
  DrawInteger(host, Packed(y | kColumns.minutes), Word(summary.minutes),
              kDecimalBase);
  DrawSummaryLabel(host, Packed(y | kColumns.minutes_colon), Label::kColon);
  DrawInteger(host, Packed(y | kColumns.seconds), Word(summary.seconds),
              kDecimalBase);
  DrawHpMpSummary(host, Packed(y | kColumns.hp), Stat::kHp, summary.current_hp,
                  summary.max_hp);
  DrawHpMpSummary(host, Packed(y | kColumns.mp), Stat::kMp, summary.current_mp,
                  summary.max_mp);
}

// The selected slot's transfer: the sweep while the file moves, then the
// 16-frame flash once it has.
void DrawSlotProgress(Context& ctx, const Element& element, std::uint32_t top) {
  const std::int32_t counter = ctx.host.ProgressCounter();
  if (element.selected == 0 || counter == 0) {
    return;
  }
  if (counter < 0) {
    if (counter < -kCompleteFrames) {
      ctx.host.Refuse(std::format(
          "file transfer flash frame {} lies before the {}-frame flash",
          counter, kCompleteFrames));
      return;
    }
    ctx.host.SetProgressCounter(counter + 1);
    const int flash_step = counter + kCompleteFrames + 1;
    DrawTransferComplete(
        ctx, -kSaturation[static_cast<std::size_t>(flash_step)], Packed(top));
    return;
  }
  const TransferProgress transfer = ctx.host.Transfer();
  if (transfer.target == 0) {
    ctx.host.Refuse("file transfer progress has no target");
    return;
  }
  const int position = transfer.position;
  DrawTransferProgress(
      ctx,
      position + (((counter - transfer.previous) *
                   ((transfer.error_offset * kTransferErrorScale) -
                    (position - kScreenWidth))) /
                  transfer.target),
      Packed(top));
}

// A slot box's contents.
void DrawSlot(Context& ctx, const Element& element) {
  Host& host = ctx.host;
  const int slot = element.slot_id;
  const SlotSummary summary = host.Summary(slot);
  DrawSlotThumbnail(ctx, element, summary);
  const std::uint32_t top = Word(element.y) << kHalfwordShift;
  DrawSummaryLabel(
      host, Packed(Word(element.x - static_cast<int>(kColumns.number)) | top),
      Label::kNumber);
  DrawInteger(
      host,
      Packed(Word(element.x - static_cast<int>(kColumns.number_value)) | top),
      Word(slot + 1), kDecimalBase);
  const int text_x = element.x + kTextIndent;
  const int text_y = element.y + kSlotStatusTextDrop;
  if (summary.status == kSlotUnavailable) {
    DrawMessage(ctx, kTextInUse, text_x, text_y, kInUseClut);
  } else if (summary.status == kSlotAvailable) {
    if (ctx.state.is_saving) {
      DrawMessage(ctx, kTextNew, text_x, text_y, 0);
    } else {
      DrawMessage(ctx, kTextEmpty, text_x, text_y, kInUseClut);
    }
  } else {
    DrawSlotSummary(ctx, element, summary, top);
  }
  DrawSlotProgress(ctx, element, top);
}

// The first stop from the second whose offset from `target` reaches
// `position`, less one; the search ends at the 16th.
[[nodiscard]] std::size_t StopBefore(int target, int position) {
  std::size_t stop = 1;
  while (stop < kStopSearch && target + kElementStops[stop] < position) {
    ++stop;
  }
  return stop - 1;
}

void SetStatic(Element& element) {
  element.state = static_cast<std::uint8_t>(ElementState::kStatic);
}

void SlideX(Element& element) {
  if (element.x < element.target) {
    element.x = static_cast<std::int16_t>(element.x + kSlideStep);
    if (element.x >= element.target) {
      element.x = element.target;
      SetStatic(element);
    }
    return;
  }
  element.x = static_cast<std::int16_t>(
      element.target + kElementStops[StopBefore(element.target, element.x)]);
  if (element.w < kScreenWidth - element.x) {
    element.w = static_cast<std::int16_t>(kScreenWidth - element.x);
  }
  if (element.x == element.target) {
    SetStatic(element);
  }
}

void SlideY(Element& element) {
  if (element.y > element.target) {
    element.y = static_cast<std::int16_t>(
        element.target + kElementStops[StopBefore(element.target, element.y)]);
  }
  if (element.y == element.target) {
    SetStatic(element);
  }
}

void SlideOutLeft(Element& element) {
  if (element.x < element.target) {
    element.x =
        static_cast<std::int16_t>(-kElementStops[StopBefore(0, -element.x)]);
    if (element.x == 0) {
      SetStatic(element);
    }
    return;
  }
  element.x = static_cast<std::int16_t>(element.x - kSlideStep);
  if (element.target >= element.x) {
    element.x = element.target;
    SetStatic(element);
  }
}

void AnimateElement(Element& element, ElementState state) {
  switch (state) {
    case ElementState::kAnimateX:
      SlideX(element);
      break;
    case ElementState::kAnimateY:
      SlideY(element);
      break;
    case ElementState::kAnimateNegX:
      SlideOutLeft(element);
      break;
    default:
      break;
  }
}

void DrawFrameEdges(Host& host) {
  for (int line = 1; line <= kEdgeLines; ++line) {
    const auto y = static_cast<std::int16_t>(kEdgeTop - line);
    const auto level =
        Render::kInterfaceNeutral - (kEdgeLines + 1 - line) * kEdgeDimStep;
    auto row = Render::SolidRectangle({0, y, kScreenWidth, 1}, Word(level));
    row.material = {
        .gouraud = true,
        .textured = true,
        .dither = false,
        .picture = Render::PictureSample{Render::Picture::kShadeRow}};
    host.Submit(row);
  }
}

// The frame's footer: "Caution", the message box, the cursor, the message,
// the file overlay and the screen fade.
void DrawFrameFooter(Context& ctx) {
  Host& host = ctx.host;
  State& state = ctx.state;
  DrawIcon(host, kCautionPosition, kCaution);
  host.Submit(Render::SolidRectangle(kMessageBox, 0));
  const std::int32_t cursor = host.CursorPosition();
  if (cursor != 0) {
    const int saturation = kSaturation[static_cast<std::size_t>(
        state.cursor_color & kCursorColorMask)];
    DrawIcon(host, Word(cursor), kCursor,
             static_cast<std::uint8_t>(Render::kInterfaceNeutral - saturation));
    state.cursor_color =
        static_cast<std::uint8_t>((state.cursor_color + 1) & kCursorColorMask);
    if ((host.Input().pressed & kPadTriangle) != 0) {
      Play(host, MenuSound::kInvalid);
    }
  } else {
    state.cursor_color = 0;
  }
  if (const auto* message = host.CardMessage()) {
    DrawText(host, state.text_arrow, *message, kMessageX, kMessageY, 0);
  }
  host.DrawFileOverlay();
  if (state.screen_fade != 0) {
    Translucent(
        host,
        Render::SolidRectangle(kFullScreen, state.screen_fade * kFadeColorStep),
        Render::BlendMode::kSubtract);
  }
}

// _promptConfirm's choice.
int ConfirmationInput(Context& ctx) {
  State& state = ctx.state;
  Host& host = ctx.host;
  const int cancelled = state.confirmation_cancelled & 1;
  ElementAt(state, kFirstPromptElement + cancelled).selected = 1;
  ElementAt(state, kFirstPromptElement + 1 - cancelled).selected = 0;
  const Framework::Buttons buttons = host.Input();
  if ((buttons.pressed & (kPadCross | kPadCircle)) != 0) {
    host.SetCursorPosition(0);
    for (int id = kFirstPromptElement; id <= kFirstPromptElement + 1; ++id) {
      Element& element = ElementAt(state, id);
      element.state = static_cast<std::uint8_t>(ElementState::kAnimateNegX);
      element.target = -kPromptWidth;
    }
    if ((buttons.pressed & kPadCircle) != 0 && cancelled == 0) {
      Play(host, MenuSound::kSelect);
      return 1;
    }
    Play(host, MenuSound::kLeave);
    return -1;
  }
  if ((buttons.repeat & kPadUpDown) != 0) {
    Play(host, MenuSound::kChange);
    state.confirmation_cancelled = static_cast<std::uint8_t>(1 - cancelled);
  }
  host.SetCursorPosition(
      (state.confirmation_cancelled * kPromptPitch + kPromptCursorTop)
      << kHalfwordShift);
  return 0;
}

enum ConfirmationStep : std::uint8_t {
  kConfirmationYes,
  kConfirmationNo,
  kConfirmationWait,
  kConfirmationInput,
};

enum FormatStep : std::uint8_t {
  kFormatConfirm,
  kFormatStartEvents,
  kFormatEvents,
  kFormatCard,
};

// _findCurrentSave on both overlays: each port is announced, then checked
// and searched. `menu` also shows the port in the information box
// (MENU7.PRG).
// One readiness event of the port being checked: the search's result once
// it has one (the matching slot or the timeout), nothing to move on.
std::optional<int> CheckSearchedPort(CardHost& host, SaveSearch& search,
                                     int event, int real_port) {
  if (event == kReadinessReady) {
    if (host.ScanSaveDirectory(real_port + 1) == 0) {
      const int found = host.FindMatchingSaveSlot();
      if (found != 0) {
        return found + (real_port * kSlotsPerPort);
      }
    }
  } else if (event == kReadinessTimeout) {
    if (search.step != 1) {
      if (search.timeout_step != 0) {
        return kFindTimeout;
      }
    } else {
      search.timeout_step = search.step;
    }
  }
  return std::nullopt;
}

int StepSaveSearch(CardHost& host, SaveSearch& search, Host* menu) {
  const int real_port = search.step >> 1;
  if ((search.step & 1) == 0) {
    const std::size_t index =
        kIndexAccessing0 + static_cast<std::size_t>(real_port);
    const std::optional<std::uint16_t> entry =
        Message(host, index) ? std::optional(static_cast<std::uint16_t>(index))
                             : std::nullopt;
    if (menu != nullptr && entry) {
      menu->SetInformationMessage(*entry);
    }
    host.SetCardMessage(entry);
    host.AdvanceCardReadiness(real_port + 1);
    ++search.step;
  } else {
    const int event = host.AdvanceCardReadiness(0) & kReadinessMask;
    if (event != kReadinessPending) {
      const std::optional<int> result =
          CheckSearchedPort(host, search, event, real_port);
      if (result) {
        return *result;
      }
      ++search.step;
    }
  }
  return search.step != kSearchSteps ? kFindPending : kFindNotFound;
}

// The steps of _showSaveFilesMenu and _showLoadFilesMenu.
enum SaveFilesStep : std::uint8_t {
  kSaveInit,
  kSaveInput,
  kSaveSlotChosen,
  kSaveOverwritePrompt,
  kSaveOverwriteCheck,
  kSaveWrite,
  kSaveValidate,
  kSaveLeaveWithTimer,
  kSaveLeave,
  kSaveFormat,
  kSaveLeaveError,
};

enum LoadFilesStep : std::uint8_t {
  kLoadInit,
  kLoadInput,
  kLoadStart,
  kLoadApply,
  kLoadLoaded,
  kLoadExiting,
};

// The steps both card pickers share; the save picker starts the readiness
// check where the load picker starts maskedHandler.
enum CardStep : std::uint8_t {
  kCardSlideOut,
  kCardSlideUp,
  kCardStartEvents,
  kCardPollEvents,
  kCardLeave,
  kCardReturn,
  kCardScan,
  kCardList,
};

enum GameOverStep : std::uint8_t {
  kGameOverInit,
  kGameOverLoadAssets,
  kGameOverChoices,
  kGameOverOpenFiles,
  kGameOverFilesWait,
  kGameOverSelectFile,
  kGameOverRestartIntro,
  kGameOverToTitle,
  kGameOverFinished,
};

// vs_menu7_dataMenu's steps: 0 is closed and the menu opens at 3.
enum DataMenuStep : std::uint8_t {
  kDataClosed = 0,
  kDataOpen = 3,
  kDataLoadWait,
  kDataRows,
  kDataSelect,
  kDataSaveOpen,
  kDataSave,
  kDataLoadOpen,
  kDataLoad,
  kDataClose,
  kDataCloseToMenu,
  kDataFade,
  kDataFadeToMenu,
};

enum ContainerStep : std::uint8_t {
  kContainerNo,
  kContainerWait,
  kContainerInput,
  kContainerReturn,
};

enum ReminderStep : std::uint8_t {
  kReminderYes,
  kReminderNo,
  kReminderWait,
  kReminderInput,
  kReminderReturn,
};

// The slot list: five 256x32 boxes 40 apart from (64, 72), three shown a
// page; the cursor sits 24 in, 10 above its box.
constexpr int kSlotListX = 64;
constexpr int kSlotPitch = 40;
constexpr std::uint32_t kSlotBoxSize = PackXy(256, 32);
constexpr int kSlotCursorX = 24;
constexpr int kSlotCursorTop = 62;
constexpr std::uint8_t kLastVisibleSlot = 2;
constexpr std::uint8_t kLastPage = 2;
constexpr std::uint8_t kLastSlot = 4;
// A finished transfer leaves by itself after 150 ticks; a load settles 16.
constexpr std::uint8_t kLeaveTicks = 150;
constexpr std::uint8_t kLoadSettleTicks = 16;
constexpr std::int32_t kCompleteCounter = -kCompleteFrames;
// VS_SFX_FILEOPCOMPLETE.
constexpr int kFileOperationComplete = 8;
// decomp _memcardEventMask_e (260.c:1624): all events, and all but no-event.
constexpr int kEventMaskAll = 0x70;
constexpr int kEventMaskIgnoreNoEvent = 0x30;
// The write and read requests: the file, the port above it and the read's
// flag.
constexpr int kPortShift = 16;
constexpr int kReadRequestFlag = 256;
// ValidateAndApplyLiveLoadedSave's results.
constexpr int kLoadValid = 0;
constexpr int kLoadCorrupt = 1;

// The card pickers: the chosen card slides to x 180 and the other off the
// screen; the lower card (2) rises to y 50. The cards' ids (1, 2), like the
// reminder's options', are 3 less each other.
constexpr std::int16_t kChosenCardX = 180;
constexpr std::int16_t kOffScreenX = 320;
constexpr std::int16_t kRaisedCardY = 50;
constexpr std::uint8_t kLowerCard = 2;
constexpr int kElementPairSum = 3;

constexpr int kGameOverMusicSlot = 1;
constexpr int kMusicFadeFrames = 60;
constexpr int kGameOverResetDelay = 16;
constexpr int kTitleOption = 2;

// _displayGameOverScreen: the text fades in by 8 to 128 and out over the
// subtracted tile; the chosen option glows over four steps, then pulses
// down to 128 while the other fades.
constexpr int kChoiceFadeStep = 8;
constexpr int kChoiceBright = 128;
constexpr std::uint32_t kFadeTileColorStep = 0x020202;
constexpr Render::ScreenRect kFadeTile{0, 0, 320, 240};
constexpr int kGlowSteps = 16;
constexpr int kGlowColorStep = 16;
constexpr int kGlowBlendStep = 4;
constexpr int kGlowPulseFloor = 144;
constexpr int kGlowRest = 128;
constexpr std::int16_t kChoiceHeight = 32;
constexpr std::array kChoices{
    Render::ScreenRect{112, 128, 96, kChoiceHeight},
    Render::ScreenRect{112, 160, 96, kChoiceHeight},
};
constexpr std::uint32_t kGrayChannels = 0x010101;
constexpr std::uint32_t kGlowPalette = 2;
constexpr std::size_t kGlowTextRow = 3;

// _setMenuItemClut's channels, blended in 1/16 steps.
constexpr int kRedMask = 0x1F;
constexpr int kGreenMask = 0x3E0;
constexpr int kBlueMask = 0x7C00;
constexpr int kBlendShift = 4;
constexpr int kOpaqueBit = 0x8000;

// _promptYesNo's rows (30, 31) and the reminder's options: 126 wide at
// y 146 and 162, sliding in from x 320 to 194.
constexpr int kContainerYesRow = 0x1E;
constexpr int kContainerNoRow = 0x1F;
constexpr int kChoiceRowTop = 146;
constexpr std::int16_t kChoiceRowTarget = 194;
constexpr int kContainerCursorBase = 8;
constexpr std::uint32_t kConfirmButtons = kPadTriangle | kPadCircle | kPadCross;
constexpr std::uint32_t kCancelButtons = kPadTriangle | kPadCross;

// _containerItemCapacities in vs_menu_containerIndices' order; the eighth
// entry is MENU7.PRG's next halfword.
constexpr std::array<std::size_t, kContainerSections + 1> kContainerCapacities{
    kContainerWeapons, kContainerBlades, kContainerGrips, kContainerShields,
    kContainerArmor,   kContainerGems,   kContainerMisc,  2,
};

// _drawPlayTime: the fields' tens 3 apart from column 9, the frames scaled
// to hundredths, and "1" drawn before 100 hours.
constexpr std::size_t kPlayTimeFields = 4;
constexpr std::size_t kHoursField = 3;
constexpr std::size_t kLastTensColumn = 9;
constexpr std::size_t kPlayTimeFieldPitch = 3;
constexpr std::uint32_t kHoursCap = 100;
constexpr int kFrameScaleShift = 14;
constexpr std::uint32_t kFrameScale = 5;
constexpr std::uint32_t kFrameDivisor = 3;
constexpr int kNibbleShift = 4;
constexpr std::int32_t kNibbleMask = 0xF;
constexpr std::uint32_t kPlayTimeHundredPosition = 0xC800D8;
constexpr std::uint32_t kPlayTimePosition = 0xC800E0;
constexpr std::uint32_t kPlayTimeLabelPosition = 0xBC00E0;
// vs_menu7_dataMenu: two rows (save, load), the menu's row info, the row
// kept while a file screen opens, the cancel that returns to the main menu
// and the information box's caution state.
constexpr std::size_t kDataRowCount = 2;
constexpr int kDataRowInfo = 0x143;
constexpr int kKeepRow = 6;
constexpr int kCancelToMenuRow = -2;
constexpr int kInformationBoxShown = 11;
constexpr int kDataMenuReturnMenu = 7;

// The title screen's display, reminder cursor and exit fade.
constexpr int kReminderCursorX = 180;
constexpr int kReminderCursorRow = 7;
// The list's page and cursor row for `slot`: the last slot is the third row
// of the last page and the others from the second are the second row of the
// page before them. A slot past the list is refused and the cursor starts at
// the top.
void PlaceListCursor(CardHost& host, FileList& list, std::uint8_t slot) {
  list.page = 0;
  list.slot = slot;
  if (slot == kLastSlot) {
    list.page = kLastPage;
    list.slot = kLastVisibleSlot;
  } else if (slot != 0) {
    list.page = static_cast<std::uint8_t>(slot - 1);
    list.slot = 1;
  }
  if (list.slot + list.page > kLastSlot) {
    host.Refuse(std::format("file list slot {} lies outside the {} slots", slot,
                            kSaveSlots));
    list.page = 0;
    list.slot = 0;
  }
}

[[nodiscard]] int CurrentSlot(const FileList& list) {
  return list.slot + list.page;
}

// The five slot boxes; a slot whose status is below `required` is shown
// unavailable.
void InitializeSlotList(Context& ctx, std::uint32_t required) {
  for (int i = 0; i < static_cast<int>(kSaveSlots); ++i) {
    Element* element = InitializeElement(
        ctx, kFirstSlotElement + i,
        PackXy(kSlotListX, (i * kSlotPitch) + kSlotListTop), kSlotBoxSize, {});
    if (element == nullptr) {
      continue;
    }
    const SlotSummary summary = ctx.host.Summary(i);
    element->slot_id = static_cast<std::uint8_t>(i);
    element->slot_unavailable =
        static_cast<std::uint8_t>(summary.status < required);
    element->save_location = summary.save_location;
  }
}

void MoveListCursor(FileList& list, std::uint32_t repeat) {
  if ((repeat & kPadUp) != 0) {
    if (list.slot != 0) {
      --list.slot;
    } else if (list.page != 0) {
      --list.page;
    }
  }
  if ((repeat & kPadDown) != 0) {
    if (list.slot != kLastVisibleSlot) {
      ++list.slot;
    } else if (list.page < kLastPage) {
      ++list.page;
    }
  }
}

// The list's input once Cross is handled: the boxes scroll to the page and
// Circle on a slot whose status reaches `required` picks it (true; the card
// check starts); otherwise the pad moves the cursor.
bool StepListInput(Context& ctx, FileList& list, std::uint32_t required,
                   const Framework::Buttons& buttons) {
  State& state = ctx.state;
  Host& host = ctx.host;
  for (int i = 0; i < static_cast<int>(kSaveSlots); ++i) {
    Element& element = ElementAt(state, kFirstSlotElement + i);
    element.y = static_cast<std::int16_t>(((i - list.page) * kSlotPitch) +
                                          kSlotListTop);
    element.selected = 0;
  }
  const int current = CurrentSlot(list);
  if ((buttons.pressed & kPadCircle) != 0) {
    if (host.Summary(current).status >= required) {
      Play(host, MenuSound::kSelect);
      ElementAt(state, current + kFirstSlotElement).selected = 1;
      host.SetCursorPosition(0);
      CheckCardStep(ctx, list.port + kEventMaskAll);
      return true;
    }
    Play(host, MenuSound::kInvalid);
  }
  MoveListCursor(list, buttons.repeat);
  if (current != CurrentSlot(list)) {
    Play(host, MenuSound::kChange);
  }
  host.SetCursorPosition(
      Packed(PackXy(kSlotCursorX, (list.slot * kSlotPitch) + kSlotCursorTop)));
  ElementAt(state, current + kFirstSlotElement).selected = 1;
  return false;
}

void ClearSlotElements(Context& ctx) {
  for (int id = kFirstSlotElement; id < static_cast<int>(kElementCount); ++id) {
    ClearElement(ctx, id);
  }
}

[[nodiscard]] bool LeavePressed(Host& host) {
  return (host.Input().pressed & kPadFirstByte) != 0;
}

void BackUpSettings(Host& host, VS::Input::Settings& backup) {
  backup = host.Settings();
}

void RestoreSettings(Host& host, const VS::Input::Settings& backup) {
  host.Settings() = backup;
}

// _showSaveFilesMenu's list: Cross leaves, Circle picks a slot.
void SaveListInput(Context& ctx) {
  FileList& list = ctx.state.save_files;
  Host& host = ctx.host;
  host.SetCardMessage(kTextSelectFile);
  const Framework::Buttons buttons = host.Input();
  if ((buttons.pressed & kPadCross) != 0) {
    Play(host, MenuSound::kLeave);
    host.SetCursorPosition(0);
    list.step = kSaveLeave;
  } else if (StepListInput(ctx, list, kSlotAvailable, buttons)) {
    list.step = kSaveSlotChosen;
  }
}

// A new file for slot `file` (from 1): written next, or the failure shown.
void CreateFileForSave(Context& ctx, int file) {
  FileList& list = ctx.state.save_files;
  if (ctx.host.CreateSaveFile(list.port, file) != 0) {
    list.step = kSaveLeaveWithTimer;
    ctx.host.SetCardMessage(kTextSaveFailed);
  } else {
    list.step = kSaveWrite;
  }
}

// The card check after a slot is picked: an unformatted card asks to
// format it, an available slot gets a new file and a used one asks to
// overwrite it.
void SaveSlotChosen(Context& ctx) {
  FileList& list = ctx.state.save_files;
  Host& host = ctx.host;
  const int checked = CheckCardStep(ctx, 0);
  if (checked == kMaskedPending) {
    return;
  }
  if (host.CardMessageIs(kTextNoData)) {
    UpdateFormatPrompt(ctx, list.port);
    list.step = kSaveFormat;
  } else if (checked > kMaskedError) {
    const int slot = CurrentSlot(list);
    if (host.Summary(slot).status == kSlotAvailable) {
      CreateFileForSave(ctx, slot + 1);
    } else {
      UpdateOverwritePrompt(ctx, true);
      list.step = kSaveOverwritePrompt;
    }
  } else {
    list.step = kSaveLeaveWithTimer;
  }
}

// The card check after an overwrite is confirmed; overwriting the current
// game's own file marks the data unsaved until the write lands.
void CheckOverwrite(Context& ctx) {
  FileList& list = ctx.state.save_files;
  Host& host = ctx.host;
  const int checked = CheckCardStep(ctx, 0);
  if (checked == kMaskedPending) {
    return;
  }
  if (checked > kMaskedError) {
    const bool own_file = host.FindMatchingSaveSlot() == CurrentSlot(list) + 1;
    host.SetDataNotSaved(
        static_cast<std::uint8_t>(host.DataNotSaved() | (own_file ? 1 : 0)));
    list.step = kSaveWrite;
  } else {
    list.step = kSaveLeaveWithTimer;
  }
}

void BeginSaveWrite(Context& ctx) {
  State& state = ctx.state;
  Host& host = ctx.host;
  FileList& list = state.save_files;
  const int slot = CurrentSlot(list);
  host.SetCardMessage(kTextSaving);
  BackUpSettings(host, state.save_settings_backup);
  host.StashSaveImage();
  if (state.container_data_empty) {
    auto& settings = host.Settings();
    state.backup_main_setting = settings.container_empty ? 1 : 0;
    settings.container_empty = true;
  }
  host.PackageGameSave(slot);
  host.WriteSaveStep((slot + 1) | ((list.port - 1) << kPortShift));
  list.step = kSaveValidate;
}

// A failed write puts back the settings, the outgoing image and the slot
// (now temporary); a finished one reads the written summary back.
void FinishSaveWrite(Context& ctx, int written) {
  State& state = ctx.state;
  Host& host = ctx.host;
  FileList& list = state.save_files;
  host.ClearDoorEntered();
  const int slot = CurrentSlot(list);
  Element& element = ElementAt(state, slot + kFirstSlotElement);
  if (written < 0) {
    if (state.container_data_empty) {
      host.Settings().container_empty = (state.backup_main_setting & 1) != 0;
    }
    host.ZeroSummary(slot);
    host.SetSummaryStatus(slot, kSlotTemporary);
    element.save_location = 0;
    host.RestoreSaveImage();
    host.SetProgressCounter(0);
    RestoreSettings(host, state.save_settings_backup);
    host.SetCardMessage(kTextSaveFailed);
  } else {
    host.SetDataNotSaved(0);
    host.SetProgressCounter(kCompleteCounter);
    host.LoadWrittenSummary(slot);
    element.save_location = host.Summary(slot).save_location;
    host.PlaySoundEffect(kFileOperationComplete);
    list.result = 1;
    host.SetCardMessage(kTextSaved);
  }
  list.step = kSaveLeaveWithTimer;
}
// The card check after a file is picked: the file is read, or the list
// waits to leave.
void StartLoad(Context& ctx) {
  FileList& list = ctx.state.load_files;
  const int checked = CheckCardStep(ctx, 0);
  if (checked == kMaskedPending) {
    return;
  }
  if (checked > kMaskedPending) {
    ctx.host.ReadSaveStep((CurrentSlot(list) + 1) |
                          ((list.port - 1) << kPortShift) | kReadRequestFlag);
    list.step = kLoadApply;
    ctx.host.SetCardMessage(kTextLoading);
  } else {
    list.step = kLoadLoaded;
  }
}

// A finished read: a valid file is applied and settles before the list
// leaves; a failed or corrupt one says why. The play time is kept to put
// back once the list closes.
void ApplyLoadedFile(Context& ctx, int read) {
  State& state = ctx.state;
  Host& host = ctx.host;
  FileList& list = state.load_files;
  host.SetProgressCounter(0);
  list.leave_timer = 0;
  if (read < 0) {
    host.SetCardMessage(kTextLoadFailed);
  } else {
    switch (host.ValidateAndApplyLoadedSave(1)) {
      case kLoadValid:
        host.SetProgressCounter(kCompleteCounter);
        host.PlaySoundEffect(kFileOperationComplete);
        list.leave_timer = kLoadSettleTicks;
        list.result = 1;
        host.SetCardMessage(kTextLoaded);
        break;
      case kLoadCorrupt:
        host.SetCardMessage(kTextFileCorrupt);
        break;
      default:
        break;
    }
  }
  state.load_time_backup = host.PlayTime();
  list.step = kLoadLoaded;
}

void StartSlide(Element& element, ElementState state, std::int16_t target) {
  element.state = static_cast<std::uint8_t>(state);
  element.target = target;
}

// The picker's port; a port whose pair lies outside the cards is refused
// and the picker returns.
void InitCardPicker(Host& host, CardPicker& picker, int init_port) {
  picker.port = static_cast<std::uint8_t>(init_port);
  host.SetCardMessage(kTextChecking);
  picker.step = kCardSlideOut;
  if (picker.port > kElementPairSum) {
    host.Refuse(
        std::format("memory card port {} has no card element", picker.port));
    picker.step = kCardReturn;
  }
}

// The picked card slides to the side and the other off the screen.
void SlideCardsOut(State& state, std::uint8_t port) {
  Element& chosen = ElementAt(state, port);
  StartSlide(chosen, ElementState::kAnimateX, kChosenCardX);
  chosen.inner_blend = 1;
  StartSlide(ElementAt(state, kElementPairSum - port), ElementState::kAnimateX,
             kOffScreenX);
}

void SlideCardsAway(State& state) {
  for (int id = 1; id <= kLowerCard; ++id) {
    StartSlide(ElementAt(state, id), ElementState::kAnimateX, kOffScreenX);
  }
}

using ListUpdate = int (*)(Context&, int);

// The start and the steps both pickers share: what the picker returns, or
// none for the steps that differ.
std::optional<int> StepCardPicker(Context& ctx, CardPicker& picker,
                                  int init_port, ListUpdate update_list) {
  State& state = ctx.state;
  if (init_port != 0) {
    InitCardPicker(ctx.host, picker, init_port);
    return 0;
  }
  switch (picker.step) {
    case kCardSlideOut:
      SlideCardsOut(state, picker.port);
      picker.step = kCardSlideUp;
      return 0;
    case kCardSlideUp:
      if (AreAnimationsComplete(state)) {
        if (picker.port == kLowerCard) {
          StartSlide(ElementAt(state, kLowerCard), ElementState::kAnimateY,
                     kRaisedCardY);
        }
        picker.step = kCardStartEvents;
      }
      return 0;
    case kCardLeave:
      if (LeavePressed(ctx.host)) {
        Play(ctx.host, MenuSound::kLeave);
        SlideCardsAway(state);
        picker.step = kCardReturn;
      }
      return 0;
    case kCardReturn:
      return AreAnimationsComplete(state) ? -1 : 0;
    case kCardList: {
      const int result = update_list(ctx, 0);
      if (result < 0) {
        SlideCardsAway(state);
        picker.step = kCardReturn;
        return 0;
      }
      return result > 0 ? 1 : 0;
    }
    default:
      return std::nullopt;
  }
}

// _selectSaveMemoryCard's readiness events: a ready card is scanned, a
// missing one says so and an unformatted one lists five empty slots.
void PollSaveCard(Context& ctx) {
  CardPicker& picker = ctx.state.save_card;
  Host& host = ctx.host;
  switch (host.AdvanceCardReadiness(0) & kReadinessMask) {
    case kReadinessReady:
      picker.step = kCardScan;
      break;
    case kReadinessTimeout:
      picker.step = kCardLeave;
      host.SetCardMessage(kTextInsertError);
      break;
    case kReadinessUnformatted:
      for (int slot = 0; slot < static_cast<int>(kSaveSlots); ++slot) {
        host.ZeroSummary(slot);
        host.SetSummaryStatus(slot, kSlotAvailable);
      }
      host.ClearCardDirectory();
      UpdateSaveFiles(ctx, picker.port);
      picker.step = kCardList;
      break;
    default:
      break;
  }
}

// What a picker's scan needs: the status a slot must reach, the message
// when none does and the list it opens.
struct CardScan {
  std::uint32_t required = kSlotAvailable;
  std::uint16_t empty_text = 0;
  ListUpdate update_list = nullptr;
};

[[nodiscard]] bool AnySlotReaches(Host& host, std::uint32_t required) {
  for (int slot = 0; slot < static_cast<int>(kSaveSlots); ++slot) {
    if (host.Summary(slot).status >= required) {
      return true;
    }
  }
  return false;
}

void ScanCard(Context& ctx, CardPicker& picker, const CardScan& scan) {
  Host& host = ctx.host;
  if (host.ScanSaveDirectory(picker.port) != 0) {
    host.SetCardMessage(kTextLoadFailed);
    picker.step = kCardLeave;
  } else if (!AnySlotReaches(host, scan.required)) {
    host.SetCardMessage(scan.empty_text);
    picker.step = kCardLeave;
  } else {
    scan.update_list(ctx, picker.port);
    picker.step = kCardList;
  }
}

bool BindGameOverAssets(Host& host, GameOverScreen& screen) {
  if (!screen.pending_image) {
    host.Refuse("Game Over binding without its image");
    return false;
  }
  const auto& image = *screen.pending_image;
  if (!Content::IsMenuImage(image, Content::kGameOverImage)) {
    host.Refuse("invalid Game Over choice image or palette");
    return false;
  }
  auto texture = Render::TextureInstance::Create(
      std::make_shared<Content::NativeImage>(image));
  if (!texture) {
    host.Refuse(texture.error());
    return false;
  }
  screen.artwork =
      std::make_shared<Render::TextureInstance>(*std::move(texture));
  std::ranges::copy(image.palettes[0], screen.continue_palette.begin());
  std::ranges::copy(image.palettes[1], screen.title_palette.begin());
  std::ranges::copy(image.palettes[kGlowTextRow], screen.glow_palette.begin());
  return true;
}

// The picked option: the screen darkens under a subtracted tile until it is
// black, then the display is masked and the option returned (from 1).
int FadeOutGameOver(Host& host, GameOverChoices& choices) {
  auto fade = Render::SolidRectangle(
      kFadeTile, Word(choices.color1 + kChoiceBright) * kFadeTileColorStep);
  fade.material.solid_blend = Render::BlendMode::kSubtract;
  fade.material.semi_transparent = true;
  host.GameOverOverlay(std::span(&fade, 1));
  choices.color1 += kChoiceFadeStep;
  if (choices.color1 == 0) {
    host.SetDisplayMask(false);
    return choices.option + 1;
  }
  return 0;
}

// The chosen option glows up over four steps, then pulses down to rest
// while the other one's glow fades.
void GlowChoice(GameOverChoices& choices) {
  const bool first = choices.option == 0;
  std::int32_t& blend = first ? choices.blend1 : choices.blend2;
  std::int32_t& color = first ? choices.color2 : choices.color3;
  std::int32_t& other_color = first ? choices.color3 : choices.color2;
  std::int32_t& other_blend = first ? choices.blend2 : choices.blend1;
  if (blend < kGlowSteps) {
    color = blend * kGlowColorStep;
    blend = std::min(blend + kGlowBlendStep, kGlowSteps);
  } else {
    color = color >= kGlowPulseFloor ? color - kGlowColorStep : kGlowRest;
    other_color =
        other_color < kGlowColorStep ? 0 : other_color - kGlowColorStep;
  }
  if (other_blend != 0) {
    --other_blend;
  }
}

// Start or Circle picks the option and fades the music (true); Select and
// up or down switch it.
bool GameOverInput(Host& host, GameOverChoices& choices) {
  const std::uint32_t pressed = host.Input().pressed;
  if ((pressed & (kPadStart | kPadCircle)) != 0) {
    Play(host, MenuSound::kSelect);
    host.FadeMusicSlotVolume(kGameOverMusicSlot, 0, kMusicFadeFrames);
    choices.color1 = -kChoiceBright;
    return true;
  }
  if ((pressed & (kPadSelect | kPadUpDown)) != 0) {
    Play(host, MenuSound::kChange);
    choices.option = 1 - choices.option;
  }
  GlowChoice(choices);
  return false;
}

void DrawChoices(Host& host, const GameOverScreen& screen) {
  if (!screen.artwork) {
    host.Refuse("Game Over choices without bound artwork");
    return;
  }
  const auto& choices = screen.choices;
  const std::array levels{choices.color1, choices.color1, choices.color2,
                          choices.color3};
  std::array<Render::DrawPolygon, levels.size()> draws;
  for (std::size_t i = 0; i < draws.size(); ++i) {
    const bool glow = i >= kChoices.size();
    const auto row = glow ? kGlowPalette : static_cast<std::uint32_t>(i);
    if (!glow) {
      if (auto result =
              screen.artwork->UpdatePalette(row, 0, choices.clut.at(i));
          !result) {
        host.Refuse(result.error());
        return;
      }
    }
    const auto area = kChoices.at(i % kChoices.size());
    draws.at(i) = Render::TextureRectangle(
        {screen.artwork, row}, area,
        {.v = static_cast<std::uint16_t>(i * kChoiceHeight)},
        Word(levels.at(i)) * kGrayChannels, glow);
  }
  host.GameOverOverlay(draws);
}

void RestartIntro(Host& host, GameOverScreen& screen, int action) {
  using Result = VS::Save::MemoryCard::IntroSnapshotResult;
  switch (host.LoadIntroSnapshotStep(action)) {
    case Result::kPending:
      screen.step = kGameOverRestartIntro;
      return;
    case Result::kRejected:
      host.Refuse("Intro checkpoint failed; returning to title");
      screen.delay = 0;
      screen.step = kGameOverToTitle;
      return;
    case Result::kApplied:
      screen.step = kGameOverFinished;
      RestoreSettings(host, screen.settings);
      host.SetDifficulty(static_cast<std::uint8_t>(screen.difficulty));
      host.FreeMusicSlot(kGameOverMusicSlot);
      host.SetSoundOutput(host.CurrentSoundOutput());
      host.SetGameOver(false);
      host.EnterBattle();
      return;
  }
}

// The option once the screen is black: the title, the intro again while it
// has not been cleared, or the file menu.
void GameOverChosen(Context& ctx, GameOverScreen& screen) {
  const int option = UpdateGameOverChoices(ctx, screen, false);
  if (option == 0) {
    return;
  }
  screen.artwork.reset();
  screen.delay = kGameOverResetDelay;
  if (option == kTitleOption) {
    screen.step = kGameOverToTitle;
    return;
  }
  const GameFlags flags = ctx.host.Flags();
  if (Word(flags.intro_state - 1) < 2 && flags.clear_count == 0) {
    RestartIntro(ctx.host, screen, flags.intro_state);
  } else {
    screen.step = kGameOverOpenFiles;
  }
}

// The game-over load list: a loaded file enters the battle, a cancel returns
// to the title.
void GameOverFileMenu(Context& ctx, GameOverScreen& screen) {
  Host& host = ctx.host;
  host.SetDisplayMask(true);
  const int option = host.UpdateDataLoadMenu(0);
  if (option == 0) {
    DrawBackground(host);
    DrawFrame(ctx);
    return;
  }
  host.ReleaseMenuResources();
  host.SetDisplayMask(false);
  if (option < 0) {
    screen.delay = 1;
    screen.step = kGameOverToTitle;
    return;
  }
  host.FreeMusicSlot(kGameOverMusicSlot);
  host.SetGameOver(false);
  host.EnterBattle();
}
bool SlideInContainerRow(Context& ctx, int choice) {
  namespace role = Content::text::menu7_prg::container::index;
  const auto id = Content::kStoragePromptIds.at(choice == 0 ? role::kYesOption
                                                            : role::kNoOption);
  auto* row =
      ctx.host.SetContainerChoice({.row = kContainerYesRow + choice,
                                   .x = kScreenWidth,
                                   .y = kChoiceRowTop + (choice * kPromptPitch),
                                   .w = kPromptWidth,
                                   .background_width = 0},
                                  id);
  if (!row) {
    ctx.host.Refuse(std::format("cannot display container choice {}", id));
    ctx.host.ClearMenuExcept(Framework::kNoRow);
    ctx.state.container_option = -1;
    ctx.state.container_step = kContainerReturn;
    return false;
  }
  row->state = Framework::RowState::kSlideX;
  row->target0 = kChoiceRowTarget;
  return true;
}

// _promptYesNo's input: Triangle is refused unless it may cancel; Circle on
// yes accepts (1), anything else leaves (-1).
void ContainerInput(Context& ctx) {
  State& state = ctx.state;
  Host& host = ctx.host;
  const int option = state.container_option;
  host.MenuItem(kContainerYesRow + option).selected = 1;
  host.MenuItem(kContainerNoRow - option).selected = 0;
  const Framework::Buttons buttons = host.Input();
  std::uint32_t pressed = buttons.pressed;
  if (state.container_cancel_with_menu == 0 && (pressed & kPadTriangle) != 0) {
    pressed &= ~kPadTriangle;
    Play(host, MenuSound::kInvalid);
  }
  if ((pressed & kConfirmButtons) != 0) {
    if (option != 0 || (pressed & kCancelButtons) != 0) {
      Play(host, MenuSound::kLeave);
      host.ClearMenuExcept(Framework::kNoRow);
      state.container_option = -1;
    } else {
      Play(host, MenuSound::kSelect);
      host.ClearMenuExcept(0);
      state.container_option = 1;
    }
    state.container_step = kContainerReturn;
    return;
  }
  state.container_cursor = static_cast<std::uint8_t>(host.DrawMainMenuCursor(
      state.container_cursor, option + kContainerCursorBase));
  if ((buttons.repeat & kPadUpDown) != 0) {
    Play(host, MenuSound::kChange);
    state.container_option = 1 - option;
  }
}

// vs_menu7_dataMenu's rows: save and load, the save row disabled without a
// save point or while saving is off.
void CreateDataRows(Context& ctx, std::uint8_t& step) {
  Host& host = ctx.host;
  std::array<Framework::RowText, kDataRowCount> strings{};
  std::array<int, kDataRowCount> row_types{};
  for (std::size_t row = 0; row < kDataRowCount; ++row) {
    if (!Message(host, row * 2) || !Message(host, kTextSaveDisabled)) return;
    strings[row].name_id = Content::kCardTextIds.at(row * 2);
    strings[row].help_id = Content::kCardTextIds.at(kTextSaveDisabled);
  }
  host.SetSaveLocationId(host.CurrentSavePointId());
  if (host.SaveLocationId() == 0 || host.Flags().save_disabled != 0) {
    row_types[0] |= 1;
  }
  const std::uint8_t memory = host.CursorMemory();
  if (step != kDataLoadWait) {
    host.SetCursorMemory(1);
  }
  host.CreateMenuRows(strings, row_types, kDataRowInfo);
  host.SetCursorMemory(memory);
  host.SetFieldRendering(false);
  step = kDataSelect;
}

// The picked row opens its file screen; a cancel closes the menu; while
// saving is off the save row's caution is shown.
void DataMenuSelect(Context& ctx, std::uint8_t& step) {
  Host& host = ctx.host;
  const int row = host.SelectedRow() + 1;
  if (row > 0) {
    host.ClearMenuExcept(kKeepRow);
    ResetElements(ctx);
    switch (row) {
      case 1:
        step = kDataSaveOpen;
        break;
      case 2:
        step = kDataLoadOpen;
        break;
      default:
        break;
    }
  } else if (row < 0) {
    host.SetFieldRendering(true);
    host.ClearMenuExcept(Framework::kNoRow);
    step = row == kCancelToMenuRow ? kDataCloseToMenu : kDataClose;
  } else if (host.SaveLocationId() != 0 && host.Flags().save_disabled != 0 &&
             host.HighlightedRow() == 0) {
    host.InitInformationBox(Framework::InformationHeader::kCaution);
    host.SetInformationBoxState(kInformationBoxShown);
  } else {
    host.SetInformationBoxState(0);
  }
}

// The load screen: a cancel brings the rows back and a loaded file enters
// the battle.
void DataMenuLoad(Context& ctx, std::uint8_t& step) {
  Host& host = ctx.host;
  const int result = host.UpdateDataLoadMenu(0);
  if (result < 0) {
    step = kDataRows;
    return;
  }
  if (result > 0) {
    host.ClearScreen();
    host.ReleaseMenuResources();
    step = kDataClosed;
    host.EnterBattle();
    return;
  }
  DrawFrame(ctx);
}

// _saveScreenConfirmation's input: Cross is refused, Circle returns the
// option (1 yes, 2 no), up and down switch it.
void ReminderInput(TitleHost& host, State& state) {
  const int confirm = state.reminder_confirm;
  host.SetElementSelected(confirm, true);
  host.SetElementSelected(kElementPairSum - confirm, false);
  const Framework::Buttons buttons = host.Input();
  if ((buttons.pressed & kPadCross) != 0) {
    host.PlaySound(MenuSound::kInvalid);
  }
  if ((buttons.pressed & kPadCircle) != 0) {
    host.PlaySound(confirm == 1 ? MenuSound::kSelect : MenuSound::kLeave);
    host.SetCursorPosition(0);
    for (int id = 1; id < kElementPairSum; ++id) {
      host.AnimateElement(id, ElementState::kAnimateX, kOffScreenX);
    }
    state.reminder_step = kReminderReturn;
    return;
  }
  if ((buttons.repeat & kPadUpDown) != 0) {
    host.PlaySound(MenuSound::kChange);
    state.reminder_confirm =
        static_cast<std::uint8_t>(kElementPairSum - confirm);
  }
  host.SetCursorPosition(Packed(
      PackXy(kReminderCursorX,
             ((state.reminder_confirm + kReminderCursorRow) * kPromptPitch) +
                 kPromptCursorTop)));
}

// getTPage for the hidden buffer's 16-bit page at `x`, blended by
// subtraction.
}  // namespace

// decomp: MENU7.PRG drawSaveInfoUI (src/MENU/memcard.h:1123; was
// _drawSaveInfoUI)
void DrawSummaryLabel(Host& host, std::int32_t position, Label label) {
  const auto index = static_cast<std::size_t>(label);
  if (index >= kLabelCount) {
    host.Refuse(std::format("file summary label {} lies outside the {} labels",
                            index, kLabelCount));
    return;
  }
  DrawIcon(host, Word(position), kLabels.at(index));
}

// decomp: MENU7.PRG drawInteger (src/MENU/memcard.h:1140; was _renderInteger)
// decomp: TITLE.PRG drawInteger (src/MENU/memcard.h:1140; was _drawInteger)
// A zero divisor draws nothing; the original divided by it.
void DrawInteger(DrawTarget& target, std::int32_t position, std::uint32_t value,
                 std::uint32_t divisor) {
  if (divisor == 0) {
    return;
  }
  std::uint32_t xy = Word(position);
  do {
    DrawIcon(target, xy,
             {static_cast<std::uint16_t>((value / divisor) * kDigitWidth), 0,
              kDigitWidth, kDigitHeight, kDigitPalette});
    value %= divisor;
    divisor /= kDecimalBase;
    xy += kDigitAdvance;
  } while (divisor != 0);
}

// decomp: MENU7.PRG countDigits (src/MENU/memcard.h:1154; was _countDigits)
// decomp: TITLE.PRG countDigits (src/MENU/memcard.h:1154; was _countDigits)
int DecimalDigitCount(int value) noexcept {
  int digits = 0;
  do {
    value /= kDecimalBase;
    ++digits;
  } while (value != 0);
  return digits;
}

// decomp: MENU7.PRG drawHPMP (src/MENU/memcard.h:1171; was _drawHPMP)
// More than three digits in either value is refused after the bar and the
// label; the original read past its divisor table.
void DrawHpMpSummary(Host& host, std::int32_t position, Stat stat,
                     std::uint32_t current, std::uint32_t max) {
  const std::uint32_t fill =
      max != 0 ? ((current * kBarSteps) + max - 1) / max : 0;
  DrawHpMpBar(host, Word(position), fill,
              stat != Stat::kHp ? kMpColor : kHpColor);
  const auto current_digits =
      static_cast<std::size_t>(DecimalDigitCount(static_cast<int>(current)));
  const auto max_digits =
      static_cast<std::size_t>(DecimalDigitCount(static_cast<int>(max)));
  const std::uint32_t bar = Word(position) + 1;
  DrawSummaryLabel(host, Packed(bar - 1),
                   static_cast<Label>(static_cast<int>(stat) +
                                      static_cast<int>(Label::kHp)));
  if (current_digits >= kDigitDivisors.size() ||
      max_digits >= kDigitDivisors.size()) {
    host.Refuse(std::format(
        "file summary stat {} / {} has more digits than the divisor table",
        current, max));
    return;
  }
  std::uint32_t xy =
      bar -
      Word((static_cast<int>(current_digits) * kDigitPitch) - kValueRightEdge) -
      Word(static_cast<int>(max_digits) * kMaxDigitPitch);
  std::uint32_t divisor = kDigitDivisors[current_digits];
  do {
    DrawIcon(host, xy - kLargeDigitRaise,
             {static_cast<std::uint16_t>(
                  ((current / divisor) << kLargeDigitShift) + kLargeDigitU),
              0, kLargeDigitWidth, kLargeDigitHeight, kDigitPalette});
    current %= divisor;
    divisor /= kDecimalBase;
    xy += kLargeDigitAdvance;
  } while (divisor != 0);
  DrawSummaryLabel(host, Packed(xy + kDotOffset), Label::kDot);
  DrawInteger(host, Packed(xy + kMaxValueOffset), max,
              kDigitDivisors[max_digits]);
}

// decomp: MENU7.PRG fileProcessingAnim (src/MENU/memcard.h:1254; was
// _fileProcessingAnim)
void DrawTransferProgress(Context& context, std::int32_t x, std::int32_t y) {
  std::uint32_t left = Word(x) - kTransferTrail;
  left = std::max(left, kTransferLeftLimit);
  std::uint32_t right = Word(x);
  const std::uint32_t top = Word(y);
  std::uint32_t color1 = 0;
  std::uint32_t color2 = context.state.is_saving ? kSaveColor : kLoadColor;
  for (int band = 0; band < 2; ++band) {
    Translucent(
        context.host,
        Gradient(Area(left | top, Core::Math::WrapSigned16(right - left),
                      kTransferHeight),
                 color1, color2),
        Render::BlendMode::kAdd);
    left = right;
    right += kTransferStep;
    color1 = color2;
    color2 = 0;
  }
}

// decomp: MENU7.PRG fileProcessingCompleteAnim (src/MENU/memcard.h:1301; was
// _fileProcessingCompleteAnim)
void DrawTransferComplete(Context& context, std::int32_t colour,
                          std::int32_t y) {
  const std::uint32_t base = Word(colour);
  std::uint32_t color0 =
      context.state.is_saving
          ? base + (base << kSaveColorShift)
          : (base - Word(colour >> kLoadColorShift)) + (base << kByteShift);
  std::uint32_t color1 = 0;
  std::uint32_t top = Word(y);
  Translucent(context.host,
              Render::SolidRectangle(
                  Area(top | kCompleteLeft, kCompleteRight - kCompleteLeft,
                       kTransferHeight),
                  color0),
              Render::BlendMode::kAdd);
  for (int band = 0; band < 2; ++band) {
    const auto fade_top = top + PackXy(0, -kCompleteFadeHeight);
    Translucent(
        context.host,
        Gradient(Area(fade_top | kCompleteLeft, kCompleteRight - kCompleteLeft,
                      kCompleteFadeHeight),
                 color1, color0, true),
        Render::BlendMode::kAdd);
    top += kCompleteBandStep;
    color1 = color0;
    color0 = 0;
  }
}

// decomp: MENU7.PRG initFileMenu (src/MENU/memcard.h:1349; was _initFileMenu)
void ResetElements(Context& context) {
  context.host.SetCardMessage(std::nullopt);
  context.state.cursor_color = 0;
  context.host.SetCursorPosition(0);
  context.host.SetProgressCounter(0);
  context.state.screen_fade = 0;
  context.host.SetTransferTarget(kTransferTargetReset);
  context.state.elements.fill(Element{});
}

// decomp: MENU7.PRG initFileMenuElement (src/MENU/memcard.h:1365; was
// _initFileMenuElement)
Element* InitializeElement(Context& context, int id, std::uint32_t position,
                           std::uint32_t size,
                           std::span<const Content::TextToken> text) {
  if (!ValidElement(id)) {
    context.host.Refuse(
        std::format("file menu element {} lies outside the {} elements", id,
                    kElementCount));
    return nullptr;
  }
  Element& element = ElementAt(context.state, id);
  element = Element{};
  element.state = static_cast<std::uint8_t>(ElementState::kStatic);
  element.slot_id = kNoFileSlot;
  element.x = static_cast<std::int16_t>(position & kHalfwordMask);
  element.y = static_cast<std::int16_t>(position >> kHalfwordShift);
  element.w = static_cast<std::int16_t>(size & kHalfwordMask);
  element.h = static_cast<std::int16_t>(size >> kHalfwordShift);
  element.text.assign(text.begin(), text.end());
  return &element;
}

// decomp: MENU7.PRG clearFileMenuElement (src/MENU/memcard.h:1406; was
// _clearFileMenuElement)
void ClearElement(Context& context, int id) {
  if (!ValidElement(id)) {
    context.host.Refuse(
        std::format("file menu element {} lies outside the {} elements", id,
                    kElementCount));
    return;
  }
  ElementAt(context.state, id) = Element{};
}

// decomp: MENU7.PRG fileMenuElementsActive (src/MENU/memcard.h:1414; was
// _fileMenuElementsActive)
bool AreAnimationsComplete(const State& state) {
  return std::ranges::all_of(state.elements, [](const Element& element) {
    return element.state < static_cast<std::uint8_t>(ElementState::kAnimateX);
  });
}

// decomp: MENU7.PRG printCharacter (src/MENU/memcard.h:1426; was
// _printCharacter) A glyph past the width table draws nothing and keeps x; the
// original read past the table.
int DrawGlyph(TextTarget& target, std::uint32_t glyph, int x, int y, int clut) {
  if ((glyph >> kByteShift) == kSpacingGlyphPage) {
    return x + static_cast<int>(glyph & kByteMask);
  }
  const auto widths = target.GlyphAdvances();
  if (glyph >= kGlyphCount || glyph >= widths.size()) {
    return x;
  }
  if (glyph != kGlyphSpace) {
    target.Sprite(
        {.sheet = FileSheet::kGlyphs,
         .area = Area(PackXy(x, y), kGlyphCell, kGlyphCell),
         .u = static_cast<std::uint16_t>((glyph % kGlyphColumns) * kGlyphCell),
         .v = static_cast<std::uint16_t>((glyph / kGlyphColumns) * kGlyphCell),
         .palette = kGlyphPalette + Word(clut)});
  }
  return x + widths[glyph];
}

// decomp: MENU7.PRG findCurrentSave (src/MENU/memcard.h:1474; was
// _findCurrentSave)
int FindCurrentDataSaveStep(Context& context, bool init) {
  if (init) {
    context.state.data_save_search = {};
    return 0;
  }
  return StepSaveSearch(context.host, context.state.data_save_search,
                        &context.host);
}

// decomp: MENU7.PRG memcardMaskedHandler (src/MENU/memcard.h:1542; was
// maskedHandler)
int CheckCardStep(Context& context, int port_mask) {
  CardHost& host = context.host;
  if (port_mask != 0) {
    host.AdvanceCardReadiness(port_mask & kReadinessMask);
    context.state.card_mask =
        static_cast<std::uint8_t>(port_mask >> kEventMaskShift);
    return kMaskedPending;
  }
  const int event = host.AdvanceCardReadiness(0);
  if (event == kReadinessPending) {
    return kMaskedPending;
  }
  switch (event & context.state.card_mask) {
    case kReadinessReady:
      return kMaskedComplete;
    case kReadinessTimeout:
      host.SetCardMessage(kTextInsertError);
      break;
    case kReadinessUnformatted:
      host.SetCardMessage(kTextNoData);
      break;
    default:
      host.SetCardMessage(kTextRemoved);
      break;
  }
  return kMaskedError;
}

// decomp: MENU7.PRG printString (src/MENU/memcard.h:1577; was _printString)
// decomp: TITLE.PRG printString (src/MENU/memcard.h:1577; was _printString)
void DrawText(TextTarget& target, std::uint8_t& arrow,
              const Content::CardMessage& message, int x, int y, int clut) {
  DrawRun(target, message.text, x, y, clut, message.confirm ? &arrow : nullptr);
}

void DrawLabel(TextTarget& target, std::span<const Content::TextToken> text,
               int x, int y, int clut, int right) {
  DrawRun(target, text, x, y, clut, nullptr, right);
}

// decomp: MENU7.PRG intepolateMenuItemBgColour (src/MENU/memcard.h:1640; was
// _intepolateMenuItemBgColour) decomp: TITLE.PRG intepolateMenuItemBgColour
// (src/MENU/memcard.h:1640; was _intepolateMenuItemBgColour)
std::optional<std::uint32_t> ElementBackgroundColor(
    std::uint32_t outer, std::uint32_t inner) noexcept {
  std::uint32_t color1 = 0;
  std::uint32_t color2 = 0;
  if (inner <= kBlendSteps) {
    color1 = Render::BlendRgb(kLightFrom, kLightTo, inner);
    color2 = Render::BlendRgb(kDarkFrom, kDarkTo, inner);
  } else {
    const std::uint32_t row = (inner >> kFlashRowShift) - kFlashFirstRow;
    if (row >= kFlashLight.size()) {
      return std::nullopt;
    }
    color1 = kFlashLight[row];
    color2 = kFlashDark[row];
  }
  return Render::BlendRgb(color1, color2, outer);
}

// decomp: MENU7.PRG drawFileMenuElement (src/MENU/memcard.h:1667; was
// _drawFileMenuElement)
void DrawElement(Context& context, Element& element) {
  if (element.selected != 0) {
    element.outer_blend = kBlendSteps;
  } else if (element.outer_blend != 0) {
    --element.outer_blend;
  }
  if (element.slot_unavailable != 0) {
    element.outer_blend = 0;
  }
  if (element.slot_id < kSaveSlots &&
      Word(element.y - kSlotListTop) >= kSlotListSpan) {
    return;
  }
  const std::uint8_t inner = element.inner_blend;
  const std::optional<std::uint32_t> light =
      ElementBackgroundColor(kBlendSteps - element.outer_blend, inner);
  const std::optional<std::uint32_t> dark =
      ElementBackgroundColor(element.outer_blend, inner);
  if (!light || !dark) {
    context.host.Refuse(std::format(
        "file menu element blend {} lies past the colour tables", inner));
    return;
  }
  if ((inner & kBlendStepMask) != 0) {
    element.inner_blend = static_cast<std::uint8_t>(inner + 1);
  }
  DrawElementBox(context.host, element, *light, *dark);
  DrawRun(context.host, element.text, element.x + kTextIndent, element.y, 0,
          nullptr);
  if (element.slot_id < kSaveSlots) {
    DrawSlot(context, element);
  }
}

// decomp: MENU7.PRG drawFileMenu (src/MENU/memcard.h:1854; was _drawFileMenu)
void DrawFrame(Context& context) {
  Host& host = context.host;
  host.Sprite({.sheet = FileSheet::kBackground,
               .area = kFooter,
               .v = kFooter.y,
               .palette = 0});
  for (Element& element : context.state.elements) {
    const auto state = static_cast<ElementState>(element.state);
    AnimateElement(element, state);
    if (state != ElementState::kInactive) {
      DrawElement(context, element);
    }
  }
  DrawFrameEdges(host);
  DrawFrameFooter(context);
}

FileSprite Thumbnail(int location, Render::ScreenRect area, int blend) {
  const int column = location < 0 ? 0 : 1 + location / kImagesPerColumn;
  const int row = location < 0 ? ~location : location % kImagesPerColumn;
  return {.sheet = FileSheet::kLocations,
          .area = area,
          .u = static_cast<std::uint16_t>(column * kThumbnailWidth),
          .v = static_cast<std::uint16_t>(row * kThumbnailHeight),
          .palette = Word(location) < kLocationsPerPalette ? 0U : 1U,
          .brightness = static_cast<std::uint8_t>(
              Render::kInterfaceNeutral - (kBlendSteps - blend) * kDimStep)};
}

// decomp: MENU7.PRG drawFileMenuBg (src/MENU/memcard.h:1981; was
// _drawFileMenuBg) decomp: TITLE.PRG drawFileMenuBg (src/MENU/memcard.h:1981;
// was _drawFileMenuBg)
void DrawBackground(DrawTarget& target) {
  target.Sprite(
      {.sheet = FileSheet::kBackground, .area = kBackground, .palette = 0});
}

// decomp: MENU7.PRG promptConfirm (src/MENU/promptConfirm.h:14; was
// _promptConfirm)
int UpdateConfirmation(Context& context, bool init) {
  State& state = context.state;
  if (init) {
    state.confirmation_cancelled = 1;
    state.confirmation_step = kConfirmationYes;
    return 0;
  }
  switch (state.confirmation_step) {
    case kConfirmationYes:
    case kConfirmationNo: {
      const int row = state.confirmation_step;
      const auto* message = Message(
          context.host, kIndexYesIndent + static_cast<std::size_t>(row));
      if (!message) return -1;
      Element* element = InitializeElement(
          context, kFirstPromptElement + row,
          PackXy(-kPromptWidth, (row * kPromptPitch) + kPromptTop),
          PackXy(kPromptWidth, kPromptHeight), message->text);
      if (element != nullptr) {
        element->state = static_cast<std::uint8_t>(ElementState::kAnimateNegX);
        element->target = 0;
      }
      ++state.confirmation_step;
      break;
    }
    case kConfirmationWait:
      state.confirmation_step += AreAnimationsComplete(state) ? 1 : 0;
      break;
    case kConfirmationInput:
      return ConfirmationInput(context);
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG promptOverwrite (src/MENU/promptConfirm.h:83; was
// _promptOverwrite)
int UpdateOverwritePrompt(Context& context, bool init) {
  State& state = context.state;
  if (init) {
    state.overwrite_initialized = true;
    context.host.SetCardMessage(kTextOverwritePrompt);
    UpdateConfirmation(context, true);
    state.overwrite_step = 0;
    return 0;
  }
  if (state.overwrite_step == 0) {
    state.overwrite_result = UpdateConfirmation(context, false);
    if (state.overwrite_result != 0) {
      state.overwrite_step = 1;
    }
  } else if (state.overwrite_step == 1 && AreAnimationsComplete(state)) {
    return state.overwrite_result;
  }
  return 0;
}

// decomp: MENU7.PRG promptFormat (src/MENU/promptConfirm.h:119; was
// _promptFormat)
int UpdateFormatPrompt(Context& context, int init_port) {
  State& state = context.state;
  Host& host = context.host;
  if (init_port != 0) {
    state.format_port = static_cast<std::uint8_t>(init_port);
    host.SetCardMessage(kTextFormatPrompt);
    UpdateConfirmation(context, true);
    state.format_step = kFormatConfirm;
    return 0;
  }
  switch (state.format_step) {
    case kFormatConfirm: {
      const int choice = UpdateConfirmation(context, false);
      if (choice < 0) {
        host.SetCardMessage(kTextFormatCancelled);
        return -1;
      }
      if (choice != 0) {
        state.format_step = kFormatStartEvents;
      }
      return 0;
    }
    case kFormatStartEvents:
      if (AreAnimationsComplete(state)) {
        host.AdvanceCardReadiness(state.format_port);
        state.format_step = kFormatEvents;
      }
      return 0;
    case kFormatEvents: {
      const int event = host.AdvanceCardReadiness(0);
      if (event == kReadinessPending) {
        return 0;
      }
      if (event == kReadinessUnformatted) {
        state.format_step = kFormatCard;
        host.SetCardMessage(kTextFormatting);
        return 0;
      }
      host.SetCardMessage(event == kReadinessTimeout ? kTextInsertError
                                                     : kTextRemoved);
      return -1;
    }
    case kFormatCard:
      if (host.FormatCard((state.format_port - 1) * kSlotsPerPort) == 0) {
        host.SetCardMessage(kTextFormatFailed);
        return -1;
      }
      return 1;
    default:
      return 0;
  }
}
// decomp: MENU7.PRG showSaveFilesMenu (src/MENU/showSaveFilesMenu.h:20; was
// _showSaveFilesMenu)
int UpdateSaveFiles(Context& context, int init_port) {
  Host& host = context.host;
  FileList& list = context.state.save_files;
  if (init_port != 0) {
    list.port = static_cast<std::uint8_t>(init_port);
    auto slot = static_cast<std::uint8_t>(host.FindMatchingSaveSlot());
    if (slot != 0) {
      --slot;
    }
    PlaceListCursor(host, list, slot);
    list.result = -1;
    list.leave_timer = 0;
    list.step = kSaveInit;
    return 0;
  }
  switch (list.step) {
    case kSaveInit:
      InitializeSlotList(context, kSlotAvailable);
      list.step = kSaveInput;
      [[fallthrough]];
    case kSaveInput:
      SaveListInput(context);
      break;
    case kSaveSlotChosen:
      SaveSlotChosen(context);
      break;
    case kSaveOverwritePrompt: {
      const int answer = UpdateOverwritePrompt(context, false);
      if (answer == 1) {
        CheckCardStep(context, list.port + kEventMaskAll);
        list.step = kSaveOverwriteCheck;
      } else if (answer != 0) {
        list.step = kSaveInput;
      }
      break;
    }
    case kSaveOverwriteCheck:
      CheckOverwrite(context);
      break;
    case kSaveWrite:
      BeginSaveWrite(context);
      break;
    case kSaveValidate: {
      const int written = host.WriteSaveStep(0);
      host.SetProgressCounter(host.ProgressCounter() + 1);
      if (written != 0) {
        FinishSaveWrite(context, written);
      }
      break;
    }
    case kSaveLeaveWithTimer:
      if (list.result == 1) {
        ++list.leave_timer;
      }
      if (!LeavePressed(host) && list.leave_timer != kLeaveTicks) {
        break;
      }
      Play(host, MenuSound::kLeave);
      list.step = kSaveLeave;
      break;
    case kSaveLeave:
      if (host.ProgressCounter() == 0) {
        ClearSlotElements(context);
        return list.result;
      }
      break;
    case kSaveFormat: {
      const int formatted = UpdateFormatPrompt(context, 0);
      if (formatted < 0) {
        list.step = kSaveLeaveError;
      } else if (formatted > 0) {
        CreateFileForSave(context, CurrentSlot(list) + 1);
      }
      break;
    }
    case kSaveLeaveError:
      if (LeavePressed(host)) {
        Play(host, MenuSound::kLeave);
        ClearSlotElements(context);
        return -1;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG selectSaveMemoryCard (src/MENU/selectSaveMemoryCard.h:13;
// was _selectSaveMemoryCard)
int UpdateSaveCard(Context& context, int init_port) {
  CardPicker& picker = context.state.save_card;
  if (const std::optional<int> shared =
          StepCardPicker(context, picker, init_port, UpdateSaveFiles)) {
    return *shared;
  }
  switch (picker.step) {
    case kCardStartEvents:
      if (AreAnimationsComplete(context.state)) {
        context.host.AdvanceCardReadiness(picker.port);
        picker.step = kCardPollEvents;
      }
      break;
    case kCardPollEvents:
      PollSaveCard(context);
      break;
    case kCardScan:
      ScanCard(context, picker,
               {.required = kSlotAvailable,
                .empty_text = kTextCardFull,
                .update_list = UpdateSaveFiles});
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG showLoadFilesMenu (src/MENU/showLoadFilesMenu.h:14; was
// _showLoadFilesMenu)
int UpdateLoadFiles(Context& context, int init_port) {
  State& state = context.state;
  Host& host = context.host;
  FileList& list = state.load_files;
  if (init_port != 0) {
    list.port = static_cast<std::uint8_t>(init_port);
    PlaceListCursor(host, list,
                    static_cast<std::uint8_t>(host.NewestSaveSlot()));
    list.result = -1;
    list.complete_timer = 0;
    list.step = kLoadInit;
    return 0;
  }
  switch (list.step) {
    case kLoadInit:
      InitializeSlotList(context, kSlotInUse);
      list.step = kLoadInput;
      host.SetCardMessage(kTextSelectFile);
      [[fallthrough]];
    case kLoadInput: {
      const Framework::Buttons buttons = host.Input();
      if ((buttons.pressed & kPadCross) != 0) {
        Play(host, MenuSound::kLeave);
        ClearSlotElements(context);
        host.SetCursorPosition(0);
        return -1;
      }
      if (StepListInput(context, list, kSlotInUse, buttons)) {
        list.step = kLoadStart;
      }
      break;
    }
    case kLoadStart:
      StartLoad(context);
      break;
    case kLoadApply: {
      const int read = host.ReadSaveStep(0);
      host.SetProgressCounter(host.ProgressCounter() + 1);
      if (read != 0) {
        ApplyLoadedFile(context, read);
      }
      break;
    }
    case kLoadLoaded:
      if (list.leave_timer != 0) {
        --list.leave_timer;
      }
      if (list.result == 1) {
        ++list.complete_timer;
      }
      if (LeavePressed(host) || list.complete_timer == kLeaveTicks) {
        if (list.result < 0) {
          Play(host, MenuSound::kLeave);
        }
        list.step = kLoadExiting;
      }
      break;
    case kLoadExiting:
      if (list.leave_timer != 0) {
        --list.leave_timer;
        break;
      }
      if (list.result == 1) {
        host.SetPlayTime(state.load_time_backup);
      } else {
        ClearSlotElements(context);
      }
      return list.result;
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG selectLoadMemoryCard (src/MENU/selectLoadMemoryCard.h:13;
// was _selectLoadMemoryCard)
int UpdateLoadCard(Context& context, int init_port) {
  CardPicker& picker = context.state.load_card;
  if (const std::optional<int> shared =
          StepCardPicker(context, picker, init_port, UpdateLoadFiles)) {
    return *shared;
  }
  switch (picker.step) {
    case kCardStartEvents:
      if (AreAnimationsComplete(context.state)) {
        CheckCardStep(context, picker.port + kEventMaskIgnoreNoEvent);
        picker.step = kCardPollEvents;
      }
      break;
    case kCardPollEvents: {
      const int checked = CheckCardStep(context, 0);
      if (checked != kMaskedPending) {
        picker.step = checked < 0 ? kCardLeave : kCardScan;
      }
      break;
    }
    case kCardScan:
      ScanCard(context, picker,
               {.required = kSlotTemporary,
                .empty_text = kTextNoData,
                .update_list = UpdateLoadFiles});
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG initGameOver (src/MENU/MENU7.PRG/260.c:148; was
// _initGameOver) A load polled before it was requested is refused and frees the
// buffer.
int LoadGameOverAssetsStep(Context& context, GameOverScreen& screen,
                           bool begin) {
  using Step = GameOverScreen::ImageStep;
  Host& host = context.host;
  if (begin) {
    screen.pending_image.reset();
    screen.artwork.reset();
    screen.load_step = Step::kRequested;
    return 0;
  }
  switch (screen.load_step) {
    case Step::kRequested: {
      auto image = host.LoadGameOverImage();
      if (!image) {
        host.Refuse(image.error());
        screen.load_step = Step::kIdle;
        return -1;
      }
      screen.pending_image = std::move(*image);
      screen.load_step = Step::kDecoded;
      return 0;
    }
    case Step::kDecoded:
      if (!BindGameOverAssets(host, screen)) {
        screen.pending_image.reset();
        screen.load_step = Step::kIdle;
        return -1;
      }
      screen.load_step = Step::kShown;
      return 0;
    case Step::kShown:
      screen.pending_image.reset();
      screen.load_step = Step::kDone;
      [[fallthrough]];
    case Step::kDone:
      return 1;
    default:
      host.Refuse("Game Over choices polled without starting a load");
      return -1;
  }
}

// decomp: MENU7.PRG setMenuItemClut (src/MENU/MENU7.PRG/260.c:187; was
// _setMenuItemClut)
void BlendGameOverTextClut(std::span<std::uint16_t, kClutColors> clut,
                           int factor,
                           std::span<const std::uint16_t, kClutColors> from,
                           std::span<const std::uint16_t, kClutColors> to) {
  clut[0] = 0;
  for (std::size_t i = 1; i < kClutColors; ++i) {
    const int red = from[i] & kRedMask;
    const int green = from[i] & kGreenMask;
    const int blue = from[i] & kBlueMask;
    const int red_step = ((to[i] & kRedMask) - red) * factor;
    const int green_step = ((to[i] & kGreenMask) - green) * factor;
    const int blue_step = ((to[i] & kBlueMask) - blue) * factor;
    const int blended =
        (((red << kBlendShift) + red_step) & (kRedMask << kBlendShift)) |
        (((green << kBlendShift) + green_step) & (kGreenMask << kBlendShift)) |
        (((blue << kBlendShift) + blue_step) & (kBlueMask << kBlendShift));
    clut[i] = static_cast<std::uint16_t>((blended >> kBlendShift) | kOpaqueBit);
  }
}

// decomp: MENU7.PRG displayGameOverScreen (src/MENU/MENU7.PRG/260.c:228; was
// _displayGameOverScreen)
int UpdateGameOverChoices(Context& context, GameOverScreen& screen, bool init) {
  Host& host = context.host;
  GameOverChoices& choices = screen.choices;
  if (init) {
    choices.color1 = 0;
    choices.color2 = 0;
    choices.color3 = 0;
    choices.blend1 = 0;
    choices.blend2 = 0;
    choices.option = 0;
    return 0;
  }
  if (choices.color1 < 0) {
    return FadeOutGameOver(host, choices);
  }
  if (choices.color1 < kChoiceBright) {
    choices.color1 += kChoiceFadeStep;
  } else if (GameOverInput(host, choices)) {
    return 0;
  }
  BlendGameOverTextClut(choices.clut[0], choices.blend1,
                        screen.continue_palette, screen.glow_palette);
  BlendGameOverTextClut(choices.clut[1], choices.blend2, screen.title_palette,
                        screen.glow_palette);
  DrawChoices(host, screen);
  return 0;
}

// decomp: MENU7.PRG vs_menu7_gameOver (src/MENU/MENU7.PRG/260.c:356)
int UpdateGameOver(Context& context, GameOverScreen& screen) {
  Host& host = context.host;
  switch (screen.step) {
    case kGameOverInit:
      host.SetFieldRendering(false);
      BackUpSettings(host, screen.settings);
      screen.difficulty = host.Flags().difficulty;
      LoadGameOverAssetsStep(context, screen, true);
      screen.step = kGameOverLoadAssets;
      break;
    case kGameOverLoadAssets: {
      const int loaded = LoadGameOverAssetsStep(context, screen, false);
      if (loaded < 0) {
        screen.step = kGameOverToTitle;
        screen.delay = 0;
        break;
      }
      if (loaded == 0) break;
      screen.step = kGameOverChoices;
      UpdateGameOverChoices(context, screen, true);
      [[fallthrough]];
    }
    case kGameOverChoices:
      GameOverChosen(context, screen);
      break;
    case kGameOverOpenFiles:
      host.StepMenuResources(1);
      ResetElements(context);
      screen.step = kGameOverFilesWait;
      break;
    case kGameOverFilesWait:
      if (host.StepMenuResources(0) != 0) {
        host.UpdateDataLoadMenu(2);
        screen.step = kGameOverSelectFile;
        DrawBackground(host);
        DrawFrame(context);
      }
      break;
    case kGameOverSelectFile:
      GameOverFileMenu(context, screen);
      break;
    case kGameOverRestartIntro:
      RestartIntro(host, screen, 0);
      break;
    case kGameOverToTitle:
      if (screen.delay != 0) {
        --screen.delay;
      } else {
        screen.step = kGameOverFinished;
        host.FreeMusicSlot(kGameOverMusicSlot);
        host.ResetToTitle();
      }
      break;
    default:
      break;
  }
  if (screen.step != kGameOverFinished) host.SetGameOver(true);
  return 0;
}

// decomp: MENU7.PRG promptYesNo (src/MENU/MENU7.PRG/260.c:480; was
// _promptYesNo)
int UpdateContainerConfirmation(Context& context, int init) {
  State& state = context.state;
  if (init != 0) {
    if (!SlideInContainerRow(context, 0)) return 0;
    state.container_step = kContainerNo;
    state.container_option = (init - 1) & 1;
    state.container_cancel_with_menu = static_cast<std::uint8_t>(init >> 2);
    return 0;
  }
  switch (state.container_step) {
    case kContainerNo:
      if (SlideInContainerRow(context, 1))
        state.container_step = kContainerWait;
      break;
    case kContainerWait:
      if (context.host.RowsIdle()) {
        state.container_step = kContainerInput;
      }
      break;
    case kContainerInput:
      ContainerInput(context);
      break;
    case kContainerReturn:
      if (context.host.RowsIdle()) {
        return state.container_option;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: MENU7.PRG getContainerIndexOffset (src/MENU/MENU7.PRG/260.c:557; was
// _getContainerIndexOffset) A section past the capacity table stops at its end;
// the original read past it.
std::size_t ContainerIndexSection(int section) noexcept {
  const auto sections = std::min(static_cast<std::size_t>(std::max(section, 0)),
                                 kContainerCapacities.size());
  std::size_t offset = 0;
  for (std::size_t i = 0; i < sections; ++i) {
    offset += kContainerCapacities[i];
  }
  return offset;
}

// decomp: MENU7.PRG copyContainer (src/MENU/MENU7.PRG/260.c:574; was
// _copyContainer) The renumbering lives on the stack; the original took it from
// the high end of the heap.
std::expected<void, std::string> CopySelectedContainerItems(
    Items::InventoryModel& target, const Items::InventoryModel& source) {
  if (source.Policy().carried || target.Policy() != source.Policy()) {
    return std::unexpected(
        "container snapshot requires matching storage policies");
  }
  target = source;
  return {};
}

// decomp: MENU7.PRG drawPlayTime (src/MENU/MENU7.PRG/260.c:913; was
// _drawPlayTime)
void DrawPlayTime(Context& context, DataMenuScreen& screen) {
  Host& host = context.host;
  std::array<char, kPlayTimeBytes>& text = screen.play_time;
  const std::uint32_t time = host.PlayTime();
  std::array<std::uint8_t, kPlayTimeFields> fields{};
  for (std::size_t i = 0; i < kPlayTimeFields; ++i) {
    fields[i] =
        static_cast<std::uint8_t>(time >> (static_cast<int>(i) * kByteShift));
  }
  if (fields[kHoursField] >= kHoursCap) {
    fields = {};
    host.DrawCompactText("1", kPlayTimeHundredPosition);
  } else {
    const std::uint32_t scaled =
        (static_cast<std::uint32_t>(fields[0]) << kFrameScaleShift) +
        host.InterfaceRandomBits();
    fields[0] = static_cast<std::uint8_t>(
        ((scaled * kFrameScale) >> kFrameScaleShift) / kFrameDivisor);
  }
  for (std::size_t i = 0; i < kPlayTimeFields; ++i) {
    const std::int32_t digits = Core::Math::SplitDecimalDigit(fields[i]);
    const std::size_t tens = kLastTensColumn - (i * kPlayTimeFieldPitch);
    text[tens] = static_cast<char>('0' + (digits >> kNibbleShift));
    text[tens + 1] = static_cast<char>('0' + (digits & kNibbleMask));
  }
  host.DrawCompactText(std::string_view(text.data(), kPlayTimeBytes - 1),
                       kPlayTimePosition);
  host.DrawCompactText("PLAY    TIME", kPlayTimeLabelPosition);
}

// decomp: MENU7.PRG vs_menu7_dataMenu (src/MENU/MENU7.PRG/260.c:943)
int UpdateDataMenu(Context& context, DataMenuScreen& screen) {
  Host& host = context.host;
  std::uint8_t& step = screen.step;
  if (step < kDataClose) {
    DrawPlayTime(context, screen);
  }
  switch (step) {
    case kDataOpen:
      host.StepMenuResources(1);
      step = kDataLoadWait;
      break;
    case kDataLoadWait:
      if (!host.RowsIdle() || host.StepMenuResources(0) == 0) {
        break;
      }
      [[fallthrough]];
    case kDataRows:
      CreateDataRows(context, step);
      break;
    case kDataSelect:
      DataMenuSelect(context, step);
      break;
    case kDataSaveOpen:
      if (host.RowsIdle()) {
        host.UpdateDataSaveMenu(1);
        step = kDataSave;
      }
      break;
    case kDataSave:
      if (host.UpdateDataSaveMenu(0) != 0) {
        step = kDataRows;
      }
      DrawFrame(context);
      break;
    case kDataLoadOpen:
      if (host.RowsIdle()) {
        host.UpdateDataLoadMenu(1);
        step = kDataLoad;
      }
      break;
    case kDataLoad:
      DataMenuLoad(context, step);
      break;
    case kDataClose:
    case kDataCloseToMenu:
      host.ClearCommandLabel();
      host.DismissInformationBox();
      host.SetBackgroundFade(0);
      step = step == kDataClose ? kDataFade : kDataFadeToMenu;
      break;
    case kDataFade:
    case kDataFadeToMenu:
      if (host.BackgroundFadeStep() != 0) {
        break;
      }
      host.ReleaseMenuResources();
      if (step == kDataFadeToMenu) {
        host.SetCurrentMenu(kDataMenuReturnMenu);
      }
      step = kDataClosed;
      return 1;
    default:
      break;
  }
  return 0;
}

// decomp: TITLE.PRG findCurrentSave (src/MENU/memcard.h:1474; was
// _findCurrentSave)
int FindCurrentSaveStep(TitleContext& context, bool init) {
  if (init) {
    context.state.title_save_search = {};
    return 0;
  }
  return StepSaveSearch(context.host, context.state.title_save_search, nullptr);
}

// decomp: TITLE.PRG initSaveScreen (src/TITLE/TITLE.PRG/22C.c:80; was
// _initSaveScreen)
void InitializeDisplay(TitleHost& host) {
  host.SetFrameBuffer(0);
  host.BeginDisplay();
}

// decomp: TITLE.PRG saveScreenSwapBuf (src/TITLE/TITLE.PRG/22C.c:99; was
// _saveScreenSwapBuf)
void SwapBuffers(TitleHost& host) {
  const auto buffer = static_cast<std::uint8_t>(1 - host.FrameBuffer());
  host.SetFrameBuffer(buffer);
  host.SwapDisplay();
}

// decomp: TITLE.PRG saveScreenConfirmation (src/TITLE/TITLE.PRG/22C.c:237; was
// _saveScreenConfirmation) An option whose text index lies past the table is
// refused and left out.
int UpdateClearSaveReminder(TitleContext& context, bool init) {
  State& state = context.state;
  TitleHost& host = context.host;
  if (init) {
    state.reminder_confirm = 1;
    state.reminder_step = kReminderYes;
    return 0;
  }
  switch (state.reminder_step) {
    case kReminderYes:
    case kReminderNo: {
      const int option = state.reminder_step;
      const auto entry =
          static_cast<std::uint16_t>(kIndexYesOption + state.reminder_step);
      constexpr int kDecline = 2;
      if (!Message(host, entry)) return kDecline;
      host.InitializeElement(
          option + 1,
          PackXy(kScreenWidth, (option * kPromptPitch) + kChoiceRowTop),
          PackXy(kPromptWidth, kPromptHeight), entry);
      host.AnimateElement(option + 1, ElementState::kAnimateX,
                          kChoiceRowTarget);
      ++state.reminder_step;
      break;
    }
    case kReminderWait:
      if (host.AnimationsComplete()) {
        state.reminder_step = kReminderInput;
      }
      break;
    case kReminderInput:
      ReminderInput(host, state);
      break;
    case kReminderReturn:
      if (host.AnimationsComplete()) {
        return state.reminder_confirm;
      }
      break;
    default:
      break;
  }
  return 0;
}

// decomp: TITLE.PRG saveScreenExitScreen (src/TITLE/TITLE.PRG/22C.c:310; was
// _saveScreenExitScreen)
void DrawExitFade(TitleHost& host) {
  auto previous =
      Render::SolidRectangle(kFullScreen, Render::kInterfaceNeutralTint);
  previous.material = {
      .gouraud = true,
      .textured = true,
      .dither = false,
      .picture = Render::PictureSample{Render::Picture::kDisplayed}};
  for (auto& corner : previous.corners) {
    corner.u = static_cast<std::uint16_t>(corner.x);
    corner.v = static_cast<std::uint16_t>(corner.y);
  }
  host.Submit(previous);
  Translucent(host, Render::SolidRectangle(kFullScreen, kFadeColorStep),
              Render::BlendMode::kSubtract);
}

// MENU7.PRG's initialised statics this State holds; the tables are
// constants here (PORTING_WATCHLIST.md section 1).
void ResetStatics(State& state) {
  state.text_arrow = 0;
  state.container_cursor = 0;
}
}  // namespace VS::Menu::Files
