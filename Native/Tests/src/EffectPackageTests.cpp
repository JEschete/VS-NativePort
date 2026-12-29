#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/AudioStream.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectBehaviorNaming.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;
using VS::test_support::Required;
using VS::test_support::ScratchDataRoot;

constexpr std::size_t kPackageCount = 290;
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kHalfBytes = 2;
constexpr unsigned kByteBits = 8;
constexpr unsigned kBlockTypeShift = 16;
constexpr std::uint32_t kBlockSizeMask = 0xFFFF;
constexpr std::uint32_t kTimelineBlock = 3;
constexpr std::uint32_t kScriptBlock = 8;
constexpr std::uint32_t kParameterBlock = 9;
constexpr std::uint32_t kStreamBlock = 13;
constexpr std::size_t kTransformCountAt = 0x15;
constexpr std::uint32_t kRecoverPackage = 171;
// The originals' own dangling references (effect id, then the pointer).
constexpr auto kOriginalDangling = std::to_array<std::string_view>({
    "effect.scene-gemsword-blackmarket/timelines/2/tracks/8/keys/1/particle",
    "effect.scene-merlose-appeal/particles/0/blue_curve",
    "effect.scene-merlose-appeal/particles/0/green_curve",
    "effect.scene-merlose-appeal/particles/0/red_curve",
    "effect.scene-merlose-appeal/particles/7/blue_curve",
    "effect.scene-merlose-appeal/particles/7/green_curve",
    "effect.scene-merlose-appeal/particles/7/red_curve",
    "effect.trap-clear/particles/0/sprite_channel",
    "effect.trap-clear/particles/0/sprite_program",
});

// The native writer's form of a synthetic package (the schema tests'
// fixture).
std::string Document() {
  auto text = ReadTestFile("Native\\Tests\\data\\effects\\sample-effect.json");
  std::erase(text, '\r');
  return text;
}

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

content::EffectDocument Sample() {
  const std::string text = Document();
  auto parsed = content::ParseEffectDocument(Bytes(text), "sample");
  INFO((parsed ? std::string() : parsed.error()));
  REQUIRE(parsed);
  if (!parsed) return {};
  return *std::move(parsed);
}

std::expected<std::vector<std::byte>, std::string> NoStream(
    std::string_view id) {
  return std::unexpected(std::format("no stream {}", id));
}

std::uint32_t Read(std::span<const std::byte> bytes, std::size_t at,
                   std::size_t width) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < width; ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[at + index])
             << (kByteBits * index);
  }
  return value;
}

void Write(std::vector<std::byte>& bytes, std::size_t at, std::size_t width,
           std::uint32_t value) {
  for (std::size_t index = 0; index < width; ++index) {
    bytes[at + index] = static_cast<std::byte>(value >> (kByteBits * index));
  }
}

// One pair at 0x20: a 48-tick note and finish, no second voice. The last
// byte is unused and must survive exclusively in the offline layout.
std::vector<std::byte> Sound() {
  std::vector<std::byte> bytes(40);
  Write(bytes, 0, kWordBytes, 0x4F414B41);
  Write(bytes, 4, kWordBytes, 1);
  Write(bytes, 0x20, kWordBytes, 0xFFFF0000);
  bytes[36] = std::byte{2};
  bytes[37] = std::byte{0xA0};
  bytes[39] = std::byte{0x5A};
  return bytes;
}

content::EffectDocument OriginalSample() {
  auto sample = Sample();
  sample.package.sound_sequences.reset();
  sample.package.sound_programs =
      std::vector<content::EffectSoundProgram>{std::nullopt, Sound()};
  return sample;
}

// Block `type`'s payload: its offset and size.
struct BlockAt {
  std::size_t payload = 0;
  std::size_t bytes = 0;
};
std::optional<BlockAt> FindBlock(std::span<const std::byte> package,
                                 std::uint32_t type) {
  std::size_t at = 0;
  while (at + kWordBytes <= package.size()) {
    const std::uint32_t meta = Read(package, at, kWordBytes);
    const std::size_t size = meta & kBlockSizeMask;
    if ((meta >> kBlockTypeShift) == 0 || size < kWordBytes) break;
    if ((meta >> kBlockTypeShift) == type) {
      return BlockAt{.payload = at + kWordBytes, .bytes = size - kWordBytes};
    }
    at += size;
  }
  return std::nullopt;
}

std::vector<std::byte> Canonical(const content::EffectPackage& package) {
  auto bytes =
      content::EncodeEffectPackage(package, nullptr, NoStream, "sample");
  INFO((bytes ? std::string() : bytes.error()));
  REQUIRE(bytes);
  if (!bytes) return {};
  return *std::move(bytes);
}

const content::EffectTextureBinding* BindingOf(
    const content::EffectPackage& package) {
  const content::EffectTextureBinding& binding = package.texture_binding;
  return binding.pages.empty() && !binding.palette ? nullptr : &binding;
}

// The original encoding holds no behaviors: the extractor names them from
// EFFPURGE.BIN, so a decode takes the reference's.
std::expected<content::DecodedEffectPackage, std::string> DecodeLike(
    std::span<const std::byte> bytes, const content::EffectPackage& reference,
    std::string_view where) {
  auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(reference), where);
  if (decoded) decoded->package.behaviors = reference.behaviors;
  return decoded;
}

std::string DecodeRefusal(std::span<const std::byte> bytes,
                          const content::EffectPackage& sample) {
  const auto decoded = DecodeLike(bytes, sample, "sample");
  return decoded ? std::string() : decoded.error();
}

std::string ValidationRefusal(const content::EffectPackage& package) {
  const auto valid = content::ValidateEffectPackage(package, "sample");
  return valid ? std::string() : valid.error();
}

const content::DataStore& ExtractedStore() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  return VS::test_support::ExtractedSharedStore(*models);
}

// Copies the effect folder and the executable the actions come from into
// `root`, listing them at their original sectors (the texture binding finds
// files by extent), with the converted streams the packages name.
void WriteEffectSources(const VS::test_support::ScratchDataRoot& root,
                        const content::DataStore& extracted) {
  const std::filesystem::path streams =
      extracted.Root() / "audio" / "streams" / "akao";
  for (const auto& stream : std::filesystem::directory_iterator(streams)) {
    const std::string id = stream.path().filename().string();
    root.Write(content::AudioStreamFile(id),
               ReadTestFile(stream.path() / "stream.json"));
  }
  std::string listing = "lba\tsize\tform\tpath\n";
  for (const content::DataStore::Entry& entry : extracted.Entries()) {
    if (!entry.path.starts_with("EFFECT/") &&
        entry.path != content::kActionSource) {
      continue;
    }
    const auto bytes = ReadTestFile(extracted.Root() / "disc" / entry.path);
    root.Write(std::format("disc/{}", entry.path), bytes);
    listing +=
        std::format("{}\t{}\traw\t{}\n", entry.lba, entry.size, entry.path);
  }
  root.Write(content::DataStore::ManifestName, listing);
}

// The original package the effect came from.
std::optional<std::vector<std::byte>> OriginalOf(
    const content::DataStore& store, const content::EffectDocument& effect) {
  REQUIRE(effect.origin);
  if (!effect.origin) return std::nullopt;
  const auto* source = store.Find(effect.origin->source);
  REQUIRE(source != nullptr);
  if (source == nullptr) return std::nullopt;
  const auto original = store.ReadAll(*source);
  REQUIRE(original);
  if (!original) return std::nullopt;
  const auto bytes = std::as_bytes(std::span(*original));
  return std::vector<std::byte>(bytes.begin(), bytes.end());
}

// The original decodes to the document and its import.
void CheckDecodes(std::span<const std::byte> bytes,
                  const content::EffectDocument& effect,
                  const content::EffectPackageImport& import,
                  const content::ImageFileReader& files) {
  const auto decoded = DecodeLike(bytes, effect.package, effect.id);
  REQUIRE(decoded);
  if (!decoded) return;
  REQUIRE_FALSE(effect.package.sound_programs);
  auto expected = effect.package;
  if (expected.sound_sequences) {
    auto& raw = expected.sound_programs.emplace();
    for (const auto& slot : *expected.sound_sequences) {
      if (!slot) {
        raw.emplace_back();
        continue;
      }
      REQUIRE(slot->sequence);
      CHECK(slot->id ==
            std::format("sequence.sfx.{}.sound-{}", effect.id, raw.size()));
      raw.emplace_back(Required(content::RebuildEmbeddedAudio(files, *slot)));
    }
    expected.sound_sequences.reset();
  }
  CHECK(decoded->package == expected);
  CHECK(decoded->import == import);
}

// The effect decodes from its original to the document and import, and the
// document, import and original stream bytes rebuild the original.
void CheckRebuildsDisc(const content::DataStore& store,
                       const content::ImageFileReader& files,
                       const content::EffectDocument& effect) {
  const auto original = OriginalOf(store, effect);
  const auto import_text = files(content::EffectImportPath(effect.id));
  REQUIRE(import_text);
  if (!original || !import_text) return;
  const std::span<const std::byte> bytes(*original);
  const auto import =
      content::ParseEffectImport(*import_text, effect.id, effect.id);
  REQUIRE(import);
  if (!import) return;
  CheckDecodes(bytes, effect, *import, files);
  const auto stream_block = FindBlock(bytes, kStreamBlock);
  const content::EffectStreamBytes stream = [&](std::string_view id)
      -> std::expected<std::vector<std::byte>, std::string> {
    if (!stream_block || effect.package.audio_stream != id) {
      return NoStream(id);
    }
    const auto payload =
        bytes.subspan(stream_block->payload, stream_block->bytes);
    return std::vector<std::byte>(payload.begin(), payload.end());
  };
  const auto rebuilt = content::EncodeEffectPackage(effect.package, &*import,
                                                    stream, effect.id, files);
  INFO((rebuilt ? std::string() : rebuilt.error()));
  REQUIRE(rebuilt);
  if (rebuilt) CHECK(std::ranges::equal(*rebuilt, bytes));
}

// A scratch root holding the effect sources, converted on request, and
// whether the runtime loads what it holds.
class EffectRoot {
 public:
  explicit EffectRoot(const content::DataStore& extracted)
      : extracted_(extracted), root_("effect-dependency") {
    WriteEffectSources(root_, extracted);
  }
  [[nodiscard]] const VS::test_support::ScratchDataRoot& Root() const {
    return root_;
  }
  [[nodiscard]] std::expected<VS::Extract::TableConversionReport, std::string>
  Convert(bool force) const {
    return VS::Extract::ConvertDiscEffects(root_.Root(), force);
  }
  [[nodiscard]] std::string Refusal() const {
    root_.Open();
    const auto* store = content::DataStore::Get();
    REQUIRE(store != nullptr);
    if (store == nullptr) return "no store";
    const auto loaded = content::LoadEffectPackages(*store);
    return loaded ? std::string() : loaded.error();
  }
  // Changes the executable the effect names come from.
  void ChangeActions(char mask) const {
    auto bytes =
        ReadTestFile(extracted_.Root() / "disc" / content::kActionSource);
    bytes.back() = static_cast<char>(bytes.back() ^ mask);
    root_.Write(std::format("disc/{}", content::kActionSource), bytes);
  }

 private:
  const content::DataStore& extracted_;
  VS::test_support::ScratchDataRoot root_;
};

// Each output records the binding table and the executable as dependencies.
void CheckDependencies(const EffectRoot& root) {
  const auto manifest = content::LoadConversionManifest(root.Root().Root());
  REQUIRE(manifest);
  REQUIRE(*manifest);
  if (!manifest || !*manifest) return;
  const auto* output = (*manifest)->Find("effect.recover-50-hp");
  REQUIRE(output != nullptr);
  if (output == nullptr) return;
  REQUIRE(output->dependencies.size() == 2);
  CHECK(output->dependencies[0].source == VS::Extract::kEffectPurgePath);
  CHECK(output->dependencies[1].source == content::kActionSource);
}

// The first run converts every package and the second none.
void CheckConvertsOnce(const EffectRoot& root) {
  const auto first = root.Convert(false);
  INFO((first ? std::string() : first.error()));
  REQUIRE(first);
  if (!first) return;
  CHECK(first->converted == kPackageCount);
  const auto second = root.Convert(false);
  REQUIRE(second);
  if (!second) return;
  CHECK(second->converted == 0);
  CHECK(second->unchanged == kPackageCount);
  CheckDependencies(root);
  CHECK(root.Refusal().empty());
}

// A changed dependency makes the outputs stale; the rerun keeps an authored
// edit unless forced.
void CheckStaleRerun(const EffectRoot& root, const std::string& path) {
  root.ChangeActions(1);
  CHECK(root.Refusal().contains(
      std::format("stale p-json dependency {}", content::kActionSource)));
  REQUIRE(root.Convert(false));
  const std::filesystem::path file = root.Root().Root() / path;
  const std::string edited = ReplacedOnce(
      ReadTestFile(file), R"("track_count": 1)", R"("track_count": 2)");
  root.Root().Write(path, edited);
  root.ChangeActions(2);
  const auto kept = root.Convert(false);
  REQUIRE_FALSE(kept);
  if (!kept) CHECK(kept.error().contains("--force"));
  CHECK(ReadTestFile(file) == edited);
  REQUIRE(root.Convert(true));
  CHECK(ReadTestFile(file) != edited);
  CHECK(root.Refusal().empty());
}

// The runtime refuses an effect whose stream or binding table is missing.
void CheckMissingInputs(const EffectRoot& root, const std::string& path) {
  const std::string text = ReadTestFile(root.Root().Root() / path);
  const auto effect = content::ParseEffectDocument(Bytes(text), path);
  REQUIRE(effect);
  if (!effect) return;
  REQUIRE(effect->package.audio_stream);
  if (effect->package.audio_stream) {
    const std::string& stream = *effect->package.audio_stream;
    std::filesystem::remove(root.Root().Root() /
                            content::AudioStreamFile(stream));
    CHECK(root.Refusal().contains(
        std::format("audio stream {} is not converted", stream)));
  }
  std::filesystem::remove(root.Root().Root() / "disc" /
                          std::string(VS::Extract::kEffectPurgePath));
  CHECK(root.Refusal().contains("EFFPURGE.BIN"));
}
}  // namespace

TEST_CASE("Effect packages round trip through JSON and the original encoding",
          "[effect-package]") {
  const auto document = Sample();
  CHECK(content::FormatEffectDocument(document) == Document());
  const auto sample = OriginalSample();
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto decoded = DecodeLike(bytes, sample.package, "sample");
  INFO((decoded ? std::string() : decoded.error()));
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->package == sample.package);
  CHECK(decoded->import.bytes == bytes.size());
  CHECK(decoded->import.block_sizes.empty());
  CHECK(decoded->import.patches.empty());
  const extract::EffectPackageBinding binding{
      .textures = sample.package.texture_binding,
      .behaviors = sample.package.behaviors};
  const auto converted = Required(extract::ConvertEffectPackage(
      {.path = "EFFECT/E900.P", .bytes = bytes}, sample.id, &binding));
  CHECK(converted.document.package == document.package);
  const auto read = content::FileListReader(converted.audio_files);
  CheckDecodes(bytes, converted.document, converted.import, read);
  CHECK_FALSE(content::EncodeEffectPackage(document.package, &converted.import,
                                           NoStream, sample.id));
  CHECK(Required(content::EncodeEffectPackage(
            document.package, &converted.import, NoStream, sample.id, read)) ==
        bytes);
}

TEST_CASE("Effect package imports round trip through their JSON",
          "[effect-package]") {
  const auto sample = OriginalSample();
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto decoded = DecodeLike(bytes, sample.package, "sample");
  REQUIRE(decoded);
  if (!decoded) return;
  const std::string import_text =
      content::FormatEffectImport(sample.id, decoded->import);
  const auto import =
      content::ParseEffectImport(Bytes(import_text), sample.id, "sample");
  REQUIRE(import);
  if (!import) return;
  CHECK(*import == decoded->import);
  const auto rebuilt = content::EncodeEffectPackage(sample.package, &*import,
                                                    NoStream, "sample");
  REQUIRE(rebuilt);
  if (rebuilt) CHECK(*rebuilt == bytes);
}

// A block longer than its typed form keeps its size and the bytes past the
// typed form in the import; the script stops after its last end.
TEST_CASE("Effect package imports keep what the typed form does not hold",
          "[effect-package]") {
  const auto sample = OriginalSample();
  std::vector<std::byte> bytes = Canonical(sample.package);
  const auto script = FindBlock(bytes, kScriptBlock);
  REQUIRE(script);
  if (!script) return;
  constexpr std::size_t kPadding = 2 * kWordBytes;
  constexpr std::byte kReserved{0x5A};
  const std::size_t end = script->payload + script->bytes;
  bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(end), kPadding,
               std::byte{});
  Write(bytes, script->payload - kWordBytes, kWordBytes,
        (kScriptBlock << kBlockTypeShift) |
            static_cast<std::uint32_t>(kWordBytes + script->bytes + kPadding));
  bytes[end + 1] = kReserved;
  const auto decoded = DecodeLike(bytes, sample.package, "sample");
  INFO((decoded ? std::string() : decoded.error()));
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->package == sample.package);
  CHECK(decoded->import.block_sizes ==
        std::vector{content::EffectBlockSize{
            .type = kScriptBlock,
            .bytes = static_cast<std::uint32_t>(script->bytes + kPadding)}});
  CHECK(decoded->import.patches ==
        std::vector{content::EffectBytePatch{
            .offset = static_cast<std::uint32_t>(end + 1),
            .bits = std::to_integer<std::uint8_t>(kReserved)}});
  const auto rebuilt = content::EncodeEffectPackage(
      decoded->package, &decoded->import, NoStream, "sample");
  REQUIRE(rebuilt);
  if (rebuilt) CHECK(*rebuilt == bytes);
}

TEST_CASE("Effect package decoding refuses malformed containers",
          "[effect-package]") {
  const auto sample = OriginalSample();
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto refusal = [&sample](const std::vector<std::byte>& changed) {
    return DecodeRefusal(changed, sample.package);
  };
  CHECK(refusal(bytes).empty());

  auto truncated = bytes;
  truncated.resize(bytes.size() - kWordBytes);
  CHECK(refusal(truncated).contains("no terminator"));

  auto odd = bytes;
  Write(odd, 0, kWordBytes,
        (Read(bytes, 0, kWordBytes) & ~kBlockSizeMask) | 6U);
  CHECK(refusal(odd).contains("has size 6"));

  auto repeated = bytes;
  const std::size_t second = Read(bytes, 0, kWordBytes) & kBlockSizeMask;
  Write(repeated, second, kWordBytes,
        (Read(bytes, 0, kWordBytes) & ~kBlockSizeMask) |
            (Read(bytes, second, kWordBytes) & kBlockSizeMask));
  CHECK(refusal(repeated).contains("unknown or out of order"));
}

TEST_CASE("Effect package decoding refuses layouts the typed form cannot hold",
          "[effect-package]") {
  const auto sample = OriginalSample();
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto refusal = [&sample](const std::vector<std::byte>& changed) {
    return DecodeRefusal(changed, sample.package);
  };
  const auto parameters = FindBlock(bytes, kParameterBlock);
  REQUIRE(parameters);
  if (parameters) {
    auto counted = bytes;
    counted[parameters->payload + kTransformCountAt] = std::byte{3};
    CHECK(refusal(counted).contains("block 9 counts 3 transforms"));
  }

  // The second timeline's particle track reads the idle track's keys: its
  // own keys and key offset differ from the typed form's layout.
  const auto timelines = FindBlock(bytes, kTimelineBlock);
  REQUIRE(timelines);
  if (timelines) {
    const std::size_t timeline =
        timelines->payload +
        Read(bytes, timelines->payload + kWordBytes + kHalfBytes, kHalfBytes);
    const std::size_t particle_keys = timeline + kWordBytes + kHalfBytes;
    const std::size_t idle_keys = particle_keys + kWordBytes;
    auto shared = bytes;
    Write(shared, particle_keys, kHalfBytes,
          Read(bytes, idle_keys, kHalfBytes));
    CHECK(refusal(shared).contains("differs from the typed form"));
  }
}

TEST_CASE("Effect packages refuse what the runtime cannot play",
          "[effect-package]") {
  const content::EffectDocument sample = Sample();
  CHECK(ValidationRefusal(sample.package).empty());

  constexpr std::size_t kYield = 8;
  auto past = sample.package;
  if (past.script && past.script->size() > kYield) {
    (*past.script)[kYield].operands[0] = 99;
  }
  CHECK(ValidationRefusal(past).contains("past the last instruction"));

  auto short_map = sample.package;
  if (short_map.parameters) short_map.parameters->timeline_map.resize(3);
  CHECK(ValidationRefusal(short_map).contains("2 or 4"));

  auto counted = sample.package;
  if (counted.parameters) counted.parameters->transform_count = 1;
  CHECK(ValidationRefusal(counted).contains("beside block 10"));

  auto curves = sample.package;
  if (curves.curves) curves.curves->resize(content::kEffectCurveBudget + 1);
  CHECK(ValidationRefusal(curves).contains("the budget is"));
}

// The sample with `edit` applied to its first particle emitter.
template <class Edit>
content::EffectPackage WithParticle(const content::EffectPackage& sample,
                                    Edit edit) {
  auto package = sample;
  if (package.particles && !package.particles->empty()) {
    edit(package.particles->front());
  }
  return package;
}

// The sample with `edit` applied to the first key of its first `Track`.
template <class Track, class Edit>
content::EffectPackage WithKey(const content::EffectPackage& sample,
                               Edit edit) {
  auto package = sample;
  if (!package.timelines) return package;
  for (content::EffectTimeline& timeline : *package.timelines) {
    for (content::EffectTrack& track : timeline.tracks) {
      auto* typed = std::get_if<Track>(&track);
      if (typed != nullptr && !typed->keys.empty()) {
        edit(typed->keys.front());
        return package;
      }
    }
  }
  return package;
}

TEST_CASE("Effect packages refuse references to entries they lack",
          "[effect-package]") {
  const content::EffectPackage sample = Sample().package;
  auto channel = WithParticle(sample, [](content::EffectParticle& particle) {
    particle.sprite_channel = 1;
  });
  CHECK(ValidationRefusal(channel).contains(
      "/particles/0/sprite_channel names sprite channel 1 of 1"));
  // Only listed originals' references stay, once each.
  channel.dangling_references = {"/particles/0/sprite_channel"};
  CHECK(ValidationRefusal(channel).empty());
  channel.dangling_references.emplace_back("/particles/0/sprite_channel");
  CHECK(
      ValidationRefusal(channel).contains("lists "
                                          "'/particles/0/sprite_channel' "
                                          "again"));
  auto stale = sample;
  stale.dangling_references = {"/particles/0/transform"};
  CHECK(ValidationRefusal(stale).contains("which is not a dangling reference"));

  CHECK(ValidationRefusal(WithParticle(sample, [](content::EffectParticle&
                                                      particle) {
          particle.transform = content::kEffectTransformBudget;
        })).contains("/particles/0/transform names transform slot 16 of 16"));
  CHECK(ValidationRefusal(WithParticle(sample,
                                       [](content::EffectParticle& particle) {
                                         particle.green_curve = 2;
                                       }))
            .contains("/particles/0/green_curve names curve 2 of 2"));
  auto hollow = sample;
  if (hollow.curves) hollow.curves->back().clear();
  CHECK(ValidationRefusal(hollow).contains(
      "/particles/0/red_curve names curve 1, which is empty"));
}

TEST_CASE("Effect particles name an attraction transform only to attract",
          "[effect-package]") {
  const content::EffectPackage sample = Sample().package;
  const auto attract = [](content::EffectAttractionTarget target) {
    return [target](content::EffectParticle& particle) {
      particle.attraction_target = target;
      particle.attraction_transform = content::kEffectTransformBudget;
    };
  };
  CHECK(ValidationRefusal(
            WithParticle(sample,
                         attract(content::EffectAttractionTarget::kOffset)))
            .empty());
  CHECK(ValidationRefusal(
            WithParticle(sample,
                         attract(content::EffectAttractionTarget::kTransform)))
            .contains("/particles/0/attraction_transform"));
}

TEST_CASE("Effect timelines and scripts refuse entries the package lacks",
          "[effect-package]") {
  const content::EffectPackage sample = Sample().package;
  CHECK(ValidationRefusal(
            WithKey<content::EffectParticleTrack>(
                sample,
                [](content::EffectParticleKey& key) { key.particle = 1; }))
            .contains("/timelines/0/tracks/0/keys/0/particle names particle "
                      "emitter 1 of 1"));
  CHECK(ValidationRefusal(WithKey<content::EffectSoundTrack>(
                              sample,
                              [](content::EffectSoundKey& key) {
                                key.transform = content::kEffectTransformBudget;
                              }))
            .contains("/timelines/0/tracks/1/keys/0/transform"));
  CHECK(ValidationRefusal(
            WithKey<content::EffectVibrationTrack>(
                sample,
                [](content::EffectVibrationKey& key) { key.pattern = 1; }))
            .contains("/timelines/0/tracks/4/keys/0/pattern names vibration "
                      "pattern 1 of 1"));
  CHECK(ValidationRefusal(
            WithKey<content::EffectShakeTrack>(
                sample, [](content::EffectShakeKey& key) { key.curve = 1; }))
            .contains("/timelines/0/tracks/6/keys/0/curve names vibration "
                      "pattern 1 of 1"));

  constexpr std::size_t kColourCurves = 13;
  auto colours = sample;
  if (colours.script && colours.script->size() > kColourCurves) {
    (*colours.script)[kColourCurves].operands[0] = 1;
  }
  CHECK(ValidationRefusal(colours).contains(
      "/script/13/particle names particle emitter 1 of 1"));
  auto mapped = sample;
  if (mapped.parameters) mapped.parameters->timeline_map[0] = 2;
  CHECK(ValidationRefusal(mapped).contains(
      "/parameters/timeline_map/0 names timeline 2 of 2"));

  // A block the package lacks is the previous package's: an alias.
  auto alias = WithKey<content::EffectParticleTrack>(
      sample, [](content::EffectParticleKey& key) { key.particle = 9; });
  alias.particles.reset();
  CHECK(ValidationRefusal(alias).empty());
}

TEST_CASE("Effect packages refuse budgets the runtime lacks",
          "[effect-package]") {
  const content::EffectPackage sample = Sample().package;
  auto many = sample;
  if (many.transforms) {
    many.transforms->resize(content::kEffectTransformBudget + 1);
  }
  CHECK(ValidationRefusal(many).contains("17 transforms; the budget is 16"));
  auto counted = sample;
  counted.transforms.reset();
  if (counted.parameters) {
    counted.parameters->transform_count = content::kEffectTransformBudget + 1;
  }
  CHECK(ValidationRefusal(counted).contains(
      "the parameters count 17 transforms"));

  auto slot = sample;
  if (!slot.texture_binding.pages.empty()) {
    slot.texture_binding.pages[0].slot = content::kEffectTexturePageSlots;
  }
  CHECK(ValidationRefusal(slot).contains("texture page slot 8 is past slot 7"));

  auto behaviors = sample;
  behaviors.behaviors.resize(content::kEffectBehaviorBudget + 1);
  CHECK(ValidationRefusal(behaviors).contains("9 behaviors; the budget is 8"));
  auto unnamed = sample;
  unnamed.behaviors.emplace_back(std::string());
  CHECK(ValidationRefusal(unnamed).contains("/behaviors/2 names no behavior"));
}

TEST_CASE("Effect sprites and sounds refuse what their package lacks",
          "[effect-package]") {
  const content::EffectPackage sample = Sample().package;
  auto page = sample;
  if (!page.texture_binding.pages.empty()) {
    page.texture_binding.pages[0].image = "image.effect.other";
  }
  CHECK(ValidationRefusal(page).contains(
      "/sprites/sprites/0/page samples image 'image.effect.sample_spark'"));
  auto palette = sample;
  palette.texture_binding.palette.reset();
  CHECK(ValidationRefusal(palette).contains("/sprites/sprites/0/palette"));
  auto frames = sample;
  if (frames.sprites && !frames.sprites->channels.empty()) {
    frames.sprites->channels[0].frames.back().count = 3;
  }
  CHECK(ValidationRefusal(frames).contains("draws sprites 1 to 4 of 3"));

  auto first = sample;
  if (first.sound_sequences) {
    first.sound_sequences->front() = first.sound_sequences->back();
  }
  CHECK(ValidationRefusal(first).contains("/sound_programs/0 must be null"));
  auto gap = sample;
  if (gap.sound_sequences) gap.sound_sequences->back().reset();
  CHECK(ValidationRefusal(gap).contains("/sound_programs/1 is null"));
  auto conflict = Sample();
  conflict.package.sound_programs = OriginalSample().package.sound_programs;
  CHECK(ValidationRefusal(conflict.package).contains("both raw and named"));
  CHECK(content::FormatEffectDocument(conflict).empty());
}

TEST_CASE("Effect documents refuse names and fields the format lacks",
          "[effect-package]") {
  const std::string text = Document();
  const auto parse = [](const std::string& changed) {
    const auto parsed = content::ParseEffectDocument(Bytes(changed), "sample");
    return parsed ? std::string() : parsed.error();
  };
  for (const auto* invalid : {"00112233aabbccdd", "sequence.music.theme",
                              "sequence.sfx../bad", "sequence.sfx."}) {
    CHECK(parse(ReplacedOnce(text, "sequence.sfx.effect.sample-spark.sound-1",
                             invalid))
              .contains("/sound_programs/1"));
  }
  CHECK_FALSE(parse(ReplacedOnce(text, R"("target": "label-9")",
                                 R"("target": "label-99")"))
                  .empty());
  CHECK_FALSE(
      parse(ReplacedOnce(text, R"("blend": "add")", R"("blend": "glow")"))
          .empty());
  CHECK_FALSE(parse(ReplacedOnce(text, R"("op": "tick_particles")",
                                 R"("op": "tick_sparkles")"))
                  .empty());
  CHECK_FALSE(parse(ReplacedOnce(text, R"("transform_count": null)",
                                 R"("transform_count": 1)"))
                  .empty());
}

TEST_CASE("Committed effect package schema matches the authoring contract",
          "[effect-package]") {
  auto schema = ReadTestFile(
      "Native\\Content\\schemas\\effects\\effect-package.schema.json");
  std::erase(schema, '\r');
  CHECK(schema == content::FormatEffectPackageSchema());
}

TEST_CASE("Effect package catalogs refuse two effects from one file",
          "[effect-package]") {
  const content::EffectDocument sample = Sample();
  auto other = sample;
  other.id = "effect.sample-other";
  const auto twice = content::EffectPackageCatalog::Build({sample, other});
  REQUIRE_FALSE(twice);
  if (!twice) CHECK(twice.error().contains("EFFECT/E900.P"));
  auto renamed = other;
  renamed.origin.reset();
  const auto catalog = content::EffectPackageCatalog::Build({renamed, sample});
  REQUIRE(catalog);
  if (!catalog) return;
  CHECK(catalog->Find("effect.sample-spark") == &catalog->Effects()[1]);
  CHECK(catalog->FindPackage(900) == &catalog->Effects()[1]);
  CHECK(catalog->Find("effect.missing") == nullptr);
  CHECK_FALSE(content::EffectPackageCatalog::Build({sample, sample}));
}

namespace {
constexpr std::string_view kPreviousReport = "effect.untitled-207";
constexpr std::string_view kReport = "effect.scene-hostage-report-actions";

void WriteReportEffect(const ScratchDataRoot& root) {
  content::ConversionManifest manifest;
  constexpr auto kConverter = content::kEffectPackageConverter;
  manifest.converters.emplace(kConverter.name, kConverter.version);
  auto& owner = manifest.outputs.emplace_back();
  owner.id = kPreviousReport;
  owner.source = "EFFECT/E207.P";
  owner.source_sha256 = std::string(64, '0');
  owner.converter = kConverter.name;
  owner.files = {content::EffectPath(owner.id),
                 content::EffectImportPath(owner.id)};
  auto doc = Required(content::ParseJsonText(Bytes(Document()), "report"));
  doc["id"] = owner.id;
  doc["source"] = owner.source;
  doc["display_name"] = "Edited effect.untitled-207";
  root.Write(owner.files.front(), content::FormatJsonText(doc) + "\n");
  root.Write(owner.files.back(), content::FormatEffectImport(owner.id, {}));
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
}
}  // namespace

TEST_CASE("Scene effect migration refuses unregistered destinations",
          "[effect-package][effect-authoring]") {
  const ScratchDataRoot root("scene-effect");
  WriteReportEffect(root);
  const auto target = content::EffectPath(kReport);
  root.Write(target, "unregistered");
  const auto before = ReadTestFile(root.Root() / "manifest.json");
  CHECK_FALSE(extract::UpgradeSceneEffectIds(root.Root()));
  CHECK(ReadTestFile(root.Root() / "manifest.json") == before);
  CHECK(ReadTestFile(root.Root() / target) == "unregistered");
}

TEST_CASE(
    "Scene effect migration keeps labels and never publishes a second package",
    "[effect-package][effect-authoring]") {
  const ScratchDataRoot root("scene-effect");
  WriteReportEffect(root);
  REQUIRE(Required(extract::UpgradeSceneEffectIds(root.Root())) > 0);
  const auto target = content::EffectPath(kReport);
  const auto text = ReadTestFile(root.Root() / target);
  CHECK(Required(content::ParseJsonText(Bytes(text), target))
            .at("display_name") == "Edited effect.untitled-207");
  const auto manifest = Required(content::LoadConversionManifest(root.Root()));
  if (!manifest) FAIL("missing scene effect manifest");
  const auto ids = Required(content::PublishedEffectIds(*manifest));
  CHECK(ids.NumberOf(kReport) == 207);
  CHECK_FALSE(ids.NumberOf(kPreviousReport));
  CHECK(Required(extract::UpgradeSceneEffectIds(root.Root())) == 0);
}

TEST_CASE("Surface edits keep labels, authored bindings and preview references",
          "[effect-package][effect-authoring]") {
  const extract::EffectImageRoles roles{
      {"image.effect.e000_0", "image.effect.resident.page-0"},
      {"image.effect.e000_0.palette", "image.effect.resident.palette"},
  };
  const auto text = Bytes(R"({
    "id":"image.effect.e000_0","display_name":"image.effect.e000_0",
    "provenance":{"preview_palette":{"image":"image.effect.e000_0.palette"}}
  })");
  content::ImageFile file{"page.image.json", {text.begin(), text.end()}};
  CHECK_FALSE(extract::NameEffectImages(file, "image.effect.other", roles));
  REQUIRE(
      Required(extract::NameEffectImages(file, "image.effect.e000_0", roles)));
  const auto json = Required(content::ParseJsonText(file.bytes, file.name));
  CHECK(json.at("display_name") == "image.effect.e000_0");
  CHECK(json.at("provenance").at("preview_palette").at("image") ==
        "image.effect.resident.palette");
  CHECK_FALSE(Required(
      extract::NameEffectImages(file, "image.effect.resident.page-0", roles)));
  const auto sample = Document();
  const auto bytes = Bytes(sample);
  content::ImageFile edited{"sample.json", {bytes.begin(), bytes.end()}};
  CHECK_FALSE(Required(extract::NameEffectImages(edited, Sample().id, roles)));
}

TEST_CASE("Shared effect pages keep both source names as direct aliases",
          "[effect-package][effect-authoring]") {
  extract::ConverterBatch batch{};
  batch.name = extract::kFbtTextureConverterName;
  auto& page = batch.outputs.emplace_back();
  page.source = "EFFECT/E017_1.FBT";
  page.id = "image.effect.e017_1";
  page.alias_of = "image.effect.e013_1";
  const extract::EffectImageRoles roles{
      {"image.effect.e017_1", "image.effect.curse-panel.page-1"},
      {"image.effect.e013_1", "image.effect.poison-panel.page-1"},
  };
  REQUIRE(extract::NameEffectOutputs(batch, roles));
  REQUIRE(batch.outputs.size() == 2);
  CHECK(batch.outputs.front().id == "image.effect.curse-panel.page-1");
  CHECK(batch.outputs.back().id == "image.effect.e017_1");
  for (const auto& output : batch.outputs) {
    CHECK(output.alias_of == "image.effect.poison-panel.page-1");
    CHECK(output.source == "EFFECT/E017_1.FBT");
    CHECK(output.files.empty());
  }
}

TEST_CASE("Effect conversion records a root without packages",
          "[effect-package]") {
  const VS::test_support::ScratchDataRoot root("effect-empty");
  root.Write(content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
  const auto report = VS::Extract::ConvertDiscEffects(root.Root(), false);
  INFO((report ? std::string() : report.error()));
  REQUIRE(report);
  if (!report) return;
  CHECK(report->converted == 0);
  const auto manifest = content::LoadConversionManifest(root.Root());
  REQUIRE(manifest);
  REQUIRE(*manifest);
  if (!manifest || !*manifest) return;
  CHECK(
      (*manifest)->converters.contains(content::kEffectPackageConverter.name));
  CHECK((*manifest)->outputs.empty());
}

namespace {
constexpr std::string_view kResident = "effect.resident";
constexpr std::string_view kFirst = "sequence.sfx.effect.resident.sound-1";
constexpr std::string_view kSecond = "sequence.sfx.effect.resident.sound-2";

// The resident alone, with two identical but independently editable slots
// and an EFFPURGE table listing neither textures nor renderer entry points.
void WriteSoundSources(const ScratchDataRoot& root) {
  content::EffectPackage package;
  package.sound_programs =
      std::vector<content::EffectSoundProgram>{std::nullopt, Sound(), Sound()};
  const auto bytes = Canonical(package);
  std::vector<std::byte> purge(17264);
  for (std::size_t i = 0; i < 400; ++i) {
    Write(purge, 0x363C + i * kHalfBytes, kHalfBytes,
          extract::kEffectEntryPointCount);
  }
  root.Write("disc/EFFECT/E000.P",
             {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  root.Write("disc/EFFECT/EFFPURGE.BIN",
             {reinterpret_cast<const char*>(purge.data()), purge.size()});
  root.Write(content::DataStore::ManifestName,
             std::format("lba\tsize\tform\tpath\n1\t{}\traw\tEFFECT/E000.P\n"
                         "2\t{}\traw\tEFFECT/EFFPURGE.BIN\n",
                         bytes.size(), purge.size()));
}

content::ConversionManifest SoundManifest(const ScratchDataRoot& root) {
  auto manifest = Required(content::LoadConversionManifest(root.Root()));
  REQUIRE(manifest.has_value());
  REQUIRE(manifest->outputs.size() == 1);
  return std::move(*manifest);
}

content::AudioSequenceOwner FirstSound(const content::EffectDocument& effect) {
  REQUIRE_FALSE(effect.package.sound_programs);
  const auto& sounds = effect.package.sound_sequences.value();
  REQUIRE(sounds.size() == 3);
  REQUIRE_FALSE(sounds.front());
  const auto& slot = sounds.at(1).value();
  REQUIRE(slot.sequence != nullptr);
  return slot.sequence;
}

// Restore the previous converter's owned files and manifest, including an
// authored renderer slot and label which do not come from the disc.
void LegacySounds(const ScratchDataRoot& root) {
  WriteSoundSources(root);
  REQUIRE(Required(extract::ConvertDiscEffects(root.Root(), false)).converted ==
          1);
  auto manifest = SoundManifest(root);
  auto& output = manifest.outputs.front();
  manifest.converters.at(output.converter) = 4;
  for (const auto& path : output.files) {
    if (path.starts_with("audio/")) std::filesystem::remove(root.Root() / path);
  }
  std::erase_if(output.files, [](const std::string& path) {
    return path.starts_with("audio/");
  });
  const auto schema_path = content::kEffectPackageSchemaPath;
  auto schema = Required(content::ParseJsonText(
      Bytes(ReadTestFile(root.Root() / schema_path)), schema_path));
  auto& bank = schema.at("$defs")
                   .at("effect_package")
                   .at("properties")
                   .at("sound_programs")
                   .at("anyOf")
                   .at(1);
  bank.erase("prefixItems");
  bank.erase("minItems");
  auto alternatives = content::JsonDocument::array();
  alternatives.push_back({{"type", "null"}});
  alternatives.push_back({{"type", "string"}, {"pattern", "^([0-9a-f]{2})*$"}});
  bank["items"] = {{"anyOf", std::move(alternatives)}};
  root.Write(schema_path, content::FormatJsonText(schema) + "\n");
  const auto path = content::EffectPath(kResident);
  auto json = Required(
      content::ParseJsonText(Bytes(ReadTestFile(root.Root() / path)), path));
  json["display_name"] = "Edited resident";
  json["package"]["behaviors"] = content::JsonDocument::array({nullptr});
  const auto hex = extract::source_bytes::Hex(Sound());
  json["package"]["sound_programs"] = {nullptr, hex, hex};
  root.Write(path, content::FormatJsonText(json) + "\n");
  REQUIRE(extract::WriteConversionManifest(root.Root(), manifest));
}
}  // namespace

TEST_CASE("Effect sounds load edited tracks without reading offline layouts",
          "[effect-package][effect-sounds]") {
  const ScratchDataRoot root("effect-sounds");
  WriteSoundSources(root);
  const auto publish = [&] {
    return extract::ConvertDiscEffects(root.Root(), false);
  };
  CHECK(Required(publish()).converted == 1);
  const auto manifest = SoundManifest(root);
  const auto& owner = manifest.outputs.front();
  CHECK(owner.id == kResident);
  for (const auto id : {kFirst, kSecond}) {
    CHECK(std::ranges::contains(owner.files, content::EmbeddedAudioPath(id)));
    CHECK(std::ranges::contains(owner.files,
                                content::EmbeddedAudioImportPath(id)));
  }
  root.Open();
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto initial =
      FirstSound(*Required(content::LoadEffectPackage(*store, 0)));
  const auto path = content::EmbeddedAudioPath(kFirst);
  const auto edit = ReplacedOnce(ReadTestFile(root.Root() / path),
                                 R"("ticks": 48)", R"("ticks": 700)");
  root.Write(path, edit);
  const auto before = ReadTestFile(root.Root() / "manifest.json");
  CHECK(Required(publish()).unchanged == 1);
  CHECK(ReadTestFile(root.Root() / "manifest.json") == before);
  CHECK(ReadTestFile(root.Root() / path) == edit);

  const auto import_path = content::EmbeddedAudioImportPath(kFirst);
  const auto layout = ReadTestFile(root.Root() / import_path);
  root.Write(import_path, "offline only");
  const auto edited = Required(content::LoadEffectPackage(*store, 0));
  CHECK(FirstSound(*edited)->program.events.at(0).ticks == 700);
  CHECK(initial->program.events.at(0).ticks == 48);
  CHECK_FALSE(content::EncodeEffectPackage(
      edited->package, nullptr, NoStream, edited->id,
      content::DirectoryFileReader(root.Root())));
  root.Write(import_path, layout);

  const auto document = content::EffectPath(kResident);
  const auto original = ReadTestFile(root.Root() / document);
  root.Write(document, ReplacedOnce(original, kFirst, kSecond));
  const auto catalog = Required(content::LoadEffectPackages(*store));
  CHECK(FirstSound(catalog->Effects().front())->id == kSecond);
  root.Write(document, original);
  auto bank = Required(content::ParseJsonText(Bytes(edit), path));
  bank.at("sounds").push_back(nullptr);
  root.Write(path, content::FormatJsonText(bank));
  CHECK_FALSE(content::LoadEffectPackage(*store, 0));
  root.Write(path, ReplacedOnce(edit, kFirst, kSecond));
  CHECK_FALSE(content::LoadEffectPackage(*store, 0));
  CHECK_FALSE(publish());
  root.Write(path, edit);
  std::filesystem::remove(root.Root() / import_path);
  CHECK_FALSE(publish());
  CHECK(ReadTestFile(root.Root() / path) == edit);
  CHECK(ReadTestFile(root.Root() / "manifest.json") == before);
}

TEST_CASE("Effect upgrades preserve authored fields or refuse before writing",
          "[effect-package][effect-sounds]") {
  const ScratchDataRoot root("effect-sound-upgrade");
  LegacySounds(root);
  const auto path = content::EffectPath(kResident);
  const auto first = content::EmbeddedAudioPath(kFirst);
  const auto before = ReadTestFile(root.Root() / "manifest.json");
  const auto publish = [&](bool force) {
    return extract::ConvertDiscEffects(root.Root(), force);
  };
  SECTION("unchanged sounds, edited document") {
    CHECK(Required(publish(false)).converted == 1);
    const auto text = ReadTestFile(root.Root() / path);
    CHECK(text.contains("Edited resident"));
    CHECK(text.contains(kFirst));
    CHECK_FALSE(text.contains(extract::source_bytes::Hex(Sound())));
    root.Open();
    const auto* store = content::DataStore::Get();
    REQUIRE(store != nullptr);
    const auto effect = Required(content::LoadEffectPackage(*store, 0));
    CHECK(effect->package.behaviors.size() == 1);
    CHECK(FirstSound(*effect)->id == kFirst);
    CHECK(Required(publish(false)).unchanged == 1);
    CHECK(ReadTestFile(root.Root() / path) == text);
    return;
  }
  SECTION("an edited legacy slot") {
    const auto edited = ReplacedOnce(ReadTestFile(root.Root() / path),
                                     extract::source_bytes::Hex(Sound()), "aa");
    root.Write(path, edited);
    CHECK_FALSE(publish(false));
    CHECK(ReadTestFile(root.Root() / path) == edited);
    CHECK_FALSE(std::filesystem::exists(root.Root() / first));
  }
  SECTION("an existing unowned sequence") {
    root.Write(first, "other author");
    CHECK_FALSE(publish(false));
    CHECK_FALSE(publish(true));
    CHECK(ReadTestFile(root.Root() / first) == "other author");
  }
  CHECK(ReadTestFile(root.Root() / "manifest.json") == before);
}

TEST_CASE("Converted effect packages load and rebuild their disc files",
          "[effect-package][extract]") {
  const auto& store = ExtractedStore();
  const auto effects = content::LoadEffectPackages(store);
  INFO((effects ? std::string() : effects.error()));
  REQUIRE(effects);
  if (!effects) return;
  const content::EffectPackageCatalog& catalog = **effects;
  REQUIRE(catalog.Effects().size() == kPackageCount);
  const auto files = content::DirectoryFileReader(store.Root());
  for (const content::EffectDocument& effect : catalog.Effects()) {
    INFO(effect.id);
    CheckRebuildsDisc(store, files, effect);
  }
  const content::EffectDocument* resident = catalog.Find("effect.resident");
  REQUIRE(resident != nullptr);
  CHECK(catalog.FindPackage(0) == resident);
  const content::EffectDocument* recover = catalog.Find("effect.recover-50-hp");
  REQUIRE(recover != nullptr);
  CHECK(catalog.FindPackage(kRecoverPackage) == recover);
  // The originals' own dangling references, which their documents list.
  std::vector<std::string> dangling;
  for (const content::EffectDocument& effect : catalog.Effects()) {
    for (const std::string& pointer : effect.package.dangling_references) {
      dangling.push_back(effect.id + pointer);
    }
  }
  std::ranges::sort(dangling);
  CHECK(std::ranges::equal(dangling, kOriginalDangling));
}

// An effect output records the binding table and the executable its name
// comes from: changing either makes the runtime refuse the packages until the
// converter runs again, which replaces unedited files and keeps authored
// edits unless forced.
TEST_CASE("Effect outputs go stale with the files they are named from",
          "[effect-package][extract]") {
  const EffectRoot root(ExtractedStore());
  const std::string path = content::EffectPath("effect.recover-50-hp");
  CheckConvertsOnce(root);
  CheckStaleRerun(root, path);
  CheckMissingInputs(root, path);
}
