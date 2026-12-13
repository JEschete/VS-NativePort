#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ActorAnimation.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/EsqFile.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqEventForms.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ModelNaming.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {

namespace fs = std::filesystem;
namespace content = VS::Content;
using Bytes = std::vector<std::byte>;
using Lengths = std::array<std::uint8_t, content::kSeqEventLengthCount>;
using Axes = std::array<std::optional<std::int16_t>, content::kSeqAxes>;
using Tallies = std::map<std::string, std::size_t, std::less<>>;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedModels;
using VS::test_support::JsonFixture;
using VS::test_support::ReadModel;
using VS::test_support::Reparsed;

constexpr std::nullopt_t kNo = std::nullopt;
constexpr std::size_t kSampleBones = 2;
// The sample bank's layout: three 18-byte clip headers, then a 4-entry map.
constexpr std::size_t kClip0 = 8;
constexpr std::size_t kClip1 = 26;
constexpr std::size_t kMapAt = 62;
constexpr std::size_t kMotionAt = 66;

// A made-up stride table: each handled opcode takes 1 + op % 3 bytes.
Lengths TestLengths() {
  Lengths lengths{};
  for (std::size_t op = 0; op < lengths.size(); ++op) {
    lengths.at(op) = static_cast<std::uint8_t>(1 + op % 3);
  }
  return lengths;
}

Bytes Of(std::initializer_list<int> values) {
  Bytes bytes;
  for (const int value : values) {
    bytes.push_back(static_cast<std::byte>(value));
  }
  return bytes;
}

content::SeqCommand Command(std::uint16_t frames, Axes axes) {
  return {.frames = frames, .axes = axes};
}

content::SeqTrack Track(content::SeqStart start,
                        std::array<std::int16_t, content::kSeqAxes> initial,
                        std::vector<content::SeqCommand> commands) {
  return {.start = start,
          .initial = initial,
          .commands = std::move(commands),
          .terminated = true};
}

content::SeqTrack Vector(std::array<std::int16_t, content::kSeqAxes> initial,
                         std::vector<content::SeqCommand> commands) {
  return Track(content::SeqStart::kVector, initial, std::move(commands));
}

// Elements 0-2 are vector tracks, 3 and 4 the two scale forms, 5 an event
// script, 6 a travel track, 7 a track of commands alone and 8 unread bytes.
std::vector<content::SeqElement> SampleMotion() {
  using content::SeqStart;
  return {
      Vector({0, -4, 8190},
             {Command(3, {1, kNo, -2}), Command(40, {kNo, 7, kNo})}),
      Vector({2, 0, 0}, {Command(1, {300, kNo, kNo})}),
      Vector({-8192, 0, 16382}, {}),
      Track(SeqStart::kPackedScale, {64, 64, -16384}, {Command(2, {1, 1, 1})}),
      Track(SeqStart::kRawScale, {64, 0, 255}, {}),
      content::SeqEvents{.events = {{.frame = 0, .op = 4, .arguments = {9}},
                                    {.frame = 300,
                                     .op = 41,
                                     .arguments = {1, 2, 3, 4, 5, 6, 7}},
                                    {.frame = 5, .op = 0, .arguments = {}}}},
      Vector({10, 20, 30}, {Command(2, {kNo, kNo, kNo})}),
      Track(SeqStart::kNone, {},
            {Command(2, {-1, kNo, kNo}), Command(1, {kNo, 4000, kNo})}),
      content::SeqUnread{.bytes = Of({0xAB, 0xCD})},
  };
}

// An own clip reading every kind of element, a clip inheriting its keys that
// shares commands and reads an empty track, and one that plays scale tracks.
content::SeqBank SampleBank() {
  using content::SeqEmpty;
  using content::SeqEntry;
  using content::SeqOwn;
  content::SeqBank bank;
  bank.motion = SampleMotion();
  bank.clips = {
      {.length = 50,
       .base = std::nullopt,
       .flags = 3,
       .events = 5,
       .root = SeqOwn{.element = 0},
       .travel = 6,
       .rotations = {SeqOwn{.element = 1}, SeqOwn{.element = 2}},
       .scales = std::vector<content::SeqRef>{SeqOwn{.element = 3},
                                              SeqOwn{.element = 4}}},
      {.length = 4,
       .base = 0,
       .flags = 0,
       .events = std::nullopt,
       .root = SeqEntry{.element = 7, .command = 0},
       .travel = std::nullopt,
       .rotations = {SeqEntry{.element = 0, .command = 1}, SeqEmpty{.hint = 0}},
       .scales = std::nullopt},
      {.length = 1,
       .base = 0,
       .flags = 2,
       .events = std::nullopt,
       .root = SeqEntry{.element = 2, .command = 0},
       .travel = std::nullopt,
       .rotations = {SeqEntry{.element = 1, .command = 0},
                     SeqEntry{.element = 1, .command = 1}},
       .scales =
           std::vector<content::SeqRef>{SeqEntry{.element = 3, .command = 0},
                                        SeqEntry{.element = 7, .command = 2}}},
  };
  bank.map = {0, std::nullopt, 1, 2};
  return bank;
}

Bytes Encoded(const content::SeqBank& bank) {
  const auto bytes = content::EncodeSeqBank(bank, kSampleBones, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *bytes;
}

std::string EncodeError(const content::SeqBank& bank,
                        std::size_t bones = kSampleBones) {
  const auto bytes = content::EncodeSeqBank(bank, bones, TestLengths());
  REQUIRE_FALSE(bytes.has_value());
  return bytes.error();
}

std::string DecodeError(const Bytes& bytes) {
  const auto bank = content::DecodeSeqBank(bytes, kSampleBones, TestLengths());
  REQUIRE_FALSE(bank.has_value());
  return bank.error();
}

void CheckContains(const std::string& error, std::string_view part) {
  INFO(error);
  CHECK(error.find(part) != std::string::npos);
}

// A boneless bank whose one clip plays a track of `command` alone.
content::SeqBank LoneCommand(const content::SeqCommand& command) {
  content::SeqBank bank;
  bank.motion = {Vector({}, {command})};
  bank.clips = {{.length = 1,
                 .base = std::nullopt,
                 .flags = 0,
                 .events = std::nullopt,
                 .root = content::SeqOwn{.element = 0},
                 .travel = std::nullopt,
                 .rotations = {},
                 .scales = std::nullopt}};
  bank.map = {0};
  return bank;
}

// The bytes a lone command encodes to.
Bytes CommandBytes(const content::SeqCommand& command) {
  constexpr std::size_t kCommandAt = 25;  // header, clip, map and key
  const auto bytes =
      content::EncodeSeqBank(LoneCommand(command), 0, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  REQUIRE(bytes->size() > kCommandAt);
  CHECK(bytes->back() == std::byte{0});
  return {bytes->begin() + kCommandAt, bytes->end() - 1};
}

std::string CommandError(const content::SeqCommand& command) {
  const auto bytes =
      content::EncodeSeqBank(LoneCommand(command), 0, TestLengths());
  REQUIRE_FALSE(bytes.has_value());
  return bytes.error();
}

TEST_CASE("SEQ banks round-trip every element and reference",
          "[content-models][seq]") {
  const content::SeqBank bank = SampleBank();
  const Bytes bytes = Encoded(bank);
  const auto decoded =
      content::DecodeSeqBank(bytes, kSampleBones, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == bank);
  CHECK(Encoded(*decoded) == bytes);
}

void CheckDecodesAs(const Bytes& bytes, const content::SeqBank& bank) {
  const auto decoded =
      content::DecodeSeqBank(bytes, kSampleBones, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == bank);
}

// The sample bank with its commands-alone track unterminated, so that the
// unread AB CD after it reads as a command the bank's end cuts off. No clip
// plays that track far enough to read it.
content::SeqBank CutCommandBank() {
  content::SeqBank bank = SampleBank();
  std::get<content::SeqTrack>(bank.motion.at(7)).terminated = false;
  auto& scales = bank.clips.at(2).scales;
  if (!scales) {
    FAIL("the sample bank's clip 2 has no scale tracks");
    return bank;
  }
  scales->at(1) = content::SeqEntry{.element = 7, .command = 1};
  return bank;
}

TEST_CASE("SEQ banks keep the original ESQ quirks the game tolerates",
          "[content-models][seq]") {
  const content::SeqBank cut = CutCommandBank();
  const Bytes cut_bytes = Encoded(cut);
  CheckDecodesAs(cut_bytes, cut);
  Bytes reached = cut_bytes;
  reached.at(kClip1) = std::byte{5};
  CheckContains(DecodeError(reached),
                "has no terminator and its commands end at frame 3 of 4");
  content::SeqBank past_headers = SampleBank();
  past_headers.map.at(1) = content::SeqUnavailable{.source_clip = 3};
  CheckDecodesAs(Encoded(past_headers), past_headers);
  past_headers.map.at(1) = content::SeqUnavailable{.source_clip = 9};
  CheckContains(EncodeError(past_headers),
                "the map names clip 9 of 3, whose header would end past the");
}

// A boneless bank whose own clip plays an unterminated track, then `next`.
content::SeqBank UnterminatedBefore(content::SeqElement next) {
  content::SeqBank bank = LoneCommand(Command(2, {1, kNo, kNo}));
  std::get<content::SeqTrack>(bank.motion.at(0)).terminated = false;
  bank.motion.push_back(std::move(next));
  return bank;
}

content::SeqBank BonelessRebuilt(const content::SeqBank& bank) {
  const auto bytes = content::EncodeSeqBank(bank, 0, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  auto decoded = content::DecodeSeqBank(*bytes, 0, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  return *std::move(decoded);
}

TEST_CASE("SEQ export ends an unterminated track before an unmarked element",
          "[content-models][seq]") {
  const content::SeqBank orphan = UnterminatedBefore(
      content::SeqEvents{.events = {{.frame = 5, .op = 4, .arguments = {9}},
                                    {.frame = 6, .op = 0, .arguments = {}}}});
  content::SeqBank read = orphan;
  read.clips.at(0).events = 1;
  CHECK(BonelessRebuilt(read) == read);
  content::SeqBank expected = orphan;
  std::get<content::SeqTrack>(expected.motion.at(0)).terminated = true;
  expected.motion.at(1) = content::SeqUnread{.bytes = Of({5, 4, 9, 6, 0})};
  CHECK(BonelessRebuilt(orphan) == expected);

  content::SeqBank shared = UnterminatedBefore(
      Track(content::SeqStart::kNone, {}, {Command(1, {kNo, 4, kNo})}));
  shared.clips.push_back({.length = 1,
                          .base = 0,
                          .flags = 0,
                          .events = std::nullopt,
                          .root = content::SeqEntry{.element = 1, .command = 0},
                          .travel = std::nullopt,
                          .rotations = {},
                          .scales = std::nullopt});
  shared.map.emplace_back(std::optional<std::uint8_t>{1});
  expected = shared;
  std::get<content::SeqTrack>(expected.motion.at(0)).terminated = true;
  CHECK(BonelessRebuilt(shared) == expected);
}

TEST_CASE("Decoded SEQ tracks grow and shrink without breaking references",
          "[content-models][seq]") {
  content::SeqBank edited = SampleBank();
  std::get<content::SeqTrack>(edited.motion.at(0))
      .commands.push_back(Command(1, {kNo, kNo, 3}));
  std::get<content::SeqTrack>(edited.motion.at(6)).commands.clear();
  const Bytes bytes = Encoded(edited);
  CHECK(bytes.size() == Encoded(SampleBank()).size() + 2 - 3);
  const auto decoded =
      content::DecodeSeqBank(bytes, kSampleBones, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == edited);
}

TEST_CASE("Unavailable imported mappings preserve provenance without playing",
          "[content-models][seq][esq][native-seq-validation]") {
  auto bank = SampleBank();
  CHECK(VS::test_support::Required(content::ResolveSeqMapping(bank, 1)) ==
        std::optional<std::uint8_t>{});
  bank.map.at(1) = content::SeqUnavailable{.source_clip = 3};
  CHECK(content::ValidateSeqBank(bank, kSampleBones).has_value());
  CheckContains(
      ErrorOf(content::ResolveSeqMapping(bank, 1)),
      "map entry 1 is unavailable (source clip 3 is not a declared clip)");
  CHECK(VS::test_support::Required(content::ResolveSeqMapping(bank, 0)) ==
        std::optional<std::uint8_t>{0});
  CheckContains(ErrorOf(content::ResolveSeqMapping(bank, bank.map.size())),
                "map entry 4 is outside 4 entries");
  CHECK(content::SeqBankOf(content::SeqBankJson(bank), "bank") == bank);
  CheckDecodesAs(Encoded(bank), bank);
}

TEST_CASE("Unavailable imported mappings reject invalid source metadata",
          "[content-models][seq][esq][native-seq-validation]") {
  using content::JsonDocument;
  auto bank = SampleBank();
  bank.map.at(1) = content::SeqUnavailable{.source_clip = 255};
  CheckContains(ErrorOf(content::ValidateSeqBank(bank, kSampleBones)),
                "an unavailable source clip cannot be 255");
  CheckContains(EncodeError(bank), "an unavailable source clip cannot be 255");
  for (const JsonDocument& invalid :
       {JsonDocument{{"unavailable_source_clip", 255}},
        JsonDocument{{"unavailable_source_clip", -1}},
        JsonDocument{{"unavailable_source_clip", nullptr}},
        JsonDocument{{"unavailable_source_clip", 3}, {"clip", 0}},
        JsonDocument::object()}) {
    auto json = content::SeqBankJson(SampleBank());
    json["map"][1] = invalid;
    CHECK_FALSE(content::SeqBankOf(json, "bank").has_value());
  }
}

TEST_CASE("Offline encoding does not change unavailable mapping semantics",
          "[content-models][seq][esq][native-seq-validation]") {
  auto bank = SampleBank();
  SECTION("missing clip cannot become unavailable during encoding") {
    bank.map.at(1) = 3;
    CHECK_FALSE(content::ValidateSeqBank(bank, kSampleBones).has_value());
  }
  SECTION("source provenance cannot become a newly authored clip") {
    bank.map.at(1) = content::SeqUnavailable{.source_clip = 3};
    const auto added = bank.clips.front();
    bank.clips.push_back(added);
    CHECK(content::ValidateSeqBank(bank, kSampleBones).has_value());
  }
  CHECK_FALSE(
      content::EncodeSeqBank(bank, kSampleBones, TestLengths()).has_value());
}

TEST_CASE("SEQ files carry the map length, bones and rounded size",
          "[content-models][seq]") {
  const content::SeqFile file{.bones = kSampleBones, .bank = SampleBank()};
  const auto bytes = content::EncodeSeqFile(file, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  const std::size_t bank = Encoded(file.bank).size();
  CHECK(bytes->size() == 8 + bank);
  CHECK(bytes->at(0) == std::byte{4});
  CHECK(bytes->at(2) == std::byte{kSampleBones});
  CHECK(std::to_integer<std::size_t>(bytes->at(4)) == (bank + 3) / 4 * 4);
  const auto decoded = content::DecodeSeqFile(*bytes, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == file);
  SECTION("pad byte") {
    Bytes bad = *bytes;
    bad.at(1) = std::byte{1};
    CheckContains(ErrorOf(content::DecodeSeqFile(bad, TestLengths())),
                  "byte 0x1: the byte after the map length");
  }
  SECTION("size") {
    Bytes bad = *bytes;
    bad.at(4) = std::byte{0};
    CheckContains(ErrorOf(content::DecodeSeqFile(bad, TestLengths())),
                  "the size field says 0 bytes");
  }
  SECTION("map length") {
    Bytes bad = *bytes;
    bad.at(0) = std::byte{3};
    CheckContains(ErrorOf(content::DecodeSeqFile(bad, TestLengths())),
                  "the map length byte says 3");
  }
}

TEST_CASE("SEQ commands take the one form the encoder writes",
          "[content-models][seq]") {
  // Byte deltas, with a long run in an extra byte.
  CHECK(CommandBytes(Command(3, {1, kNo, -2})) == Of({0xA2, 0x01, 0xFE}));
  CHECK(CommandBytes(Command(40, {kNo, 7, kNo})) == Of({0x5F, 0x08, 0x07}));
  CHECK(CommandBytes(Command(287, {1, kNo, kNo})) == Of({0x9F, 0xFF, 0x01}));
  // Word deltas: every present axis sets its byte bit, the first word axis
  // rides in the packed word's top 13 bits, later ones follow as words, then
  // the byte axes.
  CHECK(CommandBytes(Command(2, {200, -300, 100})) ==
        Of({0x1D, 0x06, 0x46, 0xFE, 0xD4, 0x64}));
  CHECK(CommandBytes(Command(5, {kNo, kNo, kNo})) ==
        Of({0x03, 0x01, 0x00, 0x00}));
  // A first word axis past 13 bits makes an earlier axis carry the word.
  CHECK(CommandBytes(Command(2, {5, 5000, kNo})) ==
        Of({0x19, 0x00, 0x2E, 0x13, 0x88}));
  // A word clears its axis's byte bit, so a 1-frame command of words alone
  // still starts with a nonzero byte.
  CHECK(CommandBytes(Command(1, {300, kNo, kNo})) == Of({0x10, 0x09, 0x64}));
  CHECK(CommandBytes(Command(1, {kNo, 4000, kNo})) == Of({0x08, 0x7D, 0x02}));
}

TEST_CASE("SEQ encoding refuses commands the game cannot read",
          "[content-models][seq]") {
  CheckContains(CommandError(Command(1, {kNo, kNo, kNo})),
                "a 1-frame command must change an axis");
  CheckContains(CommandError(Command(2, {5000, kNo, kNo})),
                "the x delta 5000 needs more than 13 bits");
  CheckContains(CommandError(Command(0, {1, kNo, kNo})), "0 frames do not fit");
  CheckContains(CommandError(Command(288, {1, kNo, kNo})),
                "288 frames do not fit a command of byte deltas");
  CheckContains(CommandError(Command(260, {kNo, kNo, 300})),
                "260 frames do not fit a command of word deltas");
}

TEST_CASE("SEQ command runs survive their extra-byte boundary",
          "[content-models][seq]") {
  // The last run that fits the first byte, then the first that needs the
  // extra byte, for each command form.
  CHECK(CommandBytes(Command(31, {1, kNo, kNo})) == Of({0x9E, 0x01}));
  CHECK(CommandBytes(Command(32, {1, kNo, kNo})) == Of({0x9F, 0x00, 0x01}));
  CHECK(CommandBytes(Command(3, {kNo, kNo, kNo})) == Of({0x02, 0x00, 0x00}));
  CHECK(CommandBytes(Command(4, {kNo, kNo, kNo})) ==
        Of({0x03, 0x00, 0x00, 0x00}));
  CHECK(CommandBytes(Command(259, {kNo, kNo, kNo})) ==
        Of({0x03, 0xFF, 0x00, 0x00}));
}

TEST_CASE("SEQ event frames survive the long-frame byte",
          "[content-models][seq]") {
  content::SeqBank bank = LoneCommand(Command(32, {1, kNo, kNo}));
  auto& track = std::get<content::SeqTrack>(bank.motion.at(0));
  track.commands.push_back(Command(259, {kNo, kNo, kNo}));
  track.commands.push_back(Command(4, {kNo, kNo, kNo}));
  bank.motion.emplace_back(
      content::SeqEvents{.events = {{.frame = 254, .op = 4, .arguments = {9}},
                                    {.frame = 255, .op = 4, .arguments = {9}},
                                    {.frame = 510, .op = 0, .arguments = {}}}});
  bank.clips.at(0).length = 295;
  bank.clips.at(0).events = 1;
  const auto bytes = content::EncodeSeqBank(bank, 0, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  // Frame 254 takes one byte; 255 and later take 0xFF and the frames past it.
  const Bytes script =
      Of({0xFE, 0x04, 0x09, 0xFF, 0x00, 0x04, 0x09, 0xFF, 0xFF, 0x00});
  CHECK_FALSE(std::ranges::search(*bytes, script).empty());
  const auto decoded = content::DecodeSeqBank(*bytes, 0, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  CHECK(*decoded == bank);

  std::get<content::SeqEvents>(bank.motion.at(1)).events.back().frame = 511;
  CheckContains(EncodeError(bank, 0), "event 2's frame 511 is past 510");
}

TEST_CASE("SEQ encoding refuses what the bank cannot hold",
          "[content-models][seq]") {
  content::SeqBank bank = SampleBank();
  auto track = [&bank](std::size_t element) -> content::SeqTrack& {
    return std::get<content::SeqTrack>(bank.motion.at(element));
  };
  SECTION("odd key") {
    track(0).initial.at(1) = -3;
    CheckContains(EncodeError(bank), "motion element 0: the y key -3 is odd");
  }
  SECTION("raw scale read as packed") {
    track(4).initial = {0xFE, 1, 0};
    CheckContains(EncodeError(bank), "FE 01 would read as a packed scale");
  }
  SECTION("playback past an unterminated track") {
    track(0).terminated = false;
    CheckContains(EncodeError(bank),
                  "clip 0's root: motion element 0 has no terminator");
  }
  SECTION("flags") {
    bank.clips.at(1).flags = 4;
    CheckContains(EncodeError(bank), "clip 1: flags 0x4 hold bits");
  }
  SECTION("inherited base") {
    bank.clips.at(1).base = 2;
    CheckContains(EncodeError(bank), "clip 1: base 2 is not an own clip");
  }
  SECTION("events") {
    bank.clips.at(0).events = 0;
    CheckContains(EncodeError(bank), "which is not an event script");
  }
  SECTION("script end") {
    std::get<content::SeqEvents>(bank.motion.at(5)).events.back().op = 1;
    CheckContains(EncodeError(bank), "the last event's op 1 does not end");
  }
  SECTION("event arguments") {
    std::get<content::SeqEvents>(bank.motion.at(5)).events.front().arguments =
        {};
    CheckContains(EncodeError(bank), "has 0 argument bytes, not 1");
  }
  SECTION("missing scales") {
    bank.clips.at(0).scales.reset();
    CheckContains(EncodeError(bank), "its flags read scales, but it has none");
  }
  SECTION("key read from commands") {
    bank.clips.at(0).rotations.at(0) =
        content::SeqEntry{.element = 1, .command = 0};
    CheckContains(EncodeError(bank), "bone 0's rotation reads a key");
  }
  SECTION("bones") {
    CheckContains(EncodeError(bank, content::kSeqMaxBones + 1),
                  "42 bones is more than the 41");
  }
}

TEST_CASE("Typed bank validation refuses invalid references and playback data",
          "[content-models][seq][native-seq-validation]") {
  struct Edit {
    std::function<void(content::SeqBank&)> apply;
    std::string_view error;
  };
  const std::vector<Edit> edits{
      {[](content::SeqBank& bank) { bank.map.front() = 3; }, "missing clip 3"},
      {[](content::SeqBank& bank) {
         bank.clips.front().root =
             content::SeqOwn{.element = bank.motion.size()};
       },
       "its root reads a key"},
      {[](content::SeqBank& bank) { bank.clips.at(1).base = 1; },
       "not an own clip"},
      {[](content::SeqBank& bank) { bank.clips.at(2).base = 7; },
       "clip 2: base 7 is not an own clip"},
      {[](content::SeqBank& bank) { bank.clips.front().base = 1; },
       "clip 0: base 1 is not an own clip"},
      {[](content::SeqBank& bank) { bank.clips.at(1).flags = 4; },
       "clip 1: flags 0x4 hold bits the game does not read"},
      {[](content::SeqBank& bank) { bank.clips.at(2).rotations.pop_back(); },
       "clip 2: it has 1 rotations for 2 bones"},
      {[](content::SeqBank& bank) {
         if (auto& scales = bank.clips.front().scales) scales->pop_back();
       },
       "clip 0: it has 1 scales for 2 bones"},
      {[](content::SeqBank& bank) {
         bank.clips.at(1).scales = std::vector<content::SeqRef>{
             content::SeqEmpty{.hint = 0}, content::SeqEmpty{.hint = 0}};
       },
       "clip 1: it has scales, but its flags read none"},
      {[](content::SeqBank& bank) { bank.clips.front().events = 0; },
       "not an event script"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqTrack>(bank.motion.front())
             .commands.front()
             .frames = 0;
       },
       "zero frames"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqTrack>(bank.motion.front()).terminated = false;
       },
       "clip 0's root: motion element 0 has no terminator and its commands "
       "end at frame 43 of 49"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqTrack>(bank.motion.at(6)).terminated = false;
       },
       "clip 0's travel: motion element 6 has no terminator and its commands "
       "end at frame 2 of 49"},
      {[](content::SeqBank& bank) {
         auto track = std::get<content::SeqTrack>(bank.motion.at(2));
         track.terminated = false;
         bank.clips.front().rotations.at(1) =
             content::SeqOwn{.element = bank.motion.size()};
         bank.motion.push_back(std::move(track));
       },
       "clip 0's bone 1 rotation: motion element 9 has no terminator and its "
       "commands end at frame 0 of 49"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqTrack>(bank.motion.at(4)).terminated = false;
       },
       "clip 0's bone 1 scale: motion element 4 has no terminator and its "
       "commands end at frame 0 of 49"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqEvents>(bank.motion.at(5)).events.back().op = 4;
       },
       "does not end the script"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqEvents>(bank.motion.at(5)).events.front().op = 0;
       },
       "before its last event"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqEvents>(bank.motion.at(5))
             .events.back()
             .arguments = {1};
       },
       "argument bytes"},
      {[](content::SeqBank& bank) {
         std::get<content::SeqEvents>(bank.motion.at(5))
             .events.front()
             .arguments.clear();
       },
       "argument bytes"},
  };
  for (const auto& edit : edits) {
    auto bank = SampleBank();
    edit.apply(bank);
    const auto refused = content::ValidateSeqBank(bank, kSampleBones);
    CAPTURE(edit.error);
    REQUIRE_FALSE(refused.has_value());
    INFO(refused.error());
    CHECK(refused.error().contains(edit.error));
  }
  const auto too_many =
      content::ValidateSeqBank(SampleBank(), content::kSeqMaxBones + 1);
  REQUIRE_FALSE(too_many.has_value());
  CHECK(too_many.error() == "42 bones is more than the 41 a pose holds");
}

TEST_CASE("SEQ decoding names the bytes it rejects", "[content-models][seq]") {
  const Bytes good = Encoded(SampleBank());
  Bytes bytes = good;
  SECTION("flags") {
    bytes.at(kClip0 + 3) = std::byte{7};
    CheckContains(DecodeError(bytes), "byte 0xB: clip 0's flags 0x7");
  }
  SECTION("base") {
    bytes.at(kClip1 + 2) = std::byte{2};
    CheckContains(DecodeError(bytes), "clip 1's base 2 is not an own clip");
  }
  SECTION("map") {
    bytes.at(kMapAt + 1) = std::byte{9};
    CheckContains(DecodeError(bytes), "byte 0x3F: the map names clip 9 of 3");
  }
  SECTION("unread scale word") {
    bytes.at(kClip1 + 14) = std::byte{1};
    CheckContains(DecodeError(bytes), "bone 0's scale word is not zero");
  }
  SECTION("doubled key") {
    bytes.at(kMotionAt) = std::byte{0x40};
    CheckContains(DecodeError(bytes), "byte 0x42: a key's top two bits differ");
  }
  SECTION("element read two ways") {
    bytes.at(kClip0 + 8) = bytes.at(kClip0 + 4);
    bytes.at(kClip0 + 9) = bytes.at(kClip0 + 5);
    CheckContains(DecodeError(bytes),
                  "read as both an event script and a pose key");
  }
  SECTION("command form") {
    const Bytes command = Of({0x10, 0x09, 0x64});
    const auto found = std::ranges::search(bytes, command);
    REQUIRE_FALSE(found.empty());
    const auto at = static_cast<std::size_t>(found.begin() - bytes.begin());
    bytes.at(at + 1) = std::byte{0x00};
    bytes.at(at + 2) = std::byte{0x0C};
    CheckContains(DecodeError(bytes),
                  "a command is not in the form the encoder writes");
  }
}

TEST_CASE("Native events validate their named operands without source strides",
          "[content-models][seq][native-seq-validation]") {
  const std::array events{
      content::SeqEvent{.frame = 0, .op = 5, .arguments = {9, 50}},
      content::SeqEvent{.frame = 0, .op = 39, .arguments = {128, 4, 2, 3}},
      content::SeqEvent{.frame = 0, .op = 53, .arguments = {0, 8, 0, 16, 2}},
  };
  for (const auto& event : events) {
    CAPTURE(event.op);
    auto bank = SampleBank();
    auto& first =
        std::get<content::SeqEvents>(bank.motion.at(5)).events.front();
    first = event;
    CHECK(content::ValidateSeqBank(bank, kSampleBones).has_value());
    first.arguments.pop_back();
    const auto refused = content::ValidateSeqBank(bank, kSampleBones);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().contains("argument bytes"));
  }
}

TEST_CASE(
    "Native ignored events preserve bytes without imposing source strides",
    "[content-models][seq][native-seq-validation]") {
  const auto op = GENERATE(std::uint8_t{40}, std::uint8_t{41});
  const auto count = GENERATE(std::size_t{0}, std::size_t{300});
  auto bank = SampleBank();
  auto& event = std::get<content::SeqEvents>(bank.motion.at(5)).events.front();
  event.op = op;
  event.arguments.assign(count, 9);
  CHECK(content::ValidateSeqBank(bank, kSampleBones).has_value());
  const auto imported =
      content::SeqBankOf(content::SeqBankJson(bank), "native-ignored-bank");
  REQUIRE(imported.has_value());
  CHECK(*imported == bank);
  const auto legacy = content::EncodeSeqBank(bank, kSampleBones, TestLengths());
  REQUIRE_FALSE(legacy.has_value());
  CHECK(legacy.error().contains("argument bytes"));
}

// The sample bank as an actor-animation document.
content::ActorAnimationDocument SampleDocument() {
  return {.source = "OBJ/SAMPLE.SEQ",
          .source_sha256 =
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934c"
              "a495991b7852b855",
          .file = {.bones = kSampleBones, .bank = SampleBank()}};
}

// The animation fixture `name` in Native/Tests/data/animation.
content::JsonDocument Fixture(std::string_view name) {
  return JsonFixture(std::format("animation/{}", name));
}

TEST_CASE("Typed bank validation is independent of encoded motion offsets",
          "[content-models][seq][native-seq-validation]") {
  auto document = SampleDocument();
  auto& bank = document.file.bank;
  bank.motion.push_back(
      content::SeqUnread{.bytes = Bytes(70000, std::byte{1})});
  bank.motion.push_back(Vector({}, {}));
  bank.clips.front().root = content::SeqOwn{.element = bank.motion.size() - 1};
  const auto loaded = content::ActorAnimationOf(
      Reparsed(content::ActorAnimationJson(document)), "large-native-bank");
  if (!loaded) FAIL(loaded.error());
  CHECK(content::ValidateSeqBank(loaded->file.bank, loaded->file.bones)
            .has_value());
  const auto legacy = content::EncodeSeqFile(loaded->file, TestLengths());
  REQUIRE_FALSE(legacy.has_value());
  CHECK(legacy.error().contains("motion offset"));
}

TEST_CASE("The actor-animation form writes and reads the sample bank",
          "[content-models][seq]") {
  const content::ActorAnimationDocument document = SampleDocument();
  const content::JsonDocument json = content::ActorAnimationJson(document);
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("sample-bank.json"));
  const auto read =
      content::ActorAnimationOf(Reparsed(json), "sample-bank.json");
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == document);
  CHECK(Encoded(read->file.bank) == Encoded(SampleBank()));
}

TEST_CASE("The actor-animation reader names the member at fault",
          "[content-models][seq]") {
  using content::JsonDocument;
  struct Edit {
    std::string_view pointer;
    JsonDocument value;
    std::string_view error;
  };
  const std::vector<Edit> edits{
      {"/schema_version", 5, "s is vs.actor-animation version 5; this build"},
      {"/source_sha256", "ABC", "s.source_sha256 must be a lowercase SHA-256"},
      {"/bones", 42, "s.bones must be a whole number from 1 to 41"},
      {"/bank/map/1", 255,
       "s.bank.map[1] must be a whole number from 0 to "
       "254 or null"},
      {"/bank/clips/0/base", -1,
       "s.bank.clips[0].base must be a whole number "
       "from 0 to 254 or null"},
      {"/bank/clips/0/extra", 1, "s.bank.clips[0] has an unknown member"},
      {"/bank/clips/1/root", JsonDocument::parse(R"({"track": 7})"),
       "s.bank.clips[1].root.command is missing"},
      {"/bank/clips/0/rotations/0", -1,
       "s.bank.clips[0].rotations[0] must be a whole number from 0 to 65535"},
      {"/bank/clips/0/rotations/1", false,
       "s.bank.clips[0].rotations[1] must be a whole number from 0 to 65535"},
      {"/bank/clips/0/rotations/0", JsonDocument::parse(R"({"track": 7})"),
       "s.bank.clips[0].rotations[0].command is missing"},
      {"/bank/clips/2/scales/0", JsonDocument::parse(R"({"empty": -1})"),
       "s.bank.clips[2].scales[0].empty must be a whole number from 0 to "
       "65535 or null"},
      {"/bank/clips/2/scales", 1,
       "s.bank.clips[2].scales must be an array "
       "or null"},
      {"/bank/motion/0/commands/1/frames", 0,
       "s.bank.motion[0].commands[1].frames must be "
       "a whole number from 1 to 65535"},
      {"/bank/motion/1/commands/0/delta_per_frame/x", 1.5,
       "s.bank.motion[1].commands[0].delta_per_frame.x must "
       "be a whole number"},
      {"/bank/motion/1/commands", JsonDocument::parse("[1, 300, null]"),
       "s.bank.motion[1].commands[0] must be an object"},
      {"/bank/clips/0/flags", 3, "s.bank.clips[0].flags must be an array"},
      {"/bank/clips/0/flags", JsonDocument::parse(R"(["unknown"])"),
       "s.bank.clips[0].flags[0] names unknown clip flag"},
      {"/bank/clips/0/flags",
       JsonDocument::parse(R"(["scale_tracks","scale_tracks"])"),
       "s.bank.clips[0].flags[1] repeats clip flag"},
      {"/bank/motion/1/raw_scale", JsonDocument::parse("[1, 2, 3]"),
       "s.bank.motion[1] has more than one initial key"},
      {"/bank/motion/3/packed_scale/2", -16385,
       "s.bank.motion[3].packed_scale[2] must be a whole number from -16384"},
      {"/bank/motion/4/raw_scale/1", 256,
       "s.bank.motion[4].raw_scale[1] must be a whole number from 0 to 255"},
      {"/bank/motion/5/events/2", JsonDocument::parse("[5]"),
       "s.bank.motion[5].events[2] must be an object with a frame and an op"},
      {"/bank/motion/5/events/0/op", "play-sound",
       "s.bank.motion[5].events[0].op names no event op: 'play-sound'"},
      {"/bank/motion/5/events/0/op", 4,
       "s.bank.motion[5].events[0].op must be written as its name, "
       "'play-sound-pair'"},
      {"/bank/motion/5/events/0/sound", 256,
       "s.bank.motion[5].events[0].sound must be a whole number from 0 to "
       "255"},
      {"/bank/motion/5/events/0/volume", 1,
       "s.bank.motion[5].events[0] has an unknown member 'volume'"},
      {"/bank/motion/5/events/0/bytes", JsonDocument::parse("[9]"),
       "s.bank.motion[5].events[0] has both bytes and the named field "
       "'sound'"},
      {"/bank/motion/5/events/1/bytes/0", 256,
       "s.bank.motion[5].events[1].bytes[0] must be a whole number from 0 to "
       "255"},
      {"/bank/motion/5/events/0",
       JsonDocument::parse(
           R"({"frame": 1, "op": "gimmick-interaction", "command": 0})"),
       "s.bank.motion[5].events[0].command must be written as its name, "
       "'lift'"},
      {"/bank/motion/5/events/0",
       JsonDocument::parse(
           R"({"frame": 1, "op": "gimmick-interaction", "command": "carry"})"),
       "s.bank.motion[5].events[0].command names no gimmick command: "
       "'carry'"},
      {"/bank/motion/5/events/0",
       JsonDocument::parse(
           R"({"frame": 1, "op": "gimmick-interaction", "command": 256})"),
       "s.bank.motion[5].events[0].command must be 'lift', 'drop', 'push' or "
       "a whole number from 3 to 255"},
      {"/bank/motion/8/unread", "ABCD",
       "s.bank.motion[8].unread must be bytes in lowercase hexadecimal"},
      {"/bank/motion/8/unread", "abc",
       "s.bank.motion[8].unread must be bytes in lowercase hexadecimal"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.pointer);
    JsonDocument json = content::ActorAnimationJson(SampleDocument());
    json[JsonDocument::json_pointer(std::string(edit.pointer))] = edit.value;
    const auto read = content::ActorAnimationOf(json, "s");
    REQUIRE_FALSE(read.has_value());
    CheckContains(read.error(), edit.error);
  }
}

// --- Named event forms.

TEST_CASE("Animation events name their ops and the game's operand fields",
          "[content-models][seq]") {
  using content::JsonDocument;
  struct Form {
    content::SeqEvent event;
    std::string_view json;
  };
  const std::vector<Form> forms{
      {{.frame = 3, .op = 22, .arguments = {5, 4}},
       R"({"frame": 3, "op": "play-blended-animation", "animation": 5,
           "blend_frames": 4})"},
      // A vertex move packs a 9-bit vertex under a 7-bit signed delta.
      {{.frame = 1, .op = 37, .arguments = {0xFB, 0x2C}},
       R"({"frame": 1, "op": "move-vertex-y", "vertex": 300, "delta": -3})"},
      {{.frame = 1, .op = 39, .arguments = {0x81, 0x05, 0xFF, 0x80}},
       R"({"frame": 1, "op": "move-vertex", "vertex": 261, "x": -64, "y": -1,
           "z": -128})"},
      {{.frame = 9, .op = 53, .arguments = {0x12, 0x34, 0xAB, 0xCD, 7}},
       R"({"frame": 9, "op": "shadow-radius", "expand_rate": 4660,
           "shrink_rate": 43981, "frames": 7})"},
      // A gimmick command is named; the other values the game lifts on keep
      // their number.
      {{.frame = 6, .op = 28, .arguments = {0}},
       R"({"frame": 6, "op": "gimmick-interaction", "command": "lift"})"},
      {{.frame = 6, .op = 28, .arguments = {1}},
       R"({"frame": 6, "op": "gimmick-interaction", "command": "drop"})"},
      {{.frame = 6, .op = 28, .arguments = {2}},
       R"({"frame": 6, "op": "gimmick-interaction", "command": "push"})"},
      {{.frame = 6, .op = 28, .arguments = {7}},
       R"({"frame": 6, "op": "gimmick-interaction", "command": 7})"},
      // Arguments that do not fit the fields, and skipped ones, are bytes.
      {{.frame = 2, .op = 4, .arguments = {}},
       R"({"frame": 2, "op": "play-sound-pair", "bytes": []})"},
      {{.frame = 2, .op = 1, .arguments = {7}},
       R"({"frame": 2, "op": "initialize-pose", "bytes": [7]})"},
      {{.frame = 0, .op = 40, .arguments = {1, 2, 3}},
       R"({"frame": 0, "op": "ignored", "bytes": [1, 2, 3]})"},
      // An op the game does not run keeps its number.
      {{.frame = 4, .op = 3, .arguments = {}}, R"({"frame": 4, "op": 3})"},
      {{.frame = 4, .op = 200, .arguments = {6}},
       R"({"frame": 4, "op": 200, "bytes": [6]})"},
  };
  for (const Form& form : forms) {
    CAPTURE(form.json);
    const JsonDocument expected = JsonDocument::parse(form.json);
    CHECK(content::SeqEventJson(form.event) == expected);
    const auto read = content::SeqEventOf(expected, "e");
    INFO(ErrorOf(read));
    REQUIRE(read.has_value());
    CHECK(*read == form.event);
  }
}

TEST_CASE("Every named event op reads back the bytes it writes",
          "[content-models][seq]") {
  constexpr std::uint8_t kPattern = 0xF0;
  constexpr std::size_t kSkippedBytes = 2;
  for (const content::SeqEventForm& form : content::SeqEventForms()) {
    CAPTURE(form.name);
    CHECK(content::FindSeqEventForm(form.name) == &form);
    content::SeqEvent event{.frame = 510, .op = form.op, .arguments = {}};
    const std::size_t size =
        form.skipped ? kSkippedBytes : content::SeqEventFieldBytes(form);
    for (std::size_t at = 0; at < size; ++at) {
      event.arguments.push_back(static_cast<std::uint8_t>(kPattern + at));
    }
    const content::JsonDocument json = content::SeqEventJson(event);
    CHECK(json.contains("bytes") == form.skipped);
    const auto read = content::SeqEventOf(json, "e");
    INFO(ErrorOf(read));
    REQUIRE(read.has_value());
    CHECK(*read == event);
  }
}

content::JsonDocument LegacyBankJson(const content::SeqBank& bank) {
  auto json = content::SeqBankJson(bank);
  for (std::size_t index = 0; index < bank.clips.size(); ++index) {
    json["clips"][index]["flags"] = bank.clips[index].flags;
  }
  for (std::size_t index = 0; index < bank.motion.size(); ++index) {
    const auto* track = std::get_if<content::SeqTrack>(&bank.motion[index]);
    if (track == nullptr) continue;
    auto commands = content::JsonDocument::array();
    for (const auto& command : track->commands) {
      commands.push_back(command.frames);
      for (const auto& axis : command.axes) {
        commands.push_back(axis ? content::JsonDocument(*axis)
                                : content::JsonDocument(nullptr));
      }
    }
    json["motion"][index]["commands"] = std::move(commands);
  }
  return json;
}

content::JsonDocument PreviousSampleJson() {
  auto json = content::ActorAnimationJson(SampleDocument());
  json["schema_version"] = 2;
  json["bank"] = LegacyBankJson(SampleBank());
  return json;
}

// The sample document as the previous converters wrote it: version 1, each
// event a [frame, op, arguments...] array.
content::JsonDocument LegacySampleJson() {
  content::JsonDocument json = PreviousSampleJson();
  json["schema_version"] = 1;
  const auto motion = SampleMotion();
  const auto& script = std::get<content::SeqEvents>(motion.at(5));
  content::JsonDocument events = content::JsonDocument::array();
  for (const content::SeqEvent& event : script.events) {
    content::JsonDocument entry = content::JsonDocument::array();
    entry.push_back(event.frame);
    entry.push_back(event.op);
    for (const std::uint8_t argument : event.arguments) {
      entry.push_back(argument);
    }
    events.push_back(std::move(entry));
  }
  json["bank"]["motion"][5]["events"] = std::move(events);
  return json;
}

constexpr std::string_view kLegacySampleFile = "models/characters/SAMPLE.json";

void WriteAnimationSample(const fs::path& root, content::JsonDocument legacy,
                          std::uint32_t version) {
  legacy["display_name"] = "An author's label";
  fs::create_directories(root / "models" / "characters");
  {
    std::ofstream output(root / fs::path(kLegacySampleFile), std::ios::binary);
    output << content::FormatJsonText(legacy) << '\n';
    REQUIRE(output.good());
  }
  content::ConversionManifest manifest;
  manifest.converters = {
      {std::string(content::kSeqAnimationConverterName), version}};
  manifest.outputs = {
      {.id = "sequence.sample",
       .source = "OBJ/SAMPLE.SEQ",
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(content::kSeqAnimationConverterName),
       .files = {std::string(kLegacySampleFile)},
       .dependencies = {},
       .note = {},
       .alias_of = {}}};
  REQUIRE(VS::Extract::WriteConversionManifest(root, manifest));
}

void CopyAnimationSample(const fs::path& root, std::string_view file) {
  fs::copy_file(root / kLegacySampleFile, root / file);
  auto manifest =
      VS::test_support::Required(content::LoadConversionManifest(root));
  if (!manifest) {
    FAIL("The fixture conversion manifest is missing");
    return;
  }
  manifest->outputs[0].files.emplace_back(file);
  REQUIRE(VS::Extract::WriteConversionManifest(root, *manifest));
}

void SetLegacySampleFrames(const fs::path& root, std::string_view file,
                           std::uint16_t frames) {
  static_cast<void>(VS::test_support::Required(VS::Extract::EditJsonOutput(
      root, std::string(file),
      [frames](
          content::JsonDocument& json) -> std::expected<bool, std::string> {
        json["bank"]["motion"][0]["commands"][0] = frames;
        return true;
      })));
}

// The SEQ animation converter version `root`'s manifest records.
std::optional<std::uint32_t> RecordedSeqVersion(const fs::path& root) {
  const auto loaded = content::LoadConversionManifest(root);
  if (!loaded || !*loaded) return std::nullopt;
  const auto& converters = (**loaded).converters;
  const auto found = converters.find(content::kSeqAnimationConverterName);
  if (found == converters.end()) return std::nullopt;
  return found->second;
}

TEST_CASE("Authoring names existing event scripts in place",
          "[content-models][seq]") {
  const VS::test_support::ModelRoot root({});
  WriteAnimationSample(root.Root(), LegacySampleJson(), 1);

  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(report.documents == 2);
  CHECK(report.events == 3);
  CHECK(report.written == 4);
  const auto upgraded = content::ParseJsonText(
      ReadModel(root.Root() / fs::path(kLegacySampleFile)), kLegacySampleFile);
  REQUIRE(upgraded.has_value());
  content::JsonDocument expected =
      content::ActorAnimationJson(SampleDocument());
  expected["display_name"] = "An author's label";
  CHECK(*upgraded == expected);
  // Model ids name the banks in model authoring, after this step.
  CHECK(RecordedSeqVersion(root.Root()) ==
        VS::Extract::kLegacySeqAnimationVersion);
  const auto again = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(again.written == 0);
}

TEST_CASE("Named motion upgrades retain authored deltas and flag policies",
          "[content-models][seq][motion-authoring]") {
  const VS::test_support::ModelRoot root({});
  auto previous = PreviousSampleJson();
  previous["bank"]["motion"][0]["commands"][1] = -9;
  WriteAnimationSample(root.Root(), previous, 2);
  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(report.documents == 1);
  CHECK(report.written == 2);
  auto expected = SampleDocument();
  std::get<content::SeqTrack>(expected.file.bank.motion[0])
      .commands[0]
      .axes[0] = -9;
  const auto json = VS::test_support::Required(content::ParseJsonText(
      ReadModel(root.Root() / kLegacySampleFile), kLegacySampleFile));
  CHECK(json["display_name"] == "An author's label");
  const auto read =
      VS::test_support::Required(content::ActorAnimationOf(json, "upgraded"));
  CHECK(read == expected);
  CHECK(Encoded(read.file.bank) == Encoded(expected.file.bank));
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeAnimationAuthoring(root.Root()))
            .written == 0);
}

TEST_CASE("Named clip flags refuse unsupported bits rather than dropping them",
          "[content-models][seq][motion-authoring]") {
  CHECK_THROWS_AS(content::SeqClipFlagsJson(4), std::invalid_argument);
}

TEST_CASE("Malformed motion authoring never publishes an upgrade",
          "[content-models][seq][motion-authoring]") {
  const VS::test_support::ModelRoot root({});
  auto previous = PreviousSampleJson();
  SECTION("unknown flag bits") { previous["bank"]["clips"][0]["flags"] = 4; }
  SECTION("truncated command") {
    previous["bank"]["motion"][0]["commands"] =
        content::JsonDocument::parse("[2,1,null]");
  }
  SECTION("invalid axis") {
    previous["bank"]["motion"][0]["commands"][1] = 32768;
  }
  SECTION("missing map") { previous["bank"].erase("map"); }
  SECTION("empty bank") { previous["bank"] = content::JsonDocument::object(); }
  SECTION("missing bank") { previous.erase("bank"); }
  WriteAnimationSample(root.Root(), previous, 2);
  const auto path = root.Root() / kLegacySampleFile;
  const auto before = ReadModel(path);
  const auto manifest = ReadModel(root.Root() / "manifest.json");
  const auto upgraded = VS::Extract::UpgradeAnimationAuthoring(root.Root());
  CHECK_FALSE(upgraded.has_value());
  CHECK(ReadModel(path) == before);
  CHECK(ReadModel(root.Root() / "manifest.json") == manifest);
}

TEST_CASE(
    "Motion authoring resumes mixed files without rewriting completed ones",
    "[content-models][seq][motion-authoring]") {
  const VS::test_support::ModelRoot root({});
  WriteAnimationSample(root.Root(), PreviousSampleJson(), 2);
  constexpr std::string_view kSecond = "models/characters/Z-SAMPLE.json";
  CopyAnimationSample(root.Root(), kSecond);
  SetLegacySampleFrames(root.Root(), kSecond, 0);
  CHECK_FALSE(VS::Extract::UpgradeAnimationAuthoring(root.Root()).has_value());
  CHECK(RecordedSeqVersion(root.Root()) == 2);
  const auto first = ReadModel(root.Root() / kLegacySampleFile);
  const auto current = VS::test_support::Required(
      content::ParseJsonText(first, kLegacySampleFile));
  CHECK(VS::test_support::Required(
            content::ActorAnimationOf(current, "first")) == SampleDocument());
  SetLegacySampleFrames(root.Root(), kSecond, 3);
  const auto resumed = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(resumed.documents == 1);
  CHECK(resumed.written == 2);
  CHECK(ReadModel(root.Root() / kLegacySampleFile) == first);
  // Model ids name the banks in model authoring, after this step.
  CHECK(RecordedSeqVersion(root.Root()) ==
        VS::Extract::kLegacySeqAnimationVersion);
}

// The sample with gimmick events that lift, push and lift by a number no name
// covers.
content::ActorAnimationDocument GimmickSampleDocument() {
  content::ActorAnimationDocument document = SampleDocument();
  auto& script = std::get<content::SeqEvents>(document.file.bank.motion.at(5));
  const std::vector<content::SeqEvent> gimmicks{
      {.frame = 1, .op = 28, .arguments = {0}},
      {.frame = 2, .op = 28, .arguments = {2}},
      {.frame = 3, .op = 28, .arguments = {7}}};
  script.events.insert(std::next(script.events.begin()), gimmicks.begin(),
                       gimmicks.end());
  return document;
}

TEST_CASE("Authoring names the gimmick commands older banks number",
          "[content-models][seq][motion-authoring]") {
  const VS::test_support::ModelRoot root({});
  const content::ActorAnimationDocument document = GimmickSampleDocument();
  content::JsonDocument numbered = content::ActorAnimationJson(document);
  numbered["schema_version"] = content::kActorAnimationSchemaVersion - 1;
  auto& events = numbered["bank"]["motion"][5]["events"];
  events[1]["command"] = 0;
  events[2]["command"] = 2;
  WriteAnimationSample(root.Root(), numbered,
                       VS::Extract::kSemanticSeqAnimationVersion);

  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeGimmickAuthoring(root.Root()));
  CHECK(report.documents == 1);
  CHECK(report.written == 2);
  // The current form writes lift, push and 7.
  content::JsonDocument expected = content::ActorAnimationJson(document);
  expected["display_name"] = "An author's label";
  CHECK(VS::test_support::Required(content::ParseJsonText(
            ReadModel(root.Root() / kLegacySampleFile), kLegacySampleFile)) ==
        expected);
  CHECK(RecordedSeqVersion(root.Root()) ==
        content::kSeqAnimationConverterVersion);
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeGimmickAuthoring(root.Root()))
            .written == 0);
}

void CountRef(const content::SeqRef& ref, Tallies& tallies) {
  if (std::holds_alternative<content::SeqEmpty>(ref)) {
    ++tallies["empty refs"];
  } else if (const auto* entry = std::get_if<content::SeqEntry>(&ref);
             entry != nullptr && entry->command != 0) {
    ++tallies["mid-track refs"];
  }
}

void Count(const content::SeqBank& bank, Tallies& tallies) {
  constexpr std::array<std::string_view, 3> kElements{"tracks", "scripts",
                                                      "unread"};
  for (const content::SeqClip& clip : bank.clips) {
    ++tallies[clip.base ? "inherited clips" : "own clips"];
    CountRef(clip.root, tallies);
    for (const content::SeqRef& ref : clip.rotations) CountRef(ref, tallies);
    for (const content::SeqRef& ref :
         clip.scales.value_or(std::vector<content::SeqRef>{})) {
      CountRef(ref, tallies);
    }
  }
  for (const content::SeqElement& element : bank.motion) {
    ++tallies[std::string(kElements.at(element.index()))];
    if (const auto* script = std::get_if<content::SeqEvents>(&element)) {
      for (const content::SeqEvent& event : script->events) {
        ++tallies["events"];
        if (content::SeqEventJson(event).contains(
                content::kSeqEventBytesMember)) {
          ++tallies[std::format("op {} as bytes", event.op)];
        }
      }
      continue;
    }
    const auto* track = std::get_if<content::SeqTrack>(&element);
    if (track == nullptr) continue;
    tallies["commands"] += track->commands.size();
    if (!track->terminated) ++tallies["unterminated"];
  }
}

std::string Describe(const Tallies& tallies) {
  std::string text;
  for (const auto& [name, count] : tallies) {
    text += std::format("{}: {}\n", name, count);
  }
  return text;
}

// Checks `bank` reads back unchanged from its actor-animation JSON text.
void CheckJsonRebuilds(const content::SeqBank& bank) {
  const auto read =
      content::SeqBankOf(Reparsed(content::SeqBankJson(bank)), "bank");
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == bank);
}

// Decodes `bytes` as a bank and checks it rebuilds them; false on failure.
bool CheckBankRebuilds(std::span<const std::byte> bytes, std::size_t bones,
                       const Lengths& lengths, Tallies& tallies) {
  const auto decoded = content::DecodeSeqBank(bytes, bones, lengths);
  if (!decoded) {
    FAIL_CHECK(decoded.error());
    return false;
  }
  const auto rebuilt = content::EncodeSeqBank(*decoded, bones, lengths);
  INFO(ErrorOf(rebuilt));
  REQUIRE(rebuilt.has_value());
  CHECK(std::ranges::equal(*rebuilt, bytes));
  CheckJsonRebuilds(*decoded);
  Count(*decoded, tallies);
  return true;
}

TEST_CASE("Extracted SEQ files decode and rebuild their exact bytes",
          "[content-models][seq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  Tallies tallies;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() != ".SEQ") continue;
    CAPTURE(entry.path().filename().string());
    const Bytes bytes = ReadModel(entry.path());
    const auto decoded = content::DecodeSeqFile(bytes, lengths);
    if (!decoded) {
      FAIL_CHECK(decoded.error());
      continue;
    }
    const auto rebuilt = content::EncodeSeqFile(*decoded, lengths);
    INFO(ErrorOf(rebuilt));
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == bytes);
    CheckJsonRebuilds(decoded->bank);
    Count(decoded->bank, tallies);
    ++tallies["files"];
  }
  // Tracks often run on into the next one; the game stops at the clip's
  // length, so most need no terminator.
  const Tallies expected{{"commands", 2416326},     {"empty refs", 6391},
                         {"events", 29702},         {"files", 700},
                         {"inherited clips", 1935}, {"mid-track refs", 26566},
                         {"own clips", 12556},      {"scripts", 9297},
                         {"tracks", 262258},        {"unterminated", 148454}};
  INFO(Describe(tallies));
  CHECK(tallies == expected);
}

TEST_CASE("Banks embedded in extracted SHP files rebuild their exact bytes",
          "[content-models][seq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  Tallies tallies;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() != ".SHP") continue;
    CAPTURE(entry.path().filename().string());
    const Bytes bytes = ReadModel(entry.path());
    const auto source = content::PeekShpTexture(bytes);
    REQUIRE(source.has_value());
    std::optional<bool> lender;
    if (source->lender) {
      lender = VS::test_support::LenderColored(*models, *source->lender);
    }
    const auto shp = content::DecodeShp(bytes, lender);
    INFO(ErrorOf(shp));
    REQUIRE(shp.has_value());
    if (CheckBankRebuilds(shp->sequence, shp->bones.size(), lengths, tallies)) {
      ++tallies["files"];
    }
  }
  // The embedded banks hold only each bone's initial key.
  const Tallies expected{{"commands", 0},    {"events", 292},  {"files", 202},
                         {"own clips", 202}, {"scripts", 140}, {"tracks", 4791},
                         {"unread", 115}};
  INFO(Describe(tallies));
  CHECK(tallies == expected);
}

TEST_CASE("Extracted SEQ banks load from their owners' glTF as exact bytes",
          "[content-models][seq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  constexpr std::size_t kExtractedBanks = 700;
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kSeqExtension, content::LoadConvertedSequence,
            lengths) == kExtractedBanks);
}

TEST_CASE("Named event fields fill the game's event strides",
          "[content-models][seq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  for (const content::SeqEventForm& form : content::SeqEventForms()) {
    if (form.op == 0 || form.skipped) continue;
    CAPTURE(form.name);
    // Each stride counts the op byte.
    CHECK(lengths.at(form.op) == 1 + content::SeqEventFieldBytes(form));
  }
}

// --- ESQ shared animation sets.

// The sample set: the sample bank for a model kind, then for a model number
// with a texture row.
constexpr std::uint16_t kSetKind = 129;
constexpr std::uint16_t kSetModel = 58;
constexpr std::uint8_t kSetRow = 64;
// The count word, then three tables of a word per entry.
constexpr std::size_t kSetHeaderWords = 7;
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kSetBodyAt = kSetHeaderWords * kWordBytes;
constexpr std::uint32_t kGameNoRow = 0xFF;

content::SeqFile SampleAnimation() {
  return {.bones = kSampleBones, .bank = SampleBank()};
}

content::EsqFile SampleSet() {
  return {.entries = {{.selector = kSetKind,
                       .texture_row = std::nullopt,
                       .animation = SampleAnimation()},
                      {.selector = kSetModel,
                       .texture_row = kSetRow,
                       .animation = SampleAnimation()}}};
}

Bytes EncodedSet(const content::EsqFile& set) {
  const auto bytes = content::EncodeEsqFile(set, TestLengths());
  INFO(ErrorOf(bytes));
  REQUIRE(bytes.has_value());
  return *bytes;
}

std::uint32_t WordAt(std::span<const std::byte> bytes, std::size_t at) {
  std::uint32_t word = 0;
  for (std::size_t byte = kWordBytes; byte-- > 0;) {
    word = (word << 8U) | std::to_integer<std::uint32_t>(bytes[at + byte]);
  }
  return word;
}

// `bytes` hold the sample set's tables, then `seq` twice, each padded with
// zeros to a word.
void CheckSetLayout(std::span<const std::byte> bytes,
                    std::span<const std::byte> seq) {
  const std::size_t padded =
      (seq.size() + kWordBytes - 1) / kWordBytes * kWordBytes;
  REQUIRE(padded > seq.size());
  std::vector<std::uint32_t> header;
  for (std::size_t word = 0; word < kSetHeaderWords; ++word) {
    header.push_back(WordAt(bytes, word * kWordBytes));
  }
  const std::vector<std::uint32_t> expected{2,
                                            kSetKind,
                                            kSetModel,
                                            kGameNoRow,
                                            kSetRow,
                                            0,
                                            static_cast<std::uint32_t>(padded)};
  CHECK(header == expected);
  REQUIRE(bytes.size() == kSetBodyAt + (2 * padded));
  CHECK(std::ranges::equal(bytes.subspan(kSetBodyAt, seq.size()), seq));
  CHECK(std::ranges::all_of(
      bytes.subspan(kSetBodyAt + seq.size(), padded - seq.size()),
      [](std::byte pad) { return pad == std::byte{0}; }));
}

// The sample set as it decodes: each entry's padding joins the unread bytes
// that end its bank.
content::EsqFile DecodedSampleSet(std::size_t padding) {
  content::EsqFile set = SampleSet();
  for (content::EsqEntry& entry : set.entries) {
    auto& unread =
        std::get<content::SeqUnread>(entry.animation.bank.motion.back());
    unread.bytes.resize(unread.bytes.size() + padding);
  }
  return set;
}

TEST_CASE("ESQ files hold their tables, then each entry padded to a word",
          "[content-models][esq]") {
  const auto seq = content::EncodeSeqFile(SampleAnimation(), TestLengths());
  INFO(ErrorOf(seq));
  REQUIRE(seq.has_value());
  const Bytes bytes = EncodedSet(SampleSet());
  CheckSetLayout(bytes, *seq);
  const auto decoded = content::DecodeEsqFile(bytes, TestLengths());
  INFO(ErrorOf(decoded));
  REQUIRE(decoded.has_value());
  const std::size_t padding =
      (kWordBytes - seq->size() % kWordBytes) % kWordBytes;
  CHECK(*decoded == DecodedSampleSet(padding));
  CHECK(EncodedSet(*decoded) == bytes);
  CHECK(EncodedSet({}) == Bytes(kWordBytes));
}

TEST_CASE("ESQ decoding names the bytes it rejects", "[content-models][esq]") {
  struct Damage {
    std::string_view name;
    std::function<void(Bytes&)> apply;
    std::string_view error;
  };
  constexpr std::size_t kSecondOffsetAt = 25;
  constexpr std::size_t kFirstSizeAt = kSetBodyAt + 6;
  const std::vector<Damage> damages{
      {"short", [](Bytes& bytes) { bytes.resize(2); },
       "byte 0x0: the file is shorter than its 4-byte count"},
      {"count", [](Bytes& bytes) { bytes.at(0) = std::byte{16}; },
       "byte 0x0: the count 16 is not 0 to 15"},
      {"header", [](Bytes& bytes) { bytes.resize(20); },
       "the 2-entry header needs 28 bytes, but the file has 20"},
      {"selector pad", [](Bytes& bytes) { bytes.at(6) = std::byte{1}; },
       "byte 0x6: the halfword after entry 0's selector is not zero"},
      {"end selector",
       [](Bytes& bytes) {
         bytes.at(4) = std::byte{0xFF};
         bytes.at(5) = std::byte{0xFF};
       },
       "byte 0x4: entry 0's selector is 0xFFFF, which ends the game's list"},
      {"row pad", [](Bytes& bytes) { bytes.at(14) = std::byte{1}; },
       "byte 0xE: the halfword after entry 0's texture row is not zero"},
      {"wide row", [](Bytes& bytes) { bytes.at(17) = std::byte{1}; },
       "byte 0x10: entry 1's texture row 320 is more than a byte"},
      {"offset",
       [](Bytes& bytes) { bytes.at(kSecondOffsetAt) ^= std::byte{1}; },
       "byte 0x18: entry 1 starts at byte 0x"},
      {"size", [](Bytes& bytes) { bytes.at(kFirstSizeAt) = std::byte{1}; },
       "byte 0x20: entry 0's size field says"},
      {"cut entry",
       [](Bytes& bytes) { bytes.resize((bytes.size() + kSetBodyAt) / 2 + 4); },
       "entry 1 is cut off in its 8-byte header"},
      {"entry", [](Bytes& bytes) { bytes.at(kSetBodyAt + 1) = std::byte{1}; },
       "entry 0 (selector 129) at byte 0x1C: byte 0x1: the byte after the "
       "map length"},
      {"trailing", [](Bytes& bytes) { bytes.resize(bytes.size() + 4); },
       "4 bytes follow the last entry"},
  };
  const Bytes good = EncodedSet(SampleSet());
  for (const Damage& damage : damages) {
    CAPTURE(damage.name);
    Bytes bytes = good;
    damage.apply(bytes);
    CheckContains(ErrorOf(content::DecodeEsqFile(bytes, TestLengths())),
                  damage.error);
  }
}

std::string SetEncodeError(const content::EsqFile& set) {
  const auto bytes = content::EncodeEsqFile(set, TestLengths());
  REQUIRE_FALSE(bytes.has_value());
  return bytes.error();
}

TEST_CASE("ESQ encoding refuses what the game cannot read",
          "[content-models][esq]") {
  content::EsqFile set = SampleSet();
  SECTION("entries") {
    const content::EsqEntry first = set.entries.front();
    set.entries.resize(content::kEsqMaxEntries + 1, first);
    CheckContains(SetEncodeError(set), "16 entries are more than 15");
  }
  SECTION("selector") {
    set.entries.front().selector =
        static_cast<std::uint16_t>(content::kEsqMaxSelector + 1);
    CheckContains(SetEncodeError(set),
                  "entry 0's selector 0xFFFF ends the game's list");
  }
  SECTION("texture row") {
    set.entries.back().texture_row =
        static_cast<std::uint8_t>(content::kEsqMaxTextureRow + 1);
    CheckContains(SetEncodeError(set),
                  "entry 1's texture row 255 is the game's 'no row'");
  }
  SECTION("animation") {
    set.entries.back().animation.bones =
        static_cast<std::uint16_t>(content::kSeqMaxBones + 1);
    CheckContains(SetEncodeError(set),
                  "entry 1 (selector 58): 42 bones is more than the 41");
  }
}

content::AnimationSetDocument SampleSetDocument() {
  // The kind table sends model 0 to the kind-129 entry.
  return {.source = "OBJ/SAMPLE.ESQ",
          .source_sha256 = SampleDocument().source_sha256,
          .entries = {
              {.source_selector = kSetKind,
               .source_texture_row = std::nullopt,
               .actor_models = {{.model_id = "model.character.untitled-000",
                                 .legacy_model_id = 0}},
               .skeleton = {std::nullopt, 0},
               .animation = SampleAnimation()},
              {.source_selector = kSetModel,
               .source_texture_row = kSetRow,
               .actor_models = {{.model_id = "model.character.untitled-058",
                                 .legacy_model_id = kSetModel,
                                 .texture_region =
                                     content::AnimationSetTextureBinding{
                                         .model_id =
                                             "model.character.untitled-058"}}},
               .skeleton = {std::nullopt, 0},
               .animation = SampleAnimation()}}};
}

// Gives the sample set's textured entry `region`.
void SetSampleRegion(content::AnimationSetDocument& document,
                     content::AnimationSetTextureBinding region) {
  document.entries[1].actor_models[0].texture_region = std::move(region);
}

// `document` as an older version writes it: before version 7 an entry has a
// selector and the texture region of the model it names; before version 6,
// no skeleton; before version 5, a texture row and no texture region.
content::JsonDocument LegacySetJson(
    const content::AnimationSetDocument& document, std::uint32_t version) {
  auto json = content::AnimationSetJson(document);
  json["schema_version"] = version;
  for (auto& entry : json["entries"]) {
    auto texture = content::JsonDocument(nullptr);
    for (const auto& model : entry["actor_models"]) {
      if (model["legacy_model_id"] == entry["source_selector"]) {
        texture = model["texture_region"];
      }
    }
    auto legacy = content::JsonDocument::object();
    for (auto member = entry.begin(); member != entry.end(); ++member) {
      const std::string& key = member.key();
      if (key == "actor_models" || (key == "skeleton" && version < 6)) {
        continue;
      }
      if (key == "source_selector") {
        legacy["selector"] = member.value();
      } else if (key == "source_texture_row" && version < 5) {
        legacy["texture_row"] = member.value();
      } else {
        legacy[key] = member.value();
      }
      if (key == "source_texture_row" && version >= 5) {
        legacy["texture_region"] = texture;
      }
    }
    entry = std::move(legacy);
  }
  return json;
}

constexpr std::string_view kAliasSetFile = "models/animation-sets/SAMPLE.json";
// Where the set moves once it is named: no room loads it, and its stem is no
// set number.
constexpr std::string_view kNamedSetFile =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "models/animation-sets/untitled-sample.json";

VS::Extract::SourceFile AliasSetSource() {
  auto set = SampleSet();
  set.entries.front().animation.bank.map[1] =
      content::SeqUnavailable{.source_clip = 3};
  return {.path = "OBJ/SAMPLE.ESQ", .bytes = EncodedSet(set)};
}

VS::Extract::SourceFile SetEventProgram() {
  Bytes bytes(content::kSeqEventLengthsAt + content::kSeqEventLengthCount);
  constexpr std::size_t kKindTableAt = 0x80160;
  bytes[kKindTableAt] = std::byte{kSetKind};
  const auto lengths = TestLengths();
  for (std::size_t index = 0; index < lengths.size(); ++index) {
    bytes[content::kSeqEventLengthsAt + index] = std::byte{lengths[index]};
  }
  return {.path = "BATTLE/BATTLE.PRG", .bytes = std::move(bytes)};
}

VS::Extract::SourceFile SetSkeletonSource(std::string path) {
  content::ShpFile model;
  model.bones = {{.parent = 47}, {.parent = 0}};
  model.lender = kSetModel;
  return {.path = std::move(path),
          .bytes = VS::test_support::Required(content::EncodeShp(model))};
}

content::JsonDocument PreviousAliasSet(const VS::Extract::SourceFile& source) {
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  auto json = LegacySetJson(document, 2);
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    json["entries"][index]["bank"] =
        LegacyBankJson(document.entries[index].animation.bank);
  }
  json["entries"][0]["bank"]["map"][1] = 3;
  json["display_name"] = "Authored set";
  json["entries"][0]["bank"]["clips"][0]["length"] = 19;
  return json;
}

void WritePreviousAliasSet(
    const fs::path& root, const content::JsonDocument& json,
    std::uint32_t converter_version = 2,
    std::string_view model_id = "model.character.untitled-058") {
  const auto text = content::FormatJsonText(json);
  const std::array outputs{VS::Extract::OutputBytes{
      .name = kAliasSetFile, .bytes = std::as_bytes(std::span(text))}};
  REQUIRE(VS::Extract::WriteOutputFiles(root, outputs));
  content::ConversionManifest manifest;
  manifest.converters = {
      {std::string(content::kEsqAnimationSetConverterName), converter_version},
      {std::string(content::kShpModelConverterName),
       content::kShpModelConverterVersion}};
  manifest.outputs = {
      {.id = "animation-set.sample",
       .source = "OBJ/SAMPLE.ESQ",
       .source_sha256 = json["source_sha256"].get<std::string>(),
       .converter = std::string(content::kEsqAnimationSetConverterName),
       .files = {std::string(kAliasSetFile)},
       .dependencies = {{.source = "BATTLE/BATTLE.PRG",
                         .source_sha256 =
                             VS::Extract::HashOf(SetEventProgram())},
                        {.source = "OBJ/00.SHP",
                         .source_sha256 = VS::Extract::HashOf(
                             SetSkeletonSource("OBJ/00.SHP"))},
                        {.source = "OBJ/3A.SHP",
                         .source_sha256 = VS::Extract::HashOf(
                             SetSkeletonSource("OBJ/3A.SHP"))}},
       .note = {},
       .alias_of = {}}};
  if (!model_id.empty()) {
    manifest.outputs.push_back(
        {.id = std::string(model_id),
         .source = "OBJ/3A.SHP",
         .source_sha256 = VS::Extract::HashOf(SetSkeletonSource("OBJ/3A.SHP")),
         .converter = std::string(content::kShpModelConverterName),
         .files = {"models/characters/3A/model.json"},
         .dependencies = {},
         .note = {},
         .alias_of = {}});
  }
  const auto written = VS::Extract::WriteConversionManifest(root, manifest);
  INFO(ErrorOf(written));
  REQUIRE(written);
}

// The upgraded manifest names the sample set after no room and keeps its
// disc-file id as an alias.
void CheckNamedSampleManifest(const fs::path& root) {
  const auto loaded = content::LoadConversionManifest(root);
  if (!loaded || !*loaded) {
    FAIL("no manifest.json");
    return;
  }
  const content::ConversionManifest& manifest = **loaded;
  const content::ConversionOutput* const named =
      manifest.Find("animation-set.untitled-sample");
  if (named == nullptr) FAIL("the set is not named");
  CHECK(named->files == std::vector<std::string>{std::string(kNamedSetFile)});
  const content::ConversionOutput* const alias =
      manifest.Find("animation-set.obj.sample");
  if (alias == nullptr) FAIL("the set has no alias");
  CHECK(alias->alias_of == named->id);
  CHECK(manifest.Find("animation-set.sample") == nullptr);
  CHECK(manifest.converters.at(
            std::string(content::kEsqAnimationSetConverterName)) ==
        content::kEsqAnimationSetConverterVersion);
}

TEST_CASE(
    "Shared-set authoring upgrades only proven aliases and preserves edits",
    "[content-models][esq][seq]") {
  const auto source = AliasSetSource();
  const VS::test_support::ModelRoot root({source, SetEventProgram(),
                                          SetSkeletonSource("OBJ/00.SHP"),
                                          SetSkeletonSource("OBJ/3A.SHP")});
  WritePreviousAliasSet(root.Root(), PreviousAliasSet(source));
  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(report.documents == 4);
  CHECK(report.events == 0);
  CHECK(report.written == 10);
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  document.entries[0].animation.bank.map[1] =
      content::SeqUnavailable{.source_clip = 3};
  document.entries[0].animation.bank.clips[0].length = 19;
  auto expected = content::AnimationSetJson(document);
  expected["display_name"] = "Authored set";
  const auto path = root.Root() / kNamedSetFile;
  const auto upgraded = VS::test_support::Required(
      content::ParseJsonText(ReadModel(path), kNamedSetFile));
  CHECK(upgraded == expected);
  CHECK_FALSE(fs::exists(root.Root() / kAliasSetFile));
  CheckNamedSampleManifest(root.Root());
  const auto first = ReadModel(path);
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeAnimationAuthoring(root.Root()))
            .written == 0);
  CHECK(ReadModel(path) == first);
}

// A version-7 root: the sample set under its old id with an authored label,
// and a request table naming it and another set.
struct NamingRoot {
  VS::Extract::SourceFile source = AliasSetSource();
  VS::test_support::ModelRoot root{{source, SetEventProgram(),
                                    SetSkeletonSource("OBJ/00.SHP"),
                                    SetSkeletonSource("OBJ/3A.SHP")}};

  NamingRoot() {
    auto document = SampleSetDocument();
    document.source_sha256 = VS::Extract::HashOf(source);
    auto json = content::AnimationSetJson(document);
    json["display_name"] = "Authored set";
    WritePreviousAliasSet(root.Root(), json, 7);
    WriteRequests("animation-set.sample");
  }
  void WriteRequests(std::string_view set) const {
    const std::string text = RequestTable(set);
    const std::array files{
        VS::Extract::OutputBytes{.name = content::kAnimationSetRequestsPath,
                                 .bytes = std::as_bytes(std::span(text))}};
    REQUIRE(VS::Extract::WriteOutputFiles(root.Root(), files));
  }
  static std::string RequestTable(std::string_view set) {
    return std::format(
        "legacy_request,animation_set,effect_texture\n1,{},\n"
        "2,animation-set.other,actor-texture.other\n",
        set);
  }
  [[nodiscard]] Bytes Requests() const {
    return ReadModel(root.Root() /
                     fs::path(content::kAnimationSetRequestsPath));
  }
};

Bytes TextBytes(std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

TEST_CASE("Shared-set naming moves files, keeps aliases and resumes",
          "[content-models][esq][animation-set-naming]") {
  const NamingRoot named;
  const fs::path& root = named.root.Root();
  const Bytes authored = ReadModel(root / kAliasSetFile);
  const bool interrupted = GENERATE(false, true);
  if (interrupted) {
    // A run that moved the file but published nothing else.
    fs::rename(root / kAliasSetFile, root / kNamedSetFile);
  }
  const auto report =
      VS::test_support::Required(VS::Extract::UpgradeAnimationAuthoring(root));
  CHECK(report.documents == 0);
  CHECK(report.written == 3);  // the set, the request table, the manifest
  CHECK(ReadModel(root / kNamedSetFile) == authored);
  CHECK_FALSE(fs::exists(root / kAliasSetFile));
  CHECK(named.Requests() ==
        TextBytes(NamingRoot::RequestTable("animation-set.untitled-sample")));
  const auto manifest = ReadModel(root / "manifest.json");
  CHECK(VS::test_support::Required(VS::Extract::UpgradeAnimationAuthoring(root))
            .written == 0);
  CHECK(ReadModel(root / "manifest.json") == manifest);
}

TEST_CASE("Shared-set naming renames request rows that keep an alias",
          "[content-models][esq][animation-set-naming]") {
  const NamingRoot named;
  const fs::path& root = named.root.Root();
  REQUIRE(VS::Extract::UpgradeAnimationAuthoring(root));
  const auto manifest = ReadModel(root / "manifest.json");
  named.WriteRequests("animation-set.obj.sample");
  CHECK(VS::test_support::Required(VS::Extract::UpgradeAnimationAuthoring(root))
            .written == 1);
  CHECK(named.Requests() ==
        TextBytes(NamingRoot::RequestTable("animation-set.untitled-sample")));
  CHECK(ReadModel(root / "manifest.json") == manifest);
}

TEST_CASE("Shared-set naming refuses to move over another file",
          "[content-models][esq][animation-set-naming]") {
  const NamingRoot named;
  const fs::path& root = named.root.Root();
  const std::string other = "{}\n";
  const std::array files{VS::Extract::OutputBytes{
      .name = kNamedSetFile, .bytes = std::as_bytes(std::span(other))}};
  REQUIRE(VS::Extract::WriteOutputFiles(root, files));
  const auto manifest = ReadModel(root / "manifest.json");
  CheckContains(ErrorOf(VS::Extract::UpgradeAnimationAuthoring(root)),
                "cannot move models/animation-sets/SAMPLE.json to "
                "models/animation-sets/untitled-sample.json, which exists");
  CHECK(ReadModel(root / "manifest.json") == manifest);
  CHECK(named.Requests() ==
        TextBytes(NamingRoot::RequestTable("animation-set.sample")));
}

TEST_CASE("Shared-set upgrades refuse unproven aliases without publishing",
          "[content-models][esq][seq]") {
  const auto source = AliasSetSource();
  auto program = SetEventProgram();
  auto json = PreviousAliasSet(source);
  std::string_view error = "not an original unavailable mapping";
  SECTION("different source number") {
    json["entries"][0]["bank"]["map"][1] = 4;
  }
  SECTION("new missing reference") { json["entries"][0]["bank"]["map"][0] = 3; }
  SECTION("changed source hash") {
    json["source_sha256"] = std::string(64, 'b');
    error = "source hash changed during upgrade";
  }
  SECTION("truncated event table") {
    program.bytes.clear();
    error = "shorter than its event table";
  }
  const VS::test_support::ModelRoot root({source, program});
  WritePreviousAliasSet(root.Root(), json);
  const auto path = root.Root() / kAliasSetFile;
  const auto before = ReadModel(path);
  const auto manifest = ReadModel(root.Root() / "manifest.json");
  CheckContains(ErrorOf(VS::Extract::UpgradeAnimationAuthoring(root.Root())),
                error);
  CHECK(ReadModel(path) == before);
  CHECK(ReadModel(root.Root() / "manifest.json") == manifest);
}

TEST_CASE("The animation-set form writes and reads the sample set",
          "[content-models][esq]") {
  const content::AnimationSetDocument document = SampleSetDocument();
  const content::JsonDocument json = content::AnimationSetJson(document);
  INFO(content::FormatJsonText(json));
  CHECK(json == Fixture("sample-set.json"));
  const auto read = content::AnimationSetOf(Reparsed(json), "sample-set.json");
  INFO(ErrorOf(read));
  REQUIRE(read.has_value());
  CHECK(*read == document);
}

TEST_CASE("Version-6 sets upgrade to explicit actor models and keep labels",
          "[content-models][esq][shared-skeleton]") {
  const auto source = AliasSetSource();
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  SetSampleRegion(document, {.model_id = "model.authored", .origin_y = 3});
  auto json = LegacySetJson(document, 6);
  json["entries"][0]["display_name"] = "Shared body";
  json["display_name"] = "Authored set";
  const VS::test_support::ModelRoot root({source, SetEventProgram(),
                                          SetSkeletonSource("OBJ/00.SHP"),
                                          SetSkeletonSource("OBJ/3A.SHP")});
  WritePreviousAliasSet(root.Root(), json, 6);
  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(report.documents == 1);
  auto expected = content::AnimationSetJson(document);
  expected["entries"][0]["display_name"] = "Shared body";
  expected["display_name"] = "Authored set";
  const auto path = root.Root() / kNamedSetFile;
  CHECK(VS::test_support::Required(content::ParseJsonText(
            ReadModel(path), kNamedSetFile)) == expected);
  const auto first = ReadModel(path);
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeAnimationAuthoring(root.Root()))
            .written == 0);
  CHECK(ReadModel(path) == first);
}

TEST_CASE("Shared texture upgrades preserve authored offsets and current IDs",
          "[content-models][esq][native-set-textures]") {
  const auto source = AliasSetSource();
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  auto json = LegacySetJson(document, 4);
  json["entries"][1]["texture_row"] = 73;
  json["entries"][1]["bank"]["clips"][0]["length"] = 19;
  json["entries"][1]["display_name"] = "Authored binding";
  const VS::test_support::ModelRoot root({source, SetEventProgram(),
                                          SetSkeletonSource("OBJ/00.SHP"),
                                          SetSkeletonSource("OBJ/3A.SHP")});
  WritePreviousAliasSet(root.Root(), json, 4, "model.renamed");
  const auto report = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(report.documents == 2);
  document.entries[1].source_texture_row = 73;
  document.entries[1].animation.bank.clips[0].length = 19;
  SetSampleRegion(document, {.model_id = "model.renamed", .origin_y = 9});
  auto expected = content::AnimationSetJson(document);
  expected["entries"][1]["display_name"] = "Authored binding";
  const auto path = root.Root() / kNamedSetFile;
  const auto upgraded = VS::test_support::Required(
      content::ParseJsonText(ReadModel(path), kNamedSetFile));
  CHECK(upgraded == expected);
}

TEST_CASE("Shared texture upgrades refuse unproven regions without publication",
          "[content-models][esq][native-set-textures]") {
  const auto source = AliasSetSource();
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  auto json = LegacySetJson(document, 4);
  std::string_view model_id = "model.character.untitled-058";
  std::string_view error;
  SECTION("changed source") {
    json["source_sha256"] = std::string(64, 'b');
    error = "source hash changed during upgrade";
  }
  SECTION("missing registration") {
    model_id = "";
    error = "missing native model registration for OBJ/3A.SHP";
  }
  SECTION("row outside the original regions") {
    json["entries"][1]["texture_row"] = 20;
    error = "row precedes every original texture region";
  }
  SECTION("conflicting new field") {
    json["entries"][1]["texture_region"] = {{"model", "keep.me"},
                                            {"origin_y", 123}};
    error = "has an unknown member";
  }
  const VS::test_support::ModelRoot root({source, SetEventProgram()});
  WritePreviousAliasSet(root.Root(), json, 4, model_id);
  const auto path = root.Root() / kAliasSetFile;
  const auto before = ReadModel(path);
  const auto manifest = ReadModel(root.Root() / "manifest.json");
  CheckContains(ErrorOf(VS::Extract::UpgradeAnimationAuthoring(root.Root())),
                error);
  CHECK(ReadModel(path) == before);
  CHECK(ReadModel(root.Root() / "manifest.json") == manifest);
}

TEST_CASE("Interrupted shared texture upgrades retain current files on retry",
          "[content-models][esq][native-set-textures]") {
  auto document = SampleSetDocument();
  SetSampleRegion(document, {.model_id = "model.authored", .origin_y = 512});
  const VS::test_support::ModelRoot root({});
  WritePreviousAliasSet(root.Root(), content::AnimationSetJson(document), 4);
  const auto path = root.Root() / kAliasSetFile;
  const auto before = ReadModel(path);
  const auto retry = VS::test_support::Required(
      VS::Extract::UpgradeAnimationAuthoring(root.Root()));
  CHECK(retry.documents == 0);
  // The texture, binding and naming steps each write the manifest; the set
  // keeps its id and file, since no extracted file names it.
  CHECK(retry.written == 3);
  CHECK(ReadModel(path) == before);
  const auto manifest = ReadModel(root.Root() / "manifest.json");
  CHECK(VS::test_support::Required(
            VS::Extract::UpgradeAnimationAuthoring(root.Root()))
            .written == 0);
  CHECK(ReadModel(path) == before);
  CHECK(ReadModel(root.Root() / "manifest.json") == manifest);
}

TEST_CASE("Native texture bindings are independent of original row placement",
          "[content-models][esq][native-set-textures]") {
  auto document = SampleSetDocument();
  document.entries[1].source_texture_row = std::nullopt;
  SetSampleRegion(document, {.model_id = "model.authored", .origin_y = 512});
  CHECK(content::ValidateAnimationSetDefinition(document));
  CHECK(content::AnimationSetOf(Reparsed(content::AnimationSetJson(document)),
                                "set") == document);
}

TEST_CASE("Natively authored set entries need no source selector",
          "[content-models][esq]") {
  auto document = SampleSetDocument();
  document.entries[1].source_selector.reset();
  document.entries[1].source_texture_row.reset();
  CHECK(content::ValidateAnimationSetDefinition(document).has_value());
  const auto json = content::AnimationSetJson(document);
  CHECK(json["entries"][1]["source_selector"].is_null());
  CHECK(content::AnimationSetOf(Reparsed(json), "set") == document);
  CheckContains(ErrorOf(content::AnimationSetSourceFileOf(document)),
                "entries[1] has no source selector");
}

TEST_CASE("Shared skeleton upgrades refuse unverified bindings atomically",
          "[content-models][esq][shared-skeleton]") {
  const auto source = AliasSetSource();
  auto model = SetSkeletonSource("OBJ/00.SHP");
  auto document = SampleSetDocument();
  document.source_sha256 = VS::Extract::HashOf(source);
  auto json = LegacySetJson(document, 5);
  std::string_view error;
  SECTION("changed model dependency") {
    model.bytes.back() ^= std::byte{1};
    error = "changed or missing binding dependency OBJ/00.SHP";
  }
  SECTION("unresolved authored selector") {
    json["entries"][0]["selector"] = 999;
    error = "binds no model";
  }
  SECTION("unverified original source") {
    json["source_sha256"] = std::string(64, 'b');
    error = "shared binding source is not verified";
  }
  SECTION("conflicting new field") {
    json["entries"][0]["skeleton"] = {{"parent_joints", {nullptr, 0}}};
    error = "not a version-5 member";
  }
  const VS::test_support::ModelRoot root(
      {source, SetEventProgram(), model, SetSkeletonSource("OBJ/3A.SHP")});
  WritePreviousAliasSet(root.Root(), json, 5);
  const auto before = ReadModel(root.Root() / kAliasSetFile);
  const auto manifest = ReadModel(root.Root() / "manifest.json");
  CheckContains(ErrorOf(VS::Extract::UpgradeAnimationAuthoring(root.Root())),
                error);
  CHECK(ReadModel(root.Root() / kAliasSetFile) == before);
  CHECK(ReadModel(root.Root() / "manifest.json") == manifest);
}

TEST_CASE("Shared skeleton contracts reject missing and malformed hierarchies",
          "[content-models][esq][shared-skeleton]") {
  auto json = content::AnimationSetJson(SampleSetDocument());
  std::string_view error = "skeleton";
  SECTION("absent contract") { json["entries"][0].erase("skeleton"); }
  SECTION("different joint count") {
    json["entries"][0]["skeleton"]["parent_joints"] = {nullptr};
    error = "exactly 2 joints";
  }
  SECTION("root parent") {
    json["entries"][0]["skeleton"]["parent_joints"][0] = 0;
    error = "null for the root";
  }
  SECTION("self parent") {
    json["entries"][0]["skeleton"]["parent_joints"][1] = 1;
    error = "an earlier joint";
  }
  SECTION("second root") {
    json["entries"][0]["skeleton"]["parent_joints"][1] = nullptr;
    error = "an earlier joint";
  }
  SECTION("old schema is not a runtime fallback") {
    json = LegacySetJson(SampleSetDocument(), 5);
    error = "vs.animation-set version 5; this build reads";
  }
  CheckContains(ErrorOf(content::AnimationSetOf(json, "set")), error);
}

TEST_CASE("Native set bindings cannot drop or repeat actor models",
          "[content-models][esq][native-set-textures]") {
  auto document = SampleSetDocument();
  std::string error;
  SECTION("empty texture model ID") {
    SetSampleRegion(document, {});
    error = "entries[1].actor_models[0].texture_region.model must not be empty";
  }
  SECTION("entry without actor models") {
    document.entries[0].actor_models.clear();
    error = "entries[0].actor_models must list at least one actor model";
  }
  SECTION("legacy identity bound by two entries") {
    document.entries[0].actor_models.push_back(
        {.model_id = "model.character.untitled-059",
         .legacy_model_id = kSetModel});
    error =
        "entries[1].actor_models[0] binds legacy model 58, which entries[0] "
        "already binds";
  }
  SECTION("model bound by two entries") {
    document.entries[0].actor_models.front().model_id =
        "model.character.untitled-058";
    error =
        "entries[1].actor_models[0] binds model.character.untitled-058, which "
        "entries[0]";
  }
  SECTION("repeated source selector") {
    document.entries[1].source_selector = kSetKind;
    error = "entries[1].source_selector repeats entries[0]'s";
  }
  CheckContains(ErrorOf(content::ValidateAnimationSetDefinition(document)),
                error);
  CHECK_THROWS_AS(content::AnimationSetJson(document), std::invalid_argument);
}

std::shared_ptr<content::ActorTextureDefinition> NativeSetRegions() {
  auto model = std::make_shared<content::ShpModelDocument>();
  model->id = "model.character.untitled-058";
  auto lender = std::make_shared<content::ShpModelDocument>();
  lender->id = "model.other-lender";
  auto image = std::make_shared<content::ImageDocument>();
  image->image = {.depth = content::ImageDepth::kIndexed4,
                  .width = 8,
                  .height = 257,
                  .indices = std::vector<std::uint8_t>(std::size_t{8} * 257, 1),
                  .texels = {},
                  .palettes = {std::vector<std::uint16_t>(16)}};
  auto texture = std::make_shared<content::ActorTextureDefinition>();
  texture->regions = {{.model = model, .texture = lender, .image = image}};
  return texture;
}

TEST_CASE("Shared texture sources retain exact regions beyond original rows",
          "[content-models][esq][native-set-textures]") {
  auto set =
      std::make_shared<content::AnimationSetDocument>(SampleSetDocument());
  set->entries[1].source_texture_row = std::nullopt;
  SetSampleRegion(
      *set, {.model_id = "model.character.untitled-058", .origin_y = 256});
  auto texture = NativeSetRegions();
  const auto* image = texture->regions[0].image.get();
  const std::weak_ptr retained = texture;
  auto resolved = VS::test_support::Required(
      content::ResolveAnimationSetTextures(set, texture));
  CHECK(resolved->bindings.at(kSetModel).image.get() == image);
  CHECK(resolved->bindings.at(kSetModel).origin_y == 256);
  auto source = std::shared_ptr<const content::AnimationSetTextureSource>(
      resolved, &resolved->bindings.at(kSetModel));
  texture.reset();
  resolved.reset();
  CHECK_FALSE(retained.expired());
  CHECK(source->image->image.indices[0] == 1);
  source.reset();
  CHECK(retained.expired());
}

TEST_CASE("Shared texture sources refuse unresolved or invalid native images",
          "[content-models][esq][native-set-textures]") {
  auto set =
      std::make_shared<content::AnimationSetDocument>(SampleSetDocument());
  auto texture = NativeSetRegions();
  std::string_view error;
  SECTION("missing region") {
    SetSampleRegion(*set, {.model_id = "model.other-lender"});
    error = "missing shared texture region";
  }
  SECTION("ambiguous region") {
    texture->regions.push_back(texture->regions[0]);
    error = "ambiguous shared texture region";
  }
  SECTION("missing image") {
    texture->regions[0].image.reset();
    error = "missing shared texture region";
  }
  SECTION("out of bounds origin") {
    SetSampleRegion(
        *set, {.model_id = "model.character.untitled-058", .origin_y = 257});
    error = "origin_y is outside its image";
  }
  SECTION("direct pixels") {
    auto image = std::make_shared<content::ImageDocument>();
    image->image.depth = content::ImageDepth::kDirect16;
    texture->regions[0].image = image;
    error = "must be indexed";
  }
  CheckContains(ErrorOf(content::ResolveAnimationSetTextures(set, texture)),
                error);
}

TEST_CASE("The animation-set reader names the member at fault",
          "[content-models][esq]") {
  using content::JsonDocument;
  struct Edit {
    std::string_view pointer;
    JsonDocument value;
    std::string_view error;
  };
  const std::vector<Edit> edits{
      {"/schema", "vs.actor-animation",
       "s is vs.actor-animation version 7; this build reads "
       "vs.animation-set version 7"},
      {"/schema_version", 8, "s is vs.animation-set version 8; this build"},
      {"/source_sha256", "ABC", "s.source_sha256 must be a lowercase SHA-256"},
      {"/extra", 1, "s has an unknown member"},
      {"/entries", "x", "s.entries must be an array"},
      {"/entries/0/source_selector", 65535,
       "s.entries[0].source_selector must be null or a whole number from 0 to "
       "65534"},
      {"/entries/0/source_texture_row", 255,
       "s.entries[0].source_texture_row must be null or a whole number from 0 "
       "to "
       "254"},
      {"/entries/1/source_texture_row", "1",
       "s.entries[1].source_texture_row must be null or a whole number"},
      {"/entries/1/actor_models/0/texture_region/model", "",
       "s.entries[1].actor_models[0].texture_region.model must not be empty"},
      {"/entries/1/actor_models/0/texture_region/origin_y", -1,
       "s.entries[1].actor_models[0].texture_region.origin_y"},
      {"/entries/1/actor_models/0/texture_region/origin_y",
       std::uint64_t{1} << 32,
       "s.entries[1].actor_models[0].texture_region.origin_y"},
      {"/entries/1/source_selector", kSetKind,
       "s.entries[1].source_selector 129 repeats s.entries[0]'s"},
      {"/entries/0/actor_models", JsonDocument::array(),
       "s.entries[0].actor_models must be an array of at least one model"},
      {"/entries/0/actor_models/0/model", "Not An ID",
       "s.entries[0].actor_models[0].model must be a content ID"},
      {"/entries/0/actor_models/0/legacy_model_id", 65536,
       "s.entries[0].actor_models[0].legacy_model_id"},
      {"/entries/1/actor_models/0/legacy_model_id", 0,
       "s: entries[1].actor_models[0] binds legacy model 0, which entries[0] "
       "already binds"},
      {"/entries/0/actor_models/0/extra", 1,
       "s.entries[0].actor_models[0] has an unknown member"},
      {"/entries/0/selector", kSetKind, "s.entries[0] has an unknown member"},
      {"/entries/0/extra", 1, "s.entries[0] has an unknown member"},
      {"/entries/1/bones", 0,
       "s.entries[1].bones must be a whole number from 1 to 41"},
      {"/entries/0/bank/map/1", 255,
       "s.entries[0].bank.map[1] must be a whole number from 0 to 254 or "
       "null"},
  };
  for (const Edit& edit : edits) {
    CAPTURE(edit.pointer);
    JsonDocument json = content::AnimationSetJson(SampleSetDocument());
    json[JsonDocument::json_pointer(std::string(edit.pointer))] = edit.value;
    CheckContains(ErrorOf(content::AnimationSetOf(json, "s")), edit.error);
  }
}

// Counts what `entry` holds, with the map entries naming a clip past the
// headers.
void CountSetEntry(const content::EsqEntry& entry, Tallies& tallies) {
  ++tallies["entries"];
  if (entry.texture_row) ++tallies["texture rows"];
  const content::SeqBank& bank = entry.animation.bank;
  for (const auto& mapping : bank.map) {
    if (std::holds_alternative<content::SeqUnavailable>(mapping)) {
      ++tallies["clips past headers"];
    }
  }
  const auto valid = content::ValidateSeqBank(bank, entry.animation.bones);
  INFO(ErrorOf(valid));
  CHECK(valid.has_value());
  Count(bank, tallies);
}

// Decodes `bytes` as a set, checks it rebuilds them and reads back from its
// JSON text, and counts what it holds.
void CheckSetRebuilds(const Bytes& bytes, const Lengths& lengths,
                      Tallies& tallies) {
  const auto decoded = content::DecodeEsqFile(bytes, lengths);
  if (!decoded) {
    FAIL_CHECK(decoded.error());
    return;
  }
  CHECK(content::EncodeEsqFile(*decoded, lengths) == bytes);
  content::AnimationSetDocument document{
      .source = "set",
      .source_sha256 = SampleDocument().source_sha256,
      .entries = {}};
  // ESQ stores no hierarchy; this codec-only round trip declares a synthetic
  // root with direct children. Source-model contracts are tested by conversion.
  for (const auto& entry : decoded->entries) {
    content::AnimationSkeleton skeleton(entry.animation.bones, 0);
    skeleton.front() = std::nullopt;
    document.entries.push_back(
        {.source_selector = entry.selector,
         .source_texture_row = entry.texture_row,
         .actor_models = {{.model_id =
                               std::format("model.test.{:x}", entry.selector),
                           .legacy_model_id = entry.selector}},
         .skeleton = std::move(skeleton),
         .animation = entry.animation});
  }
  const auto read = content::AnimationSetOf(
      Reparsed(content::AnimationSetJson(document)), "set");
  CHECK(read == document);
  if (read) {
    CHECK(content::AnimationSetSourceFileOf(*read) == *decoded);
  }
  ++tallies["files"];
  for (const content::EsqEntry& entry : decoded->entries) {
    CountSetEntry(entry, tallies);
  }
}

TEST_CASE("Extracted ESQ files decode and rebuild their exact bytes",
          "[content-models][esq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  Tallies tallies;
  for (const auto& entry : fs::directory_iterator(*models)) {
    if (entry.path().extension() != content::kEsqExtension) continue;
    CAPTURE(entry.path().filename().string());
    CheckSetRebuilds(ReadModel(entry.path()), lengths, tallies);
  }
  const Tallies expected{
      {"clips past headers", 5}, {"commands", 1694625},    {"empty refs", 636},
      {"entries", 355},          {"events", 3843},         {"files", 97},
      {"inherited clips", 145},  {"mid-track refs", 1697}, {"own clips", 1732},
      {"scripts", 495},          {"texture rows", 210},    {"tracks", 41353},
      {"unread", 239},           {"unterminated", 20790}};
  INFO(Describe(tallies));
  CHECK(tallies == expected);
}

TEST_CASE("Extracted ESQ sets load from their JSON as exact bytes",
          "[content-models][esq][extract]") {
  const auto models = ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  constexpr std::size_t kExtractedSets = 97;
  const Lengths lengths = VS::test_support::ExtractedEventLengths(*models);
  CHECK(VS::test_support::CheckExtractedModelsLoad(
            *models, content::kEsqExtension, content::LoadConvertedAnimationSet,
            lengths) == kExtractedSets);
}

}  // namespace
