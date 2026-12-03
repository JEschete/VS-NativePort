#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/JsonText.hpp"

// The staff roll's credits timeline (ASSET_PIPELINE.md 4.10): the ordered
// events that scroll the credit lines, start the illustrations and specials,
// fade the screen and set each illustration's hold time, plus the hold times
// the roll starts with. It is authored as catalogs\ending\credits-timeline.json
// with a JSON Schema; VS.Extract credits-timeline imports ENDING.PRG's script.
namespace VS::Content {
inline constexpr ConverterVersion kCreditsTimelineConverter{
    kCreditsTimelineConverters.front(),
};
inline constexpr std::string_view kCreditsTimelineSource = "ENDING/ENDING.PRG";
inline constexpr std::string_view kCreditsTimelineOutputId{
    "catalog.ending.credits-timeline",
};
inline constexpr std::string_view kCreditsTimelinePath{
    "catalogs/ending/credits-timeline.json",
};
inline constexpr std::string_view kCreditsTimelineSchemaPath{
    "catalogs/ending/credits-timeline.schema.json",
};
inline constexpr std::string_view kCreditsTimelineSchema{
    "vs.credits-timeline",
};
inline constexpr std::uint32_t kCreditsTimelineSchemaVersion = 1;

inline constexpr std::size_t kCreditsIllustrationCount = 16;
inline constexpr std::size_t kMaximumCreditsEvents = 65535;
inline constexpr std::uint32_t kMaximumCreditsWaitFrames = 65535;
inline constexpr std::uint32_t kMaximumCreditsHoldFrames = 65535;
// A text line's font codes: the first printable code, the last code of
// either face and the last code the second face has a glyph for (its 112
// glyphs after the first face's).
inline constexpr std::uint8_t kFirstCreditsCode = 0x20;
inline constexpr std::uint8_t kLastCreditsCode = 0xFF;
inline constexpr std::uint8_t kLastSecondFaceCode = 0x8F;
// The encoded line: a length byte, then up to 255 codes.
inline constexpr std::size_t kCreditsTextBytes = 256;
// The encoded line's control codes.
inline constexpr std::uint8_t kCreditsSecondFaceCode = 0x02;
inline constexpr std::uint8_t kCreditsUnderlineCode = 0x03;
inline constexpr std::uint8_t kCreditsKernCode = 0x1F;

enum class CreditsEventKind : std::uint8_t {
  kWait,
  kText,
  kIllustrations,
  kCopyright,
  kTitleLogo,
  kFinCaption,
  kRipple,
  kFadeIn,
  kFadeOut,
  kFreezeScroll,
  kHold,
  kEnd,
};
inline constexpr std::size_t kCreditsEventKindCount = 12;

enum class CreditsFace : std::uint8_t { kFirst, kSecond };

// One scrolling credit line. Each character of `text` is one font code
// (code N is U+00NN in the JSON text); `kern` lists, in increasing order, the
// positions of characters drawn one pixel closer to the character before.
struct CreditsTextLine {
  std::string text{};
  CreditsFace face = CreditsFace::kFirst;
  bool underline = false;
  std::vector<std::size_t> kern{};

  bool operator==(const CreditsTextLine&) const = default;
};

// One event: `frames` is a wait's pause or a hold's time, `illustration` the
// held illustration's index and `line` a text event's line.
struct CreditsEvent {
  CreditsEventKind kind = CreditsEventKind::kEnd;
  std::uint32_t frames = 0;
  std::size_t illustration = 0;
  CreditsTextLine line{};

  bool operator==(const CreditsEvent&) const = default;
};

struct CreditsTimeline {
  // Each illustration's hold time before a hold event sets it.
  std::array<std::uint16_t, kCreditsIllustrationCount> hold_frames{};
  std::vector<CreditsEvent> events{};

  bool operator==(const CreditsTimeline&) const = default;
};

using CreditsTextBytes = std::array<std::uint8_t, kCreditsTextBytes>;

// The JSON name of an event kind ("wait", "title-logo", ...).
[[nodiscard]] std::string_view CreditsEventName(CreditsEventKind kind);
// Illustration `index` is named illustration-NN with NN = index + 1.
[[nodiscard]] std::string CreditsIllustrationIdentity(std::size_t index);
[[nodiscard]] std::optional<std::size_t> CreditsIllustrationIndex(
    std::string_view identity);

// The line's codes as the staff roll measures and draws them: the length,
// the second-face and underline codes it needs, then the characters with a
// kern code before each kerned one. Empty when they do not fit.
[[nodiscard]] std::span<const std::uint8_t> EncodeCreditsText(
    const CreditsTextLine& line, CreditsTextBytes& bytes);

// Nothing when the staff roll can play `timeline`; otherwise the first
// problem, naming its event.
[[nodiscard]] std::expected<void, std::string> ValidateCreditsTimeline(
    const CreditsTimeline& timeline);

[[nodiscard]] std::string FormatCreditsTimeline(
    const CreditsTimeline& timeline);
[[nodiscard]] std::expected<CreditsTimeline, std::string> ParseCreditsTimeline(
    std::span<const std::byte> text);
// The committed JSON Schema (Native\Content\schemas\catalogs\ending\).
[[nodiscard]] std::string FormatCreditsTimelineSchema();
}  // namespace VS::Content
