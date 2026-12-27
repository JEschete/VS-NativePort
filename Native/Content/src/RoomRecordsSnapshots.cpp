#include <algorithm>
#include <cstddef>
#include <expected>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Core/Sha256.hpp"
#include "Platform/Paths.hpp"
#include "Platform/Sha256.hpp"

namespace VS::Content {
namespace {

struct CapturedFile {
  std::string path;
  ImageFileBytes bytes;
  std::optional<Core::Sha256Digest> digest;
};
using Files = std::vector<CapturedFile>;
using Status = std::expected<void, std::string>;

std::expected<Files, std::string> RoomFilesOf(const DataStore& store) {
  Files files;
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("room snapshot: no conversion manifest");
  }
  for (const auto& output : manifest->outputs) {
    if (output.converter != kRoomConverterName || !output.alias_of.empty()) {
      continue;
    }
    auto directory = RoomDirectoryOf(output.id);
    if (!directory) return std::unexpected(directory.error());
    for (const auto name :
         {kRoomFile, kRoomCollisionFloorFile, kRoomCollisionCeilingFile}) {
      files.push_back({.path = *directory + "/" + std::string(name),
                       .bytes = {},
                       .digest = {}});
    }
    const auto sounds = *directory + "/audio/sfx/";
    for (const auto& path : output.files) {
      if (path.starts_with(sounds) && path.ends_with(".seq.json")) {
        files.push_back({.path = path, .bytes = {}, .digest = {}});
      }
    }
  }
  std::ranges::sort(files, {}, &CapturedFile::path);
  return files;
}

std::vector<std::future<Status>> ReadFiles(Files& files,
                                           const ImageFileReader& read) {
  constexpr std::size_t kMaxWorkers = 4;
  const auto workers = std::min(kMaxWorkers, files.size());
  std::vector<std::future<Status>> tasks;
  for (std::size_t worker = 0; worker < workers; ++worker) {
    tasks.push_back(std::async(
        std::launch::async, [&files, workers, worker, read]() -> Status {
          for (auto at = worker; at < files.size(); at += workers) {
            auto& file = files.at(at);
            file.bytes = read(file.path);
            if (!file.bytes) continue;
            auto digest = Platform::Sha256Of(*file.bytes);
            if (!digest) return std::unexpected(digest.error());
            file.digest = *digest;
          }
          return {};
        }));
  }
  return tasks;
}

JsonDocument StoreIdentity(const DataStore& store) {
  JsonDocument entries = JsonDocument::array();
  for (const auto& entry : store.Entries()) {
    entries.push_back(
        JsonDocument::array({entry.path, entry.lba, entry.size, entry.form}));
  }
  JsonDocument outputs = JsonDocument::array();
  const auto* manifest = store.Conversions();
  if (manifest != nullptr) {
    for (const auto& output : manifest->outputs) {
      outputs.push_back(JsonDocument::array(
          {output.id, output.source, output.source_sha256, output.converter,
           output.alias_of, output.files, output.unreferenced}));
    }
  }
  return JsonDocument::array({Platform::PathText(store.Root()),
                              std::move(entries), std::move(outputs)});
}

// Keep in step with RoomReferencesOf, ZoneHolding and CheckRoomEnemies.
JsonDocument ReferenceIdentity(const RoomCatalogs& catalogs,
                               const EnemyCatalog* enemies) {
  JsonDocument zones = JsonDocument::array();
  for (const auto& zone : catalogs.zones) {
    zones.push_back(JsonDocument::array(
        {zone.id, zone.legacy_zone, zone.rooms, zone.textures}));
  }
  JsonDocument items = JsonDocument::array();
  for (const auto& item : catalogs.items) {
    items.push_back(JsonDocument::array(
        {item.legacy_id ? JsonDocument(*item.legacy_id) : JsonDocument(nullptr),
         item.id, static_cast<unsigned>(item.kind)}));
  }
  JsonDocument imports = JsonDocument::array();
  for (const auto& import : catalogs.enemy_imports) {
    imports.push_back(JsonDocument::array(
        {import.id, import.enemy, import.zone, import.slot}));
  }
  JsonDocument definitions = nullptr;
  if (enemies != nullptr) {
    definitions = JsonDocument::array();
    for (const auto& enemy : enemies->Definitions()) {
      definitions.push_back(enemy.id);
    }
  }
  JsonDocument requests = nullptr;
  if (catalogs.requests != nullptr) {
    requests = JsonDocument::array();
    for (const auto& request : catalogs.requests->requests) {
      requests.push_back(
          JsonDocument::array({request.legacy_request, request.animation_set}));
    }
  }
  JsonDocument assets = nullptr;
  if (catalogs.assets != nullptr) assets = catalogs.assets->Generation();
  JsonDocument effects = nullptr;
  if (catalogs.effects != nullptr) {
    effects = JsonDocument::array();
    for (const auto& [number, id] : catalogs.effects->ByNumber()) {
      effects.push_back(JsonDocument::array({number, id}));
    }
  }
  return JsonDocument::array(
      {std::move(zones), std::move(items), catalogs.backgrounds,
       catalogs.actions, std::move(imports), std::move(definitions),
       std::move(requests), std::move(assets), std::move(effects)});
}

std::expected<Core::Sha256Digest, std::string> Fingerprint(std::string context,
                                                           const Files& files) {
  JsonDocument inputs = JsonDocument::array();
  for (const auto& file : files) {
    JsonDocument digest = nullptr;
    if (file.digest) digest = Core::HexOf(*file.digest);
    inputs.push_back(JsonDocument::array({file.path, std::move(digest)}));
  }
  context += inputs.dump();
  return Platform::Sha256Of(std::as_bytes(std::span(context)));
}

ImageFileReader SnapshotReader(std::shared_ptr<const Files> files) {
  // Never reopen an input that was not captured by this identity.
  return [files = std::move(files)](const std::string& path) -> ImageFileBytes {
    const auto found =
        std::ranges::lower_bound(*files, path, {}, &CapturedFile::path);
    if (found == files->end() || found->path != path) return std::nullopt;
    return found->bytes;
  };
}

}  // namespace

struct RoomRecordsReader::Captured {
  Core::Sha256Digest context{};
  std::shared_ptr<const Files> files;
};

std::expected<Core::Sha256Digest, std::string> RoomRecordsReader::Capture() {
  auto inputs = RoomFilesOf(*store_);
  if (!inputs) return std::unexpected(inputs.error());
  auto files = std::make_shared<Files>(*std::move(inputs));
  auto tasks = ReadFiles(*files, DirectoryFileReader(store_->Root()));
  const auto* items = store_->Items();
  const RoomCatalogs catalogs{.zones = *zones_,
                              .items = items == nullptr
                                           ? std::span<const ItemDefinition>{}
                                           : items->Definitions(),
                              .backgrounds = backgrounds_,
                              .actions = *actions_,
                              .enemy_imports = enemy_imports_,
                              .requests = requests_.get(),
                              .assets = store_->Catalog(),
                              .effects = &effects_};
  auto context = JsonDocument::array(
      {StoreIdentity(*store_), ReferenceIdentity(catalogs, enemies_.get())});
  // Serialize immutable metadata while the file workers capture their bytes.
  auto context_text = context.dump();
  for (auto& task : tasks) {
    if (auto status = task.get(); !status) {
      return std::unexpected(status.error());
    }
  }
  auto identity = Fingerprint(context_text, *files);
  if (!identity) return std::unexpected(identity.error());
  auto context_digest =
      Platform::Sha256Of(std::as_bytes(std::span(context_text)));
  if (!context_digest) return std::unexpected(context_digest.error());
  captured_ = std::make_shared<const Captured>(
      Captured{.context = *context_digest, .files = files});
  files_ = SnapshotReader(std::move(files));
  return *identity;
}

std::optional<Core::Sha256Digest> RoomRecordsReader::CapturedContext() const {
  if (!captured_) return std::nullopt;
  return captured_->context;
}

std::expected<Core::Sha256Digest, std::string>
RoomRecordsReader::CapturedRoomInputs(std::string_view room_id) const {
  if (!captured_) return std::unexpected("room snapshot: not captured");
  auto directory = RoomDirectoryOf(room_id);
  if (!directory) return std::unexpected(directory.error());
  // Captured loads read only files of the room's directory (ReadRoomJson).
  const std::string prefix = *directory + "/";
  const auto& files = *captured_->files;
  Files room;
  for (auto at =
           std::ranges::lower_bound(files, prefix, {}, &CapturedFile::path);
       at != files.end() && at->path.starts_with(prefix); ++at) {
    room.push_back({.path = at->path, .bytes = {}, .digest = at->digest});
  }
  return Fingerprint(prefix, room);
}

}  // namespace VS::Content
