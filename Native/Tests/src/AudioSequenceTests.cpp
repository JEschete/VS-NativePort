#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/AudioSequence.hpp"
#include "Content/AudioSequenceImport.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/JsonText.hpp"
#include "Content/SequenceNames.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ZudFile.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/AudioSequenceConversion.hpp"
#include "Extract/ConverterBatch.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace support = VS::test_support;
using Kind = content::SequenceSource;
using Op = VS::Core::SequenceOp;
using support::ReadTestFile;
using support::ReplacedOnce;
using support::Required;

auto Bytes(std::string_view text) { return std::as_bytes(std::span(text)); }

void CheckRoundTrip(std::span<const std::byte> original, Kind kind,
                    std::string_view id) {
  auto decoded = Required(content::ImportAudioSequence(original, kind, id));
  auto text = Required(content::FormatAudioSequence(decoded.sequence));
  auto restored = Required(content::ParseAudioSequence(Bytes(text), id));
  CHECK(restored == decoded.sequence);
  auto import = content::FormatSequenceImport(decoded.original, id);
  auto layout = Required(content::ParseSequenceImport(Bytes(import), id));
  auto rebuilt = Required(content::RebuildAudioSequence(restored, layout));
  CHECK(std::ranges::equal(rebuilt, original));
}

auto SourceMusic(std::initializer_list<unsigned> code) {
  std::vector<std::byte> source(66);
  source[0] = std::byte{'A'};
  source[1] = std::byte{'K'};
  source[2] = std::byte{'A'};
  source[3] = std::byte{'O'};
  source[4] = std::byte{1};
  source[6] = static_cast<std::byte>(source.size() + code.size());
  source[32] = std::byte{1};
  source[64] = std::byte{2};
  for (auto b : code) source.push_back(static_cast<std::byte>(b));
  return source;
}

constexpr std::string_view kCue = "sequence.music.example";

auto ReadSequence(std::string_view json) {
  return content::ParseAudioSequence(Bytes(json), kCue);
}
}  // namespace

TEST_CASE("Score branches bind labels rather than original byte distances",
          "[audio-sequence]") {
  const auto source =
      SourceMusic({0xA5, 4, 0xA8, 0xDE, 2, 0xFE, 6, 0xFB, 0xFF, 0xED});
  const auto decoded =
      Required(content::ImportAudioSequence(source, Kind::kMusic, kCue));
  const auto& code = decoded.sequence.program.events;
  REQUIRE(code.size() == 4);
  CHECK(code[1].value == -34);
  CHECK(code.back().target == 1);
  CHECK(code[2].ticks == 48);
  const auto json = Required(content::FormatAudioSequence(decoded.sequence));
  const auto edited =
      ReplacedOnce(json, R"("op": "octave")",
                   R"("op": "rest", "ticks": 700}, {"op": "octave")");
  const auto score = Required(ReadSequence(edited));
  CHECK(score.program.events.back().target == 2);
  CHECK(score.program.events.front().ticks == 700);
  CHECK_FALSE(content::RebuildAudioSequence(score, decoded.original));
  CheckRoundTrip(source, Kind::kMusic, kCue);
}

TEST_CASE(
    "Sequence control flow refuses overlap truncation and unknown operations",
    "[audio-sequence]") {
  for (const auto& invalid :
       {SourceMusic({0xA5, 4, 0xFE, 6, 0xFD, 0xFF}), SourceMusic({0xFE}),
        SourceMusic({0xF0}), SourceMusic({0xFE, 6, 0xFF, 0x7F}),
        SourceMusic({0xE9})}) {
    const auto result =
        content::ImportAudioSequence(invalid, Kind::kMusic, kCue);
    REQUIRE_FALSE(result);
    CHECK(result.error().contains(kCue));
    CHECK(result.error().contains("0x"));
  }
}

TEST_CASE(
    "Sequence documents reject unresolved names and invalid operand roles",
    "[audio-sequence]") {
  const auto decoded = Required(content::ImportAudioSequence(
      SourceMusic({0xA5, 4, 2, 0xA0}), Kind::kMusic, kCue));
  const auto json = Required(content::FormatAudioSequence(decoded.sequence));
  for (const auto& invalid :
       {ReplacedOnce(json, "channel-0", "lost"),
        ReplacedOnce(json, R"("pitch": "C")", R"("pitch": 2)"),
        ReplacedOnce(json, R"("ticks": 48)", R"("ticks": 0)"),
        ReplacedOnce(json, R"("octave": 4)", R"("channel": 4)"),
        ReplacedOnce(json, R"("op": "finish")", R"("op": "octave_up")")}) {
    const auto result = ReadSequence(invalid);
    REQUIRE_FALSE(result);
    CHECK(result.error().contains(kCue));
  }
}

TEST_CASE(
    "Tempo and reverb slides retain the full target and zero tick spelling",
    "[audio-sequence]") {
  const auto source =
      SourceMusic({0xFE, 1, 0, 0, 0xE0, 0xFE, 3, 4, 0, 0xA0, 0x8F, 0xA0});
  const auto decoded =
      Required(content::ImportAudioSequence(source, Kind::kMusic, kCue));
  const auto& events = decoded.sequence.program.events;
  REQUIRE(events.size() == 4);
  CHECK(events[0] == VS::Core::SequenceEvent{Op::kSlideTempo, 0xE000, 256});
  CHECK(events[1] == VS::Core::SequenceEvent{Op::kSlideReverb, -0x6000, 4});
  CheckRoundTrip(source, Kind::kMusic, kCue);
}

TEST_CASE("Ignored operand bits and unreachable instructions survive import",
          "[audio-sequence]") {
  const auto source = SourceMusic({0xAC, 0xC5, 0xFF, 0xE9, 0xFE, 0xFF});
  const auto decoded =
      Required(content::ImportAudioSequence(source, Kind::kMusic, kCue));
  const auto& events = decoded.sequence.program.events;
  REQUIRE(events.size() == 2);
  CHECK(events.front().op == Op::kOffsetNoiseClock);
  CHECK(events.front().value == 5);
  CHECK(events.back().op == Op::kFinish);
  CheckRoundTrip(source, Kind::kMusic, kCue);
}

TEST_CASE(
    "The published sequence schema matches the native operation vocabulary",
    "[audio-sequence]") {
  auto text =
      ReadTestFile("Native\\Content\\schemas\\audio\\sequence.schema.json");
  std::erase(text, '\r');
  CHECK(text == content::FormatAudioSequenceSchema());
}

namespace {
void WriteSequenceSources(const support::ScratchDataRoot& root) {
  const auto source = SourceMusic({0xA5, 4, 2, 0xA0});
  root.Write("disc/MUSIC/MUSIC000.DAT",
             {reinterpret_cast<const char*>(source.data()), source.size()});
  root.Write("disc/SE/SEP00000.DAT", std::string(1, '\0'));
  root.Write("files.tsv",
             std::format("lba\tsize\tform\tpath\n1\t{}\traw\tMUSIC/"
                         "MUSIC000.DAT\n2\t1\traw\tSE/SEP00000.DAT\n",
                         source.size()));
}

auto SequenceFiles(const support::ScratchDataRoot& root) {
  std::map<std::string, std::string> files;
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(root.Root())) {
    if (!entry.is_regular_file()) continue;
    files.emplace(entry.path().lexically_relative(root.Root()).generic_string(),
                  ReadTestFile(entry.path()));
  }
  return files;
}

void WriteRepairCues(const support::ScratchDataRoot& root) {
  WriteSequenceSources(root);
  const auto source = ReadTestFile(root.Root() / "disc/MUSIC/MUSIC000.DAT");
  root.Write("disc/MUSIC/MUSIC001.DAT", source);
  root.Write("files.tsv", ReadTestFile(root.Root() / "files.tsv") +
                              std::format("3\t{}\traw\tMUSIC/MUSIC001.DAT\n",
                                          source.size()));
}

void EditRepairCue(const support::ScratchDataRoot& root, std::string_view id) {
  const auto path = std::format("audio/music/{}.seq.json", id);
  root.Write(path, ReplacedOnce(ReadTestFile(root.Root() / path),
                                R"("ticks": 48)", R"("ticks": 768)"));
  const auto store = Required(content::DataStore::LoadResources(root.Root()));
  const auto loaded = Required(content::LoadAudioSequence(*store, id));
  REQUIRE(loaded->program.events.at(1).ticks == 768);
}

void CheckRetainedOwner(support::ScratchDataRoot& root, const std::string& path,
                        const std::string& edited) {
  root.Open();
  const auto* store = content::DataStore::Get();
  if (!store) FAIL("missing sequence store");
  const auto retained = Required(
      content::LoadAudioSequenceForSource(*store, "MUSIC/MUSIC000.DAT"));
  CHECK(retained->program.events.at(1).ticks == 768);
  root.Write(path, ReplacedOnce(edited, "channel-0", "dangling"));
  CHECK_FALSE(extract::ConvertAudioSequences(root.Root(), false));
  CHECK_FALSE(content::LoadAudioSequence(*store, retained->id));
  CHECK(retained->program.events.at(1).ticks == 768);
}
}  // namespace

TEST_CASE(
    "Unforced sequence upgrades retain authored labels and refuse damaged "
    "input atomically",
    "[audio-sequence]") {
  support::ScratchDataRoot root("sequence-publication");
  WriteSequenceSources(root);
  const auto publish = [&]() {
    return extract::ConvertAudioSequences(root.Root(), false);
  };
  CHECK(Required(publish()).converted == 1);
  auto index = ReadTestFile(root.Root() / "audio" / "sequences.json");
  CHECK(index.contains("one-byte zero placeholder"));
  auto manifest = ReadTestFile(root.Root() / "manifest.json");
  const auto path = std::format("audio/music/{}.seq.json",
                                content::kSequenceNames.front().id);
  auto edited = ReplacedOnce(ReadTestFile(root.Root() / path), R"("ticks": 48)",
                             R"("ticks": 768)");
  root.Write(path, edited);
  CHECK(Required(publish()).unchanged == 1);
  CHECK(ReadTestFile(root.Root() / path) == edited);
  CheckRetainedOwner(root, path, edited);
  CHECK(ReadTestFile(root.Root() / "manifest.json") == manifest);
  CHECK(ReadTestFile(root.Root() / "audio" / "sequences.json") == index);
}

TEST_CASE(
    "A labeled sequence index remains exact on reimport and schema repair",
    "[audio-sequence][sequence-labels]") {
  support::ScratchDataRoot root("sequence-labels");
  WriteSequenceSources(root);
  REQUIRE(extract::ConvertAudioSequences(root.Root(), false));
  REQUIRE(extract::LabelNativeAssets(root.Root()));
  const std::string path = "audio/sequences.json";
  const auto labeled = SequenceFiles(root);
  REQUIRE(labeled.at(path).contains("display_name"));
  REQUIRE(extract::ConvertAudioSequences(root.Root(), false));
  CHECK((SequenceFiles(root) == labeled));
  REQUIRE(
      std::filesystem::remove(root.Root() / content::kAudioSequenceSchemaPath));
  REQUIRE(extract::ConvertAudioSequences(root.Root(), false));
  CHECK((SequenceFiles(root) == labeled));
  root.Write(path,
             ReplacedOnce(labeled.at(path), "SEP00000.DAT", "SEP00001.DAT"));
  CHECK_FALSE(extract::ConvertAudioSequences(root.Root(), false));
}

namespace {
void CheckSequenceRepair(const support::ScratchDataRoot& root,
                         const std::string& missing, const auto& publish) {
  auto edited = SequenceFiles(root);
  REQUIRE(std::filesystem::remove(root.Root() / missing));
  const auto repaired = publish(false);
  INFO(support::ErrorOf(repaired));
  if (repaired) {
    CHECK((SequenceFiles(root) == edited));
    CHECK(Required(publish(false)).unchanged == 2);
    CHECK((SequenceFiles(root) == edited));
    REQUIRE(std::filesystem::remove(root.Root() / missing));
  } else {
    CHECK(repaired.error().contains("--force"));
    edited.erase(missing);
    CHECK((SequenceFiles(root) == edited));
  }
}

void CheckSequenceRecovery(const support::ScratchDataRoot& root,
                           const auto& publish, const auto& original) {
  CHECK(Required(publish(true)).converted == 2);
  CHECK((SequenceFiles(root) == original));
  CHECK(Required(publish(false)).unchanged == 2);
  CHECK((SequenceFiles(root) == original));
}
}  // namespace

TEST_CASE(
    "Sequence repair protects edited cues, import layouts and registrations",
    "[audio-sequence][model-repair]") {
  support::ScratchDataRoot root("sequence-repair");
  WriteRepairCues(root);
  const auto publish = [&](bool force) {
    return extract::ConvertAudioSequences(root.Root(), force);
  };
  REQUIRE(Required(publish(false)).converted == 2);
  const auto original = SequenceFiles(root);
  const auto id = content::kSequenceNames.front().id;
  const auto score = std::format("audio/music/{}.seq.json", id);
  const auto layout = std::format("audio/import/{}.json", id);
  const std::string index = "audio/sequences.json";
  const std::string schema = content::kAudioSequenceSchemaPath;
  const auto missing = GENERATE_COPY(score, layout, index, schema);
  const bool reformatted =
      (missing == index || missing == schema) && GENERATE(false, true);
  CAPTURE(missing, reformatted);
  EditRepairCue(root, missing == score ? content::kSequenceNames.at(1).id : id);
  if (missing == score) {
    // The offline layout can be reformatted without changing reconstruction.
    const auto text = original.at(layout) + "\n";
    root.Write(layout, text);
    const auto sequence =
        Required(content::ParseAudioSequence(Bytes(original.at(score)), id));
    const auto imported =
        Required(content::ParseSequenceImport(Bytes(text), id));
    REQUIRE(std::ranges::equal(
        Required(content::RebuildAudioSequence(sequence, imported)),
        Bytes(original.at("disc/MUSIC/MUSIC000.DAT"))));
  } else if (reformatted) {
    const auto& survivor = missing == index ? schema : index;
    const auto text = original.at(survivor) + "\n";
    REQUIRE(content::ParseJsonText(Bytes(text), survivor));
    root.Write(survivor, text);
    // A missing generated companion must not bypass the complete-pair guard.
    CHECK_FALSE(publish(false));
  }
  CheckSequenceRepair(root, missing, publish);
  CheckSequenceRecovery(root, publish, original);
}

namespace {
std::filesystem::path DataRoot() {
  auto models = support::ExtractedModels();
  if (!models) SKIP("Extracted native audio is unavailable");
  return models->parent_path().parent_path();
}

Kind KindOf(std::string_view path) {
  if (path.starts_with("MUSIC/")) return Kind::kMusic;
  if (path.starts_with("SE/SEP")) return Kind::kBank;
  return path == "SE/EFFECT00.DAT" ? Kind::kShared : Kind::kShortShared;
}

void CheckModel(std::span<const std::byte> bytes,
                const std::filesystem::path& models) {
  const auto texture = Required(content::PeekShpTexture(bytes));
  std::optional<bool> colored;
  if (texture.lender) colored = support::LenderColored(models, *texture.lender);
  auto model = Required(content::DecodeShp(bytes, colored));
  CheckRoundTrip(model.sound, Kind::kBank, "sequence.sfx.body");
}
}  // namespace

TEST_CASE(
    "Seeded track edits retain the remaining score and source reconstruction",
    "[audio-sequence-edits][extract]") {
  struct Edit {
    std::string_view file;
    std::size_t index;
    std::string_view field;
    int previous;
    int replacement;
  };
  constexpr auto kEdits = std::to_array<Edit>({
      {"MUSIC/MUSIC097.DAT", 0, "tempo_increment", 26214, 28000},
      {"MUSIC/MUSIC057.DAT", 0, "tempo_increment", 26214, 24000},
      {"MUSIC/MUSIC068.DAT", 0, "tempo_increment", 26214, 30000},
      {"MUSIC/MUSIC114.DAT", 1, "pan_from_center", 64, 48},
      {"MUSIC/MUSIC055.DAT", 0, "tempo_increment", 26214, 20000},
      {"SE/SEP00053.DAT", 0, "pan_from_center", 90, 64},
      {"SE/SEP00054.DAT", 1, "pan_from_center", 92, 80},
      {"SE/SEP00037.DAT", 2, "pan_from_center", 1, 32},
      {"SE/EFFECT01.DAT", 3, "rate", 59, 48},
      {"SE/SEP00004.DAT", 0, "pan_from_center", 1, 24},
  });
  const auto root = DataRoot();
  for (const auto& edit : kEdits) {
    CAPTURE(edit.file);
    const auto file = Required(extract::ReadSource(root, edit.file));
    const auto kind = KindOf(edit.file);
    const auto name = std::ranges::find(content::kSequenceNames, edit.file,
                                        &content::SequenceName::source);
    if (name == content::kSequenceNames.end()) FAIL("missing sequence binding");
    auto score =
        Required(content::ImportAudioSequence(file.bytes, kind, name->id));
    const auto json = Required(content::FormatAudioSequence(score.sequence));
    auto document = Required(content::ParseJsonText(Bytes(json), name->id));
    auto& field = document.at("tracks")
                      .at(0)
                      .at("events")
                      .at(edit.index)
                      .at(std::string(edit.field));
    REQUIRE(field == edit.previous);
    field = edit.replacement;
    const auto parsed =
        Required(ReadSequence(content::FormatJsonText(document)));
    auto expected = score.sequence;
    expected.program.events.at(edit.index).value = edit.replacement;
    CHECK(parsed == expected);
    CHECK(Required(content::RebuildAudioSequence(
              score.sequence, score.original)) == file.bytes);
  }
}

TEST_CASE("Music and effect sequence documents rebuild every standalone source",
          "[audio-sequence-corpus][extract]") {
  const auto root = DataRoot();
  std::size_t music = 0;
  std::size_t banks = 0;
  for (const auto& entry : content::kSequenceNames) {
    CAPTURE(entry.source, entry.id);
    const auto file = Required(extract::ReadSource(root, entry.source));
    const auto kind = KindOf(entry.source);
    CheckRoundTrip(file.bytes, kind, entry.id);
    if (kind == Kind::kMusic) {
      ++music;
    } else {
      ++banks;
    }
  }
  CHECK(music == 169);
  CHECK(banks == 78);
}

TEST_CASE("Model and archetype sequences rebuild every source sound section",
          "[audio-sequence-embedded][extract]") {
  const auto disc = DataRoot() / "disc";
  const auto models = disc / "OBJ";
  std::size_t bodies = 0;
  for (const auto& file : std::filesystem::directory_iterator(models)) {
    if (file.path().extension() != ".SHP") continue;
    CAPTURE(file.path());
    CheckModel(support::ReadModel(file.path()), models);
    ++bodies;
  }
  for (const auto& file : std::filesystem::directory_iterator(disc / "MAP")) {
    if (file.path().extension() != ".ZUD") continue;
    CAPTURE(file.path());
    const auto zud =
        Required(content::DecodeZudFile(support::ReadModel(file.path())));
    CheckModel(zud.Section(content::ZudSection::kBody), models);
    ++bodies;
  }
  CHECK(bodies == 657);
}

TEST_CASE("Effect package sound programs survive native track conversion",
          "[audio-sequence-embedded][extract]") {
  const auto read = content::DirectoryFileReader(DataRoot());
  std::size_t programs = 0;
  for (const auto& file :
       std::filesystem::directory_iterator(DataRoot() / "effects")) {
    if (file.path().extension() != ".json" ||
        file.path().string().ends_with(".schema.json")) {
      continue;
    }
    CAPTURE(file.path());
    auto effect = Required(content::ParseEffectDocument(
        Bytes(ReadTestFile(file.path())), "package", read));
    if (!effect.package.sound_sequences) continue;
    CHECK_FALSE(effect.package.sound_programs);
    for (const auto& sound : *effect.package.sound_sequences) {
      if (!sound) continue;
      REQUIRE(sound->sequence);
      const auto bytes = Required(content::RebuildEmbeddedAudio(read, *sound));
      const auto decoded = Required(
          content::ImportAudioSequence(bytes, Kind::kEffect, sound->id));
      CHECK(decoded.sequence == *sound->sequence);
      ++programs;
    }
  }
  CHECK(programs == 302);
}
