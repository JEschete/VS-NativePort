#include "Extract/AssetPipeline.hpp"

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscLayout.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGeometry.hpp"
#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Launcher/Setup.hpp"
#include "Platform/AtomicFile.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {

std::optional<BinaryUse> DiscBinaryUse(std::string_view path) {
  if (path == "SLUS_010.40" || path == "BATTLE/BATTLE.PRG") {
    return BinaryUse::kModuleData;
  }
  if (path == "MENU/OPMCIMG1.BIN" || path == "MENU/OPMCIMG2.BIN") {
    return BinaryUse::kIntroSave;
  }
  if (path == "TITLE/TITLE.PRG" || path == "ENDING/ENDING.PRG" ||
      path == "EFFECT/EFFPURGE.BIN") {
    return BinaryUse::kPortedCode;
  }
  const bool plugin = path.starts_with("EFFECT/PLG") && path.ends_with(".BIN");
  const bool overlay = path == "BATTLE/INITBTL.PRG" ||
                       path == "GIM/SCREFF2.PRG" ||
                       (path.starts_with("MENU/") && path.ends_with(".PRG"));
  if (!plugin && !overlay) return std::nullopt;
  // Only nonempty programs in the supported edition, not arbitrary BINs
  // or PRGs. Menu, boot and screen overlays still queue image reads.
  const auto& files = Content::disc::kFiles;
  const auto file = std::ranges::lower_bound(files, path, {},
                                             &Content::disc::FileEntry::path);
  if (file == files.end() || file->path != path || !file->extent.size) {
    return std::nullopt;
  }
  return plugin ? BinaryUse::kPortedCode : BinaryUse::kOverlayRead;
}

namespace {
namespace fs = std::filesystem;
using Platform::PathText;
using Platform::Utf8Path;
using Result = std::expected<void, std::string>;
constexpr std::string_view kSourceReceipt = "stage.sha256";
constexpr std::string_view kOutputReceipt = "runtime.sha256";
constexpr std::string_view kCoverage = "coverage.tsv";
constexpr std::size_t kSourceCount = 5162;
constexpr std::size_t kEmptyHelpBytes = 8;

std::string Header(std::string_view receipt) {
  return std::format("{}\t1\tSLUS-01040\t{}\n", receipt,
                     Launcher::kSupportedDiscSha256);
}

struct FileInventory {
  std::string lines;
  std::string runtime_sources;
};

std::expected<FileInventory, std::string> Inventory(const fs::path& root,
                                                    std::string_view receipt) {
  std::map<std::string, std::string> hashes;
  for (auto it = fs::recursive_directory_iterator(root);
       it != fs::recursive_directory_iterator(); ++it) {
    const auto relative =
        it->path().lexically_relative(root).generic_u8string();
    const std::string path(relative.begin(), relative.end());
    if (it->is_symlink()) {
      return std::unexpected(path + ": linked pipeline file");
    }
    if (receipt == kOutputReceipt && path == ".cache" && it->is_directory()) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_directory() || path == receipt) continue;
    if (!it->is_regular_file() || !Content::IsDataRelativePath(path)) {
      return std::unexpected(path + ": invalid pipeline file");
    }
    auto hash = Launcher::Sha256File(it->path());
    if (!hash) return std::unexpected(hash.error());
    hashes.emplace(path, *std::move(hash));
  }
  FileInventory inventory;
  for (const auto& [path, hash] : hashes) {
    const auto line = std::format("{}  {}\n", hash, path);
    inventory.lines += line;
    if (receipt == kOutputReceipt &&
        (path == Content::DataStore::ManifestName ||
         (path.starts_with("disc/") && path != "disc/MOV/TITLE.STR.mkv"))) {
      inventory.runtime_sources += line;
    }
  }
  return inventory;
}

Result CheckEdition(std::string_view receipt, const FileInventory& inventory) {
  // SLUS-01040: SHA-256 of sorted "HEX  relative/path\n" records, including
  // files.tsv and both original interleaved extents.
  constexpr std::string_view kStageDigest =
      "f6d3f3a7e52389b6a47a3fd2a80a7726badab2182dc96984eed4f3d631283337";
  // The verified stage's 5,160 raw files and sorted runtime files.tsv.
  // This also binds placeholders and binaries without conversion outputs.
  constexpr std::string_view kRuntimeSourceDigest =
      "e582277f8fbe258d2d9960f1e07c373f85925011a75381e58f8e7429beb107a4";
  const bool stage = receipt == kSourceReceipt;
  const auto& sources = stage ? inventory.lines : inventory.runtime_sources;
  if (Core::Sha256Hex(std::as_bytes(std::span(sources))) !=
      (stage ? kStageDigest : kRuntimeSourceDigest)) {
    return std::unexpected(
        stage ? "Staged files differ from the supported disc inventory"
              : "Runtime disc sources or files.tsv differ from SLUS-01040");
  }
  return {};
}

Result Seal(const fs::path& root, std::string_view receipt) {
  auto inventory = Inventory(root, receipt);
  if (!inventory) return std::unexpected(inventory.error());
  if (auto valid = CheckEdition(receipt, *inventory); !valid) {
    return valid;
  }
  return Platform::WriteFileAtomically(root / Utf8Path(receipt),
                                       Header(receipt) + inventory->lines);
}

Result Verify(const fs::path& root, std::string_view receipt) {
  const auto file = root / Utf8Path(receipt);
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    return std::unexpected(PathText(file) +
                           ": missing completion inventory; use a new "
                           "destination, not an existing edit tree");
  }
  std::string line;
  if (!std::getline(in, line) || line + "\n" != Header(receipt)) {
    return std::unexpected(PathText(file) +
                           ": wrong pipeline version or edition");
  }
  auto inventory = Inventory(root, receipt);
  if (!inventory) return std::unexpected(inventory.error());
  std::string_view remaining(inventory->lines);
  while (std::getline(in, line)) {
    line += '\n';
    if (!remaining.starts_with(line)) {
      return std::unexpected(
          PathText(file) + ": changed, missing or unexpected file near " +
          line.substr(0, line.size() - 1) + "; preserving existing data");
    }
    remaining.remove_prefix(line.size());
  }
  if (!in.eof() || !remaining.empty()) {
    return std::unexpected(PathText(file) +
                           ": incomplete inventory or additional files");
  }
  return CheckEdition(receipt, *inventory);
}

// Publish only by renaming a private sibling. A failed attempt cannot
// replace an edit tree, and repeating conversion reuses the verified stage.
template <typename Build>
Result PublishDirectory(const fs::path& target, Build build) {
  auto pending = target;
  pending +=
      std::format(".pending-{}",
                  std::chrono::steady_clock::now().time_since_epoch().count());
  if (!fs::create_directories(pending)) {
    return std::unexpected("Cannot reserve private directory " +
                           PathText(pending));
  }
  if (auto built = build(pending); !built) {
    return std::unexpected(built.error() + "\nIncomplete work kept at " +
                           PathText(pending));
  }
  fs::rename(pending, target);
  return {};
}

Result WriteStage(const Content::Disc& disc, const fs::path& root) {
  std::string table = "lba\tsize\tform\tpath\n";
  for (const auto& file : disc.Files()) {
    if (file.directory) continue;
    if (!Content::IsDataRelativePath(file.path)) {
      return std::unexpected(file.path + ": invalid disc path");
    }
    const auto path = root / "disc" / Utf8Path(file.path);
    fs::create_directories(path.parent_path());
    std::vector<u8> bytes;
    if (file.interleaved) {
      const auto count =
          (static_cast<u64>(file.size) + Content::Disc::SectorData - 1) /
          Content::Disc::SectorData;
      bytes.resize(count * Content::Disc::SectorRaw);
      if (auto read =
              disc.ReadRawSectors(file.lba, static_cast<u32>(count), bytes);
          !read) {
        return std::unexpected(file.path + ": " + read.error());
      }
    } else {
      auto read = disc.ReadFile(file);
      if (!read) return std::unexpected(read.error());
      bytes = *std::move(read);
    }
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) return std::unexpected("Cannot write " + PathText(path));
    table += std::format("{}\t{}\t{}\t{}\n", file.lba, file.size,
                         file.interleaved ? "stream" : "raw", file.path);
  }
  if (auto written = Platform::WriteFileAtomically(
          root / Content::DataStore::ManifestName, table);
      !written) {
    return written;
  }
  return Seal(root, kSourceReceipt);
}

struct Coverage {
  std::string table = "path\tstatus\tuse\n";
  std::string previous_table = "path\tstatus\n";
  std::size_t converted = 0;
  std::size_t skipped = 0;
  std::size_t ported = 0;
  std::vector<std::string> dependencies;

  void Record(const std::string& path, std::string_view status,
              std::string_view use = {}) {
    table += std::format("{}\t{}\t{}\n", path, status, use);
    previous_table +=
        std::format("{}\t{}\n", path, use.empty() ? status : "unconverted");
  }

  void Report() const {
    Core::LogInfo("extract",
                  "runtime inventory: {} converted, {} skipped, {} "
                  "ported-code, {} tracked-compat-binary, 0 unsupported",
                  converted, skipped, ported, dependencies.size());
  }
};

Result AccountBinary(Coverage& coverage, const std::string& path, BinaryUse use,
                     const Content::ConversionManifest& manifest) {
  if (use == BinaryUse::kPortedCode) {
    ++coverage.ported;
    coverage.Record(path, "ported-code", "no-runtime-read");
    return {};
  }
  std::string_view reason = "overlay-read";
  if (use == BinaryUse::kModuleData) {
    reason = "module-data";
  } else if (use == BinaryUse::kIntroSave) {
    const auto* icon = manifest.Find(path == "MENU/OPMCIMG1.BIN"
                                         ? "image.ui.courtyard-card-icon"
                                         : "image.ui.dtok-card-icon");
    if (!icon || icon->source != path) {
      return std::unexpected(path + ": missing converted checkpoint icon");
    }
    reason = "intro-save-snapshot";
  }
  coverage.dependencies.push_back(path);
  coverage.Record(path, "tracked-compat-binary", reason);
  return {};
}

bool Skippable(const Content::DataStore& store,
               const Content::DataStore::Entry& file) {
  if (file.size <= 1 || file.path == "SYSTEM.CNF" ||
      (file.path.ends_with(".HF1") && file.size == kEmptyHelpBytes)) {
    return true;
  }
  if (!file.path.ends_with(".EVT")) return false;
  const auto bytes = store.ReadAll(file);
  return bytes &&
         std::ranges::all_of(*bytes, [](u8 byte) { return byte == 0; });
}

std::expected<Coverage, std::string> CheckRuntime(const fs::path& root) {
  Content::DataStore::ScopedOverride restore;
  auto opened = Content::DataStore::Open(root);
  if (!opened) return std::unexpected(opened.error());
  const auto* store = Content::DataStore::Get();
  if (!store || !store->Conversions() ||
      store->Entries().size() != kSourceCount) {
    return std::unexpected("Incomplete SLUS-01040 runtime inventory");
  }
  if (auto valid = store->RequireCatalog(); !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid =
          store->RequireConversions(Content::SourceVerification::kFull);
      !valid) {
    return std::unexpected(valid.error());
  }
  std::set<std::string> sources;
  for (const auto& output : store->Conversions()->outputs) {
    sources.insert(output.source);
    if (output.id != "text.catalog.en") continue;
    for (const auto& dependency : output.dependencies) {
      if (dependency.source == "MENU/ITEMHELP.BIN" ||
          dependency.source == "MENU/MENU12.BIN") {
        sources.insert(dependency.source);
      }
    }
  }
  Coverage result;
  for (const auto& file : store->Entries()) {
    const auto& path = file.path;
    if (const auto binary = DiscBinaryUse(path)) {
      if (auto valid =
              AccountBinary(result, path, *binary, *store->Conversions());
          !valid) {
        return std::unexpected(valid.error());
      }
    } else if (sources.contains(path)) {
      ++result.converted;
      result.Record(path, "converted");
    } else if (Skippable(*store, file)) {
      ++result.skipped;
      result.Record(path, "skipped");
    } else {
      return std::unexpected(path + ": unsupported or unaccounted disc file");
    }
  }
  return result;
}

Result SealRuntime(const fs::path& root) {
  auto coverage = CheckRuntime(root);
  if (!coverage) return std::unexpected(coverage.error());
  // The private verification cache embeds the staging path and file times.
  // The game recreates it after publication.
  const auto cache = root / ".cache";
  fs::remove(cache / "source-verification.json");
  fs::remove(cache / "catalog.sqlite");
  if (fs::is_directory(cache) && fs::is_empty(cache)) fs::remove(cache);
  coverage->Report();
  if (auto written = Platform::WriteFileAtomically(root / Utf8Path(kCoverage),
                                                   coverage->table);
      !written) {
    return written;
  }
  return Seal(root, kOutputReceipt);
}

bool Contains(const fs::path& parent, const fs::path& child) {
  auto position = child.begin();
  for (const auto& part : parent) {
    if (position == child.end() ||
        Platform::CompareFilePaths(part, *position) !=
            std::strong_ordering::equal) {
      return false;
    }
    ++position;
  }
  return true;
}

Result CopyRoomPreview(const fs::path& data,
                       const Content::ConversionOutput& owner,
                       const fs::path& out) {
  const auto directory = Content::RoomDirectoryOf(owner.id);
  if (!directory) return std::unexpected(directory.error());
  const auto gltf =
      std::format("{}/{}", *directory, Content::kRoomGeometryGltf);
  const auto binary =
      std::format("{}/{}", *directory, Content::kRoomGeometryBuffer);
  if (!std::ranges::contains(owner.files, gltf) ||
      !std::ranges::contains(owner.files, binary)) {
    return std::unexpected(owner.id + ": no registered room geometry");
  }
  auto bytes = ReadFileBytes(data / Utf8Path(gltf));
  if (!bytes) return std::unexpected(bytes.error());
  auto doc = Content::ParseJsonText(*bytes, gltf);
  if (!doc) return std::unexpected(doc.error());
  const Content::JsonDocument::json_pointer buffer("/buffers/0/uri");
  if (!doc->contains(buffer) ||
      doc->at(buffer) != std::string(Content::kRoomGeometryBuffer) ||
      doc->at("buffers").size() != 1) {
    return std::unexpected(gltf + ": expected the registered geometry buffer");
  }
  fs::copy_file(data / Utf8Path(binary),
                out / Utf8Path(Content::kRoomGeometryBuffer));
  if (doc->contains("images")) {
    auto& images = doc->at("images");
    if (!images.is_array()) return std::unexpected(gltf + ": invalid images");
    std::size_t index = 0;
    for (auto& image : images) {
      auto uri = Content::JsonMembers(image, gltf).String("uri");
      if (!uri) return std::unexpected(uri.error());
      constexpr std::string_view kParent = "../../";
      if (!uri->starts_with("../../textures/zone/") ||
          !uri->ends_with(".png") || !uri->contains("/bound/") ||
          !std::ranges::contains(owner.files, uri->substr(kParent.size()))) {
        return std::unexpected(gltf + ": unregistered preview image " + *uri);
      }
      auto name = std::format("image-{}.png", index++);
      fs::copy_file(data / Utf8Path(uri->substr(kParent.size())), out / name);
      image.at("uri") = name;
    }
  }
  return Platform::WriteFileAtomically(
      out / Utf8Path(Content::kRoomGeometryGltf),
      Content::FormatJsonText(*doc) + "\n");
}
}  // namespace

Result VerifyStage(const fs::path& stage) {
  return Verify(stage, kSourceReceipt);
}

Result ExportRoomPreview(const fs::path& data, std::string_view room,
                         const fs::path& output) {
  const auto target = fs::weakly_canonical(fs::absolute(output));
  if (output.empty() || fs::exists(target) ||
      Contains(fs::weakly_canonical(fs::absolute(data)), target)) {
    return std::unexpected("Choose a new preview folder outside the data root");
  }
  const auto manifest = Content::LoadConversionManifest(data);
  if (!manifest) return std::unexpected(manifest.error());
  const auto* owner = *manifest ? (**manifest).Find(room) : nullptr;
  if (!owner || owner->converter != Content::kRoomConverterName ||
      !owner->alias_of.empty()) {
    return std::unexpected(std::format("No room owner '{}'", room));
  }
  return PublishDirectory(target, [&](const fs::path& out) {
    return CopyRoomPreview(data, *owner, out);
  });
}

Result StageDisc(const fs::path& cue, const fs::path& stage) {
  if (stage.empty()) return std::unexpected("A staging directory is required");
  auto bin = Launcher::ValidateCue(cue, Launcher::CuePolicy::kRequireDeclared);
  if (!bin) return std::unexpected(bin.error());
  auto verified = Launcher::VerifyDisc(*bin);
  if (!verified) return std::unexpected(verified.error());
  if (fs::exists(stage)) return VerifyStage(stage);
  auto disc = Content::Disc::Open(verified->image);
  if (!disc) return std::unexpected(disc.error());
  const auto target = fs::absolute(stage).lexically_normal();
  return PublishDirectory(
      target.has_filename() ? target : target.parent_path(),
      [&](const fs::path& root) { return WriteStage(**disc, root); });
}

Result ValidateOutput(const fs::path& output, Validation mode) {
  if (auto valid = Verify(output, kOutputReceipt); !valid) {
    return valid;
  }
  auto report = CheckRuntime(output);
  if (!report) return std::unexpected(report.error());
  auto bytes = ReadFileBytes(output / Utf8Path(kCoverage));
  if (!bytes) return std::unexpected(bytes.error());
  const auto matches = [&](const std::string& table) {
    return std::ranges::equal(*bytes, std::as_bytes(std::span(table)));
  };
  if (!matches(report->table)) {
    if (!matches(report->previous_table)) {
      return std::unexpected(
          "coverage.tsv disagrees with the runtime inventory");
    }
    Core::LogInfo("extract", "verified previous two-column coverage.tsv");
  }
  report->Report();
  if (mode == Validation::kStrictNoBinaryDeps &&
      !report->dependencies.empty()) {
    for (const auto& path : report->dependencies) {
      Core::LogError("extract", "tracked runtime binary dependency: {}", path);
    }
    return std::unexpected(
        "Runtime binary dependencies remain; see coverage.tsv");
  }
  return {};
}

Result ConvertStage(const fs::path& stage, const fs::path& output,
                    const StagedConverter& convert) {
  if (stage.empty() || output.empty()) {
    return std::unexpected("Stage and runtime directories are required");
  }
  const auto source = fs::weakly_canonical(fs::absolute(stage));
  auto target = fs::weakly_canonical(fs::absolute(output));
  if (!target.has_filename()) target = target.parent_path();
  if (Contains(source, target) || Contains(target, source)) {
    return std::unexpected(
        "Stage and runtime directories must be separate, not nested");
  }
  if (auto verified = VerifyStage(source); !verified) {
    return verified;
  }
  if (fs::exists(target)) return ValidateOutput(target);
  const auto entries = Content::DataStore::LoadManifest(source);
  if (!entries) return std::unexpected(entries.error());
  std::vector<Content::DiscEntry> files;
  for (const auto& entry : *entries) {
    files.push_back({.path = entry.path,
                     .lba = entry.lba,
                     .size = entry.size,
                     .interleaved = entry.form == "stream"});
  }
  std::ranges::sort(files, {}, &Content::DiscEntry::path);
  auto disc = Content::Disc::Open(source / "disc");
  if (!disc) return std::unexpected(disc.error());
  return PublishDirectory(target, [&](const fs::path& root) -> Result {
    if (convert(**disc, files, root) != 0) {
      return std::unexpected(
          "Conversion failed; the runtime root was not published");
    }
    if (auto verified = VerifyStage(source); !verified) {
      return verified;
    }
    return SealRuntime(root);
  });
}
}  // namespace VS::Extract
