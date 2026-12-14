#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>

#include "Content/AreaMap.hpp"
#include "Content/RoomReferences.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports the area maps (#201): every SMALL/*.ARM into areas/<slug>.json,
// named after its scene's name in MENU5.PRG's mapNames (RoomNaming.hpp), with
// the JSON Schema. What the canonical encoding does not reproduce (the
// visited words, unread marker bytes, untranslatable names) stays offline in
// areas/import/<slug>.json; every output rebuilds its original byte for byte
// before it is published.
namespace VS::Extract {

// An area's identity: area.<slug of its name>, or area.unused-<scene> for a
// scene without a name. The dummy map (scene 0) and unnamed scenes are
// placeholders.
struct AreaIdentity {
  std::string id;
  std::uint32_t scene = 0;
  std::string name;
  bool placeholder = false;
};

struct ConvertedArea {
  Content::AreaMap area;
  Content::EventScriptImport import;
};

// Refuses a file that does not decode, reload or rebuild exactly. Exits name
// their destinations by the ids `references` binds in Content::kAreaDomain.
[[nodiscard]] std::expected<ConvertedArea, std::string> ConvertAreaMapFile(
    const SourceFile& file, const AreaIdentity& identity,
    const Content::RoomReferences& references);

[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscAreaMaps(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
