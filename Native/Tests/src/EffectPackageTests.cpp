#include <algorithm>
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
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActionCatalog.hpp"
#include "Content/AudioStream.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/ImageFiles.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
using VS::test_support::ReadTestFile;
using VS::test_support::ReplacedOnce;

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

std::string DecodeRefusal(std::span<const std::byte> bytes,
                          const content::EffectPackage& sample) {
  const auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(sample), "sample");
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
                  const content::EffectPackageImport& import) {
  const auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(effect.package), effect.id);
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->package == effect.package);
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
  CheckDecodes(bytes, effect, *import);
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
  const auto rebuilt =
      content::EncodeEffectPackage(effect.package, &*import, stream, effect.id);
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
  const std::string text = Document();
  const content::EffectDocument sample = Sample();
  CHECK(content::FormatEffectDocument(sample) == text);
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(sample.package), "sample");
  INFO((decoded ? std::string() : decoded.error()));
  REQUIRE(decoded);
  if (!decoded) return;
  CHECK(decoded->package == sample.package);
  CHECK(decoded->import.bytes == bytes.size());
  CHECK(decoded->import.block_sizes.empty());
  CHECK(decoded->import.patches.empty());
}

TEST_CASE("Effect package imports round trip through their JSON",
          "[effect-package]") {
  const content::EffectDocument sample = Sample();
  const std::vector<std::byte> bytes = Canonical(sample.package);
  const auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(sample.package), "sample");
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
  const content::EffectDocument sample = Sample();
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
  const auto decoded =
      content::DecodeEffectPackage(bytes, BindingOf(sample.package), "sample");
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
  const content::EffectDocument sample = Sample();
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
  const content::EffectDocument sample = Sample();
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

TEST_CASE("Effect documents refuse names and fields the format lacks",
          "[effect-package]") {
  const std::string text = Document();
  const auto parse = [](const std::string& changed) {
    const auto parsed = content::ParseEffectDocument(Bytes(changed), "sample");
    return parsed ? std::string() : parsed.error();
  };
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
