#include "Extract/HelpPageConversion.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/HelpAtlas.hpp"
#include "Content/HelpIllustrations.hpp"
#include "Content/HelpPage.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/TextContribution.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Content::HelpBlink;
using Content::HelpPageDocument;
using Content::ImageDepth;
using source_bytes::Append;
using source_bytes::Read;

constexpr std::size_t kHeaderBytes = 16;
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfword = 2;
constexpr std::size_t kTextSizeAt = 0;
constexpr std::size_t kIllustrationSizeAt = 4;
constexpr std::size_t kLineSizeAt = 8;
constexpr std::size_t kAnimationHalfwords = 8;
constexpr std::size_t kLineHalfwords = 14;
constexpr std::size_t kBlinkFrames = 16;
constexpr std::int16_t kFourBitColors = 16;
constexpr std::int16_t kEightBitColors = 256;
constexpr unsigned kByteBits = 8;
constexpr std::uint32_t kByteMask = 0xFF;
constexpr std::uint32_t kRedShift = 16;
constexpr std::uint32_t kGreenShift = 8;
constexpr std::int64_t kHalfwordLimit =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    std::numeric_limits<std::uint16_t>::max();
constexpr std::int64_t kSignedLimit = std::numeric_limits<std::int16_t>::max();
constexpr std::int64_t kSignedFloor = std::numeric_limits<std::int16_t>::min();
// An animation's halfwords: enabled, visible-frame mask, frame ticks and
// repeat, then the runtime's current frame, timer and hidden flag, and a
// reserved word. The disc holds every animation at its first frame.
constexpr std::size_t kEnabled = 0, kMask = 1, kTicks = 2, kRepeat = 3;
constexpr std::size_t kFirstStateHalfword = 4;
// A diagram line's halfwords after its animation.
constexpr std::size_t kFromX = 0, kFromY = 1, kToX = 2, kToY = 3;
constexpr std::size_t kRedGreen = 4, kBlue = 5;

using Animation = std::array<std::int16_t, kAnimationHalfwords>;

std::int16_t Signed(std::span<const std::byte> bytes, std::size_t at) {
  return std::bit_cast<std::int16_t>(
      static_cast<std::uint16_t>(Read(bytes, at, kHalfword)));
}

std::size_t Aligned(std::size_t bytes) {
  return (bytes + kWordBytes - 1) / kWordBytes * kWordBytes;
}

std::expected<std::optional<HelpBlink>, std::string> BlinkOf(
    const Animation& animation, std::string_view where) {
  const bool fresh =
      std::ranges::all_of(std::span(animation).subspan(kFirstStateHalfword),
                          [](std::int16_t value) { return value == 0; });
  if (animation[kEnabled] == 0) {
    if (!std::ranges::all_of(animation,
                             [](std::int16_t value) { return value == 0; })) {
      return std::unexpected(
          std::format("{}: a disabled animation keeps blink state", where));
    }
    return std::nullopt;
  }
  if (animation[kEnabled] != 1 || !fresh ||
      (animation[kRepeat] != 0 && animation[kRepeat] != 1)) {
    return std::unexpected(std::format(
        "{}: animation is not a fresh blink (enabled {}, repeat {})", where,
        animation[kEnabled], animation[kRepeat]));
  }
  const std::int16_t ticks = animation[kTicks];
  if (ticks < 1 || std::cmp_greater(ticks, Content::kHelpBlinkTickLimit)) {
    return std::unexpected(
        std::format("{}: blink frame length {} is outside 1 to {} ticks", where,
                    ticks, Content::kHelpBlinkTickLimit));
  }
  const auto mask = std::bit_cast<std::uint16_t>(animation[kMask]);
  HelpBlink blink{
      .frames = std::string(kBlinkFrames, Content::kHelpBlinkHidden),
      .frame_ticks = static_cast<std::uint32_t>(ticks),
      .repeat = animation[kRepeat] == 1};
  for (std::size_t frame = 0; frame < kBlinkFrames; ++frame) {
    if (((mask >> frame) & 1U) != 0) {
      blink.frames[frame] = Content::kHelpBlinkShown;
    }
  }
  return blink;
}

Animation AnimationAt(std::span<const std::byte> bytes, std::size_t at) {
  Animation animation{};
  for (std::size_t index = 0; index < animation.size(); ++index) {
    animation[index] = Signed(bytes, at + index * kHalfword);
  }
  return animation;
}

struct TextLines {
  std::vector<std::optional<std::string>> lines;
  Content::JsonDocument strings = Content::JsonDocument::object();
};

std::expected<TextLines, std::string> DecodeTextLines(
    std::uint32_t topic, std::span<const std::byte> bytes) {
  const std::size_t text_end =
      kHeaderBytes + Read(bytes, kTextSizeAt, kWordBytes);
  if (text_end > bytes.size() || text_end < kHeaderBytes + kHalfword) {
    return std::unexpected("HF0 text section exceeds the file");
  }
  const std::size_t count = Read(bytes, kHeaderBytes, kHalfword);
  const std::size_t table_end = kHeaderBytes + kHalfword * (1 + count);
  if (table_end > text_end) {
    return std::unexpected("HF0 line table exceeds its section");
  }
  TextLines text;
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t start =
        kHeaderBytes + kHalfword * Read(bytes,
                                        kHeaderBytes + kHalfword * (1 + index),
                                        kHalfword);
    const std::string id = Content::HelpPageLineId(topic, index);
    if (start < table_end || start >= text_end) {
      return std::unexpected(std::format("{} starts outside its section", id));
    }
    auto decoded =
        Content::DecodeGameText(bytes.subspan(start, text_end - start), id);
    if (!decoded) return std::unexpected(decoded.error());
    if (!decoded->ignored_font_bits.empty()) {
      return std::unexpected(
          std::format("{}: move-down controls keep ignored bits", id));
    }
    if (decoded->markup.empty()) {
      text.lines.emplace_back();
      continue;
    }
    text.strings[id] = decoded->markup;
    text.lines.emplace_back(id);
  }
  return text;
}

std::expected<Content::HelpPageIllustration, std::string> IllustrationOf(
    std::uint32_t topic, std::size_t index,
    const Content::HelpIllustrationReference& source) {
  const std::string where =
      Content::HelpAtlasSpriteId(topic, static_cast<std::uint32_t>(index));
  const bool four_bit = source.source_color_count == kFourBitColors;
  if (!four_bit && source.source_color_count != kEightBitColors) {
    return std::unexpected(std::format("{}: {} colours is not 16 or 256", where,
                                       source.source_color_count));
  }
  if (source.width <= 0 || source.height <= 0 || source.palette_index < 0) {
    return std::unexpected(std::format(
        "{}: {} x {} with palette {} is not a drawable illustration", where,
        source.width, source.height, source.palette_index));
  }
  const auto width = static_cast<std::uint32_t>(source.width);
  const auto height = static_cast<std::uint32_t>(source.height);
  if (std::cmp_not_equal(source.declared_tile_count,
                         Content::HelpPageTileCount(width, height, four_bit))) {
    return std::unexpected(
        std::format("{}: declares {} tiles; a {} x {} illustration covers {}",
                    where, source.declared_tile_count, width, height,
                    Content::HelpPageTileCount(width, height, four_bit)));
  }
  auto blink = BlinkOf(source.animation, where);
  if (!blink) return std::unexpected(blink.error());
  return Content::HelpPageIllustration{
      .sprite = where,
      .palette = Content::HelpAtlasPaletteId(
          topic, four_bit ? ImageDepth::kIndexed4 : ImageDepth::kIndexed8,
          static_cast<std::uint32_t>(source.palette_index)),
      .at = {.x = source.x, .y = source.y},
      .width = width,
      .height = height,
      .blink = *std::move(blink)};
}

std::expected<std::vector<Content::HelpPageDiagramLine>, std::string>
DecodeDiagramLines(std::uint32_t topic, std::span<const std::byte> bytes) {
  const std::size_t base = kHeaderBytes + Read(bytes, kTextSizeAt, kWordBytes) +
                           Read(bytes, kIllustrationSizeAt, kWordBytes);
  const std::size_t size = Read(bytes, kLineSizeAt, kWordBytes);
  if (base > bytes.size() || size > bytes.size() - base || size < kHalfword) {
    return std::unexpected("HF0 diagram line section exceeds the file");
  }
  const std::int16_t count = Signed(bytes, base);
  const std::size_t record_bytes = kLineHalfwords * kHalfword;
  if (count < 0 ||
      static_cast<std::size_t>(count) > (size - kHalfword) / record_bytes) {
    return std::unexpected(
        std::format("HF0 diagram line count {} exceeds its section", count));
  }
  std::vector<Content::HelpPageDiagramLine> lines;
  for (std::size_t index = 0; index < static_cast<std::size_t>(count);
       ++index) {
    const std::size_t at = base + kHalfword + index * record_bytes;
    const std::string where =
        std::format("{} diagram line {}", Content::HelpPageId(topic), index);
    auto blink = BlinkOf(AnimationAt(bytes, at), where);
    if (!blink) return std::unexpected(blink.error());
    const auto field = [&](std::size_t halfword) {
      return at + (kAnimationHalfwords + halfword) * kHalfword;
    };
    const std::uint32_t red_green = Read(bytes, field(kRedGreen), kHalfword);
    const std::uint32_t blue = Read(bytes, field(kBlue), kHalfword);
    if (blue > kByteMask) {
      return std::unexpected(
          std::format("{}: blue channel {} exceeds 8 bits", where, blue));
    }
    lines.push_back(
        {.from = {.x = Signed(bytes, field(kFromX)),
                  .y = Signed(bytes, field(kFromY))},
         .to = {.x = Signed(bytes, field(kToX)),
                .y = Signed(bytes, field(kToY))},
         .color = ((red_green & kByteMask) << kRedShift) |
                  (((red_green >> kByteBits) & kByteMask) << kGreenShift) |
                  blue,
         .blink = *std::move(blink)});
  }
  return lines;
}

// Appends `value` as a 16-bit halfword; false when it does not fit.
bool AppendHalfword(std::vector<std::byte>& bytes, std::int64_t value,
                    bool is_signed) {
  if (value > (is_signed ? kSignedLimit : kHalfwordLimit) ||
      value < (is_signed ? kSignedFloor : 0)) {
    return false;
  }
  Append(bytes, static_cast<std::uint32_t>(value), kHalfword);
  return true;
}

void PadToWord(std::vector<std::byte>& bytes, std::size_t start) {
  bytes.resize(start + Aligned(bytes.size() - start));
}

std::expected<void, std::string> AppendAnimation(
    std::vector<std::byte>& bytes, const std::optional<HelpBlink>& blink) {
  Animation animation{};
  if (blink) {
    if (blink->frames.size() != kBlinkFrames ||
        std::cmp_greater(blink->frame_ticks, kSignedLimit)) {
      return std::unexpected(std::format(
          "HF0 blinks have {} frames of at most {} ticks; this one has {} of "
          "{}",
          kBlinkFrames, kSignedLimit, blink->frames.size(),
          blink->frame_ticks));
    }
    std::uint16_t mask = 0;
    for (std::size_t frame = 0; frame < kBlinkFrames; ++frame) {
      if (blink->frames[frame] == Content::kHelpBlinkShown) {
        mask = static_cast<std::uint16_t>(mask | (1U << frame));
      }
    }
    animation[kEnabled] = 1;
    animation[kMask] = std::bit_cast<std::int16_t>(mask);
    animation[kTicks] = static_cast<std::int16_t>(blink->frame_ticks);
    animation[kRepeat] = blink->repeat ? 1 : 0;
  }
  for (const std::int16_t value : animation) {
    Append(bytes, std::bit_cast<std::uint16_t>(value), kHalfword);
  }
  return {};
}

std::expected<void, std::string> AppendText(
    std::vector<std::byte>& bytes, std::span<const Content::NativeText> lines) {
  const std::size_t start = bytes.size();
  if (!AppendHalfword(bytes, static_cast<std::int64_t>(lines.size()), false)) {
    return std::unexpected("HF0 holds at most 65535 lines");
  }
  std::vector<std::byte> body;
  for (std::size_t index = 0; index < lines.size(); ++index) {
    if (!AppendHalfword(bytes,
                        static_cast<std::int64_t>(1 + lines.size() +
                                                  body.size() / kHalfword),
                        false)) {
      return std::unexpected("HF0 text exceeds its 128 KiB offset range");
    }
    const auto id = std::format("HF0 line {}", index);
    const auto markup = Content::FormatNativeText(lines[index], id);
    if (!markup) return std::unexpected(markup.error());
    const auto encoded = Content::EncodeGameText(*markup, id);
    if (!encoded) return std::unexpected(encoded.error());
    body.insert(body.end(), encoded->begin(), encoded->end());
    if (body.size() % kHalfword != 0) body.push_back(std::byte{0});
  }
  bytes.insert(bytes.end(), body.begin(), body.end());
  PadToWord(bytes, start);
  return {};
}

std::expected<void, std::string> AppendIllustration(
    std::vector<std::byte>& bytes, const Content::HelpPageSprite& sprite) {
  if (auto animation = AppendAnimation(bytes, sprite.blink); !animation) {
    return animation;
  }
  for (const std::int64_t field :
       {std::int64_t{sprite.at.x}, std::int64_t{sprite.at.y},
        std::int64_t{sprite.width}, std::int64_t{sprite.height},
        static_cast<std::int64_t>(sprite.tiles.size()),
        std::int64_t{sprite.four_bit ? kFourBitColors : kEightBitColors},
        std::int64_t{sprite.clut}}) {
    if (!AppendHalfword(bytes, field, true)) {
      return std::unexpected(
          std::format("illustration field {} exceeds 16 bits", field));
    }
  }
  for (const std::uint32_t tile : sprite.tiles) {
    if (!AppendHalfword(bytes, tile, false)) {
      return std::unexpected(std::format("tile {} exceeds 16 bits", tile));
    }
  }
  return {};
}

std::expected<void, std::string> AppendIllustrations(
    std::vector<std::byte>& bytes,
    std::span<const Content::HelpPageSprite> sprites) {
  const std::size_t start = bytes.size();
  if (!AppendHalfword(bytes, static_cast<std::int64_t>(sprites.size()), true)) {
    return std::unexpected("HF0 holds at most 32767 illustrations");
  }
  std::vector<std::byte> records;
  for (const Content::HelpPageSprite& sprite : sprites) {
    if (!AppendHalfword(bytes,
                        static_cast<std::int64_t>(1 + sprites.size() +
                                                  records.size() / kHalfword),
                        false)) {
      return std::unexpected("HF0 illustrations exceed their offset range");
    }
    if (auto record = AppendIllustration(records, sprite); !record) {
      return record;
    }
  }
  bytes.insert(bytes.end(), records.begin(), records.end());
  PadToWord(bytes, start);
  return {};
}

std::expected<void, std::string> AppendDiagramLines(
    std::vector<std::byte>& bytes,
    std::span<const Content::HelpPageLine> lines) {
  const std::size_t start = bytes.size();
  if (!AppendHalfword(bytes, static_cast<std::int64_t>(lines.size()), true)) {
    return std::unexpected("HF0 holds at most 32767 diagram lines");
  }
  for (const Content::HelpPageLine& line : lines) {
    if (auto animation = AppendAnimation(bytes, line.blink); !animation) {
      return animation;
    }
    for (const std::int32_t point :
         {line.from.x, line.from.y, line.to.x, line.to.y}) {
      if (!AppendHalfword(bytes, point, true)) {
        return std::unexpected(
            std::format("diagram point {} exceeds 16 bits", point));
      }
    }
    Append(bytes,
           line.red | (static_cast<std::uint32_t>(line.green) << kByteBits),
           kHalfword);
    Append(bytes, line.blue, kHalfword);
  }
  PadToWord(bytes, start);
  return {};
}

struct TopicSource {
  std::uint32_t topic = 0;
  SourceFile file;
  std::string sha256;
  ImportedHelpPage imported;
  std::vector<Content::HelpAtlasDocument> atlases;
};

std::expected<std::vector<Content::HelpAtlasDocument>, std::string>
TopicAtlases(const std::filesystem::path& root,
             const Content::ConversionManifest& previous, std::uint32_t topic,
             std::string_view sha256) {
  std::vector<Content::HelpAtlasDocument> atlases;
  for (const ImageDepth depth :
       {ImageDepth::kIndexed4, ImageDepth::kIndexed8}) {
    const std::string id = Content::HelpAtlasImageId(topic, depth);
    if (previous.Find(id) == nullptr) continue;
    if (atlases.empty()) {
      if (auto current = Content::CheckRequiredConverters(
              previous, std::span(&Content::kHelpAtlasConverter, 1));
          !current) {
        return std::unexpected(current.error());
      }
    }
    auto atlas = Content::LoadHelpAtlas(root, previous, id);
    if (!atlas) return std::unexpected(atlas.error());
    if (atlas->context.source != Content::HelpPageSource(topic) ||
        atlas->context.source_sha256 != sha256) {
      return std::unexpected(std::format(
          "{} was converted from another {}; run VS.Extract images first",
          atlas->id, Content::HelpPageSource(topic)));
    }
    atlases.push_back(*std::move(atlas));
  }
  return atlases;
}

std::expected<Content::NativeTextCatalog, std::string> CatalogOf(
    const Content::JsonDocument& strings) {
  Content::NativeTextCatalog catalog;
  for (const auto& item : strings.items()) {
    auto text =
        Content::ParseNativeText(item.value().get<std::string>(), item.key());
    if (!text) return std::unexpected(text.error());
    catalog.strings.emplace(item.key(), *std::move(text));
  }
  return catalog;
}

std::expected<TopicSource, std::string> ImportTopic(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, std::uint32_t topic,
    std::uint64_t listed_size) {
  const std::string path = Content::HelpPageSource(topic);
  auto file = ReadSource(root, path);
  if (!file) return std::unexpected(file.error());
  if (file->bytes.size() != listed_size) {
    return std::unexpected(
        std::format("{} physical size differs from files.tsv", path));
  }
  TopicSource source{.topic = topic,
                     .file = *std::move(file),
                     .sha256 = {},
                     .imported = {},
                     .atlases = {}};
  source.sha256 = HashOf(source.file);
  auto imported = DecodeHelpPageHf0(topic, source.file.bytes, source.sha256);
  if (!imported) {
    return std::unexpected(std::format("{}: {}", path, imported.error()));
  }
  source.imported = *std::move(imported);
  auto atlases = TopicAtlases(root, previous, topic, source.sha256);
  if (!atlases) return std::unexpected(atlases.error());
  source.atlases = *std::move(atlases);
  auto catalog = CatalogOf(source.imported.strings);
  if (!catalog) return std::unexpected(catalog.error());
  auto resolved = Content::ResolveHelpPage(source.imported.document, *catalog,
                                           source.atlases);
  if (!resolved) return std::unexpected(resolved.error());
  auto rebuilt = EncodeHelpPageHf0(*resolved);
  if (!rebuilt) {
    return std::unexpected(std::format("{}: {}", path, rebuilt.error()));
  }
  if (*rebuilt != source.file.bytes) {
    return std::unexpected(
        std::format("{}: the page does not rebuild its exact HF0", path));
  }
  return source;
}

struct PendingPages {
  ConverterBatch batch;
  std::vector<Content::ImageFile> files;
  std::vector<HelpPageDocument> pages;  // as published, authored or converted
};

std::expected<PendingPages, std::string> PreparePages(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    std::span<const TopicSource> sources, bool force) {
  PendingPages pending{
      .batch = StartBatch(previous, Content::kHelpPageConverter.name,
                          Content::kHelpPageConverter.version, force),
      .files = {},
      .pages = {}};
  for (const TopicSource& source : sources) {
    const std::string path = Content::HelpPagePath(source.topic);
    Content::ConversionOutput output{
        .id = Content::HelpPageId(source.topic),
        .source = source.file.path,
        .source_sha256 = source.sha256,
        .converter = std::string(Content::kHelpPageConverter.name),
        .files = {path},
        .dependencies = {},
        .note =
            "Page lines by text id, illustrations by help-atlas sprite and "
            "palette; HF0 is rebuilt byte for byte offline only.",
        .alias_of = {}};
    auto write = RecordAuthoringOutput(previous, root, pending.batch,
                                       std::move(output), force);
    if (!write) return std::unexpected(write.error());
    if (!*write) {
      auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
      if (!bytes) return std::unexpected(bytes.error());
      auto page = Content::ReadHelpPage(*bytes, path);
      if (!page) return std::unexpected(page.error());
      pending.pages.push_back(*std::move(page));
      continue;
    }
    auto json = Content::WriteHelpPage(source.imported.document);
    if (!json) return std::unexpected(json.error());
    const auto bytes = std::as_bytes(std::span(*json));
    pending.files.push_back({path, {bytes.begin(), bytes.end()}});
    pending.pages.push_back(source.imported.document);
  }
  return pending;
}

std::expected<void, std::string> ValidatePages(
    const std::filesystem::path& root, std::span<const TopicSource> sources,
    std::span<const HelpPageDocument> pages, std::string_view text,
    bool topics) {
  auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  auto preview =
      Content::PreviewNativeTextAssets(**store, std::as_bytes(std::span(text)));
  if (!preview) return std::unexpected(preview.error());
  if (topics) {
    if (auto valid = Content::ValidateManualTopics(preview->catalog); !valid) {
      return valid;
    }
  }
  for (std::size_t index = 0; index < pages.size(); ++index) {
    if (auto resolved = Content::ResolveHelpPage(pages[index], preview->catalog,
                                                 sources[index].atlases);
        !resolved) {
      return std::unexpected(resolved.error());
    }
  }
  return {};
}
}  // namespace

std::expected<ImportedHelpPage, std::string> DecodeHelpPageHf0(
    std::uint32_t topic, std::span<const std::byte> bytes,
    std::string_view sha256) {
  if (Content::HelpTopicNameOf(topic).slug.empty()) {
    return std::unexpected(std::format("{} is not a manual topic", topic));
  }
  if (bytes.size() < kHeaderBytes) {
    return std::unexpected("HF0 ends before its 16-byte header");
  }
  auto text = DecodeTextLines(topic, bytes);
  if (!text) return std::unexpected(text.error());
  auto context = Content::DecodeHelpPageArtContext(bytes);
  if (!context) return std::unexpected(context.error());
  ImportedHelpPage imported{
      .document = {.id = Content::HelpPageId(topic),
                   .topic = topic,
                   .source = {.source = Content::HelpPageSource(topic),
                              .source_sha256 = std::string(sha256)},
                   .lines = std::move(text->lines),
                   .illustrations = {},
                   .diagram_lines = {}},
      .strings = std::move(text->strings)};
  for (std::size_t index = 0; index < context->illustrations.size(); ++index) {
    auto illustration =
        IllustrationOf(topic, index, context->illustrations[index]);
    if (!illustration) return std::unexpected(illustration.error());
    imported.document.illustrations.push_back(*std::move(illustration));
  }
  auto lines = DecodeDiagramLines(topic, bytes);
  if (!lines) return std::unexpected(lines.error());
  imported.document.diagram_lines = *std::move(lines);
  if (auto valid = Content::ValidateHelpPage(imported.document); !valid) {
    return std::unexpected(valid.error());
  }
  return imported;
}

std::expected<std::vector<std::byte>, std::string> EncodeHelpPageHf0(
    const Content::HelpPage& page) {
  std::vector<std::byte> bytes(kHeaderBytes);
  if (auto text = AppendText(bytes, page.lines); !text) {
    return std::unexpected(text.error());
  }
  const std::size_t text_end = bytes.size();
  if (auto art = AppendIllustrations(bytes, page.illustrations); !art) {
    return std::unexpected(art.error());
  }
  const std::size_t art_end = bytes.size();
  if (auto lines = AppendDiagramLines(bytes, page.diagram_lines); !lines) {
    return std::unexpected(lines.error());
  }
  std::vector<std::byte> header;
  for (const std::size_t size : {text_end - kHeaderBytes, art_end - text_end,
                                 bytes.size() - art_end, std::size_t{0}}) {
    Append(header, static_cast<std::uint32_t>(size), kWordBytes);
  }
  std::ranges::copy(header, bytes.begin());
  return bytes;
}

namespace {
constexpr std::size_t kTopicStrings = std::size_t{2} * Content::kHelpTopicCount;
constexpr std::byte kTopicPadding{0xEB};

std::string TopicId(std::size_t index) {
  const auto ids = Content::ManualTopicIds(
      static_cast<std::uint32_t>(index % Content::kHelpTopicCount + 1));
  return index < Content::kHelpTopicCount ? ids.name : ids.description;
}

std::expected<TextContribution, std::string> ImportManualTopics(
    const std::filesystem::path& root, const Content::DataStore::Entry& menu) {
  const auto source = ReadSource(root, menu.path);
  if (!source) return std::unexpected(source.error());
  if (menu.form != "raw" || source->bytes.size() != menu.size ||
      menu.size < kManualTopicStart + kManualTopicBytes) {
    return std::unexpected("manual: truncated or mismatched MENUE.PRG");
  }
  auto strings = DecodeManualTopics(
      std::span(source->bytes).subspan(kManualTopicStart, kManualTopicBytes));
  if (!strings) return std::unexpected(strings.error());
  return TextContribution{"manual-topics",
                          "text.menu.manual.",
                          {source->path, HashOf(*source)},
                          std::move(*strings)};
}
}  // namespace

std::expected<std::vector<std::byte>, std::string> EncodeManualTopics(
    const Content::JsonDocument& strings) {
  std::vector<std::byte> offsets;
  std::vector<std::byte> body;
  for (std::size_t i = 0; i < kTopicStrings; ++i) {
    const auto id = TopicId(i);
    const auto found = strings.find(id);
    if (found == strings.end() || !found->is_string()) {
      return std::unexpected(id + ": missing manual text");
    }
    const auto slot =
        Content::EncodeGameText(found->get_ref<const std::string&>(), id);
    if (!slot) return std::unexpected(slot.error());
    if (!AppendHalfword(
            offsets,
            static_cast<std::int64_t>(kTopicStrings + body.size() / kHalfword),
            false)) {
      return std::unexpected(id + ": manual topic table too large");
    }
    body.insert(body.end(), slot->begin(), slot->end());
    if (body.size() % kHalfword != 0) body.push_back(kTopicPadding);
  }
  offsets.insert(offsets.end(), body.begin(), body.end());
  return offsets;
}

std::expected<Content::JsonDocument, std::string> DecodeManualTopics(
    std::span<const std::byte> table) {
  constexpr auto kStart = kTopicStrings * kHalfword;
  if (table.size() < kStart || Read(table, 0, kHalfword) != kTopicStrings) {
    return std::unexpected("manual: invalid topic index");
  }
  auto strings = Content::JsonDocument::object();
  const auto offset = [table](std::size_t i) {
    return kHalfword * Read(table, i * kHalfword, kHalfword);
  };
  for (std::size_t i = 0; i < kTopicStrings; ++i) {
    const auto id = TopicId(i);
    const auto begin = offset(i);
    const auto end = i + 1 < kTopicStrings ? offset(i + 1) : table.size();
    if (begin < kStart || begin >= end || end > table.size()) {
      return std::unexpected(id + ": invalid manual text offsets");
    }
    const auto decoded =
        Content::DecodeGameText(table.subspan(begin, end - begin), id);
    if (!decoded) return std::unexpected(decoded.error());
    strings[id] = decoded->markup;
  }
  const auto catalog = CatalogOf(strings);
  if (!catalog) return std::unexpected(catalog.error());
  if (auto valid = Content::ValidateManualTopics(*catalog); !valid) {
    return std::unexpected(valid.error());
  }
  const auto rebuilt = EncodeManualTopics(strings);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (!std::ranges::equal(*rebuilt, table)) {
    return std::unexpected("manual: original topic table does not round trip");
  }
  return strings;
}

namespace {
using ListedTopics = std::vector<std::pair<std::uint32_t, std::uint64_t>>;

std::expected<ListedTopics, std::string> ListTopics(const RunStart& start) {
  ListedTopics listed;
  for (std::uint32_t topic = 1; topic <= Content::kHelpTopicCount; ++topic) {
    const auto entry =
        std::ranges::find(start.entries, Content::HelpPageSource(topic),
                          &Content::DataStore::Entry::path);
    if (entry == start.entries.end()) continue;
    if (entry->form != "raw") {
      return std::unexpected(std::format(
          "{} help page import requires a raw source", entry->path));
    }
    listed.emplace_back(topic, entry->size);
  }
  return listed;
}
}  // namespace

std::expected<TableConversionReport, std::string> ConvertHelpPages(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto listed = ListTopics(*start);
  if (!listed) return std::unexpected(listed.error());
  if (listed->empty()) return TableConversionReport{};
  // The shared native font and save contributor first, without replacing
  // that owner's authored edits when this converter is forced.
  if (auto save = ConvertSaveText(root, false); !save) {
    return std::unexpected(save.error());
  }
  start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  std::vector<TopicSource> sources;
  std::vector<TextContribution> contributions;
  for (const auto& [topic, size] : *listed) {
    auto source = ImportTopic(root, start->previous, topic, size);
    if (!source) return std::unexpected(source.error());
    const std::string_view slug = Content::HelpTopicNameOf(topic).slug;
    contributions.push_back({.owner = std::format("help-pages.{}", slug),
                             .prefix = std::format("text.ui.help.{}.", slug),
                             .source = {source->file.path, source->sha256},
                             .strings = source->imported.strings});
    sources.push_back(*std::move(source));
  }
  const auto menu =
      std::ranges::find(start->entries, Content::kManualTopicSource,
                        &Content::DataStore::Entry::path);
  const bool topics = menu != start->entries.end();
  if (topics) {
    auto imported = ImportManualTopics(root, *menu);
    if (!imported) return std::unexpected(imported.error());
    contributions.push_back(std::move(*imported));
  }
  auto text =
      PrepareTextContributions(root, start->previous, contributions, force);
  if (!text) return std::unexpected(text.error());
  auto pages = PreparePages(root, start->previous, sources, force);
  if (!pages) return std::unexpected(pages.error());
  if (auto valid = ValidatePages(root, sources, pages->pages,
                                 text->catalog_json, topics);
      !valid) {
    return std::unexpected(valid.error());
  }
  const std::array batches{pages->batch, text->batch};
  auto manifest = start->previous;
  for (const ConverterBatch& part : batches) {
    ReplaceConverterOutputs(manifest, part.name, part.version, part.outputs);
  }
  TableConversionReport report{
      .converted = pages->files.size(),
      .unchanged = sources.size() - pages->files.size()};
  if (pages->files.empty() && text->files.empty() &&
      manifest == start->previous) {
    return report;
  }
  std::vector<OutputBytes> files;
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  for (const auto& file : pages->files) {
    files.push_back({file.name, file.bytes});
  }
  auto published =
      PublishPreparedBatches(root, start->previous, batches, files);
  if (!published) return std::unexpected(published.error());
  report.removed = *published;
  return report;
}

}  // namespace VS::Extract
