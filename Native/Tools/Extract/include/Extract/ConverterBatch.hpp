#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/SourceBytes.hpp"

// What every converter VS.Extract runs shares: reading an extracted disc file,
// keeping outputs whose inputs are unchanged, writing output files in place
// of the old ones, and recording a run in manifest.json.
namespace VS::Extract {
namespace Content = VS::Content;

struct SourceFile {
  std::string path;  // disc path, '/'-separated
  std::vector<std::byte> bytes;
};

[[nodiscard]] std::expected<std::vector<std::byte>, std::string> ReadFileBytes(
    const std::filesystem::path& path);
// The extracted disc file root\disc\<path>.
[[nodiscard]] std::expected<SourceFile, std::string> ReadSource(
    const std::filesystem::path& root, std::string_view path);
// Its bytes' SHA-256, as manifest.json records it.
[[nodiscard]] std::string HashOf(const SourceFile& source);

// Content fingerprints shared by a conversion batch, never cached across runs.
class SourceHashes {
 public:
  explicit SourceHashes(std::filesystem::path root);
  [[nodiscard]] std::expected<std::string, std::string> Of(
      std::string_view path);

 private:
  std::filesystem::path root_;
  std::map<std::string, std::string, std::less<>> hashes_;
};

// Reads one disc file by its '/'-separated path.
using SourceRead = std::expected<SourceFile, std::string>;
using SourceReader = std::function<SourceRead(std::string_view)>;

// `output` when every file it lists exists under `root`, else nullptr.
[[nodiscard]] const Content::ConversionOutput* PresentOutput(
    const std::filesystem::path& root, const Content::ConversionOutput* output);

// The manifest's output with `expected`'s id when it records everything
// `expected` does but the files (`expected` lists none), and its files exist
// under `root`; else nullptr.
[[nodiscard]] const Content::ConversionOutput* MatchingOutput(
    const Content::ConversionManifest& manifest,
    const std::filesystem::path& root,
    const Content::ConversionOutput& expected);

// One converter's outputs in a run, kept unchanged or newly converted.
struct ConverterBatch {
  std::string_view name;
  std::uint32_t version = 0;
  bool reuse = false;  // the previous outputs are from this version
  std::vector<Content::ConversionOutput> outputs;
};

[[nodiscard]] ConverterBatch StartBatch(
    const Content::ConversionManifest& previous, std::string_view name,
    std::uint32_t version, bool force);

// Refuses to convert `output` over files that another converter lists, files
// that exist but this converter did not write, and (unless `force`) authored
// files whose recorded primary/dependency source paths or hashes differ.
[[nodiscard]] std::expected<void, std::string> CheckAuthoringOwnership(
    const Content::ConversionManifest& previous,
    const std::filesystem::path& root, const Content::ConversionOutput& output,
    bool force);

// Records `output` in `batch`: the previous output when the batch reuses its
// version's outputs and the previous one matches `output` with the same
// files, else `output` once CheckAuthoringOwnership allows it. Returns whether
// `output`'s files must be written.
[[nodiscard]] std::expected<bool, std::string> RecordAuthoringOutput(
    const Content::ConversionManifest& previous,
    const std::filesystem::path& root, ConverterBatch& batch,
    Content::ConversionOutput output, bool force);

// What a conversion run starts from: the extracted files files.tsv lists and
// the previous manifest.json (empty before the first run).
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct RunStart {
  std::vector<Content::DataStore::Entry> entries;
  Content::ConversionManifest previous;
};

[[nodiscard]] std::expected<RunStart, std::string> StartRun(
    const std::filesystem::path& root);

// Records `batches` in place of their converters' previous outputs, writes
// manifest.json, then removes the files those converters' previous outputs
// listed that no output in the new manifest does, and returns how many it
// removed. A file that several outputs share stays while any of them lists it.
// Removal comes last, so a failed removal leaves only unlisted files.
[[nodiscard]] std::expected<std::size_t, std::string> PublishBatches(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    std::span<const ConverterBatch> batches);

// A single converter's run: writes its converted files with `write`, then
// records `batch` (PublishBatches), and returns how many stale files it
// removed. Nothing is recorded when a write fails.
[[nodiscard]] std::expected<std::size_t, std::string> PublishBatch(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, const ConverterBatch& batch,
    const std::function<std::expected<void, std::string>()>& write);

// A run that writes nothing because every output is unchanged: records `kept`
// as `batch`'s outputs (PublishBatches) and returns how many stale files it
// removed.
[[nodiscard]] std::expected<std::size_t, std::string> PublishUnchanged(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, ConverterBatch& batch,
    std::vector<Content::ConversionOutput> kept);

// An authored-table converter's last step: refuses to convert `output` over
// files it does not own (CheckAuthoringOwnership), records `output` in
// `batch`, then writes and publishes like PublishBatch.
[[nodiscard]] std::expected<std::size_t, std::string> PublishAuthoredBatch(
    const Content::ConversionManifest& previous,
    const std::filesystem::path& root, ConverterBatch& batch,
    const Content::ConversionOutput& output, bool force,
    const std::function<std::expected<void, std::string>()>& write);

// A file to write: its name and its bytes.
struct OutputBytes {
  std::string_view name;
  std::span<const std::byte> bytes;
  // An owned, already written staging file instead of a borrowed byte span.
  std::filesystem::path staged{};
};

// For original imports (not intentional authoring migrations). Shared paths
// must retain their owners. During partial repair never rewrite a survivor.
[[nodiscard]] std::expected<std::size_t, std::string> PublishImports(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    std::span<const ConverterBatch> batches, std::span<const OutputBytes> files,
    bool force);

// Private scratch for streaming encoders. The published transaction consumes
// its files by rename, not by loading the complete batch into memory.
class OutputStaging {
 public:
  OutputStaging() = default;
  ~OutputStaging();
  OutputStaging(const OutputStaging&) = delete;
  OutputStaging& operator=(const OutputStaging&) = delete;
  OutputStaging(OutputStaging&&) = delete;
  OutputStaging& operator=(OutputStaging&&) = delete;

  [[nodiscard]] std::expected<std::filesystem::path, std::string> Create(
      const std::filesystem::path& root);
  [[nodiscard]] std::expected<std::size_t, std::string> Publish(
      const std::filesystem::path& root,
      const Content::ConversionManifest& previous,
      std::span<const ConverterBatch> batches, bool force);

 private:
  std::filesystem::path directory_;
};

[[nodiscard]] std::expected<void, std::string> WriteRegisteredFiles(
    const std::filesystem::path& root,
    const Content::ConversionManifest& manifest,
    std::span<const OutputBytes> files);

// Publishes prepared files and the validated manifest in one rollback batch.
// Callers validate content and authoring ownership before calling. Every file
// must belong to a supplied batch; listed files not supplied must already
// exist. Stale files are removed only after commit. Cleanup errors explicitly
// report that the complete new outputs are committed. Shares WriteOutputFiles'
// limits.
[[nodiscard]] std::expected<std::size_t, std::string> PublishPreparedBatches(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    std::span<const ConverterBatch> batches,
    std::span<const OutputBytes> files);

namespace source_bytes = VS::Content::source_bytes;

// Writes every file under `directory` (created if needed) through a temporary
// file, replacing each only after all are written. Requires nonconcurrent
// publication. Refuses overlapping paths, trailing-dot/space path components
// or pre-existing .tmp/.bak entries. Path ordering follows Windows case rules.
// A failed replacement restores previous files and removes newly added ones;
// failed rollback retains backups and reports their paths. Cleanup failure
// after commit is reported explicitly with the complete new file set retained.
// This is not crash recovery or atomic visibility to concurrent readers.
[[nodiscard]] std::expected<void, std::string> WriteOutputFiles(
    const std::filesystem::path& directory, std::span<const OutputBytes> files);

// Writes each name and text of `texts` as WriteOutputFiles does; the number of
// files written.
template <typename Texts>
[[nodiscard]] std::expected<std::size_t, std::string> WriteTextFiles(
    const std::filesystem::path& directory, const Texts& texts) {
  std::vector<OutputBytes> files;
  for (const auto& [name, text] : texts) {
    files.push_back({.name = name, .bytes = std::as_bytes(std::span(text))});
  }
  if (files.empty()) return 0;
  if (auto written = WriteOutputFiles(directory, files); !written) {
    return std::unexpected(written.error());
  }
  return files.size();
}

}  // namespace VS::Extract
