// What every converter VS.Extract runs shares (ConverterBatch.hpp).
#include "Extract/ConverterBatch.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
using Content::ConversionManifest;
using Content::ConversionOutput;

namespace {
namespace fs = std::filesystem;

constexpr std::string_view kDiscDirectory = "disc";
constexpr std::string_view kTemporarySuffix = ".tmp";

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
    if (!force && recorded->source_sha256 != output.source_sha256) {
      return std::unexpected(file +
                             ": source changed; preserve authored edits or "
                             "explicitly use --force");
    }
  }
  return {};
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
  ConversionManifest manifest = previous;
  manifest.extractor_version = std::string(Content::kExtractorVersion);
  for (const ConverterBatch& batch : batches) {
    ReplaceConverterOutputs(manifest, batch.name, batch.version, batch.outputs);
  }
  if (auto written = WriteConversionManifest(root, manifest); !written) {
    return std::unexpected(written.error());
  }
  return RemoveStaleFiles(root, previous, manifest, batches);
}

std::expected<std::size_t, std::string> PublishBatch(
    const fs::path& root, const ConversionManifest& previous,
    const ConverterBatch& batch,
    const std::function<std::expected<void, std::string>()>& write) {
  if (auto written = write(); !written) {
    return std::unexpected(written.error());
  }
  return PublishBatches(root, previous, std::span(&batch, 1));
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
    const std::function<std::expected<void, std::string>()>& write) {
  if (const auto owned = CheckAuthoringOwnership(previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  batch.outputs.push_back(output);
  return PublishBatch(root, previous, batch, write);
}

std::expected<void, std::string> WriteOutputFiles(
    const fs::path& directory, std::span<const OutputBytes> files) {
  if (auto created = MakeDirectories(directory); !created) {
    return created;
  }
  std::vector<fs::path> staged;
  const auto discard = [&staged] {
    std::error_code ignored;
    for (const fs::path& path : staged) fs::remove(path, ignored);
  };
  for (const OutputBytes& file : files) {
    fs::path temporary = directory / Platform::Utf8Path(std::format(
                                         "{}{}", file.name, kTemporarySuffix));
    // A name may hold '/'-separated directories of its own.
    if (auto created = MakeDirectories(temporary.parent_path()); !created) {
      discard();
      return created;
    }
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    staged.push_back(temporary);
    output.write(reinterpret_cast<const char*>(file.bytes.data()),
                 static_cast<std::streamsize>(file.bytes.size()));
    output.close();
    if (!output) {
      discard();
      return std::unexpected(
          std::format("cannot write {}", Platform::PathText(temporary)));
    }
  }
  for (std::size_t index = 0; index < files.size(); ++index) {
    const fs::path target = directory / Platform::Utf8Path(files[index].name);
    std::error_code error;
    fs::rename(staged[index], target, error);
    if (error) {
      return std::unexpected(std::format("cannot replace {}: {}",
                                         Platform::PathText(target),
                                         error.message()));
    }
  }
  return {};
}

namespace source_bytes {
namespace {
constexpr unsigned kByteBits = 8;
constexpr unsigned kHexRadix = 16;
constexpr unsigned kDecimalRadix = 10;
}  // namespace

std::uint32_t Read(std::span<const std::byte> bytes, std::size_t offset,
                   std::size_t width) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < width; ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[offset + index])
             << (index * kByteBits);
  }
  return value;
}

void Append(std::vector<std::byte>& bytes, std::uint32_t value,
            std::size_t width) {
  for (std::size_t index = 0; index < width; ++index) {
    bytes.push_back(static_cast<std::byte>(value & UINT8_MAX));
    value >>= kByteBits;
  }
}

std::string Hex(std::span<const std::byte> bytes) {
  std::string result;
  for (const auto value : bytes) {
    result += std::format("{:02x}", std::to_integer<unsigned>(value));
  }
  return result;
}

std::optional<std::vector<std::byte>> Unhex(std::string_view hex) {
  if (hex.size() % 2 != 0) return std::nullopt;
  const auto digit = [](char c) {
    return c >= '0' && c <= '9'   ? c - '0'
           : c >= 'a' && c <= 'f' ? c - 'a' + static_cast<int>(kDecimalRadix)
                                  : -1;
  };
  std::vector<std::byte> bytes;
  for (std::size_t at = 0; at < hex.size(); at += 2) {
    const int high = digit(hex[at]);
    const int low = digit(hex[at + 1]);
    if (high < 0 || low < 0) return std::nullopt;
    bytes.push_back(
        static_cast<std::byte>(high * static_cast<int>(kHexRadix) + low));
  }
  return bytes;
}
}  // namespace source_bytes

}  // namespace VS::Extract
