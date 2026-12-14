#pragma once

#include <expected>
#include <memory>
#include <string>
#include <string_view>

#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"

// The event scripts the game runs (#202): events/<id>.json, as the conversion
// manifest publishes it. The data store verified the outputs' sources when it
// opened; a load checks the registration, the schema and the script.
namespace VS::Content {
[[nodiscard]] std::expected<std::shared_ptr<const EventScript>, std::string>
LoadEventScript(const DataStore& store, std::string_view id);
}  // namespace VS::Content
