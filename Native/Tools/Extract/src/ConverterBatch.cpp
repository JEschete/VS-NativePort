// What every converter VS.Extract runs shares (ConverterBatch.hpp).
#include "Extract/ConverterBatch.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Launcher/Setup.hpp"
#include "Platform/AtomicFile.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
using Content::ConversionManifest;
using Content::ConversionOutput;

namespace {
namespace fs = std::filesystem;

constexpr std::string_view kDiscDirectory = "disc";
constexpr std::string_view kTemporarySuffix = ".tmp";
constexpr std::string_view kBackupSuffix = ".bak";

// Removes the directories of `file` (a '/'-separated path under root) that are
// left empty, deepest first.
std::expected<void, std::string> RemoveEmptyDirectories(const fs::path& root,
                                                        std::string_view file) {
  for (auto slash = file.rfind('/'); slash != std::string_view::npos;
       slash = file.rfind('/', slash - 1)) {
    const fs::path directory = root / Platform::Utf8Path(file.substr(0, slash));
    std::error_code error;
    if (!fs::is_directory(directory, error) ||
        !fs::is_empty(directory, error) || error) {
      return {};
    }
    fs::remove(directory, error);
    if (error) {
      return std::unexpected(std::format("cannot remove {}: {}",
                                         Platform::PathText(directory),
                                         error.message()));
    }
    if (slash == 0) return {};
  }
  return {};
}

// Removes the files that previous outputs of the `published` converters listed
// and no output of `manifest` does, with the directories that leaves empty.
// Converters can share files (each SEQ bank's output lists its owner's glTF),
// so a file stays while any output lists it.
std::expected<std::size_t, std::string> RemoveStaleFiles(
    const fs::path& root, const ConversionManifest& previous,
    const ConversionManifest& manifest,
    std::span<const ConverterBatch> published) {
  std::set<std::string_view> current;
  for (const ConversionOutput& output : manifest.outputs) {
    current.insert(output.files.begin(), output.files.end());
  }
  std::set<std::string_view> removed_files;
  std::size_t removed = 0;
  for (const ConversionOutput& output : previous.outputs) {
    if (std::ranges::none_of(published, [&](const ConverterBatch& batch) {
          return output.converter == batch.name;
        })) {
      continue;
    }
    for (const std::string& file : output.files) {
      if (current.contains(file) || !removed_files.insert(file).second) {
        continue;
      }
      std::error_code error;
      if (fs::remove(root / Platform::Utf8Path(file), error)) ++removed;
      if (error) {
        return std::unexpected(
            std::format("cannot remove {}: {}", file, error.message()));
      }
      if (auto pruned = RemoveEmptyDirectories(root, file); !pruned) {
        return std::unexpected(pruned.error());
      }
    }
  }
  return removed;
}

std::expected<void, std::string> MakeDirectories(const fs::path& directory) {
  std::error_code error;
  fs::create_directories(directory, error);
  if (error) {
    return std::unexpected(std::format("cannot create {}: {}",
                                       Platform::PathText(directory),
                                       error.message()));
  }
  return {};
}

struct OutputFileState {
  fs::path target;
  fs::path temporary;
  fs::path backup;
  bool existed = false;
  bool staged = false;
  bool preserved = false;
  bool published = false;
};

bool IsOutputPath(std::string_view path) {
  if (!Content::IsDataRelativePath(path)) return false;
  for (const auto part : std::views::split(path, '/')) {
    const std::string_view name(part.begin(), part.end());
    if (name.ends_with('.') || name.ends_with(' ')) return false;
  }
  return true;
}

std::expected<fs::file_status, std::string> OutputStatus(const fs::path& path) {
  std::error_code error;
  const auto status = fs::symlink_status(path, error);
  if (error && error != std::errc::no_such_file_or_directory) {
    return std::unexpected(std::format(
        "cannot inspect {}: {}", Platform::PathText(path), error.message()));
  }
  return status;
}

struct OutputPathLess {
  bool operator()(const fs::path& left, const fs::path& right) const {
    return Platform::CompareFilePaths(left, right) < 0;
  }
};

std::expected<void, std::string> ReserveOutputPath(
    const fs::path& path, std::set<fs::path, OutputPathLess>& paths) {
  const auto conflict = std::unexpected("overlapping output/staging path " +
                                        Platform::PathText(path));
  const auto key = path.lexically_normal().make_preferred();
  try {
    if (!paths.insert(key).second) return conflict;
    const fs::path prefix(key.native() + fs::path::preferred_separator);
    const auto child = paths.lower_bound(prefix);
    if (child != paths.end() &&
        Platform::CompareFilePaths(
            fs::path(child->native().substr(0, prefix.native().size())),
            prefix) == 0) {
      return conflict;
    }
    for (auto parent = key.parent_path(); parent != parent.root_path();
         parent = parent.parent_path()) {
      if (paths.contains(parent)) return conflict;
    }
  } catch (const std::system_error& error) {
    return std::unexpected(Platform::PathText(path) + ": " + error.what());
  }
  return {};
}

std::expected<std::vector<OutputFileState>, std::string> PlanOutputFiles(
    const fs::path& directory, std::span<const OutputBytes> files) {
  std::vector<OutputFileState> planned;
  std::set<fs::path, OutputPathLess> paths;
  for (const auto& file : files) {
    if (!IsOutputPath(file.name)) {
      return std::unexpected("invalid output path " + std::string(file.name));
    }
    OutputFileState state;
    state.target = directory / Platform::Utf8Path(file.name);
    state.temporary = state.target;
    state.temporary += kTemporarySuffix;
    state.backup = state.target;
    state.backup += kBackupSuffix;
    for (const auto& path : {state.target, state.temporary, state.backup}) {
      if (auto reserved = ReserveOutputPath(path, paths); !reserved) {
        return std::unexpected(reserved.error());
      }
      auto status = OutputStatus(path);
      if (!status) return std::unexpected(status.error());
      if (path == state.target) {
        state.existed = fs::exists(*status);
        if (state.existed && !fs::is_regular_file(*status)) {
          return std::unexpected("output is not a regular file: " +
                                 Platform::PathText(path));
        }
      } else if (fs::exists(*status)) {
        return std::unexpected("output staging path already exists: " +
                               Platform::PathText(path));
      }
    }
    planned.push_back(std::move(state));
  }
  return planned;
}

std::expected<void, std::string> StageOutputFiles(
    std::span<OutputFileState> states, std::span<const OutputBytes> files) {
  for (std::size_t at = 0; at < files.size(); ++at) {
    auto& state = states[at];
    if (auto created = MakeDirectories(state.temporary.parent_path());
        !created) {
      return created;
    }
    if (!files[at].staged.empty()) {
      std::error_code error;
      fs::rename(files[at].staged, state.temporary, error);
      if (error) {
        return std::unexpected(std::format("cannot stage {}: {}",
                                           files[at].name, error.message()));
      }
      state.staged = true;
      continue;
    }
    const auto bytes = files[at].bytes;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()),
                                bytes.size());
    if (auto written = Platform::WriteFileAtomically(state.temporary, text);
        !written) {
      return written;
    }
    state.staged = true;
  }
  return {};
}

std::expected<void, std::string> ReplaceOutputFiles(
    std::span<OutputFileState> states) {
  for (auto& state : states) {
    std::error_code error;
    if (state.existed) {
      fs::rename(state.target, state.backup, error);
      if (error) {
        return std::unexpected(std::format("cannot preserve {}: {}",
                                           Platform::PathText(state.target),
                                           error.message()));
      }
      state.preserved = true;
    }
    fs::rename(state.temporary, state.target, error);
    if (error) {
      return std::unexpected(std::format("cannot replace {}: {}",
                                         Platform::PathText(state.target),
                                         error.message()));
    }
    state.staged = false;
    state.published = true;
  }
  return {};
}

void RemoveOutputFile(const fs::path& path, std::string& errors) {
  std::error_code error;
  fs::remove(path, error);
  if (error) {
    errors += std::format("; cannot remove {}: {}", Platform::PathText(path),
                          error.message());
  }
}

std::string RollBackOutputFiles(std::span<OutputFileState> states,
                                std::string failure) {
  for (auto at = states.rbegin(); at != states.rend(); ++at) {
    if (at->preserved) {
      std::error_code error;
      fs::rename(at->backup, at->target, error);
      if (error) {
        failure += std::format("; cannot restore {} from {}: {}",
                               Platform::PathText(at->target),
                               Platform::PathText(at->backup), error.message());
      }
    } else if (at->published) {
      RemoveOutputFile(at->target, failure);
    }
    if (at->staged) RemoveOutputFile(at->temporary, failure);
  }
  return failure;
}

ConversionManifest PublicationManifest(
    const ConversionManifest& previous,
    std::span<const ConverterBatch> batches) {
  ConversionManifest manifest = previous;
  manifest.extractor_version = std::string(Content::kExtractorVersion);
  for (const auto& batch : batches) {
    ReplaceConverterOutputs(manifest, batch.name, batch.version, batch.outputs);
  }
  return manifest;
}

std::expected<void, std::string> CheckPreparedFiles(
    const fs::path& root, std::span<const ConverterBatch> batches,
    std::span<const OutputBytes> files) {
  std::set<std::string_view> converters, declared, pending;
  for (const auto& batch : batches) {
    if (!converters.insert(batch.name).second) {
      return std::unexpected("duplicate publication batch " +
                             std::string(batch.name));
    }
    for (const auto& output : batch.outputs) {
      if (output.converter != batch.name) {
        return std::unexpected(output.id +
                               ": output converter differs from "
                               "its publication batch");
      }
      declared.insert(output.files.begin(), output.files.end());
    }
  }
  for (const auto& file : files) {
    if (!declared.contains(file.name)) {
      return std::unexpected(std::string(file.name) +
                             ": prepared file is not listed by a batch");
    }
    pending.insert(file.name);
  }
  for (const auto file : declared) {
    if (pending.contains(file)) continue;
    auto status = OutputStatus(root / Platform::Utf8Path(file));
    if (!status) return std::unexpected(status.error());
    if (!fs::is_regular_file(*status)) {
      return std::unexpected(std::string(file) +
                             ": missing retained publication file");
    }
  }
  return {};
}

}  // namespace

std::expected<std::vector<std::byte>, std::string> ReadFileBytes(
    const fs::path& path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) {
    return std::unexpected(
        std::format("cannot open {}", Platform::PathText(path)));
  }

  const std::streamoff size = input.tellg();
  std::vector<std::byte> bytes;
  if (size < 0 || static_cast<std::uintmax_t>(size) > bytes.max_size() ||
      size > std::numeric_limits<std::streamsize>::max()) {
    return std::unexpected(
        std::format("cannot size {}", Platform::PathText(path)));
  }
  bytes.resize(static_cast<std::size_t>(size));
  input.seekg(0, std::ios::beg);
  if (!input) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  if (size != 0) {
    input.read(reinterpret_cast<char*>(bytes.data()),
               static_cast<std::streamsize>(size));
  }
  if (input.gcount() != static_cast<std::streamsize>(size)) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  return bytes;
}

std::expected<SourceFile, std::string> ReadSource(const fs::path& root,
                                                  std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(kDiscDirectory) /
                             Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  return SourceFile{.path = std::string(path), .bytes = std::move(*bytes)};
}

std::string HashOf(const SourceFile& source) {
  return Core::Sha256Hex(source.bytes);
}

SourceHashes::SourceHashes(fs::path root) : root_(std::move(root)) {}

std::expected<std::string, std::string> SourceHashes::Of(
    std::string_view path) {
  if (const auto found = hashes_.find(path); found != hashes_.end()) {
    return found->second;
  }
  auto source = ReadSource(root_, path);
  if (!source) return std::unexpected(source.error());
  return hashes_.emplace(std::string(path), HashOf(*source)).first->second;
}

const ConversionOutput* PresentOutput(const fs::path& root,
                                      const ConversionOutput* output) {
  std::error_code error;
  const bool present =
      std::ranges::all_of(output->files, [&](const std::string& file) {
        return fs::is_regular_file(root / Platform::Utf8Path(file), error);
      });
  return present ? output : nullptr;
}

const ConversionOutput* MatchingOutput(const ConversionManifest& manifest,
                                       const fs::path& root,
                                       const ConversionOutput& expected) {
  const ConversionOutput* output = manifest.Find(expected.id);
  if (output == nullptr || output->files.empty()) return nullptr;
  ConversionOutput recorded = *output;
  recorded.files.clear();
  return recorded == expected ? PresentOutput(root, output) : nullptr;
}

ConverterBatch StartBatch(const ConversionManifest& previous,
                          std::string_view name, std::uint32_t version,
                          bool force) {
  const auto found = previous.converters.find(name);
  return {.name = name,
          .version = version,
          .reuse = !force && found != previous.converters.end() &&
                   found->second == version,
          .outputs = {}};
}

std::expected<void, std::string> CheckAuthoringOwnership(
    const ConversionManifest& previous, const fs::path& root,
    const ConversionOutput& output, bool force) {
  const auto* recorded = previous.Find(output.id);
  for (const auto& file : output.files) {
    for (const auto& owner : previous.outputs) {
      if (owner.id != output.id &&
          std::ranges::find(owner.files, file) != owner.files.end()) {
        return std::unexpected(file + ": output belongs to another converter");
      }
    }
    if (!fs::exists(root / Platform::Utf8Path(file))) continue;
    if (recorded == nullptr || recorded->converter != output.converter ||
        std::ranges::find(recorded->files, file) == recorded->files.end()) {
      return std::unexpected(
          file + ": refusing to overwrite a foreign authoring file");
    }
    if (!force && (recorded->source != output.source ||
                   recorded->source_sha256 != output.source_sha256 ||
                   recorded->dependencies != output.dependencies)) {
      return std::unexpected(file +
                             ": source or dependencies changed; preserve "
                             "authored edits or "
                             "explicitly use --force");
    }
  }
  return {};
}

std::expected<bool, std::string> RecordAuthoringOutput(
    const ConversionManifest& previous, const fs::path& root,
    ConverterBatch& batch, ConversionOutput output, bool force) {
  ConversionOutput expected = output;
  expected.files.clear();
  const auto* old = MatchingOutput(previous, root, expected);
  if (batch.reuse && old != nullptr && old->files == output.files) {
    batch.outputs.push_back(*old);
    return false;
  }
  if (auto owned = CheckAuthoringOwnership(previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  batch.outputs.push_back(std::move(output));
  return true;
}

std::expected<RunStart, std::string> StartRun(const fs::path& root) {
  auto entries = Content::DataStore::LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  return RunStart{.entries = std::move(*entries),
                  .previous = loaded->value_or(ConversionManifest{})};
}

std::expected<std::size_t, std::string> PublishBatches(
    const fs::path& root, const ConversionManifest& previous,
    std::span<const ConverterBatch> batches) {
  const auto manifest = PublicationManifest(previous, batches);
  if (auto written = WriteRegisteredFiles(root, manifest, {}); !written) {
    return std::unexpected(written.error());
  }
  auto removed = RemoveStaleFiles(root, previous, manifest, batches);
  if (!removed) {
    return std::unexpected("outputs committed, stale cleanup failed: " +
                           removed.error());
  }
  return removed;
}

std::expected<void, std::string> WriteRegisteredFiles(
    const fs::path& root, const ConversionManifest& manifest,
    std::span<const OutputBytes> files) {
  const auto text = FormatConversionManifest(manifest);
  if (!text) return std::unexpected(text.error());
  std::vector<OutputBytes> pending(files.begin(), files.end());
  pending.push_back(
      {Content::kConversionManifestName, std::as_bytes(std::span(*text))});
  return WriteOutputFiles(root, pending);
}

std::expected<std::size_t, std::string> PublishPreparedBatches(
    const fs::path& root, const ConversionManifest& previous,
    std::span<const ConverterBatch> batches,
    std::span<const OutputBytes> files) {
  const auto manifest = PublicationManifest(previous, batches);
  if (auto valid = CheckPreparedFiles(root, batches, files); !valid) {
    return std::unexpected(valid.error());
  }
  if (auto written = WriteRegisteredFiles(root, manifest, files); !written) {
    return std::unexpected(written.error());
  }
  auto removed = RemoveStaleFiles(root, previous, manifest, batches);
  if (!removed) {
    return std::unexpected("outputs committed, stale cleanup failed: " +
                           removed.error());
  }
  return removed;
}

namespace {
using Owners = std::map<std::string_view, std::vector<const ConversionOutput*>>;
using OutputIndex = std::map<std::string_view, const ConversionOutput*>;

std::expected<bool, std::string> SamePayload(const fs::path& path,
                                             const OutputBytes& file) {
  if (!file.staged.empty()) {
    auto original = Launcher::Sha256File(path);
    if (!original) return std::unexpected(original.error());
    auto generated = Launcher::Sha256File(file.staged);
    if (!generated) return std::unexpected(generated.error());
    return *original == *generated;
  }
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  return std::ranges::equal(*bytes, file.bytes);
}

// A batch can have many owners for one file (zone tables, bound images or
// shared animation buffers). A new claimant cannot displace a foreign owner.
std::expected<void, std::string> CheckImportOwners(
    const ConversionManifest& previous, std::span<const ConverterBatch> batches,
    const Owners& owners, const OutputIndex& outputs, std::string_view file,
    bool exists, bool repairing) {
  const auto found = owners.find(file);
  if (found == owners.end()) {
    if (!exists) return {};
    return std::unexpected(std::string(file) + ": foreign authoring file");
  }
  bool retained = false;
  for (const auto* old : found->second) {
    const auto batch =
        std::ranges::find(batches, old->converter, &ConverterBatch::name);
    if (batch == batches.end()) {
      return std::unexpected(std::string(file) +
                             ": output belongs to another converter");
    }
    auto owner = outputs.find(old->id);
    // An input change may retire a SEQ co-owner while its SHP still owns
    // the shared model. A partial repair cannot retire any owner.
    if (!repairing && owner == outputs.end()) continue;
    if (owner != outputs.end() && !owner->second->alias_of.empty()) {
      owner = outputs.find(owner->second->alias_of);
    }
    if (owner == outputs.end() || owner->second->converter != old->converter ||
        std::ranges::find(owner->second->files, file) ==
            owner->second->files.end()) {
      return std::unexpected(std::string(file) + ": conflicting owner " +
                             old->id);
    }
    retained = true;
    const auto* current = owner->second;
    if (repairing &&
        (old->source != current->source ||
         old->source_sha256 != current->source_sha256 ||
         old->dependencies != current->dependencies ||
         previous.converters.at(old->converter) != batch->version)) {
      return std::unexpected(std::string(file) +
                             ": inputs changed during repair; "
                             "back up edits before --force");
    }
  }
  if (!retained) {
    return std::unexpected(std::string(file) + ": no continuing import owner");
  }
  return {};
}
}  // namespace

std::expected<std::size_t, std::string> PublishImports(
    const fs::path& root, const ConversionManifest& previous,
    std::span<const ConverterBatch> batches, std::span<const OutputBytes> files,
    bool force) {
  Owners owners;
  OutputIndex outputs;
  for (const auto& batch : batches) {
    for (const auto& output : batch.outputs)
      outputs.emplace(output.id, &output);
  }
  for (const auto& output : previous.outputs) {
    for (const auto& file : output.files) owners[file].push_back(&output);
  }
  std::set<std::string_view> missing;
  bool repair = false;
  for (const auto& file : files) {
    auto status = OutputStatus(root / Platform::Utf8Path(file.name));
    if (!status) return std::unexpected(status.error());
    if (!fs::exists(*status)) {
      missing.insert(file.name);
      if (!force && owners.contains(file.name)) repair = true;
    }
  }
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    const bool exists = !missing.contains(file.name);
    if (auto owned = CheckImportOwners(previous, batches, owners, outputs,
                                       file.name, exists, repair);
        !owned) {
      return std::unexpected(owned.error());
    }
    if (repair && exists) {
      auto same = SamePayload(root / Platform::Utf8Path(file.name), file);
      if (!same) return std::unexpected(same.error());
      if (!*same) {
        return std::unexpected(std::format(
            "{}: edited survivor of incomplete conversion (missing {}); "
            "restore the companion or back up edits before --force",
            file.name, *missing.begin()));
      }
      continue;
    }
    pending.push_back(file);
  }
  return PublishPreparedBatches(root, previous, batches, pending);
}

OutputStaging::~OutputStaging() {
  if (directory_.empty()) return;
  std::error_code error;
  fs::remove_all(directory_, error);
  if (error) {
    Core::LogError("extract", "cannot clean staging {}: {}",
                   Platform::PathText(directory_), error.message());
  }
}

std::expected<fs::path, std::string> OutputStaging::Create(
    const fs::path& root) {
  const auto path =
      root /
      std::format(".conversion-{}",
                  std::chrono::steady_clock::now().time_since_epoch().count());
  std::error_code error;
  if (!directory_.empty() || !fs::create_directory(path, error)) {
    return std::unexpected("cannot reserve staging " +
                           Platform::PathText(path) + ": " + error.message());
  }
  directory_ = path;
  return path;
}

std::vector<OutputBytes> OutputStaging::Files() {
  for (const auto& entry : fs::recursive_directory_iterator(directory_)) {
    if (entry.is_directory()) continue;
    const auto name =
        entry.path().lexically_relative(directory_).generic_u8string();
    staged_.emplace(std::string(name.begin(), name.end()), entry.path());
  }
  std::vector<OutputBytes> files;
  for (const auto& [name, path] : staged_) {
    files.push_back({name, {}, path});
  }
  return files;
}

std::expected<std::size_t, std::string> OutputStaging::Publish(
    const fs::path& root, const ConversionManifest& previous,
    std::span<const ConverterBatch> batches, bool force) {
  return PublishImports(root, previous, batches, Files(), force);
}

std::expected<std::size_t, std::string> PublishUnchanged(
    const fs::path& root, const ConversionManifest& previous,
    ConverterBatch& batch, std::vector<ConversionOutput> kept) {
  batch.outputs = std::move(kept);
  return PublishBatches(root, previous, std::span(&batch, 1));
}

std::expected<std::size_t, std::string> PublishAuthoredBatch(
    const ConversionManifest& previous, const fs::path& root,
    ConverterBatch& batch, const ConversionOutput& output, bool force,
    const std::function<std::expected<void, std::string>(const fs::path&)>&
        write) {
  if (const auto owned = CheckAuthoringOwnership(previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  OutputStaging staging;
  auto directory = staging.Create(root);
  if (!directory) return std::unexpected(directory.error());
  if (auto written = write(*directory); !written) {
    return std::unexpected(written.error());
  }
  batch.outputs.push_back(output);
  return PublishPreparedBatches(root, previous, std::span(&batch, 1),
                                staging.Files());
}

std::expected<void, std::string> WriteOutputFiles(
    const fs::path& directory, std::span<const OutputBytes> files) {
  if (auto created = MakeDirectories(directory); !created) {
    return created;
  }
  auto states = PlanOutputFiles(directory, files);
  if (!states) return std::unexpected(states.error());
  if (auto staged = StageOutputFiles(*states, files); !staged) {
    return std::unexpected(RollBackOutputFiles(*states, staged.error()));
  }
  if (auto replaced = ReplaceOutputFiles(*states); !replaced) {
    return std::unexpected(RollBackOutputFiles(*states, replaced.error()));
  }
  std::string errors;
  for (const auto& state : *states) {
    if (state.preserved) RemoveOutputFile(state.backup, errors);
  }
  if (!errors.empty()) {
    return std::unexpected("outputs committed, backup cleanup failed" + errors);
  }
  return {};
}

}  // namespace VS::Extract
