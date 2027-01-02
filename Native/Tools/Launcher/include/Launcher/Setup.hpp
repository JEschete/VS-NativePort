#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace VS::Content {
class Disc;
}

namespace VS::Launcher {

struct Settings {
  std::filesystem::path cue;
  std::filesystem::path saves;
  std::filesystem::path ffmpeg;
  bool enhanced = false;
};

using Result = std::expected<void, std::string>;
inline constexpr std::uint64_t kSupportedDiscBytes = 750643152;
inline constexpr auto kSupportedDiscSha256 = std::string_view(
    "25221D7F8FDB2C4490AF12D9E82F0E58BDD6ACB43387F9082B3C5E79DFE090C0");
constexpr auto kSupportedDiscSha1 = "38C63DB6C49A06B91D87CD5A4E31B1EC68FE212C";
inline constexpr int kPercentComplete = 100;
// The asset pipeline a prepared extraction was made by; CheckAssets refuses
// any other. 3: VS.Extract writes the asset catalogs (#47) the game requires.
// 5: extract converts and records the sound banks, XA tracks and movies
// (#504), replacing the separate audio step. 6: extract converts the shared
// animation sets (OBJ\E*.ESQ, #206). 7: extract converts the actor effect
// texture sheets (OBJ\E*.ETM, #207). 8: extract converts the enemy archetypes
// (MAP\*.ZUD, #200). 9: extract converts the zones (MAP\ZONE*.ZND, #517).
// 10: workshop result CSVs no longer emit reserved bytes as columns (#520).
inline constexpr int kAssetPipelineVersion = 10;
using HashProgress = std::function<void(int)>;

struct CloseDiscHandle {
  void operator()(void* handle) const;
};

struct VerifiedDisc {
  std::filesystem::path image;
  std::string sha256;
  // Denies writes/deletion on Windows; Linux holds an advisory shared lock.
  std::unique_ptr<void, CloseDiscHandle> read_lock;
};

enum class SetupStage { kDisc, kCache, kExtract, kOutputs, kReady };
struct ProgressUpdate {
  SetupStage stage;
  std::string message;
  int percent = -1;
};
using Progress = std::function<void(const ProgressUpdate&)>;
inline constexpr std::string_view kSetupPrefix = "Setup: ";
inline constexpr auto kSetupVerified = "Asset verification complete.";

enum class CuePolicy { kAllowRenamed, kRequireDeclared };
std::expected<std::filesystem::path, std::string> ValidateCue(
    const std::filesystem::path& cue,
    CuePolicy policy = CuePolicy::kAllowRenamed);
std::expected<std::string, std::string> Sha256File(
    const std::filesystem::path& file, const HashProgress& progress = {});
std::expected<VerifiedDisc, std::string> VerifyDisc(
    const std::filesystem::path& cue, const HashProgress& progress = {});
std::filesystem::path FindFfmpeg();
std::expected<Settings, std::string> LoadSettings(
    const std::filesystem::path& state);
Result SaveSettings(const std::filesystem::path& state,
                    const Settings& settings);
std::expected<bool, std::string> MigrateLegacyState(
    const std::filesystem::path& legacy, const std::filesystem::path& state);
Result CleanAssetLeftovers(const std::filesystem::path& state);
Result VerifyExtractedAssets(const std::filesystem::path& data,
                             const Content::Disc& disc,
                             const Progress& progress);
// Only for a fresh, verified import. Never reseal an existing edit tree.
Result WriteImportedAssetInventory(const std::filesystem::path& staging,
                                   const VerifiedDisc& source,
                                   const Progress& progress = {});
Result RunAssetSetup(const std::vector<std::string>& arguments,
                     const std::filesystem::path& log,
                     const std::filesystem::path& staging,
                     const Progress& progress);
Result ActivateAssets(const std::filesystem::path& staging,
                      const std::filesystem::path& data,
                      const std::filesystem::path& previous);
Result CheckInstallation(const std::filesystem::path& installation);
Result CheckAssets(const std::filesystem::path& data,
                   const std::filesystem::path& image);
std::expected<std::filesystem::path, std::string> Prepare(
    const Settings& settings, const std::filesystem::path& installation,
    const std::filesystem::path& state, const Progress& progress);
std::vector<std::string> GameArguments(
    const std::filesystem::path& installation,
    const std::filesystem::path& data, const Settings& settings);

}  // namespace VS::Launcher
