#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/Stream.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/DataStore.hpp"
#include "Core/Log.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/CreditsFontConversion.hpp"
#include "Extract/CreditsTimelineConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "TestSupport/EndingDisplayRecorder.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/StaffRollImages.hpp"

namespace {
namespace Credits = VS::Ending::Credits;
namespace Ending = VS::Ending;
namespace content = VS::Content;
namespace extract = VS::Extract;
using content::CreditsEvent;
using content::CreditsFace;
using content::CreditsTimeline;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;
using EventKind = content::CreditsEventKind;

constexpr std::uint16_t kTextPalette = 30780;
constexpr std::int16_t kGlyphCell = 16;
constexpr std::uint64_t kFnvOffset = 0xCBF29CE484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001B3ULL;
// The original roll as the byte script played it before the timeline
// (recorded from ENDING.PRG's script with every hold time at 1600).
constexpr std::size_t kOriginalFrames = 27431;
constexpr std::size_t kOriginalDraws = 2912528;
constexpr std::int32_t kOriginalElapsed = 27431;
constexpr std::uint64_t kOriginalDigest = 0xAF75936C70F686CEULL;

std::filesystem::path ConfiguredData() { return {"Native\\data"}; }

std::vector<std::byte> ConfiguredEnding() {
  const auto path = ConfiguredData() / "disc" / "ENDING" / "ENDING.PRG";
  if (!std::filesystem::is_regular_file(path)) return {};
  auto bytes = extract::ReadFileBytes(path);
  if (!bytes || bytes->size() < extract::kCreditsHoldFramesOffset +
                                    extract::kCreditsHoldFramesBytes) {
    return {};
  }
  return std::move(*bytes);
}

std::span<const std::byte> ConfiguredScript(std::span<const std::byte> module) {
  return module.subspan(extract::kCreditsScriptOffset,
                        extract::kCreditsScriptBytes);
}

std::span<const std::byte> ConfiguredHolds(std::span<const std::byte> module) {
  return module.subspan(extract::kCreditsHoldFramesOffset,
                        extract::kCreditsHoldFramesBytes);
}

// The configured ENDING.PRG's credits script and hold frames decoded.
std::expected<extract::ImportedCreditsTimeline, std::string> DecodeConfigured(
    std::span<const std::byte> module) {
  return extract::DecodeCreditsTimeline(ConfiguredScript(module),
                                        ConfiguredHolds(module));
}

CreditsEvent Event(EventKind kind, std::uint32_t frames = 0,
                   std::size_t illustration = 0) {
  return {.kind = kind, .frames = frames, .illustration = illustration};
}

CreditsEvent Line(std::string text, CreditsFace face = CreditsFace::kFirst,
                  bool underline = false, std::vector<std::size_t> kern = {}) {
  return {.kind = EventKind::kText,
          .line = {.text = std::move(text),
                   .face = face,
                   .underline = underline,
                   .kern = std::move(kern)}};
}

// A timeline using every event kind, with byte-script waits and holds.
CreditsTimeline Sample() {
  CreditsTimeline timeline;
  timeline.hold_frames.fill(1600);
  timeline.hold_frames[5] = 900;
  timeline.events = {Event(EventKind::kWait, 60),
                     Event(EventKind::kRipple),
                     Event(EventKind::kFadeIn),
                     Line("Starring", CreditsFace::kFirst, true),
                     Event(EventKind::kWait, 20),
                     Line("Ashley Riot", CreditsFace::kSecond, false, {1, 7}),
                     Line(std::string("M\xFCllenkamp")),
                     Event(EventKind::kIllustrations),
                     Event(EventKind::kHold, 140, 2),
                     Event(EventKind::kTitleLogo),
                     Event(EventKind::kCopyright),
                     Event(EventKind::kFreezeScroll),
                     Event(EventKind::kFinCaption),
                     Event(EventKind::kFadeOut),
                     Event(EventKind::kEnd)};
  return timeline;
}

// An ENDING.PRG holding `timeline` as its byte script and hold table.
std::string SourceFile(const CreditsTimeline& timeline) {
  std::string bytes(
      extract::kCreditsHoldFramesOffset + extract::kCreditsHoldFramesBytes,
      '\0');
  const auto script = extract::EncodeCreditsScript(timeline);
  REQUIRE(script);
  REQUIRE(script->size() <= extract::kCreditsScriptBytes);
  std::ranges::transform(
      *script, bytes.begin() + extract::kCreditsScriptOffset,
      [](std::byte byte) { return static_cast<char>(byte); });
  for (std::size_t index = 0; index < timeline.hold_frames.size(); ++index) {
    const auto at = extract::kCreditsHoldFramesOffset + (index * 2);
    bytes[at] = static_cast<char>(timeline.hold_frames.at(index) & 0xFF);
    bytes[at + 1] = static_cast<char>(timeline.hold_frames.at(index) >> 8);
  }
  return bytes;
}

void Source(const VS::test_support::ScratchDataRoot& root,
            std::string_view prefix, const std::string& bytes) {
  root.Write(std::string(prefix) + "/disc/ENDING/ENDING.PRG", bytes);
  root.Write(std::string(prefix) + "/files.tsv",
             "lba\tsize\tform\tpath\n24\t" + std::to_string(bytes.size()) +
                 "\traw\tENDING/ENDING.PRG\n");
}

// Publishes `text` as the credits timeline of a store with no disc files and
// opens it.
std::expected<void, std::string> OpenAuthored(
    const VS::test_support::ScratchDataRoot& root, std::string_view text) {
  root.Write(content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
  root.Write(content::kCreditsTimelinePath, text);
  content::ConversionManifest manifest;
  manifest.converters.emplace(content::kCreditsTimelineConverter.name,
                              content::kCreditsTimelineConverter.version);
  manifest.outputs.push_back(
      {.id = std::string(content::kCreditsTimelineOutputId),
       .source = std::string(content::kCreditsTimelineSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(content::kCreditsTimelineConverter.name),
       .files = {std::string(content::kCreditsTimelinePath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
  if (auto written = extract::WriteConversionManifest(root.Root(), manifest);
      !written) {
    return std::unexpected(written.error());
  }
  return content::DataStore::Open(root.Root());
}

// A JSON timeline document with every hold at 100 around `events`.
std::string Document(std::string_view events) {
  std::string holds;
  for (std::size_t index = 0; index < content::kCreditsIllustrationCount;
       ++index) {
    holds += std::string(index == 0 ? "" : ",") + "\"" +
             content::CreditsIllustrationIdentity(index) + "\":100";
  }
  return std::string(R"({"schema":"vs.credits-timeline","schema_version":2,)") +
         R"("hold_frames":{)" + holds + R"(},"events":[)" +
         std::string(events) + "]}";
}

std::string ParseRefusal(std::string_view events) {
  const std::string text = Document(events);
  const auto parsed =
      content::ParseCreditsTimeline(std::as_bytes(std::span(text)));
  return parsed ? std::string() : parsed.error();
}

// The credits font imported from widths where glyph n is 5 + n % 4 pixels
// wide.
content::CreditsFont TestFont() {
  std::array<std::byte, extract::kCreditsFontSourceBytes> widths{};
  for (std::size_t glyph = 0; glyph < widths.size(); ++glyph) {
    widths.at(glyph) = static_cast<std::byte>(5 + (glyph % 4));
  }
  auto imported = extract::DecodeCreditsFont(widths);
  REQUIRE(imported);
  return imported ? std::move(imported->definitions) : content::CreditsFont{};
}

std::pair<int, int> FirstFaceTexel(char character) {
  const int glyph = static_cast<unsigned char>(character) - 0x20;
  return {(glyph & 15) * kGlyphCell, (glyph >> 4) * kGlyphCell};
}

// Folds every draw of a frame, field by field, into one FNV-1a digest when
// the frame's ordering table is drawn.
class TraceHost final
    : public VS::test_support::EndingDisplayRecorder<Credits::StaffRollHost> {
 public:
  const VS::Content::CreditsTimeline* timeline = nullptr;
  const content::CreditsFont* font = nullptr;
  // Every text glyph's texel, over the whole roll.
  std::set<std::pair<int, int>> text_texels;
  std::uint64_t digest = kFnvOffset;
  std::size_t frames = 0;
  std::size_t draws = 0;

  void BeginRippleProjection(int depth) override { Fold(depth); }
  [[nodiscard]] std::array<Ending::ScreenPoint, Ending::kQuadCorners>
  ProjectQuad(const std::array<Credits::ModelVertex, Ending::kQuadCorners>&
                  vertices) override {
    std::array<Ending::ScreenPoint, Ending::kQuadCorners> corners{};
    for (std::size_t corner = 0; corner < corners.size(); ++corner) {
      corners.at(corner) = {vertices.at(corner).x, vertices.at(corner).y};
      Fold(vertices.at(corner).z);
    }
    return corners;
  }
  void StartEndingMusic(const VS::Audio::XaStreamRequest& music) override {
    Fold(music.volume);
  }
  void StopMusic() override {}
  void LoadStaffRollImages() override {
    images_ = VS::test_support::BlankStaffRollImages();
  }
  [[nodiscard]] const VS::Content::NativeImage* StaffRollImage(
      std::string_view id) const override {
    const auto found = images_.find(id);
    return found != images_.end() ? &found->second : nullptr;
  }
  void ReleaseStaffRollImages() override { images_.clear(); }
  [[nodiscard]] const VS::Content::CreditsTimeline* Timeline() override {
    return timeline;
  }
  [[nodiscard]] const content::CreditsFont* Font() override { return font; }
  [[nodiscard]] bool UpdateClearProgress() override { return true; }
  void ShowClearResults() override {}

  void DrawOrderingTable(int ordering_slot) override {
    Fold(ordering_slot);
    FoldFrame();
  }

 private:
  VS::test_support::StaffRollImageMap images_;

  void Fold(std::int64_t value) {
    for (int byte = 0; byte < 8; ++byte) {
      digest ^= static_cast<std::uint64_t>(value >> (byte * 8)) & 0xFFU;
      digest *= kFnvPrime;
    }
  }
  void Fold(const Ending::ScreenPoint& point) {
    Fold(point.x);
    Fold(point.y);
  }
  void Fold(const Ending::TexelPoint& texel) {
    Fold(texel.u);
    Fold(texel.v);
  }
  void FoldFrame() {
    Fold(static_cast<std::int64_t>(frames));
    for (const auto& sprite : sprites) {
      if (sprite.palette == kTextPalette && sprite.height == kGlyphCell) {
        text_texels.emplace(sprite.texel.u, sprite.texel.v);
      }
      Fold(sprite.ordering_slot);
      Fold(sprite.position);
      Fold(sprite.texel);
      Fold(sprite.width);
      Fold(sprite.height);
      Fold(sprite.palette);
      Fold(sprite.brightness);
      Fold(sprite.semi_transparent ? 1 : 0);
    }
    for (const auto& glyph : glyphs) {
      Fold(glyph.ordering_slot);
      Fold(glyph.position);
      Fold(glyph.texel);
      Fold(glyph.palette);
    }
    for (const auto& quad : textured_quads) {
      Fold(quad.ordering_slot);
      for (const auto& corner : quad.corners) Fold(corner);
      for (const auto& texel : quad.texels) Fold(texel);
      Fold(quad.palette);
      Fold(quad.texture_page);
      Fold(quad.brightness);
      Fold(quad.semi_transparent ? 1 : 0);
    }
    for (const auto& quad : gradient_quads) {
      Fold(quad.ordering_slot);
      for (const auto& corner : quad.corners) Fold(corner);
      for (const auto level : quad.brightness) Fold(level);
      Fold(quad.semi_transparent ? 1 : 0);
    }
    for (const auto& tile : tiles) {
      Fold(tile.ordering_slot);
      Fold(tile.position);
      Fold(tile.width);
      Fold(tile.height);
      Fold(tile.brightness);
      Fold(tile.semi_transparent ? 1 : 0);
    }
    for (const auto& change : page_changes) {
      Fold(change.ordering_slot);
      Fold(change.texture_page);
    }
    draws += sprites.size() + glyphs.size() + textured_quads.size() +
             gradient_quads.size() + tiles.size() + page_changes.size();
    sprites.clear();
    glyphs.clear();
    textured_quads.clear();
    gradient_quads.clear();
    tiles.clear();
    page_changes.clear();
    calls.clear();
    loaded_pixels.clear();
    ++frames;
  }
};

// Swallows the staff roll's warnings; the trace has no art to upload.
struct QuietLog {
  VS::Core::LogObserver saved =
      VS::Core::SetLogObserver([](const VS::Core::LogRecord& /*record*/) {});
  QuietLog() = default;
  QuietLog(const QuietLog&) = delete;
  QuietLog& operator=(const QuietLog&) = delete;
  QuietLog(QuietLog&&) = delete;
  QuietLog& operator=(QuietLog&&) = delete;
  ~QuietLog() { VS::Core::SetLogObserver(std::move(saved)); }
};

// The staff roll played from `timeline` with every draw folded.
struct Played {
  std::size_t frames = 0;
  std::size_t draws = 0;
  std::int32_t elapsed = 0;
  std::uint64_t digest = 0;
  std::set<std::pair<int, int>> text_texels;
  std::array<std::uint16_t, content::kCreditsIllustrationCount> hold_frames{};
};

Played Play(const CreditsTimeline& timeline, const content::CreditsFont& font) {
  TraceHost host;
  host.timeline = &timeline;
  host.font = &font;
  Credits::State state;
  const QuietLog quiet;
  CHECK(Credits::RunStaffRoll(state, host));
  return {.frames = host.frames,
          .draws = host.draws,
          .elapsed = state.elapsed_frames,
          .digest = host.digest,
          .text_texels = host.text_texels,
          .hold_frames = state.illustration.hold_frames};
}

// The error importing `script` gives with every hold at 1; empty when it
// imports.
std::string ScriptRefusal(const std::vector<int>& script) {
  std::vector<std::byte> bytes;
  std::ranges::transform(script, std::back_inserter(bytes), [](int value) {
    return static_cast<std::byte>(value);
  });
  const std::vector<std::byte> holds(extract::kCreditsHoldFramesBytes,
                                     std::byte{1});
  const auto decoded = extract::DecodeCreditsTimeline(bytes, holds);
  return decoded ? std::string() : decoded.error();
}

// Converts Sample() under `root`/source, renames its first credit line,
// removes the schema and converts again; returns the edited timeline.
std::string ConvertedEdit(const VS::test_support::ScratchDataRoot& root) {
  Source(root, "source", SourceFile(Sample()));
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscCreditsTimeline(data, false));
  std::string edited =
      ReplacedOnce(ReadTestFile(data / content::kCreditsTimelinePath),
                   "\"Starring\"", "\"Starring, at length\"");
  root.Write("source/" + std::string(content::kCreditsTimelinePath), edited);
  std::filesystem::remove(data / content::kCreditsTimelineSchemaPath);
  REQUIRE(extract::ConvertDiscCreditsTimeline(data, false));
  return edited;
}

// Publishes an authored timeline whose first wait is `first_wait` frames,
// checks the store loads it unchanged and plays it.
Played PlayAuthored(const VS::test_support::ScratchDataRoot& root,
                    const content::CreditsFont& font,
                    std::uint32_t first_wait) {
  CreditsTimeline timeline;
  timeline.hold_frames.fill(77);
  timeline.events = {Line("Zed Quill, Lead Timeline Author"),
                     Event(EventKind::kWait, first_wait),
                     Line("Kern", CreditsFace::kSecond, true, {2}),
                     Event(EventKind::kWait, 91),
                     Event(EventKind::kHold, 12345, 1),
                     Event(EventKind::kEnd)};
  REQUIRE(OpenAuthored(root, content::FormatCreditsTimeline(timeline)));
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* loaded = store->StaffRollTimeline();
  REQUIRE(loaded != nullptr);
  CHECK(*loaded == timeline);
  return Play(*loaded, font);
}
}  // namespace

TEST_CASE("Original credits timeline plays the byte script's frames and draws",
          "[credits-timeline][ending]") {
  const auto module = ConfiguredEnding();
  if (module.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto bytes = std::span(module);
  const auto imported = DecodeConfigured(bytes);
  REQUIRE(imported);
  if (!imported) return;
  const auto font = extract::DecodeCreditsFont(bytes.subspan(
      extract::kCreditsFontSourceOffset, extract::kCreditsFontSourceBytes));
  REQUIRE(font);
  if (!font) return;
  const Played played = Play(imported->timeline, font->definitions);
  INFO("frames " << played.frames << " draws " << played.draws << " elapsed "
                 << played.elapsed << " digest " << std::hex << played.digest);
  CHECK(played.frames == kOriginalFrames);
  CHECK(played.draws == kOriginalDraws);
  CHECK(played.elapsed == kOriginalElapsed);
  CHECK(played.digest == kOriginalDigest);
}

TEST_CASE("Original credits timeline round trips its source bytes",
          "[credits-timeline][extract]") {
  const auto module = ConfiguredEnding();
  if (module.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto script = ConfiguredScript(module);
  const auto holds = ConfiguredHolds(module);
  const auto imported = extract::DecodeCreditsTimeline(script, holds);
  REQUIRE(imported);
  if (!imported) return;
  const auto& timeline = imported->timeline;
  CHECK(content::ValidateCreditsTimeline(timeline).has_value());
  const auto rebuilt = extract::EncodeCreditsScript(timeline);
  REQUIRE(rebuilt);
  if (rebuilt) {
    CHECK(std::ranges::equal(*rebuilt, script.first(imported->script_bytes)));
  }
  for (std::size_t index = 0; index < timeline.hold_frames.size(); ++index) {
    const auto low = static_cast<unsigned>(holds[index * 2]);
    const auto high = static_cast<unsigned>(holds[index * 2 + 1]);
    CHECK(timeline.hold_frames[index] == (low | high << 8U));
  }
  // Only zero padding follows the end code.
  CHECK(std::ranges::all_of(
      script.subspan(imported->script_bytes),
      [](std::byte value) { return value == std::byte{}; }));
}

TEST_CASE("Original credits timeline provenance restores its source bytes",
          "[credits-timeline][extract]") {
  const auto module = ConfiguredEnding();
  if (module.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto script = ConfiguredScript(module);
  const auto holds = ConfiguredHolds(module);
  const extract::CreditsTimelineSource source{{script.begin(), script.end()},
                                              {holds.begin(), holds.end()}};
  const std::string provenance =
      extract::FormatCreditsTimelineProvenance(source, std::string(64, 'b'));
  const auto restored = extract::ParseCreditsTimelineProvenance(
      std::as_bytes(std::span(provenance)));
  REQUIRE(restored);
  if (restored) CHECK(*restored == source);
}

TEST_CASE("Original credits timeline formats and parses as authored JSON",
          "[credits-timeline][extract]") {
  const auto module = ConfiguredEnding();
  if (module.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = DecodeConfigured(module);
  REQUIRE(imported);
  if (!imported) return;
  const auto& timeline = imported->timeline;
  const std::string text = content::FormatCreditsTimeline(timeline);
  const auto parsed =
      content::ParseCreditsTimeline(std::as_bytes(std::span(text)));
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == timeline);
  CHECK(text.contains("Ashley Riot"));
}

TEST_CASE("Committed credits timeline schema matches the authoring contract",
          "[credits-timeline]") {
  auto schema = ReadTestFile(
      "Native\\Content\\schemas\\catalogs\\ending\\credits-timeline.schema."
      "json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatCreditsTimelineSchema());
}

TEST_CASE("Credits timeline refuses events the staff roll cannot play",
          "[credits-timeline]") {
  const auto sample = Sample();
  const std::string text = content::FormatCreditsTimeline(sample);
  const auto parsed =
      content::ParseCreditsTimeline(std::as_bytes(std::span(text)));
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == sample);
  CHECK(ParseRefusal(R"({"event":"end"})").empty());
  CHECK(ParseRefusal(R"({"event":"scroll"},{"event":"end"})")
            .contains("is \"scroll\", not a credits event"));
  CHECK(ParseRefusal(R"({"event":"wait","frames":70000},{"event":"end"})")
            .contains("a wait of 70000 frames is over 65535"));
  CHECK(
      ParseRefusal(
          R"({"event":"hold","illustration":"dragon-duel","frames":0},{"event":"end"})")
          .contains("a hold of 0 frames is outside 1 to 65535"));
  CHECK(
      ParseRefusal(
          R"({"event":"hold","illustration":"illustration-17","frames":9},{"event":"end"})")
          .contains("unknown staff-roll illustration"));
  CHECK(ParseRefusal(R"({"event":"wait","frames":2})")
            .contains("must close with exactly one end event"));
  CHECK(ParseRefusal(R"({"event":"end"},{"event":"wait","frames":2})")
            .contains("must close with exactly one end event"));
}

TEST_CASE("Credits timeline refuses text the staff roll cannot draw",
          "[credits-timeline]") {
  CHECK(ParseRefusal(R"({"event":"text","text":"A\u0001"},{"event":"end"})")
            .contains("character 1 is U+0001"));
  CHECK(ParseRefusal(R"({"event":"text","text":"\u0100"},{"event":"end"})")
            .contains("past U+00FF"));
  CHECK(
      ParseRefusal(
          R"({"event":"text","text":"\u00E9","face":"second"},{"event":"end"})")
          .contains("the second face draws U+0020 to U+008F"));
  CHECK(ParseRefusal(R"({"event":"text","text":""},{"event":"end"})")
            .contains("a credit line needs text"));
  CHECK(ParseRefusal(
            R"({"event":"text","text":"AB","kern":[1,1]},{"event":"end"})")
            .contains("kern positions must increase"));
  CHECK(ParseRefusal(R"({"event":"text","text":"AB","size":2},{"event":"end"})")
            .contains("size"));
}

TEST_CASE("Credits timeline refuses overlong lines and missing holds",
          "[credits-timeline]") {
  CreditsTimeline long_line;
  long_line.hold_frames.fill(1);
  long_line.events = {Line(std::string(255, 'A'), CreditsFace::kFirst, true),
                      Event(EventKind::kEnd)};
  CHECK(content::ValidateCreditsTimeline(long_line).error().contains(
      "the line needs 256 codes; the staff roll draws at most 255"));
  long_line.events.front().line.underline = false;
  CHECK(content::ValidateCreditsTimeline(long_line).has_value());
  long_line.hold_frames[3] = 0;
  CHECK(content::ValidateCreditsTimeline(long_line).error().contains(
      "checkered-skirt holds for 0 frames"));
  const std::string missing_hold = ReplacedOnce(
      Document(R"({"event":"end"})"), R"(,"family-portrait":100)", "");
  CHECK_FALSE(
      content::ParseCreditsTimeline(std::as_bytes(std::span(missing_hold)))
          .has_value());
}

TEST_CASE("Credits script import refuses bytes it cannot author",
          "[credits-timeline][extract]") {
  CHECK(ScriptRefusal({2, 2, 'H', 'I', 0xFF}).empty());
  CHECK(ScriptRefusal({9, 0xFF}).contains(
      "opcode 9 at 0x0 has no timeline form"));
  CHECK(ScriptRefusal({4, 7, 0xFF}).contains("special 7"));
  CHECK(
      ScriptRefusal({2, 2, 'A', 0x05, 0xFF}).contains("has no timeline form"));
  CHECK(ScriptRefusal({8, 2, 160, 0, 0xFF}).contains("has no timeline form"));
  CHECK(ScriptRefusal({8, 16, 0, 1, 0xFF}).contains("has no timeline form"));
}

TEST_CASE(
    "Credits script import refuses unterminated scripts and encoding refuses "
    "odd waits",
    "[credits-timeline][extract]") {
  CHECK(ScriptRefusal({1, 3}).contains("no end code"));
  CHECK(ScriptRefusal({2, 9, 'A'}).contains("runs past the script"));
  auto odd = Sample();
  odd.events.front().frames = 61;
  CHECK_FALSE(extract::EncodeCreditsScript(odd).has_value());
}

TEST_CASE(
    "Credits timeline converter preserves ownership edits and refuses stale "
    "sources",
    "[credits-timeline][extract]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  const std::string edited = ConvertedEdit(root);
  const auto data = root.Root() / "source";
  const auto json = data / content::kCreditsTimelinePath;
  CHECK(ReadTestFile(json) == edited);
  CHECK(std::filesystem::is_regular_file(data /
                                         content::kCreditsTimelineSchemaPath));

  auto stale = SourceFile(Sample());
  stale.front() = 'x';
  root.Write("source/disc/ENDING/ENDING.PRG", stale);
  CHECK_FALSE(extract::ConvertDiscCreditsTimeline(data, false));
  CHECK(ReadTestFile(json) == edited);
}

TEST_CASE(
    "Credits timeline converter writes the timeline and schema and repeats "
    "unchanged",
    "[credits-timeline][extract]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  Source(root, "source", SourceFile(Sample()));
  const auto data = root.Root() / "source";
  const auto first = extract::ConvertDiscCreditsTimeline(data, false);
  REQUIRE(first);
  if (first) CHECK(first->converted == 1);
  CHECK(ReadTestFile(data / content::kCreditsTimelinePath) ==
        content::FormatCreditsTimeline(Sample()));
  CHECK(ReadTestFile(data / content::kCreditsTimelineSchemaPath) ==
        content::FormatCreditsTimelineSchema());
  const auto repeat = extract::ConvertDiscCreditsTimeline(data, false);
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->unchanged == 1);
}

TEST_CASE("Credits timeline converter publishes authored edits to the store",
          "[credits-timeline][extract]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  ConvertedEdit(root);
  REQUIRE(content::DataStore::Open(root.Root() / "source"));
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* loaded = store->StaffRollTimeline();
  REQUIRE(loaded != nullptr);
  CHECK(loaded->events.at(3).line.text == "Starring, at length");
  CHECK(loaded->hold_frames[5] == 900);
}

namespace {
void LegacyTimeline(const VS::test_support::ScratchDataRoot& root) {
  Source(root, "source", SourceFile(Sample()));
  const auto dir = root.Root() / "source";
  REQUIRE(extract::ConvertDiscCreditsTimeline(dir, false));
  auto manifest = content::LoadConversionManifest(dir);
  if (!manifest || !*manifest) FAIL("missing timeline");
  (*manifest)->converters.at("credits-timeline-json") = 1;
  REQUIRE(extract::WriteConversionManifest(dir, **manifest));
  auto legacy = Document(
      R"({"event":"hold","illustration":"illustration-06","frames":271},{"event":"end"})");
  legacy =
      ReplacedOnce(legacy, R"("schema_version":2)",
                   R"("schema_version":1,"display_name":"My illustration-06")");
  for (std::size_t i = 0; i < content::kCreditsIllustrationCount; ++i) {
    legacy = ReplacedOnce(legacy, content::CreditsIllustrationIdentity(i),
                          std::format("illustration-{:02}", i + 1));
  }
  VS::test_support::WriteTestFile(dir, content::kCreditsTimelinePath, legacy);
}
}  // namespace

TEST_CASE("Credits hold keys and events migrate together without changing text",
          "[credits-timeline][ui-image-upgrade]") {
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  LegacyTimeline(root);
  const auto dir = root.Root() / "source";
  auto upgraded = extract::UpgradeUiImageAuthoring(dir);
  if (!upgraded) FAIL(upgraded.error());
  const auto text = ReadTestFile(dir / content::kCreditsTimelinePath);
  const auto parsed =
      content::ParseCreditsTimeline(std::as_bytes(std::span(text)));
  if (!parsed) FAIL(parsed.error());
  CHECK(parsed->events.front().illustration == 5);
  CHECK(parsed->events.front().frames == 271);
  CHECK(text.contains("My illustration-06"));
  CHECK(text.contains("armored-giant"));
}

TEST_CASE("Credits timeline converter refuses script bytes it cannot author",
          "[credits-timeline][extract]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  auto unknown = SourceFile(Sample());
  unknown[extract::kCreditsScriptOffset] = static_cast<char>(9);
  Source(root, "unknown", unknown);
  const auto refused =
      extract::ConvertDiscCreditsTimeline(root.Root() / "unknown", false);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains("has no timeline form"));
  CHECK_FALSE(std::filesystem::exists(root.Root() / "unknown" /
                                      content::kCreditsTimelinePath));
}

TEST_CASE("Data store refuses a malformed credits timeline",
          "[credits-timeline]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  const auto opened =
      OpenAuthored(root, Document(R"({"event":"wait","frames":4})"));
  REQUIRE_FALSE(opened);
  CHECK(opened.error().contains("must close with exactly one end event"));
  CHECK(opened.error().contains("VS.Extract credits-timeline"));
}

TEST_CASE(
    "Authored credits timeline reaches the staff roll without code changes",
    "[credits-timeline][ending]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  const auto font = TestFont();
  // Waits the byte script could not hold (odd, over 510) still play.
  const Played shorter = PlayAuthored(root, font, 31);
  const Played longer = PlayAuthored(root, font, 1001);
  CHECK(longer.elapsed - shorter.elapsed == 970);
  CHECK(shorter.hold_frames[0] == 77);
  CHECK(shorter.hold_frames[1] == 12345);
  for (const char character : std::string_view("ZQLT")) {
    CHECK(shorter.text_texels.contains(FirstFaceTexel(character)));
  }
  CHECK_FALSE(shorter.text_texels.contains(FirstFaceTexel('X')));
}

TEST_CASE("Authored credits timeline without credit lines draws no glyphs",
          "[credits-timeline][ending]") {
  content::DataStore::ScopedOverride restore;
  VS::test_support::ScratchDataRoot root("test-credits-timeline");
  const auto font = TestFont();
  // The original first line was a wait; removing a line removes its glyphs.
  CreditsTimeline fewer;
  fewer.hold_frames.fill(77);
  fewer.events = {Event(EventKind::kWait, 31), Event(EventKind::kEnd)};
  REQUIRE(OpenAuthored(root, content::FormatCreditsTimeline(fewer)));
  const Played removed =
      Play(*content::DataStore::Get()->StaffRollTimeline(), font);
  CHECK(removed.text_texels.empty());
}
