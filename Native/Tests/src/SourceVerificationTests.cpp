#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/SourceStampCache.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Platform/AtomicFile.hpp"
#include "Platform/Paths.hpp"
#include "Platform/Sha256.hpp"
#include "TestSupport/ModelFixtures.hpp"

namespace {
namespace content = VS::Content;
namespace fs = std::filesystem;
using VS::test_support::ModelRoot;
constexpr std::string_view kSource = "TEST.TIM";

std::vector<VS::Extract::SourceFile> Sources() {
  return {{.path = std::string(kSource),
           .bytes = {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}}}};
}

void Write(const fs::path& path, std::string_view text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  REQUIRE(file.good());
}

std::string Read(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

void Prepare(const ModelRoot& root,
             std::vector<content::SourceDependency> dependencies = {}) {
  content::ConversionManifest manifest;
  for (const auto& converter : content::kRequiredConverters) {
    manifest.converters.emplace(converter.name, converter.version);
  }
  const auto source = Sources().front();
  manifest.outputs.push_back(
      {.id = "image.test",
       .source = std::string(kSource),
       .source_sha256 = VS::Core::Sha256Hex(source.bytes),
       .converter = "tim-png",
       .files = {"test.png"},
       .dependencies = std::move(dependencies),
       .unreferenced = false,
       .note = {},
       .alias_of = {}});
  Write(root.Root() / "test.png", "declared output");
  const auto written =
      VS::Extract::WriteConversionManifest(root.Root(), manifest);
  if (!written) FAIL(written.error());
  const auto opened = content::DataStore::Open(root.Root());
  if (!opened) FAIL(opened.error());
}

fs::path CacheFile(const ModelRoot& root) {
  return root.Root() / ".cache" / "source-verification.json";
}

content::SourceVerificationStats Verify(content::SourceVerification mode) {
  content::SourceVerificationStats statistics;
  const auto checked =
      content::DataStore::Get()->RequireConversions(mode, &statistics);
  if (!checked) FAIL(checked.error());
  return statistics;
}

std::vector<VS::Extract::SourceFile> SharedSources() {
  auto sources = Sources();
  sources.push_back({.path = "ALIAS.TIM", .bytes = sources.front().bytes});
  sources.push_back({.path = "DEPENDENCY.BIN", .bytes = sources.front().bytes});
  return sources;
}

void PrepareSharedOutputs(const ModelRoot& root) {
  Prepare(root,
          {{.source = "DEPENDENCY.BIN",
            .source_sha256 = VS::Core::Sha256Hex(Sources().front().bytes)}});
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("missing shared-source manifest");
  auto alias = (**manifest).outputs.front();
  alias.id = "image.alias";
  alias.source = "ALIAS.TIM";
  alias.files.clear();
  alias.alias_of = "image.test";
  (**manifest).outputs.push_back(std::move(alias));
  std::ranges::sort((**manifest).outputs, {}, &content::ConversionOutput::id);
  REQUIRE(VS::Extract::WriteConversionManifest(root.Root(), **manifest));
  REQUIRE(content::DataStore::Open(root.Root()));
}

constexpr std::array<content::ConversionRequirement, 3> kSharedRequirements{{
    {"image.alias", {"tim-png", 2}},
    {"image.test", {"tim-png", 2}},
    {"image.alias", {"tim-png", 2}},
}};
}  // namespace

TEST_CASE("System SHA-256 preserves source bytes and portable digests",
          "[source-verification][sha256]") {
  const std::size_t size =
      GENERATE(0, 1, 55, 56, 63, 64, 65, 1048575, 1048576, 1048577, 2097169);
  std::vector<std::byte> bytes(size);
  for (std::size_t at = 0; at < bytes.size(); ++at) {
    bytes.at(at) = static_cast<std::byte>(at % 251);
  }
  const auto original = bytes;
  const auto expected = VS::Core::Sha256Of(bytes);
  const auto actual = VS::Platform::Sha256Of(bytes);
  if (!actual) FAIL(actual.error());
  CHECK(*actual == expected);
  CHECK(bytes == original);
}

TEST_CASE("Stable-ID batches hash shared sources once without retaining trust",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(SharedSources());
  PrepareSharedOutputs(root);
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("missing shared-source store");
  content::SourceVerificationStats statistics;
  REQUIRE(store->RequireConversionOutputs(kSharedRequirements, &statistics));
  CHECK(statistics.files_hashed == 3);
  CHECK(statistics.bytes_hashed == 12);
  CHECK(statistics.cache_hits == 0);
  REQUIRE(store->RequireConversionOutputs(kSharedRequirements, &statistics));
  CHECK(statistics.files_hashed == 3);
  CHECK(statistics.bytes_hashed == 12);
  CHECK_FALSE(fs::exists(CacheFile(root)));
}

TEST_CASE("Stable-ID batches refuse edited and missing shared sources",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(SharedSources());
  PrepareSharedOutputs(root);
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("missing shared-source store");
  REQUIRE(store->RequireConversionOutputs(kSharedRequirements));
  const auto selected = GENERATE("TEST.TIM", "ALIAS.TIM", "DEPENDENCY.BIN");
  const auto path = root.Root() / "disc" / selected;
  const auto original = Read(path);
  const auto stamp = fs::last_write_time(path);
  SECTION("missing") { REQUIRE(fs::remove(path)); }
  SECTION("edited without metadata change") {
    Write(path, "EDIT");
    fs::last_write_time(path, stamp);
    CHECK(fs::file_size(path) == original.size());
  }
  const auto refused = store->RequireConversionOutputs(kSharedRequirements);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(selected));
  Write(path, original);
  fs::last_write_time(path, stamp);
  CHECK(store->RequireConversionOutputs(kSharedRequirements).has_value());
}

TEST_CASE("Stable-ID batches validate later request identities and converters",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(SharedSources());
  PrepareSharedOutputs(root);
  const auto* store = content::DataStore::Get();
  if (store == nullptr) FAIL("missing shared-source store");
  auto required = kSharedRequirements;
  std::string_view expected;
  SECTION("missing output") {
    required.at(1).id = "image.absent";
    expected = "image.absent";
  }
  SECTION("malformed output ID") {
    required.at(1).id = "Invalid ID";
    expected = "Invalid ID";
  }
  SECTION("missing converter") {
    required.at(1).converter.name = "unknown-converter";
    expected = "unknown-converter";
  }
  SECTION("wrong converter version") {
    required.at(1).converter.version = 3;
    expected = "tim-png";
  }
  const auto refused = store->RequireConversionOutputs(required);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().contains(expected));
}

TEST_CASE("Unchanged original sources reuse validated stamps without hashing",
          "[source-verification]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  const auto first = Verify(content::SourceVerification::kCached);
  CHECK(first.files_hashed == 1);
  CHECK(first.bytes_hashed == 4);
  const auto before = fs::last_write_time(CacheFile(root));
  const auto second = Verify(content::SourceVerification::kCached);
  CHECK(second.files_hashed == 0);
  CHECK(second.cache_hits == 1);
  CHECK(fs::last_write_time(CacheFile(root)) == before);
  CHECK(Verify(content::SourceVerification::kFull).files_hashed == 1);
}

TEST_CASE("Stable-ID verification checks only the requested conversion",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  auto sources = Sources();
  sources.push_back(
      {.path = "UNCONVERTED.TIM", .bytes = sources.front().bytes});
  const ModelRoot root(sources);
  Prepare(root);
  const auto& store = *content::DataStore::Get();
  const content::ConverterVersion converter{.name = "tim-png", .version = 2};
  CHECK(store.RequireConversion("image.test", converter).has_value());
  CHECK_FALSE(store.RequireConversions().has_value());
  CHECK_FALSE(store.RequireConversion("image.missing", converter).has_value());
  CHECK_FALSE(store.RequireConversion("Invalid ID", converter).has_value());
  CHECK_FALSE(
      store.RequireConversion("image.test", {.name = "tim-png", .version = 3})
          .has_value());
  CHECK_FALSE(
      store.RequireConversion("image.test", {.name = "shp-gltf", .version = 3})
          .has_value());
}

TEST_CASE("Stable-ID verification rehashes sources despite matching stamps",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kCached);
  const auto file = root.Root() / "disc" / kSource;
  const auto stamp = fs::last_write_time(file);
  Write(file, "EDIT");
  fs::last_write_time(file, stamp);
  const auto rejected = content::DataStore::Get()->RequireConversion(
      "image.test", {.name = "tim-png", .version = 2});
  REQUIRE_FALSE(rejected.has_value());
  CHECK(rejected.error().contains("stale tim-png source hash"));
}

TEST_CASE("Stable-ID verification checks dependencies and missing outputs",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  auto sources = Sources();
  sources.push_back({.path = "DEPENDENCY.BIN", .bytes = sources.front().bytes});
  const ModelRoot root(sources);
  Prepare(root, {{.source = "DEPENDENCY.BIN",
                  .source_sha256 = VS::Core::Sha256Hex(sources.back().bytes)}});
  const auto& store = *content::DataStore::Get();
  const content::ConverterVersion converter{.name = "tim-png", .version = 2};
  REQUIRE(store.RequireConversion("image.test", converter).has_value());
  SECTION("Stale dependency") {
    Write(root.Root() / "disc" / "DEPENDENCY.BIN", "EDIT");
    const auto refused = store.RequireConversion("image.test", converter);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().contains("stale tim-png dependency DEPENDENCY.BIN"));
  }
  SECTION("Missing output") {
    REQUIRE(fs::remove(root.Root() / "test.png"));
    const auto refused = store.RequireConversion("image.test", converter);
    REQUIRE_FALSE(refused.has_value());
    CHECK(refused.error().contains("missing tim-png output"));
  }
}

TEST_CASE("Stable-ID aliases validate their physical source owner",
          "[source-verification][conversion-id]") {
  content::DataStore::ScopedOverride restore;
  auto sources = Sources();
  sources.push_back({.path = "ALIAS.TIM", .bytes = sources.front().bytes});
  const ModelRoot root(sources);
  Prepare(root);
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !*manifest) FAIL("missing fixture manifest");
  auto alias = (**manifest).outputs.front();
  alias.id = "image.alias";
  alias.source = "ALIAS.TIM";
  alias.files.clear();
  alias.alias_of = "image.test";
  (**manifest).outputs.push_back(alias);
  std::ranges::sort((**manifest).outputs, {}, &content::ConversionOutput::id);
  REQUIRE(VS::Extract::WriteConversionManifest(root.Root(), **manifest)
              .has_value());
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  const auto& store = *content::DataStore::Get();
  const content::ConverterVersion converter{.name = "tim-png", .version = 2};
  REQUIRE(store.RequireConversion("image.alias", converter).has_value());
  Write(root.Root() / "disc" / kSource, "EDIT");
  const auto refused = store.RequireConversion("image.alias", converter);
  REQUIRE_FALSE(refused.has_value());
  CHECK(refused.error().contains("stale tim-png source hash for TEST.TIM"));
}

TEST_CASE("A disc with enemy sources requires the published enemy catalog",
          "[source-verification][enemy-catalog]") {
  content::DataStore::ScopedOverride restore;
  auto sources = Sources();
  sources.push_back({.path = "BATTLE/BATTLE.PRG", .bytes = {std::byte{1}}});
  sources.push_back({.path = "MAP/ZONE009.ZND", .bytes = {std::byte{2}}});
  const ModelRoot root(sources);
  Prepare(root);
  const auto rejected = content::DataStore::Get()->RequireConversions();
  REQUIRE_FALSE(rejected.has_value());
  const auto root_text = VS::Platform::PathText(root.Root());
  CHECK(rejected.error() ==
        "catalog.enemies: missing enemy catalog; run VS.Extract "
        "enemy-bindings " +
            root_text + " " +
            VS::Platform::PathText(root.Root() / "enemy-source-bindings.csv") +
            " and VS.Extract enemies " + root_text + " " +
            VS::Platform::PathText(root.Root() / "enemy-source-bindings.csv") +
            ", or VS.Extract extract <disc> " + root_text);
}

TEST_CASE("Source verification rejects appended and truncated physical files",
          "[source-verification][source-integrity]") {
  const std::string replacement = GENERATE("ABC", "ABCDE");
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kFull);
  const auto cache = Read(CacheFile(root));
  Write(root.Root() / "disc" / kSource, replacement);
  const auto rejected = content::DataStore::Get()->RequireConversions();
  REQUIRE_FALSE(rejected.has_value());
  CHECK(rejected.error().contains("TEST.TIM: source size is "));
  CHECK(rejected.error().contains("expected 4 from files.tsv"));
  CHECK(Read(CacheFile(root)) == cache);
}

TEST_CASE(
    "Full verification detects same-size timestamp-preserving source edits",
    "[source-verification][source-integrity]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kFull);
  const auto file = root.Root() / "disc" / kSource;
  const auto stamp = fs::last_write_time(file);
  const auto cache = Read(CacheFile(root));
  Write(file, "EDIT");
  fs::last_write_time(file, stamp);
  CHECK(Verify(content::SourceVerification::kCached).cache_hits == 1);
  const auto rejected = content::DataStore::Get()->RequireConversions(
      content::SourceVerification::kFull);
  REQUIRE_FALSE(rejected.has_value());
  CHECK(rejected.error().contains("stale tim-png source hash"));
  CHECK(Read(CacheFile(root)) == cache);
}

TEST_CASE("Changed source timestamps require a fresh matching hash",
          "[source-verification]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kCached);
  const auto file = root.Root() / "disc" / kSource;
  const auto stamp = fs::last_write_time(file);
  fs::last_write_time(file, stamp + fs::file_time_type::duration{1});
  const auto checked = Verify(content::SourceVerification::kCached);
  CHECK(checked.files_hashed == 1);
  CHECK(checked.cache_hits == 0);
}

TEST_CASE("Malformed caches are revalidated and rebuilt rather than trusted",
          "[source-verification]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kCached);
  Write(CacheFile(root), "{broken");
  CHECK(Verify(content::SourceVerification::kCached).files_hashed == 1);
  CHECK(Verify(content::SourceVerification::kCached).cache_hits == 1);
}

TEST_CASE(
    "A changed expected source hash invalidates an otherwise matching stamp",
    "[source-verification]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kCached);
  const auto cache = Read(CacheFile(root));
  auto manifest = content::LoadConversionManifest(root.Root());
  if (!manifest || !manifest->has_value()) FAIL("missing fixture manifest");
  (**manifest).outputs.front().source_sha256 = std::string(64, '0');
  REQUIRE(VS::Extract::WriteConversionManifest(root.Root(), **manifest)
              .has_value());
  REQUIRE(content::DataStore::Open(root.Root()).has_value());
  content::SourceVerificationStats statistics;
  CHECK_FALSE(content::DataStore::Get()
                  ->RequireConversions(content::SourceVerification::kCached,
                                       &statistics)
                  .has_value());
  CHECK(statistics.files_hashed == 1);
  CHECK(statistics.cache_hits == 0);
  CHECK(Read(CacheFile(root)) == cache);
}

TEST_CASE("A cache cannot conceal missing outputs or missing original files",
          "[source-verification]") {
  const bool remove_source = GENERATE(false, true);
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Verify(content::SourceVerification::kCached);
  const auto before = Read(CacheFile(root));
  const auto missing =
      remove_source ? root.Root() / "disc" / kSource : root.Root() / "test.png";
  REQUIRE(fs::remove(missing));
  CHECK_FALSE(content::DataStore::Get()->RequireConversions().has_value());
  CHECK(Read(CacheFile(root)) == before);
}

TEST_CASE(
    "Cache write failure does not turn verified source data into a failure",
    "[source-verification]") {
  content::DataStore::ScopedOverride restore;
  const ModelRoot root(Sources());
  Prepare(root);
  Write(root.Root() / ".cache", "blocked cache directory");
  CHECK(Verify(content::SourceVerification::kCached).files_hashed == 1);
  CHECK(Read(root.Root() / ".cache") == "blocked cache directory");
  CHECK(Verify(content::SourceVerification::kCached).files_hashed == 1);
}

TEST_CASE("Atomic file replacement preserves the old target on commit failure",
          "[source-verification][atomic-file]") {
  const ModelRoot root(Sources());
  const auto target = root.Root() / "cache.json";
  REQUIRE(VS::Platform::WriteFileAtomically(target, "old").has_value());
  REQUIRE(VS::Platform::WriteFileAtomically(target, "new").has_value());
  CHECK(Read(target) == "new");
  const auto directory = root.Root() / "existing-directory";
  REQUIRE(fs::create_directory(directory));
  CHECK_FALSE(
      VS::Platform::WriteFileAtomically(directory, "invalid").has_value());
  CHECK(fs::is_directory(directory));
  for (const auto& entry : fs::directory_iterator(root.Root())) {
    CHECK(entry.path().extension() != ".tmp");
  }
}
