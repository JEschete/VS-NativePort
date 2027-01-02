#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AssetCatalogImport.hpp"
#include "Content/AudioBank.hpp"
#include "Content/AudioStream.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/Disc.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/MovieEncoder.hpp"
#include "Core/Log.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ActionCategoryConversion.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/AreaMapConversion.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/AssetPipeline.hpp"
#include "Extract/AudioBankConversion.hpp"
#include "Extract/AudioSequenceConversion.hpp"
#include "Extract/AudioStreamAuthoring.hpp"
#include "Extract/BackgroundAuthoring.hpp"
#include "Extract/BattleNoticeConversion.hpp"
#include "Extract/BestiaryConversion.hpp"
#include "Extract/CompactFontConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/CreditsFontConversion.hpp"
#include "Extract/CreditsTimelineConversion.hpp"
#include "Extract/EffectPackageConversion.hpp"
#include "Extract/EffectTemplateConversion.hpp"
#include "Extract/EndingResultsConversion.hpp"
#include "Extract/EnemyGraphConversion.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/EventScriptConversion.hpp"
#include "Extract/FarConversion.hpp"
#include "Extract/FieldLocationsConversion.hpp"
#include "Extract/FileFontConversion.hpp"
#include "Extract/HelpPageConversion.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/IndexedText.hpp"
#include "Extract/ItemConversion.hpp"
#include "Extract/LearningConversion.hpp"
#include "Extract/MaterialConversion.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/PuzzleChallengeConversion.hpp"
#include "Extract/RoomConversion.hpp"
#include "Extract/SaveScreenConversion.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/StatusConversion.hpp"
#include "Extract/SystemImageConversion.hpp"
#include "Extract/VariableFontConversion.hpp"
#include "Extract/WepModelConversion.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"
#include "Extract/ZndConversion.hpp"
#include "Extract/ZoneAuthoring.hpp"
#include "Extract/ZudConversion.hpp"
#include "Launcher/Setup.hpp"
#include "Platform/App.hpp"
#include "Platform/Paths.hpp"
#include "nlohmann/json.hpp"

namespace fs = std::filesystem;
using VS::u32;
using VS::u64;
using VS::u8;
using VS::usize;
namespace Content = VS::Content;
namespace Extract = VS::Extract;
namespace Platform = VS::Platform;

namespace {

constexpr int kMinimumArguments = 3;
constexpr int kExtractArguments = 4;
constexpr int kOutputArgument = 3;
constexpr int kCatalogArguments = 3;
constexpr int kImageArguments = 3;
constexpr int kForcedImageArguments = 4;

void SetupStatus(std::string_view message) {
  VS::Core::LogWrite(VS::Core::LogLevel::Debug, "setup", message);
}

void ShowSetupProgress(const VS::Core::LogRecord& record) {
  if (record.channel != "setup") return;
  // The launcher pipes stdout and stderr into setup.log. The console window
  // has a separate screen buffer even when both standard handles are pipes.
  static std::unique_ptr<std::FILE, decltype(&std::fclose)> terminal(
      std::fopen("CONOUT$", "w"), std::fclose);
  const auto write = [&](std::FILE* stream) {
    return std::fprintf(stream, "%.*s%.*s\n",
                        static_cast<int>(VS::Launcher::kSetupPrefix.size()),
                        VS::Launcher::kSetupPrefix.data(),
                        static_cast<int>(record.message.size()),
                        record.message.data()) >= 0 &&
           std::fflush(stream) == 0;
  };
  if (terminal && !write(terminal.get())) {
    std::fputs("Cannot write to the setup console.\n", stderr);
    terminal.reset();
  }
  if (!write(stdout)) {
    std::fputs("Cannot send setup progress to the launcher.\n", stderr);
  }
}

void PrintCommands() {
  std::puts(
      "usage:\n"
      "  VS.Extract pipeline <disc.cue> <stage> <outdir> [--ffmpeg "
      "<ffmpeg>]\n"
      "  VS.Extract stage <disc.cue> <stage>\n"
      "  VS.Extract verify-stage <stage>\n"
      "  VS.Extract convert <stage> <outdir> [--ffmpeg <ffmpeg>]\n"
      "  VS.Extract validate <outdir> [--strict-no-binary-deps | "
      "--runtime-only]\n"
      "  VS.Extract room-preview <datadir> <room-id> <new-folder>\n"
      "  VS.Extract list    <disc.cue|disc.chd|folder>\n"
      "  VS.Extract streams <disc.cue|disc.chd|folder> <outdir> [--ffmpeg "
      "<ffmpeg>]\n"
      "  VS.Extract extract <disc.cue|disc.chd|folder> <outdir> [--ffmpeg "
      "<ffmpeg>]\n"
      "  VS.Extract catalogs <datadir>\n"
      "  VS.Extract images   <datadir> [--force]\n"
      "  VS.Extract menu-images <datadir> [--force]\n"
      "  VS.Extract system-images <datadir> [--force]\n"
      "  VS.Extract compact-font <datadir> [--force]\n"
      "  VS.Extract variable-font <datadir> [--force]\n"
      "  VS.Extract file-fonts <datadir> [--force]\n"
      "  VS.Extract battle-notices <datadir> [--force]\n"
      "  VS.Extract menu-text <datadir> [--force]\n"
      "  VS.Extract backgrounds <datadir> [--force]\n"
      "  VS.Extract tables   <datadir> [--force]\n"
      "  VS.Extract items    <datadir> [--force]\n"
      "  VS.Extract enemies  <datadir> <bindings.csv> [--force]\n"
      "  VS.Extract enemy-bindings <datadir> <bindings.csv> [--force]\n"
      "  VS.Extract rooms    <datadir> [--force]\n"
      "  VS.Extract text     <datadir> [--force]\n"
      "  VS.Extract save-screen <datadir> [--force]\n"
      "  VS.Extract bestiary <datadir> [--force]\n"
      "  VS.Extract help-pages <datadir> [--force]\n"
      "  VS.Extract learning <datadir> [--force]\n"
      "  VS.Extract status <datadir> [--force]\n"
      "  VS.Extract ending-results <datadir> [--force]\n"
      "  VS.Extract credits-font <datadir> [--force]\n"
      "  VS.Extract credits-timeline <datadir> [--force]\n"
      "  VS.Extract events   <datadir> [--force]\n"
      "  VS.Extract audio-sequences <datadir> [--force]\n"
      "  VS.Extract model-sounds <datadir>\n"
      "  VS.Extract areas    <datadir> [--force]\n"
      "  VS.Extract effects  <datadir> [--force]\n"
      "  VS.Extract effect-templates <datadir> [--force]\n"
      "  VS.Extract field-locations <datadir> [--force]\n"
      "  VS.Extract puzzle-challenges <datadir> [--force]\n"
      "  VS.Extract action-categories <datadir> [--force]\n"
      "  VS.Extract actions  <datadir> [--force]\n"
      "  VS.Extract models   <datadir> [--force]\n"
      "  VS.Extract banks    <datadir> [--force]\n"
      "  VS.Extract labels   <datadir> [--force]\n"
      "  VS.Extract authoring <datadir>\n"
      "  VS.Extract ui-authoring <datadir>\n"
      "  VS.Extract event-authoring <datadir>\n"
      "  VS.Extract scene-set-authoring <datadir>\n"
      "  VS.Extract effect-authoring <datadir>\n"
      "  VS.Extract effect-image-authoring <datadir>\n"
      "  VS.Extract weapon-shape-authoring <datadir>\n"
      "  VS.Extract actor-role-authoring <datadir>\n"
      "  VS.Extract archetype-authoring <datadir>\n"
      "  VS.Extract world-authoring <datadir>\n"
      "  VS.Extract zone-image-authoring <datadir>\n"
      "  VS.Extract audio-role-authoring <datadir>\n"
      "  VS.Extract action-role-authoring <datadir>\n"
      "  VS.Extract enemy-role-authoring <datadir>\n"
      "  VS.Extract workshop-authoring <datadir>");
}

int Usage() {
  PrintCommands();
  std::puts(
      "      Form 1 files are copied as they are; movies (*.STR) are converted "
      "to Matroska (AV1 + FLAC)\n"
      "      with FFmpeg (found on PATH, or --ffmpeg). Effect audio and XA "
      "are imported under audio/streams as lossless PCM assets.\n"
      "      Movies and XA tracks are recorded in manifest.json and kept when "
      "their sectors are unchanged.\n"
      "      extract also writes catalogs/ (asset ids and the audio tables); "
      "catalogs rewrites\n"
      "      them from an extracted folder.\n"
      "      extract also converts standalone TIM images, GIM atlas and "
      "composition files, effect FBC palettes, effect FBT texture pages, "
      "the clear results images "
      "(SMALL/END*.DIS) and the title images (TITLE/TITLE.PRG) to PNG under "
      "textures/ and records them\n"
      "      in manifest.json; images converts again only what changed "
      "(--force: everything).\n"
      "      extract also converts the workshop recipe files (MENU/*.SYD) to "
      "CSV tables under catalogs/menu/, material and item definitions under "
      "catalogs/items/, and learning requirements under catalogs/battle/;\n"
      "      tables converts again only what changed (--force: everything, "
      "replacing edited tables).\n"
      "      enemies requires explicit source-to-enemy/species/body-plan "
      "bindings and the matching .schema.json; it never invents identities.\n"
      "      enemy-bindings writes those bindings and their .schema.json by "
      "the enemy identity policy (Docs/pipeline/ENEMY_IDENTITY.md); it "
      "replaces a differing file only with --force.\n"
      "      extract writes them as <outdir>\\enemy-source-bindings.csv when "
      "that file is absent (an existing one is kept) and converts the "
      "enemies before the rooms, whose placements name them.\n"
      "      extract also converts the character models (OBJ/*.SHP) to glTF "
      "under models/characters/ and the\n"
      "      weapon models (OBJ/*.WEP) to glTF under models/weapons/, the "
      "shared animation sets\n"
      "      (OBJ/E*.ESQ) to JSON under models/animation-sets/, the actor "
      "effect texture sheets\n"
      "      (OBJ/E*.ETM) to PNG under textures/actors/ and the enemy "
      "bundles (MAP/*.ZUD) to JSON\n"
      "      archetypes under models/archetypes/;\n"
      "      models converts again only what changed (--force: everything, "
      "replacing edited models).\n"
      "      extract also converts the sound banks (SOUND/WAVE*.DAT) to WAV "
      "and SFZ under audio/banks/;\n"
      "      banks converts again only what changed (--force: everything).\n"
      "      Successful conversion commands also add readable display_name "
      "metadata. labels adds it without reconverting;\n"
      "      labels --force refreshes only labels, preserving gameplay "
      "fields and original encoded names.\n"
      "      authoring imports material and learning definitions and upgrades "
      "action hit effects and effect packages, zone fields, "
      "animation event scripts, archetype headers, sound bank envelopes, "
      "effect stream headers and generated recipe "
      "IDs/references "
      "to semantic item names without changing recipe values.");
  return 2;
}

int LabelAssets(const fs::path& root, bool refresh = false) {
  SetupStatus("Labeling converted assets...");
  const auto result = Extract::LabelNativeAssets(root, refresh);
  if (!result) {
    VS::Core::LogError("extract", "labels: {}", result.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "labels: {} files updated, {} unchanged, {} CSV rows",
                    result->written, result->unchanged, result->rows);
  return 0;
}

int WithLabels(int result, const fs::path& root) {
  return result == 0 ? LabelAssets(root) : result;
}

// The shared animation set request table (after the sets and their effect
// textures, whose ids it names).
int LogRequestConversion(const fs::path& root, bool force) {
  const auto requests = Extract::ConvertDiscAnimationSetRequests(root, force);
  if (!requests) {
    VS::Core::LogError("extract", "animation set requests: {}",
                       requests.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "animation set requests: {} converted, {} unchanged, {} "
                    "stale files removed",
                    requests->converted, requests->unchanged,
                    requests->removed);
  return 0;
}

// The zone, background, animation, archetype, model, sound bank and effect
// stream upgrades `authoring` runs last, then the shared animation set request
// table that older roots lack.
int UpgradeAssetAuthoring(const fs::path& root) {
  if (auto roles = Extract::UpgradeWorldRoles(root); !roles) {
    VS::Core::LogError("extract", "world roles: {}", roles.error());
    return 1;
  }
  const auto zones = Extract::UpgradeZoneAuthoring(root);
  if (!zones) {
    VS::Core::LogError("extract", "zone authoring: {}", zones.error());
    return 1;
  }
  if (auto images = Extract::UpgradeZoneImages(root); !images) {
    VS::Core::LogError("extract", "zone images: {}", images.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "zone authoring: {} named columns, {} split columns, {} "
                    "retired columns, {} named values, {} signed values, {} "
                    "decoded names, {} files updated, {} files removed",
                    zones->renamed_columns, zones->split_columns,
                    zones->retired_columns, zones->named_values,
                    zones->resigned_values, zones->decoded_texts,
                    zones->written, zones->removed);
  const auto backgrounds = Extract::UpgradeBackgroundAuthoring(root);
  if (!backgrounds) {
    VS::Core::LogError("extract", "background authoring: {}",
                       backgrounds.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "background authoring: {} identities, {} files updated, {} retired paths",
      backgrounds->identities, backgrounds->files, backgrounds->removed);
  const auto animations = Extract::UpgradeAnimationAuthoring(root);
  if (!animations) {
    VS::Core::LogError("extract", "animation authoring: {}",
                       animations.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "animation authoring: {} documents, {} named events, {} files updated",
      animations->documents, animations->events, animations->written);
  const auto archetypes = Extract::UpgradeArchetypeAuthoring(root);
  if (!archetypes) {
    VS::Core::LogError("extract", "archetype authoring: {}",
                       archetypes.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "archetype authoring: {} named headers, {} files updated",
                    archetypes->headers, archetypes->written);
  const auto models = Extract::UpgradeModelAuthoring(root);
  if (!models) {
    VS::Core::LogError("extract", "model authoring: {}", models.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "model authoring: {} models, {} named polygons, {} motion documents, "
      "{} readable payloads, {} semantic ids, {} files updated",
      models->models, models->polygons, models->motion_documents,
      models->readable, models->named, models->written);
  const auto banks = Extract::UpgradeBankAuthoring(root);
  if (!banks) {
    VS::Core::LogError("extract", "bank authoring: {}", banks.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "bank authoring: {} banks, {} files updated",
                    banks->banks, banks->written);
  const auto streams = Extract::UpgradeStreamAuthoring(root);
  if (!streams) {
    VS::Core::LogError("extract", "stream authoring: {}", streams.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "stream authoring: {} streams, {} files updated",
                    streams->streams, streams->written);
  return LogRequestConversion(root, false);
}

int UpgradeEventAuthoring(const fs::path& root) {
  const auto result = Extract::UpgradeEventAuthoring(root);
  if (!result) {
    VS::Core::LogError("extract", "event authoring: {}", result.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "event authoring: {} files updated", *result);
  return 0;
}

// The conversions that name what they reference by the ids the upgraded
// catalogs publish.
int UpgradeNamedReferences(const fs::path& root) {
  // The field locations name rooms through the upgraded zone tables.
  if (auto locations = Extract::ConvertDiscFieldLocations(root, false);
      !locations) {
    VS::Core::LogError("extract", "field locations: {}", locations.error());
    return 1;
  }
  if (auto challenges = Extract::ConvertDiscPuzzleChallenges(root, false);
      !challenges) {
    VS::Core::LogError("extract", "puzzle challenges: {}", challenges.error());
    return 1;
  }
  // The events name zones, rooms, items, animation set requests and audio
  // and splash files by the ids those catalogs publish.
  if (auto events = Extract::ConvertDiscEvents(root, false); !events) {
    VS::Core::LogError("extract", "events: {}", events.error());
    return 1;
  }
  if (UpgradeEventAuthoring(root) != 0) return 1;
  // The area maps name rooms by the ids the zone tables publish.
  if (auto areas = Extract::ConvertDiscAreaMaps(root, false); !areas) {
    VS::Core::LogError("extract", "areas: {}", areas.error());
    return 1;
  }
  return 0;
}

int UpgradeWorkshop(const fs::path& root) {
  const auto report = Extract::UpgradeWorkshopAuthoring(root);
  if (!report) {
    VS::Core::LogError("extract", "authoring: {}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "authoring: {} recipe IDs, {} references, {} named values, "
                    "{} unused records archived, {} reserved bytes archived, "
                    "{} files updated",
                    report->renamed, report->references, report->named_values,
                    report->quarantined, report->reserved, report->written);
  return 0;
}

int UpgradeBattleAuthoring(const fs::path& root) {
  if (auto images = Extract::UpgradeUiImageAuthoring(root); !images) {
    VS::Core::LogError("extract", "UI image authoring: {}", images.error());
    return 1;
  }
  if (auto categories = Extract::ConvertDiscActionCategories(root, false);
      !categories) {
    VS::Core::LogError("extract", "action categories: {}", categories.error());
    return 1;
  }
  // The effect packages are named by the actions that play them and bound to
  // the converted effect textures; the actions name them by those ids.
  if (auto templates = Extract::ConvertEffectTemplates(root, false);
      !templates) {
    VS::Core::LogError("extract", "effect templates: {}", templates.error());
    return 1;
  }
  if (auto effects = Extract::ConvertDiscEffects(root, false); !effects) {
    VS::Core::LogError("extract", "effects: {}", effects.error());
    return 1;
  }
  if (auto actions = Extract::ConvertDiscActions(root, false); !actions) {
    VS::Core::LogError("extract", "actions: {}", actions.error());
    return 1;
  }
  const auto action_authoring = Extract::UpgradeActionAuthoring(root);
  if (!action_authoring) {
    VS::Core::LogError("extract", "action authoring: {}",
                       action_authoring.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "action authoring: {} named columns, {} named values, {} files updated",
      action_authoring->renamed_columns, action_authoring->named_values,
      action_authoring->written);
  if (auto status = Extract::ConvertDiscStatus(root, false); !status) {
    VS::Core::LogError("extract", "status: {}", status.error());
    return 1;
  }
  if (auto results = Extract::ConvertDiscEndingResults(root, false); !results) {
    VS::Core::LogError("extract", "ending results: {}", results.error());
    return 1;
  }
  if (auto font = Extract::ConvertDiscCreditsFont(root, false); !font) {
    VS::Core::LogError("extract", "credits font: {}", font.error());
    return 1;
  }
  if (auto credits = Extract::ConvertDiscCreditsTimeline(root, false);
      !credits) {
    VS::Core::LogError("extract", "credits timeline: {}", credits.error());
    return 1;
  }
  if (auto bestiary = Extract::ConvertBestiary(root, false); !bestiary) {
    VS::Core::LogError("extract", "bestiary: {}", bestiary.error());
    return 1;
  }
  if (auto roles = Extract::UpgradeArchetypeRoles(root); !roles) {
    VS::Core::LogError("extract", "archetype roles: {}", roles.error());
    return 1;
  }
  const auto bestiary_authoring = Extract::UpgradeBestiaryAuthoring(root);
  if (!bestiary_authoring) {
    VS::Core::LogError("extract", "bestiary authoring: {}",
                       bestiary_authoring.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "bestiary authoring: {} named columns, {} named values, {} files updated",
      bestiary_authoring->renamed_columns, bestiary_authoring->named_values,
      bestiary_authoring->written);
  return 0;
}

int UpgradeAuthoring(const fs::path& root) {
  SetupStatus("Preparing editable battle and workshop data...");
  if (const int battle = UpgradeBattleAuthoring(root); battle != 0) {
    return battle;
  }
  const auto material_authoring = Extract::UpgradeMaterialAuthoring(root);
  if (!material_authoring) {
    VS::Core::LogError("extract", "material authoring: {}",
                       material_authoring.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract", "material authoring: {} archived columns, {} files updated",
      material_authoring->archived_columns, material_authoring->written);
  const auto materials = Extract::ConvertDiscMaterials(root, false);
  if (!materials) {
    VS::Core::LogError("extract", "materials: {}", materials.error());
    return 1;
  }
  if (auto learning = Extract::ConvertDiscLearning(root, false); !learning) {
    VS::Core::LogError("extract", "learning: {}", learning.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "material authoring: {} converted, {} unchanged",
                    materials->converted, materials->unchanged);
  if (const int workshop = UpgradeWorkshop(root); workshop != 0) {
    return workshop;
  }
  SetupStatus("Preparing asset names and references...");
  if (const int assets = UpgradeAssetAuthoring(root); assets != 0) {
    return assets;
  }
  if (auto audio = Extract::UpgradeAudioRoles(root); !audio) {
    VS::Core::LogError("extract", "audio roles: {}", audio.error());
    return 1;
  }
  SetupStatus("Building event scripts and area maps...");
  return UpgradeNamedReferences(root);
}

// --ffmpeg <path>, else the platform executable on PATH.
std::optional<fs::path> FindFfmpeg(int argc, char** argv) {
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string_view(argv[i]) == "--ffmpeg") {
      return Platform::Utf8Path(argv[i + 1]);
    }
  }
  const char* path = std::getenv("PATH");
#ifdef _WIN32
  constexpr char kSeparator = ';';
  constexpr auto kExecutable = "ffmpeg.exe";
#else
  constexpr char kSeparator = ':';
  constexpr auto kExecutable = "ffmpeg";
#endif
  std::string_view dirs = path ? path : "";
  std::error_code ec;
  while (!dirs.empty()) {
    const usize sep = dirs.find(kSeparator);
    const fs::path candidate =
        fs::path(std::string(dirs.substr(0, sep))) / kExecutable;
    if (!candidate.parent_path().empty() && fs::exists(candidate, ec)) {
      return candidate;
    }
    dirs = sep == std::string_view::npos ? std::string_view{}
                                         : dirs.substr(sep + 1);
  }
  return std::nullopt;
}

// An interleaved file's raw 2352-byte sectors: what its manifest hash covers.
std::optional<std::vector<u8>> ReadRawFile(const Content::Disc& disc,
                                           const Content::DiscEntry& file) {
  const u64 sectors =
      (static_cast<u64>(file.size) + Content::Disc::SectorData - 1) /
      Content::Disc::SectorData;
  const auto size = static_cast<usize>(sectors) * Content::Disc::SectorRaw;
  if (!disc.IsImage()) {
    auto staged = disc.ReadFile(file.path);
    if (!staged || staged->size() != size) {
      VS::Core::LogError("extract", "{}: missing or invalid raw sector extent",
                         file.path);
      return std::nullopt;
    }
    return *std::move(staged);
  }
  std::vector<u8> raw(size);
  if (auto result =
          disc.ReadRawSectors(file.lba, static_cast<u32>(sectors), raw);
      !result) {
    VS::Core::LogError("extract", "{}: {}", file.path, result.error());
    return std::nullopt;
  }
  return raw;
}

bool WriteBytes(std::span<const u8> bytes, const fs::path& tmp) {
  fs::create_directories(tmp.parent_path());
  std::ofstream stream(tmp, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  stream.close();
  if (!stream) {
    VS::Core::LogError("extract", "cannot write {}", Platform::PathText(tmp));
    return false;
  }
  return true;
}

// TITLE.STR -> title
std::string LowerStem(std::string_view path) {
  std::string_view stem = path.substr(path.rfind('/') + 1);
  stem = stem.substr(0, stem.find('.'));
  std::string lower;
  for (const char letter : stem) {
    lower.push_back(
        static_cast<char>(std::tolower(static_cast<unsigned char>(letter))));
  }
  return lower;
}

// The manifest entry for an interleaved file, without its files: the source
// hash covers its raw sectors, as no copy of it is under disc\.
Content::ConversionOutput InterleavedOutput(std::string id,
                                            std::string_view converter,
                                            const Content::DiscEntry& file,
                                            std::span<const u8> raw) {
  return {.id = std::move(id),
          .source = file.path,
          .source_sha256 = VS::Core::Sha256Hex(std::as_bytes(raw)),
          .converter = std::string(converter),
          .files = {},
          .dependencies = {},
          .unreferenced = false,
          .note = {},
          .alias_of = {}};
}

// Preserve the movie's decoded audio losslessly; video uses AV1 CRF 18.
bool ConvertMovie(const fs::path& ffmpeg, const Content::Av1Encoder& encoder,
                  const Content::DiscEntry& file, std::span<const u8> raw,
                  const fs::path& mkv) {
  fs::path tmp = mkv;
  tmp += L".raw";
  if (!WriteBytes(raw, tmp)) return false;
  std::vector<std::string> arguments{Platform::PathText(ffmpeg),
                                     "-hide_banner",
                                     "-loglevel",
                                     "error",
                                     "-y",
                                     "-f",
                                     "psxstr",
                                     "-i",
                                     Platform::PathText(tmp),
                                     "-map",
                                     "0:v",
                                     "-map",
                                     "0:a?",
                                     "-c:v",
                                     encoder.name};
  arguments.insert(arguments.end(), encoder.options.begin(),
                   encoder.options.end());
  // A delayed video packet must not race the muxer's time-based audio flush.
  for (const auto* setting :
       {"-pix_fmt", "yuv420p", "-color_range", "pc", "-colorspace", "bt470bg",
        "-c:a", "flac", "-fflags", "+bitexact", "-max_interleave_delta", "0"}) {
    arguments.emplace_back(setting);
  }
  arguments.push_back(Platform::PathText(mkv));
  const auto result = Platform::RunProcess(arguments);
  std::error_code ec;
  fs::remove(tmp, ec);
  if (!result || *result != 0 || !fs::exists(mkv, ec)) {
    VS::Core::LogError("extract", "{}: FFmpeg failed ({})", file.path,
                       result ? std::to_string(*result) : result.error());
    return false;
  }
  VS::Core::LogInfo("extract", "{} -> {} ({} bytes)", file.path,
                    Platform::PathText(mkv), fs::file_size(mkv, ec));
  return true;
}

// The interleaved payloads, their auxiliary disc/stream index and manifest
// share one disk-backed publication. Partial source folders cannot retire
// unrelated outputs, including tracks not present in this invocation.
struct MediaBatch {
  const fs::path& root;
  const fs::path& destination;
  const Content::ConversionManifest& previous;
  Extract::ConverterBatch batch;
  bool force;

  std::expected<bool, std::string> Record(Content::ConversionOutput output,
                                          std::string path) {
    output.files.push_back(std::move(path));
    if (auto owned =
            Extract::CheckAuthoringOwnership(previous, root, output, force);
        !owned) {
      return std::unexpected(owned.error());
    }
    return Extract::RecordAuthoringOutput(previous, root, batch,
                                          std::move(output), force);
  }

  std::expected<void, std::string> Publish(Extract::OutputStaging& staging) {
    auto files = staging.Files();
    std::set<std::string_view> pending;
    for (const auto& file : files) pending.insert(file.name);
    for (const auto& output : previous.outputs) {
      if (output.converter != batch.name) {
        for (const auto& path : output.files) {
          if (pending.contains(path)) {
            return std::unexpected(path + ": belongs to " + output.id);
          }
        }
      } else if (std::ranges::find(batch.outputs, output.id,
                                   &Content::ConversionOutput::id) ==
                 batch.outputs.end()) {
        batch.outputs.push_back(output);
      }
    }
    auto manifest = previous;
    manifest.extractor_version = Content::kExtractorVersion;
    Extract::ReplaceConverterOutputs(manifest, batch.name, batch.version,
                                     std::move(batch.outputs));
    return Extract::WriteRegisteredFiles(root, manifest, files);
  }
};

// Converts or keeps one movie, adding its output to `batch`. Whether it has
// an output: without an encoder an unchanged earlier conversion is still
// kept, otherwise the movie is only listed. nullopt on a logged failure.
std::optional<bool> ConvertOrKeepMovie(
    const Content::Disc& disc, MediaBatch& movies,
    const std::optional<fs::path>& ffmpeg,
    const std::optional<Content::Av1Encoder>& encoder,
    const Content::DiscEntry& file) {
  const auto raw = ReadRawFile(disc, file);
  if (!raw) return std::nullopt;
  auto output = InterleavedOutput("movie." + LowerStem(file.path),
                                  Content::kStrMkvConverterName, file, *raw);
  const auto mkv = std::format("disc/{}.{}", file.path, Content::kMovieForm);
  const auto write = movies.Record(std::move(output), mkv);
  if (!write) {
    VS::Core::LogError("extract", "{}", write.error());
    return std::nullopt;
  }
  if (!*write) {
    VS::Core::LogInfo("extract", "{}: unchanged", file.path);
    return true;
  }
  if (!ffmpeg || !encoder) {
    movies.batch.outputs.pop_back();
    return false;
  }
  if (!ConvertMovie(*ffmpeg, *encoder, file, *raw,
                    movies.destination / Platform::Utf8Path(mkv))) {
    return std::nullopt;
  }
  return true;
}

bool ConvertXa(const fs::path& ffmpeg, const Content::DiscEntry& file,
               std::span<const u8> raw, const fs::path& flac) {
  fs::path tmp = flac;
  tmp += L".raw";
  const auto selected = Content::SelectXaAudioSectors(raw);
  if (!selected) {
    VS::Core::LogError("extract", "{}: {}", file.path, selected.error());
    return false;
  }
  if (!WriteBytes(*selected, tmp)) return false;
  const auto arguments = std::to_array<std::string>(
      {Platform::PathText(ffmpeg), "-hide_banner", "-loglevel", "error", "-y",
       "-f", "psxstr", "-i", Platform::PathText(tmp), "-map", "0:a:0", "-c:a",
       "flac", "-fflags", "+bitexact", Platform::PathText(flac)});
  const auto result = Platform::RunProcess(arguments);
  std::error_code error;
  fs::remove(tmp, error);
  if (!result || *result != 0 || !fs::exists(flac, error)) {
    VS::Core::LogError("extract", "{}: XA conversion failed ({})", file.path,
                       result ? std::to_string(*result) : result.error());
    return false;
  }
  VS::Core::LogInfo("extract", "{} -> {} (lossless decoded XA FLAC)", file.path,
                    Platform::PathText(flac));
  return true;
}

// audio/banks/ and their manifest.json outputs from the disc files already
// under root.
int ConvertBanks(const fs::path& root, bool force) {
  const auto report = Extract::ConvertDiscBanks(root, force);
  if (!report) {
    VS::Core::LogError("extract", "{}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "banks: {} converted, {} unchanged, {} placeholders "
                    "skipped, {} stale files removed",
                    report->converted, report->unchanged, report->skipped,
                    report->removed);
  return 0;
}

// Converts or keeps one XA track, adding its output to `batch`.
bool ConvertOrKeepXa(const Content::Disc& disc, MediaBatch& tracks,
                     const std::optional<fs::path>& ffmpeg,
                     const Content::DiscEntry& file) {
  const auto raw = ReadRawFile(disc, file);
  if (!raw) return false;
  auto output = InterleavedOutput("audio.xa." + LowerStem(file.path),
                                  Content::kXaFlacConverterName, file, *raw);
  auto write =
      tracks.Record(std::move(output), Content::XaAudioFile(file.path));
  if (!write) {
    VS::Core::LogError("extract", "{}", write.error());
    return false;
  }
  if (!*write) {
    VS::Core::LogInfo("extract", "{}: unchanged", file.path);
    return true;
  }
  if (!ffmpeg) {
    VS::Core::LogError("extract", "{}: FFmpeg is required for XA conversion",
                       file.path);
    return false;
  }
  return ConvertXa(*ffmpeg, file, *raw,
                   Content::XaAudioPath(tracks.destination, file.path));
}

constexpr auto kStreamIndex = "audio/streams/index.json";

std::expected<void, std::string> PrepareEffectStream(
    const MediaBatch& tracks, const Content::AudioStreamAsset& stream) {
  const auto& info = stream.info;
  const auto file = Platform::Utf8Path(Content::AudioStreamFile(info.id));
  if (fs::exists(tracks.destination / file)) return {};
  const auto metadata = tracks.root / file;
  const bool indexed = fs::is_regular_file(tracks.root / kStreamIndex);
  bool existing = fs::exists(metadata);
  for (usize channel = 0; channel < info.channels; ++channel) {
    auto path = Content::AudioStreamInstrumentPath(tracks.root, info, channel);
    existing = existing || fs::exists(path) ||
               fs::exists(path.replace_extension(".wav"));
  }
  if (existing) {
    if (!indexed) {
      auto prior = Content::LoadAudioStreamInfo(tracks.root, info.id);
      if (!prior || *prior != info) {
        return std::unexpected(
            Platform::PathText(metadata) +
            ": unregistered stream; move it aside before importing");
      }
    }
    if (!tracks.force) {
      if (indexed && Content::ValidateAudioStreamAssets(info, tracks.root)) {
        return {};
      }
      return std::unexpected(
          Platform::PathText(metadata) +
          ": incomplete or changed stream; restore companions "
          "or back up edits before --force");
    }
  }
  return Content::ExportAudioStream(stream, tracks.destination);
}

std::expected<void, std::string> PrepareStreamIndex(
    const MediaBatch& tracks, const nlohmann::json& index) {
  const auto current = tracks.root / kStreamIndex;
  if (fs::exists(current)) {
    std::ifstream input(current, std::ios::binary);
    auto prior = nlohmann::json::parse(input, nullptr, false);
    if (!prior.is_object()) {
      return std::unexpected(
          "invalid stream index; back it up before reimport");
    }
    // Labels belong to the author. Compare only the source bindings the
    // converter owns and retain the original index bytes on an exact match.
    prior.erase("display_name");
    for (const auto* key : {"streams", "xa"}) {
      if (!prior.contains(key) || !prior.at(key).is_array()) {
        return std::unexpected(
            "invalid stream index; restore its source bindings");
      }
      for (auto& item : prior.at(key)) {
        if (item.is_object()) item.erase("display_name");
      }
    }
    if (prior == index) return {};
    return std::unexpected(
        "audio/streams/index.json: conflicting source bindings; "
        "preserve existing assets and use a new root");
  }
  const auto text = index.dump(2) + "\n";
  return Extract::WriteOutputFiles(
      tracks.destination, std::array{Extract::OutputBytes{
                              kStreamIndex, std::as_bytes(std::span(text))}});
}

int PrepareStreams(const Content::Disc& disc, MediaBatch& tracks,
                   const std::optional<fs::path>& ffmpeg,
                   std::span<const Content::DiscEntry> files) {
  nlohmann::json entries = nlohmann::json::array();
  nlohmann::json xa = nlohmann::json::array();
  for (const auto& file : files) {
    if (!file.directory && file.path.ends_with(Content::kXaExtension)) {
      SetupStatus(std::format("Converting streamed audio: {}", file.path));
      if (!ConvertOrKeepXa(disc, tracks, ffmpeg, file)) {
        return 1;
      }
      xa.push_back({{"source", file.path},
                    {"lba", file.lba},
                    {"source_bytes", file.size},
                    {"file", 1},
                    {"channel", 0},
                    {"sectors_per_second", Content::kXaSectorsPerSecond},
                    {"asset", Content::XaAudioFile(file.path)}});
      continue;
    }
    if (file.directory || !file.path.starts_with("EFFECT/") ||
        !file.path.ends_with(".P")) {
      continue;
    }
    auto bytes = disc.ReadFile(file);
    if (!bytes) {
      VS::Core::LogError("extract", "{}", bytes.error());
      return 1;
    }
    auto streams = Content::FindEffectAudioStreams(*bytes);
    if (!streams) {
      VS::Core::LogError("extract", "{}: {}", file.path, streams.error());
      return 1;
    }
    for (const auto& source : *streams) {
      auto stream = Content::DecodeAudioStream(source.bytes);
      if (!stream) {
        VS::Core::LogError("extract", "{} at {}: {}", file.path, source.offset,
                           stream.error());
        return 1;
      }
      if (auto result = PrepareEffectStream(tracks, *stream); !result) {
        VS::Core::LogError("extract", "{}: {}", file.path, result.error());
        return 1;
      }
      entries.push_back({{"source", file.path},
                         {"offset", source.offset},
                         {"bytes", source.bytes.size()},
                         {"id", stream->info.id}});
      VS::Core::LogInfo("extract", "{}: stream {}, {} channels, {} frames",
                        file.path, stream->info.id, stream->info.channels,
                        stream->info.frames);
    }
  }
  if (entries.empty() && xa.empty()) {
    VS::Core::LogError("extract",
                       "no effect-package or XA audio streams found");
    return 1;
  }
  const auto index = PrepareStreamIndex(
      tracks, {{"version", 1}, {"streams", entries}, {"xa", xa}});
  if (!index) {
    VS::Core::LogError("extract", "{}", index.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "prepared {} effect streams and {} XA tracks",
                    entries.size(), xa.size());
  return 0;
}

int ConvertStreams(const Content::Disc& disc, const fs::path& out,
                   const std::optional<fs::path>& ffmpeg,
                   std::span<const Content::DiscEntry> files,
                   bool force = false) {
  const auto loaded = Content::LoadConversionManifest(out);
  if (!loaded) {
    VS::Core::LogError("extract", "{}", loaded.error());
    return 1;
  }
  fs::create_directories(out);
  Extract::OutputStaging staging;
  const auto destination = staging.Create(out);
  if (!destination) {
    VS::Core::LogError("extract", "{}", destination.error());
    return 1;
  }
  const auto previous = loaded->value_or(Content::ConversionManifest{});
  MediaBatch tracks{
      out, *destination, previous,
      Extract::StartBatch(previous, Content::kXaFlacConverterName,
                          Content::kXaFlacConverterVersion, force),
      force};
  if (PrepareStreams(disc, tracks, ffmpeg, files) != 0) return 1;
  if (auto published = tracks.Publish(staging); !published) {
    VS::Core::LogError("extract", "{}", published.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "audio streams ready");
  return 0;
}

int ListDisc(const Content::Disc& disc) {
  for (const auto& file : disc.Files()) {
    std::printf("%8u %10u %c%c %s\n", file.lba, file.size,
                file.directory ? 'd' : '-', file.interleaved ? 'x' : '-',
                file.path.c_str());
  }
  std::printf("%zu entries, label '%s'\n", disc.Files().size(),
              std::string(disc.Label()).c_str());
  return 0;
}

// catalogs/ from the manifest and executable already under root.
int WriteCatalogs(const fs::path& root) {
  const auto written = Content::WriteAssetCatalogs(root);
  if (!written) {
    VS::Core::LogError("extract", "{}", written.error());
    return 1;
  }
  if (auto audio = Extract::UpgradeAudioRoles(root); !audio) {
    VS::Core::LogError("extract", "audio roles: {}", audio.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "wrote {} with {} assets",
                    Platform::PathText(root / "catalogs"), *written);
  return 0;
}

// textures/ and manifest.json from the disc files already under root.
int ConvertBackgrounds(const fs::path& root, bool force) {
  const auto report = Extract::ConvertDiscBackgrounds(root, force);
  if (!report) {
    VS::Core::LogError("extract", "{}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "backgrounds: {} converted, {} unchanged, {} removed",
                    report->converted, report->unchanged, report->removed);
  return 0;
}

int ConvertImages(const fs::path& root, bool force,
                  decltype(&Extract::ConvertDiscImages) convert =
                      Extract::ConvertDiscImages) {
  const auto report = convert(root, force);
  if (!report) {
    VS::Core::LogError("extract", "{}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "images: {} converted, {} unchanged, {} aliased, {} stale "
                    "files removed",
                    report->converted, report->unchanged, report->aliased,
                    report->removed);
  return 0;
}

int ConvertBattleTables(const fs::path& root, bool force) {
  SetupStatus("Converting effects, actions and status data...");
  if (auto categories = Extract::ConvertDiscActionCategories(root, force);
      !categories) {
    VS::Core::LogError("extract", "action categories: {}", categories.error());
    return 1;
  }
  if (auto templates = Extract::ConvertEffectTemplates(root, force);
      !templates) {
    VS::Core::LogError("extract", "effect templates: {}", templates.error());
    return 1;
  }
  if (auto effects = Extract::ConvertDiscEffects(root, force); !effects) {
    VS::Core::LogError("extract", "effects: {}", effects.error());
    return 1;
  }
  if (auto actions = Extract::ConvertDiscActions(root, force); !actions) {
    VS::Core::LogError("extract", "actions: {}", actions.error());
    return 1;
  }
  if (auto status = Extract::ConvertDiscStatus(root, force); !status) {
    VS::Core::LogError("extract", "status: {}", status.error());
    return 1;
  }
  return 0;
}

// catalogs/menu/, catalogs/world/ and catalogs/enemies/ tables, the zone
// texture images and their manifest.json outputs from the disc files already
// under root. The zones name the enemy archetypes, so this follows the models.
int ConvertTables(const fs::path& root, bool force) {
  if (ConvertBattleTables(root, force) != 0) return 1;
  SetupStatus("Preparing credits, bestiary and item tables...");
  if (auto results = Extract::ConvertDiscEndingResults(root, force); !results) {
    VS::Core::LogError("extract", "ending results: {}", results.error());
    return 1;
  }
  if (auto font = Extract::ConvertDiscCreditsFont(root, force); !font) {
    VS::Core::LogError("extract", "credits font: {}", font.error());
    return 1;
  }
  if (auto credits = Extract::ConvertDiscCreditsTimeline(root, force);
      !credits) {
    VS::Core::LogError("extract", "credits timeline: {}", credits.error());
    return 1;
  }
  if (auto learning = Extract::ConvertDiscLearning(root, force); !learning) {
    VS::Core::LogError("extract", "learning: {}", learning.error());
    return 1;
  }
  if (auto bestiary = Extract::ConvertBestiary(root, force); !bestiary) {
    VS::Core::LogError("extract", "bestiary: {}", bestiary.error());
    return 1;
  }
  if (auto help = Extract::ConvertHelpPages(root, force); !help) {
    VS::Core::LogError("extract", "help pages: {}", help.error());
    return 1;
  }
  const auto materials = Extract::ConvertDiscMaterials(root, force);
  if (!materials) {
    VS::Core::LogError("extract", "{}", materials.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "materials: {} converted, {} unchanged",
                    materials->converted, materials->unchanged);
  const auto items = Extract::ConvertDiscItems(root, force);
  if (!items) {
    VS::Core::LogError("extract", "items: {}", items.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "items: {} converted, {} unchanged",
                    items->converted, items->unchanged);
  SetupStatus("Building game tables and workshop recipes...");
  const auto report = Extract::ConvertDiscTables(root, force);
  if (!report) {
    VS::Core::LogError("extract", "{}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "tables: {} converted, {} unchanged, {} stale files "
                    "removed",
                    report->converted, report->unchanged, report->removed);
  SetupStatus("Converting zones and texture palettes...");
  const auto zones = Extract::ConvertDiscZones(root, force);
  if (!zones) {
    VS::Core::LogError("extract", "{}", zones.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "zones: {} converted, {} unchanged, {} stale files removed, "
      "{} dependency records adopted",
      zones->converted, zones->unchanged, zones->removed,
      zones->dependencies_recorded);
  return UpgradeAuthoring(root);
}

using VS::Content::kEnemyBindingsFile;

// catalogs/enemies/ from the disc files already under root: the bindings at
// <root>\enemy-source-bindings.csv by the identity policy when absent (an
// existing file is kept, edits and all), then the enemy graph they name. It
// reads the item and action tables, and the rooms name its enemies.
int ConvertEnemies(const fs::path& root) {
  const fs::path bindings = root / kEnemyBindingsFile;
  std::error_code error;
  const bool exists = fs::exists(bindings, error);
  if (error) {
    VS::Core::LogError("extract", "{}: {}", Platform::PathText(bindings),
                       error.message());
    return 1;
  }
  if (!exists) {
    const auto written = Extract::WriteDiscEnemyBindings(root, bindings, false);
    if (!written) {
      VS::Core::LogError("extract", "enemy-bindings: {}", written.error());
      return 1;
    }
    VS::Core::LogInfo("extract", "enemy-bindings: {} bindings written to {}",
                      written->bindings, Platform::PathText(bindings));
  }
  SetupStatus("Converting enemy stats, equipment and abilities...");
  const auto report = Extract::ConvertDiscEnemies(root, bindings, false);
  if (!report) {
    VS::Core::LogError("extract", "enemies: {}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "enemies: {} converted, {} unchanged",
                    report->converted, report->unchanged);
  return 0;
}

// rooms/ (room.json, geometry glTF, collision images), the zones' bound
// preview images and their manifest.json outputs from the disc files already
// under root. The rooms name zones, enemies, items and backgrounds, so they
// follow the tables, enemies and backgrounds.
int ConvertRooms(const fs::path& root, bool force) {
  const auto report = Extract::ConvertDiscRooms(root, force);
  if (!report) {
    VS::Core::LogError("extract", "rooms: {}", report.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "rooms: {} converted, {} unchanged, {} stale files removed",
                    report->converted, report->unchanged, report->removed);
  return 0;
}

// models/characters/ and models/weapons/ glTF models, models/animation-sets/
// JSON sets, textures/actors/ effect texture images, models/archetypes/ enemy
// archetypes and their manifest.json outputs from the disc files already under
// root. The archetypes name the models and items, so they convert last.
int ConvertModels(const fs::path& root, bool force) {
  SetupStatus("Converting character models...");
  const auto characters = Extract::ConvertDiscModels(root, force);
  if (!characters) {
    VS::Core::LogError("extract", "{}", characters.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "models: {} converted, {} unchanged, {} stale files "
                    "removed",
                    characters->converted, characters->unchanged,
                    characters->removed);
  SetupStatus(std::format("Converted {} characters. Building weapon models...",
                          characters->converted));
  const auto weapons = Extract::ConvertDiscWeapons(root, force);
  if (!weapons) {
    VS::Core::LogError("extract", "{}", weapons.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "weapons: {} converted, {} unchanged, {} stale files "
                    "removed",
                    weapons->converted, weapons->unchanged, weapons->removed);
  SetupStatus(std::format("Converted {} weapons. Building animation sets...",
                          weapons->converted));
  const auto sets = Extract::ConvertDiscAnimationSets(root, force);
  if (!sets) {
    VS::Core::LogError("extract", "{}", sets.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "animation sets: {} converted, {} unchanged, {} stale "
                    "files removed",
                    sets->converted, sets->unchanged, sets->removed);
  SetupStatus("Converting actor textures and animation requests...");
  const auto textures = Extract::ConvertDiscActorTextures(root, force);
  if (!textures) {
    VS::Core::LogError("extract", "{}", textures.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "actor textures: {} converted, {} unchanged, {} stale "
                    "files removed",
                    textures->converted, textures->unchanged,
                    textures->removed);
  if (LogRequestConversion(root, force) != 0) return 1;
  // The archetype headers name their blades and shields by item id.
  const auto items = Extract::ConvertDiscItems(root, force);
  if (!items) {
    VS::Core::LogError("extract", "items: {}", items.error());
    return 1;
  }
  SetupStatus("Building enemy archetypes...");
  const auto archetypes = Extract::ConvertDiscArchetypes(root, force);
  if (!archetypes) {
    VS::Core::LogError("extract", "{}", archetypes.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "archetypes: {} converted, {} unchanged, {} stale files "
                    "removed",
                    archetypes->converted, archetypes->unchanged,
                    archetypes->removed);
  return 0;
}

// The AV1 encoder movies use; none without FFmpeg or a disc image to read
// the movie's raw sectors from.
std::expected<std::optional<Content::Av1Encoder>, std::string> MovieEncoder(
    bool raw_sectors, const fs::path& out,
    const std::optional<fs::path>& ffmpeg) {
  if (!ffmpeg) {
    VS::Core::LogWarn(
        "extract",
        "FFmpeg not found (PATH or --ffmpeg): movies are listed, not "
        "converted");
    return std::nullopt;
  }
  if (!raw_sectors) return std::nullopt;
  auto found = Content::FindAv1Encoder(*ffmpeg, out / "ffmpeg-encoders.txt");
  if (!found) return std::unexpected(std::move(found.error()));
  VS::Core::LogInfo("extract", "movies use the FFmpeg encoder {}", found->name);
  return std::optional<Content::Av1Encoder>(std::move(*found));
}

// <out>\disc\<path>: a file's bytes as they are on the disc.
bool CopyDiscFile(const Content::Disc& disc, const fs::path& out,
                  const Content::DiscEntry& file) {
  const auto data = disc.ReadFile(file);
  if (!data) {
    VS::Core::LogError("extract", "{}", data.error());
    return false;
  }
  return WriteBytes(*data, out / "disc" / fs::path(file.path));
}

// The conversions that read the extracted files rather than the disc, then
// the interleaved streams.
int ConvertExtracted(const Content::Disc& disc, const fs::path& out,
                     const std::optional<fs::path>& ffmpeg,
                     std::span<const Content::DiscEntry> files) {
  SetupStatus("Building asset catalogs...");
  if (WriteCatalogs(out) != 0) return 1;
  SetupStatus("Converting images, textures and palettes...");
  if (ConvertImages(out, false) != 0) return 1;
  SetupStatus("Converting fonts and backgrounds...");
  if (auto compact = Extract::ConvertCompactFont(out, false); !compact) {
    VS::Core::LogError("extract", "{}", compact.error());
    return 1;
  }
  if (auto variable = Extract::ConvertVariableFont(out, false); !variable) {
    VS::Core::LogError("extract", "{}", variable.error());
    return 1;
  }
  if (auto files = Extract::ConvertFileFonts(out, false); !files) {
    VS::Core::LogError("extract", "{}", files.error());
    return 1;
  }
  if (ConvertBackgrounds(out, false) != 0) return 1;
  if (ConvertModels(out, false) != 0) return 1;
  if (ConvertTables(out, false) != 0) return 1;
  SetupStatus("Matching enemies to their source files...");
  if (ConvertEnemies(out) != 0) return 1;
  SetupStatus("Converting rooms, geometry and collision maps...");
  if (ConvertRooms(out, false) != 0) return 1;
  SetupStatus("Importing sound banks and music...");
  if (ConvertBanks(out, false) != 0) return 1;
  SetupStatus("Converting music sequences...");
  if (auto sequences = Extract::ConvertAudioSequences(out, false); !sequences) {
    VS::Core::LogError("extract", "audio sequences: {}", sequences.error());
    return 1;
  }
  SetupStatus("Converting menu and save screen text...");
  if (auto text = Extract::ConvertSaveText(out, false); !text) {
    VS::Core::LogError("extract", "{}", text.error());
    return 1;
  }
  if (auto notices = Extract::ConvertBattleNotices(out, false); !notices) {
    VS::Core::LogError("extract", "{}", notices.error());
    return 1;
  }
  if (auto menus = Extract::ConvertMenuText(out, false); !menus) {
    VS::Core::LogError("extract", "{}", menus.error());
    return 1;
  }
  if (auto screen = Extract::ConvertSaveScreen(out, false); !screen) {
    VS::Core::LogError("extract", "{}", screen.error());
    return 1;
  }
  SetupStatus("Preparing streamed audio...");
  return WithLabels(ConvertStreams(disc, out, ffmpeg, files), out);
}

int ExtractDisc(const Content::Disc& disc, const fs::path& out,
                const std::optional<fs::path>& ffmpeg,
                std::span<const Content::DiscEntry> staged = {},
                bool force = false) {
  // <outdir>\disc\<path> for each file, and the manifest Content::DataStore
  // reads (sector, size, form, path). Interleaved files (movies, XA audio)
  // are listed with form "stream" until their converters write them.
  fs::create_directories(out);
  Extract::OutputStaging staging;
  auto destination = staging.Create(out);
  if (!destination) {
    VS::Core::LogError("extract", "{}", destination.error());
    return 1;
  }
  std::ofstream manifest(*destination / Content::DataStore::ManifestName,
                         std::ios::binary);
  if (!manifest) {
    VS::Core::LogError("extract", "cannot create the data manifest in {}",
                       Platform::PathText(out));
    return 1;
  }
  manifest << "lba\tsize\tform\tpath\n";
  const bool raw_sectors = disc.IsImage() || !staged.empty();
  const auto encoder = MovieEncoder(raw_sectors, *destination, ffmpeg);
  if (!encoder) {
    VS::Core::LogError("extract", "{}", encoder.error());
    return 1;
  }
  const auto loaded = Content::LoadConversionManifest(out);
  if (!loaded) {
    VS::Core::LogError("extract", "{}", loaded.error());
    return 1;
  }
  const Content::ConversionManifest previous =
      loaded->value_or(Content::ConversionManifest{});
  MediaBatch movies{
      out, *destination, previous,
      Extract::StartBatch(previous, Content::kStrMkvConverterName,
                          Content::kStrMkvConverterVersion, force),
      force};
  int written = 0;
  int skipped = 0;
  const auto files = staged.empty() ? std::span(disc.Files()) : staged;
  SetupStatus("Reading disc files...");
  for (const auto& f : files) {
    if (f.directory) {
      continue;
    }
    if (f.interleaved) {
      bool converted = false;
      if (f.path.ends_with(Content::kMovieExtension) && raw_sectors) {
        SetupStatus(std::format("Encoding the intro movie: {}", f.path));
        const auto movie =
            ConvertOrKeepMovie(disc, movies, ffmpeg, *encoder, f);
        if (!movie) return 1;
        converted = *movie;
        SetupStatus("Continuing disc extraction...");
      }
      manifest << f.lba << '\t' << f.size << '\t'
               << (converted ? Content::kMovieForm : "stream") << '\t' << f.path
               << '\n';
      ++(converted ? written : skipped);
      continue;
    }
    if (!CopyDiscFile(disc, *destination, f)) return 1;
    manifest << f.lba << '\t' << f.size << "\traw\t" << f.path << '\n';
    ++written;
    constexpr int kFileInterval = 1000;
    if (written % kFileInterval == 0) {
      SetupStatus(std::format("Extracted {} disc files...", written));
    }
  }
  manifest.close();
  if (!manifest) {
    VS::Core::LogError("extract", "cannot finish the data manifest in {}",
                       Platform::PathText(out));
    return 1;
  }
  if (const auto published = movies.Publish(staging); !published) {
    VS::Core::LogError("extract", "{}", published.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract", "wrote {} files to {} ({} interleaved listed, not converted)",
      written, Platform::PathText(out), skipped);
  return ConvertExtracted(disc, out, ffmpeg, files);
}

int LauncherExtract(int argc, char** argv) {
  if (argc != kExtractArguments + 2 ||
      std::string_view(argv[kExtractArguments]) != "--ffmpeg") {
    return Usage();
  }
  VS::Core::SetConsoleLogLevel(VS::Core::LogLevel::Info);
  VS::Core::SetLogLevel(VS::Core::LogLevel::Debug);
  VS::Core::SetLogObserver(ShowSetupProgress);
  SetupStatus("Opening the verified disc image...");
  const auto out = Platform::Utf8Path(argv[kOutputArgument]);
  if (!fs::is_directory(out) || !fs::is_empty(out)) {
    VS::Core::LogError("extract", "Setup requires an empty staging folder");
    return 1;
  }
  const auto disc = Content::Disc::Open(Platform::Utf8Path(argv[2]));
  if (!disc) {
    VS::Core::LogError("extract", "{}", disc.error());
    return 1;
  }
  if (ExtractDisc(**disc, out, FindFfmpeg(argc, argv)) != 0) return 1;
  const auto checked = VS::Launcher::VerifyExtractedAssets(
      out, **disc, [](const VS::Launcher::ProgressUpdate& update) {
        SetupStatus(update.message);
      });
  if (!checked) {
    VS::Core::LogError("extract", "{}", checked.error());
    return 1;
  }
  SetupStatus(VS::Launcher::kSetupVerified);
  return 0;
}

int ReportStage(std::string_view command,
                const std::expected<void, std::string>& result) {
  if (!result) {
    VS::Core::LogError("extract", "{}: {}", command, result.error());
    return 1;
  }
  VS::Core::LogInfo("extract", "{}: complete", command);
  return 0;
}

std::optional<int> PipelineCommand(std::string_view cmd, int argc,
                                   char** argv) {
  const auto path = [&](int index) { return Platform::Utf8Path(argv[index]); };
  if (cmd == "room-preview") {
    if (argc != kExtractArguments + 1) return Usage();
    return ReportStage(
        cmd, Extract::ExportRoomPreview(path(2), argv[kOutputArgument],
                                        path(kExtractArguments)));
  }
  if (cmd == "verify-stage") {
    if (argc != kMinimumArguments) return Usage();
    return ReportStage(cmd, Extract::VerifyStage(path(2)));
  }
  if (cmd == "stage") {
    if (argc != kExtractArguments) return Usage();
    return ReportStage(cmd, Extract::StageDisc(path(2), path(kOutputArgument)));
  }
  if (cmd == "validate") {
    auto mode = Extract::Validation::kRuntime;
    if (argc == kExtractArguments) {
      const std::string_view flag = argv[3];
      if (flag == "--strict-no-binary-deps") {
        mode = Extract::Validation::kStrictNoBinaryDeps;
      } else if (flag != "--runtime-only") {
        return Usage();
      }
    } else if (argc != kMinimumArguments) {
      return Usage();
    }
    return ReportStage(cmd, Extract::ValidateOutput(path(2), mode));
  }
  if (cmd != "convert" && cmd != "pipeline") return std::nullopt;
  const int args =
      cmd == "pipeline" ? kExtractArguments + 1 : kExtractArguments;
  if (argc != args &&
      (argc != args + 2 || std::string_view(argv[args]) != "--ffmpeg")) {
    return Usage();
  }
  const auto stage = path(args - 2);
  const auto out = path(args - 1);
  if (cmd == "pipeline") {
    if (ReportStage("stage", Extract::StageDisc(path(2), stage)) != 0) return 1;
  }
  const auto convert = [&](const Content::Disc& disc,
                           std::span<const Content::DiscEntry> files,
                           const fs::path& pending) {
    const auto ffmpeg = FindFfmpeg(argc, argv);
    if (!ffmpeg) {
      VS::Core::LogError("extract",
                         "Conversion requires FFmpeg on PATH or --ffmpeg");
      return 1;
    }
    const auto probe = Platform::RunProcess(
        std::vector<std::string>{Platform::PathText(*ffmpeg), "-version"});
    if (!probe || *probe != 0) {
      VS::Core::LogError("extract", "Cannot run FFmpeg: {}",
                         Platform::PathText(*ffmpeg));
      return 1;
    }
    return ExtractDisc(disc, pending, ffmpeg, files);
  };
  return ReportStage(
      "runtime conversion (see coverage.tsv for source dispositions)",
      Extract::ConvertStage(stage, out, convert));
}

bool ValidStreamArguments(int argc, char** argv) {
  return argc == kExtractArguments ||
         (argc == kExtractArguments + 2 &&
          std::string_view(argv[kExtractArguments]) == "--ffmpeg");
}

// <command> <datadir> [--force]: whether the arguments are valid, and
// whether --force is given.
std::optional<bool> ForceArgument(int argc, char** argv) {
  if (argc == kImageArguments) return false;
  if (argc == kForcedImageArguments &&
      std::string_view(argv[kOutputArgument]) == "--force") {
    return true;
  }
  return std::nullopt;
}

using TableResult = std::expected<Extract::TableConversionReport, std::string>;
using TableConverter = TableResult (*)(const fs::path&, bool);

std::expected<std::size_t, std::string> UpgradeActionDefinitions(
    const fs::path& root) {
  auto roles = Extract::UpgradeActionRoles(root);
  if (!roles) return std::unexpected(roles.error());
  auto tables = Extract::UpgradeActionAuthoring(root);
  if (!tables) return std::unexpected(tables.error());
  return *roles + tables->written;
}

struct RoleCommand {
  std::string_view command;
  std::string_view label;
  decltype(&Extract::UpgradeSceneSetIds) upgrade;
};
constexpr std::array kRoleCommands{
    RoleCommand{"audio-role-authoring", "audio roles",
                &Extract::UpgradeAudioRoles},
    RoleCommand{"effect-image-authoring", "effect images",
                &Extract::UpgradeEffectImages},
    RoleCommand{"enemy-role-authoring", "enemy roles",
                &Extract::UpgradeEnemyRoles},
    RoleCommand{"action-role-authoring", "action roles",
                &UpgradeActionDefinitions},
    RoleCommand{"world-authoring", "world roles", &Extract::UpgradeWorldRoles},
    RoleCommand{"zone-image-authoring", "zone images",
                &Extract::UpgradeZoneImages},
    RoleCommand{"scene-set-authoring", "scene sets",
                &Extract::UpgradeSceneSetIds},
    RoleCommand{"effect-authoring", "scene effects",
                &Extract::UpgradeSceneEffectIds},
    RoleCommand{"actor-role-authoring", "actor roles",
                &Extract::UpgradeActorRoles},
    RoleCommand{"weapon-shape-authoring", "weapon shapes",
                &Extract::UpgradeWeaponShapeIds},
    RoleCommand{"archetype-authoring", "archetype roles",
                &Extract::UpgradeArchetypeRoles},
};

// <command> <datadir> [--force] converters of one table set; a command with
// a report name also logs its counts.
struct TableCommand {
  std::string_view name;
  TableConverter convert;
  std::string_view report;
};

constexpr std::array kTableCommands{
    TableCommand{
        "action-categories", &Extract::ConvertDiscActionCategories, {}},
    TableCommand{"actions", &Extract::ConvertDiscActions, {}},
    TableCommand{"items", &Extract::ConvertDiscItems, "items"},
    TableCommand{"status", &Extract::ConvertDiscStatus, {}},
    TableCommand{"ending-results", &Extract::ConvertDiscEndingResults, {}},
    TableCommand{"credits-font", &Extract::ConvertDiscCreditsFont, {}},
    TableCommand{"credits-timeline", &Extract::ConvertDiscCreditsTimeline,
                 "credits timeline"},
    TableCommand{"events", &Extract::ConvertDiscEvents, {}},
    TableCommand{"audio-sequences", &Extract::ConvertAudioSequences,
                 "audio sequences"},
    TableCommand{"areas", &Extract::ConvertDiscAreaMaps, {}},
    TableCommand{"effects", &Extract::ConvertDiscEffects, {}},
    TableCommand{"effect-templates", &Extract::ConvertEffectTemplates,
                 "effect templates"},
    TableCommand{"field-locations", &Extract::ConvertDiscFieldLocations, {}},
    TableCommand{
        "puzzle-challenges", &Extract::ConvertDiscPuzzleChallenges, {}},
    TableCommand{"learning", &Extract::ConvertDiscLearning, {}},
    TableCommand{"help-pages", &Extract::ConvertHelpPages, "help pages"},
};

// Whether `--force` follows <datadir> <bindings.csv>; nothing for any other
// argument list.
std::optional<bool> BindingForce(int argc, char** argv) {
  constexpr int kBindingArguments = 4;
  constexpr int kForcedBindingArguments = 5;
  if (argc == kBindingArguments) return false;
  if (argc == kForcedBindingArguments &&
      std::string_view(argv[kBindingArguments]) == "--force") {
    return true;
  }
  return std::nullopt;
}

int RunEnemyCommand(int argc, char** argv) {
  const auto force = BindingForce(argc, argv);
  if (!force) return Usage();
  const auto result = Extract::ConvertDiscEnemies(
      Platform::Utf8Path(argv[2]), Platform::Utf8Path(argv[3]), *force);
  if (!result) {
    VS::Core::LogError("extract", "{}", result.error());
    return 1;
  }
  VS::Core::LogInfo("extract",
                    "enemies: {} converted, {} unchanged, {} removed",
                    result->converted, result->unchanged, result->removed);
  return 0;
}

int RunEnemyBindingCommand(int argc, char** argv) {
  const auto force = BindingForce(argc, argv);
  if (!force) return Usage();
  const auto result = Extract::WriteDiscEnemyBindings(
      Platform::Utf8Path(argv[2]), Platform::Utf8Path(argv[3]), *force);
  if (!result) {
    VS::Core::LogError("extract", "{}", result.error());
    return 1;
  }
  VS::Core::LogInfo(
      "extract",
      "enemy-bindings: {} bindings, {} enemies, {} species, {} body plans; {}",
      result->bindings, result->enemies, result->species, result->body_plans,
      result->written ? "written" : "unchanged");
  return 0;
}

// The exit code of a table command, or nothing when `cmd` names none.
std::optional<int> RunTableCommand(std::string_view cmd, int argc,
                                   char** argv) {
  if (cmd == "enemies") return RunEnemyCommand(argc, argv);
  if (cmd == "enemy-bindings") return RunEnemyBindingCommand(argc, argv);
  const auto command =
      std::ranges::find(kTableCommands, cmd, &TableCommand::name);
  if (command == kTableCommands.end()) return std::nullopt;
  const auto force = ForceArgument(argc, argv);
  if (!force) return Usage();
  const auto result = command->convert(Platform::Utf8Path(argv[2]), *force);
  if (!result) {
    VS::Core::LogError("extract", "{}", result.error());
    return 1;
  }
  if (!command->report.empty()) {
    VS::Core::LogInfo("extract", "{}: {} converted, {} unchanged, {} removed",
                      command->report, result->converted, result->unchanged,
                      result->removed);
  }
  return 0;
}

std::optional<int> RunDefinitionCommand(std::string_view cmd, int argc,
                                        char** argv) {
  if (cmd == "model-sounds") {
    if (argc != kCatalogArguments) return Usage();
    const auto root = Platform::Utf8Path(argv[2]);
    auto run = Extract::StartRun(root);
    if (!run) {
      VS::Core::LogError("extract", "model sounds: {}", run.error());
      return 1;
    }
    const auto upgraded = Extract::UpgradeModelSounds(root, run->previous);
    if (!upgraded) {
      VS::Core::LogError("extract", "model sounds: {}", upgraded.error());
      return 1;
    }
    VS::Core::LogInfo("extract", "model sounds: {} updated files", *upgraded);
    return 0;
  }
  static constexpr std::array kScreenCommands{
      std::pair{"save-screen", &Extract::ConvertSaveScreen},
      std::pair{"compact-font", &Extract::ConvertCompactFont},
      std::pair{"variable-font", &Extract::ConvertVariableFont},
      std::pair{"file-fonts", &Extract::ConvertFileFonts},
      std::pair{"battle-notices", &Extract::ConvertBattleNotices},
      std::pair{"menu-text", &Extract::ConvertMenuText},
  };
  for (const auto& [command, convert] : kScreenCommands) {
    if (cmd != command) continue;
    const auto force = ForceArgument(argc, argv);
    if (!force) return Usage();
    const auto result = convert(Platform::Utf8Path(argv[2]), *force);
    if (!result) VS::Core::LogError("extract", "{}", result.error());
    return result ? 0 : 1;
  }
  if (cmd == "text" || cmd == "bestiary") {
    const auto force = ForceArgument(argc, argv);
    if (!force) return Usage();
    auto result =
        cmd == "text"
            ? Extract::ConvertSaveText(Platform::Utf8Path(argv[2]), *force)
            : Extract::ConvertBestiary(Platform::Utf8Path(argv[2]), *force);
    if (!result) VS::Core::LogError("extract", "{}", result.error());
    return result ? 0 : 1;
  }
  return std::nullopt;
}

std::optional<int> RunAuthoringCommand(std::string_view cmd, int argc,
                                       char** argv) {
  for (const auto& [command, label, upgrade] : kRoleCommands) {
    if (cmd != command) continue;
    if (argc != kCatalogArguments) return Usage();
    const auto result = upgrade(Platform::Utf8Path(argv[2]));
    if (!result) {
      VS::Core::LogError("extract", "{}: {}", label, result.error());
      return 1;
    }
    VS::Core::LogInfo("extract", "{}: {} files updated", label, *result);
    return 0;
  }
  if (cmd == "event-authoring") {
    if (argc != kCatalogArguments) return Usage();
    return UpgradeEventAuthoring(Platform::Utf8Path(argv[2]));
  }
  if (cmd == "ui-authoring") {
    if (argc != kCatalogArguments) return Usage();
    const auto root = Platform::Utf8Path(argv[2]);
    if (!fs::is_regular_file(root / Content::kConversionManifestName)) {
      VS::Core::LogError("extract",
                         "UI authoring requires a converted data root");
      return 1;
    }
    const auto result = Extract::UpgradeUiImageAuthoring(root);
    if (!result) VS::Core::LogError("extract", "{}", result.error());
    return result ? 0 : 1;
  }
  if (cmd == "workshop-authoring") {
    if (argc != kCatalogArguments) return Usage();
    return UpgradeWorkshop(Platform::Utf8Path(argv[2]));
  }
  if (cmd == "authoring") {
    if (argc != kCatalogArguments) return Usage();
    const fs::path root = Platform::Utf8Path(argv[2]);
    return WithLabels(UpgradeAuthoring(root), root);
  }
  return std::nullopt;
}
}  // namespace

int Run(int argc, char** argv) {
  if (argc < kMinimumArguments) {
    return Usage();
  }
  const std::string_view cmd = argv[1];
  if (cmd == "launcher-extract") return LauncherExtract(argc, argv);
  if (const auto result = PipelineCommand(cmd, argc, argv)) return *result;
  if (const auto table = RunTableCommand(cmd, argc, argv)) return *table;
  if (const auto result = RunDefinitionCommand(cmd, argc, argv)) return *result;
  if (const auto authored = RunAuthoringCommand(cmd, argc, argv)) {
    return *authored;
  }
  if (cmd == "catalogs") {
    return argc == kCatalogArguments
               ? WithLabels(WriteCatalogs(Platform::Utf8Path(argv[2])),
                            Platform::Utf8Path(argv[2]))
               : Usage();
  }
  if (cmd == "images" || cmd == "menu-images" || cmd == "system-images" ||
      cmd == "tables" || cmd == "models" || cmd == "banks" || cmd == "labels" ||
      cmd == "backgrounds" || cmd == "rooms") {
    const auto force = ForceArgument(argc, argv);
    if (!force) return Usage();
    const fs::path root = Platform::Utf8Path(argv[2]);
    if (cmd == "labels") return LabelAssets(root, *force);
    if (cmd == "menu-images") {
      return ConvertImages(root, *force, Extract::ConvertDiscMenuImages);
    }
    if (cmd == "system-images") {
      return ConvertImages(root, *force, Extract::ConvertDiscSystemImages);
    }
    if (cmd == "backgrounds") return ConvertBackgrounds(root, *force);
    if (cmd == "rooms") return ConvertRooms(root, *force);
    if (cmd == "models") return WithLabels(ConvertModels(root, *force), root);
    if (cmd == "banks") return WithLabels(ConvertBanks(root, *force), root);
    return WithLabels(cmd == "images" ? ConvertImages(root, *force)
                                      : ConvertTables(root, *force),
                      root);
  }
  auto disc = Content::Disc::Open(Platform::Utf8Path(argv[2]));
  if (!disc) {
    VS::Core::LogError("extract", "{}", disc.error());
    return 1;
  }
  if (cmd == "list") {
    return ListDisc(**disc);
  }
  const bool force_media =
      argc > kExtractArguments && std::string_view(argv[argc - 1]) == "--force";
  const int media_args = force_media ? argc - 1 : argc;
  if (cmd == "streams" && ValidStreamArguments(media_args, argv)) {
    const fs::path root = Platform::Utf8Path(argv[kOutputArgument]);
    return WithLabels(ConvertStreams(**disc, root, FindFfmpeg(media_args, argv),
                                     (*disc)->Files(), force_media),
                      root);
  }
  if (cmd == "extract" && argc >= kExtractArguments) {
    return ExtractDisc(**disc, Platform::Utf8Path(argv[kOutputArgument]),
                       FindFfmpeg(media_args, argv), {}, force_media);
  }
  return Usage();
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) try {
  std::vector<std::string> values;
  values.reserve(argc);
  for (int index = 0; index < argc; ++index) {
    values.push_back(Platform::PathText(fs::path(argv[index])));
  }
  std::vector<char*> arguments;
  for (auto& value : values) arguments.push_back(value.data());
  return Run(argc, arguments.data());
#else
int main(int argc, char** argv) try {
  return Run(argc, argv);
#endif
} catch (const std::exception& error) {
  std::fprintf(stderr, "extract: %s\n", error.what());
  return 1;
} catch (...) {
  std::fputs("extract: unknown failure\n", stderr);
  return 1;
}
