#include "Content/EndingArt.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Content/TimFile.hpp"

namespace VS::Content {
namespace {

constexpr std::uint32_t kTimId = kTimMagic;
constexpr std::uint32_t kIndexed4WithClut = 0x8;
constexpr std::uint32_t kIndexed8WithClut = 0x9;
constexpr std::uint16_t kIndexed4Colors = 16;
constexpr std::uint16_t kIndexed8Colors = 256;

struct EmbeddedArt {
  std::size_t offset;
  std::string_view stem;
  std::string_view display_name;
  TimRect clut;
  TimRect image;
};

// ENDING.PRG's 4-bit TIMs in upload order. The Japanese end caption's CLUT
// row (896, 80) is the title logo's first row, which the logo's later upload
// replaces; no staff-roll draw reads its pixels.
constexpr std::array<EmbeddedArt, 7> kEmbeddedArt{{
    {0x785C,
     "credits-font",
     "Staff roll font and underline",
     {960, 480, kIndexed4Colors, 1},
     {960, 256, 64, 224}},
    {0x66B3C,
     "parchment-background",
     "Staff roll parchment background",
     {768, 255, kIndexed4Colors, 1},
     {768, 0, 80, 224}},
    {0x6F77C,
     "copyright",
     "Staff roll copyright line",
     {960, 64, kIndexed4Colors, 1},
     {960, 48, 30, 16}},
    {0x70F5C,
     "japanese-end-caption",
     "Japanese end caption (uploaded, not drawn)",
     {896, 80, kIndexed4Colors, 1},
     {896, 0, 40, 80}},
    {0x6FB7C,
     "title-logo",
     "Vagrant Story title logo and its shadow",
     {896, 80, kIndexed4Colors, 2},
     {896, 96, 52, 48}},
    {0x7289C,
     "fin-caption",
     "Staff roll Fin caption",
     {896, 82, kIndexed4Colors, 1},
     {896, 160, 10, 20}},
    {0x72A6C,
     "phantom-pain-title",
     "The Phantom Pain title (rippled)",
     {896, 83, kIndexed4Colors, 1},
     {896, 180, 36, 16}},
}};

// ENDING.PRG's illustrations 1-5.
constexpr auto kEmbeddedIllustrationOffsets = std::to_array<std::size_t>({
    0xE89C,
    0x202BC,
    0x31CDC,
    0x436FC,
    0x5511C,
});
static_assert(kEmbeddedIllustrationOffsets.size() ==
              kEndingEmbeddedIllustrationCount);

// Visible subjects in staff-roll order, independent of source file and slot.
struct IllustrationName {
  std::string_view stem;
  std::string_view caption;
};
constexpr auto kIllustrations = std::to_array<IllustrationName>({
    {"clawed-hand", "Outstretched arm with a clawed hand"},
    {"kneeling-figure", "Figure kneeling with bowed head"},
    {"dragon-duel", "Sword drawn beneath a dragon"},
    {"checkered-skirt", "Figure in a checkered skirt"},
    {"armored-trio", "Three armored figures"},
    {"armored-giant", "A figure facing an armored giant"},
    {"arched-passage", "Figure leaning against an arched passage"},
    {"arched-window", "A man and child at an arched window"},
    {"staring-face", "Staring face in the dark"},
    {"family-outdoors", "Family seated outdoors"},
    {"across-the-table", "Two figures across a table"},
    {"pointing-at-night", "Three figures, one pointing into the night"},
    {"cloaked-figure", "Cloaked figure in a doorway"},
    {"beside-the-sword", "Two figures beside an upright sword"},
    {"resting-with-dog", "Man resting with a dog"},
    {"family-portrait", "Framed portrait of a family"},
});
static_assert(kIllustrations.size() == kEndingIllustrationCount);

// Illustration `index` is drawn from one of five 8-bit slots: a 160x224
// halfword image at x = slot * 192, y = 256, with its CLUT on row 480 + slot.
constexpr std::size_t kIllustrationSlots = 5;
constexpr std::int16_t kIllustrationSlotStride = 192;
constexpr std::int16_t kIllustrationTop = 256;
constexpr std::int16_t kIllustrationClutRow = 480;
constexpr std::uint16_t kIllustrationWidth = 160;
constexpr std::uint16_t kIllustrationHeight = 224;

TimOrigin IllustrationOrigin(std::size_t index) {
  const auto slot = static_cast<std::int16_t>(index % kIllustrationSlots);
  return {
      .id = kTimId,
      .flags = kIndexed8WithClut,
      .image = {.x = static_cast<std::int16_t>(slot * kIllustrationSlotStride),
                .y = kIllustrationTop,
                .width = kIllustrationWidth,
                .height = kIllustrationHeight},
      .clut =
          TimRect{.x = 0,
                  .y = static_cast<std::int16_t>(kIllustrationClutRow + slot),
                  .width = kIndexed8Colors,
                  .height = 1}};
}

EndingArtIdentity Illustration(std::size_t index, std::string source,
                               std::size_t offset) {
  const auto& [stem, caption] = kIllustrations.at(index);
  return {.source = std::move(source),
          .offset = offset,
          .id = std::format("image.ending.{}", stem),
          .stem = std::string(stem),
          .display_name = std::string(caption),
          .depth = ImageDepth::kIndexed8,
          .origin = IllustrationOrigin(index)};
}

std::vector<EndingArtIdentity> Build() {
  std::vector<EndingArtIdentity> images;
  for (const EmbeddedArt& art : kEmbeddedArt) {
    images.push_back({.source = std::string(kEndingArtSource),
                      .offset = art.offset,
                      .id = std::format("image.ending.{}", art.stem),
                      .stem = std::string(art.stem),
                      .display_name = std::string(art.display_name),
                      .depth = ImageDepth::kIndexed4,
                      .origin = {.id = kTimId,
                                 .flags = kIndexed4WithClut,
                                 .image = art.image,
                                 .clut = art.clut}});
  }
  for (std::size_t index = 0; index < kEmbeddedIllustrationOffsets.size();
       ++index) {
    images.push_back(Illustration(index, std::string(kEndingArtSource),
                                  kEmbeddedIllustrationOffsets.at(index)));
  }
  for (std::size_t index = kEndingEmbeddedIllustrationCount;
       index < kEndingIllustrationCount; ++index) {
    images.push_back(
        Illustration(index,
                     std::format("{}{:02}{}", kEndingIllustrationPrefix,
                                 index + 1, kEndingIllustrationExtension),
                     0));
  }
  return images;
}

const std::vector<EndingArtIdentity>& All() {
  static const std::vector<EndingArtIdentity> images = Build();
  return images;
}

constexpr std::uint8_t kBackreferenceFlag = 0x80;
constexpr std::uint8_t kEndOfImage = 0x7F;
constexpr std::uint8_t kFillRun = 0x7D;
constexpr std::uint8_t kFillPairRun = 0x7E;
constexpr std::uint8_t kRepeatBackreference = 0x7C;
constexpr unsigned kBackreferenceLengthShift = 4;
constexpr unsigned kBackreferenceLengthMask = 7;
constexpr int kBackreferenceMinimum = 3;
constexpr unsigned kBackreferenceHighMask = 0xF;
constexpr unsigned kByteShift = 8;

// The codec's cursors over one input and a `capacity`-byte output.
class IllustrationDecoder {
 public:
  IllustrationDecoder(std::span<const std::byte> input, std::size_t capacity)
      : input_(input), capacity_(capacity) {
    output_.reserve(capacity);
  }

  std::expected<DecodedIllustration, std::string> Run() {
    while (true) {
      const auto opcode = Peek();
      if (!opcode) return Refuse("its input ends without an end code");
      if (*opcode == kEndOfImage) {
        return DecodedIllustration{.bytes = std::move(output_),
                                   .consumed = input_at_ + 1};
      }
      const char* refusal = Step(*opcode);
      if (refusal != nullptr) return Refuse(refusal);
    }
  }

 private:
  const char* Step(std::uint8_t opcode) {
    if ((opcode & kBackreferenceFlag) != 0) return CopyBackreferences(opcode);
    if (opcode == kFillRun || opcode == kFillPairRun) {
      ++input_at_;
      const auto count = Read();
      const auto first = Read();
      const auto second = opcode == kFillPairRun ? Read() : first;
      if (!count || !first || !second) return "a fill run ends early";
      for (int index = 0; index <= *count; ++index) {
        if (!Write(*first)) return "a fill run passes the output";
        if (opcode == kFillPairRun && !Write(*second)) {
          return "a fill run passes the output";
        }
      }
      return nullptr;
    }
    ++input_at_;
    for (int index = 0; index <= opcode; ++index) {
      const auto literal = Read();
      if (!literal) return "a literal run ends early";
      if (!Write(*literal)) return "a literal run passes the output";
    }
    return nullptr;
  }

  [[nodiscard]] std::optional<std::uint8_t> Peek() const {
    if (input_at_ >= input_.size()) return std::nullopt;
    return static_cast<std::uint8_t>(input_[input_at_]);
  }

  std::optional<std::uint8_t> Read() {
    const auto value = Peek();
    if (value) ++input_at_;
    return value;
  }

  bool Write(std::uint8_t value) {
    if (output_.size() >= capacity_) return false;
    output_.push_back(static_cast<std::byte>(value));
    return true;
  }

  bool CopyBack(std::size_t distance, int length) {
    if (distance > output_.size()) return false;
    for (int index = 0; index < length; ++index) {
      if (output_.size() >= capacity_) return false;
      output_.push_back(output_[output_.size() - distance]);
    }
    return true;
  }

  const char* CopyBackreferences(std::uint8_t opcode) {
    const int length = static_cast<int>((opcode >> kBackreferenceLengthShift) &
                                        kBackreferenceLengthMask) +
                       kBackreferenceMinimum;
    ++input_at_;
    const auto low = Read();
    if (!low) return "a back-reference ends early";
    const std::size_t distance =
        (static_cast<std::size_t>(opcode & kBackreferenceHighMask)
         << kByteShift) +
        *low + 1;
    if (!CopyBack(distance, length)) {
      return "a back-reference leaves the output";
    }
    while (Peek() == kRepeatBackreference) {
      ++input_at_;
      if (!CopyBack(distance, length)) {
        return "a back-reference leaves the output";
      }
    }
    return nullptr;
  }

  std::unexpected<std::string> Refuse(const char* reason) const {
    return std::unexpected(std::format("{} (input {} of {}, output {} of {})",
                                       reason, input_at_, input_.size(),
                                       output_.size(), capacity_));
  }

  std::span<const std::byte> input_;
  std::size_t capacity_;
  std::size_t input_at_ = 0;
  std::vector<std::byte> output_;
};

}  // namespace

std::span<const EndingArtIdentity> EndingArtImages() { return All(); }

const EndingArtIdentity* EndingArtById(std::string_view id) {
  const auto found = std::ranges::find(All(), id, &EndingArtIdentity::id);
  return found == All().end() ? nullptr : &*found;
}

const EndingArtIdentity* EndingIllustration(std::size_t index) {
  if (index >= kEndingIllustrationCount) return nullptr;
  const std::size_t position =
      index < kEndingEmbeddedIllustrationCount
          ? kEmbeddedArt.size() + index
          : kEndingEmbeddedArtCount + index - kEndingEmbeddedIllustrationCount;
  return &All().at(position);
}

std::size_t EndingArtCount(std::string_view source) {
  return static_cast<std::size_t>(
      std::ranges::count(All(), source, &EndingArtIdentity::source));
}

std::string EndingImageRefusal(const EndingArtIdentity& art,
                               const NativeImage& image) {
  if (!art.origin.clut) return art.id + " is not a staff-roll image";
  if (auto valid = ValidateImage(image); !valid) {
    return std::format("image {} is malformed: {}", art.id, valid.error());
  }
  const auto& pixels = art.origin.image;
  const auto& clut = *art.origin.clut;
  const auto width = pixels.width * PixelsPerHalfword(art.depth);
  if (image.depth != art.depth || image.width != width ||
      image.height != pixels.height || image.palettes.size() != clut.height ||
      image.PaletteEntries() != clut.width) {
    return std::format(
        "image {} is {}-bit and {}x{} with {} palettes of {} colors; its VRAM "
        "rectangles take {}-bit and {}x{} with {} palettes of {} colors",
        art.id, BitsPerPixel(image.depth), image.width, image.height,
        image.palettes.size(), image.PaletteEntries(), BitsPerPixel(art.depth),
        width, pixels.height, clut.height, clut.width);
  }
  return {};
}

std::expected<DecodedIllustration, std::string> DecodeEndingIllustration(
    std::span<const std::byte> input, std::size_t capacity) {
  return IllustrationDecoder(input, capacity).Run();
}

}  // namespace VS::Content
