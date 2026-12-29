#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/ZndFile.hpp"

// The zone and enemy tables the MAP\ZONE*.ZND files convert to
// (ASSET_PIPELINE.md §6.9, #199, #517): CSV tables with schemas under
// catalogs\world\ and catalogs\enemies\, one row per zone, room slot, zone
// texture and enemy kind. Rows name rooms and images by stable content id,
// never by sector: the loader finds each file's sector and read size from the
// extracted disc files.
//
// The enemy template tables (zone-enemies, zone-enemy-limbs and
// zone-enemy-parts: one row per template, with join tables for each
// template's limbs and equipment parts) are import-only layouts and are not
// published (#199): enemies are authored in the relational enemy catalogs,
// whose enemy-imports.csv records each template's provenance. The converter
// formats and reads them back in memory to prove each template rebuilds byte
// for byte.
//
// Every byte of a 0x464-byte template (Actors/CharacterInit.hpp) is in
// exactly one column or is reserved: the enemy row holds the scalars and the
// weapon, shield and accessory fields around their parts; a limb row the
// limb's fields but its armour; a part row one equipment part (blade, grip,
// gem, shield, accessory or a limb's armour).
// A limb row names each action slot's action by its id in
// catalogs/battle/actions.csv, empty for none. Reserved bytes, which no code
// reads (§4.1), have no column: the template's padding at 0x033, 0x236 and
// 0x237 and each limb's at +0x5A and +0x5B read as zero, each limb's +0x52 as
// 1 exactly when the limb has an armour material, and each action slot's
// index (+0x13, +0x17, +0x1B, +0x1F) as the slot's position, as on the disc.
// The equipment indices (the weapon's at 0x126, the shield's at 0x202, the
// accessory's at 0x235, each limb armour's at +0x53 and each part's at +0x17),
// the inventory slots of the player's equipment, read as zero. The trailing
// ZUD index (0x460, 4 bytes) reads as the template's slot: it picks the
// zone's ZUD entry, which the row's archetype names. Bits 0-1 of 0x02C, below
// the AI settings' columns, read as zero, as do the class and affinity arrays'
// tail bytes no code reads: each limb's +0x0F and each part's +0x26, +0x27
// and +0x2F.
// A limb whose columns are all zero and a part whose bytes are all zero have
// no row, and a missing row reads as such, so a template rebuilds byte for
// byte.
// The enemy's and its weapon's names (0x004 and 0x128) are text in the
// game's glyph set (ZoneNameText), not bytes.
// A template names its enemy kind (0x000, the actor's sub_type) by id in
// catalogs/enemies/enemy-kinds.csv, whose legacy_id is the number the game
// stores.
namespace VS::Content {

inline constexpr std::string_view kZndTableConverterName = "znd-tables";
inline constexpr std::uint32_t kZndTableConverterVersion = 21;

enum class ZoneTable : std::uint8_t {
  kZones,     // catalogs/world/zones: music and room slot count
  kRooms,     // catalogs/world/zone-rooms: each used room slot
  kTextures,  // catalogs/world/zone-textures: the texture table's images
  kEnemies,   // zone-enemies: one row per template (import only)
  kLimbs,     // zone-enemy-limbs (import only)
  kParts,     // zone-enemy-parts (import only)
  kKinds,     // catalogs/enemies/enemy-kinds: the kinds templates name
};
inline constexpr std::size_t kZoneTableCount = 7;
inline constexpr std::array kZoneTables{
    ZoneTable::kZones,   ZoneTable::kRooms, ZoneTable::kTextures,
    ZoneTable::kEnemies, ZoneTable::kLimbs, ZoneTable::kParts,
    ZoneTable::kKinds,
};
// The tables the converter writes under the data root.
inline constexpr std::array kPublishedZoneTables{
    ZoneTable::kZones,
    ZoneTable::kRooms,
    ZoneTable::kTextures,
    ZoneTable::kKinds,
};
[[nodiscard]] constexpr bool IsPublishedZoneTable(ZoneTable table) {
  return table != ZoneTable::kEnemies && table != ZoneTable::kLimbs &&
         table != ZoneTable::kParts;
}

[[nodiscard]] const TableSpec& ZoneTableSpec(ZoneTable table);
// "<directory>/<table>.csv" and "<directory>/<table>.schema.json" under the
// data root.
[[nodiscard]] std::string ZoneTablePath(ZoneTable table);
[[nodiscard]] std::string ZoneTableSchemaPath(ZoneTable table);

// <kind>.<directories>.<stem> in lowercase, e.g. MAP/ZONE009.ZND with kind
// "zone" is zone.map.zone009; nothing for a path without a directory and a
// stem made of id characters.
[[nodiscard]] std::expected<std::string, std::string> DiscFileId(
    std::string_view kind, std::string_view disc_path);
// The disc path DiscFileId gives `id` for, with `extension` (".MPD").
[[nodiscard]] std::expected<std::string, std::string> DiscPathOfFileId(
    std::string_view kind, std::string_view id, std::string_view extension);

inline constexpr std::string_view kZoneIdKind = "zone";
inline constexpr std::string_view kRoomIdKind = "room";
inline constexpr std::string_view kArchetypeIdKind = "archetype";
inline constexpr std::string_view kRoomExtension = ".MPD";

struct ZoneEnemyRecord {
  std::string id;         // enemy.map.zone009.00
  std::string archetype;  // the ZUD it loads, archetype.mandel
  ZndTemplate data{};

  bool operator==(const ZoneEnemyRecord&) const = default;
};

// Zone ids are semantic (#199): zone.wine-cellar, named by the area most of
// the zone's named rooms belong to, or the primary scene role. Incomplete
// imports may stay untitled. A zone with no room is zone.unused-NNN. The
// number the game names a zone by stays a column (legacy_zone): scripts,
// doors, field locations and saves use it, and MAP/ZONE<NNN>.ZND is its file.
inline constexpr std::uint32_t kMaxLegacyZone = 255;

// MAP/ZONE009.ZND for zone 9.
[[nodiscard]] std::string ZoneFilePath(std::uint32_t legacy_zone);
// 9 for MAP/ZONE009.ZND; nothing for another path.
[[nodiscard]] std::optional<std::uint32_t> ZoneFileNumber(
    std::string_view disc_path);
// zone.map.zone009: the id its disc file gave zone 9 before zone ids were
// semantic, kept as the manifest's compatibility alias.
[[nodiscard]] std::string LegacyZoneId(std::uint32_t legacy_zone);

struct ZoneRecord {
  std::string id;                 // zone.wine-cellar
  std::uint32_t legacy_zone = 0;  // 9: the zone of MAP/ZONE009.ZND
  bool dummy = false;             // no room of the game is in it
  // The number event scripts and encounters compare; the zone plays `music`.
  std::int32_t music_id = 0;
  // The music sequence and the wave bank it plays with, as audio catalog
  // asset ids (asset.music.music016.dat, asset.sound.wave0069.dat); both
  // empty for a zone without music.
  std::string music;
  std::string wave_bank;
  // Each room slot's room id; empty for an empty slot.
  std::vector<std::string> rooms;
  // The texture table's images in table order; nothing when the zone has
  // no texture table.
  std::vector<std::string> textures;
  std::vector<ZoneEnemyRecord> enemies;  // in template order

  bool operator==(const ZoneRecord&) const = default;
};

// The template's import id, from its zone file: enemy.map.zone009.03 is
// template 3 of MAP/ZONE009.ZND.
[[nodiscard]] std::string ZoneEnemyId(std::uint32_t legacy_zone,
                                      std::size_t slot);

// A template's name slot: game text ending in E7, then zero padding, or all
// zeros for no name.
// decomp: vs_CharInitData (src/BATTLE/BATTLE.PRG/charInit.h:24-51)
inline constexpr std::size_t kZoneNameBytes = 24;
using ZoneNameBytes = std::array<std::byte, kZoneNameBytes>;

// The authoring text of a name slot: empty for all zeros, otherwise its game
// text markup (GameTextCodec.hpp) with each word gap ({spacing:6}) between
// two words written as a space; a gap before the first word or after the
// last stays {spacing:6}. Refuses a slot that is not kZoneNameBytes long and
// one its text does not rebuild byte for byte: bytes after the E7 that are
// not zero, an E7 with no text, or the 0x8F space glyph, which names leave
// for word gaps.
[[nodiscard]] std::expected<std::string, std::string> ZoneNameText(
    std::span<const std::byte> source, std::string_view id);
// `text` encoded as game text ending in E7, with each space as a word gap
// ({spacing:6}); empty text has no bytes.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeZoneNameText(std::string_view text, std::string_view id);
// The fixed name slot encoding: zero padding after E7, refusing text that
// does not fit in kZoneNameBytes.
[[nodiscard]] std::expected<ZoneNameBytes, std::string> EncodeZoneName(
    std::string_view text, std::string_view id);

// Each table's text by its path (ZoneTablePath), and the action catalog
// (kActionsPath) when a limb names an action.
using ZoneTableReader = std::function<std::expected<std::string, std::string>(
    std::string_view path)>;

using ZoneTableText = std::array<std::string, kZoneTableCount>;

struct ZoneEnemyFields {
  TableRow enemy;
  std::vector<TableRow> limbs;
  std::vector<TableRow> parts;
  // Import provenance and preset decoding, not authored gameplay selectors.
  std::uint16_t source_kind = 0;
  std::uint32_t source_ai_settings = 0;
};

// Import-only field decoding through the original table layouts, without
// serializing CSV. Rows use the enemies/limbs/parts specs, retaining every
// limb and equipment slot, including zeros. Refuses unpreserved source
// bytes, invalid fields and unresolved actions. Results follow zone ID,
// then slot. Archetype resources are validated by the destination graph.
[[nodiscard]] std::expected<std::vector<ZoneEnemyFields>, std::string>
DecodeZoneEnemyFields(std::span<const ZoneRecord> zones,
                      const ZoneTableReader& read);

// The tables' text for `zones`, in kZoneTables order. Zones are written by
// id, their rooms, textures and enemies by position. `read` serves the action
// catalog the limbs' action ids are named from; a limb action the catalog
// does not hold is refused. Each kind the templates hold has a kinds row,
// with the id EnemyKindIds gives it after its first named template's name in
// table order.
[[nodiscard]] std::expected<ZoneTableText, std::string> FormatZoneTables(
    std::span<const ZoneRecord> zones, const ZoneTableReader& read);

// Which tables a read covers: the published ones, whose zones hold no
// enemies, or every table, as the converter's in-memory read-back does.
enum class ZoneTableScope : std::uint8_t { kPublished, kTemplates };

// The zones the tables in `scope` hold, by id. Each table must pass its
// schema; rows must name zones and enemies the tables hold, kinds the kinds
// table holds and actions the action catalog holds; no two kinds may share a
// number; a zone's rooms must lie within its room slots; and its textures and
// enemies must be numbered from 0 with no gap.
[[nodiscard]] std::expected<std::vector<ZoneRecord>, std::string>
ReadZoneTables(const ZoneTableReader& read, ZoneTableScope scope);

// The slug ids named after an enemy name use: ActionSlug's with each Latin-1
// letter as its base letter. The unnamed original kind zero is the
// player-body placeholder; other unknown kinds retain the untitled fallback.
[[nodiscard]] std::string EnemyNameSlug(std::string_view name,
                                        std::int64_t kind = -1);

// Each kind's id, given each kind's name by number (text, empty for none):
// enemy-kind.<EnemyNameSlug>, or enemy-kind.<slug>-<number> when another
// kind's name makes the same slug, the slug is untitled or it ends in a
// number, so no two ids are equal.
[[nodiscard]] std::map<std::int64_t, std::string> EnemyKindIds(
    const std::map<std::int64_t, std::string>& names);

// Whether the enemy, limb and part columns and the reserved bytes cover every
// bit of a template exactly once, and every flags column names each bit it
// holds; the error names the first byte or column at fault.
[[nodiscard]] std::expected<void, std::string> CheckZoneTemplateCoverage();

// Whether `data`, the template in `slot`, holds in its reserved bytes what
// the tables rebuild them as, so its rows load as its bytes; the error names
// the first byte at fault and its value.
[[nodiscard]] std::expected<void, std::string> CheckZoneReservedBytes(
    const ZndTemplate& data, std::size_t slot);

struct ZoneColumnMigration {
  std::string text;
  // The enemy-kinds table the rewritten sub_type cells name; empty unless
  // the enemies table held them.
  std::string kinds;
  std::size_t split_columns = 0;
  std::size_t retired_columns = 0;
  std::size_t named_values = 0;
  std::size_t resigned_values = 0;
  std::size_t decoded_texts = 0;
};

// Rewrites older authoring forms the current schema no longer reads, so it
// loads; the text is unchanged when none remain. Splits the former columns
// that packed several bit fields (the parts table's shape_bits and version 9's
// signed ai_settings) into the columns that replaced them, refusing a value
// they cannot hold and a table with both forms. Drops version 4's raw_<offset>
// columns for reserved bytes and version 5's action_N_index columns, refusing a
// cell that differs from the value the tables now give its byte. Names a flags
// cell written as a number (version 3's status_immunities, version 16's
// movement_class and gait_class), refusing a number its bytes cannot hold,
// and an action cell written as a number (version 5's
// action_N_id) by the id `read` serves for it in the action catalog, refusing
// one the catalog does not hold; 0 becomes an empty cell. Rewrites a limb's
// agility_defense_bonus of 128-255, which version 7 wrote unsigned, as the
// same byte's signed value (251 is -5). Rewrites a name written as its 24
// bytes in lowercase hexadecimal (version 11's name and weapon_name) as its
// text (ZoneNameText), refusing bytes the text cannot rebuild; no text that
// fits a slot is 48 hexadecimal digits long. Names each kind written as its
// number (version 12's sub_type) by the id EnemyKindIds gives it after its
// first named template in table order, and returns the enemy-kinds table of
// those ids in `kinds`, refusing a table with both sub_type and kind. Column
// renames are left to NormalizeTableText.
[[nodiscard]] std::expected<ZoneColumnMigration, std::string>
MigrateZoneColumns(ZoneTable table, const std::string& text,
                   std::string_view file, const ZoneTableReader& read = {});

}  // namespace VS::Content
