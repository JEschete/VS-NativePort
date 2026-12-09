#pragma once

#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>

#include "Content/AssetCatalog.hpp"
#include "Content/JsonText.hpp"

namespace VS::test_support {

// The asset a test audio catalog lists as music `index` and wave bank
// `index`: each entry its own asset.
inline std::string TestMusicAssetId(std::size_t index) {
  return std::format("asset.test.music{:03}", index);
}
inline std::string TestWaveBankAssetId(std::size_t index) {
  return std::format("asset.test.wave{:04}", index);
}

// Writes catalogs\assets.json and audio.json under `root` with a one-byte
// file for each asset: every music and wave bank entry its own asset, the
// sound-effect banks and menu sounds one shared asset.
inline void WriteAudioCatalog(const std::filesystem::path& root) {
  using Content::JsonDocument;
  JsonDocument assets{{"schema", Content::kAssetCatalogSchema},
                      {"schema_version", 1},
                      {"assets", JsonDocument::array()}};
  const auto add = [&root, &assets](const std::string& id) {
    const std::string file = std::format("audio-test/{}.dat", id);
    std::filesystem::create_directories((root / file).parent_path());
    std::ofstream(root / file, std::ios::binary) << 'a';
    assets["assets"].push_back(
        {{"id", id},
         {"file", file},
         {"bytes", 1},
         {"provenance", {{"disc_path", file}, {"lba", 0}}}});
  };
  const std::string shared = "asset.test.shared";
  add(shared);
  auto music = JsonDocument::array();
  for (std::size_t index = 0; index < Content::kMusicAssetCount; ++index) {
    add(TestMusicAssetId(index));
    music.push_back({{"legacyId", index}, {"asset", TestMusicAssetId(index)}});
  }
  auto waves = JsonDocument::array();
  for (std::size_t index = 0; index < Content::kWaveBankAssetCount; ++index) {
    add(TestWaveBankAssetId(index));
    waves.push_back(
        {{"legacyId", index}, {"asset", TestWaveBankAssetId(index)}});
  }
  auto banks = JsonDocument::array();
  for (std::size_t index = 0; index < Content::kSfxBankAssetCount; ++index) {
    banks.push_back({{"legacyId", index}, {"asset", shared}});
  }
  const JsonDocument audio{{"schema", Content::kAudioCatalogSchema},
                           {"schema_version", 1},
                           {"music", music},
                           {"sfx_banks", banks},
                           {"wave_banks", waves},
                           {"menu",
                            {{"sample_banks", {shared, shared}},
                             {"effect_sample_bank", shared},
                             {"effect_programs", shared}}}};
  const std::filesystem::path catalogs = root / Content::kCatalogDirectory;
  std::filesystem::create_directories(catalogs);
  std::ofstream(catalogs / Content::kAssetCatalogFile, std::ios::binary)
      << Content::FormatJsonText(assets);
  std::ofstream(catalogs / Content::kAudioCatalogFile, std::ios::binary)
      << Content::FormatJsonText(audio);
}

}  // namespace VS::test_support
