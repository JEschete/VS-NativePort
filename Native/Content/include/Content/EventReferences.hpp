#pragma once

// The stable ids event scripts name catalog numbers by (EventScript.hpp,
// #202): zones and their rooms, items, shared animation sets by the request
// that loads them, music, sound effect banks, splash images and effect
// packages (#216). Event files and room scripts read and write those
// arguments through one RoomReferences.
//
// A catalog that lists one file under several numbers binds its id to the
// lowest; the other numbers stay numbers, so reading back an id restores the
// number it was written from.

#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

#include "Content/RoomReferences.hpp"

namespace VS::Content {

class AssetCatalog;
class DataStore;
class EffectIds;
struct AnimationSetRequests;
struct ItemDefinition;
struct ZoneRecord;

struct EventReferenceCatalogs {
  std::span<const ZoneRecord> zones;
  std::span<const ItemDefinition> items;
  // Null leaves the domain unbound.
  const AnimationSetRequests* requests = nullptr;
  const AssetCatalog* assets = nullptr;
  const EffectIds* effects = nullptr;
};

// Binds every event domain the catalogs hold, rooms and items included.
[[nodiscard]] std::expected<void, std::string> AddEventReferences(
    RoomReferences& references, const EventReferenceCatalogs& catalogs);
// Only the domains rooms do not bind themselves (RoomReferencesOf): zones,
// animation set requests, music, sound banks, splash images and effects.
[[nodiscard]] std::expected<void, std::string> AddEventCatalogReferences(
    RoomReferences& references, const EventReferenceCatalogs& catalogs);

// The references of the catalogs published under `root` (VS.Extract, which
// has no open store). A table the root lacks leaves its domains unbound.
[[nodiscard]] std::expected<RoomReferences, std::string> ReadEventReferences(
    const std::filesystem::path& root);
// The references of the store's converted catalogs. A catalog the store
// lacks leaves its domain unbound; an event naming one of its ids then fails
// to load, naming the id.
[[nodiscard]] std::expected<std::shared_ptr<const RoomReferences>, std::string>
LoadEventReferences(const DataStore& store);

}  // namespace VS::Content
