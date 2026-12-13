#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ShpModelConversion.hpp"

// The zud-json converter (ASSET_PIPELINE.md §6.2.5, #200): each MAP\*.ZUD
// enemy bundle becomes a vs.actor-archetype JSON file under
// models\archetypes\ (Content/ActorArchetype.hpp), recorded in manifest.json.
// Its id is archetype.<slug>, after the name of the first enemy template that
// loads it (ModelNaming.hpp ReadArchetypeIdentities), and its files are
// <slug>.*; the id the disc path suggests stays a compatibility alias. The
// header names its blade and shield by their item catalog ids.
//
// A ZUD copies the OBJ files a room enemy loads: its body SHP, weapon and
// shield WEPs, and common and battle SEQ banks. Each section that is byte for
// byte an OBJ file the earlier converters wrote is named by that output's id,
// so an edit to the model reaches every archetype that names it; a section
// that is no OBJ file is kept in the archetype's own form (a bank in the
// JSON, a body as a glTF model beside it). The output records each OBJ file
// it names, BATTLE.PRG (the event stride table) when it has a bank, and a
// body's texture lender as dependencies.
namespace VS::Extract {

// archetype.<directories>.<stem>, lowercase
// (MAP/Z001U00.ZUD -> archetype.map.z001u00): the compatibility alias.
[[nodiscard]] std::expected<std::string, std::string> ArchetypeIdForDiscPath(
    std::string_view disc_path);

// An OBJ file a section names: its disc path, hash and conversion output.
struct ZudPart {
  std::string path;
  std::string source_sha256;
  std::string id;
};

struct ZudConversion {
  SourceFile zud;
  // The archetype's semantic id (archetype.<slug>); its files are <slug>.*.
  std::string id;
  // Each section's OBJ file, in ZudSection order; nothing for an empty
  // section or one that is no OBJ file.
  std::vector<std::optional<ZudPart>> parts;
  // The lender of a body that is no OBJ file and borrows its texture.
  std::optional<SourceFile> lender;
  // The lender's shp-gltf model id (its manifest output for `lender`).
  std::string lender_id;
  SeqEventTable events;
  // The item catalog that names the header's blade and shield; none when
  // the tree has no item table (a header then holds no item).
  std::shared_ptr<const Content::ItemCatalog> items;
};

// One archetype's files and manifest entry. The ZUD and every section of its
// own must decode strictly, and the files must read back to the same
// document and rebuild the exact source bytes.
[[nodiscard]] std::expected<ConvertedModel, std::string> ConvertZudArchetype(
    const ZudConversion& conversion);

// Converts every ZUD files.tsv lists under `root`, then records them in
// root\manifest.json. The shp-gltf, wep-gltf and seq-gltf outputs of the OBJ
// files the sections match must already be recorded, and the item table
// (ItemConversion.hpp) converted so the header can name its blade and shield.
// An output whose source, dependencies and converter version are unchanged
// and whose files exist is kept as it is (so edits to it survive) unless
// `force`. Every archetype converts before anything is written.
[[nodiscard]] std::expected<ModelConversionReport, std::string>
ConvertDiscArchetypes(const std::filesystem::path& root, bool force);

// The zud-json converter and vs.actor-archetype schema version that wrote the
// header as numbered identity bytes; UpgradeAnimationAuthoring stops here.
inline constexpr std::uint32_t kNumberedHeaderArchetypeVersion = 2;
// The zud-json converter version that named the header but still numbered
// its body model's polygons; UpgradeArchetypeAuthoring stops here and
// UpgradeModelAuthoring names those next. The archetype schema stays at its
// named header version.
inline constexpr std::uint32_t kNamedHeaderArchetypeVersion = 3;
// The zud-json converter version that wrote the readable body layout but
// still numbered gimmick commands; UpgradeGimmickAuthoring names them next.
inline constexpr std::uint32_t kReadableArchetypeVersion = 7;
// The zud-json converter and vs.actor-archetype schema versions that kept the
// header's blade and shield as item numbers (blade_item_id, shield_item_id)
// and the ids the disc path suggests (archetype.map.z001u00, files in
// models\zud); UpgradeGimmickAuthoring stops here and UpgradeModelIds names
// them next.
inline constexpr std::uint32_t kItemNumberArchetypeVersion = 8;
inline constexpr std::uint32_t kItemNumberArchetypeSchemaVersion = 5;

// The header those versions wrote: the item numbers (null for none), the
// categories and materials by name and the movement class as a number.
[[nodiscard]] Content::JsonDocument ItemNumberHeaderJson(
    const Content::ArchetypeHeader& header);

// An archetype document of kItemNumberArchetypeSchemaVersion: its header's
// bytes, and the rest as the current reader reads it (a header without
// items).
struct ItemNumberArchetype {
  Content::ArchetypeHeader header;
  Content::ActorArchetypeDocument document;
};
[[nodiscard]] std::expected<ItemNumberArchetype, std::string>
ItemNumberArchetypeOf(const Content::JsonDocument& json,
                      const std::string& where);

// Moves the archetype `json` holds from kItemNumberArchetypeSchemaVersion to
// the current schema, naming its blade and shield by `items` (null when the
// tree has no item table, so the header can name no item); whether it did.
// A current document is left as it is.
[[nodiscard]] std::expected<bool, std::string> NameArchetypeItems(
    Content::JsonDocument& json, const std::string& where,
    const Content::ItemCatalog* items);

struct ArchetypeAuthoringReport {
  std::size_t headers = 0;  // headers rewritten in their named form
  std::size_t written = 0;  // files written, with the manifest
};

// Rewrites the header of each existing archetype output that still numbers
// its identity bytes (Content/ActorArchetype.hpp) in its named form, without
// reconverting source assets or replacing authored values and labels. Each
// header is checked to give back the same bytes; the converter version is
// published last, and a file already current is left as it is, so an
// interrupted run resumes.
[[nodiscard]] std::expected<ArchetypeAuthoringReport, std::string>
UpgradeArchetypeAuthoring(const std::filesystem::path& root);

}  // namespace VS::Extract
