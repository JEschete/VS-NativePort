#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"

// Area maps (#201): the map terminal's room plans for one area, its scene.
// Each room has its name, a plan of vertices with filled triangles and quads,
// outline and dim edges, and markers (Ashley's spot, save points, exits to
// other areas, workshops, chests and locked doors), and names the room the
// map's NEXT command shows after it. VS.Extract areas imports SMALL/*.ARM
// (DUMMY.ARM is scene 0, SCENnnn.ARM scene nnn) into areas/<slug>.json; what
// the canonical encoding does not reproduce stays offline in
// areas/import/<slug>.json. Which rooms Ashley has visited is save state, not
// part of the map.
namespace VS::Content {
class RoomReferences;

inline constexpr ConverterVersion kAreaMapConverter{
    .name = "area-map-json",
    .version = 1,
};
inline constexpr std::string_view kAreaMapSchema = "vs.area-map";
inline constexpr std::uint32_t kAreaMapSchemaVersion = 1;
inline constexpr std::string_view kAreaMapImportSchema = "vs.area-map-import";
inline constexpr std::uint32_t kAreaMapImportSchemaVersion = 1;
inline constexpr std::string_view kAreaMapDirectory = "areas";
inline constexpr std::string_view kAreaMapSchemaPath{
    "areas/area-map.schema.json",
};
inline constexpr std::string_view kAreaMapSchemaId{
    "https://vs-nativeport/schemas/areas/area-map.schema.json",
};
inline constexpr std::string_view kAreaIdPrefix = "area.";
// The disc's area maps: SMALL/DUMMY.ARM and SMALL/SCENnnn.ARM.
inline constexpr std::string_view kAreaMapSourcePrefix = "SMALL/";
inline constexpr std::string_view kAreaMapSourceExtension = ".ARM";
// The domain that binds an area's scene number to its id, for references
// that name an area (a room's map, an exit's destination).
inline constexpr std::string_view kAreaDomain = "area";

// What a marker shows, bit i of AreaMapMarker::kinds (MapDrawing.cpp): Ashley
// in the room the player is in; a save point; an exit, with its destination
// area's name; a workshop (also a save point and a chest); a chest.
enum class AreaMapMarkerKind : std::uint8_t {
  kAshley,
  kSave,
  kExit,
  kWorkshop,
  kChest,
};
inline constexpr std::size_t kAreaMapMarkerKinds = 5;
using AreaMapKindNameTable = std::array<std::string_view, kAreaMapMarkerKinds>;
inline constexpr AreaMapKindNameTable kAreaMapMarkerKindNames{
    "ashley", "save", "exit", "workshop", "chest",
};
[[nodiscard]] constexpr std::uint8_t AreaMapKindBit(AreaMapMarkerKind kind) {
  return static_cast<std::uint8_t>(1U << static_cast<unsigned>(kind));
}
inline constexpr unsigned kAreaMapKnownKinds = (1U << kAreaMapMarkerKinds) - 1;

// A plan vertex in the map's model units, which the map view rotates and
// projects.
struct AreaMapVertex {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  friend bool operator==(const AreaMapVertex&, const AreaMapVertex&) = default;
};

// Vertex indices; a quad's corners go around it in order.
inline constexpr std::size_t kAreaMapTriangleCorners = 3;
inline constexpr std::size_t kAreaMapQuadCorners = 4;
using AreaMapTriangle = std::array<std::uint32_t, kAreaMapTriangleCorners>;
using AreaMapQuad = std::array<std::uint32_t, kAreaMapQuadCorners>;
using AreaMapEdge = std::array<std::uint32_t, 2>;

struct AreaMapMarker {
  std::uint32_t vertex = 0;  // index into the room's vertices
  std::uint8_t kinds = 0;    // AreaMapKindBit set
  // An exit's destination area; none for another marker and for an exit to
  // nowhere.
  std::optional<std::string> leads_to;
  // The door state whose lock icon replaces the marker while the door is
  // locked (0x41 on: sigil doors); 0 for none.
  std::uint8_t door_state = 0;
  friend bool operator==(const AreaMapMarker&, const AreaMapMarker&) = default;
};

struct AreaMapRoom {
  std::uint32_t zone = 0;
  std::uint32_t slot = 0;  // the room's slot in its zone's room table
  // Game text markup; none for a room without a name.
  std::optional<std::string> name;
  std::vector<AreaMapVertex> vertices;
  std::vector<AreaMapTriangle> triangles;
  std::vector<AreaMapQuad> quads;
  std::vector<AreaMapEdge> outlines;
  std::vector<AreaMapEdge> dim_edges;
  std::vector<AreaMapMarker> markers;
  // The room NEXT shows after this one (its index in the area's rooms); BACK
  // shows the room whose next this is. None in an area without names.
  std::optional<std::uint32_t> next;
  friend bool operator==(const AreaMapRoom&, const AreaMapRoom&) = default;
};

struct AreaMap {
  std::string id;  // area.<slug>
  std::optional<JsonSource> origin;
  // The area's number: the map terminal's area list and its save state.
  std::uint32_t scene = 0;
  // The area's display name (Wine Cellar); empty for an unnamed area.
  std::string name;
  // Content the game never shows (the unused and dummy maps).
  bool placeholder = false;
  std::vector<AreaMapRoom> rooms;
  friend bool operator==(const AreaMap&, const AreaMap&) = default;
};

// Nothing when the map terminal can show `area`; otherwise the first
// problem. Refuses no rooms, a repeated zone and slot, a vertex index outside
// the room, an unknown marker kind, a destination on a marker that is not an
// exit, an invalid id, names in an area without NEXT order, and a NEXT order
// that is partial or names a room twice.
[[nodiscard]] std::expected<void, std::string> ValidateAreaMap(
    const AreaMap& area, std::string_view where);

// --- The disc format (SMALL/*.ARM), for conversion and offline checks.

// One decoded file: the map without its id, name and origin, and what its
// canonical encoding does not reproduce. Exit destinations are the ids
// `references` binds to their scenes in kAreaDomain.
struct DecodedAreaMap {
  AreaMap area;
  EventScriptImport import;
};
[[nodiscard]] std::expected<DecodedAreaMap, std::string> DecodeAreaMapBytes(
    std::span<const std::byte> bytes, const RoomReferences& references,
    std::string_view where);
// The canonical encoding, or with `import` the original bytes. Refuses what
// the format cannot hold: more than 256 vertices in a room, coordinates
// outside 16 bits, a name over 32 bytes and an unbound destination.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeAreaMapBytes(const AreaMap& area, const RoomReferences& references,
                   const EventScriptImport* import, std::string_view where);
// The bytes the map shows for a room's name: the original's layout controls,
// then the encoded markup. Refuses markup the text codec cannot encode.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeAreaRoomName(std::string_view markup, std::string_view where);

// --- JSON

[[nodiscard]] std::string FormatAreaMapDocument(
    const AreaMap& area, const RoomReferences& references);
[[nodiscard]] std::expected<AreaMap, std::string> ParseAreaMapDocument(
    std::span<const std::byte> text, std::string_view where,
    const RoomReferences& references);
// The committed JSON Schema (Native\Content\schemas\areas\).
[[nodiscard]] std::string FormatAreaMapSchema();

[[nodiscard]] std::string FormatAreaMapImport(std::string_view id,
                                              const EventScriptImport& import);
[[nodiscard]] std::expected<EventScriptImport, std::string> ParseAreaMapImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where);

// Area `id`'s paths (areas/<slug>.json and areas/import/<slug>.json); its
// manifest output id is the area id.
[[nodiscard]] std::string AreaMapPath(std::string_view id);
[[nodiscard]] std::string AreaMapImportPath(std::string_view id);
}  // namespace VS::Content
