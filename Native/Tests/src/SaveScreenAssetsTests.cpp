#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Content/NativeText.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Extract/SaveScreenConversion.hpp"
#include "Extract/TextContribution.hpp"

namespace {
namespace Content = VS::Content;
namespace Extract = VS::Extract;
namespace fs = std::filesystem;
using Bytes = std::vector<std::byte>;

fs::path RealData() { return "Native/data"; }

struct Sources {
  Extract::SourceFile image;
  Extract::SourceFile data;
  Extract::SourceFile text;
};

std::optional<Sources> RealSources() {
  const auto root = RealData();
  auto image = Extract::ReadSource(root, Content::kSaveScreenImageSource);
  auto data = Extract::ReadSource(root, Content::kSaveScreenDataSource);
  auto text = Extract::ReadSource(root, Content::kSaveScreenTextSource);
  if (!image || !data || !text) return std::nullopt;
  return Sources{std::move(*image), std::move(*data), std::move(*text)};
}

auto Decode(const Sources& sources) {
  return Extract::DecodeSaveScreen(sources.image, sources.data, sources.text);
}

std::uint16_t Word(std::span<const std::byte> bytes, std::size_t at) {
  return static_cast<std::uint16_t>(
      std::to_integer<unsigned>(bytes[at]) |
      (std::to_integer<unsigned>(bytes[at + 1]) << 8U));
}

void PutWord(Bytes& bytes, std::size_t at, std::uint16_t value) {
  bytes[at] = static_cast<std::byte>(value & 0xFFU);
  bytes[at + 1] = static_cast<std::byte>(value >> 8U);
}

std::span<const std::byte> ConsumedEntry(const Extract::SourceFile& text,
                                         const Content::JsonDocument& record) {
  const auto bytes = std::span<const std::byte>(text.bytes);
  const std::size_t start = record["halfword_offset"].get<std::size_t>() * 2;
  return bytes.subspan(start, record["consumed_bytes"].get<std::size_t>());
}

std::expected<std::vector<std::string>, std::string> Parse(
    const Content::JsonDocument& document) {
  const std::string text = Content::FormatJsonText(document);
  return Content::ParseSaveScreenStrings(std::as_bytes(std::span(text)));
}

Content::JsonDocument PlainStrings() {
  Content::JsonDocument strings = Content::JsonDocument::object();
  for (std::size_t entry = 0; entry < Content::kSaveScreenMessageCount;
       ++entry) {
    strings[Content::SaveScreenMessageId(entry)] = "A";
  }
  return {{"schema", Content::kSaveScreenStringsSchema},
          {"schema_version", 1},
          {"strings", std::move(strings)}};
}

Bytes ReadBytes(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  const std::vector<char> chars{std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>()};
  Bytes bytes(chars.size());
  for (std::size_t index = 0; index < chars.size(); ++index) {
    bytes[index] =
        static_cast<std::byte>(static_cast<unsigned char>(chars[index]));
  }
  return bytes;
}

void WriteBytes(const fs::path& path, std::span<const std::byte> bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  REQUIRE(output.good());
}

class TemporaryRoot {
 public:
  explicit TemporaryRoot(const Sources& sources) {
    static unsigned sequence = 0;
    root_ = fs::temp_directory_path() /
            ("vs-save-screen-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence++));
    fs::create_directories(root_);
    std::ofstream manifest(root_ / Content::DataStore::ManifestName);
    manifest << "lba\tsize\tform\tpath\n";
    std::uint32_t lba = 100;
    for (const auto* source : {&sources.image, &sources.data, &sources.text}) {
      manifest << lba << '\t' << source->bytes.size() << "\traw\t"
               << source->path << '\n';
      lba += static_cast<std::uint32_t>((source->bytes.size() + 2047) / 2048);
      WriteBytes(root_ / "disc" / fs::path(source->path), source->bytes);
    }
    REQUIRE(manifest.good());
  }

  // NOLINTNEXTLINE(bugprone-exception-escape): errors use the error_code API.
  ~TemporaryRoot() {
    std::error_code error;
    fs::remove_all(root_, error);
    if (error) {
      std::fprintf(stderr, "save-screen fixture left files: %s\n",
                   error.message().c_str());
    }
  }

  TemporaryRoot(const TemporaryRoot&) = delete;
  TemporaryRoot& operator=(const TemporaryRoot&) = delete;

  const fs::path& Root() const { return root_; }

 private:
  fs::path root_;
};

Content::ConversionManifest ManifestOf(const fs::path& root) {
  auto manifest = Content::LoadConversionManifest(root);
  REQUIRE(manifest.has_value());
  REQUIRE(manifest->has_value());
  return std::move(**manifest);
}

// Copies message 2 over message 0 in the converted strings under `root`,
// writes the edit and returns its text.
std::string AuthorStrings(const fs::path& root) {
  const fs::path strings = root / fs::path(Content::kSaveTextPath);
  auto document =
      Content::ParseJsonText(ReadBytes(strings), Content::kSaveTextPath);
  REQUIRE(document.has_value());
  if (!document) return {};
  (*document)["strings"][Content::SaveScreenMessageId(0)] =
      (*document)["strings"][Content::SaveScreenMessageId(2)];
  std::string edited = Content::FormatJsonText(*document);
  WriteBytes(strings, std::as_bytes(std::span(edited)));
  return edited;
}

void WriteLegacyScreen(const fs::path& root, const Sources& sources) {
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  auto manifest = ManifestOf(root);
  auto output = std::ranges::find(manifest.outputs, Content::kSaveScreenImageId,
                                  &Content::ConversionOutput::id);
  if (output == manifest.outputs.end())
    FAIL("missing save-screen registration");
  Content::ImageDocument old;
  old.id = output->id;
  old.provenance.source = output->source;
  old.provenance.source_sha256 = output->source_sha256;
  old.material = Content::ImageMaterial{};
  old.image.depth = Content::ImageDepth::kDirect16;
  old.image.width = 224;
  old.image.height = 256;
  for (std::size_t at = 0; at < sources.image.bytes.size(); at += 2) {
    old.image.texels.push_back(Word(sources.image.bytes, at));
  }
  old.image.texels.at(3) = 0x8123;
  auto files = Extract::EncodeImageFiles(old, "save-screen");
  if (!files) FAIL(files.error());
  REQUIRE(Extract::NameImageSidecar(*files, "My slot thumbnails"));
  REQUIRE(Extract::WriteImageFiles(root / "textures" / "ui", *files));
  manifest.converters.at("save-screen") = 1;
  output->files.clear();
  output->dependencies.clear();
  for (const auto& file : *files)
    output->files.push_back("textures/ui/" + file.name);
  REQUIRE(Extract::WriteConversionManifest(root, manifest));
}
}  // namespace

TEST_CASE("Save-screen sources decode and rebuild byte for byte",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  auto import = Decode(*sources);
  REQUIRE(import.has_value());

  const auto& atlas = import->image.image;
  CHECK(atlas.depth == Content::ImageDepth::kIndexed8);
  CHECK(atlas.width == 448);
  CHECK(atlas.height == 256);
  CHECK(std::ranges::equal(std::as_bytes(std::span(atlas.indices)),
                           sources->image.bytes));
  const auto words = Content::PackedWords(atlas);
  REQUIRE(words.size() * 2 == sources->image.bytes.size());
  for (std::size_t word = 0; word < words.size(); ++word) {
    REQUIRE(words[word] == Word(sources->image.bytes, word * 2));
  }
  auto data = Extract::RebuildSaveScreenData(*import);
  REQUIRE(data.has_value());
  CHECK(*data == sources->data.bytes);
  auto text = Extract::RebuildSaveScreenText(*import);
  REQUIRE(text.has_value());
  CHECK(*text == sources->text.bytes);
}

TEST_CASE("Save-screen text table entries match the original consumed bytes",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  auto import = Decode(*sources);
  REQUIRE(import.has_value());
  if (!import) return;

  const auto table = Extract::RebuildSaveScreenText(*import);
  if (!table) FAIL(table.error());
  const auto& entries = import->provenance["text_entries"];
  REQUIRE(entries.size() == Content::kSaveScreenTableEntries);
  for (std::size_t entry = 0; entry < Content::kSaveScreenTableEntries;
       ++entry) {
    INFO("entry " << entry);
    const auto id = Content::kCardTextIds.at(entry);
    CHECK(entries[entry].at("id").get<std::string>() == id);
    const auto original = ConsumedEntry(sources->text, entries[entry]);
    const auto encoded =
        std::span(*table).subspan(Word(*table, entry * 2) * 2, original.size());
    CHECK(std::ranges::equal(encoded, original));
    CHECK_FALSE(import->strings.at(id).get<std::string>().empty());
  }
  CHECK(import->strings.at("text.save.screen.placeholder.location-36") ==
        "_36");
  CHECK(import->strings.at("text.save.screen.placeholder.container-31") ==
        "31/");
  import->strings.at("text.save.screen.location.game-clear") = "Altered";
  CHECK_FALSE(Extract::RebuildSaveScreenText(*import));
}

TEST_CASE("Save-screen decoding refuses sources it cannot rebuild",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  REQUIRE(Decode(*sources).has_value());

  auto short_image = *sources;
  short_image.image.bytes.pop_back();
  CHECK_FALSE(Decode(short_image).has_value());

  auto long_data = *sources;
  long_data.data.bytes.push_back(std::byte{0});
  CHECK_FALSE(Decode(long_data).has_value());

  auto odd = *sources;
  odd.text.bytes.push_back(std::byte{0});
  CHECK_FALSE(Decode(odd).has_value());
}

TEST_CASE("Save-screen decoding refuses text tables with bad entry offsets",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");

  auto bad_count = *sources;
  PutWord(bad_count.text.bytes, 0, 136);
  CHECK_FALSE(Decode(bad_count).has_value());

  auto descending = *sources;
  PutWord(descending.text.bytes, 4, Word(descending.text.bytes, 2));
  CHECK_FALSE(Decode(descending).has_value());

  auto outside = *sources;
  PutWord(outside.text.bytes, 4, 0xFFFF);
  CHECK_FALSE(Decode(outside).has_value());
}

TEST_CASE("Save-screen strings refuse documents outside their contract",
          "[save-screen]") {
  REQUIRE(Parse(PlainStrings()).has_value());

  auto schema = PlainStrings();
  schema["schema"] = "vs.other-strings";
  CHECK_FALSE(Parse(schema).has_value());

  auto missing = PlainStrings();
  missing["strings"].erase(Content::SaveScreenMessageId(5));
  CHECK_FALSE(Parse(missing).has_value());

  auto unknown = PlainStrings();
  unknown["strings"]["text.save.screen.unknown"] = "A";
  CHECK_FALSE(Parse(unknown).has_value());

  auto number = PlainStrings();
  number["strings"][Content::SaveScreenMessageId(0)] = 7;
  CHECK_FALSE(Parse(number).has_value());
}

TEST_CASE("Save-screen text tables refuse text past their capacity",
          "[save-screen]") {
  Content::NativeTextCatalog catalog;
  for (const auto id : Content::kCardTextIds) {
    catalog.strings[std::string(id)] = {{Content::TextTokenKind::kGlyph, "A"}};
  }
  const std::string id = "text.save.screen.save";
  const auto wide = Content::ParseNativeText(std::string(4097, 'A'), id);
  if (!wide) FAIL(wide.error());
  catalog.strings[id] = *wide;
  const auto native = Content::ResolveCardMessages(catalog);
  if (!native) FAIL(native.error());
  CHECK(native->front().text == *wide);
  catalog.strings[id].push_back({Content::TextTokenKind::kNewline, {}});
  CHECK_FALSE(Content::ResolveCardMessages(catalog));
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  auto imported = Decode(*sources);
  if (!imported) FAIL(imported.error());
  imported->strings[id] = std::string(4097, 'A');
  CHECK_FALSE(Extract::RebuildSaveScreenText(*imported));
}

TEST_CASE(
    "Intro checkpoints retain independent card art without changing the save "
    "payload",
    "[save-screen][save-screen-upgrade][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  constexpr std::array paths{"MENU/OPMCIMG1.BIN", "MENU/OPMCIMG2.BIN"};
  constexpr std::array ids{"image.ui.courtyard-card-icon",
                           "image.ui.dtok-card-icon"};
  {
    std::ofstream entries(root / Content::DataStore::ManifestName,
                          std::ios::app);
    for (std::size_t index = 0; index < paths.size(); ++index) {
      const auto bytes = ReadBytes(RealData() / "disc" / paths.at(index));
      REQUIRE(bytes.size() == 8192);
      WriteBytes(root / "disc" / paths.at(index), bytes);
      entries << 4096 + 4 * index << "\t8192\traw\t" << paths.at(index) << '\n';
    }
    REQUIRE(entries.good());
  }
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  const auto manifest = ManifestOf(root);
  for (std::size_t index = 0; index < paths.size(); ++index) {
    const auto bytes = ReadBytes(RealData() / "disc" / paths.at(index));
    const auto loaded =
        Content::LoadConvertedImageById(root, manifest, ids.at(index));
    if (!loaded) FAIL(loaded.error());
    CHECK(loaded->unreferenced);
    CHECK(loaded->provenance.source == paths.at(index));
    CHECK(ReadBytes(root / "disc" / paths.at(index)) == bytes);
    const auto palette = Content::PaletteWords(loaded->image);
    const auto pixels = Content::PackedWords(loaded->image);
    CHECK(std::ranges::equal(std::as_bytes(std::span(palette)),
                             std::span(bytes).subspan(0x60, 32)));
    CHECK(std::ranges::equal(std::as_bytes(std::span(pixels)),
                             std::span(bytes).subspan(0x80, 128)));
  }
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  CHECK(ManifestOf(root) == manifest);
  auto broken = ReadBytes(root / "disc" / paths.back());
  broken[2] = std::byte{0x13};
  WriteBytes(root / "disc" / paths.back(), broken);
  CHECK_FALSE(Extract::ConvertSaveScreen(root, true));
  CHECK(ManifestOf(root) == manifest);
}

TEST_CASE("Save-screen conversion rerun leaves its outputs unchanged",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  const TemporaryRoot temporary(*sources);
  const fs::path& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  const auto first = ManifestOf(root);
  const fs::path strings = root / fs::path(Content::kSaveTextPath);
  const Bytes original_strings = ReadBytes(strings);
  const Bytes original_image = ReadBytes(root / "textures/ui/save-screen.png");
  REQUIRE_FALSE(original_strings.empty());
  REQUIRE_FALSE(original_image.empty());

  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  CHECK(ManifestOf(root) == first);
  CHECK(ReadBytes(strings) == original_strings);
  CHECK(ReadBytes(root / "textures/ui/save-screen.png") == original_image);
}

TEST_CASE("Save-screen conversion is stable and keeps authored text",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  const TemporaryRoot temporary(*sources);
  const fs::path& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  const fs::path strings = root / fs::path(Content::kSaveTextPath);
  auto loaded = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  REQUIRE(loaded.has_value());
  CHECK(loaded->image.indices.size() == sources->image.bytes.size());
  const auto load_entry = loaded->messages.at(2);

  // An authored message reaches the loaded table with no code change and
  // survives a second conversion run.
  const std::string edited = AuthorStrings(root);
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  CHECK(ReadBytes(strings) == Bytes(std::as_bytes(std::span(edited)).begin(),
                                    std::as_bytes(std::span(edited)).end()));
  auto authored = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  REQUIRE(authored.has_value());
  CHECK(authored->messages.front() == load_entry);
}

TEST_CASE("Standalone card edits migrate into shared roles only once",
          "[save-screen][save-screen-upgrade][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  auto manifest = ManifestOf(root);
  std::erase_if(manifest.outputs, [](const auto& output) {
    return output.id == Extract::kTextCatalogId;
  });
  manifest.converters.erase(std::string(Extract::kTextCatalogConverter));
  REQUIRE(fs::remove(root / Content::kSaveTextPath));
  REQUIRE(fs::remove(root / Extract::kTextOwnershipPath));
  auto old = std::ranges::find(manifest.outputs, Content::kSaveScreenTextId,
                               &Content::ConversionOutput::id);
  REQUIRE(old != manifest.outputs.end());
  old->files.insert(old->files.begin(),
                    std::string(Content::kLegacySaveScreenTextPath));
  auto doc = PlainStrings();
  doc["strings"]["text.save.screen.load"] = "Read";
  doc["strings"]["text.save.screen.accessing-1"] = "Checking second slot";
  doc["strings"]["text.save.screen.insert-error"] = "Insert card{confirm}";
  const auto json = Content::FormatJsonText(doc);
  WriteBytes(root / Content::kLegacySaveScreenTextPath,
             std::as_bytes(std::span(json)));
  REQUIRE(Extract::WriteConversionManifest(root, manifest));
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  const auto result =
      Content::ParseNativeStrings(ReadBytes(root / Content::kSaveTextPath));
  if (!result) FAIL(result.error());
  const auto messages = Content::ResolveCardMessages(*result);
  if (!messages) FAIL(messages.error());
  CHECK(Content::FormatNativeText(messages->at(23).text, "slot") ==
        "Checking second slot");
  CHECK(Content::FormatNativeText(messages->at(8).text, "error") ==
        "Insert card");
  CHECK(messages->at(8).confirm);
  CHECK_FALSE(messages->at(32).confirm);
  CHECK_FALSE(fs::exists(root / Content::kLegacySaveScreenTextPath));
  const auto edited = AuthorStrings(root);
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  CHECK(std::ranges::equal(ReadBytes(root / Content::kSaveTextPath),
                           std::as_bytes(std::span(edited))));
}

TEST_CASE("File screens load authored prompts and both location families",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  auto doc = Content::ParseJsonText(ReadBytes(root / Content::kSaveTextPath),
                                    Content::kSaveTextPath);
  if (!doc) FAIL(doc.error());
  const std::array edits{
      std::pair{"save-description", "Keep this journey"},
      std::pair{"saved", "Stored"},
      std::pair{"slot-1", "First card"},
      std::pair{"load", "Resume"},
      std::pair{"yes-option", "Accept"},
      std::pair{"placeholder.location-59", "Location reserve"},
      std::pair{"location.workers-breakroom", "Rest Room"},
      std::pair{"placeholder.location-47", "Location spare"},
      std::pair{"location.valdiman-gates", "Gates"},
      std::pair{"location.sinners-corner", "Corner"},
      std::pair{"placeholder.container-29", "Spare crate"},
      std::pair{"placeholder.container-16", "Test chest"},
      std::pair{"placeholder.container-24", "Extra vault"},
      std::pair{"placeholder.container-13", "Reserve box"},
      std::pair{"container.wkshop-junction-point", "Junction"}};
  for (const auto& [key, value] : edits) {
    doc->at("strings").at(std::string("text.save.screen.") + key) = value;
  }
  const auto json = Content::FormatJsonText(*doc);
  WriteBytes(root / Content::kSaveTextPath, std::as_bytes(std::span(json)));
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  const auto loaded = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  if (!loaded) FAIL(loaded.error());
  for (const auto& [key, value] : edits) {
    const auto id = std::string("text.save.screen.") + key;
    const auto found = std::ranges::find(Content::kCardTextIds, id);
    REQUIRE(found != Content::kCardTextIds.end());
    const auto entry =
        static_cast<std::size_t>(found - Content::kCardTextIds.begin());
    CHECK(Content::FormatNativeText(loaded->messages.at(entry).text, id) ==
          value);
  }
}

TEST_CASE(
    "Version one save artwork upgrades both index bytes and keeps authored "
    "assets",
    "[save-screen][save-screen-upgrade][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  WriteLegacyScreen(root, *sources);
  const auto text = AuthorStrings(root);
  CHECK_FALSE(Content::LoadSaveScreenAssets(root, ManifestOf(root)));
  const auto converted = Extract::ConvertSaveScreen(root, false);
  if (!converted) FAIL(converted.error());
  const auto loaded = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  if (!loaded) FAIL(loaded.error());
  CHECK(loaded->image.indices.at(6) == 0x23);
  CHECK(loaded->image.indices.at(7) == 0x81);
  const auto ui = root / "textures" / "ui";
  CHECK_FALSE(fs::exists(ui / "save-screen.stp.png"));
  const auto sidecar = ReadBytes(ui / "save-screen.image.json");
  const auto json = Content::ParseJsonText(sidecar, "save-screen");
  if (!json) FAIL(json.error());
  CHECK(json->at("display_name") == "My slot thumbnails");
  CHECK(std::ranges::equal(ReadBytes(root / Content::kSaveTextPath),
                           std::as_bytes(std::span(text))));
  REQUIRE(Extract::ConvertSaveScreen(root, false));
  CHECK(ReadBytes(ui / "save-screen.image.json") == sidecar);
}

TEST_CASE("Save artwork validates retained assets before publishing an upgrade",
          "[save-screen][save-screen-upgrade][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  WriteLegacyScreen(root, *sources);
  const auto manifest = ManifestOf(root);
  const auto ui = root / "textures" / "ui";
  const auto image = ReadBytes(ui / "save-screen.png");
  constexpr std::string_view kInvalid = "{}";
  SECTION("messages") {
    WriteBytes(root / Content::kSaveTextPath,
               std::as_bytes(std::span(kInvalid)));
  }
  SECTION("icons") {
    WriteBytes(ui / "save-file-icons.image.json",
               std::as_bytes(std::span(kInvalid)));
  }
  CHECK_FALSE(Extract::ConvertSaveScreen(root, false));
  CHECK(ManifestOf(root) == manifest);
  CHECK(ReadBytes(ui / "save-screen.png") == image);
  CHECK(fs::exists(ui / "save-screen.stp.png"));
}

TEST_CASE(
    "Save artwork refuses stale palette input before replacing a version one "
    "atlas",
    "[save-screen][save-screen-upgrade][extract]") {
  auto sources = RealSources();
  if (!sources) SKIP("No extracted save-screen files");
  const TemporaryRoot temporary(*sources);
  const auto& root = temporary.Root();
  WriteLegacyScreen(root, *sources);
  const auto manifest = ManifestOf(root);
  const auto path = root / "textures" / "ui" / "save-screen.png";
  const auto image = ReadBytes(path);
  sources->data.bytes.at(3) ^= std::byte{1};
  WriteBytes(root / "disc" / sources->data.path, sources->data.bytes);
  CHECK_FALSE(Extract::ConvertSaveScreen(root, false));
  CHECK(ManifestOf(root) == manifest);
  CHECK(ReadBytes(path) == image);
  CHECK(fs::exists(root / "textures" / "ui" / "save-screen.stp.png"));
}

TEST_CASE(
    "Save-screen conversion needs force to replace authored files from a "
    "changed source",
    "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  const TemporaryRoot temporary(*sources);
  const fs::path& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  AuthorStrings(root);
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());

  // A changed source over authored files needs --force.
  auto changed = *sources;
  PutWord(changed.image.bytes, 0, Word(changed.image.bytes, 0) ^ 1U);
  WriteBytes(root / "disc" / fs::path(changed.image.path), changed.image.bytes);
  CHECK_FALSE(Extract::ConvertSaveScreen(root, false).has_value());
  REQUIRE(Extract::ConvertSaveScreen(root, true).has_value());

  auto unauthorable = changed;
  unauthorable.text.bytes.resize(Content::kSaveScreenTableEntries * 2);
  WriteBytes(root / "disc" / fs::path(unauthorable.text.path),
             unauthorable.text.bytes);
  CHECK_FALSE(Extract::ConvertSaveScreen(root, true).has_value());
}
