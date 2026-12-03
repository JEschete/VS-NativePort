#include "Field/LocationCatalogLive.hpp"

#include "Content/DataStore.hpp"
#include "Core/Log.hpp"

namespace VS::Field {
namespace {
constexpr const char* kChannel = "field.locations";
}  // namespace

const Content::FieldLocationCatalog* LiveFieldLocations() {
  const auto* store = Content::DataStore::Get();
  return store != nullptr ? store->FieldLocations() : nullptr;
}

Content::CountableRooms LiveCountableRooms() {
  const auto* catalog = LiveFieldLocations();
  if (catalog == nullptr) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      VS::Core::LogWarn(kChannel,
                        "no field locations catalog is loaded (run VS.Extract "
                        "field-locations <datadir>); map completion is 0");
    }
    return {};
  }
  return catalog->Countable();
}
}  // namespace VS::Field
