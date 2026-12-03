#pragma once

#include "Content/FieldLocationCatalog.hpp"

// The open data store's field locations (catalogs/world/field-locations):
// where each location number leads and which locations map completion
// counts. Every map completion share reads its countable set and total here.
namespace VS::Field {
// The loaded catalog, or null when the data store holds none.
[[nodiscard]] const Content::FieldLocationCatalog* LiveFieldLocations();
// The loaded catalog's countable locations; none (so every share is 0) when
// no catalog is loaded, which is logged once.
[[nodiscard]] Content::CountableRooms LiveCountableRooms();
}  // namespace VS::Field
