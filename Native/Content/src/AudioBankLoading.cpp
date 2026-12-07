#include "Content/AudioBankLoading.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Content/AudioBank.hpp"
#include "Content/AudioBankJson.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

std::expected<std::string_view, std::string> MetadataFile(
    const ConversionOutput& output) {
  std::string_view metadata;
  for (const auto& file : output.files) {
    if (file != "bank.json" && !file.ends_with("/bank.json")) continue;
    if (!metadata.empty()) {
      return std::unexpected(std::format(
          "{}: multiple bank.json files are registered", output.id));
    }
    metadata = file;
  }
  if (metadata.empty()) {
    return std::unexpected(
        std::format("{}: no bank.json file is registered", output.id));
  }
  return metadata;
}

std::expected<void, std::string> BindInstruments(AudioBankResource& resource,
                                                 const DataStore& store,
                                                 const ConversionOutput& output,
                                                 std::string_view metadata) {
  const auto separator = metadata.rfind('/');
  const auto directory = separator == std::string_view::npos
                             ? std::string_view{}
                             : metadata.substr(0, separator + 1);
  for (std::size_t index = 0; index < resource.bank.instruments.size();
       ++index) {
    if (!resource.bank.instruments[index].available) {
      resource.instrument_files.emplace_back(std::nullopt);
      continue;
    }
    const auto stem = std::format("{}{}", directory, index);
    for (const auto extension : std::array{".sfz", ".wav"}) {
      const auto file = stem + extension;
      if (std::ranges::find(output.files, file) == output.files.end()) {
        return std::unexpected(
            std::format("{}: instrument {} requires registered file {}",
                        resource.id, index, file));
      }
    }
    resource.instrument_files.emplace_back(store.Root() /
                                           Platform::Utf8Path(stem + ".sfz"));
  }
  return {};
}

}  // namespace

std::expected<AudioBankResource, std::string> LoadAudioBankResource(
    const DataStore& store, std::string_view id) {
  if (!IsContentId(id)) {
    return std::unexpected(std::format("invalid wave-bank identity '{}'", id));
  }
  if (auto valid = store.RequireConversion(
          id, {kWaveBankConverterName, kWaveBankConverterVersion});
      !valid) {
    return std::unexpected(valid.error());
  }
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected(
        std::format("{}: no conversion manifest is loaded", id));
  }
  const auto* output = manifest->Find(id);
  const auto* files = output == nullptr ? nullptr : manifest->FilesOf(*output);
  if (files == nullptr) {
    return std::unexpected(
        std::format("{}: no wave-bank file owner is registered", id));
  }
  auto metadata = MetadataFile(*files);
  if (!metadata) return std::unexpected(metadata.error());
  auto bytes = DirectoryFileReader(store.Root())(std::string(*metadata));
  if (!bytes) {
    return std::unexpected(std::format("{}: cannot read {}", id, *metadata));
  }
  auto json = ParseJsonText(*bytes, *metadata);
  if (!json) return std::unexpected(json.error());
  auto bank = AudioBankOf(*json, *metadata);
  if (!bank) return std::unexpected(bank.error());
  AudioBankResource resource{
      .id = std::string(id), .bank = *std::move(bank), .instrument_files = {}};
  if (auto bound = BindInstruments(resource, store, *files, *metadata);
      !bound) {
    return std::unexpected(bound.error());
  }
  return resource;
}

}  // namespace VS::Content
