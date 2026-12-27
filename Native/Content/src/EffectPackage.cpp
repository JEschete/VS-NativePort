#include "Content/EffectPackage.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Content/AudioStream.hpp"
#include "Content/EmbeddedAudio.hpp"

namespace VS::Content {
namespace {

using Bytes = std::span<const std::byte>;
template <class T>
using Result = std::expected<T, std::string>;

constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr unsigned kByteBits = 8;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kHalfMask = 0xFFFF;
constexpr std::uint32_t kWordMask = 0xFFFFFFFF;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::size_t kMaximumBlockBytes = 0xFFFC;

enum class BlockType : std::uint8_t {
  kSprites = 1,
  kSpritePrograms = 2,
  kTimelines = 3,
  kCurves = 4,
  kParticles = 5,
  kScript = 8,
  kParameters = 9,
  kTransforms = 10,
  kVibrations = 11,
  kSoundPrograms = 12,
  kAudioStream = 13,
};
constexpr std::array kBlockTypes{
    BlockType::kSprites,     BlockType::kSpritePrograms,
    BlockType::kTimelines,   BlockType::kCurves,
    BlockType::kParticles,   BlockType::kScript,
    BlockType::kParameters,  BlockType::kTransforms,
    BlockType::kVibrations,  BlockType::kSoundPrograms,
    BlockType::kAudioStream,
};

[[nodiscard]] constexpr std::uint8_t TypeOf(BlockType type) noexcept {
  return static_cast<std::uint8_t>(type);
}

// --- Bytes

[[nodiscard]] std::uint32_t ByteAt(Bytes bytes, std::size_t at) {
  return std::to_integer<std::uint32_t>(bytes[at]);
}
[[nodiscard]] std::uint32_t HalfAt(Bytes bytes, std::size_t at) {
  return ByteAt(bytes, at) | (ByteAt(bytes, at + 1) << kByteBits);
}
[[nodiscard]] std::uint32_t WordAt(Bytes bytes, std::size_t at) {
  return HalfAt(bytes, at) |
         (HalfAt(bytes, at + kHalfBytes) << kBlockTypeShift);
}
[[nodiscard]] std::uint64_t LittleEndian(Bytes bytes, std::size_t at,
                                         std::size_t count) {
  std::uint64_t value = 0;
  for (std::size_t index = count; index-- > 0;) {
    value = (value << kByteBits) | ByteAt(bytes, at + index);
  }
  return value;
}
[[nodiscard]] bool Fits(Bytes bytes, std::size_t at, std::size_t count) {
  return at <= bytes.size() && bytes.size() - at >= count;
}

// A run of bits in a little-endian word.
struct BitField {
  unsigned bit = 0;
  unsigned width = 0;

  [[nodiscard]] constexpr std::uint64_t Mask() const noexcept {
    return ((std::uint64_t{1} << width) - 1) << bit;
  }
  [[nodiscard]] constexpr std::uint32_t Get(std::uint64_t word) const noexcept {
    return static_cast<std::uint32_t>((word & Mask()) >> bit);
  }
  [[nodiscard]] constexpr std::int32_t Signed(
      std::uint64_t word) const noexcept {
    const std::uint32_t value = Get(word);
    const std::uint32_t sign = 1U << (width - 1);
    return static_cast<std::int32_t>(value ^ sign) -
           static_cast<std::int32_t>(sign);
  }
  [[nodiscard]] constexpr std::int64_t Limit() const noexcept {
    return (std::int64_t{1} << width) - 1;
  }
};

// A little-endian value and the bits of it the typed form holds.
struct Field {
  std::uint64_t value = 0;
  std::uint64_t meaning = kWordMask;
};

// The encoding being built: its bytes, which bits of them the typed form
// holds, and the first value that did not fit its field.
class Out {
 public:
  explicit Out(std::string where) : where_(std::move(where)) {}

  [[nodiscard]] std::size_t Size() const noexcept { return bytes_.size(); }
  [[nodiscard]] const std::vector<std::byte>& Bytes() const noexcept {
    return bytes_;
  }
  [[nodiscard]] const std::vector<std::uint8_t>& Meaning() const noexcept {
    return meaning_;
  }
  [[nodiscard]] const std::optional<std::string>& Error() const noexcept {
    return error_;
  }
  [[nodiscard]] const std::string& Where() const noexcept { return where_; }
  void Fail(std::string message) {
    if (!error_) error_ = std::move(message);
  }

  void Put(std::size_t count, Field field) {
    auto [value, meaning] = field;
    for (std::size_t index = 0; index < count; ++index) {
      bytes_.push_back(static_cast<std::byte>(value & kByteMask));
      meaning_.push_back(static_cast<std::uint8_t>(meaning & kByteMask));
      value >>= kByteBits;
      meaning >>= kByteBits;
    }
  }
  void Set(std::size_t at, std::size_t count, Field field) {
    auto [value, meaning] = field;
    for (std::size_t index = 0; index < count; ++index) {
      bytes_.at(at + index) = static_cast<std::byte>(value & kByteMask);
      meaning_.at(at + index) = static_cast<std::uint8_t>(meaning & kByteMask);
      value >>= kByteBits;
      meaning >>= kByteBits;
    }
  }
  void U8(std::uint32_t value, std::uint32_t meaning = kByteMask) {
    Put(1, {.value = value, .meaning = meaning});
  }
  void U16(std::uint32_t value, std::uint32_t meaning = kHalfMask) {
    Put(kHalfBytes, {.value = value, .meaning = meaning});
  }
  void S16(std::int16_t value) { U16(static_cast<std::uint16_t>(value)); }
  void U32(std::uint32_t value, std::uint32_t meaning = kWordMask) {
    Put(kWordBytes, {.value = value, .meaning = meaning});
  }
  void Zeros(std::size_t count) { Put(count, {.value = 0, .meaning = 0}); }
  void Align(std::size_t alignment) {
    while (bytes_.size() % alignment != 0) Zeros(1);
  }
  void Raw(std::span<const std::byte> bytes) {
    bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
    meaning_.insert(meaning_.end(), bytes.size(), kByteMask);
  }
  void Append(const Out& other) {
    bytes_.insert(bytes_.end(), other.bytes_.begin(), other.bytes_.end());
    meaning_.insert(meaning_.end(), other.meaning_.begin(),
                    other.meaning_.end());
    if (other.error_) Fail(*other.error_);
  }

  // `value` in `field` of `word`, failing when it does not fit.
  void Pack(std::uint64_t& word, std::uint64_t& meaning, std::int64_t value,
            BitField field, std::string_view name) {
    if (value < 0 || value > field.Limit()) {
      Fail(std::format("{}: {} is {}; it must be 0 to {}", where_, name, value,
                       field.Limit()));
    }
    word |= (static_cast<std::uint64_t>(value) << field.bit) & field.Mask();
    meaning |= field.Mask();
  }
  void PackSigned(std::uint64_t& word, std::uint64_t& meaning,
                  std::int64_t value, BitField field, std::string_view name) {
    const std::int64_t half = std::int64_t{1} << (field.width - 1);
    if (value < -half || value >= half) {
      Fail(std::format("{}: {} is {}; it must be {} to {}", where_, name, value,
                       -half, half - 1));
    }
    word |= (static_cast<std::uint64_t>(value) << field.bit) & field.Mask();
    meaning |= field.Mask();
  }

 private:
  std::string where_;
  std::vector<std::byte> bytes_;
  std::vector<std::uint8_t> meaning_;
  std::optional<std::string> error_;
};

// A curve reference as stored: the curve plus one, 0 for none.
[[nodiscard]] EffectCurveRef CurveOf(std::uint32_t stored) {
  if (stored == 0) return std::nullopt;
  return static_cast<std::uint8_t>(stored - 1);
}
[[nodiscard]] std::uint32_t StoredCurve(EffectCurveRef curve) {
  return curve ? std::uint32_t{*curve} + 1 : 0;
}
[[nodiscard]] std::optional<std::uint8_t> ReferenceOf(std::uint32_t stored) {
  return CurveOf(stored);
}
[[nodiscard]] std::uint32_t StoredReference(std::optional<std::uint8_t> ref) {
  return StoredCurve(ref);
}

// --- Block 1: sprites

constexpr std::size_t kSpriteBytes = 24;
constexpr std::size_t kFrameRecordBytes = 4;
constexpr BitField kPageColumn{0, 4};
constexpr BitField kPageRow{4, 1};
constexpr BitField kPageBlend{5, 2};
constexpr BitField kPageDepth{7, 2};
constexpr std::uint32_t kPageMeaning = 0x1FF;
constexpr unsigned kPagesPerRow = 16;
constexpr BitField kClutColumn{0, 6};
constexpr BitField kClutRow{6, 9};
// The particle draws semi-transparent (BuildParticleQuad reads this bit).
constexpr BitField kClutSemiTransparent{15, 1};
constexpr std::uint32_t kClutMeaning = 0xFFFF;
constexpr std::uint32_t kClutColumnPixels = 16;
constexpr std::uint16_t kVramWidth = 1024;
constexpr std::uint16_t kPaletteLastRow =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    kEffectPaletteFirstRow + kEffectPaletteRows - 1;

[[nodiscard]] std::optional<std::uint8_t> SlotOfImage(
    const EffectTextureBinding& binding, std::string_view image) {
  for (const EffectTexturePage& page : binding.pages) {
    if (page.image == image) return page.slot;
  }
  return std::nullopt;
}

[[nodiscard]] EffectSpritePage PageOf(std::uint32_t page,
                                      const EffectTextureBinding* binding) {
  if (binding != nullptr && page >= kEffectFirstTexturePage &&
      page < kEffectFirstTexturePage + kEffectTexturePageSlots) {
    const auto slot = static_cast<std::uint8_t>(page - kEffectFirstTexturePage);
    for (const EffectTexturePage& bound : binding->pages) {
      if (bound.slot == slot && SlotOfImage(*binding, bound.image) == slot) {
        return EffectImagePage{.image = bound.image};
      }
    }
  }
  return EffectVramPage{.vram_page = static_cast<std::uint8_t>(page)};
}

[[nodiscard]] EffectSpritePalette PaletteOf(
    std::uint32_t x, std::uint32_t y, const EffectTextureBinding* binding) {
  if (binding != nullptr && binding->palette) {
    const EffectPaletteBinding& palette = *binding->palette;
    const std::uint32_t first = kEffectPaletteFirstRow + palette.slot;
    if (y >= first && y <= kPaletteLastRow && x >= kEffectPaletteX) {
      return EffectImagePalette{
          .image = palette.image,
          .row = static_cast<std::uint8_t>(y - first),
          .entry = static_cast<std::uint16_t>(x - kEffectPaletteX)};
    }
  }
  return EffectVramPalette{.vram_x = static_cast<std::uint16_t>(x),
                           .vram_y = static_cast<std::uint16_t>(y)};
}

[[nodiscard]] EffectSprite DecodeSprite(Bytes bytes, std::size_t at,
                                        const EffectTextureBinding* binding) {
  const std::uint32_t clut = HalfAt(bytes, at);
  const std::uint32_t tpage = HalfAt(bytes, at + kHalfBytes);
  std::size_t cursor = at + kWordBytes;
  EffectSprite sprite;
  sprite.page = PageOf(
      kPageColumn.Get(tpage) + (kPagesPerRow * kPageRow.Get(tpage)), binding);
  sprite.blend = static_cast<EffectBlend>(kPageBlend.Get(tpage));
  sprite.depth = static_cast<EffectTextureDepth>(kPageDepth.Get(tpage));
  sprite.semi_transparent = kClutSemiTransparent.Get(clut) != 0;
  sprite.palette = PaletteOf(kClutColumn.Get(clut) * kClutColumnPixels,
                             kClutRow.Get(clut), binding);
  sprite.u = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
  sprite.v = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
  sprite.width = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
  sprite.height = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
  for (std::int16_t& corner : sprite.corners) {
    corner = static_cast<std::int16_t>(HalfAt(bytes, cursor));
    cursor += kHalfBytes;
  }
  return sprite;
}

Result<EffectSprites> DecodeSprites(Bytes bytes,
                                    const EffectTextureBinding* binding,
                                    const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no table header", where));
  }
  const std::size_t tables = HalfAt(bytes, 0);
  const std::size_t sprites = HalfAt(bytes, kHalfBytes);
  const std::size_t header = kWordBytes + (tables * kWordBytes);
  if (sprites < header || sprites > bytes.size()) {
    return std::unexpected(
        std::format("{}: {} channels leave no room before the sprites at {}",
                    where, tables, sprites));
  }
  EffectSprites decoded;
  for (std::size_t table = 0; table < tables; ++table) {
    const std::size_t start = WordAt(bytes, kWordBytes + (table * kWordBytes));
    const std::size_t end =
        table + 1 < tables
            ? WordAt(bytes, kWordBytes + ((table + 1) * kWordBytes))
            : sprites;
    if (start < header || end < start || end > sprites ||
        (end - start) % kFrameRecordBytes != 0) {
      return std::unexpected(std::format(
          "{}: channel {} runs from {} to {}, outside the frame records", where,
          table, start, end));
    }
    EffectSpriteChannel channel;
    for (std::size_t at = start; at < end; at += kFrameRecordBytes) {
      channel.frames.push_back(
          {.first = static_cast<std::uint16_t>(HalfAt(bytes, at + kHalfBytes)),
           .count = static_cast<std::uint16_t>(HalfAt(bytes, at))});
    }
    decoded.channels.push_back(std::move(channel));
  }
  for (std::size_t at = sprites; at + kSpriteBytes <= bytes.size();
       at += kSpriteBytes) {
    decoded.sprites.push_back(DecodeSprite(bytes, at, binding));
  }
  return decoded;
}

void EncodeSpritePage(const EffectSprite& sprite,
                      const EffectTextureBinding& binding, std::size_t index,
                      Out& out) {
  std::uint32_t page = 0;
  if (const auto* image = std::get_if<EffectImagePage>(&sprite.page)) {
    const auto slot = SlotOfImage(binding, image->image);
    if (!slot) {
      out.Fail(std::format("{} sprite {}: page image '{}' is not bound",
                           out.Where(), index, image->image));
    }
    page = kEffectFirstTexturePage + slot.value_or(0);
  } else {
    page = std::get<EffectVramPage>(sprite.page).vram_page;
  }
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  if (const auto* image = std::get_if<EffectImagePalette>(&sprite.palette)) {
    if (!binding.palette || binding.palette->image != image->image) {
      out.Fail(std::format("{} sprite {}: palette image '{}' is not bound",
                           out.Where(), index, image->image));
    } else {
      x = kEffectPaletteX + image->entry;
      y = kEffectPaletteFirstRow + binding.palette->slot + image->row;
    }
  } else {
    const auto& vram = std::get<EffectVramPalette>(sprite.palette);
    x = vram.vram_x;
    y = vram.vram_y;
  }
  if (x % kClutColumnPixels != 0 || x >= kVramWidth ||
      y > static_cast<std::uint32_t>(kClutRow.Limit()) ||
      page >= kPagesPerRow * 2) {
    out.Fail(
        std::format("{} sprite {}: page {} or palette ({}, {}) is outside VRAM",
                    out.Where(), index, page, x, y));
  }
  std::uint64_t clut = 0;
  std::uint64_t clut_meaning = 0;
  out.Pack(clut, clut_meaning, (x / kClutColumnPixels) & kClutColumn.Limit(),
           kClutColumn, "palette x");
  out.Pack(clut, clut_meaning, y & kClutRow.Limit(), kClutRow, "palette y");
  out.Pack(clut, clut_meaning, sprite.semi_transparent ? 1 : 0,
           kClutSemiTransparent, "semi_transparent");
  std::uint64_t tpage = 0;
  std::uint64_t tpage_meaning = 0;
  out.Pack(tpage, tpage_meaning, page % kPagesPerRow, kPageColumn, "page");
  out.Pack(tpage, tpage_meaning, (page / kPagesPerRow) & 1, kPageRow, "page");
  out.Pack(tpage, tpage_meaning, static_cast<std::int64_t>(sprite.blend),
           kPageBlend, "blend");
  out.Pack(tpage, tpage_meaning, static_cast<std::int64_t>(sprite.depth),
           kPageDepth, "depth");
  out.U16(static_cast<std::uint32_t>(clut), kClutMeaning);
  out.U16(static_cast<std::uint32_t>(tpage), kPageMeaning);
}

void EncodeSprites(const EffectSprites& sprites,
                   const EffectTextureBinding& binding, Out& out) {
  std::size_t frames = 0;
  for (const EffectSpriteChannel& channel : sprites.channels) {
    frames += channel.frames.size();
  }
  const std::size_t header =
      kWordBytes + (sprites.channels.size() * kWordBytes);
  const std::size_t descriptors = header + (frames * kFrameRecordBytes);
  if (descriptors > kHalfMask) {
    out.Fail(std::format("{}: {} channel frames overflow the table",
                         out.Where(), frames));
  }
  out.U16(static_cast<std::uint32_t>(sprites.channels.size()));
  out.U16(static_cast<std::uint32_t>(descriptors & kHalfMask));
  std::size_t at = header;
  for (const EffectSpriteChannel& channel : sprites.channels) {
    out.U32(static_cast<std::uint32_t>(at));
    at += channel.frames.size() * kFrameRecordBytes;
  }
  for (const EffectSpriteChannel& channel : sprites.channels) {
    for (const EffectSpriteFrame& frame : channel.frames) {
      out.U16(frame.count);
      out.U16(frame.first);
    }
  }
  for (std::size_t index = 0; index < sprites.sprites.size(); ++index) {
    const EffectSprite& sprite = sprites.sprites[index];
    EncodeSpritePage(sprite, binding, index, out);
    out.U8(sprite.u);
    out.U8(sprite.v);
    out.U8(sprite.width);
    out.U8(sprite.height);
    for (const std::int16_t corner : sprite.corners) out.S16(corner);
  }
}

// --- Block 2: sprite programs

constexpr BitField kStepCommand{28, 4};
constexpr BitField kStepFrame{0, 16};
constexpr BitField kStepHold{16, 8};
constexpr BitField kStepDepth{24, 4};
constexpr BitField kStepX{0, 14};
constexpr BitField kStepY{14, 14};
enum class StepCommand : std::uint8_t { kFrame, kMove, kRestart, kStop };

Result<EffectSpriteProgram> DecodeSpriteProgram(Bytes bytes, std::size_t at,
                                                const std::string& where) {
  EffectSpriteProgram program;
  for (;; at += kWordBytes) {
    if (!Fits(bytes, at, kWordBytes)) {
      return std::unexpected(
          std::format("{}: the program runs past the block at {}", where, at));
    }
    const std::uint32_t word = WordAt(bytes, at);
    switch (static_cast<StepCommand>(kStepCommand.Get(word))) {
      case StepCommand::kFrame:
        program.steps.emplace_back(EffectShowFrame{
            .frame = static_cast<std::uint16_t>(kStepFrame.Get(word)),
            .hold = static_cast<std::uint8_t>(kStepHold.Get(word)),
            .depth = static_cast<std::uint8_t>(kStepDepth.Get(word))});
        break;
      case StepCommand::kMove:
        program.steps.emplace_back(EffectMoveSprite{
            .x = static_cast<std::int16_t>(kStepX.Signed(word)),
            .y = static_cast<std::int16_t>(kStepY.Signed(word))});
        break;
      case StepCommand::kRestart:
        program.steps.emplace_back(EffectRestartProgram{});
        return program;
      case StepCommand::kStop:
        program.steps.emplace_back(EffectStopProgram{});
        return program;
      default:
        return std::unexpected(std::format(
            "{}: step at {} has command {}, which no player handles", where, at,
            kStepCommand.Get(word)));
    }
  }
}

Result<std::vector<EffectSpriteProgram>> DecodeSpritePrograms(
    Bytes bytes, const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no program count", where));
  }
  const std::size_t count = WordAt(bytes, 0);
  if (!Fits(bytes, kWordBytes, count * kHalfBytes)) {
    return std::unexpected(
        std::format("{}: {} program offsets overflow the block", where, count));
  }
  std::vector<EffectSpriteProgram> programs;
  for (std::size_t index = 0; index < count; ++index) {
    auto program = DecodeSpriteProgram(
        bytes, HalfAt(bytes, kWordBytes + (index * kHalfBytes)),
        std::format("{} program {}", where, index));
    if (!program) return std::unexpected(program.error());
    programs.push_back(std::move(*program));
  }
  return programs;
}

void EncodeSpriteStep(const EffectSpriteStep& step, Out& out) {
  std::uint64_t word = 0;
  std::uint64_t meaning = kStepCommand.Mask();
  if (const auto* frame = std::get_if<EffectShowFrame>(&step)) {
    out.Pack(word, meaning, frame->frame, kStepFrame, "frame");
    out.Pack(word, meaning, frame->hold, kStepHold, "hold");
    out.Pack(word, meaning, frame->depth, kStepDepth, "depth");
  } else if (const auto* move = std::get_if<EffectMoveSprite>(&step)) {
    word |= std::uint64_t{static_cast<std::uint8_t>(StepCommand::kMove)}
            << kStepCommand.bit;
    out.PackSigned(word, meaning, move->x, kStepX, "x");
    out.PackSigned(word, meaning, move->y, kStepY, "y");
  } else {
    const StepCommand command =
        std::holds_alternative<EffectRestartProgram>(step)
            ? StepCommand::kRestart
            : StepCommand::kStop;
    word |= std::uint64_t{static_cast<std::uint8_t>(command)}
            << kStepCommand.bit;
  }
  out.U32(static_cast<std::uint32_t>(word),
          static_cast<std::uint32_t>(meaning));
}

void EncodeSpritePrograms(const std::vector<EffectSpriteProgram>& programs,
                          Out& out) {
  out.U32(static_cast<std::uint32_t>(programs.size()));
  const std::size_t table = out.Size();
  out.Zeros(programs.size() * kHalfBytes);
  out.Align(kWordBytes);
  for (std::size_t index = 0; index < programs.size(); ++index) {
    if (out.Size() > kHalfMask) {
      out.Fail(std::format("{}: program {} starts past offset 0xFFFF",
                           out.Where(), index));
    }
    out.Set(table + (index * kHalfBytes), kHalfBytes,
            {.value = out.Size() & kHalfMask});
    for (const EffectSpriteStep& step : programs[index].steps) {
      EncodeSpriteStep(step, out);
    }
  }
}

// --- Block 3: timelines

enum class TrackKind : std::uint8_t {
  kParticles = 1,
  kSounds = 2,
  kChildren = 3,
  kRenderers = 4,
  kVibrations = 5,
  kFirstColour = 6,
  kLastColour = 10,
  kActions = 12,
  kShakes = 13,
};
constexpr std::size_t kChildKeyBytes = 9;
constexpr std::size_t kVibrationKeyBytes = 2;
constexpr std::size_t kWideKeyBytes = 8;
constexpr BitField kTrackKind{0, 8};
constexpr BitField kTrackKeys{8, 8};

constexpr BitField kParticleDue{0, 8};
constexpr BitField kParticleDuration{8, 8};
constexpr BitField kParticleVariant{16, 4};
constexpr BitField kParticleIndex{20, 6};
constexpr BitField kParticleTransparency{26, 6};
constexpr BitField kDue9{0, 9};
constexpr BitField kSoundId{9, 9};
constexpr BitField kSoundSource{18, 2};
constexpr BitField kSoundPosition{20, 2};
constexpr BitField kSoundTransform{22, 6};
constexpr BitField kRendererLow{9, 9};
constexpr BitField kRendererId{18, 3};
constexpr BitField kRendererMiddle{21, 6};
constexpr BitField kRendererHigh{0, 16};
constexpr std::uint32_t kRendererLowLimit = 0x1FF;
constexpr std::uint32_t kRendererMiddleLimit = 0x3F;
constexpr BitField kVibrationPattern{9, 5};
constexpr BitField kVibrationAudience{14, 2};
constexpr BitField kActionCommand{9, 7};
constexpr BitField kActionFirst{16, 8};
constexpr BitField kActionSecond{24, 8};
constexpr BitField kShakeChannels{0, 4};
constexpr BitField kShakeCurve{4, 5};
constexpr BitField kShakeAmplitude{9, 7};
constexpr BitField kShakeStepCurve{16, 1};
constexpr BitField kShakeStep{17, 7};
constexpr BitField kShakeRandomCurve{24, 1};
constexpr BitField kShakeRandom{25, 7};
constexpr std::int32_t kColourBias = 0x80;

[[nodiscard]] std::size_t KeyBytes(std::uint8_t kind, std::size_t keys) {
  switch (static_cast<TrackKind>(kind)) {
    case TrackKind::kChildren:
      return kChildKeyBytes;
    case TrackKind::kRenderers:
    case TrackKind::kShakes:
      return keys * kWideKeyBytes;
    case TrackKind::kVibrations:
      return keys * kVibrationKeyBytes;
    default:
      if (kind >= static_cast<std::uint8_t>(TrackKind::kFirstColour) &&
          kind <= static_cast<std::uint8_t>(TrackKind::kLastColour)) {
        return keys * kWideKeyBytes;
      }
      return keys * kWordBytes;
  }
}

[[nodiscard]] EffectParticleKey ParticleKeyOf(std::uint32_t word) {
  return {.due = static_cast<std::uint8_t>(kParticleDue.Get(word)),
          .duration = static_cast<std::uint8_t>(kParticleDuration.Get(word)),
          .variant = static_cast<std::uint8_t>(kParticleVariant.Get(word)),
          .particle = static_cast<std::uint8_t>(kParticleIndex.Get(word)),
          .transparency =
              static_cast<std::uint8_t>(kParticleTransparency.Get(word))};
}
[[nodiscard]] EffectSoundKey SoundKeyOf(std::uint32_t word) {
  return {
      .due = static_cast<std::uint16_t>(kDue9.Get(word)),
      .sound = static_cast<std::uint16_t>(kSoundId.Get(word)),
      .source = static_cast<EffectSoundSource>(kSoundSource.Get(word)),
      .position = static_cast<EffectSoundPosition>(kSoundPosition.Get(word)),
      .transform = static_cast<std::uint8_t>(kSoundTransform.Get(word))};
}
[[nodiscard]] EffectRendererKey RendererKeyOf(std::uint32_t first,
                                              std::uint32_t second) {
  const std::uint32_t low =
      kRendererLow.Get(first) + (kRendererMiddle.Get(first) << kByteBits);
  return {.due = static_cast<std::uint16_t>(kDue9.Get(first)),
          .renderer = static_cast<std::uint8_t>(kRendererId.Get(first)),
          .parameter = low | (kRendererHigh.Get(second) << kBlockTypeShift)};
}
[[nodiscard]] EffectVibrationKey VibrationKeyOf(std::uint32_t half) {
  return {.due = static_cast<std::uint16_t>(kDue9.Get(half)),
          .pattern = static_cast<std::uint8_t>(kVibrationPattern.Get(half)),
          .audience = static_cast<EffectVibrationAudience>(
              kVibrationAudience.Get(half))};
}
[[nodiscard]] EffectColourKey ColourKeyOf(Bytes bytes, std::size_t at) {
  const auto channel = [&](std::size_t offset) {
    return static_cast<std::int8_t>(
        static_cast<std::int32_t>(ByteAt(bytes, at + offset)) - kColourBias);
  };
  constexpr std::size_t kRed = 4;
  constexpr std::size_t kGreen = 5;
  constexpr std::size_t kBlue = 6;
  constexpr std::size_t kMode = 7;
  return {.due = static_cast<std::int16_t>(HalfAt(bytes, at)),
          .duration = static_cast<std::int16_t>(HalfAt(bytes, at + kHalfBytes)),
          .red = channel(kRed),
          .green = channel(kGreen),
          .blue = channel(kBlue),
          .mode = static_cast<std::uint8_t>(ByteAt(bytes, at + kMode))};
}
[[nodiscard]] EffectActionKey ActionKeyOf(std::uint32_t word) {
  EffectActionKey key{
      .due = static_cast<std::uint16_t>(kDue9.Get(word)),
      .command = static_cast<std::uint8_t>(kActionCommand.Get(word)),
      .operands = {}};
  const EffectActionCommandSpec* spec = FindEffectActionCommand(key.command);
  const std::size_t operands = spec != nullptr ? spec->OperandCount() : 0;
  if (operands > 0) {
    key.operands[0] = static_cast<std::uint8_t>(kActionFirst.Get(word));
  }
  if (operands > 1) {
    key.operands[1] = static_cast<std::uint8_t>(kActionSecond.Get(word));
  }
  return key;
}
[[nodiscard]] EffectShakeKey ShakeKeyOf(std::uint32_t first,
                                        std::uint32_t second) {
  return {.due = static_cast<std::uint16_t>(kDue9.Get(first)),
          .channels = static_cast<std::uint8_t>(kShakeChannels.Get(second)),
          .curve = static_cast<std::uint8_t>(kShakeCurve.Get(second)),
          .amplitude = static_cast<std::uint8_t>(kShakeAmplitude.Get(second)),
          .step_uses_curve = kShakeStepCurve.Get(second) != 0,
          .step = static_cast<std::uint8_t>(kShakeStep.Get(second)),
          .random_uses_curve = kShakeRandomCurve.Get(second) != 0,
          .random = static_cast<std::uint8_t>(kShakeRandom.Get(second))};
}

template <class Track, class Decode>
Track KeysOf(std::size_t keys, std::size_t stride, std::size_t at,
             Decode decode) {
  Track track;
  for (std::size_t key = 0; key < keys; ++key) {
    track.keys.push_back(decode(at + (key * stride)));
  }
  return track;
}

[[nodiscard]] EffectTrack DecodeTrack(Bytes bytes, std::uint8_t kind,
                                      std::size_t keys, std::size_t at) {
  const auto word = [&](std::size_t offset) { return WordAt(bytes, offset); };
  switch (static_cast<TrackKind>(kind)) {
    case TrackKind::kParticles:
      return KeysOf<EffectParticleTrack>(
          keys, kWordBytes, at, [&](auto o) { return ParticleKeyOf(word(o)); });
    case TrackKind::kSounds:
      return KeysOf<EffectSoundTrack>(
          keys, kWordBytes, at, [&](auto o) { return SoundKeyOf(word(o)); });
    case TrackKind::kChildren: {
      EffectChildTrack track;
      std::size_t cursor = at;
      for (std::uint8_t& actor : track.key.actors) {
        actor = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
      }
      track.key.final_actor =
          static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
      track.key.frame = static_cast<std::uint8_t>(ByteAt(bytes, cursor++));
      track.key.delay = static_cast<std::uint8_t>(ByteAt(bytes, cursor));
      return track;
    }
    case TrackKind::kRenderers:
      return KeysOf<EffectRendererTrack>(keys, kWideKeyBytes, at, [&](auto o) {
        return RendererKeyOf(word(o), word(o + kWordBytes));
      });
    case TrackKind::kVibrations:
      return KeysOf<EffectVibrationTrack>(
          keys, kVibrationKeyBytes, at,
          [&](auto o) { return VibrationKeyOf(HalfAt(bytes, o)); });
    case TrackKind::kActions:
      return KeysOf<EffectActionTrack>(
          keys, kWordBytes, at, [&](auto o) { return ActionKeyOf(word(o)); });
    case TrackKind::kShakes:
      return KeysOf<EffectShakeTrack>(keys, kWideKeyBytes, at, [&](auto o) {
        return ShakeKeyOf(word(o), word(o + kWordBytes));
      });
    default:
      break;
  }
  if (kind >= static_cast<std::uint8_t>(TrackKind::kFirstColour) &&
      kind <= static_cast<std::uint8_t>(TrackKind::kLastColour)) {
    auto track = KeysOf<EffectColourTrack>(
        keys, kWideKeyBytes, at, [&](auto o) { return ColourKeyOf(bytes, o); });
    track.target = static_cast<EffectColourTarget>(
        kind - static_cast<std::uint8_t>(TrackKind::kFirstColour));
    return track;
  }
  return EffectIdleTrack{.kind = kind,
                         .key_count = static_cast<std::uint8_t>(keys)};
}

Result<EffectTimeline> DecodeTimeline(Bytes bytes, std::size_t at,
                                      const std::string& where) {
  if (!Fits(bytes, at, kWordBytes)) {
    return std::unexpected(std::format("{}: no track count at {}", where, at));
  }
  const std::size_t tracks = WordAt(bytes, at) & kByteMask;
  EffectTimeline timeline;
  for (std::size_t track = 0; track < tracks; ++track) {
    const std::size_t entry = at + kWordBytes + (track * kWordBytes);
    if (!Fits(bytes, entry, kWordBytes)) {
      return std::unexpected(
          std::format("{} track {}: no entry at {}", where, track, entry));
    }
    const std::uint32_t header = HalfAt(bytes, entry);
    const auto kind = static_cast<std::uint8_t>(kTrackKind.Get(header));
    const std::size_t keys = kTrackKeys.Get(header);
    const std::size_t data = HalfAt(bytes, entry + kHalfBytes);
    if (data % kWordBytes != 0 || !Fits(bytes, data, KeyBytes(kind, keys))) {
      return std::unexpected(
          std::format("{} track {}: {} keys of kind {} at {} leave the block",
                      where, track, keys, kind, data));
    }
    timeline.tracks.push_back(DecodeTrack(bytes, kind, keys, data));
  }
  return timeline;
}

Result<std::vector<EffectTimeline>> DecodeTimelines(Bytes bytes,
                                                    const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no timeline count", where));
  }
  const std::size_t count = WordAt(bytes, 0);
  if (!Fits(bytes, kWordBytes, count * kHalfBytes)) {
    return std::unexpected(std::format(
        "{}: {} timeline offsets overflow the block", where, count));
  }
  std::vector<EffectTimeline> timelines;
  for (std::size_t index = 0; index < count; ++index) {
    auto timeline =
        DecodeTimeline(bytes, HalfAt(bytes, kWordBytes + (index * kHalfBytes)),
                       std::format("{} timeline {}", where, index));
    if (!timeline) return std::unexpected(timeline.error());
    timelines.push_back(std::move(*timeline));
  }
  return timelines;
}

// A track's kind byte, key count and how many keys its encoding holds.
struct TrackShape {
  std::uint8_t kind = 0;
  std::size_t keys = 0;
  std::uint32_t header_meaning = kHalfMask;
};

[[nodiscard]] TrackShape ShapeOf(const EffectTrack& track) {
  return std::visit(
      [](const auto& typed) -> TrackShape {
        using T = std::decay_t<decltype(typed)>;
        if constexpr (std::is_same_v<T, EffectParticleTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kParticles),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectSoundTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kSounds),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectChildTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kChildren), 1,
                  kByteMask};
        } else if constexpr (std::is_same_v<T, EffectRendererTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kRenderers),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectVibrationTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kVibrations),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectColourTrack>) {
          return {static_cast<std::uint8_t>(
                      static_cast<std::uint8_t>(TrackKind::kFirstColour) +
                      static_cast<std::uint8_t>(typed.target)),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectActionTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kActions),
                  typed.keys.size()};
        } else if constexpr (std::is_same_v<T, EffectShakeTrack>) {
          return {static_cast<std::uint8_t>(TrackKind::kShakes),
                  typed.keys.size()};
        } else {
          return {typed.kind, typed.key_count};
        }
      },
      track);
}

void EncodeWord(Out& out, std::uint64_t word, std::uint64_t meaning) {
  out.U32(static_cast<std::uint32_t>(word),
          static_cast<std::uint32_t>(meaning));
}

void EncodeKey(const EffectParticleKey& key, Out& out) {
  std::uint64_t word = 0;
  std::uint64_t meaning = 0;
  out.Pack(word, meaning, key.due, kParticleDue, "due");
  out.Pack(word, meaning, key.duration, kParticleDuration, "duration");
  out.Pack(word, meaning, key.variant, kParticleVariant, "variant");
  out.Pack(word, meaning, key.particle, kParticleIndex, "particle");
  out.Pack(word, meaning, key.transparency, kParticleTransparency,
           "transparency");
  EncodeWord(out, word, meaning);
}
void EncodeKey(const EffectSoundKey& key, Out& out) {
  std::uint64_t word = 0;
  std::uint64_t meaning = 0;
  out.Pack(word, meaning, key.due, kDue9, "due");
  out.Pack(word, meaning, key.sound, kSoundId, "sound");
  out.Pack(word, meaning, static_cast<std::int64_t>(key.source), kSoundSource,
           "source");
  out.Pack(word, meaning, static_cast<std::int64_t>(key.position),
           kSoundPosition, "position");
  out.Pack(word, meaning, key.transform, kSoundTransform, "transform");
  EncodeWord(out, word, meaning);
}
void EncodeKey(const EffectRendererKey& key, Out& out) {
  const std::uint32_t low = key.parameter & kHalfMask;
  const std::uint32_t middle = std::min(low >> kByteBits, kRendererMiddleLimit);
  const std::uint32_t rest = low - (middle << kByteBits);
  if (rest > kRendererLowLimit) {
    out.Fail(std::format("{}: renderer parameter {:#x} does not fit its key",
                         out.Where(), key.parameter));
  }
  std::uint64_t first = 0;
  std::uint64_t meaning = 0;
  out.Pack(first, meaning, key.due, kDue9, "due");
  out.Pack(first, meaning, rest & kRendererLowLimit, kRendererLow, "parameter");
  out.Pack(first, meaning, key.renderer, kRendererId, "renderer");
  out.Pack(first, meaning, middle, kRendererMiddle, "parameter");
  EncodeWord(out, first, meaning);
  out.U32(key.parameter >> kBlockTypeShift, kHalfMask);
}
void EncodeKey(const EffectVibrationKey& key, Out& out) {
  std::uint64_t half = 0;
  std::uint64_t meaning = 0;
  out.Pack(half, meaning, key.due, kDue9, "due");
  out.Pack(half, meaning, key.pattern, kVibrationPattern, "pattern");
  out.Pack(half, meaning, static_cast<std::int64_t>(key.audience),
           kVibrationAudience, "audience");
  out.U16(static_cast<std::uint32_t>(half),
          static_cast<std::uint32_t>(meaning));
}
void EncodeKey(const EffectColourKey& key, Out& out) {
  out.S16(key.due);
  out.S16(key.duration);
  for (const std::int8_t channel : {key.red, key.green, key.blue}) {
    out.U8(static_cast<std::uint8_t>(channel + kColourBias));
  }
  out.U8(key.mode);
}
void EncodeKey(const EffectActionKey& key, Out& out) {
  std::uint64_t word = 0;
  std::uint64_t meaning = 0;
  out.Pack(word, meaning, key.due, kDue9, "due");
  out.Pack(word, meaning, key.command, kActionCommand, "command");
  const EffectActionCommandSpec* spec = FindEffectActionCommand(key.command);
  const std::size_t operands = spec != nullptr ? spec->OperandCount() : 0;
  if (operands > 0) {
    out.Pack(word, meaning, key.operands[0], kActionFirst, "operand");
  }
  if (operands > 1) {
    out.Pack(word, meaning, key.operands[1], kActionSecond, "operand");
  }
  EncodeWord(out, word, meaning);
}
void EncodeKey(const EffectShakeKey& key, Out& out) {
  std::uint64_t first = 0;
  std::uint64_t first_meaning = 0;
  out.Pack(first, first_meaning, key.due, kDue9, "due");
  EncodeWord(out, first, first_meaning);
  std::uint64_t second = 0;
  std::uint64_t meaning = 0;
  out.Pack(second, meaning, key.channels, kShakeChannels, "channels");
  out.Pack(second, meaning, key.curve, kShakeCurve, "curve");
  out.Pack(second, meaning, key.amplitude, kShakeAmplitude, "amplitude");
  out.Pack(second, meaning, key.step_uses_curve ? 1 : 0, kShakeStepCurve,
           "step_uses_curve");
  out.Pack(second, meaning, key.step, kShakeStep, "step");
  out.Pack(second, meaning, key.random_uses_curve ? 1 : 0, kShakeRandomCurve,
           "random_uses_curve");
  out.Pack(second, meaning, key.random, kShakeRandom, "random");
  EncodeWord(out, second, meaning);
}

void EncodeTrackKeys(const EffectTrack& track, Out& out) {
  std::visit(
      [&](const auto& typed) {
        using T = std::decay_t<decltype(typed)>;
        if constexpr (std::is_same_v<T, EffectChildTrack>) {
          for (const std::uint8_t actor : typed.key.actors) out.U8(actor);
          out.U8(typed.key.final_actor);
          out.U8(typed.key.frame);
          out.U8(typed.key.delay);
        } else if constexpr (std::is_same_v<T, EffectIdleTrack>) {
          out.Zeros(KeyBytes(typed.kind, typed.key_count));
        } else {
          for (const auto& key : typed.keys) EncodeKey(key, out);
        }
      },
      track);
}

// Every timeline's track count and entries come first, then every track's
// keys in timeline and track order, each from a word boundary.
void EncodeTimelines(const std::vector<EffectTimeline>& timelines, Out& out) {
  out.U32(static_cast<std::uint32_t>(timelines.size()));
  const std::size_t table = out.Size();
  out.Zeros(timelines.size() * kHalfBytes);
  out.Align(kWordBytes);
  std::vector<std::size_t> entries;
  for (std::size_t index = 0; index < timelines.size(); ++index) {
    const EffectTimeline& timeline = timelines[index];
    out.Set(table + (index * kHalfBytes), kHalfBytes,
            {.value = out.Size() & kHalfMask});
    if (timeline.tracks.size() > kByteMask) {
      out.Fail(std::format("{} timeline {}: {} tracks; at most 255",
                           out.Where(), index, timeline.tracks.size()));
    }
    out.U32(static_cast<std::uint32_t>(timeline.tracks.size()), kByteMask);
    entries.push_back(out.Size());
    out.Zeros(timeline.tracks.size() * kWordBytes);
  }
  for (std::size_t index = 0; index < timelines.size(); ++index) {
    const EffectTimeline& timeline = timelines[index];
    for (std::size_t track = 0; track < timeline.tracks.size(); ++track) {
      const TrackShape shape = ShapeOf(timeline.tracks[track]);
      if (shape.keys > kByteMask) {
        out.Fail(std::format("{} timeline {} track {}: {} keys; at most 255",
                             out.Where(), index, track, shape.keys));
      }
      out.Align(kWordBytes);
      const std::size_t entry = entries[index] + (track * kWordBytes);
      out.Set(entry, kHalfBytes,
              {.value = shape.kind | ((shape.keys & kByteMask) << kByteBits),
               .meaning = shape.header_meaning});
      out.Set(entry + kHalfBytes, kHalfBytes,
              {.value = out.Size() & kHalfMask});
      EncodeTrackKeys(timeline.tracks[track], out);
    }
  }
  out.Align(kWordBytes);
  if (out.Size() > kHalfMask) {
    out.Fail(std::format("{}: timelines exceed offset 0xFFFF", out.Where()));
  }
}

// --- Block 4: curves

Result<std::vector<std::vector<std::uint8_t>>> DecodeCurves(
    Bytes bytes, const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no curve header", where));
  }
  const std::size_t count = HalfAt(bytes, 0);
  const std::size_t data = HalfAt(bytes, kHalfBytes);
  if (data != kWordBytes + count || data > bytes.size()) {
    return std::unexpected(
        std::format("{}: {} curves start at {}, not after their sizes", where,
                    count, data));
  }
  std::vector<std::vector<std::uint8_t>> curves;
  std::size_t at = data;
  for (std::size_t curve = 0; curve < count; ++curve) {
    const std::size_t size = ByteAt(bytes, kWordBytes + curve);
    if (!Fits(bytes, at, size)) {
      return std::unexpected(
          std::format("{}: curve {} runs past the block", where, curve));
    }
    std::vector<std::uint8_t> samples;
    for (std::size_t sample = 0; sample < size; ++sample) {
      samples.push_back(static_cast<std::uint8_t>(ByteAt(bytes, at + sample)));
    }
    curves.push_back(std::move(samples));
    at += size;
  }
  return curves;
}

void EncodeCurves(const std::vector<std::vector<std::uint8_t>>& curves,
                  Out& out) {
  out.U16(static_cast<std::uint32_t>(curves.size()));
  out.U16(static_cast<std::uint32_t>(kWordBytes + curves.size()));
  for (std::size_t curve = 0; curve < curves.size(); ++curve) {
    if (curves[curve].size() > kByteMask) {
      out.Fail(std::format("{} curve {}: {} samples; at most 255", out.Where(),
                           curve, curves[curve].size()));
    }
    out.U8(static_cast<std::uint32_t>(curves[curve].size() & kByteMask));
  }
  for (const auto& samples : curves) {
    for (const std::uint8_t sample : samples) out.U8(sample);
  }
}

// --- Block 5: particle emitters

constexpr std::size_t kParticleBytes = 0xCC;
constexpr BitField kParticleFlags{0, 26};
constexpr BitField kParticleMode{26, 6};
constexpr BitField kAnchorField{0, 3};
constexpr BitField kShapeField{3, 3};
constexpr BitField kAttractionField{6, 3};
constexpr BitField kDistributionField{11, 2};
constexpr BitField kDirectionField{13, 3};
constexpr BitField kFollowVelocity{16, 1};
constexpr BitField kEffectView{17, 1};
constexpr BitField kRotateSpawnOffsets{18, 1};
constexpr BitField kCullBelow{19, 1};
constexpr std::size_t kParticleCurves = 16;

// Reads a block in order.
class In {
 public:
  In(Bytes bytes, std::size_t at) : bytes_(bytes), at_(at) {}
  std::uint8_t U8() { return static_cast<std::uint8_t>(ByteAt(bytes_, at_++)); }
  std::int16_t S16() {
    const auto value = static_cast<std::int16_t>(HalfAt(bytes_, at_));
    at_ += kHalfBytes;
    return value;
  }
  std::uint16_t U16() { return static_cast<std::uint16_t>(S16()); }
  std::uint32_t U32() {
    const std::uint32_t value = WordAt(bytes_, at_);
    at_ += kWordBytes;
    return value;
  }
  EffectSpan Span() { return {S16(), S16()}; }
  EffectAxes Axes() { return {.x = Span(), .y = Span(), .z = Span()}; }

 private:
  Bytes bytes_;
  std::size_t at_;
};

void PutSpan(Out& out, const EffectSpan& span) {
  out.S16(span[0]);
  out.S16(span[1]);
}
void PutAxes(Out& out, const EffectAxes& axes) {
  PutSpan(out, axes.x);
  PutSpan(out, axes.y);
  PutSpan(out, axes.z);
}

// The particle record's curve bytes, in record order.
enum ParticleCurve : std::uint8_t {
  kCurvePosition,
  kCurveExtent,
  kCurveDirection,
  kCurveDirectionJitter,
  kCurveSpeed,
  kCurveForce,
  kCurveAcceleration,
  kCurveAttractionOffset,
  kCurveAttractionJitter,
  kCurveAttraction,
  kCurveMass,
  kCurveGravityScale,
  kCurveLifetime,
  kCurveCount,
  kCurveInterval,
  kCurveInnerExtent,
};

void DecodeParticleFlags(std::uint32_t word, EffectParticle& particle) {
  const std::uint32_t flags = kParticleFlags.Get(word);
  particle.anchor = static_cast<EffectParticleAnchor>(kAnchorField.Get(flags));
  particle.shape = static_cast<EffectSpawnShape>(kShapeField.Get(flags));
  particle.attraction_target =
      static_cast<EffectAttractionTarget>(kAttractionField.Get(flags));
  particle.distribution =
      static_cast<EffectSpawnDistribution>(kDistributionField.Get(flags));
  particle.direction_mode =
      static_cast<EffectParticleDirection>(kDirectionField.Get(flags));
  particle.follow_velocity = kFollowVelocity.Get(flags) != 0;
  particle.effect_view = kEffectView.Get(flags) != 0;
  particle.rotate_spawn_offsets = kRotateSpawnOffsets.Get(flags) != 0;
  particle.cull_below = kCullBelow.Get(flags) != 0;
  particle.transparency = static_cast<std::uint8_t>(kParticleMode.Get(word));
}

[[nodiscard]] EffectParticle DecodeParticle(Bytes bytes, std::size_t at) {
  In in(bytes, at);
  EffectParticle particle;
  particle.sprite_program = in.U8();
  particle.sprite_channel = in.U8();
  particle.end_particle = ReferenceOf(in.U8());
  particle.tick_particle = ReferenceOf(in.U8());
  DecodeParticleFlags(in.U32(), particle);
  std::array<EffectCurveRef, kParticleCurves> curves{};
  for (EffectCurveRef& curve : curves) curve = CurveOf(in.U8());
  particle.position = {.curve = curves[kCurvePosition], .axes = in.Axes()};
  particle.extent = {.curve = curves[kCurveExtent], .axes = in.Axes()};
  particle.inner_extent = {.curve = curves[kCurveInnerExtent],
                           .value = in.Span()};
  particle.direction = {.curve = curves[kCurveDirection], .axes = in.Axes()};
  particle.direction_jitter = {.curve = curves[kCurveDirectionJitter],
                               .axes = in.Axes()};
  particle.force.curve = curves[kCurveForce];
  particle.force.min = in.Axes();
  particle.force.max = in.Axes();
  particle.acceleration.curve = curves[kCurveAcceleration];
  particle.acceleration.min = in.Axes();
  particle.acceleration.max = in.Axes();
  particle.attraction_offset = {.curve = curves[kCurveAttractionOffset],
                                .axes = in.Axes()};
  particle.attraction_jitter = {.curve = curves[kCurveAttractionJitter],
                                .axes = in.Axes()};
  for (auto [pair, curve] :
       {std::pair{&particle.mass, kCurveMass},
        std::pair{&particle.gravity_scale, kCurveGravityScale},
        std::pair{&particle.speed, kCurveSpeed},
        std::pair{&particle.attraction, kCurveAttraction},
        std::pair{&particle.lifetime, kCurveLifetime}}) {
    pair->curve = curves.at(curve);
    pair->min = in.Span();
    pair->max = in.Span();
  }
  particle.count = {.curve = curves[kCurveCount], .value = in.Span()};
  particle.interval = {.curve = curves[kCurveInterval], .value = in.Span()};
  particle.red_curve = CurveOf(in.U8());
  particle.green_curve = CurveOf(in.U8());
  particle.blue_curve = CurveOf(in.U8());
  static_cast<void>(in.U8());
  particle.transform = in.U8();
  particle.attraction_transform = in.U8();
  particle.ring_segments = in.U8();
  particle.ring_positions = in.U8();
  return particle;
}

Result<std::vector<EffectParticle>> DecodeParticles(Bytes bytes,
                                                    const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no emitter count", where));
  }
  const std::size_t count = WordAt(bytes, 0);
  if (!Fits(bytes, kWordBytes, count * kParticleBytes)) {
    return std::unexpected(
        std::format("{}: {} emitters overflow the block", where, count));
  }
  std::vector<EffectParticle> particles;
  for (std::size_t index = 0; index < count; ++index) {
    particles.push_back(
        DecodeParticle(bytes, kWordBytes + (index * kParticleBytes)));
  }
  return particles;
}

void EncodeParticleFlags(const EffectParticle& particle, Out& out) {
  std::uint64_t word = 0;
  std::uint64_t meaning = 0;
  out.Pack(word, meaning, static_cast<std::int64_t>(particle.anchor),
           kAnchorField, "anchor");
  out.Pack(word, meaning, static_cast<std::int64_t>(particle.shape),
           kShapeField, "shape");
  out.Pack(word, meaning, static_cast<std::int64_t>(particle.attraction_target),
           kAttractionField, "attraction_target");
  out.Pack(word, meaning, static_cast<std::int64_t>(particle.distribution),
           kDistributionField, "distribution");
  out.Pack(word, meaning, static_cast<std::int64_t>(particle.direction_mode),
           kDirectionField, "direction_mode");
  out.Pack(word, meaning, particle.follow_velocity ? 1 : 0, kFollowVelocity,
           "follow_velocity");
  out.Pack(word, meaning, particle.effect_view ? 1 : 0, kEffectView,
           "effect_view");
  out.Pack(word, meaning, particle.rotate_spawn_offsets ? 1 : 0,
           kRotateSpawnOffsets, "rotate_spawn_offsets");
  out.Pack(word, meaning, particle.cull_below ? 1 : 0, kCullBelow,
           "cull_below");
  out.Pack(word, meaning, particle.transparency, kParticleMode, "transparency");
  EncodeWord(out, word, meaning);
}

void EncodeParticle(const EffectParticle& particle, Out& out) {
  out.U8(particle.sprite_program);
  out.U8(particle.sprite_channel);
  out.U8(StoredReference(particle.end_particle));
  out.U8(StoredReference(particle.tick_particle));
  EncodeParticleFlags(particle, out);
  std::array<EffectCurveRef, kParticleCurves> curves{};
  curves[kCurvePosition] = particle.position.curve;
  curves[kCurveExtent] = particle.extent.curve;
  curves[kCurveDirection] = particle.direction.curve;
  curves[kCurveDirectionJitter] = particle.direction_jitter.curve;
  curves[kCurveSpeed] = particle.speed.curve;
  curves[kCurveForce] = particle.force.curve;
  curves[kCurveAcceleration] = particle.acceleration.curve;
  curves[kCurveAttractionOffset] = particle.attraction_offset.curve;
  curves[kCurveAttractionJitter] = particle.attraction_jitter.curve;
  curves[kCurveAttraction] = particle.attraction.curve;
  curves[kCurveMass] = particle.mass.curve;
  curves[kCurveGravityScale] = particle.gravity_scale.curve;
  curves[kCurveLifetime] = particle.lifetime.curve;
  curves[kCurveCount] = particle.count.curve;
  curves[kCurveInterval] = particle.interval.curve;
  curves[kCurveInnerExtent] = particle.inner_extent.curve;
  for (const EffectCurveRef& curve : curves) out.U8(StoredCurve(curve));
  PutAxes(out, particle.position.axes);
  PutAxes(out, particle.extent.axes);
  PutSpan(out, particle.inner_extent.value);
  PutAxes(out, particle.direction.axes);
  PutAxes(out, particle.direction_jitter.axes);
  PutAxes(out, particle.force.min);
  PutAxes(out, particle.force.max);
  PutAxes(out, particle.acceleration.min);
  PutAxes(out, particle.acceleration.max);
  PutAxes(out, particle.attraction_offset.axes);
  PutAxes(out, particle.attraction_jitter.axes);
  for (const EffectPairRange* pair :
       {&particle.mass, &particle.gravity_scale, &particle.speed,
        &particle.attraction, &particle.lifetime}) {
    PutSpan(out, pair->min);
    PutSpan(out, pair->max);
  }
  PutSpan(out, particle.count.value);
  PutSpan(out, particle.interval.value);
  out.U8(StoredCurve(particle.red_curve));
  out.U8(StoredCurve(particle.green_curve));
  out.U8(StoredCurve(particle.blue_curve));
  out.Zeros(1);
  out.U8(particle.transform);
  out.U8(particle.attraction_transform);
  out.U8(particle.ring_segments);
  out.U8(particle.ring_positions);
}

void EncodeParticles(const std::vector<EffectParticle>& particles, Out& out) {
  out.U32(static_cast<std::uint32_t>(particles.size()));
  for (const EffectParticle& particle : particles) {
    EncodeParticle(particle, out);
  }
}

// --- Block 8: the effect script

using Role = EffectOperandRole;
constexpr std::array<EffectOperandSpec, 1> kTargetOnly{{
    {"target", 0, 16, Role::kTarget},
}};
constexpr std::array<EffectOperandSpec, 1> kScriptOnly{{
    {"script", 0, 16, Role::kTarget},
}};
constexpr std::array<EffectOperandSpec, 1> kChildScript{{
    {"child_script", 0, 16, Role::kTarget},
}};
constexpr std::array<EffectOperandSpec, 1> kSelector{{
    {"selector", 0, 8, Role::kValue},
}};
constexpr std::array<EffectOperandSpec, 2> kRenderer{{
    {"renderer", 0, 8, Role::kValue},
    {"parameter", 8, 32, Role::kValue},
}};
constexpr std::array<EffectOperandSpec, 2> kTimelineLoop{{
    {"timeline", 0, 8, Role::kTimeline},
    {"loop", 0, 0, Role::kFixedTarget},
}};
constexpr std::array<EffectOperandSpec, 2> kSetRegister{{
    {"register", 0, 8, Role::kValue},
    {"value", 8, 16, Role::kValue},
}};
constexpr std::array<EffectOperandSpec, 3> kRegisterBranch{{
    {"register", 0, 8, Role::kValue},
    {"value", 8, 16, Role::kValue},
    {"target", 24, 16, Role::kTarget},
}};
constexpr std::array<EffectOperandSpec, 2> kCountBranch{{
    {"count", 0, 8, Role::kValue},
    {"target", 8, 16, Role::kTarget},
}};
constexpr std::array<EffectOperandSpec, 1> kRegister{{
    {"register", 0, 8, Role::kValue},
}};
constexpr std::array<EffectOperandSpec, 4> kColourCurves{{
    {"particle", 0, 6, Role::kParticle},
    {"red", 6, 6, Role::kCurve},
    {"green", 12, 6, Role::kCurve},
    {"blue", 18, 6, Role::kCurve},
}};

constexpr std::array<EffectOpcodeSpec, 31> kOpcodes{{
    {0, "yield", 3, kTargetOnly},
    {1, "jump", 3, kTargetOnly},
    {2, "spawn_script", 3, kScriptOnly},
    {3, "end", 1, {}},
    {4, "set_script_selector", 2, kSelector},
    {5, "attach_renderer", 6, kRenderer},
    {6, "branch_if_renderers_finished", 3, kTargetOnly},
    {7, "load_timeline_and_loop", 2, kTimelineLoop},
    {8, "branch_if_action_variant_cleared", 3, kTargetOnly},
    {11, "tick_renderers", 1, {}},
    {12, "tick_transforms", 1, {}},
    {13, "set_vertical_offset", 1, {}},
    {14, "initialize_transforms", 1, {}},
    {15, "load_action_variant", 1, {}},
    {16, "set_register", 4, kSetRegister},
    {17, "branch_if_register_equal", 6, kRegisterBranch},
    {22, "branch_if_particle_count", 4, kCountBranch},
    {32, "emit_particles", 2, kRegister},
    {33, "tick_particles", 1, {}},
    {34, "refresh_particle_environment", 1, {}},
    {35, "signal_source_actor", 1, {}},
    {36, "clear_action_variant", 1, {}},
    {40, "nop", 1, {}},
    {41, "load_register_timeline", 2, kRegister},
    {42, "tick_timeline", 3, kChildScript},
    {43, "branch_if_timeline_finished", 3, kTargetOnly},
    {44, "free_timeline", 1, {}},
    {45, "set_particle_color_curves", 4, kColourCurves},
    {46, "paired_color_preset", 1, {}},
    {47, "complete_child_script", 1, {}},
    {48, "color_preset_table", 1, {}},
}};
constexpr EffectOpcodeSpec kInvalidOpcode{0, "invalid", 1, {}};
constexpr std::array<EffectOpcodeSpec, kEffectOpcodeLimit> BuildOpcodeTable() {
  std::array<EffectOpcodeSpec, kEffectOpcodeLimit> table{};
  for (std::size_t code = 0; code < table.size(); ++code) {
    table.at(code) = kInvalidOpcode;
    table.at(code).opcode = static_cast<std::uint8_t>(code);
  }
  for (const EffectOpcodeSpec& spec : kOpcodes) {
    if (!spec.name.empty()) table.at(spec.opcode) = spec;
  }
  return table;
}
constexpr auto kOpcodeTable = BuildOpcodeTable();

[[nodiscard]] bool AllZero(Bytes bytes, std::size_t from) {
  return std::all_of(bytes.begin() + static_cast<std::ptrdiff_t>(from),
                     bytes.end(), [](std::byte b) { return b == std::byte{}; });
}

// A decoded instruction whose targets are still byte offsets.
struct RawInstruction {
  std::size_t at = 0;
  EffectInstruction instruction;
};

// Whether the script never runs the instruction after `opcode`: yield, jump
// and end leave it, and load_timeline_and_loop moves to the fixed loop.
[[nodiscard]] constexpr bool LeavesFlow(std::uint8_t opcode) {
  constexpr std::uint8_t kYield = 0;
  constexpr std::uint8_t kJump = 1;
  constexpr std::uint8_t kEnd = 3;
  constexpr std::uint8_t kTimelineLoop = 7;
  return opcode == kYield || opcode == kJump || opcode == kEnd ||
         opcode == kTimelineLoop;
}

// The instructions from byte 0 up to the last one a target or the previous
// instruction reaches; what follows is padding (often not zero).
Result<std::vector<RawInstruction>> ReadInstructions(Bytes bytes,
                                                     const std::string& where) {
  std::vector<RawInstruction> raw;
  std::size_t reach = 0;
  std::size_t at = 0;
  bool flows = true;
  while (at < bytes.size()) {
    if (at >= reach && (!flows || AllZero(bytes, at))) break;
    const auto opcode = static_cast<std::uint8_t>(ByteAt(bytes, at));
    if (opcode >= kEffectOpcodeLimit) {
      return std::unexpected(
          std::format("{}: byte {} holds opcode {}, which ends the instance",
                      where, at, opcode));
    }
    const EffectOpcodeSpec& spec = kOpcodeTable.at(opcode);
    if (!Fits(bytes, at, spec.bytes)) {
      return std::unexpected(std::format(
          "{}: {} at byte {} runs past the block", where, spec.name, at));
    }
    const std::uint64_t operands =
        LittleEndian(bytes, at + 1, std::size_t{spec.bytes} - 1);
    RawInstruction instruction{.at = at, .instruction = {.opcode = opcode}};
    for (std::size_t index = 0; index < spec.operands.size(); ++index) {
      const EffectOperandSpec& operand = spec.operands[index];
      const BitField field{operand.bit, operand.width};
      std::uint32_t value = operand.role == Role::kFixedTarget
                                ? kEffectFixedLoopOffset
                                : field.Get(operands);
      if (operand.role == Role::kTarget || operand.role == Role::kFixedTarget) {
        reach = std::max<std::size_t>(reach, std::size_t{value} + 1);
      }
      instruction.instruction.operands.at(index) = value;
    }
    raw.push_back(instruction);
    flows = !LeavesFlow(opcode);
    at += spec.bytes;
  }
  return raw;
}

Result<std::vector<EffectInstruction>> DecodeScript(Bytes bytes,
                                                    const std::string& where) {
  auto raw = ReadInstructions(bytes, where);
  if (!raw) return std::unexpected(raw.error());
  std::map<std::size_t, std::uint32_t> index_of;
  for (std::size_t index = 0; index < raw->size(); ++index) {
    index_of.emplace((*raw)[index].at, static_cast<std::uint32_t>(index));
  }
  std::vector<EffectInstruction> script;
  for (const RawInstruction& instruction : *raw) {
    EffectInstruction decoded = instruction.instruction;
    const EffectOpcodeSpec& spec = kOpcodeTable.at(decoded.opcode);
    for (std::size_t index = 0; index < spec.operands.size(); ++index) {
      const Role role = spec.operands[index].role;
      if (role != Role::kTarget && role != Role::kFixedTarget) continue;
      const auto found = index_of.find(decoded.operands.at(index));
      if (found == index_of.end()) {
        return std::unexpected(std::format(
            "{}: {} at byte {} targets byte {}, which starts no instruction",
            where, spec.name, instruction.at, decoded.operands.at(index)));
      }
      decoded.operands.at(index) = found->second;
    }
    script.push_back(decoded);
  }
  return script;
}

void EncodeScript(const std::vector<EffectInstruction>& script, Out& out) {
  std::vector<std::size_t> offsets;
  std::size_t at = 0;
  for (const EffectInstruction& instruction : script) {
    offsets.push_back(at);
    if (instruction.opcode >= kEffectOpcodeLimit) {
      out.Fail(std::format("{}: opcode {} ends the instance", out.Where(),
                           instruction.opcode));
      return;
    }
    at += kOpcodeTable.at(instruction.opcode).bytes;
  }
  for (std::size_t index = 0; index < script.size(); ++index) {
    const EffectInstruction& instruction = script[index];
    const EffectOpcodeSpec& spec = kOpcodeTable.at(instruction.opcode);
    std::uint64_t word = 0;
    std::uint64_t meaning = 0;
    const std::string name =
        std::format("instruction {} ({})", index, spec.name);
    for (std::size_t operand = 0; operand < spec.operands.size(); ++operand) {
      const EffectOperandSpec& field = spec.operands[operand];
      std::int64_t value = instruction.operands.at(operand);
      if (field.role == Role::kTarget || field.role == Role::kFixedTarget) {
        if (value < 0 || static_cast<std::size_t>(value) >= offsets.size()) {
          out.Fail(std::format("{} {}: {} {} is past the last instruction",
                               out.Where(), name, field.name, value));
          continue;
        }
        value = static_cast<std::int64_t>(offsets.at(value));
      }
      if (field.role == Role::kFixedTarget) {
        if (value != kEffectFixedLoopOffset) {
          out.Fail(std::format(
              "{} {}: the loop instruction must start at byte {:#x}",
              out.Where(), name, kEffectFixedLoopOffset));
        }
        continue;
      }
      out.Pack(word, meaning, value, BitField{field.bit, field.width},
               field.name);
    }
    out.U8(instruction.opcode);
    out.Put(std::size_t{spec.bytes} - 1, {.value = word, .meaning = meaning});
  }
}

// --- Block 9: parameters

constexpr std::size_t kParameterBytes = 0x16;
constexpr std::size_t kShortTimelineMap = 2;
constexpr std::size_t kTimelineMapEntries = 4;

Result<EffectParameters> DecodeParameters(Bytes bytes,
                                          const std::string& where) {
  if (bytes.size() < kParameterBytes + kShortTimelineMap) {
    return std::unexpected(std::format("{}: {} bytes; at least {}", where,
                                       bytes.size(),
                                       kParameterBytes + kShortTimelineMap));
  }
  In in(bytes, 0);
  EffectParameters parameters;
  parameters.gravity.axes = in.Axes();
  parameters.drag.value = in.Span();
  static_cast<void>(in.U16());
  parameters.gravity.curve = CurveOf(in.U8());
  parameters.drag.curve = CurveOf(in.U8());
  parameters.track_count = in.U8();
  parameters.transform_count = in.U8();
  const std::size_t entries =
      bytes.size() >= kParameterBytes + kTimelineMapEntries
          ? kTimelineMapEntries
          : kShortTimelineMap;
  for (std::size_t entry = 0; entry < entries; ++entry) {
    parameters.timeline_map.push_back(ReferenceOf(in.U8()));
  }
  return parameters;
}

void EncodeParameters(const EffectParameters& parameters,
                      std::optional<std::size_t> held, Out& out) {
  const std::size_t transforms =
      held.value_or(parameters.transform_count.value_or(0));
  PutAxes(out, parameters.gravity.axes);
  PutSpan(out, parameters.drag.value);
  out.Zeros(kHalfBytes);
  out.U8(StoredCurve(parameters.gravity.curve));
  out.U8(StoredCurve(parameters.drag.curve));
  out.U8(parameters.track_count);
  if (transforms > kByteMask) {
    out.Fail(
        std::format("{}: {} transforms; at most 255", out.Where(), transforms));
  }
  out.U8(static_cast<std::uint32_t>(transforms & kByteMask));
  if (parameters.timeline_map.size() != kShortTimelineMap &&
      parameters.timeline_map.size() != kTimelineMapEntries) {
    out.Fail(std::format("{}: the timeline map has {} entries; 2 or 4",
                         out.Where(), parameters.timeline_map.size()));
  }
  for (const auto& entry : parameters.timeline_map) {
    out.U8(StoredReference(entry));
  }
}

// --- Block 10: transforms

constexpr std::size_t kTransformBytes = 0x38;
constexpr BitField kAnimated{0, 1};
constexpr BitField kAttached{1, 1};
constexpr BitField kKeepEndpointBone{2, 1};
constexpr BitField kAttachSource{3, 2};
constexpr BitField kTrackAttachment{5, 1};
constexpr BitField kAbsolute{6, 1};
constexpr BitField kTargeted{7, 1};
constexpr BitField kTrackTarget{8, 1};
constexpr BitField kKeepTargetBone{9, 1};
constexpr BitField kTargetSource{10, 2};
constexpr BitField kMotion{12, 2};
constexpr BitField kFacing{14, 2};
constexpr BitField kTargetActor{0, 5};
constexpr BitField kEasing{5, 2};
constexpr BitField kFromSavedTarget{7, 1};
constexpr BitField kTargetBone{8, 8};
constexpr BitField kSteps{0, 8};
constexpr BitField kRadius{8, 4};
constexpr BitField kRadiusJitter{12, 4};
constexpr BitField kAngle{0, 4};
constexpr BitField kAngleJitter{4, 4};
constexpr BitField kControlDepth1{8, 4};
constexpr BitField kControlDepth2{12, 4};

void DecodeTransformFlags(std::uint32_t flags, EffectTransform& transform) {
  transform.animated = kAnimated.Get(flags) != 0;
  transform.attached = kAttached.Get(flags) != 0;
  transform.keep_endpoint_bone = kKeepEndpointBone.Get(flags) != 0;
  transform.attach_source =
      static_cast<EffectAttachSource>(kAttachSource.Get(flags));
  transform.track_attachment = kTrackAttachment.Get(flags) != 0;
  transform.absolute = kAbsolute.Get(flags) != 0;
  transform.targeted = kTargeted.Get(flags) != 0;
  transform.track_target = kTrackTarget.Get(flags) != 0;
  transform.keep_target_bone = kKeepTargetBone.Get(flags) != 0;
  transform.target_source =
      static_cast<EffectAttachSource>(kTargetSource.Get(flags));
  transform.motion = static_cast<EffectTransformMotion>(kMotion.Get(flags));
  transform.facing = static_cast<EffectTransformFacing>(kFacing.Get(flags));
}

[[nodiscard]] EffectTransform DecodeTransform(Bytes bytes, std::size_t at) {
  In in(bytes, at);
  EffectTransform transform;
  DecodeTransformFlags(in.U16(), transform);
  transform.attach_actor = in.U8();
  transform.attach_bone = in.U8();
  transform.translation.curve = CurveOf(in.U8());
  transform.motion_curve = in.U8();
  transform.rotation.curve = CurveOf(in.U8());
  transform.scale.curve = CurveOf(in.U8());
  transform.rotation_x = in.U16();
  const std::uint32_t mode = in.U16();
  transform.target_actor = static_cast<std::uint8_t>(kTargetActor.Get(mode));
  transform.easing = static_cast<EffectTransformEasing>(kEasing.Get(mode));
  transform.from_saved_target = kFromSavedTarget.Get(mode) != 0;
  transform.target_bone = static_cast<std::uint8_t>(kTargetBone.Get(mode));
  transform.rotation_y = in.U16();
  const std::uint32_t limit = in.U16();
  transform.steps = static_cast<std::uint8_t>(kSteps.Get(limit));
  transform.radius = static_cast<std::uint8_t>(kRadius.Get(limit));
  transform.radius_jitter = static_cast<std::uint8_t>(kRadiusJitter.Get(limit));
  transform.rotation_z = in.U16();
  const std::uint32_t shape = in.U16();
  transform.angle = static_cast<std::uint8_t>(kAngle.Get(shape));
  transform.angle_jitter = static_cast<std::uint8_t>(kAngleJitter.Get(shape));
  transform.control_depth1 =
      static_cast<std::uint8_t>(kControlDepth1.Get(shape));
  transform.control_depth2 =
      static_cast<std::uint8_t>(kControlDepth2.Get(shape));
  transform.rotation.axes = in.Axes();
  transform.translation.axes = in.Axes();
  transform.scale.axes = in.Axes();
  return transform;
}

[[nodiscard]] std::vector<EffectTransform> DecodeTransforms(Bytes bytes) {
  std::vector<EffectTransform> transforms;
  for (std::size_t at = 0; at + kTransformBytes <= bytes.size();
       at += kTransformBytes) {
    transforms.push_back(DecodeTransform(bytes, at));
  }
  return transforms;
}

void EncodeTransformFlags(const EffectTransform& transform, Out& out) {
  std::uint64_t flags = 0;
  std::uint64_t meaning = 0;
  const auto flag = [&](bool value, BitField field, std::string_view name) {
    out.Pack(flags, meaning, value ? 1 : 0, field, name);
  };
  flag(transform.animated, kAnimated, "animated");
  flag(transform.attached, kAttached, "attached");
  flag(transform.keep_endpoint_bone, kKeepEndpointBone, "keep_endpoint_bone");
  out.Pack(flags, meaning, static_cast<std::int64_t>(transform.attach_source),
           kAttachSource, "attach_source");
  flag(transform.track_attachment, kTrackAttachment, "track_attachment");
  flag(transform.absolute, kAbsolute, "absolute");
  flag(transform.targeted, kTargeted, "targeted");
  flag(transform.track_target, kTrackTarget, "track_target");
  flag(transform.keep_target_bone, kKeepTargetBone, "keep_target_bone");
  out.Pack(flags, meaning, static_cast<std::int64_t>(transform.target_source),
           kTargetSource, "target_source");
  out.Pack(flags, meaning, static_cast<std::int64_t>(transform.motion), kMotion,
           "motion");
  out.Pack(flags, meaning, static_cast<std::int64_t>(transform.facing), kFacing,
           "facing");
  out.U16(static_cast<std::uint32_t>(flags),
          static_cast<std::uint32_t>(meaning));
}

void EncodeTransform(const EffectTransform& transform, Out& out) {
  EncodeTransformFlags(transform, out);
  out.U8(transform.attach_actor);
  out.U8(transform.attach_bone);
  out.U8(StoredCurve(transform.translation.curve));
  out.U8(transform.motion_curve);
  out.U8(StoredCurve(transform.rotation.curve));
  out.U8(StoredCurve(transform.scale.curve));
  out.U16(transform.rotation_x);
  std::uint64_t mode = 0;
  std::uint64_t meaning = 0;
  out.Pack(mode, meaning, transform.target_actor, kTargetActor, "target_actor");
  out.Pack(mode, meaning, static_cast<std::int64_t>(transform.easing), kEasing,
           "easing");
  out.Pack(mode, meaning, transform.from_saved_target ? 1 : 0, kFromSavedTarget,
           "from_saved_target");
  out.Pack(mode, meaning, transform.target_bone, kTargetBone, "target_bone");
  out.U16(static_cast<std::uint32_t>(mode));
  out.U16(transform.rotation_y);
  std::uint64_t limit = 0;
  out.Pack(limit, meaning, transform.steps, kSteps, "steps");
  out.Pack(limit, meaning, transform.radius, kRadius, "radius");
  out.Pack(limit, meaning, transform.radius_jitter, kRadiusJitter,
           "radius_jitter");
  out.U16(static_cast<std::uint32_t>(limit));
  out.U16(transform.rotation_z);
  std::uint64_t shape = 0;
  out.Pack(shape, meaning, transform.angle, kAngle, "angle");
  out.Pack(shape, meaning, transform.angle_jitter, kAngleJitter,
           "angle_jitter");
  out.Pack(shape, meaning, transform.control_depth1, kControlDepth1,
           "control_depth1");
  out.Pack(shape, meaning, transform.control_depth2, kControlDepth2,
           "control_depth2");
  out.U16(static_cast<std::uint32_t>(shape));
  PutAxes(out, transform.rotation.axes);
  PutAxes(out, transform.translation.axes);
  PutAxes(out, transform.scale.axes);
}

// --- Block 11: vibration patterns

Result<EffectVibrationEnvelope> DecodeEnvelope(Bytes bytes, std::size_t at,
                                               const std::string& where) {
  EffectVibrationEnvelope envelope;
  for (;; at += kHalfBytes) {
    if (!Fits(bytes, at, kHalfBytes)) {
      return std::unexpected(
          std::format("{}: the envelope runs past the block", where));
    }
    const auto frames = static_cast<std::uint8_t>(ByteAt(bytes, at));
    const auto level = static_cast<std::uint8_t>(ByteAt(bytes, at + 1));
    if (frames == 0) {
      envelope.end_level = level;
      return envelope;
    }
    envelope.steps.push_back({.frames = frames, .level = level});
  }
}

Result<std::vector<EffectVibrationPattern>> DecodeVibrations(
    Bytes bytes, const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no pattern count", where));
  }
  const std::size_t count = WordAt(bytes, 0);
  if (!Fits(bytes, kWordBytes, count * kHalfBytes)) {
    return std::unexpected(
        std::format("{}: {} pattern offsets overflow the block", where, count));
  }
  std::vector<EffectVibrationPattern> patterns;
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t at = HalfAt(bytes, kWordBytes + (index * kHalfBytes));
    const std::string pattern_where =
        std::format("{} pattern {}", where, index);
    if (!Fits(bytes, at, 1)) {
      return std::unexpected(
          std::format("{}: starts past the block", pattern_where));
    }
    auto small = DecodeEnvelope(bytes, at + 1, pattern_where);
    if (!small) return std::unexpected(small.error());
    auto large = DecodeEnvelope(bytes, at + ByteAt(bytes, at), pattern_where);
    if (!large) return std::unexpected(large.error());
    patterns.push_back(
        {.small_motor = std::move(*small), .large_motor = std::move(*large)});
  }
  return patterns;
}

void EncodeEnvelope(const EffectVibrationEnvelope& envelope, Out& out) {
  for (const EffectVibrationStep& step : envelope.steps) {
    if (step.frames == 0) {
      out.Fail(
          std::format("{}: a vibration step lasts no frames", out.Where()));
    }
    out.U8(step.frames);
    out.U8(step.level);
  }
  out.U8(0);
  out.U8(envelope.end_level);
}

void EncodeVibrations(const std::vector<EffectVibrationPattern>& patterns,
                      Out& out) {
  out.U32(static_cast<std::uint32_t>(patterns.size()));
  const std::size_t table = out.Size();
  out.Zeros(patterns.size() * kHalfBytes);
  for (std::size_t index = 0; index < patterns.size(); ++index) {
    out.Align(kWordBytes);
    out.Set(table + (index * kHalfBytes), kHalfBytes,
            {.value = out.Size() & kHalfMask});
    const std::size_t large =
        1 + ((patterns[index].small_motor.steps.size() + 1) * kHalfBytes);
    if (large > kByteMask) {
      out.Fail(
          std::format("{} pattern {}: the small motor envelope is too long",
                      out.Where(), index));
    }
    out.U8(static_cast<std::uint32_t>(large & kByteMask));
    EncodeEnvelope(patterns[index].small_motor, out);
    EncodeEnvelope(patterns[index].large_motor, out);
  }
}

// --- Block 12: sound programs

Result<std::vector<EffectSoundProgram>> DecodeSoundPrograms(
    Bytes bytes, const std::string& where) {
  if (bytes.size() < kWordBytes) {
    return std::unexpected(std::format("{}: no program count", where));
  }
  const std::size_t count = WordAt(bytes, 0);
  const std::size_t header = kWordBytes + (count * kWordBytes);
  if (!Fits(bytes, 0, header)) {
    return std::unexpected(
        std::format("{}: {} program offsets overflow the block", where, count));
  }
  std::vector<std::size_t> starts;
  for (std::size_t index = 0; index < count; ++index) {
    starts.push_back(WordAt(bytes, kWordBytes + (index * kWordBytes)));
  }
  std::vector<EffectSoundProgram> programs;
  std::size_t expected = header;
  for (std::size_t index = 0; index < count; ++index) {
    if (starts[index] == 0) {
      programs.emplace_back();
      continue;
    }
    std::size_t end = bytes.size();
    for (std::size_t next = index + 1; next < count; ++next) {
      if (starts[next] != 0) {
        end = starts[next];
        break;
      }
    }
    if (starts[index] != expected || end < starts[index] ||
        end > bytes.size()) {
      return std::unexpected(std::format(
          "{}: program {} at {} does not follow the previous one at {}", where,
          index, starts[index], expected));
    }
    programs.emplace_back(std::vector<std::byte>(
        bytes.begin() + static_cast<std::ptrdiff_t>(starts[index]),
        bytes.begin() + static_cast<std::ptrdiff_t>(end)));
    expected = end;
  }
  return programs;
}

void EncodeSoundPrograms(const std::vector<EffectSoundProgram>& programs,
                         Out& out) {
  out.U32(static_cast<std::uint32_t>(programs.size()));
  const std::size_t table = out.Size();
  out.Zeros(programs.size() * kWordBytes);
  for (std::size_t index = 0; index < programs.size(); ++index) {
    if (!programs[index]) continue;
    out.Set(table + (index * kWordBytes), kWordBytes, {.value = out.Size()});
    out.Raw(*programs[index]);
  }
}

Result<void> ValidateSound(const EmbeddedAudio& sound, std::size_t index,
                           std::string_view where) {
  constexpr std::string_view kPrefix = "sequence.sfx.";
  if (!sound.id.starts_with(kPrefix) || sound.id.ends_with('.') ||
      !IsContentId(sound.id)) {
    return std::unexpected(std::format(
        "{}: /sound_programs/{} must name a sequence.sfx.* id", where, index));
  }
  if (!sound.sequence) return {};  // document parsed without a file reader
  const auto& program = sound.sequence->program;
  if (sound.sequence->id != sound.id || program.music ||
      !program.channels.empty() || program.sounds.size() != 1 ||
      !program.sounds.front() || program.sounds.front()->pairs.empty()) {
    return std::unexpected(std::format(
        "{}: /sound_programs/{} must resolve to one effect sound named '{}'",
        where, index, sound.id));
  }
  return {};
}

void EncodeSoundSequences(const EffectSoundSequences& sounds,
                          const ImageFileReader& read, Out& out) {
  std::vector<EffectSoundProgram> programs(sounds.size());
  for (std::size_t index = 1; index < sounds.size(); ++index) {
    const auto& ref = *sounds[index];
    if (!read) {
      out.Fail(
          std::format("{}: no sequence files for '{}'", out.Where(), ref.id));
      return;
    }
    auto sound = ref.sequence ? Result<EmbeddedAudio>(ref)
                              : ReadEmbeddedAudio(read, ref.id);
    if (!sound) {
      out.Fail(std::format("{}: {}", out.Where(), sound.error()));
      return;
    }
    if (auto valid = ValidateSound(*sound, index, out.Where()); !valid) {
      out.Fail(valid.error());
      return;
    }
    auto bytes = RebuildEmbeddedAudio(read, *sound);
    if (!bytes) {
      out.Fail(std::format("{}: {}", out.Where(), bytes.error()));
      return;
    }
    programs[index] = std::move(*bytes);
  }
  EncodeSoundPrograms(programs, out);
}

// --- The container

struct RawBlock {
  BlockType type = BlockType::kSprites;
  Bytes payload;
};

[[nodiscard]] bool KnownType(std::uint32_t type) {
  return std::ranges::any_of(kBlockTypes,
                             [&](BlockType t) { return TypeOf(t) == type; });
}

Result<std::vector<RawBlock>> SplitBlocks(Bytes bytes,
                                          const std::string& where) {
  std::vector<RawBlock> blocks;
  std::size_t at = 0;
  std::uint32_t previous = 0;
  while (true) {
    if (!Fits(bytes, at, kWordBytes)) {
      return std::unexpected(std::format("{}: no terminator", where));
    }
    const std::uint32_t meta = WordAt(bytes, at);
    const std::uint32_t type = meta >> kBlockTypeShift;
    const std::size_t size = meta & kHalfMask;
    if (type == 0) return blocks;
    if (!KnownType(type) || type <= previous) {
      return std::unexpected(
          std::format("{}: block type {} at {} is unknown or out of order",
                      where, type, at));
    }
    if (size < kWordBytes || size % kWordBytes != 0 || !Fits(bytes, at, size)) {
      return std::unexpected(
          std::format("{}: block {} at {} has size {}", where, type, at, size));
    }
    blocks.push_back(
        {.type = static_cast<BlockType>(type),
         .payload = bytes.subspan(at + kWordBytes, size - kWordBytes)});
    previous = type;
    at += size;
  }
}

Result<void> DecodeBlock(const RawBlock& block,
                         const EffectTextureBinding* binding,
                         EffectPackage& package, const std::string& where) {
  const std::string at = std::format("{} block {}", where, TypeOf(block.type));
  const auto store = [](auto& field, auto decoded) -> Result<void> {
    if (!decoded) return std::unexpected(decoded.error());
    field = std::move(*decoded);
    return {};
  };
  switch (block.type) {
    case BlockType::kSprites:
      return store(package.sprites, DecodeSprites(block.payload, binding, at));
    case BlockType::kSpritePrograms:
      return store(package.sprite_programs,
                   DecodeSpritePrograms(block.payload, at));
    case BlockType::kTimelines:
      return store(package.timelines, DecodeTimelines(block.payload, at));
    case BlockType::kCurves:
      return store(package.curves, DecodeCurves(block.payload, at));
    case BlockType::kParticles:
      return store(package.particles, DecodeParticles(block.payload, at));
    case BlockType::kScript:
      return store(package.script, DecodeScript(block.payload, at));
    case BlockType::kParameters:
      return store(package.parameters, DecodeParameters(block.payload, at));
    case BlockType::kTransforms:
      package.transforms = DecodeTransforms(block.payload);
      return {};
    case BlockType::kVibrations:
      return store(package.vibrations, DecodeVibrations(block.payload, at));
    case BlockType::kSoundPrograms:
      return store(package.sound_programs,
                   DecodeSoundPrograms(block.payload, at));
    case BlockType::kAudioStream: {
      auto info = InspectAudioStream(
          std::span<const u8>(reinterpret_cast<const u8*>(block.payload.data()),
                              block.payload.size()));
      if (!info) {
        return std::unexpected(std::format("{}: {}", at, info.error()));
      }
      package.audio_stream = info->id;
      return {};
    }
  }
  return {};
}

// Whether `package` holds block `type`.
[[nodiscard]] bool Holds(const EffectPackage& package, BlockType type) {
  switch (type) {
    case BlockType::kSprites:
      return package.sprites.has_value();
    case BlockType::kSpritePrograms:
      return package.sprite_programs.has_value();
    case BlockType::kTimelines:
      return package.timelines.has_value();
    case BlockType::kCurves:
      return package.curves.has_value();
    case BlockType::kParticles:
      return package.particles.has_value();
    case BlockType::kScript:
      return package.script.has_value();
    case BlockType::kParameters:
      return package.parameters.has_value();
    case BlockType::kTransforms:
      return package.transforms.has_value();
    case BlockType::kVibrations:
      return package.vibrations.has_value();
    case BlockType::kSoundPrograms:
      return package.sound_programs || package.sound_sequences;
    case BlockType::kAudioStream:
      return package.audio_stream.has_value();
  }
  return false;
}

void EncodePayload(const EffectPackage& package, BlockType type,
                   const EffectStreamBytes& stream, const ImageFileReader& read,
                   Out& out) {
  switch (type) {
    case BlockType::kSprites:
      EncodeSprites(*package.sprites, package.texture_binding, out);
      break;
    case BlockType::kSpritePrograms:
      EncodeSpritePrograms(*package.sprite_programs, out);
      break;
    case BlockType::kTimelines:
      EncodeTimelines(*package.timelines, out);
      break;
    case BlockType::kCurves:
      EncodeCurves(*package.curves, out);
      break;
    case BlockType::kParticles:
      EncodeParticles(*package.particles, out);
      break;
    case BlockType::kScript:
      EncodeScript(*package.script, out);
      break;
    case BlockType::kParameters:
      EncodeParameters(*package.parameters,
                       package.transforms ? std::optional<std::size_t>(
                                                package.transforms->size())
                                          : std::nullopt,
                       out);
      break;
    case BlockType::kTransforms:
      for (const EffectTransform& transform : *package.transforms) {
        EncodeTransform(transform, out);
      }
      break;
    case BlockType::kVibrations:
      EncodeVibrations(*package.vibrations, out);
      break;
    case BlockType::kSoundPrograms:
      if (package.sound_sequences) {
        EncodeSoundSequences(*package.sound_sequences, read, out);
      } else {
        EncodeSoundPrograms(*package.sound_programs, out);
      }
      break;
    case BlockType::kAudioStream: {
      if (!stream) {
        out.Fail(std::format("{}: no stream bytes for '{}'", out.Where(),
                             *package.audio_stream));
        break;
      }
      auto bytes = stream(*package.audio_stream);
      if (!bytes) {
        out.Fail(std::format("{}: {}", out.Where(), bytes.error()));
        break;
      }
      out.Raw(*bytes);
      break;
    }
  }
}

// The whole package: blocks in type order, each payload padded to `sizes`
// (none: a word boundary), then the terminator.
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct Encoded {
  Out out;
  std::map<std::uint8_t, std::pair<std::size_t, std::size_t>> payloads;
};

Result<Encoded> EncodeAll(const EffectPackage& package,
                          const std::map<std::uint8_t, std::uint32_t>& sizes,
                          const EffectStreamBytes& stream,
                          std::string_view where,
                          const ImageFileReader& read = {}) {
  Encoded encoded{.out = Out(std::string(where)), .payloads = {}};
  for (const BlockType type : kBlockTypes) {
    if (!Holds(package, type)) continue;
    Out payload(std::format("{} block {}", where, TypeOf(type)));
    EncodePayload(package, type, stream, read, payload);
    if (payload.Error()) return std::unexpected(*payload.Error());
    const auto size = sizes.find(TypeOf(type));
    if (size != sizes.end()) {
      if (payload.Size() > size->second) {
        return std::unexpected(
            std::format("{} block {}: {} bytes exceed the original's {}", where,
                        TypeOf(type), payload.Size(), size->second));
      }
      payload.Zeros(size->second - payload.Size());
    }
    payload.Align(kWordBytes);
    const std::size_t block = payload.Size() + kWordBytes;
    if (block > kMaximumBlockBytes) {
      return std::unexpected(
          std::format("{} block {}: {} bytes; the byte form holds at most {}",
                      where, TypeOf(type), block, kMaximumBlockBytes));
    }
    encoded.out.U32(static_cast<std::uint32_t>(
        block | (std::uint32_t{TypeOf(type)} << kBlockTypeShift)));
    encoded.payloads[TypeOf(type)] = {encoded.out.Size(), payload.Size()};
    encoded.out.Append(payload);
  }
  encoded.out.U32(0);
  return encoded;
}

}  // namespace

const EffectOpcodeSpec* FindEffectOpcode(std::uint8_t opcode) {
  if (opcode >= kEffectOpcodeLimit) return nullptr;
  return &kOpcodeTable.at(opcode);
}

const EffectOpcodeSpec* FindEffectOpcode(std::string_view name) {
  for (const EffectOpcodeSpec& spec : kOpcodes) {
    if (spec.name == name) return &spec;
  }
  return nullptr;
}

namespace {
constexpr auto kActionCommandSpecs = std::to_array<EffectActionCommandSpec>({
    {0, "target_impact", {}},
    {1, "source_impact", {}},
    {2, "target_room_tile", {}},
    {3, "transform_weapon_trail", {"transform", "trail_style"}},
    {4, "fade_weapon_trails", {}},
    {5, "resume_transform_motion", {"transform", {}}},
    {6, "hold_timeline_frame", {}},
    {7, "pause_room_objects", {}},
    {8, "signal_source_actor", {}},
    {9, "invalidate_transform_attachments", {"transform", {}}},
    {10, "source_weapon_brightness", {"brightness", {}}},
    {11, "source_reaction_sound", {"variant", {}}},
    {12, "target_gimmick", {}},
    {13, "focus_camera", {"transform", "frames"}},
    {14, "restore_camera", {"frames", {}}},
    {15, "defense_timing", {}},
});
static_assert(kActionCommandSpecs.size() == kEffectActionCommands);
}  // namespace

const EffectActionCommandSpec* FindEffectActionCommand(std::uint8_t command) {
  if (command >= kActionCommandSpecs.size()) return nullptr;
  return &kActionCommandSpecs.at(command);
}

const EffectActionCommandSpec* FindEffectActionCommand(std::string_view name) {
  for (const EffectActionCommandSpec& spec : kActionCommandSpecs) {
    if (spec.name == name) return &spec;
  }
  return nullptr;
}

namespace {
// Block 9's transform count is block 10's size, so the typed form drops it
// beside block 10 and keeps it only without one.
Result<void> FoldTransformCount(EffectPackage& package, std::string_view name) {
  if (package.transforms && package.parameters) {
    const std::uint8_t counted =
        package.parameters->transform_count.value_or(0);
    if (counted != package.transforms->size()) {
      return std::unexpected(
          std::format("{}: block 9 counts {} transforms; block 10 holds {}",
                      name, counted, package.transforms->size()));
    }
    package.parameters->transform_count.reset();
  } else if (package.parameters && package.parameters->transform_count == 0) {
    package.parameters->transform_count.reset();
  }
  return {};
}

// The original block sizes that differ from what the typed form encodes.
Result<std::map<std::uint8_t, std::uint32_t>> OriginalSizes(
    const std::vector<RawBlock>& blocks, const Encoded& canonical,
    EffectPackageImport& import, std::string_view name) {
  std::map<std::uint8_t, std::uint32_t> sizes;
  for (const RawBlock& block : blocks) {
    const std::size_t made = canonical.payloads.at(TypeOf(block.type)).second;
    if (block.payload.size() < made) {
      return std::unexpected(std::format(
          "{} block {}: the original's {} bytes are fewer than the {} its "
          "typed form encodes",
          name, TypeOf(block.type), block.payload.size(), made));
    }
    if (block.payload.size() != made) {
      const auto size = static_cast<std::uint32_t>(block.payload.size());
      sizes[TypeOf(block.type)] = size;
      import.block_sizes.push_back({.type = TypeOf(block.type), .bytes = size});
    }
  }
  return sizes;
}

// The bits where the original differs from the sized encoding, refused where
// the typed form holds them, and how many land in each block.
Result<void> RecordPatches(std::span<const std::byte> bytes,
                           const Encoded& sized, DecodedEffectPackage& decoded,
                           std::string_view name) {
  const std::vector<std::byte>& made = sized.out.Bytes();
  if (made.size() > bytes.size()) {
    return std::unexpected(
        std::format("{}: the canonical {} bytes exceed the original's {}", name,
                    made.size(), bytes.size()));
  }
  decoded.import.bytes = static_cast<std::uint32_t>(bytes.size());
  for (std::size_t at = 0; at < bytes.size(); ++at) {
    const std::uint8_t canonical_byte =
        at < made.size() ? std::to_integer<std::uint8_t>(made[at]) : 0;
    const auto bits = static_cast<std::uint8_t>(
        canonical_byte ^ std::to_integer<std::uint8_t>(bytes[at]));
    if (bits != 0) {
      decoded.import.patches.push_back(
          {.offset = static_cast<std::uint32_t>(at), .bits = bits});
    }
  }
  for (const auto& [type, payload] : sized.payloads) {
    EffectBlockStats stats{.type = type,
                           .bytes = static_cast<std::uint32_t>(payload.second)};
    for (const EffectBytePatch& patch : decoded.import.patches) {
      if (patch.offset < payload.first ||
          patch.offset >= payload.first + payload.second) {
        continue;
      }
      ++stats.patched;
      if ((sized.out.Meaning().at(patch.offset) & patch.bits) != 0) {
        return std::unexpected(std::format(
            "{} block {}: byte {} differs from the typed form in bits it "
            "holds",
            name, type, patch.offset - payload.first));
      }
    }
    decoded.blocks.push_back(stats);
  }
  return {};
}
}  // namespace

std::expected<DecodedEffectPackage, std::string> DecodeEffectPackage(
    std::span<const std::byte> bytes, const EffectTextureBinding* binding,
    std::string_view where) {
  const std::string name(where);
  auto blocks = SplitBlocks(bytes, name);
  if (!blocks) return std::unexpected(blocks.error());
  DecodedEffectPackage decoded;
  if (binding != nullptr) decoded.package.texture_binding = *binding;
  for (const RawBlock& block : *blocks) {
    if (auto read = DecodeBlock(block, binding, decoded.package, name); !read) {
      return std::unexpected(read.error());
    }
  }
  if (auto folded = FoldTransformCount(decoded.package, name); !folded) {
    return std::unexpected(folded.error());
  }
  decoded.package.dangling_references =
      FindDanglingEffectReferences(decoded.package);
  const EffectStreamBytes stream = [&blocks](std::string_view)
      -> std::expected<std::vector<std::byte>, std::string> {
    for (const RawBlock& block : *blocks) {
      if (block.type == BlockType::kAudioStream) {
        return std::vector<std::byte>(block.payload.begin(),
                                      block.payload.end());
      }
    }
    return std::vector<std::byte>{};
  };
  auto canonical = EncodeAll(decoded.package, {}, stream, name);
  if (!canonical) return std::unexpected(canonical.error());
  auto sizes = OriginalSizes(*blocks, *canonical, decoded.import, name);
  if (!sizes) return std::unexpected(sizes.error());
  auto sized = EncodeAll(decoded.package, *sizes, stream, name);
  if (!sized) return std::unexpected(sized.error());
  if (auto patched = RecordPatches(bytes, *sized, decoded, name); !patched) {
    return std::unexpected(patched.error());
  }
  return decoded;
}

std::expected<std::vector<std::byte>, std::string> EncodeEffectPackage(
    const EffectPackage& package, const EffectPackageImport* import,
    const EffectStreamBytes& stream, std::string_view where,
    const ImageFileReader& read) {
  if (auto valid = ValidateEffectPackage(package, where); !valid) {
    return std::unexpected(valid.error());
  }
  std::map<std::uint8_t, std::uint32_t> sizes;
  if (import != nullptr) {
    for (const EffectBlockSize& size : import->block_sizes) {
      sizes[size.type] = size.bytes;
    }
  }
  auto encoded = EncodeAll(package, sizes, stream, where, read);
  if (!encoded) return std::unexpected(encoded.error());
  std::vector<std::byte> bytes = encoded->out.Bytes();
  if (import == nullptr) return bytes;
  if (bytes.size() > import->bytes) {
    return std::unexpected(
        std::format("{}: {} canonical bytes exceed the original's {}", where,
                    bytes.size(), import->bytes));
  }
  bytes.resize(import->bytes);
  std::optional<std::uint32_t> previous;
  for (const EffectBytePatch& patch : import->patches) {
    if (patch.offset >= import->bytes || patch.bits == 0 ||
        (previous && patch.offset <= *previous)) {
      return std::unexpected(std::format(
          "{}: the patch at byte {} is out of order or outside the original",
          where, patch.offset));
    }
    previous = patch.offset;
    bytes[patch.offset] ^= static_cast<std::byte>(patch.bits);
  }
  return bytes;
}

namespace {

Result<void> ValidateScript(const std::vector<EffectInstruction>& script,
                            std::string_view where) {
  for (std::size_t index = 0; index < script.size(); ++index) {
    const EffectInstruction& instruction = script[index];
    const EffectOpcodeSpec* spec = FindEffectOpcode(instruction.opcode);
    if (spec == nullptr) {
      return std::unexpected(
          std::format("{} script instruction {}: opcode {} ends the instance",
                      where, index, instruction.opcode));
    }
    for (std::size_t operand = 0; operand < spec->operands.size(); ++operand) {
      const EffectOperandSpec& field = spec->operands[operand];
      const std::uint32_t value = instruction.operands.at(operand);
      if ((field.role == Role::kTarget || field.role == Role::kFixedTarget) &&
          value >= script.size()) {
        return std::unexpected(
            std::format("{} script instruction {} ({}): {} {} is past the last "
                        "instruction",
                        where, index, spec->name, field.name, value));
      }
    }
  }
  return {};
}

struct DanglingReference {
  std::string pointer;
  std::string problem;
};

template <class T>
[[nodiscard]] std::optional<std::size_t> CountOf(
    const std::optional<std::vector<T>>& block) {
  if (!block) return std::nullopt;
  return block->size();
}

// Every reference of a package into its own blocks and an instance's
// transform slots. A block the package lacks is the previous package's (the
// runtime keeps it): references into it are not checked.
class ReferenceWalk {
 public:
  explicit ReferenceWalk(const EffectPackage& package) : package_(package) {}

  [[nodiscard]] std::vector<DanglingReference> Walk() {
    Particles();
    Timelines();
    Script();
    Parameters();
    Transforms();
    return std::move(found_);
  }

 private:
  void Index(std::string pointer, std::size_t index,
             std::optional<std::size_t> count, std::string_view noun) {
    if (count && index >= *count) {
      found_.push_back(
          {.pointer = std::move(pointer),
           .problem = std::format("names {} {} of {}", noun, index, *count)});
    }
  }
  void Curve(std::string pointer, EffectCurveRef curve) {
    if (!curve || !package_.curves) return;
    const auto& curves = *package_.curves;
    if (*curve >= curves.size()) {
      Index(std::move(pointer), *curve, curves.size(), "curve");
    } else if (curves[*curve].empty()) {
      found_.push_back(
          {.pointer = std::move(pointer),
           .problem = std::format("names curve {}, which is empty", *curve)});
    }
  }
  void Transform(std::string pointer, std::size_t index) {
    Index(std::move(pointer), index, kEffectTransformBudget, "transform slot");
  }

  void Particles() {
    if (!package_.particles) return;
    const auto& particles = *package_.particles;
    const std::optional<std::size_t> channels =
        package_.sprites ? std::optional(package_.sprites->channels.size())
                         : std::nullopt;
    for (std::size_t index = 0; index < particles.size(); ++index) {
      const EffectParticle& particle = particles[index];
      const std::string at = std::format("/particles/{}", index);
      Index(at + "/sprite_channel", particle.sprite_channel, channels,
            "sprite channel");
      Index(at + "/sprite_program", particle.sprite_program,
            CountOf(package_.sprite_programs), "sprite program");
      if (particle.end_particle) {
        Index(at + "/end_particle", *particle.end_particle, particles.size(),
              "particle emitter");
      }
      if (particle.tick_particle) {
        Index(at + "/tick_particle", *particle.tick_particle, particles.size(),
              "particle emitter");
      }
      ParticleCurves(at, particle);
      Transform(at + "/transform", particle.transform);
      if (particle.attraction_target == EffectAttractionTarget::kTransform) {
        Transform(at + "/attraction_transform", particle.attraction_transform);
      }
    }
  }
  void ParticleCurves(const std::string& at, const EffectParticle& particle) {
    const std::array<std::pair<std::string_view, EffectCurveRef>, 19> curves{{
        {"position/curve", particle.position.curve},
        {"extent/curve", particle.extent.curve},
        {"inner_extent/curve", particle.inner_extent.curve},
        {"direction/curve", particle.direction.curve},
        {"direction_jitter/curve", particle.direction_jitter.curve},
        {"force/curve", particle.force.curve},
        {"acceleration/curve", particle.acceleration.curve},
        {"attraction_offset/curve", particle.attraction_offset.curve},
        {"attraction_jitter/curve", particle.attraction_jitter.curve},
        {"attraction/curve", particle.attraction.curve},
        {"mass/curve", particle.mass.curve},
        {"gravity_scale/curve", particle.gravity_scale.curve},
        {"speed/curve", particle.speed.curve},
        {"lifetime/curve", particle.lifetime.curve},
        {"count/curve", particle.count.curve},
        {"interval/curve", particle.interval.curve},
        {"red_curve", particle.red_curve},
        {"green_curve", particle.green_curve},
        {"blue_curve", particle.blue_curve},
    }};
    for (const auto& [name, curve] : curves) {
      Curve(std::format("{}/{}", at, name), curve);
    }
  }

  void Timelines() {
    if (!package_.timelines) return;
    const auto& timelines = *package_.timelines;
    for (std::size_t timeline = 0; timeline < timelines.size(); ++timeline) {
      const auto& tracks = timelines[timeline].tracks;
      for (std::size_t track = 0; track < tracks.size(); ++track) {
        const std::string at =
            std::format("/timelines/{}/tracks/{}", timeline, track);
        std::visit([this, &at](const auto& kind) { Track(at, kind); },
                   tracks[track]);
      }
    }
  }
  void Track(const std::string& at, const EffectParticleTrack& track) {
    for (std::size_t key = 0; key < track.keys.size(); ++key) {
      Index(std::format("{}/keys/{}/particle", at, key),
            track.keys[key].particle, CountOf(package_.particles),
            "particle emitter");
    }
  }
  void Track(const std::string& at, const EffectSoundTrack& track) {
    for (std::size_t key = 0; key < track.keys.size(); ++key) {
      if (track.keys[key].position == EffectSoundPosition::kTransform) {
        Transform(std::format("{}/keys/{}/transform", at, key),
                  track.keys[key].transform);
      }
    }
  }
  void Track(const std::string& at, const EffectVibrationTrack& track) {
    for (std::size_t key = 0; key < track.keys.size(); ++key) {
      Index(std::format("{}/keys/{}/pattern", at, key), track.keys[key].pattern,
            CountOf(package_.vibrations), "vibration pattern");
    }
  }
  void Track(const std::string& at, const EffectShakeTrack& track) {
    for (std::size_t key = 0; key < track.keys.size(); ++key) {
      Index(std::format("{}/keys/{}/curve", at, key), track.keys[key].curve,
            CountOf(package_.vibrations), "vibration pattern");
    }
  }
  template <class T>
  void Track(const std::string& /*at*/, const T& /*track*/) {}

  void Script() {
    if (!package_.script) return;
    const auto& script = *package_.script;
    for (std::size_t index = 0; index < script.size(); ++index) {
      const EffectOpcodeSpec* spec = FindEffectOpcode(script[index].opcode);
      if (spec == nullptr) continue;
      for (std::size_t operand = 0; operand < spec->operands.size();
           ++operand) {
        const EffectOperandSpec& field = spec->operands[operand];
        const std::uint32_t value = script[index].operands.at(operand);
        std::string pointer = std::format("/script/{}/{}", index, field.name);
        if (field.role == Role::kCurve && value != 0) {
          Curve(std::move(pointer), static_cast<std::uint8_t>(value - 1));
        } else if (field.role == Role::kParticle) {
          Index(std::move(pointer), value, CountOf(package_.particles),
                "particle emitter");
        } else if (field.role == Role::kTimeline) {
          Index(std::move(pointer), value, CountOf(package_.timelines),
                "timeline");
        }
      }
    }
  }

  void Parameters() {
    if (!package_.parameters) return;
    const EffectParameters& parameters = *package_.parameters;
    Curve("/parameters/gravity/curve", parameters.gravity.curve);
    Curve("/parameters/drag/curve", parameters.drag.curve);
    for (std::size_t entry = 0; entry < parameters.timeline_map.size();
         ++entry) {
      if (parameters.timeline_map[entry]) {
        Index(std::format("/parameters/timeline_map/{}", entry),
              *parameters.timeline_map[entry], CountOf(package_.timelines),
              "timeline");
      }
    }
  }

  void Transforms() {
    if (!package_.transforms) return;
    const auto& transforms = *package_.transforms;
    for (std::size_t index = 0; index < transforms.size(); ++index) {
      const EffectTransform& transform = transforms[index];
      const std::string at = std::format("/transforms/{}", index);
      Curve(at + "/rotation/curve", transform.rotation.curve);
      Curve(at + "/translation/curve", transform.translation.curve);
      Curve(at + "/scale/curve", transform.scale.curve);
      if (transform.motion != EffectTransformMotion::kNone &&
          transform.easing == EffectTransformEasing::kCurve) {
        Curve(at + "/motion_curve", transform.motion_curve);
      }
    }
  }

  const EffectPackage& package_;
  std::vector<DanglingReference> found_;
};

Result<void> ValidateBudgets(const EffectPackage& package,
                             std::string_view where) {
  if (package.curves && package.curves->size() > kEffectCurveBudget) {
    return std::unexpected(std::format("{}: {} curves; the budget is {}", where,
                                       package.curves->size(),
                                       kEffectCurveBudget));
  }
  if (package.sprites &&
      package.sprites->channels.size() > kEffectSpriteChannelBudget) {
    return std::unexpected(std::format(
        "{}: {} sprite channels; the budget is {}", where,
        package.sprites->channels.size(), kEffectSpriteChannelBudget));
  }
  if (package.transforms &&
      package.transforms->size() > kEffectTransformBudget) {
    return std::unexpected(std::format("{}: {} transforms; the budget is {}",
                                       where, package.transforms->size(),
                                       kEffectTransformBudget));
  }
  if (package.parameters && package.parameters->transform_count &&
      *package.parameters->transform_count > kEffectTransformBudget) {
    return std::unexpected(std::format(
        "{}: the parameters count {} transforms; the budget is {}", where,
        *package.parameters->transform_count, kEffectTransformBudget));
  }
  for (const EffectTexturePage& page : package.texture_binding.pages) {
    if (page.slot >= kEffectTexturePageSlots) {
      return std::unexpected(
          std::format("{}: texture page slot {} is past slot {}", where,
                      page.slot, kEffectTexturePageSlots - 1));
    }
  }
  if (package.texture_binding.palette &&
      package.texture_binding.palette->slot >= kEffectPaletteRows) {
    return std::unexpected(std::format(
        "{}: palette slot {} is past slot {}", where,
        package.texture_binding.palette->slot, kEffectPaletteRows - 1));
  }
  if (package.behaviors.size() > kEffectBehaviorBudget) {
    return std::unexpected(std::format("{}: {} behaviors; the budget is {}",
                                       where, package.behaviors.size(),
                                       kEffectBehaviorBudget));
  }
  for (std::size_t slot = 0; slot < package.behaviors.size(); ++slot) {
    const std::optional<std::string>& behavior = package.behaviors[slot];
    if (behavior && behavior->empty()) {
      return std::unexpected(
          std::format("{}: /behaviors/{} names no behavior; use null for an "
                      "empty slot",
                      where, slot));
    }
  }
  return {};
}

// Each frame draws sprites the block has, and each sprite samples a page and
// palette the package binds.
Result<void> ValidateSprites(const EffectSprites& sprites,
                             const EffectTextureBinding& binding,
                             std::string_view where) {
  const std::size_t count = sprites.sprites.size();
  for (std::size_t channel = 0; channel < sprites.channels.size(); ++channel) {
    const auto& frames = sprites.channels[channel].frames;
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
      if (frames[frame].first > count ||
          frames[frame].count > count - frames[frame].first) {
        return std::unexpected(std::format(
            "{}: /sprites/channels/{}/frames/{} draws sprites {} to {} of {}",
            where, channel, frame, frames[frame].first,
            frames[frame].first + frames[frame].count, count));
      }
    }
  }
  for (std::size_t index = 0; index < count; ++index) {
    const EffectSprite& sprite = sprites.sprites[index];
    if (const auto* page = std::get_if<EffectImagePage>(&sprite.page);
        page != nullptr &&
        std::ranges::find(binding.pages, page->image,
                          &EffectTexturePage::image) == binding.pages.end()) {
      return std::unexpected(
          std::format("{}: /sprites/sprites/{}/page samples image '{}', which "
                      "texture_binding does not bind",
                      where, index, page->image));
    }
    if (const auto* palette = std::get_if<EffectImagePalette>(&sprite.palette);
        palette != nullptr &&
        (!binding.palette || binding.palette->image != palette->image)) {
      return std::unexpected(std::format(
          "{}: /sprites/sprites/{}/palette samples image '{}', which "
          "texture_binding does not bind",
          where, index, palette->image));
    }
  }
  return {};
}

// The bank numbers its programs from 1: entry 0 is unset and the rest are set.
template <class Program>
Result<void> ValidateSoundPrograms(
    const std::vector<std::optional<Program>>& programs,
    std::string_view where) {
  if (programs.empty() || programs.front()) {
    return std::unexpected(std::format(
        "{}: /sound_programs/0 must be null, the bank's unset start", where));
  }
  for (std::size_t index = 1; index < programs.size(); ++index) {
    if (!programs[index]) {
      return std::unexpected(std::format(
          "{}: /sound_programs/{} is null; the bank numbers every program "
          "after the first",
          where, index));
    }
    if constexpr (std::is_same_v<Program, EmbeddedAudio>) {
      if (auto valid = ValidateSound(*programs[index], index, where); !valid) {
        return valid;
      }
    }
  }
  return {};
}

// Every dangling reference is listed, and every listed pointer is one, once.
Result<void> ValidateReferences(const EffectPackage& package,
                                std::string_view where) {
  const std::vector<DanglingReference> found = ReferenceWalk(package).Walk();
  const auto& listed = package.dangling_references;
  for (const DanglingReference& reference : found) {
    if (std::ranges::find(listed, reference.pointer) == listed.end()) {
      return std::unexpected(std::format(
          "{}: {} {}; name an entry the package has (only an imported "
          "original's references are listed in dangling_references)",
          where, reference.pointer, reference.problem));
    }
  }
  for (std::size_t index = 0; index < listed.size(); ++index) {
    if (std::ranges::find(found, listed[index], &DanglingReference::pointer) ==
        found.end()) {
      return std::unexpected(
          std::format("{}: /dangling_references/{} lists '{}', which is not a "
                      "dangling reference",
                      where, index, listed[index]));
    }
    const auto earlier = std::span(listed).first(index);
    if (std::ranges::find(earlier, listed[index]) != earlier.end()) {
      return std::unexpected(
          std::format("{}: /dangling_references/{} lists '{}' again", where,
                      index, listed[index]));
    }
  }
  return {};
}

}  // namespace

std::vector<std::string> FindDanglingEffectReferences(
    const EffectPackage& package) {
  std::vector<std::string> pointers;
  for (DanglingReference& reference : ReferenceWalk(package).Walk()) {
    pointers.push_back(std::move(reference.pointer));
  }
  return pointers;
}

std::expected<void, std::string> ValidateEffectPackage(
    const EffectPackage& package, std::string_view where) {
  if (auto valid = ValidateBudgets(package, where); !valid) {
    return valid;
  }
  if (package.sprites) {
    if (auto valid =
            ValidateSprites(*package.sprites, package.texture_binding, where);
        !valid) {
      return valid;
    }
  }
  if (package.script) {
    if (auto valid = ValidateScript(*package.script, where); !valid) {
      return valid;
    }
  }
  if (package.parameters &&
      package.parameters->timeline_map.size() != kShortTimelineMap &&
      package.parameters->timeline_map.size() != kTimelineMapEntries) {
    return std::unexpected(
        std::format("{}: the timeline map has {} entries; 2 or 4", where,
                    package.parameters->timeline_map.size()));
  }
  if (package.parameters && package.parameters->transform_count &&
      package.transforms) {
    return std::unexpected(std::format(
        "{}: parameters count transforms beside block 10's own", where));
  }
  if (package.sound_sequences && package.sound_programs) {
    return std::unexpected(std::format(
        "{}: /sound_programs cannot hold both raw and named sounds", where));
  }
  if (package.sound_sequences) {
    if (auto valid = ValidateSoundPrograms(*package.sound_sequences, where);
        !valid) {
      return valid;
    }
  } else if (package.sound_programs) {
    if (auto valid = ValidateSoundPrograms(*package.sound_programs, where);
        !valid) {
      return valid;
    }
  }
  return ValidateReferences(package, where);
}

std::optional<std::uint32_t> EffectPackageNumber(std::string_view path) {
  constexpr std::string_view kPrefix = "EFFECT/E";
  constexpr std::string_view kExtension = ".P";
  constexpr std::size_t kDigits = 3;
  if (!path.starts_with(kPrefix) || !path.ends_with(kExtension) ||
      path.size() != kPrefix.size() + kDigits + kExtension.size()) {
    return std::nullopt;
  }
  const std::string_view digits = path.substr(kPrefix.size(), kDigits);
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error != std::errc() || end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  return number;
}

std::string EffectPath(std::string_view id) {
  return std::format("effects/{}.json", id.substr(kEffectIdPrefix.size()));
}

std::string EffectImportPath(std::string_view id) {
  return std::format("effects/import/{}.json",
                     id.substr(kEffectIdPrefix.size()));
}

}  // namespace VS::Content
