// The ids event scripts name catalog numbers by (EventReferences.hpp).
#include "Content/EventReferences.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedZones.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/SplashImages.hpp"
#include "Content/TextFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

// Binds `id` to `legacy` unless the domain already names the id: a file a
// table lists under several numbers keeps the lowest.
std::expected<void, std::string> BindFirst(RoomReferences& references,
                                           std::string_view domain,
                                           std::int64_t legacy,
                                           std::string id) {
  if (references.LegacyOf(domain, id)) return {};
  return references.Add(domain, legacy, std::move(id));
}

template <std::size_t N>
std::expected<void, std::string> BindAudio(
    RoomReferences& references, std::string_view domain,
    const AssetCatalog& assets, const std::array<AssetHandle, N>& table) {
  for (std::size_t number = 0; number < table.size(); ++number) {
    const AssetRecord* const record = assets.Record(table.at(number));
    if (record == nullptr) continue;
    if (auto bound = BindFirst(references, domain,
                               static_cast<std::int64_t>(number), record->id);
        !bound) {
      return bound;
    }
  }
  return {};
}

std::expected<void, std::string> BindSplashImages(RoomReferences& references,
                                                  const AssetCatalog& assets) {
  for (std::size_t number = 0; number < kSplashImagePaths.size(); ++number) {
    const std::optional<std::string> id =
        AssetIdForDiscPath(kSplashImagePaths.at(number));
    const std::optional<AssetHandle> handle =
        id ? assets.Find(*id) : std::nullopt;
    const AssetRecord* const record = handle ? assets.Record(*handle) : nullptr;
    if (record == nullptr) continue;
    if (auto bound = BindFirst(references, kSplashImageDomain,
                               static_cast<std::int64_t>(number),
                               CanonicalSplashImageId(record->id));
        !bound) {
      return bound;
    }
  }
  return {};
}

// The effects the conversions publish; none without a conversion manifest.
std::expected<EffectIds, std::string> EffectsOf(
    const ConversionManifest* conversions) {
  if (conversions == nullptr) return EffectIds{};
  return PublishedEffectIds(*conversions);
}

}  // namespace

std::expected<void, std::string> AddEventCatalogReferences(
    RoomReferences& references, const EventReferenceCatalogs& catalogs) {
  for (const ZoneRecord& zone : catalogs.zones) {
    if (auto bound = references.Add(kZoneDomain, zone.legacy_zone, zone.id);
        !bound) {
      return bound;
    }
  }
  if (catalogs.requests != nullptr) {
    for (const AnimationSetRequest& request : catalogs.requests->requests) {
      if (auto bound = BindFirst(references, kAnimationSetDomain,
                                 request.legacy_request, request.animation_set);
          !bound) {
        return bound;
      }
    }
  }
  if (catalogs.effects != nullptr) {
    for (const auto& [number, id] : catalogs.effects->ByNumber()) {
      if (auto bound = references.Add(kEffectDomain, number, id); !bound) {
        return bound;
      }
    }
  }
  if (catalogs.assets == nullptr) return {};
  const AudioCatalog& audio = catalogs.assets->Audio();
  if (auto bound =
          BindAudio(references, kMusicDomain, *catalogs.assets, audio.music);
      !bound) {
    return bound;
  }
  if (auto bound = BindAudio(references, kSoundBankDomain, *catalogs.assets,
                             audio.sfx_banks);
      !bound) {
    return bound;
  }
  return BindSplashImages(references, *catalogs.assets);
}

std::expected<void, std::string> AddEventReferences(
    RoomReferences& references, const EventReferenceCatalogs& catalogs) {
  for (const ZoneRecord& zone : catalogs.zones) {
    for (std::size_t slot = 0; slot < zone.rooms.size(); ++slot) {
      const std::string& room = zone.rooms[slot];
      if (room.empty() || std::cmp_greater(slot, kRoomSlotLimit)) continue;
      if (auto bound =
              references.Add(kRoomZoneRoomDomain,
                             RoomZoneRoomKey(zone.legacy_zone,
                                             static_cast<std::uint32_t>(slot)),
                             room);
          !bound) {
        return bound;
      }
    }
  }
  for (const ItemDefinition& item : catalogs.items) {
    if (!item.legacy_id) continue;
    if (auto bound = references.Add(kRoomItemDomain, *item.legacy_id, item.id);
        !bound) {
      return bound;
    }
  }
  return AddEventCatalogReferences(references, catalogs);
}

std::expected<RoomReferences, std::string> ReadEventReferences(
    const std::filesystem::path& root) {
  const auto exists = [&root](std::string_view path) {
    std::error_code error;
    return std::filesystem::exists(root / Platform::Utf8Path(path), error);
  };
  const auto read = [&root](std::string_view path) {
    return ReadTextFile(root / Platform::Utf8Path(path));
  };
  std::vector<ZoneRecord> zones;
  if (exists(ZoneTablePath(ZoneTable::kZones))) {
    auto loaded = ReadZoneTables(read, ZoneTableScope::kPublished);
    if (!loaded) {
      return std::unexpected(
          std::format("the zone tables: {}", loaded.error()));
    }
    zones = *std::move(loaded);
  }
  std::optional<ItemCatalog> items;
  if (exists(kItemTablePath)) {
    auto text = read(kItemTablePath);
    if (!text) return std::unexpected(text.error());
    auto parsed = ParseItems(*text);
    if (!parsed) {
      return std::unexpected(
          std::format("{}: {}", kItemTablePath, parsed.error()));
    }
    items = *std::move(parsed);
  }
  std::optional<AnimationSetRequests> requests;
  if (exists(kAnimationSetRequestsPath)) {
    auto text = read(kAnimationSetRequestsPath);
    if (!text) return std::unexpected(text.error());
    auto parsed = ParseAnimationSetRequests(*text);
    if (!parsed) {
      return std::unexpected(
          std::format("{}: {}", kAnimationSetRequestsPath, parsed.error()));
    }
    requests = *std::move(parsed);
  }
  std::optional<AssetCatalog> assets;
  if (exists(std::format("{}/{}", kCatalogDirectory, kAssetCatalogFile))) {
    auto loaded = AssetCatalog::Load(root, 1);
    if (!loaded) return std::unexpected(loaded.error());
    assets = *std::move(loaded);
  }
  auto conversions = LoadConversionManifest(root);
  if (!conversions) return std::unexpected(conversions.error());
  auto effects = EffectsOf(*conversions ? &**conversions : nullptr);
  if (!effects) return std::unexpected(effects.error());
  RoomReferences references;
  if (auto added = AddEventReferences(
          references, {.zones = zones,
                       .items = items ? items->Definitions()
                                      : std::span<const ItemDefinition>{},
                       .requests = requests ? &*requests : nullptr,
                       .assets = assets ? &*assets : nullptr,
                       .effects = &*effects});
      !added) {
    return std::unexpected(added.error());
  }
  return references;
}

std::expected<std::shared_ptr<const RoomReferences>, std::string>
LoadEventReferences(const DataStore& store) {
  // The store's catalogs do not change once it is open; the zone tables
  // reload when their files change (LoadConvertedZoneTables).
  struct Cached {
    const DataStore* store = nullptr;
    const ConversionManifest* conversions = nullptr;
    const AssetCatalog* assets = nullptr;
    std::uint32_t generation = 0;
    std::shared_ptr<const ItemCatalog> items;
    SharedZoneRecords zones;
    std::shared_ptr<const RoomReferences> references;
  };
  static std::mutex mutex;
  static Cached cached;
  SharedZoneRecords zones;
  if (auto loaded = LoadConvertedZoneTables(store)) zones = *std::move(loaded);
  const AssetCatalog* const assets = store.Catalog();
  Cached key{.store = &store,
             .conversions = store.Conversions(),
             .assets = assets,
             .generation = assets != nullptr ? assets->Generation() : 0,
             .items = store.ItemsShared(),
             .zones = zones,
             .references = nullptr};
  const std::scoped_lock lock(mutex);
  if (cached.references != nullptr && cached.store == key.store &&
      cached.conversions == key.conversions && cached.assets == key.assets &&
      cached.generation == key.generation && cached.items == key.items &&
      cached.zones == key.zones) {
    return cached.references;
  }
  std::shared_ptr<const AnimationSetRequests> requests;
  if (auto loaded = LoadAnimationSetRequests(store)) {
    requests = *std::move(loaded);
  }
  auto effects = EffectsOf(key.conversions);
  if (!effects) return std::unexpected(effects.error());
  auto references = std::make_shared<RoomReferences>();
  if (auto added = AddEventReferences(
          *references,
          {.zones = zones != nullptr ? std::span<const ZoneRecord>(*zones)
                                     : std::span<const ZoneRecord>{},
           .items = key.items != nullptr ? key.items->Definitions()
                                         : std::span<const ItemDefinition>{},
           .requests = requests.get(),
           .assets = assets,
           .effects = &*effects});
      !added) {
    return std::unexpected(added.error());
  }
  key.references = std::move(references);
  cached = std::move(key);
  return cached.references;
}

}  // namespace VS::Content
