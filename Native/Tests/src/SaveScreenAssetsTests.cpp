#include <algorithm>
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
#include "Content/DataStore.hpp"
#include "Content/JsonText.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/SaveScreenConversion.hpp"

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

// The bytes of a table entry, through its first terminator.
std::span<const std::byte> TableEntry(const Content::SaveScreenTextTable& table,
                                      std::size_t entry) {
  const auto bytes = std::as_bytes(std::span(table));
  const std::size_t start = std::size_t{table[entry]} * 2;
  std::size_t end = start;
  while (end < bytes.size() && bytes[end] != std::byte{0xE7}) ++end;
  return bytes.subspan(start, std::min(end + 1, bytes.size()) - start);
}

std::span<const std::byte> ConsumedEntry(const Extract::SourceFile& text,
                                         const Content::JsonDocument& record) {
  const auto bytes = std::span<const std::byte>(text.bytes);
  const std::size_t start = record["halfword_offset"].get<std::size_t>() * 2;
  return bytes.subspan(start, record["consumed_bytes"].get<std::size_t>());
}

Content::SaveScreenTextTable TableOf(const Content::JsonDocument& strings) {
  const std::string text = Content::FormatJsonText(strings);
  auto messages =
      Content::ParseSaveScreenStrings(std::as_bytes(std::span(text)));
  REQUIRE(messages.has_value());
  auto table = Content::BuildSaveScreenTextTable(*messages);
  REQUIRE(table.has_value());
  return *table;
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
  const fs::path strings = root / fs::path(Content::kSaveScreenTextPath);
  auto document =
      Content::ParseJsonText(ReadBytes(strings), Content::kSaveScreenTextPath);
  REQUIRE(document.has_value());
  if (!document) return {};
  (*document)["strings"][Content::SaveScreenMessageId(0)] =
      (*document)["strings"][Content::SaveScreenMessageId(2)];
  std::string edited = Content::FormatJsonText(*document);
  WriteBytes(strings, std::as_bytes(std::span(edited)));
  return edited;
}
}  // namespace

TEST_CASE("Save-screen sources decode and rebuild byte for byte",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  auto import = Decode(*sources);
  REQUIRE(import.has_value());

  REQUIRE(import->image.image.texels.size() * 2 == sources->image.bytes.size());
  for (std::size_t word = 0; word < import->image.image.texels.size(); ++word) {
    REQUIRE(import->image.image.texels[word] ==
            Word(sources->image.bytes, word * 2));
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

  // Every message's table entry is the original entry's consumed bytes; the
  // location names past the messages read the empty string.
  const auto table = TableOf(import->strings);
  const auto& entries = import->provenance["text_entries"];
  REQUIRE(entries.size() == Content::kSaveScreenTableEntries);
  for (std::size_t entry = 0; entry < Content::kSaveScreenTableEntries;
       ++entry) {
    INFO("entry " << entry);
    const auto encoded = TableEntry(table, entry);
    if (entry < Content::kSaveScreenMessageCount) {
      const auto original = ConsumedEntry(sources->text, entries[entry]);
      CHECK(std::ranges::equal(encoded, original));
    } else {
      REQUIRE(encoded.size() == 1);
      CHECK(encoded[0] == std::byte{0xE7});
    }
  }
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
  std::vector<std::string> messages(Content::kSaveScreenMessageCount, "A");
  std::size_t used = 0;
  auto table = Content::BuildSaveScreenTextTable(messages, &used);
  REQUIRE(table.has_value());
  CHECK(used <= Content::kSaveScreenTextHalfwords);
  CHECK((*table)[0] >= Content::kSaveScreenTableEntries);

  messages.back() = std::string(Content::kSaveScreenTextHalfwords * 2, 'A');
  CHECK_FALSE(Content::BuildSaveScreenTextTable(messages).has_value());
}

TEST_CASE("Save-screen conversion rerun leaves its outputs unchanged",
          "[save-screen][extract]") {
  const auto sources = RealSources();
  if (!sources) SKIP("Native\\data has no extracted MENU save-screen files");
  const TemporaryRoot temporary(*sources);
  const fs::path& root = temporary.Root();
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  const auto first = ManifestOf(root);
  const fs::path strings = root / fs::path(Content::kSaveScreenTextPath);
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
  const fs::path strings = root / fs::path(Content::kSaveScreenTextPath);
  auto loaded = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  REQUIRE(loaded.has_value());
  CHECK(loaded->image.texels.size() == sources->image.bytes.size() / 2);
  const auto load_entry = TableEntry(loaded->text, 2);
  const Bytes load_bytes(load_entry.begin(), load_entry.end());

  // An authored message reaches the loaded table with no code change and
  // survives a second conversion run.
  const std::string edited = AuthorStrings(root);
  REQUIRE(Extract::ConvertSaveScreen(root, false).has_value());
  CHECK(ReadBytes(strings) == Bytes(std::as_bytes(std::span(edited)).begin(),
                                    std::as_bytes(std::span(edited)).end()));
  auto authored = Content::LoadSaveScreenAssets(root, ManifestOf(root));
  REQUIRE(authored.has_value());
  const auto save_entry = TableEntry(authored->text, 0);
  CHECK(Bytes(save_entry.begin(), save_entry.end()) == load_bytes);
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
