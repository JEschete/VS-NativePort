#include "Content/HelpPage.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kIdPrefix = "ui.help.";
constexpr std::string_view kDirectory = "ui/help/";
constexpr std::string_view kTextPrefix = "text.";
constexpr std::uint32_t kTileHeight = 16;
constexpr std::uint32_t kFourBitTileWidth = 16;
constexpr std::uint32_t kEightBitTileWidth = 8;
constexpr std::uint32_t kColorLimit = 0xFFFFFF;
constexpr unsigned kRedShift = 16;
constexpr unsigned kGreenShift = 8;
constexpr std::uint32_t kChannelMask = 0xFF;
constexpr std::size_t kColorText = 7;  // #rrggbb
constexpr int kHexBase = 16;
constexpr std::array kDepths{ImageDepth::kIndexed4, ImageDepth::kIndexed8};

std::optional<std::uint32_t> TopicOfSlug(std::string_view slug) {
  for (std::uint32_t topic = 1; topic <= kHelpTopicCount; ++topic) {
    if (HelpTopicNameOf(topic).slug == slug) return topic;
  }
  return std::nullopt;
}

std::expected<void, std::string> ValidateBlink(const HelpBlink& blink,
                                               std::string_view where) {
  if (blink.frames.empty() || blink.frames.size() > kHelpBlinkFrameLimit) {
    return std::unexpected(std::format("{} must have 1 to {} frames", where,
                                       kHelpBlinkFrameLimit));
  }
  if (!std::ranges::all_of(blink.frames, [](char frame) {
        return frame == kHelpBlinkShown || frame == kHelpBlinkHidden;
      })) {
    return std::unexpected(
        std::format("{} frames must each be '{}' (shown) or '{}' (hidden)",
                    where, kHelpBlinkShown, kHelpBlinkHidden));
  }
  if (blink.frame_ticks == 0 || blink.frame_ticks > kHelpBlinkTickLimit) {
    return std::unexpected(std::format("{} frame_ticks must be 1 to {}", where,
                                       kHelpBlinkTickLimit));
  }
  return {};
}

std::expected<void, std::string> ValidatePoint(const HelpPagePoint& point,
                                               std::string_view where) {
  if (point.x < kHelpPageMinimumX || point.x > kHelpPageMaximumX ||
      point.y < kHelpPageMinimumY || point.y > kHelpPageMaximumY) {
    return std::unexpected(
        std::format("{} ({}, {}) lies outside x {} to {} and y {} to {}", where,
                    point.x, point.y, kHelpPageMinimumX, kHelpPageMaximumX,
                    kHelpPageMinimumY, kHelpPageMaximumY));
  }
  return {};
}

std::expected<void, std::string> ValidateIllustration(
    const HelpPageIllustration& illustration, std::string_view where) {
  if (illustration.sprite.empty() || illustration.palette.empty()) {
    return std::unexpected(
        std::format("{} must name a sprite and a palette", where));
  }
  if (auto valid = ValidatePoint(illustration.at, where); !valid) {
    return valid;
  }
  if (illustration.width == 0 || illustration.width > kHelpPageMaximumWidth ||
      illustration.height == 0 ||
      illustration.height > kHelpPageMaximumHeight) {
    return std::unexpected(
        std::format("{} must be 1 to {} pixels wide and 1 to {} high", where,
                    kHelpPageMaximumWidth, kHelpPageMaximumHeight));
  }
  if (illustration.blink) {
    return ValidateBlink(*illustration.blink, std::format("{} blink", where));
  }
  return {};
}

std::expected<void, std::string> ValidateDiagramLine(
    const HelpPageDiagramLine& line, std::string_view where) {
  if (auto valid = ValidatePoint(line.from, std::format("{} from", where));
      !valid) {
    return valid;
  }
  if (auto valid = ValidatePoint(line.to, std::format("{} to", where));
      !valid) {
    return valid;
  }
  if (line.color > kColorLimit) {
    return std::unexpected(std::format("{} colour is not #rrggbb", where));
  }
  if (line.blink) {
    return ValidateBlink(*line.blink, std::format("{} blink", where));
  }
  return {};
}

JsonDocument BlinkJson(const HelpBlink& blink) {
  JsonDocument json = JsonDocument::object();
  json["visible_frames"] = blink.frames;
  json["frame_ticks"] = blink.frame_ticks;
  json["repeat"] = blink.repeat;
  return json;
}

JsonDocument PointJson(const HelpPagePoint& point) {
  JsonDocument json = JsonDocument::object();
  json["x"] = point.x;
  json["y"] = point.y;
  return json;
}

JsonDocument IllustrationJson(const HelpPageIllustration& illustration) {
  JsonDocument json = JsonDocument::object();
  json["sprite"] = illustration.sprite;
  json["palette"] = illustration.palette;
  json["x"] = illustration.at.x;
  json["y"] = illustration.at.y;
  json["width"] = illustration.width;
  json["height"] = illustration.height;
  if (illustration.blink) json["blink"] = BlinkJson(*illustration.blink);
  return json;
}

JsonDocument DiagramLineJson(const HelpPageDiagramLine& line) {
  JsonDocument json = JsonDocument::object();
  json["from"] = PointJson(line.from);
  json["to"] = PointJson(line.to);
  json["color"] = std::format("#{:06x}", line.color);
  if (line.blink) json["blink"] = BlinkJson(*line.blink);
  return json;
}

std::expected<HelpBlink, std::string> BlinkOf(const JsonDocument& json,
                                              const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"visible_frames", "frame_ticks", "repeat"});
      !only) {
    return std::unexpected(only.error());
  }
  auto frames = members.String("visible_frames");
  if (!frames) return std::unexpected(frames.error());
  auto ticks = members.Integer("frame_ticks", 1, kHelpBlinkTickLimit);
  if (!ticks) return std::unexpected(ticks.error());
  auto repeat = members.Boolean("repeat");
  if (!repeat) return std::unexpected(repeat.error());
  return HelpBlink{.frames = *std::move(frames),
                   .frame_ticks = static_cast<std::uint32_t>(*ticks),
                   .repeat = *repeat};
}

std::expected<std::optional<HelpBlink>, std::string> OptionalBlinkOf(
    const JsonMembers& members) {
  const JsonDocument* const json = members.Find("blink");
  if (json == nullptr) return std::nullopt;
  auto blink = BlinkOf(*json, members.Where("blink"));
  if (!blink) return std::unexpected(blink.error());
  return *std::move(blink);
}

std::expected<HelpPagePoint, std::string> PointOf(const JsonMembers& members) {
  auto x = members.Integer("x", kHelpPageMinimumX, kHelpPageMaximumX);
  if (!x) return std::unexpected(x.error());
  auto y = members.Integer("y", kHelpPageMinimumY, kHelpPageMaximumY);
  if (!y) return std::unexpected(y.error());
  return HelpPagePoint{.x = static_cast<std::int32_t>(*x),
                       .y = static_cast<std::int32_t>(*y)};
}

std::expected<HelpPagePoint, std::string> PointAt(const JsonMembers& members,
                                                  std::string_view key) {
  auto json = members.Get(key);
  if (!json) return std::unexpected(json.error());
  const JsonMembers point(**json, members.Where(key));
  if (auto only = point.Only({"x", "y"}); !only) {
    return std::unexpected(only.error());
  }
  return PointOf(point);
}

std::expected<std::uint32_t, std::string> ColorOf(const JsonMembers& members) {
  auto text = members.String("color");
  if (!text) return std::unexpected(text.error());
  std::uint32_t color = 0;
  const char* const end = text->data() + text->size();
  if (text->size() == kColorText && text->front() == '#') {
    const auto [at, error] =
        std::from_chars(text->data() + 1, end, color, kHexBase);
    if (error == std::errc() && at == end) return color;
  }
  return std::unexpected(
      std::format("{} must be #rrggbb", members.Where("color")));
}

std::expected<HelpPageIllustration, std::string> IllustrationOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only(
          {"sprite", "palette", "x", "y", "width", "height", "blink"});
      !only) {
    return std::unexpected(only.error());
  }
  HelpPageIllustration illustration;
  auto sprite = members.String("sprite");
  if (!sprite) return std::unexpected(sprite.error());
  auto palette = members.String("palette");
  if (!palette) return std::unexpected(palette.error());
  auto at = PointOf(members);
  if (!at) return std::unexpected(at.error());
  auto width = members.Integer("width", 1, kHelpPageMaximumWidth);
  if (!width) return std::unexpected(width.error());
  auto height = members.Integer("height", 1, kHelpPageMaximumHeight);
  if (!height) return std::unexpected(height.error());
  auto blink = OptionalBlinkOf(members);
  if (!blink) return std::unexpected(blink.error());
  return HelpPageIllustration{.sprite = *std::move(sprite),
                              .palette = *std::move(palette),
                              .at = *at,
                              .width = static_cast<std::uint32_t>(*width),
                              .height = static_cast<std::uint32_t>(*height),
                              .blink = *std::move(blink)};
}

std::expected<HelpPageDiagramLine, std::string> DiagramLineOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"from", "to", "color", "blink"}); !only) {
    return std::unexpected(only.error());
  }
  auto from = PointAt(members, "from");
  if (!from) return std::unexpected(from.error());
  auto to = PointAt(members, "to");
  if (!to) return std::unexpected(to.error());
  auto color = ColorOf(members);
  if (!color) return std::unexpected(color.error());
  auto blink = OptionalBlinkOf(members);
  if (!blink) return std::unexpected(blink.error());
  return HelpPageDiagramLine{
      .from = *from, .to = *to, .color = *color, .blink = *std::move(blink)};
}

template <typename Item, typename Read>
std::expected<std::vector<Item>, std::string> ArrayOf(
    const JsonMembers& members, std::string_view key, Read read) {
  auto json = members.Get(key);
  if (!json) return std::unexpected(json.error());
  if (!(*json)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  std::vector<Item> items;
  items.reserve((*json)->size());
  for (std::size_t index = 0; index < (*json)->size(); ++index) {
    auto item =
        read((**json)[index], std::format("{}[{}]", members.Where(key), index));
    if (!item) return std::unexpected(item.error());
    items.push_back(*std::move(item));
  }
  return items;
}

std::expected<std::optional<std::string>, std::string> LineOf(
    const JsonDocument& json, const std::string& where) {
  if (json.is_null()) return std::nullopt;
  if (!json.is_string()) {
    return std::unexpected(
        std::format("{} must be a text id or null (an empty line)", where));
  }
  return json.get<std::string>();
}

std::expected<NativeText, std::string> LineText(
    const std::optional<std::string>& id, const NativeTextCatalog& text) {
  if (!id) return NativeText{};
  auto tokens = text.Find(*id);
  if (!tokens) return std::unexpected(tokens.error());
  for (const auto& token : *tokens) {
    if (token.kind == TextTokenKind::kArgument ||
        token.kind == TextTokenKind::kNewline) {
      return std::unexpected(*id + ": expected one literal manual line");
    }
  }
  return NativeText(tokens->begin(), tokens->end());
}

struct SpriteMatch {
  const HelpAtlasDocument* atlas = nullptr;
  const HelpAtlasSpriteReference* sprite = nullptr;
};

SpriteMatch FindSprite(std::span<const HelpAtlasDocument> atlases,
                       std::string_view id) {
  for (const HelpAtlasDocument& atlas : atlases) {
    const auto sprite =
        std::ranges::find(atlas.sprites, id, &HelpAtlasSpriteReference::id);
    if (sprite != atlas.sprites.end()) return {&atlas, &*sprite};
  }
  return {};
}

std::expected<HelpPageSprite, std::string> ResolveIllustration(
    const HelpPageIllustration& illustration,
    std::span<const HelpAtlasDocument> atlases) {
  const SpriteMatch match = FindSprite(atlases, illustration.sprite);
  if (match.atlas == nullptr) {
    return std::unexpected(
        std::format("no help atlas defines sprite '{}'", illustration.sprite));
  }
  const HelpAtlasDocument& atlas = *match.atlas;
  const auto palette = std::ranges::find(atlas.palettes, illustration.palette,
                                         &HelpAtlasPalette::id);
  if (palette == atlas.palettes.end()) {
    return std::unexpected(
        std::format("palette '{}' is not in {}, sprite {}'s atlas",
                    illustration.palette, atlas.id, illustration.sprite));
  }
  HelpPageSprite sprite{.at = illustration.at,
                        .width = illustration.width,
                        .height = illustration.height,
                        .four_bit = atlas.depth == ImageDepth::kIndexed4,
                        .clut = palette->source_clut_start,
                        .tiles = {},
                        .blink = illustration.blink};
  for (const std::string& id : match.sprite->tile_ids) {
    const auto tile = std::ranges::find(atlas.tiles, id, &HelpAtlasTile::id);
    if (tile == atlas.tiles.end()) {
      return std::unexpected(
          std::format("sprite {} names tile '{}', which {} lacks",
                      illustration.sprite, id, atlas.id));
    }
    sprite.tiles.push_back(tile->source_index);
  }
  const std::size_t cells =
      HelpPageTileCount(sprite.width, sprite.height, sprite.four_bit);
  if (sprite.tiles.size() != cells) {
    return std::unexpected(std::format(
        "sprite {} has {} tiles; a {} x {} {} illustration covers {}",
        illustration.sprite, sprite.tiles.size(), sprite.width, sprite.height,
        HelpAtlasDepthName(atlas.depth), cells));
  }
  return sprite;
}

HelpPageLine ResolveDiagramLine(const HelpPageDiagramLine& line) {
  return {.from = line.from,
          .to = line.to,
          .red = static_cast<std::uint8_t>((line.color >> kRedShift) &
                                           kChannelMask),
          .green = static_cast<std::uint8_t>((line.color >> kGreenShift) &
                                             kChannelMask),
          .blue = static_cast<std::uint8_t>(line.color & kChannelMask),
          .blink = line.blink};
}

std::expected<std::string, std::string> PagePath(
    const ConversionOutput& output) {
  std::string path;
  for (const std::string& file : output.files) {
    if (!file.starts_with(kDirectory) || !file.ends_with(".json")) continue;
    if (!path.empty()) {
      return std::unexpected(
          std::format("{} lists multiple help pages", output.id));
    }
    path = file;
  }
  if (path.empty()) {
    return std::unexpected(std::format("{} lists no help page", output.id));
  }
  return path;
}

std::expected<HelpPageDocument, std::string> ReadRegisteredPage(
    const DataStore& store, const ConversionOutput& output) {
  auto path = PagePath(output);
  if (!path) return std::unexpected(path.error());
  const ImageFileReader read = DirectoryFileReader(store.Root());
  auto bytes = read(*path);
  if (!bytes) return std::unexpected(std::format("cannot read {}", *path));
  auto page = ReadHelpPage(std::as_bytes(std::span(*bytes)), *path);
  if (!page) return page;
  if (page->id != output.id || page->source.source != output.source ||
      page->source.source_sha256 != output.source_sha256) {
    return std::unexpected(
        std::format("{} does not match its conversion manifest", *path));
  }
  return page;
}

std::expected<std::vector<HelpAtlasDocument>, std::string> RegisteredAtlases(
    const DataStore& store, std::uint32_t topic,
    std::vector<std::string>& atlas_ids) {
  const ConversionManifest& manifest = *store.Conversions();
  for (const ImageDepth depth : kDepths) {
    std::string id = HelpAtlasImageId(topic, depth);
    if (manifest.Find(id) != nullptr) atlas_ids.push_back(std::move(id));
  }
  if (!atlas_ids.empty()) {
    if (auto current = CheckRequiredConverters(
            manifest, std::span(&kHelpAtlasConverter, 1));
        !current) {
      return std::unexpected(current.error());
    }
  }
  std::vector<HelpAtlasDocument> atlases;
  for (const std::string& id : atlas_ids) {
    auto atlas = LoadHelpAtlas(store.Root(), manifest, id);
    if (!atlas) return std::unexpected(atlas.error());
    atlases.push_back(*std::move(atlas));
  }
  return atlases;
}
}  // namespace

std::string HelpPageId(std::uint32_t topic) {
  return std::format("{}{}", kIdPrefix, HelpTopicNameOf(topic).slug);
}

std::string HelpPagePath(std::uint32_t topic) {
  return std::format("{}{}.json", kDirectory, HelpTopicNameOf(topic).slug);
}

std::string HelpPageLineId(std::uint32_t topic, std::size_t line) {
  return std::format("text.ui.help.{}.line-{:03}", HelpTopicNameOf(topic).slug,
                     line);
}

std::string HelpPageSource(std::uint32_t topic) {
  return std::format("SMALL/HELP{:02}.HF0", topic);
}

ManualTopicText ManualTopicIds(std::uint32_t topic) {
  const auto slug = HelpTopicNameOf(topic).slug;
  if (slug.empty()) return {};
  return {std::format("text.menu.manual.{}.name", slug),
          std::format("text.menu.manual.{}.description", slug)};
}

std::expected<void, std::string> ValidateManualTopics(
    const NativeTextCatalog& text) {
  for (std::uint32_t topic = 1; topic <= kHelpTopicCount; ++topic) {
    const auto ids = ManualTopicIds(topic);
    for (const auto* id : {&ids.name, &ids.description}) {
      const auto tokens = text.Find(*id);
      if (!tokens) return std::unexpected(tokens.error());
      bool has_glyph = false;
      for (const auto& token : *tokens) {
        if (token.kind == TextTokenKind::kArgument ||
            (id == &ids.name && token.kind == TextTokenKind::kNewline)) {
          return std::unexpected(*id + ": invalid manual topic control");
        }
        if (token.kind == TextTokenKind::kGlyph) has_glyph = true;
      }
      if (!has_glyph) return std::unexpected(*id + ": empty manual topic");
    }
  }
  return {};
}

std::size_t HelpPageTileCount(std::uint32_t width, std::uint32_t height,
                              bool four_bit) noexcept {
  const std::size_t bands = (height + kTileHeight - 1) / kTileHeight;
  const std::size_t columns =
      four_bit ? (width + kFourBitTileWidth - 1) / kFourBitTileWidth
               : (width + kEightBitTileWidth - 1) / kEightBitTileWidth;
  return bands * columns;
}

std::expected<void, std::string> ValidateHelpPage(
    const HelpPageDocument& page) {
  const HelpTopicName name = HelpTopicNameOf(page.topic);
  if (name.slug.empty()) {
    return std::unexpected(
        std::format("help page topic {} is not one of topics 1 to {}",
                    page.topic, kHelpTopicCount));
  }
  if (page.id != HelpPageId(page.topic)) {
    return std::unexpected(std::format("help page id '{}' must be {}", page.id,
                                       HelpPageId(page.topic)));
  }
  if (page.source.source != HelpPageSource(page.topic) ||
      !IsLowercaseSha256(page.source.source_sha256)) {
    return std::unexpected(
        std::format("{} must name {} and its lowercase SHA-256 as its source",
                    page.id, HelpPageSource(page.topic)));
  }
  if (page.lines.size() > kHelpPageLineLimit) {
    return std::unexpected(std::format("{} has {} lines; at most {} fit",
                                       page.id, page.lines.size(),
                                       kHelpPageLineLimit));
  }
  for (std::size_t index = 0; index < page.lines.size(); ++index) {
    const auto& line = page.lines[index];
    if (line && (!line->starts_with(kTextPrefix) ||
                 line->size() == kTextPrefix.size())) {
      return std::unexpected(std::format(
          "{} line {} must name a text id or be null", page.id, index));
    }
  }
  for (std::size_t index = 0; index < page.illustrations.size(); ++index) {
    if (auto valid = ValidateIllustration(
            page.illustrations[index],
            std::format("{} illustration {}", page.id, index));
        !valid) {
      return valid;
    }
  }
  for (std::size_t index = 0; index < page.diagram_lines.size(); ++index) {
    if (auto valid = ValidateDiagramLine(
            page.diagram_lines[index],
            std::format("{} diagram line {}", page.id, index));
        !valid) {
      return valid;
    }
  }
  return {};
}

std::expected<std::string, std::string> WriteHelpPage(
    const HelpPageDocument& page) {
  if (auto valid = ValidateHelpPage(page); !valid) {
    return std::unexpected(valid.error());
  }
  const HelpTopicName name = HelpTopicNameOf(page.topic);
  JsonDocument json = JsonDocument::object();
  json["schema"] = kHelpPageSchema;
  json["schema_version"] = kHelpPageSchemaVersion;
  json["id"] = page.id;
  json[std::string(kDisplayName)] = name.title;
  json["topic"] = name.slug;
  json["source"] = page.source.source;
  json["source_sha256"] = page.source.source_sha256;
  JsonDocument lines = JsonDocument::array();
  for (const auto& line : page.lines) {
    lines.push_back(line ? JsonDocument(*line) : JsonDocument(nullptr));
  }
  json["lines"] = std::move(lines);
  JsonDocument illustrations = JsonDocument::array();
  for (const HelpPageIllustration& illustration : page.illustrations) {
    illustrations.push_back(IllustrationJson(illustration));
  }
  json["illustrations"] = std::move(illustrations);
  JsonDocument diagram_lines = JsonDocument::array();
  for (const HelpPageDiagramLine& line : page.diagram_lines) {
    diagram_lines.push_back(DiagramLineJson(line));
  }
  json["diagram_lines"] = std::move(diagram_lines);
  return FormatJsonText(json) + "\n";
}

std::expected<HelpPageDocument, std::string> ReadHelpPage(
    std::span<const std::byte> bytes, std::string_view name) {
  auto json = ParseJsonText(bytes, name);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(name));
  if (auto only = members.Only({"schema", "schema_version", "id", "topic",
                                "source", "source_sha256", "lines",
                                "illustrations", "diagram_lines"});
      !only) {
    return std::unexpected(only.error());
  }
  auto source =
      JsonSourceOf(members, name, kHelpPageSchema, kHelpPageSchemaVersion);
  if (!source) return std::unexpected(source.error());
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  auto slug = members.String("topic");
  if (!slug) return std::unexpected(slug.error());
  const std::optional<std::uint32_t> topic = TopicOfSlug(*slug);
  if (!topic) {
    return std::unexpected(
        std::format("{} is not a manual topic", members.Where("topic")));
  }
  auto lines = ArrayOf<std::optional<std::string>>(members, "lines", LineOf);
  if (!lines) return std::unexpected(lines.error());
  auto illustrations =
      ArrayOf<HelpPageIllustration>(members, "illustrations", IllustrationOf);
  if (!illustrations) return std::unexpected(illustrations.error());
  auto diagram_lines =
      ArrayOf<HelpPageDiagramLine>(members, "diagram_lines", DiagramLineOf);
  if (!diagram_lines) return std::unexpected(diagram_lines.error());
  HelpPageDocument page{.id = *std::move(id),
                        .topic = *topic,
                        .source = *std::move(source),
                        .lines = *std::move(lines),
                        .illustrations = *std::move(illustrations),
                        .diagram_lines = *std::move(diagram_lines)};
  if (auto valid = ValidateHelpPage(page); !valid) {
    return std::unexpected(std::format("{}: {}", name, valid.error()));
  }
  return page;
}

std::expected<HelpPage, std::string> ResolveHelpPage(
    const HelpPageDocument& page, const NativeTextCatalog& text,
    std::span<const HelpAtlasDocument> atlases) {
  HelpPage resolved;
  resolved.lines.reserve(page.lines.size());
  for (std::size_t index = 0; index < page.lines.size(); ++index) {
    auto line = LineText(page.lines[index], text);
    if (!line) {
      return std::unexpected(
          std::format("{} line {}: {}", page.id, index, line.error()));
    }
    resolved.lines.push_back(*std::move(line));
  }
  for (std::size_t index = 0; index < page.illustrations.size(); ++index) {
    auto sprite = ResolveIllustration(page.illustrations[index], atlases);
    if (!sprite) {
      return std::unexpected(std::format("{} illustration {}: {}", page.id,
                                         index, sprite.error()));
    }
    resolved.illustrations.push_back(*std::move(sprite));
  }
  for (const HelpPageDiagramLine& line : page.diagram_lines) {
    resolved.diagram_lines.push_back(ResolveDiagramLine(line));
  }
  return resolved;
}

std::expected<HelpPage, std::string> LoadHelpPage(const DataStore& store,
                                                  std::uint32_t topic) {
  const HelpTopicName name = HelpTopicNameOf(topic);
  if (name.slug.empty()) {
    return std::unexpected(
        std::format("manual topic {} is not one of topics 1 to {}", topic,
                    kHelpTopicCount));
  }
  const auto failed = [&](const std::string& error) {
    return std::unexpected(std::format(
        "{} page: {}; rerun VS.Extract help-pages", name.slug, error));
  };
  const ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) return failed("no conversion manifest is loaded");
  if (auto current =
          CheckRequiredConverters(*manifest, std::span(&kHelpPageConverter, 1));
      !current) {
    return failed(current.error());
  }
  const std::string id = HelpPageId(topic);
  const ConversionOutput* const output = manifest->Find(id);
  if (output == nullptr || output->converter != kHelpPageConverter.name ||
      !output->alias_of.empty()) {
    return failed(std::format("no native help page is registered as {}", id));
  }
  std::vector<std::string> atlas_ids;
  auto atlases = RegisteredAtlases(store, topic, atlas_ids);
  if (!atlases) return failed(atlases.error());
  std::vector<ConversionRequirement> requirements{
      {.id = id, .converter = kHelpPageConverter}};
  for (const std::string& atlas : atlas_ids) {
    requirements.push_back({.id = atlas, .converter = kHelpAtlasConverter});
  }
  if (auto current = store.RequireConversionOutputs(requirements); !current) {
    return failed(current.error());
  }
  auto page = ReadRegisteredPage(store, *output);
  if (!page) return failed(page.error());
  const NativeTextAssets* const text = store.SaveText();
  if (text == nullptr) return failed("no native text is loaded");
  auto resolved = ResolveHelpPage(*page, text->catalog, *atlases);
  if (!resolved) return failed(resolved.error());
  return resolved;
}

}  // namespace VS::Content
