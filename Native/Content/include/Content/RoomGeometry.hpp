#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/TimFile.hpp"
#include "Content/ZndFile.hpp"

// Typed room records: geometry groups, polygons and their zone texture bindings
// (MPD room section 0, ASSET_PIPELINE.md section 6.3, #198).
//
// A room's geometry is a list of groups, each a node the game moves, hides
// and turns as a whole, with its triangles and quads in record order (draw
// order between equal depths, and the order texture effects name polygons by,
// RoomPolygonRef). Citations name the native readers: RD is
// Engine/src/Render/RoomDraw.cpp, RE Game/src/Field/RoomEffects.cpp, RR
// Game/src/Field/RoomRendering.cpp, CAM Game/src/Field/Camera.cpp and PS
// Engine/src/Render/PageSpace.cpp. The game draws these records directly
// (DrawRoomGroup RD) and keeps what it changes per group in
// Render::RoomGroupState.
//
// The authored form is a glTF 2.0 model, geometry.gltf with its buffer
// geometry.bin, written like the character models (ShpModelFiles.hpp): raw
// PlayStation units under a root node turned 180 degrees about X; one node
// per group, translated by its origin, holding the group's values in
// extras.vs; one mesh per group with one primitive per material; one glTF
// vertex per polygon corner (POSITION the exact integer corner, TEXCOORD_0
// image-relative, COLOR_0 the raw colour bytes as normalized u8 with alpha
// 255, so 128 is the game's 1.0); each primitive's extras.vs.polygons lists
// its polygons in triangle order as [kind, index]. Each material's
// extras.vs names the zone page image and palette slice the polygons sample
// and the blend; KHR_materials_unlit, NEAREST samplers, alphaMode BLEND for
// semi-transparent polygons and doubleSided for polygons the game does not
// cull. The payload asset.extras.vs is {schema, schema_version}.
namespace VS::Content {

inline constexpr std::string_view kRoomGeometryStem = "geometry";
inline constexpr std::string_view kRoomGeometryGltf = "geometry.gltf";
inline constexpr std::string_view kRoomGeometryBuffer = "geometry.bin";
inline constexpr std::string_view kRoomGeometryGltfSchema =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "vs.room-geometry-gltf";
inline constexpr std::uint32_t kRoomGeometryGltfSchemaVersion = 2;

inline constexpr std::size_t kRoomTriangleCornerCount = 3;
inline constexpr std::size_t kRoomQuadCornerCount = 4;
// The groups an MPD geometry section holds at most (EncodeRoomGeometry).
inline constexpr std::size_t kRoomGeometryGroupLimit = 4096;

// The palette rows the room uploads to VRAM, 224 to 226 (UploadRoomPalettes
// RR); row 227 is the gimmick palette, which never reaches VRAM.
inline constexpr std::uint32_t kRoomPaletteFirstRow = 224;
inline constexpr std::uint32_t kRoomPaletteRows = 3;
// Room palettes start at VRAM column 768 (CopyPaletteRows RoomLoading.cpp).
inline constexpr std::uint32_t kRoomPaletteFirstColumn = 768;
// A 4-bit texture's palette: 16 colours.
inline constexpr std::uint32_t kRoomPaletteColors = 16;

inline constexpr std::size_t kRoomVectorAxes = 3;
// A position or angle triple in x, y, z order.
using RoomVector = std::array<std::int32_t, kRoomVectorAxes>;

struct RoomUv {
  std::uint8_t u = 0;  // texels from the texture page's left edge
  std::uint8_t v = 0;  // texels from its top edge
  bool operator==(const RoomUv&) const = default;
};

// A corner's Gouraud colour: texel x colour >> 7, so 128 draws the texel
// unchanged and 255 almost doubles it (Plot PS:467-525).
struct RoomColor {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  bool operator==(const RoomColor&) const = default;
};

// How a semi-transparent polygon blends its texels whose STP bit is set
// (texture page word bits 5-6, PS:500-519).
enum class RoomBlend : std::uint8_t { kAverage, kAdd, kSubtract, kAddQuarter };

// One triangle or quad (one polygon record). A triangle uses the first
// three corners, UVs and colours; its fourth ones stay zero.
struct RoomPolygon {
  // Corner positions relative to the group origin, raw units.
  std::array<RoomVector, kRoomQuadCornerCount> corners{};
  std::array<RoomUv, kRoomQuadCornerCount> uvs{};
  std::array<RoomColor, kRoomQuadCornerCount> colors{};
  // Command bit 0: never backface-culled (RoomPolygonEmitter::Queue RD).
  bool double_sided = false;
  // Command bit 1: blended by the texture page's blend (RoomPolygonEmitter
  // RD).
  bool semi_transparent = false;
  // The GPU texture page word in zone TIM coordinates (DrawPolygon.hpp
  // :12-21): page column in bits 0-3 (x = 64 x column), the blend in bits 5-6;
  // 4-bit texels at y 0 (bits 4 and 7-15 are zero). The loader relocates it
  // by +11, kRoomTexturePageOffset (SetCurrentRoomDefinition,
  // Game/src/Field/LoadedRoom.cpp).
  std::uint16_t texture_page = 0;
  // The GPU palette word: VRAM column / 16 in bits 0-5, row in bits 6-14
  // (Texel PS:446-465); rows 224-226.
  std::uint16_t clut = 0;
  bool operator==(const RoomPolygon&) const = default;
};

// Group flags, bits 8-15 of the record's first halfword (IsGroupSkipped RD).
struct RoomGroupFlags {
  bool hidden = false;  // 0x100: not drawn (IsGroupSkipped RD, Show/Hide RE)
  // 0x400: turned to face the camera, a billboard (CameraFacingRotation RD).
  bool camera_facing = false;
  // 0x800: corner deltas are whole units; otherwise eighths
  // (RoomCoordinateShift, Render/RoomDraw.hpp).
  bool full_precision = false;
  // 0x1000: not drawn; set by view occlusion and effects
  // (ApplyCameraGeometryOcclusion RR, Disable RE).
  bool disabled = false;
  // 0x2000-0x4000: first-person subdivision levels 0-3 before the depth
  // falloff (RoomPolygonEmitter::Queue RD).
  std::uint8_t subdivision = 0;
  // 0x8000: not drawn in first-person view (IsGroupSkipped RD).
  bool third_person_only = false;
  bool operator==(const RoomGroupFlags&) const = default;
};

// A facing mask naming every camera octant: the group is always drawn.
inline constexpr std::uint8_t kRoomAllFacings = 0xFF;

// The authored form names the camera's eighths of a turn by their yaw in
// whole degrees, 0, 45, ..., 315: the yaw is the camera's angles.vy, 4096 to
// the turn (RoomViewFacingMask, CameraViewDirection RR), and a script camera
// facing f turns it to f * 45 degrees (kOrbitStepAngle CAM).
inline constexpr std::uint32_t kRoomCameraYawStep = 45;
inline constexpr std::uint32_t kRoomCameraEighths = 8;

// The yaw of camera eighth `eighth`, in degrees.
[[nodiscard]] constexpr std::uint32_t RoomCameraYaw(
    std::uint32_t eighth) noexcept {
  return eighth % kRoomCameraEighths * kRoomCameraYawStep;
}

// The camera eighth the yaw `value` names; an error naming `where` for
// anything but 0, 45, ..., 315.
[[nodiscard]] std::expected<std::uint32_t, std::string> RoomCameraEighthOf(
    const JsonDocument& value, std::string_view where);

struct RoomGeometryGroup {
  // Camera facing octants (RoomViewFacingMask RR) the group is drawn for
  // outside first-person view: skipped when the camera faces an octant not
  // in the mask (IsGroupSkipped RD). Bit (4 - e) & 7 is camera eighth e;
  // the authored form lists the eighths whose bit is clear.
  std::uint8_t facing_mask = kRoomAllFacings;
  RoomGroupFlags flags;
  // Added to every polygon's projected depth (ResolveRoomPolygonDepth RD);
  // larger sorts further back.
  std::int32_t depth_bias = 0;
  RoomVector origin{};  // translation, raw units (RoomGroupView RD)
  // Rotation, 4096 = 360 degrees, applied as Ry * Rx * Rz
  // (BuildEulerRotationMatrix, ScalarMath.cpp).
  RoomVector angles{};
  std::vector<RoomPolygon> triangles;  // record order
  std::vector<RoomPolygon> quads;      // record order
  bool operator==(const RoomGeometryGroup&) const = default;
};

// Groups in record order; a group's index is the id effect scripts, events,
// view triggers and moving platforms name it by.
struct RoomGeometry {
  std::vector<RoomGeometryGroup> groups;
  bool operator==(const RoomGeometry&) const = default;
};

// What a group's view bytes (+32..+63, which the game rebuilt every frame
// and the native game computes per draw, RoomGroupView RD) held on the disc.
enum class RoomGroupViewInit : std::uint8_t { kIdentity, kZero };

// Group bytes the game does not read: flag 0x200 (no reader) and the
// runtime view's initial value.
struct RoomGeometryGroupImport {
  bool flag_0200 = false;
  RoomGroupViewInit view = RoomGroupViewInit::kIdentity;
  bool operator==(const RoomGeometryGroupImport&) const = default;
};

struct RoomGeometryImport {
  std::vector<RoomGeometryGroupImport> groups;  // one per group
  bool operator==(const RoomGeometryImport&) const = default;
};

struct RoomGeometryDecoded {
  RoomGeometry records;
  RoomGeometryImport import;
  bool operator==(const RoomGeometryDecoded&) const = default;
};

// Texture page and palette word fields (RoomPolygon texture_page and clut).
inline constexpr std::uint32_t kRoomPageColumnMask = 0xFU;
inline constexpr std::uint32_t kRoomPageBlendShift = 5U;
inline constexpr std::uint32_t kRoomPageBlendMask = 3U;
inline constexpr std::uint32_t kRoomClutColumnMask = 0x3FU;
inline constexpr std::uint32_t kRoomClutRowShift = 6U;
inline constexpr std::uint32_t kRoomClutRowMask = 0x1FFU;

// The page column of a texture page word: the page's x is 64 x column.
[[nodiscard]] constexpr std::uint32_t RoomTexturePageColumn(
    std::uint16_t page) noexcept {
  return page & kRoomPageColumnMask;
}
[[nodiscard]] constexpr RoomBlend RoomBlendOf(std::uint16_t page) noexcept {
  return static_cast<RoomBlend>((page >> kRoomPageBlendShift) &
                                kRoomPageBlendMask);
}
// The VRAM column and row of a palette word's first colour.
[[nodiscard]] constexpr std::uint32_t RoomClutColumn(
    std::uint16_t clut) noexcept {
  return (clut & kRoomClutColumnMask) * kRoomPaletteColors;
}
[[nodiscard]] constexpr std::uint32_t RoomClutRow(std::uint16_t clut) noexcept {
  return (clut >> kRoomClutRowShift) & kRoomClutRowMask;
}

// The room's geometry section strictly decoded; a placeholder room or an
// empty section decodes to no groups. Errors name the group and polygon.
[[nodiscard]] std::expected<RoomGeometryDecoded, std::string>
DecodeRoomGeometry(const MpdFile& file);
// Geometry section bytes decoded as DecodeRoomGeometry does, without
// ValidateRoomGeometry's room texture rules: geometry the game keeps outside
// rooms, such as BATTLE.PRG's floor trigger marker, which draws from the
// marker texture at y 256.
[[nodiscard]] std::expected<RoomGeometryDecoded, std::string>
DecodeRoomGeometrySection(std::span<const std::byte> section);
// Texture page and palette words the game draws (4-bit at y 0, palette rows
// 224-226, a blend only on semi-transparent polygons), subdivision 0-3, zero
// unused triangle corners, and the halfword corners, origins, angles and depth
// biases the game draws with.
[[nodiscard]] std::expected<void, std::string> ValidateRoomGeometry(
    const RoomGeometry& geometry);
// Writes the geometry section. With the decoded import it rebuilds the
// original bytes; without, identity views and no flag 0x200. Refuses what
// ValidateRoomGeometry refuses and what the section cannot hold: more than
// kRoomGeometryGroupLimit groups and corners whose offsets from corner 0 are
// not signed bytes (in eighths unless the group is full_precision).
[[nodiscard]] std::expected<void, std::string> EncodeRoomGeometry(
    const RoomGeometry& geometry, const RoomGeometryImport* import,
    MpdFile& file);
// The section layout the geometry encodes to.
[[nodiscard]] RoomGeometryLayout RoomGeometryLayoutOf(
    const RoomGeometry& geometry);
// The polygon `polygon` names, or nullptr.
[[nodiscard]] const RoomPolygon* FindRoomPolygon(const RoomGeometry& geometry,
                                                 RoomPolygonRef polygon);

// The room document's geometry member: {"model": "geometry.gltf"}, or
// {"model": null} without groups. The model is RoomGeometryFiles.
[[nodiscard]] std::expected<JsonDocument, std::string> RoomGeometryJson(
    const RoomGeometry& geometry, const RoomReferences& references);
// {"groups": [{"flag_0200": bool, "view_init": "identity" | "zero"}]}.
[[nodiscard]] JsonDocument RoomGeometryImportJson(
    const RoomGeometryImport& import);
[[nodiscard]] std::expected<RoomGeometryImport, std::string>
RoomGeometryImportOf(const JsonDocument& json, std::string_view where);

// --- Texture binding (spec section 2): which zone texture a polygon samples.

// One TIM of the zone's texture table: its index (the image domain's legacy
// number, image.map.zoneNNN.NN) and its rectangle in TIM coordinates. Page
// TIMs lie left of column 768 and palettes from it on.
struct RoomZoneTexture {
  std::uint32_t index = 0;
  TimRect rect;
  bool operator==(const RoomZoneTexture&) const = default;
};
[[nodiscard]] std::expected<std::vector<RoomZoneTexture>, std::string>
RoomZoneTexturesOf(const ZndFile& zone);

// A 16-colour slice of a palette image: its row and first colour within the
// image.
struct RoomPaletteBinding {
  std::uint32_t image = 0;
  std::uint32_t row = 0;
  std::uint32_t first = 0;
  bool operator==(const RoomPaletteBinding&) const = default;
};

struct RoomTextureBinding {
  // The page TIM holding every texel the polygon samples; nothing when no
  // zone TIM holds them (the texture-uncovered diagnostic: MAP073's page 704
  // polygons). Those sample whatever the page holds, the texture an earlier
  // zone left there; no door, script, fall or teleport enters MAP073.
  std::optional<std::uint32_t> image;
  std::uint32_t page = 0;  // the texture page column
  RoomPaletteBinding palette;
  bool operator==(const RoomTextureBinding&) const = default;
};

// The binding of `polygon`. Every texel inside its UV bounds must lie in one
// page TIM in its page, or none; its 16 palette colours in one palette TIM.
[[nodiscard]] std::expected<RoomTextureBinding, std::string> BindRoomPolygon(
    const RoomPolygon& polygon, RoomPolygonKind kind,
    std::span<const RoomZoneTexture> textures);

struct RoomBoundPolygon {
  RoomPolygonRef polygon;
  RoomTextureBinding binding;
  bool operator==(const RoomBoundPolygon&) const = default;
};
// Every polygon's binding in record order; errors name the polygon.
[[nodiscard]] std::expected<std::vector<RoomBoundPolygon>, std::string>
BindRoomGeometry(const RoomGeometry& geometry,
                 std::span<const RoomZoneTexture> textures);
// The palette TIM holding the 16 colours palette word `clut` selects, and
// their row and first colour in it.
[[nodiscard]] std::expected<RoomPaletteBinding, std::string> RoomPaletteOf(
    std::uint16_t clut, std::span<const RoomZoneTexture> textures);
// The name of the derived preview image of page TIM `image` through palette
// word `clut`, e.g. 01-38B0.png.
[[nodiscard]] std::string RoomBoundImageName(std::uint32_t image,
                                             std::uint16_t clut);
// That preview image, for glTF viewers: page TIM `image`'s texels as a 4-bit
// indexed PNG whose 16 colours are the ones `clut` selects, the word 0x0000
// transparent. Derived from `zone`; nothing reads it back.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
RoomBoundImagePng(const ZndFile& zone, std::uint32_t image, std::uint16_t clut);

// --- The glTF model.

struct RoomGeometryGltfSpec {
  std::span<const RoomZoneTexture> textures;
  // The URI of the preview image of page TIM `image` through palette word
  // `clut`; without it the materials have no texture.
  std::function<std::string(std::uint32_t image, std::uint16_t clut)> image_uri;
};

// geometry.gltf and geometry.bin; no files without groups. Errors name
// what the model cannot hold (an invalid geometry, a polygon that binds to no
// palette).
[[nodiscard]] std::expected<std::vector<ImageFile>, std::string>
RoomGeometryFiles(const RoomGeometry& geometry,
                  const RoomReferences& references,
                  const RoomGeometryGltfSpec& spec);
// The geometry the member `json` (RoomGeometryJson) and its files hold.
// Errors name the file and the member at fault.
[[nodiscard]] std::expected<RoomGeometry, std::string> RoomGeometryOf(
    const JsonDocument& json, const RoomReferences& references,
    std::string_view where, const ImageFileReader& read,
    std::span<const RoomZoneTexture> textures);

}  // namespace VS::Content
