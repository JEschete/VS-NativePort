// Hand-maintained (tools/port/owned.csv).
// The dialogue text box drawers (BATTLE.PRG 5BF94.c:1706-2330) over spans:
// native dialog uses a token offset; encoded strings and their references
// retain the byte cursor whose span ends read as the terminator.
#include "Render/TextBoxText.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Core/String/DialogText.hpp"
#include "Render/DisplayControl.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFont.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/ScaledFont.hpp"
#include "Render/UiPackets.hpp"

namespace VS::Render {
namespace {
constexpr int kLineHeight = 13;
// Justification centres a line in three-pixel half-units of the line unit.
constexpr int kJustifyHalfUnit = 3;
constexpr int kLineUnitWidth = 2 * kJustifyHalfUnit;
constexpr std::uint8_t kSpacingBackLimit = 0xF0;
constexpr std::uint32_t kSpacingRange = 256;
constexpr std::uint32_t kSpacingCellUnits = 12;
constexpr std::uint8_t kFontMoveDownMask = 0xF8;
constexpr int kFontMoveDownShift = 3;
constexpr std::uint8_t kFontTableZero = 6;
constexpr std::uint8_t kFontTableOne = 5;
constexpr std::uint8_t kFontJustify = 4;
constexpr std::uint8_t kPaletteBankBit = 4;
constexpr std::uint8_t kTableZeroBoxKind = 4;
constexpr std::uint8_t kPlainBoxKind = 2;
constexpr std::uint32_t kScaledColorCode = 0x2C000000;
constexpr int kColorChannelBits = 8;
constexpr int kArrowFrameCount = 24;
constexpr int kArrowFrameShift = 3;
constexpr int kPostContinuationSteps = 2;
constexpr std::uint8_t kSilentSpeakerBit = 0x20;
constexpr int kSpeakerPauseDivisor = 4;
constexpr int kFixedPointShift = 16;
constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 224;
constexpr int kGlyphSize = 12;
constexpr int kBoxWidthMargin = 10;
constexpr int kBoxHeightMargin = 4;
constexpr std::uint32_t kGlyphSheetX = 832;
constexpr std::size_t kPixelsPerCellWord = 4;
constexpr std::uint32_t kCellNibbleBits = 4;
constexpr std::uint32_t kCellNibbleMask = 0xF;
constexpr std::array<std::uint32_t, 3> kColorChannelMasks{0x1F, 0x3E0, 0x7C00};
// A string reference past the ten strings.
constexpr int kMissingString = -2;
// The original's digit buffer: a nested print rewrites its start and leaves
// the rest.
constexpr std::size_t kDigitBufferBytes = 16;
static_assert(kMaxEncodedIntegerBytes < kDigitBufferBytes);

using Text = std::span<const std::uint8_t>;
using Core::String::DialogOp;
using Core::String::DialogToken;
using Dialog = std::span<const DialogToken>;
using Advances = std::span<const std::uint16_t>;

[[nodiscard]] std::int32_t Wrap(std::int64_t value) noexcept {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(value));
}

[[nodiscard]] int SpacingOffset(std::uint8_t parameter) noexcept {
  return parameter >= kSpacingBackLimit
             ? int{parameter} - static_cast<int>(kSpacingRange)
             : int{parameter};
}

// The glyph table, colour and palette a box's text starts with.
void ApplyBoxStyle(const TextBoxText& box, FontStyle& style) noexcept {
  style.table_select = box.kind != kTableZeroBoxKind ? 1 : 0;
  style.color = box.brightness;
  style.palette_offset = (box.kind & 1U) == 0 ? kPaletteBankBit : 0;
  if (box.kind == kPlainBoxKind) {
    style.table_select = 0;
    style.palette_offset = 0;
  }
}

void SelectPalette(FontStyle& style, std::uint8_t palette) noexcept {
  style.palette_offset = static_cast<std::uint8_t>(
      (style.palette_offset & kPaletteBankBit) | palette);
}

// kTextFontControl: bits 3-7 move the pen down; otherwise 6 and 5 select a
// glyph table, 4 toggles justification and the rest select a palette.
template <typename Drawer>
void ApplyFontControl(Drawer& drawer, FontStyle& style, std::uint8_t parameter,
                      bool selects_palette) {
  if ((parameter & kFontMoveDownMask) != 0) {
    drawer.Down(parameter >> kFontMoveDownShift);
  } else if (parameter == kFontTableZero || parameter == kFontTableOne) {
    style.table_select = parameter == kFontTableOne ? 1 : 0;
  } else if (parameter == kFontJustify) {
    drawer.ToggleJustification();
  } else if (selects_palette) {
    SelectPalette(style, parameter);
  }
}

[[nodiscard]] bool IsCell(std::int32_t value) noexcept {
  return static_cast<std::uint32_t>(value) < kVariableFontGlyphCount;
}

// Measure unbanked widths, not the advances in the active drawing font.
// Only fixed-count decimal fields reserve space, even in the static drawers
// that skip the fields themselves.
[[nodiscard]] std::int64_t MeasureDialogLine(Dialog rest, Advances widths) {
  std::int64_t pixels = 0;
  for (const auto& token : rest) {
    switch (token.op) {
      case DialogOp::kNewline:
      case DialogOp::kPage:
      case DialogOp::kMeasureEnd:
        return pixels / kLineUnitWidth;
      case DialogOp::kMeasureCell:
      case DialogOp::kGlyph: {
        const auto cell = static_cast<std::size_t>(token.value);
        if (IsCell(token.value) && cell < widths.size()) {
          pixels += widths[cell];
        }
        break;
      }
      case DialogOp::kMeasure:
      case DialogOp::kRevealGap:
        pixels += token.measure_pixels;
        break;
      case DialogOp::kSpacing:
        pixels += token.value < 0 && token.measure_pixels != 0
                      ? token.measure_pixels
                      : token.value;
        break;
      case DialogOp::kDecimal:
        if (static_cast<std::size_t>(token.value) < kEncodedTextArgumentCount) {
          pixels += std::int64_t{token.digits} * kLineUnitWidth;
        }
        break;
      default:
        break;
    }
  }
  return pixels / kLineUnitWidth;
}

// Half-units left on the line (charsPerLine * 2 - line length).
[[nodiscard]] std::int64_t JustifyUnits(const TextBoxText& box, std::size_t at,
                                        Advances widths) {
  const auto length =
      box.dialog ? MeasureDialogLine(box.dialog->subspan(at), widths)
                 : MeasureEncodedTextLine(box.text.subspan(at), widths);
  return std::int64_t{box.chars_per_line} * 2 - length;
}

template <typename Drawer>
void DrawDialogLayout(Drawer& drawer, const DialogToken& token,
                      FontStyle& style, bool selects_palette) {
  switch (token.op) {
    case DialogOp::kGlyph:
      if (IsCell(token.value)) {
        drawer.Glyph(static_cast<std::uint32_t>(token.value));
      }
      break;
    case DialogOp::kSpacing:
    case DialogOp::kRevealGap:
      drawer.Spacing(token.value);
      break;
    case DialogOp::kDown:
      drawer.Down(token.value);
      break;
    case DialogOp::kNewline:
      drawer.Newline();
      break;
    case DialogOp::kJustify:
      drawer.ToggleJustification();
      break;
    case DialogOp::kBaseFont:
    case DialogOp::kAlternateFont:
      style.table_select = token.op == DialogOp::kAlternateFont ? 1 : 0;
      break;
    case DialogOp::kPalette:
      if (selects_palette &&
          static_cast<std::uint32_t>(token.value) < kPaletteBankBit) {
        SelectPalette(style, static_cast<std::uint8_t>(token.value));
      }
      break;
    default:
      break;
  }
}

// Opening/closing and framebuffer draws read the whole span. They ignore
// page, confirmation and timing operations and never expand arguments.
template <typename Drawer>
void DrawStaticText(Drawer& drawer, const TextBoxText& box, FontStyle& style,
                    bool selects_palette, std::size_t& at) {
  if (box.dialog) {
    for (const auto& token : *box.dialog) {
      ++at;
      DrawDialogLayout(drawer, token, style, selects_palette);
    }
    return;
  }
  while (at < box.text.size()) {
    const auto code = box.text[at++];
    if (code < kTextFirstControl) {
      drawer.Glyph(code);
    } else if (code == kTextTerminator) {
      return;
    } else if (code == kTextNewline) {
      drawer.Newline();
    } else if (code >= kTextFirstParameterized) {
      const auto parameter =
          at < box.text.size() ? box.text[at++] : kTextTerminator;
      if (code == kTextSpacing) {
        drawer.EncodedSpacing(parameter);
      } else if (code == kTextFontControl) {
        ApplyFontControl(drawer, style, parameter, selects_palette);
      }
    }
  }
}

// Reads the box's text and follows one reference at a time into an argument
// string or a printed integer's digits.
class TextCursor {
 public:
  TextCursor(Text text, const EncodedTextArguments& arguments) noexcept
      : text_(text), arguments_(arguments) {}

  std::uint8_t Next() noexcept {
    const Text source = Source(current_.source);
    return current_.offset < source.size() ? source[current_.offset++]
                                           : kTextTerminator;
  }

  [[nodiscard]] Text Rest() const noexcept {
    const Text source = Source(current_.source);
    return current_.offset < source.size() ? source.subspan(current_.offset)
                                           : Text{};
  }

  [[nodiscard]] TextPosition Position() const noexcept { return current_; }
  [[nodiscard]] bool Inline() const noexcept { return inline_; }
  [[nodiscard]] int MissingStrings() const noexcept { return missing_; }

  void EnterString(std::uint8_t index) noexcept {
    const bool known = index < kEncodedTextArgumentCount;
    if (!known || arguments_.strings[index].empty()) {
      ++missing_;
    }
    Enter({.source = known ? int{index} : kMissingString, .offset = 0});
  }

  void EnterInteger(std::uint8_t code, std::uint8_t parameter) noexcept {
    const EncodedInteger encoded = EncodeTextInteger(
        code, parameter,
        arguments_.integers[parameter % kEncodedTextArgumentCount]);
    std::ranges::copy(encoded.View(), digits_.begin());
    digits_.at(encoded.size) = kTextTerminator;
    Enter({.source = kPrintedIntegerText, .offset = 0});
  }

  // The end of a referenced text resumes the text that referenced it.
  void Return() noexcept {
    current_ = saved_;
    inline_ = false;
  }

 private:
  void Enter(TextPosition position) noexcept {
    saved_ = current_;
    current_ = position;
    inline_ = true;
  }

  [[nodiscard]] Text Source(int source) const noexcept {
    if (source == kTextBoxString) {
      return text_;
    }
    if (source == kPrintedIntegerText) {
      return digits_;
    }
    if (source >= 0 && source < static_cast<int>(kEncodedTextArgumentCount)) {
      return arguments_.strings[static_cast<std::size_t>(source)];
    }
    return {};
  }

  Text text_;
  const EncodedTextArguments& arguments_;
  std::array<std::uint8_t, kDigitBufferBytes> digits_{};
  TextPosition current_;
  TextPosition saved_;
  bool inline_ = false;
  int missing_ = 0;
};

class ProgressiveTextDrawer {
 public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the public entry's.
  ProgressiveTextDrawer(TextBoxText& box, const TextBoxInput& input,
                        FontStyle& style, Advances glyph_widths,
                        const EncodedTextArguments& arguments,
                        VariableGlyphTarget& glyphs,
                        InformationTextTarget* information) noexcept
      : box_(box),
        input_(input),
        style_(style),
        widths_(glyph_widths),
        glyphs_(glyphs),
        information_(information),
        arguments_(arguments),
        cursor_(box.text, arguments),
        remaining_(box.speed),
        x_(box.x_indent),
        y_(box.y_indent) {}

  ProgressiveTextResult Draw() {
    ApplyBoxStyle(box_, style_);
    box_.done = false;
    if (box_.dialog) {
      DrawDialog(*box_.dialog);
      Finish();
      return result_;
    }
    if (box_.instant_text) {
      style_.table_select = 0;
      DrawInstantText(*box_.instant_text);
      if (box_.wait_for_page) {
        if (!box_.instant_text->glyphs.empty()) {
          const auto& last = box_.instant_text->glyphs.back();
          x_ += static_cast<int>(last.x) + last.source.advance;
          y_ += static_cast<int>(last.y);
        }
        Confirm();
        if (!stopped_) {
          result_.advance_instant_page = true;
          box_.speed = 1;
        }
      } else {
        Terminate();
      }
      Finish();
      return result_;
    }
    while (BeginStep()) {
      const std::uint8_t code = cursor_.Next();
      if (code < kTextFirstControl) {
        Glyph(code);
      } else if (code < kTextFirstParameterized) {
        Control(code);
      } else {
        Parameterized(code, cursor_.Next());
      }
    }
    Finish();
    result_.missing_strings = cursor_.MissingStrings();
    return result_;
  }

  void Glyph(std::uint32_t glyph) {
    DrawCell(glyph);
    Reveal();
  }

  void Spacing(int pixels) noexcept { x_ = Wrap(std::int64_t{x_} + pixels); }

  void Down(int pixels) noexcept { y_ = Wrap(std::int64_t{y_} + pixels); }

  void Newline() {
    x_ = LineStart();
    Down(kLineHeight);
  }

  void ToggleJustification() {
    justify_ = !justify_;
    if (justify_) x_ = LineStart();
  }

 private:
  bool BeginStep() noexcept {
    if (remaining_ <= 0 || stopped_) return false;
    if (steps_ >= kMaxProgressiveTextSteps) {
      result_.overran = true;
      stopped_ = true;
      return false;
    }
    ++steps_;
    if (post_continuation_ != 0) --post_continuation_;
    return true;
  }

  void DrawDialog(Dialog dialog) {
    while (dialog_at_ < dialog.size()) {
      const auto& token = dialog[dialog_at_++];
      if (token.op == DialogOp::kMeasure ||
          token.op == DialogOp::kMeasureCell ||
          token.op == DialogOp::kMeasureEnd) {
        continue;
      }
      if (!BeginStep()) return;
      switch (token.op) {
        case DialogOp::kPage:
          Page({.source = kTextBoxString, .offset = dialog_at_});
          return;
        case DialogOp::kConfirm:
          Confirm();
          break;
        case DialogOp::kRevealGap:
          Spacing(token.value);
          Reveal();
          break;
        case DialogOp::kGlyphCost:
          if (std::in_range<std::uint8_t>(token.value)) speed_ = token.value;
          break;
        case DialogOp::kSound:
          if (std::in_range<std::uint8_t>(token.value)) {
            sound_ = static_cast<std::uint8_t>(token.value);
          }
          break;
        case DialogOp::kSpeakerPause:
          if (std::in_range<std::uint8_t>(token.value)) Pause(token.value);
          break;
        case DialogOp::kDecimal:
        case DialogOp::kHex:
          DrawInteger(token);
          break;
        default:
          DrawDialogLayout(*this, token, style_, true);
          break;
      }
    }
    if (BeginStep()) Terminate();
  }

  void DrawInteger(const DialogToken& token) {
    const auto slot = static_cast<std::size_t>(token.value);
    if (slot >= arguments_.integers.size()) return;
    IntegerGlyphs digits(arguments_.integers.at(slot),
                         token.op == DialogOp::kHex, token.digits);
    // The original entered a reference: each digit and the return to the
    // page took a step, but only a printed glyph spent reveal budget.
    while (BeginStep()) {
      const auto cell = digits.Next();
      if (!cell) return;
      if (IsCell(*cell)) Glyph(static_cast<std::uint32_t>(*cell));
    }
  }

  void DrawInstantText(const TextLayout& layout) {
    if (information_) {
      information_->Draw(layout, x_, y_, style_);
      chunks_ += static_cast<int>(layout.glyphs.size());
      return;
    }
    auto style = style_;
    for (const auto& glyph : layout.glyphs) {
      style.palette_offset =
          (style_.palette_offset & kPaletteBankBit) | glyph.palette;
      DrawVariableWidthGlyph(glyphs_, style, widths_, VariableLayoutCell(glyph),
                             x_ + static_cast<int>(glyph.x),
                             y_ + static_cast<int>(glyph.y));
      ++chunks_;
    }
  }

  void DrawCell(std::uint32_t glyph) {
    // The sprite keeps only the low half of the coordinate. Narrow before
    // adding the advance so even an extreme authored offset cannot overflow.
    const int x = box_.dialog ? static_cast<std::int16_t>(x_) : x_;
    x_ = DrawVariableWidthGlyph(glyphs_, style_, widths_, glyph, x, y_);
  }

  void Reveal() noexcept {
    remaining_ -= speed_;
    ++chunks_;
  }

  void Page(TextPosition next) noexcept {
    result_.next_page = next;
    box_.speed = 1;
    box_.previous_chunks = 0;
    stopped_ = true;
  }

  void Control(std::uint8_t code) {
    switch (code) {
      case kTextPageBreak:
        Page(cursor_.Position());
        break;
      case kTextConfirm:
        Confirm();
        break;
      case kTextTerminator:
        if (cursor_.Inline()) {
          cursor_.Return();
        } else {
          Terminate();
        }
        break;
      case kTextNewline:
        Newline();
        break;
      default:
        break;
    }
  }

  // The arrow waits on the last glyph of the frame; elsewhere it costs one
  // glyph and lets a confirm in the next steps skip the page.
  void Confirm() {
    if (remaining_ != 1) {
      --remaining_;
      post_continuation_ = kPostContinuationSteps;
      return;
    }
    if (input_.confirm_pressed) {
      remaining_ = 0;
    } else {
      const int frame =
          (box_.arrow_frame + input_.tick_speed) % kArrowFrameCount;
      const int arrow =
          static_cast<int>(kTextArrowGlyph) - (frame >> kArrowFrameShift);
      DrawCell(static_cast<std::uint32_t>(arrow));
      box_.arrow_frame = static_cast<std::uint8_t>(frame);
    }
    stopped_ = true;
  }

  void Terminate() {
    const int pause = box_.speaker_pause;
    if (pause > 0) {
      box_.speaker_pause =
          static_cast<std::int16_t>((pause / kSpeakerPauseDivisor) - pause);
    }
    box_.done = true;
    if (input_.confirm_pressed || post_continuation_ != 0) {
      box_.speed = kTextBoxSkipSpeed;
    }
    stopped_ = true;
  }

  void Pause(int duration) noexcept {
    if (box_.speaker_pause > 0) {
      box_.speaker_pause = static_cast<std::int16_t>(-duration);
    }
  }

  void DrawItemName() {
    const int right = box_.x_indent + box_.chars_per_line * kGlyphSize;
    auto style = style_;
    TextLayout layout;
    for (const auto& glyph : box_.item_name) {
      if (glyph.spacing > kScreenWidth) {
        result_.overran = true;
        stopped_ = true;
        return;
      }
      const auto width =
          glyph.cell ? std::max(kGlyphSize, VariableWidthGlyphAdvance(
                                                style, widths_, *glyph.cell))
                     : static_cast<int>(glyph.spacing);
      if (x_ > right - width) {
        x_ = box_.x_indent;
        y_ += kLineHeight;
      }
      if (x_ > right - width || y_ > kScreenHeight - kGlyphSize) {
        result_.overran = true;
        stopped_ = true;
        return;
      }
      if (glyph.cell) {
        style.palette_offset =
            (style_.palette_offset & kPaletteBankBit) | glyph.palette;
        if (information_) {
          const int column =
              static_cast<int>(*glyph.cell % kVariableFontGlyphsPerRow);
          const int row =
              static_cast<int>(*glyph.cell / kVariableFontGlyphsPerRow);
          layout.glyphs.push_back({{column * kGlyphSize, row * kGlyphSize,
                                    kGlyphSize, kGlyphSize, width},
                                   static_cast<double>(x_),
                                   static_cast<double>(y_),
                                   kGlyphSize,
                                   kGlyphSize,
                                   glyph.palette});
          x_ += VariableWidthGlyphAdvance(style, widths_, *glyph.cell);
        } else {
          x_ = DrawVariableWidthGlyph(glyphs_, style, widths_, *glyph.cell, x_,
                                      y_);
        }
        ++chunks_;
      } else {
        x_ += width;
      }
    }
    if (information_) information_->Draw(layout, 0, 0, style_);
  }

  void Parameterized(std::uint8_t code, std::uint8_t parameter) {
    switch (code) {
      case kTextChunkSize:
        speed_ = parameter;
        break;
      case kTextSoundEffect:
        sound_ = parameter;
        break;
      case kTextSpacing:
        Spacing(SpacingOffset(parameter));
        break;
      case kTextFontControl:
        ApplyFontControl(*this, style_, parameter, true);
        break;
      case kTextSpeakerPause:
        Pause(parameter);
        break;
      case kTextPrintHex:
      case kTextPrintDecimal:
        cursor_.EnterInteger(code, parameter);
        break;
      case kTextPrintString:
        if (parameter == 0 && !box_.item_name.empty() && speed_ == 0) {
          DrawItemName();
        } else {
          cursor_.EnterString(parameter);
        }
        break;
      default:
        break;
    }
  }

  [[nodiscard]] int LineStart() const {
    if (!justify_) return box_.x_indent;
    const auto units =
        box_.dialog ? JustifyUnits(box_, dialog_at_, widths_)
                    : box_.chars_per_line * 2 -
                          MeasureEncodedTextLine(cursor_.Rest(), widths_);
    return Wrap(box_.x_indent + units * kJustifyHalfUnit);
  }

  void Finish() {
    if (remaining_ <= 0) {
      box_.speed =
          static_cast<std::uint16_t>(box_.speed + (input_.tick_speed >> 1));
    }
    if (box_.previous_chunks != chunks_ && sound_ != 0) {
      result_.sound = sound_;
    }
    if ((box_.speaker_texture & kSilentSpeakerBit) == 0) {
      if (box_.speaker_pause != 0) {
        box_.speaker_pause = static_cast<std::int16_t>(box_.speaker_pause + 1);
      } else {
        result_.reset_speaker = true;
      }
    }
    box_.previous_chunks = static_cast<std::uint16_t>(chunks_);
  }

  TextBoxText& box_;
  const TextBoxInput& input_;
  FontStyle& style_;
  Advances widths_;
  VariableGlyphTarget& glyphs_;
  InformationTextTarget* information_;
  const EncodedTextArguments& arguments_;
  TextCursor cursor_;
  std::size_t dialog_at_ = 0;
  int steps_ = 0;
  ProgressiveTextResult result_;
  int remaining_;
  int x_;
  int y_;
  int speed_ = 1;
  int chunks_ = 0;
  int post_continuation_ = 0;
  std::uint8_t sound_ = 0;
  bool justify_ = false;
  bool stopped_ = false;
};

// The 16.16 pen position of the box's indent, scaled about its frame.
[[nodiscard]] std::int32_t ScaledOrigin(std::int16_t frame, std::int16_t indent,
                                        std::int16_t position,
                                        int scale) noexcept {
  return Wrap((std::int64_t{frame} << kFixedPointShift) +
              (std::int64_t{indent - position} * scale));
}

class ScaledTextDrawer {
 public:
  ScaledTextDrawer(const TextBoxText& box, int scale, FontStyle& style,
                   Advances glyph_widths, ScaledGlyphTarget& target) noexcept
      : box_(box),
        style_(style),
        widths_(glyph_widths),
        target_(target),
        scale_(scale),
        cell_(Wrap(std::int64_t{scale} * kGlyphSize)),
        origin_x_(ScaledOrigin(box.frame_x, box.x_indent, box.x, scale)),
        x_(origin_x_),
        y_(ScaledOrigin(box.frame_y, box.y_indent, box.y, scale)) {}

  void Draw() {
    ApplyBoxStyle(box_, style_);
    const std::uint32_t level = box_.brightness;
    style_.color = level | (level << kColorChannelBits) |
                   (level << (2 * kColorChannelBits)) | kScaledColorCode;
    DrawStaticText(*this, box_, style_, true, at_);
  }

  void Glyph(std::uint32_t glyph) {
    if (box_.dialog && glyph == kScaledFontSpaceGlyph) {
      Spacing(kScaledFontSpaceAdvance);
      return;
    }
    // The quad builder adds its extents in signed 16.16. A cell straddling
    // that coordinate limit is offscreen but must still move the pen.
    if (box_.dialog && (!std::in_range<int>(std::int64_t{x_} + cell_) ||
                        !std::in_range<int>(std::int64_t{y_} + cell_))) {
      if (target_.CanDraw()) {
        Spacing(VariableWidthGlyphAdvance(style_, widths_, glyph));
      }
      return;
    }
    x_ = DrawScaledFontChar(static_cast<int>(glyph), x_, y_, cell_, cell_,
                            scale_, GlyphStyle(), target_);
  }

  void Spacing(int pixels) noexcept {
    x_ = Wrap(x_ + std::int64_t{pixels} * scale_);
  }

  void Down(int pixels) noexcept {
    y_ = Wrap(y_ + std::int64_t{pixels} * scale_);
  }

  void Newline() {
    x_ = LineStart();
    Down(kLineHeight);
  }

  void ToggleJustification() {
    justify_ = !justify_;
    if (justify_) x_ = LineStart();
  }

  // Encoded spacing multiplies in unsigned 32 bits before dividing.
  void EncodedSpacing(std::uint8_t parameter) noexcept {
    const auto cell = static_cast<std::uint32_t>(cell_);
    const auto x = static_cast<std::uint32_t>(x_);
    x_ = static_cast<std::int32_t>(
        parameter >= kSpacingBackLimit
            ? x - (((kSpacingRange - parameter) * cell) / kSpacingCellUnits)
            : x + ((parameter * cell) / kSpacingCellUnits));
  }

 private:
  [[nodiscard]] ScaledFontStyle GlyphStyle() const noexcept {
    return {.glyph_widths = widths_,
            .table_select = style_.table_select,
            .palette_offset = style_.palette_offset,
            .color = style_.color};
  }

  [[nodiscard]] std::int32_t LineStart() const {
    if (!justify_) return origin_x_;
    // Only the low 32 bits affect the wrapped 16.16 result.
    const auto units = Wrap(JustifyUnits(box_, at_, widths_));
    return Wrap(origin_x_ + std::int64_t{units} * (cell_ >> 2));
  }

  const TextBoxText& box_;
  FontStyle& style_;
  Advances widths_;
  ScaledGlyphTarget& target_;
  int scale_;
  std::int32_t cell_;
  std::int32_t origin_x_;
  std::int32_t x_;
  std::int32_t y_;
  std::size_t at_ = 0;
  bool justify_ = false;
};

[[nodiscard]] std::uint16_t BlendPixel(std::uint32_t destination,
                                       std::uint32_t source,
                                       std::uint32_t alpha,
                                       std::uint32_t inverse) noexcept {
  std::uint32_t blended = 0;
  for (const std::uint32_t mask : kColorChannelMasks) {
    blended |=
        ((((destination & mask) * inverse) + ((source & mask) * alpha)) >>
         kFixedPointShift) &
        mask;
  }
  return static_cast<std::uint16_t>(blended);
}

class FramebufferTextBlender {
 public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the public entry's.
  FramebufferTextBlender(TextBoxText& box, const FramebufferTextBlend& blend,
                         FontStyle& style, const VariableFontTables& font,
                         VramPixelTarget& vram) noexcept
      : box_(box),
        blend_(blend),
        style_(style),
        font_(font),
        vram_(vram),
        width_((box.chars_per_line * kGlyphSize) + kBoxWidthMargin),
        height_((box.line_count * kLineHeight) + kBoxHeightMargin),
        alpha_((static_cast<std::uint32_t>(blend.alpha) >> kFixedPointShift) !=
                       0
                   ? kFullGlyphAlpha
                   : static_cast<std::uint32_t>(blend.alpha)),
        x_(box.x_indent - box.x),
        y_(box.y_indent - box.y) {}

  bool Blend() {
    if (box_.x < 0 || box_.y < 0 || width_ <= 0 || height_ <= 0 ||
        box_.x + width_ >= kScreenWidth || box_.y + height_ >= kScreenHeight) {
      return false;
    }
    const ScreenRect area{
        .x = static_cast<std::int16_t>(box_.x + blend_.framebuffer_x),
        .y = box_.y,
        .width = static_cast<std::int16_t>(width_),
        .height = static_cast<std::int16_t>(height_)};
    pixels_.assign(
        static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_),
        0);
    vram_.Read(area, pixels_);
    style_.table_select = 1;
    DrawStaticText(*this, box_, style_, false, at_);
    if (blend_.skip_pressed) box_.speed = kTextBoxSkipSpeed;
    vram_.Upload(area, pixels_);
    return true;
  }

  void Spacing(int pixels) noexcept { x_ += pixels; }

  void Down(int pixels) noexcept { y_ += pixels; }

  void Newline() {
    x_ = LineStart();
    Down(kLineHeight);
  }

  void ToggleJustification() {
    justify_ = !justify_;
    if (justify_) x_ = LineStart();
  }

  // Space advances by its table-0 width; the other glyphs are drawn from the
  // selected table.
  void Glyph(std::uint32_t code) {
    std::uint32_t glyph = code;
    if (code != kTextSpaceGlyph) {
      glyph += std::uint32_t{style_.table_select} * kVariableFontGlyphsPerTable;
      if (glyph < font_.glyph_widths.size()) {
        BlendGlyph(glyph);
      }
    }
    if (glyph < font_.glyph_widths.size()) {
      x_ += font_.glyph_widths[glyph];
    }
  }

  void EncodedSpacing(std::uint8_t parameter) noexcept {
    Spacing(SpacingOffset(parameter));
  }

 private:
  [[nodiscard]] std::int64_t LineStart() const {
    const int origin = box_.x_indent - box_.x;
    return justify_ ? origin + JustifyUnits(box_, at_, font_.glyph_widths) *
                                   kJustifyHalfUnit
                    : origin;
  }

  void BlendGlyph(std::uint32_t glyph) {
    if (x_ < 0 || y_ < 0 || x_ > width_ - kGlyphSize ||
        y_ > height_ - kGlyphSize) {
      return;
    }
    std::array<std::uint16_t, kGlyphCellPixels> cell{};
    vram_.Read(
        ScreenRect{.x = static_cast<std::int16_t>(
                       ((glyph % kVariableFontGlyphsPerRow) * kGlyphCellWidth) +
                       kGlyphSheetX),
                   .y = static_cast<std::int16_t>(
                       (glyph / kVariableFontGlyphsPerRow) * kGlyphCellHeight),
                   .width = kGlyphCellWidth,
                   .height = kGlyphCellHeight},
        cell);
    const std::size_t stride = static_cast<std::size_t>(width_);
    const auto offset =
        static_cast<std::size_t>(x_) + static_cast<std::size_t>(y_) * stride;
    BlendGlyphIntoPixels(std::span(pixels_).subspan(offset), stride, cell,
                         font_.pixel_expansion, alpha_);
  }

  TextBoxText& box_;
  const FramebufferTextBlend& blend_;
  FontStyle& style_;
  const VariableFontTables& font_;
  VramPixelTarget& vram_;
  int width_;
  int height_;
  std::uint32_t alpha_;
  std::int64_t x_;
  std::int64_t y_;
  std::vector<std::uint16_t> pixels_;
  std::size_t at_ = 0;
  bool justify_ = false;
};
}  // namespace

ProgressiveTextResult DrawProgressiveTextBoxText(
    TextBoxText& box, const TextBoxInput& input, FontStyle& style,
    std::span<const std::uint16_t> glyph_widths,
    const EncodedTextArguments& arguments, VariableGlyphTarget& glyphs,
    InformationTextTarget* information) {
  if (box.speed == 0) {
    return {};
  }
  return ProgressiveTextDrawer(box, input, style, glyph_widths, arguments,
                               glyphs, information)
      .Draw();
}

void DrawScaledTextBoxText(const TextBoxText& box, int scale, FontStyle& style,
                           std::span<const std::uint16_t> glyph_widths,
                           ScaledGlyphTarget& target) {
  if (box.speed == 0) {
    return;
  }
  ScaledTextDrawer(box, scale, style, glyph_widths, target).Draw();
}

void BlendGlyphIntoPixels(std::span<std::uint16_t> pixels, std::size_t stride,
                          std::span<const std::uint16_t> cell,
                          std::span<const std::uint16_t> pixel_expansion,
                          std::uint32_t alpha) noexcept {
  const std::uint32_t weight = std::min(alpha, kFullGlyphAlpha);
  const std::uint32_t inverse = kFullGlyphAlpha - weight;
  constexpr auto kSize = static_cast<std::size_t>(kGlyphSize);
  constexpr auto kCellWords = static_cast<std::size_t>(kGlyphCellWidth);
  for (std::size_t row = 0; row < kSize; ++row) {
    for (std::size_t column = 0; column < kSize; ++column) {
      const std::size_t word =
          (column / kPixelsPerCellWord) + (row * kCellWords);
      const std::uint32_t packed = word < cell.size() ? cell[word] : 0;
      const std::uint32_t colour =
          (packed >> ((column % kPixelsPerCellWord) * kCellNibbleBits)) &
          kCellNibbleMask;
      const std::size_t at = (row * stride) + column;
      if (colour == 0 || colour >= pixel_expansion.size() ||
          at >= pixels.size()) {
        continue;
      }
      pixels[at] =
          BlendPixel(pixels[at], pixel_expansion[colour], weight, inverse);
    }
  }
}

bool BlendTextBoxIntoFramebuffer(TextBoxText& box,
                                 const FramebufferTextBlend& blend,
                                 FontStyle& style,
                                 const VariableFontTables& font,
                                 VramPixelTarget& vram) {
  return FramebufferTextBlender(box, blend, style, font, vram).Blend();
}
}  // namespace VS::Render
