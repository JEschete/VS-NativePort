#pragma once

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
#include "Content/NativeText.hpp"

// A manual topic's help page (ui/help/<slug>.json, vs.help-page): its text
// lines by text id, its illustrations by help-atlas sprite and palette id and
// its diagram lines, each with an optional blink. Positions are page pixels:
// x from the content panel's left edge, y from the top of the first text line
// before scrolling. Pages are converted from SMALL/HELPnn.HF0; no HF0 bytes
// reach the game.
namespace VS::Content {
class DataStore;
struct HelpAtlasDocument;

inline constexpr std::string_view kHelpPageSchema = "vs.help-page";
inline constexpr std::uint32_t kHelpPageSchemaVersion = 1;
// Authoring bounds, not HF0 limits: a page holds up to 2000 lines and its
// positions stay within a 2000-line page, so a scrolled y fits 16 bits.
inline constexpr std::size_t kHelpPageLineLimit = 2000;
inline constexpr std::int32_t kHelpPageMinimumX = -320;
inline constexpr std::int32_t kHelpPageMaximumX = 320;
inline constexpr std::int32_t kHelpPageMinimumY = -256;
inline constexpr std::int32_t kHelpPageMaximumY = 26000;
inline constexpr std::uint32_t kHelpPageMaximumWidth = 320;
inline constexpr std::uint32_t kHelpPageMaximumHeight = 256;
// A blink frame lasts one tick to a minute; a blink has up to 4096 frames.
inline constexpr std::uint32_t kHelpBlinkTickLimit = 3600;
inline constexpr std::size_t kHelpBlinkFrameLimit = 4096;
inline constexpr char kHelpBlinkShown = '#';
inline constexpr char kHelpBlinkHidden = '.';

// Steps through `frames` one per `frame_ticks` ticks ('#' shown, '.'
// hidden), from the first again after the last when `repeat`, else holding
// the last frame's visibility.
struct HelpBlink {
  std::string frames;
  std::uint32_t frame_ticks = 1;
  bool repeat = false;

  bool operator==(const HelpBlink&) const = default;
};

struct HelpPagePoint {
  std::int32_t x = 0;
  std::int32_t y = 0;

  bool operator==(const HelpPagePoint&) const = default;
};

struct HelpPageIllustration {
  std::string sprite;   // sprite.ui.help.<slug>.illustration-NNN
  std::string palette;  // palette.ui.help.<slug>.<depth>.clut-NNN
  HelpPagePoint at;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::optional<HelpBlink> blink;

  bool operator==(const HelpPageIllustration&) const = default;
};

struct HelpPageDiagramLine {
  HelpPagePoint from;
  HelpPagePoint to;
  std::uint32_t color = 0;  // 0xRRGGBB
  std::optional<HelpBlink> blink;

  bool operator==(const HelpPageDiagramLine&) const = default;
};

struct HelpPageDocument {
  std::string id;  // ui.help.<slug>
  std::uint32_t topic = 0;
  JsonSource source;
  // A text id per line; nothing for an empty line.
  std::vector<std::optional<std::string>> lines;
  std::vector<HelpPageIllustration> illustrations;
  std::vector<HelpPageDiagramLine> diagram_lines;

  bool operator==(const HelpPageDocument&) const = default;
};

// ui.help.<slug>, ui/help/<slug>.json, text.ui.help.<slug>.line-NNN and
// SMALL/HELPnn.HF0 for manual topic `topic` (1 to 14).
[[nodiscard]] std::string HelpPageId(std::uint32_t topic);
[[nodiscard]] std::string HelpPagePath(std::uint32_t topic);
[[nodiscard]] std::string HelpPageLineId(std::uint32_t topic, std::size_t line);
[[nodiscard]] std::string HelpPageSource(std::uint32_t topic);

inline constexpr std::string_view kManualTopicSource = "MENU/MENUE.PRG";
struct ManualTopicText {
  std::string name;
  std::string description;
  bool operator==(const ManualTopicText&) const = default;
};

[[nodiscard]] ManualTopicText ManualTopicIds(std::uint32_t topic);
[[nodiscard]] std::expected<void, std::string> ValidateManualTopics(
    const NativeTextCatalog& text);

[[nodiscard]] std::expected<void, std::string> ValidateHelpPage(
    const HelpPageDocument& page);
[[nodiscard]] std::expected<std::string, std::string> WriteHelpPage(
    const HelpPageDocument& page);
[[nodiscard]] std::expected<HelpPageDocument, std::string> ReadHelpPage(
    std::span<const std::byte> bytes, std::string_view name);

// A page resolved for drawing: each line as owned text tokens, each
// illustration's tiles and CLUT by help-art slot (HelpArt.hpp) and each
// diagram line's colour channels.
struct HelpPageSprite {
  HelpPagePoint at;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool four_bit = false;
  std::uint32_t clut = 0;
  // One slot per 16-row band and tile column, bands first.
  std::vector<std::uint32_t> tiles;
  std::optional<HelpBlink> blink;

  bool operator==(const HelpPageSprite&) const = default;
};

struct HelpPageLine {
  HelpPagePoint from;
  HelpPagePoint to;
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  std::optional<HelpBlink> blink;

  bool operator==(const HelpPageLine&) const = default;
};

struct HelpPage {
  std::vector<NativeText> lines;
  std::vector<HelpPageSprite> illustrations;
  std::vector<HelpPageLine> diagram_lines;

  bool operator==(const HelpPage&) const = default;
};

// The tile cells a `width` x `height` illustration covers: 16-row bands times
// 16-texel (4-bit) or 8-texel (8-bit) columns.
[[nodiscard]] std::size_t HelpPageTileCount(std::uint32_t width,
                                            std::uint32_t height,
                                            bool four_bit) noexcept;

// Resolves `page`'s text through `text` and its sprites and palettes through
// the topic's atlases. A missing or invalid text id, a sprite or palette
// no atlas defines, a palette from another depth than its sprite or a sprite
// whose tiles do not cover the illustration is refused.
[[nodiscard]] std::expected<HelpPage, std::string> ResolveHelpPage(
    const HelpPageDocument& page, const NativeTextCatalog& text,
    std::span<const HelpAtlasDocument> atlases);

// Loads manual topic `topic`'s page after verifying that it and the topic's
// atlases are current conversions, and resolves it (ResolveHelpPage) with the
// store's text.
[[nodiscard]] std::expected<HelpPage, std::string> LoadHelpPage(
    const DataStore& store, std::uint32_t topic);

}  // namespace VS::Content
