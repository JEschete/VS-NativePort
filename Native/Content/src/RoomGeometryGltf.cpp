// The room geometry glTF model and the geometry JSON members
// (RoomGeometry.hpp).
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Content/RoomGeometry.hpp"
#include "Content/ShpModelFiles.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
using Bytes = std::vector<std::byte>;
using Check = std::expected<void, std::string>;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kGenerator = "VS.Content room-geometry 1";
constexpr std::string_view kUnlitExtension = "KHR_materials_unlit";
constexpr std::uint32_t kArrayBufferTarget = 34962;
constexpr std::uint32_t kElementArrayBufferTarget = 34963;
constexpr std::uint32_t kNearestFilter = 9728;
constexpr std::uint32_t kRepeatWrap = 10497;
constexpr std::size_t kAxes = 3;
constexpr std::size_t kUvAxes = 2;
constexpr std::size_t kColorSlots = 4;  // COLOR_0 is RGBA
constexpr std::uint8_t kOpaqueAlpha = 0xFF;
constexpr double kByteMaximum = 255.0;
constexpr std::size_t kAlignment = 4;
constexpr unsigned kByteBits = 8;
constexpr std::uint32_t kBlendShift = 5;
constexpr std::uint32_t kClutRowShift = 6;
constexpr std::uint32_t kPageColumns = 64;
constexpr std::int32_t kPageWidth = 64;
constexpr std::int32_t kTexelsPerWord = 4;
constexpr std::uint32_t kTexelsPerColumn = 4;
// A texture page is 256 texels square.
constexpr std::uint32_t kPageTexels = 256;
constexpr std::uint32_t kMaxPageColumn = 15;
constexpr std::uint64_t kSubdivisionMax = 3;
// RoomViewFacingMask RR sets bit ((0x900 - yaw) & 0xFFF) >> 9: camera eighth
// e is facing mask bit (4 - e) & 7.
constexpr std::uint32_t kYawZeroFacingBit = 4;
constexpr std::uint64_t kMaxElements = std::uint64_t{1} << 24;
// The rotation a group's angles give, 4096 units to a turn.
constexpr double kAngleUnits = 4096.0;
constexpr double kRotationTolerance = 1e-6;
constexpr std::size_t kQuaternionSlots = 4;  // x, y, z, w
using Quaternion = std::array<double, kQuaternionSlots>;
constexpr Quaternion kRootRotation{1.0, 0.0, 0.0, 0.0};
constexpr std::size_t kTriangleIndices = 3;
constexpr std::size_t kQuadIndices = 6;
constexpr std::array<std::string_view, 5> kBlendNames{
    "average", "add", "subtract", "add_quarter", "opaque",
};
constexpr std::size_t kOpaqueBlend = 4;

std::string_view KindName(RoomPolygonKind kind) {
  return kind == RoomPolygonKind::kQuad ? "quad" : "triangle";
}

std::size_t CornerCount(RoomPolygonKind kind) {
  return kind == RoomPolygonKind::kQuad ? kRoomQuadCornerCount
                                        : kRoomTriangleCornerCount;
}

// Which texels a material's TEXCOORD_0 spans: the bound image, or the whole
// texture page without one.
struct UvFrame {
  std::int32_t u_offset = 0;  // texels from the page's left edge
  std::int32_t v_offset = 0;
  std::uint32_t width = kPageTexels;
  std::uint32_t height = kPageTexels;
};

const RoomZoneTexture* TextureAt(std::span<const RoomZoneTexture> textures,
                                 std::int64_t index) {
  const auto found =
      std::ranges::find_if(textures, [index](const RoomZoneTexture& texture) {
        return texture.index == index;
      });
  return found == textures.end() ? nullptr : &*found;
}

UvFrame FrameOf(const TimRect& rect) {
  return UvFrame{
      .u_offset = rect.x % kPageWidth * kTexelsPerWord,
      .v_offset = rect.y,
      .width = rect.width * kTexelsPerColumn,
      .height = rect.height,
  };
}

// --- Writing.

struct MaterialKey {
  bool bound = false;
  std::uint32_t image = 0;
  std::uint32_t page = 0;
  std::uint32_t palette = 0;
  std::uint32_t row = 0;
  std::uint32_t first = 0;
  bool semi = false;
  std::uint32_t blend = 0;
  bool double_sided = false;
  std::uint16_t clut = 0;
  auto operator<=>(const MaterialKey&) const = default;
};

MaterialKey KeyOf(const RoomPolygon& polygon,
                  const RoomTextureBinding& binding) {
  return MaterialKey{
      .bound = binding.image.has_value(),
      .image = binding.image.value_or(0),
      .page = binding.page,
      .palette = binding.palette.image,
      .row = binding.palette.row,
      .first = binding.palette.first,
      .semi = polygon.semi_transparent,
      .blend =
          polygon.semi_transparent
              ? static_cast<std::uint32_t>(RoomBlendOf(polygon.texture_page))
              : static_cast<std::uint32_t>(kOpaqueBlend),
      .double_sided = polygon.double_sided,
      .clut = polygon.clut,
  };
}

struct Plan {
  std::vector<MaterialKey> materials;  // sorted
  // Per group, each polygon's material: triangles, then quads.
  std::vector<std::vector<std::size_t>> polygon_materials;
};

Result<Plan> PlanOf(const RoomGeometry& geometry,
                    std::span<const RoomZoneTexture> textures) {
  auto bound = BindRoomGeometry(geometry, textures);
  if (!bound) return std::unexpected(bound.error());
  Plan plan;
  std::vector<MaterialKey> keys;
  keys.reserve(bound->size());
  for (const RoomBoundPolygon& entry : *bound) {
    keys.push_back(
        KeyOf(*FindRoomPolygon(geometry, entry.polygon), entry.binding));
  }
  plan.materials = keys;
  std::ranges::sort(plan.materials);
  const auto [first, last] = std::ranges::unique(plan.materials);
  plan.materials.erase(first, last);
  plan.polygon_materials.resize(geometry.groups.size());
  for (std::size_t index = 0; index < keys.size(); ++index) {
    const auto found = std::ranges::lower_bound(plan.materials, keys[index]);
    plan.polygon_materials.at((*bound)[index].polygon.group)
        .push_back(static_cast<std::size_t>(found - plan.materials.begin()));
  }
  return plan;
}

void PutFloat(Bytes& out, float value) {
  const auto bits = std::bit_cast<std::uint32_t>(value);
  for (std::size_t index = 0; index < sizeof(bits); ++index) {
    out.push_back(static_cast<std::byte>(bits >> (index * kByteBits)));
  }
}

class BufferWriter {
 public:
  // A view of `bytes` and an accessor of it; returns the accessor's index.
  std::size_t Add(const Bytes& bytes, std::uint32_t target, Json accessor) {
    while (buffer_.size() % kAlignment != 0) buffer_.push_back(std::byte{});
    Json view{{"buffer", 0},
              {"byteOffset", buffer_.size()},
              {"byteLength", bytes.size()},
              {"target", target}};
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
    accessor["bufferView"] = views_.size();
    views_.push_back(std::move(view));
    accessors_.push_back(std::move(accessor));
    return accessors_.size() - 1;
  }
  Bytes& Buffer() { return buffer_; }
  Json& Views() { return views_; }
  Json& Accessors() { return accessors_; }

 private:
  Bytes buffer_;
  Json views_ = Json::array();
  Json accessors_ = Json::array();
};

struct PrimitiveData {
  Bytes positions;
  Bytes uvs;
  Bytes colors;
  std::vector<std::uint32_t> indices;
  Json polygons = Json::array();
  std::array<float, kAxes> low{};
  std::array<float, kAxes> high{};
  std::uint32_t vertices = 0;
};

// ValidateRoomGeometry keeps corners to halfwords, which floats hold exactly.
void AddCorner(const RoomPolygon& polygon, std::size_t corner,
               const UvFrame& frame, PrimitiveData& out) {
  const RoomVector& position = polygon.corners.at(corner);
  for (std::size_t axis = 0; axis < kAxes; ++axis) {
    const auto element = static_cast<float>(position.at(axis));
    out.low.at(axis) =
        out.vertices == 0 ? element : std::min(out.low.at(axis), element);
    out.high.at(axis) =
        out.vertices == 0 ? element : std::max(out.high.at(axis), element);
    PutFloat(out.positions, element);
  }
  const RoomUv uv = polygon.uvs.at(corner);
  PutFloat(out.uvs, static_cast<float>((uv.u - frame.u_offset) /
                                       static_cast<double>(frame.width)));
  PutFloat(out.uvs, static_cast<float>((uv.v - frame.v_offset) /
                                       static_cast<double>(frame.height)));
  const RoomColor color = polygon.colors.at(corner);
  for (const std::uint8_t channel : {color.r, color.g, color.b, kOpaqueAlpha}) {
    out.colors.push_back(std::byte{channel});
  }
  ++out.vertices;
}

void AddPolygon(const RoomPolygon& polygon, RoomPolygonKind kind,
                std::size_t index, const UvFrame& frame, PrimitiveData& out) {
  const std::uint32_t first = out.vertices;
  for (std::size_t corner = 0; corner < CornerCount(kind); ++corner) {
    AddCorner(polygon, corner, frame, out);
  }
  const std::size_t indices =
      kind == RoomPolygonKind::kQuad ? kQuadIndices : kTriangleIndices;
  for (std::size_t slot = 0; slot < indices; ++slot) {
    out.indices.push_back(
        first + static_cast<std::uint32_t>(kShpIndexCorners.at(slot)));
  }
  out.polygons.push_back(Json::array({std::string(KindName(kind)), index}));
}

Json PrimitiveOf(PrimitiveData& data, std::size_t material,
                 BufferWriter& writer) {
  Json low = Json::array();
  Json high = Json::array();
  for (std::size_t axis = 0; axis < kAxes; ++axis) {
    low.push_back(data.low.at(axis));
    high.push_back(data.high.at(axis));
  }
  Json attributes = Json::object();
  attributes["POSITION"] = writer.Add(data.positions, kArrayBufferTarget,
                                      Json{{"componentType", kGltfFloat},
                                           {"count", data.vertices},
                                           {"type", "VEC3"},
                                           {"min", low},
                                           {"max", high}});
  attributes["TEXCOORD_0"] = writer.Add(data.uvs, kArrayBufferTarget,
                                        Json{{"componentType", kGltfFloat},
                                             {"count", data.vertices},
                                             {"type", "VEC2"}});
  attributes["COLOR_0"] = writer.Add(data.colors, kArrayBufferTarget,
                                     Json{{"componentType", kGltfUnsignedByte},
                                          {"normalized", true},
                                          {"count", data.vertices},
                                          {"type", "VEC4"}});
  const bool wide = data.vertices > std::numeric_limits<std::uint16_t>::max();
  Bytes indices;
  for (const std::uint32_t index : data.indices) {
    const std::size_t width =
        wide ? sizeof(std::uint32_t) : sizeof(std::uint16_t);
    for (std::size_t at = 0; at < width; ++at) {
      indices.push_back(static_cast<std::byte>(index >> (at * kByteBits)));
    }
  }
  const std::size_t accessor = writer.Add(
      indices, kElementArrayBufferTarget,
      Json{{"componentType", wide ? kGltfUnsignedInt : kGltfUnsignedShort},
           {"count", data.indices.size()},
           {"type", "SCALAR"}});
  return Json{
      {"attributes", std::move(attributes)},
      {"indices", accessor},
      {"material", material},
      {"mode", kGltfTriangles},
      {"extras",
       Json{{std::string(kShpExtrasKey),
             Json{{std::string(kShpPolygonsKey), std::move(data.polygons)}}}}}};
}

struct WriteContext {
  const Plan* plan = nullptr;
  std::vector<UvFrame> frames;  // per material
  BufferWriter writer;
};

Json MeshOf(const RoomGeometryGroup& group, std::uint32_t number,
            WriteContext& context) {
  const std::vector<std::size_t>& materials =
      context.plan->polygon_materials.at(number);
  std::vector<std::size_t> used = materials;
  std::ranges::sort(used);
  const auto [first, last] = std::ranges::unique(used);
  used.erase(first, last);
  Json primitives = Json::array();
  for (const std::size_t material : used) {
    PrimitiveData data;
    const UvFrame& frame = context.frames.at(material);
    for (std::size_t slot = 0; slot < materials.size(); ++slot) {
      if (materials[slot] != material) continue;
      const bool quad = slot >= group.triangles.size();
      const std::size_t index = quad ? slot - group.triangles.size() : slot;
      const RoomPolygon& polygon =
          quad ? group.quads[index] : group.triangles[index];
      AddPolygon(polygon,
                 quad ? RoomPolygonKind::kQuad : RoomPolygonKind::kTriangle,
                 index, frame, data);
    }
    primitives.push_back(PrimitiveOf(data, material, context.writer));
  }
  return Json{{"name", std::format("group {}", number)},
              {"primitives", std::move(primitives)}};
}

// The rotation `angles` give as a glTF quaternion [x, y, z, w]:
// Ry * Rx * Rz.
Quaternion QuaternionOf(const RoomVector& angles) {
  const auto half = [](std::int32_t angle) {
    return static_cast<double>(angle) * std::numbers::pi / kAngleUnits;
  };
  const double sx = std::sin(half(angles[0]));
  const double cx = std::cos(half(angles[0]));
  const double sy = std::sin(half(angles[1]));
  const double cy = std::cos(half(angles[1]));
  const double sz = std::sin(half(angles[2]));
  const double cz = std::cos(half(angles[2]));
  // qy * qx = (cy sx, sy cx, -sy sx, cy cx), then times qz.
  const double ax = cy * sx;
  const double ay = sy * cx;
  const double az = -sy * sx;
  const double aw = cy * cx;
  return {ax * cz + ay * sz, ay * cz - ax * sz, aw * sz + az * cz,
          aw * cz - az * sz};
}

std::uint32_t FacingBit(std::uint32_t eighth) {
  return std::uint32_t{1} << ((kYawZeroFacingBit - eighth) %
                              kRoomCameraEighths);
}

// The camera yaws whose facing mask bit is clear, ascending.
Json CulledCameraYaws(std::uint8_t facing_mask) {
  Json yaws = Json::array();
  for (std::uint32_t eighth = 0; eighth < kRoomCameraEighths; ++eighth) {
    if ((facing_mask & FacingBit(eighth)) == 0) {
      yaws.push_back(RoomCameraYaw(eighth));
    }
  }
  return yaws;
}

Json GroupExtras(const RoomGeometryGroup& group, std::uint32_t number) {
  return Json{{"group", number},
              {"culled_camera_yaws", CulledCameraYaws(group.facing_mask)},
              {"depth_bias", group.depth_bias},
              {"angles", group.angles},
              {"hidden", group.flags.hidden},
              {"camera_facing", group.flags.camera_facing},
              {"full_precision", group.flags.full_precision},
              {"disabled", group.flags.disabled},
              {"subdivision", group.flags.subdivision},
              {"third_person_only", group.flags.third_person_only}};
}

Json GroupNode(const RoomGeometryGroup& group, std::uint32_t number,
               std::optional<std::size_t> mesh) {
  Json node{{"name", std::format("group {}", number)},
            {"translation", group.origin}};
  if (group.angles != RoomVector{}) {
    node["rotation"] = QuaternionOf(group.angles);
  }
  if (mesh) node["mesh"] = *mesh;
  node["extras"] =
      Json{{std::string(kShpExtrasKey), GroupExtras(group, number)}};
  return node;
}

Result<Json> MaterialOf(const MaterialKey& key,
                        const RoomReferences& references,
                        std::optional<std::size_t> texture) {
  Json extras = Json::object();
  if (key.bound) {
    auto image = references.IdOf(kRoomImageDomain, key.image);
    if (!image) return std::unexpected(image.error());
    extras["image"] = *image;
  } else {
    extras["image"] = nullptr;
    extras["page"] = key.page;
  }
  auto palette = references.IdOf(kRoomImageDomain, key.palette);
  if (!palette) return std::unexpected(palette.error());
  extras["palette"] = *palette;
  extras["row"] = key.row;
  extras["first"] = key.first;
  extras["blend"] = kBlendNames.at(key.blend);
  Json pbr{{"metallicFactor", 0.0}, {"roughnessFactor", 1.0}};
  if (texture) pbr["baseColorTexture"] = Json{{"index", *texture}};
  return Json{
      {"pbrMetallicRoughness", std::move(pbr)},
      {"extensions", Json{{std::string(kUnlitExtension), Json::object()}}},
      {"alphaMode", key.semi ? "BLEND" : "MASK"},
      {"doubleSided", key.double_sided},
      {"extras", Json{{std::string(kShpExtrasKey), extras}}}};
}

struct ImageKey {
  std::uint32_t image = 0;
  std::uint16_t clut = 0;
  auto operator<=>(const ImageKey&) const = default;
};

Check AddMaterials(const Plan& plan, const RoomReferences& references,
                   const RoomGeometryGltfSpec& spec, Json& gltf) {
  std::vector<ImageKey> images;
  if (spec.image_uri) {
    for (const MaterialKey& key : plan.materials) {
      if (key.bound) images.push_back({.image = key.image, .clut = key.clut});
    }
    std::ranges::sort(images);
    const auto [first, last] = std::ranges::unique(images);
    images.erase(first, last);
  }
  Json materials = Json::array();
  for (const MaterialKey& key : plan.materials) {
    std::optional<std::size_t> texture;
    const ImageKey image{.image = key.image, .clut = key.clut};
    if (const auto found = std::ranges::lower_bound(images, image);
        key.bound && found != images.end() && *found == image) {
      texture = static_cast<std::size_t>(found - images.begin());
    }
    auto material = MaterialOf(key, references, texture);
    if (!material) return std::unexpected(material.error());
    materials.push_back(std::move(*material));
  }
  if (!materials.empty()) gltf["materials"] = std::move(materials);
  if (images.empty()) return {};
  Json textures = Json::array();
  Json uris = Json::array();
  for (std::size_t index = 0; index < images.size(); ++index) {
    textures.push_back(Json{{"sampler", 0}, {"source", index}});
    uris.push_back(
        Json{{"uri", spec.image_uri(images[index].image, images[index].clut)}});
  }
  gltf["textures"] = std::move(textures);
  gltf["samplers"] = Json::array({Json{{"magFilter", kNearestFilter},
                                       {"minFilter", kNearestFilter},
                                       {"wrapS", kRepeatWrap},
                                       {"wrapT", kRepeatWrap}}});
  gltf["images"] = std::move(uris);
  return {};
}

Result<std::vector<UvFrame>> FramesOf(
    const Plan& plan, std::span<const RoomZoneTexture> textures) {
  std::vector<UvFrame> frames;
  for (const MaterialKey& key : plan.materials) {
    if (!key.bound) {
      frames.push_back(UvFrame{});
      continue;
    }
    const RoomZoneTexture* texture = TextureAt(textures, key.image);
    if (texture == nullptr) {
      return std::unexpected(
          std::format("zone texture {} is missing", key.image));
    }
    frames.push_back(FrameOf(texture->rect));
  }
  return frames;
}

Json NodesAndMeshes(const RoomGeometry& geometry, WriteContext& context,
                    Json& meshes) {
  Json nodes = Json::array();
  Json children = Json::array();
  for (std::size_t index = 1; index <= geometry.groups.size(); ++index) {
    children.push_back(index);
  }
  nodes.push_back(Json{{"name", "room"},
                       {"rotation", kRootRotation},
                       {"children", std::move(children)}});
  for (std::size_t index = 0; index < geometry.groups.size(); ++index) {
    const RoomGeometryGroup& group = geometry.groups[index];
    const auto number = static_cast<std::uint32_t>(index);
    std::optional<std::size_t> mesh;
    if (!group.triangles.empty() || !group.quads.empty()) {
      mesh = meshes.size();
      meshes.push_back(MeshOf(group, number, context));
    }
    nodes.push_back(GroupNode(group, number, mesh));
  }
  return nodes;
}

Result<Json> GltfOf(const RoomGeometry& geometry,
                    const RoomReferences& references,
                    const RoomGeometryGltfSpec& spec, BufferWriter& writer) {
  auto plan = PlanOf(geometry, spec.textures);
  if (!plan) return std::unexpected(plan.error());
  auto frames = FramesOf(*plan, spec.textures);
  if (!frames) return std::unexpected(frames.error());
  WriteContext context{
      .plan = &*plan, .frames = std::move(*frames), .writer = {}};
  Json gltf = Json::object();
  gltf["asset"] =
      Json{{"version", "2.0"},
           {"generator", std::string(kGenerator)},
           {"extras",
            Json{{std::string(kShpExtrasKey),
                  Json{{"schema", std::string(kRoomGeometryGltfSchema)},
                       {"schema_version", kRoomGeometryGltfSchemaVersion}}}}}};
  if (!plan->materials.empty()) {
    gltf["extensionsUsed"] = Json::array({std::string(kUnlitExtension)});
  }
  gltf["scene"] = 0;
  gltf["scenes"] = Json::array({Json{{"nodes", Json::array({0})}}});
  Json meshes = Json::array();
  gltf["nodes"] = NodesAndMeshes(geometry, context, meshes);
  if (!meshes.empty()) gltf["meshes"] = std::move(meshes);
  if (auto added = AddMaterials(*plan, references, spec, gltf); !added) {
    return std::unexpected(added.error());
  }
  writer = std::move(context.writer);
  return gltf;
}
// --- Reading.

std::string Indexed(std::string_view where, std::size_t index) {
  return std::format("{}[{}]", where, index);
}

Result<const Json*> ArrayMember(const JsonMembers& members,
                                std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if (!(*value)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  return *value;
}

// An accessor's elements as numbers, component type kept.
struct Accessor {
  std::uint32_t component = 0;
  bool normalized = false;
  std::size_t width = 0;  // components per element
  std::vector<double> values;
  [[nodiscard]] std::size_t Count() const {
    return width == 0 ? 0 : values.size() / width;
  }
  [[nodiscard]] double At(std::size_t element, std::size_t component) const {
    return values.at(element * width + component);
  }
};

std::size_t ComponentBytes(std::uint32_t component) {
  switch (component) {
    case kGltfUnsignedByte:
      return sizeof(std::uint8_t);
    case kGltfUnsignedShort:
      return sizeof(std::uint16_t);
    case kGltfUnsignedInt:
    case kGltfFloat:
      return sizeof(std::uint32_t);
    default:
      return 0;
  }
}

std::size_t TypeWidth(std::string_view type) {
  if (type == "SCALAR") return 1;
  if (type == "VEC2") return kUvAxes;
  if (type == "VEC3") return kAxes;
  if (type == "VEC4") return kColorSlots;
  return 0;
}

double ComponentAt(std::span<const std::byte> bytes, std::uint32_t component) {
  std::uint32_t value = 0;
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    value |= std::to_integer<std::uint32_t>(bytes[index])
             << (index * kByteBits);
  }
  return component == kGltfFloat
             ? static_cast<double>(std::bit_cast<float>(value))
             : static_cast<double>(value);
}

struct AccessorShape {
  std::uint32_t component = 0;
  std::size_t width = 0;
  std::size_t count = 0;
  std::size_t view = 0;
  std::size_t offset = 0;
};

Result<AccessorShape> ShapeOf(const ModelGltfFile& file,
                              const JsonMembers& members,
                              std::string_view type) {
  auto component = members.Unsigned("componentType", kGltfFloat);
  auto count = members.Unsigned("count", kMaxElements);
  auto named = members.String("type");
  auto view = members.Unsigned("bufferView", file.views.size() - 1);
  for (const auto* failed : {&component, &count, &view}) {
    if (!*failed) return std::unexpected(failed->error());
  }
  if (!named) return std::unexpected(named.error());
  if (*named != type) {
    return std::unexpected(
        std::format("{} must be \"{}\"", members.Where("type"), type));
  }
  if (ComponentBytes(static_cast<std::uint32_t>(*component)) == 0) {
    return std::unexpected(std::format("{} {} is not a component type",
                                       members.Where("componentType"),
                                       *component));
  }
  std::uint64_t offset = 0;
  if (members.Find("byteOffset") != nullptr) {
    auto read = members.Unsigned("byteOffset", file.buffer.size());
    if (!read) return std::unexpected(read.error());
    offset = *read;
  }
  return AccessorShape{.component = static_cast<std::uint32_t>(*component),
                       .width = TypeWidth(type),
                       .count = static_cast<std::size_t>(*count),
                       .view = static_cast<std::size_t>(*view),
                       .offset = static_cast<std::size_t>(offset)};
}

Result<Accessor> ReadAccessor(const ModelGltfFile& file, const Json& index,
                              const std::string& where, std::string_view type) {
  const JsonMembers top(file.json, file.name);
  auto accessors = ArrayMember(top, "accessors");
  if (!accessors) return std::unexpected(accessors.error());
  if (!index.is_number_unsigned() ||
      index.get<std::uint64_t>() >= (*accessors)->size()) {
    return std::unexpected(std::format("{} must name one of the {} accessors",
                                       where, (*accessors)->size()));
  }
  const std::size_t number = index.get<std::size_t>();
  const JsonMembers members((**accessors)[number],
                            Indexed(top.Where("accessors"), number));
  if (auto only =
          members.Only({"bufferView", "byteOffset", "componentType",
                        "normalized", "count", "type", "min", "max", "name"});
      !only) {
    return std::unexpected(only.error());
  }
  if (file.views.empty()) {
    return std::unexpected(std::format("{} has no buffer views", file.name));
  }
  auto shape = ShapeOf(file, members, type);
  if (!shape) return std::unexpected(shape.error());
  const ModelGltfView& view = file.views[shape->view];
  const std::size_t size = ComponentBytes(shape->component);
  const std::size_t element = size * shape->width;
  const std::size_t stride = view.stride != 0 ? view.stride : element;
  if (shape->count != 0 &&
      shape->offset + (shape->count - 1) * stride + element > view.length) {
    return std::unexpected(
        std::format("{} runs past its buffer view", members.Where("count")));
  }
  const Json* normalized = members.Find("normalized");
  Accessor accessor{.component = shape->component,
                    .normalized = normalized != nullptr &&
                                  normalized->is_boolean() &&
                                  normalized->get<bool>(),
                    .width = shape->width,
                    .values = {}};
  accessor.values.reserve(shape->count * shape->width);
  const auto data = std::span(file.buffer).subspan(view.offset, view.length);
  for (std::size_t item = 0; item < shape->count; ++item) {
    for (std::size_t slot = 0; slot < shape->width; ++slot) {
      accessor.values.push_back(ComponentAt(
          data.subspan(shape->offset + item * stride + slot * size, size),
          shape->component));
    }
  }
  return accessor;
}

// A material as the polygons it draws need it.
struct MaterialRead {
  std::uint16_t page_word = 0;
  std::uint16_t clut = 0;
  bool semi = false;
  bool double_sided = false;
  UvFrame frame;
};

Result<const RoomZoneTexture*> ImageOf(
    const JsonMembers& members, std::string_view key,
    const RoomReferences& references, std::span<const RoomZoneTexture> textures,
    bool palette) {
  auto id = members.String(key);
  if (!id) return std::unexpected(id.error());
  auto legacy = references.LegacyOf(kRoomImageDomain, *id);
  if (!legacy) {
    return std::unexpected(
        std::format("{}: {}", members.Where(key), legacy.error()));
  }
  const RoomZoneTexture* texture = TextureAt(textures, *legacy);
  if (texture == nullptr || texture->rect.width == 0 ||
      texture->rect.height == 0 ||
      (texture->rect.x >= static_cast<std::int32_t>(kRoomPaletteFirstColumn)) !=
          palette) {
    return std::unexpected(std::format("{} \"{}\" is not a zone {} image",
                                       members.Where(key), *id,
                                       palette ? "palette" : "texture page"));
  }
  return texture;
}

Result<std::uint16_t> ClutOf(const JsonMembers& members,
                             const RoomZoneTexture& palette) {
  if (palette.rect.width < kRoomPaletteColors) {
    return std::unexpected(std::format(
        "{} is narrower than a 16-colour palette", members.Where("palette")));
  }
  auto row = members.Unsigned("row", palette.rect.height - 1U);
  if (!row) return std::unexpected(row.error());
  auto first =
      members.Unsigned("first", palette.rect.width - kRoomPaletteColors);
  if (!first) return std::unexpected(first.error());
  const auto x = static_cast<std::uint32_t>(palette.rect.x) + *first;
  if (x % kRoomPaletteColors != 0) {
    return std::unexpected(
        std::format("{} {} does not start a 16-colour palette",
                    members.Where("first"), *first));
  }
  const auto y = static_cast<std::uint32_t>(palette.rect.y) + *row;
  return static_cast<std::uint16_t>((y << kClutRowShift) |
                                    (x / kRoomPaletteColors));
}

Result<std::uint32_t> BlendOf(const JsonMembers& members, bool semi) {
  auto blend = members.String("blend");
  if (!blend) return std::unexpected(blend.error());
  const auto found = std::ranges::find(kBlendNames, *blend);
  const auto index = static_cast<std::size_t>(found - kBlendNames.begin());
  if (found == kBlendNames.end() || (index == kOpaqueBlend) == semi) {
    return std::unexpected(
        std::format("{} must be {} for alphaMode {}", members.Where("blend"),
                    semi ? "average, add, subtract or add_quarter" : "opaque",
                    semi ? "BLEND" : "MASK"));
  }
  return static_cast<std::uint32_t>(index);
}

Check ReadTextureExtras(const JsonMembers& extras,
                        const RoomReferences& references,
                        std::span<const RoomZoneTexture> textures,
                        MaterialRead& out) {
  if (auto only =
          extras.Only({"image", "page", "palette", "row", "first", "blend"});
      !only) {
    return only;
  }
  auto image = extras.Get("image");
  if (!image) return std::unexpected(image.error());
  std::uint32_t page = 0;
  if ((*image)->is_null()) {
    auto column = extras.Unsigned("page", kMaxPageColumn);
    if (!column) return std::unexpected(column.error());
    page = static_cast<std::uint32_t>(*column);
  } else {
    if (extras.Find("page") != nullptr) {
      return std::unexpected(std::format(
          "{} is only for a material without an image", extras.Where("page")));
    }
    auto texture = ImageOf(extras, "image", references, textures, false);
    if (!texture) return std::unexpected(texture.error());
    page = static_cast<std::uint32_t>((*texture)->rect.x) / kPageColumns;
    out.frame = FrameOf((*texture)->rect);
  }
  auto palette = ImageOf(extras, "palette", references, textures, true);
  if (!palette) return std::unexpected(palette.error());
  auto clut = ClutOf(extras, **palette);
  if (!clut) return std::unexpected(clut.error());
  out.clut = *clut;
  auto blend = BlendOf(extras, out.semi);
  if (!blend) return std::unexpected(blend.error());
  out.page_word = static_cast<std::uint16_t>(
      page | (out.semi ? *blend << kBlendShift : 0U));
  return {};
}

Result<JsonMembers> VsExtras(const JsonMembers& members) {
  auto extras = members.Get("extras");
  if (!extras) return std::unexpected(extras.error());
  const JsonMembers extra(**extras, members.Where("extras"));
  if (auto only = extra.Only({kShpExtrasKey}); !only) {
    return std::unexpected(only.error());
  }
  auto value = extra.Get(kShpExtrasKey);
  if (!value) return std::unexpected(value.error());
  return JsonMembers(**value, extra.Where(kShpExtrasKey));
}

Result<MaterialRead> ReadMaterial(const Json& json, const std::string& where,
                                  const RoomReferences& references,
                                  std::span<const RoomZoneTexture> textures) {
  const JsonMembers members(json, where);
  if (auto only =
          members.Only({"name", "pbrMetallicRoughness", "extensions",
                        "alphaMode", "alphaCutoff", "doubleSided", "extras"});
      !only) {
    return std::unexpected(only.error());
  }
  MaterialRead material;
  auto mode = members.String("alphaMode");
  if (!mode) return std::unexpected(mode.error());
  if (*mode != "MASK" && *mode != "BLEND") {
    return std::unexpected(std::format("{} must be \"MASK\" or \"BLEND\"",
                                       members.Where("alphaMode")));
  }
  material.semi = *mode == "BLEND";
  if (members.Find("doubleSided") != nullptr) {
    auto sided = members.Boolean("doubleSided");
    if (!sided) return std::unexpected(sided.error());
    material.double_sided = *sided;
  }
  auto extras = VsExtras(members);
  if (!extras) return std::unexpected(extras.error());
  if (auto read = ReadTextureExtras(*extras, references, textures, material);
      !read) {
    return std::unexpected(read.error());
  }
  return material;
}

Result<std::vector<MaterialRead>> ReadMaterials(
    const ModelGltfFile& file, const RoomReferences& references,
    std::span<const RoomZoneTexture> textures) {
  const JsonMembers top(file.json, file.name);
  std::vector<MaterialRead> materials;
  if (top.Find("materials") == nullptr) return materials;
  auto list = ArrayMember(top, "materials");
  if (!list) return std::unexpected(list.error());
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto material =
        ReadMaterial((**list)[index], Indexed(top.Where("materials"), index),
                     references, textures);
    if (!material) return std::unexpected(material.error());
    materials.push_back(*material);
  }
  return materials;
}
// The polygons a primitive draws, in its triangle order.
struct PolygonEntry {
  RoomPolygonKind kind = RoomPolygonKind::kTriangle;
  std::uint32_t index = 0;
};

Result<std::vector<PolygonEntry>> EntriesOf(const JsonMembers& primitive) {
  auto extras = VsExtras(primitive);
  if (!extras) return std::unexpected(extras.error());
  if (auto only = extras->Only({kShpPolygonsKey}); !only) {
    return std::unexpected(only.error());
  }
  auto list = ArrayMember(*extras, kShpPolygonsKey);
  if (!list) return std::unexpected(list.error());
  std::vector<PolygonEntry> entries;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const Json& entry = (**list)[index];
    const bool pair = entry.is_array() && entry.size() == 2 &&
                      entry[0].is_string() && entry[1].is_number_unsigned() &&
                      entry[1].get<std::uint64_t>() <= kMaxElements;
    const std::string kind = pair ? entry[0].get<std::string>() : "";
    if (kind != "triangle" && kind != "quad") {
      return std::unexpected(
          std::format("{} must be [\"triangle\" or \"quad\", index]",
                      Indexed(extras->Where(kShpPolygonsKey), index)));
    }
    entries.push_back(PolygonEntry{.kind = kind == "quad"
                                               ? RoomPolygonKind::kQuad
                                               : RoomPolygonKind::kTriangle,
                                   .index = entry[1].get<std::uint32_t>()});
  }
  return entries;
}

struct Attributes {
  Accessor positions;
  Accessor uvs;
  Accessor colors;
  Accessor indices;
};

Result<Attributes> AttributesOf(const ModelGltfFile& file,
                                const JsonMembers& primitive) {
  auto attributes = primitive.Get("attributes");
  if (!attributes) return std::unexpected(attributes.error());
  const JsonMembers members(**attributes, primitive.Where("attributes"));
  if (auto only = members.Only({"POSITION", "TEXCOORD_0", "COLOR_0"}); !only) {
    return std::unexpected(only.error());
  }
  Attributes out;
  const std::array<std::tuple<std::string_view, std::string_view, Accessor*>,
                   kColorSlots>
      reads{{{"POSITION", "VEC3", &out.positions},
             {"TEXCOORD_0", "VEC2", &out.uvs},
             {"COLOR_0", "VEC4", &out.colors},
             {"indices", "SCALAR", &out.indices}}};
  for (const auto& [key, type, accessor] : reads) {
    const JsonMembers& owner = key == "indices" ? primitive : members;
    auto index = owner.Get(key);
    if (!index) return std::unexpected(index.error());
    auto read = ReadAccessor(file, **index, owner.Where(key), type);
    if (!read) return std::unexpected(read.error());
    *accessor = std::move(*read);
  }
  const std::size_t count = out.positions.Count();
  if (out.positions.component != kGltfFloat ||
      out.uvs.component != kGltfFloat || out.uvs.Count() != count ||
      out.colors.Count() != count || out.indices.component == kGltfFloat ||
      !(out.colors.component == kGltfFloat ||
        (out.colors.component == kGltfUnsignedByte && out.colors.normalized))) {
    return std::unexpected(std::format(
        "{} must hold float POSITION and TEXCOORD_0, u8 normalized or float "
        "COLOR_0 for every vertex and integer indices",
        primitive.Where("attributes")));
  }
  return out;
}

Result<std::int32_t> WholeNumber(double value, std::string_view what) {
  if (std::floor(value) != value ||
      value < std::numeric_limits<std::int32_t>::min() ||
      value > std::numeric_limits<std::int32_t>::max()) {
    return std::unexpected(
        std::format("{} {} is not a whole number", what, value));
  }
  return static_cast<std::int32_t>(value);
}

Result<std::uint8_t> TexelOf(double value, std::uint32_t size,
                             std::int32_t offset, std::string_view axis) {
  const double texel = std::round(value * size);
  const double raw = texel + offset;
  if (texel < 0 || texel >= size || raw < 0 || raw >= kPageTexels) {
    return std::unexpected(std::format(
        "TEXCOORD_0 {} is texel {} of a {}-texel image", axis, texel, size));
  }
  return static_cast<std::uint8_t>(raw);
}

Result<std::uint8_t> ChannelOf(const Accessor& colors, std::size_t vertex,
                               std::size_t channel) {
  const double value = colors.At(vertex, channel);
  const double scaled =
      colors.component == kGltfFloat ? std::round(value * kByteMaximum) : value;
  if (scaled < 0 || scaled > kByteMaximum) {
    return std::unexpected(
        std::format("COLOR_0 channel {} is {}", channel, value));
  }
  return static_cast<std::uint8_t>(scaled);
}

Check CornerFrom(const Attributes& attributes, std::size_t vertex,
                 const UvFrame& frame, std::size_t corner,
                 RoomPolygon& polygon) {
  if (vertex >= attributes.positions.Count()) {
    return std::unexpected(std::format("index {} names no vertex", vertex));
  }
  for (std::size_t axis = 0; axis < kAxes; ++axis) {
    auto value = WholeNumber(attributes.positions.At(vertex, axis), "POSITION");
    if (!value) return std::unexpected(value.error());
    polygon.corners.at(corner).at(axis) = *value;
  }
  auto u =
      TexelOf(attributes.uvs.At(vertex, 0), frame.width, frame.u_offset, "u");
  auto v =
      TexelOf(attributes.uvs.At(vertex, 1), frame.height, frame.v_offset, "v");
  if (!u) return std::unexpected(u.error());
  if (!v) return std::unexpected(v.error());
  polygon.uvs.at(corner) = RoomUv{.u = *u, .v = *v};
  std::array<std::uint8_t, kColorSlots> channels{};
  for (std::size_t channel = 0; channel < kColorSlots; ++channel) {
    auto value = ChannelOf(attributes.colors, vertex, channel);
    if (!value) return std::unexpected(value.error());
    channels.at(channel) = *value;
  }
  if (channels.back() != kOpaqueAlpha) {
    return std::unexpected("COLOR_0 alpha must be 1");
  }
  polygon.colors.at(corner) =
      RoomColor{.r = channels[0], .g = channels[1], .b = channels[2]};
  return {};
}

// Reads the polygon whose indices start at `first`: a triangle (c0, c2, c1),
// a quad (c0, c2, c1), (c1, c2, c3).
Result<RoomPolygon> PolygonFrom(const Attributes& attributes, std::size_t first,
                                RoomPolygonKind kind,
                                const MaterialRead& material) {
  const std::size_t count =
      kind == RoomPolygonKind::kQuad ? kQuadIndices : kTriangleIndices;
  if (first + count > attributes.indices.values.size()) {
    return std::unexpected("indices end before the polygon does");
  }
  const auto index = [&](std::size_t slot) {
    return static_cast<std::size_t>(attributes.indices.values[first + slot]);
  };
  if (kind == RoomPolygonKind::kQuad &&
      (index(kTriangleIndices) != index(2) ||
       index(kTriangleIndices + 1) != index(1))) {
    return std::unexpected(
        "a quad's second triangle must be (corner 1, corner 2, corner 3)");
  }
  RoomPolygon polygon;
  for (std::size_t slot = 0; slot < count; ++slot) {
    if (auto corner = CornerFrom(attributes, index(slot), material.frame,
                                 kShpIndexCorners.at(slot), polygon);
        !corner) {
      return std::unexpected(corner.error());
    }
  }
  polygon.double_sided = material.double_sided;
  polygon.semi_transparent = material.semi;
  polygon.texture_page = material.page_word;
  polygon.clut = material.clut;
  return polygon;
}

struct GroupPolygons {
  std::vector<std::optional<RoomPolygon>> triangles;
  std::vector<std::optional<RoomPolygon>> quads;
};

Check ReadPrimitive(const ModelGltfFile& file, const JsonMembers& primitive,
                    std::span<const MaterialRead> materials,
                    GroupPolygons& out) {
  if (auto only = primitive.Only(
          {"attributes", "indices", "material", "mode", "extras"});
      !only) {
    return only;
  }
  if (primitive.Find("mode") != nullptr) {
    auto mode = primitive.Unsigned("mode", kGltfTriangles);
    if (!mode || *mode != kGltfTriangles) {
      return std::unexpected(
          std::format("{} must be 4 (triangles)", primitive.Where("mode")));
    }
  }
  auto material = primitive.Unsigned("material", materials.size() - 1);
  if (materials.empty() || !material) {
    return std::unexpected(std::format("{} must name one of the {} materials",
                                       primitive.Where("material"),
                                       materials.size()));
  }
  auto entries = EntriesOf(primitive);
  if (!entries) return std::unexpected(entries.error());
  auto attributes = AttributesOf(file, primitive);
  if (!attributes) return std::unexpected(attributes.error());
  std::size_t first = 0;
  for (const PolygonEntry& entry : *entries) {
    auto& slots =
        entry.kind == RoomPolygonKind::kQuad ? out.quads : out.triangles;
    const auto where = [&primitive, &entry] {
      return std::format("{} polygon {} {}", primitive.Where("extras"),
                         KindName(entry.kind), entry.index);
    };
    if (entry.index >= slots.size() || slots[entry.index]) {
      return std::unexpected(
          std::format("{} is listed twice or past the group's {} {}s", where(),
                      slots.size(), KindName(entry.kind)));
    }
    auto polygon =
        PolygonFrom(*attributes, first, entry.kind, materials[*material]);
    if (!polygon) {
      return std::unexpected(std::format("{}: {}", where(), polygon.error()));
    }
    slots[entry.index] = std::move(*polygon);
    first +=
        entry.kind == RoomPolygonKind::kQuad ? kQuadIndices : kTriangleIndices;
  }
  if (first != attributes->indices.values.size()) {
    return std::unexpected(std::format(
        "{} has {} indices; its polygons use {}", primitive.Where("indices"),
        attributes->indices.values.size(), first));
  }
  return {};
}
Check ReadMesh(const ModelGltfFile& file, const Json& index,
               const std::string& where,
               std::span<const MaterialRead> materials,
               RoomGeometryGroup& group) {
  const JsonMembers top(file.json, file.name);
  auto meshes = ArrayMember(top, "meshes");
  if (!meshes) return std::unexpected(meshes.error());
  if (!index.is_number_unsigned() ||
      index.get<std::uint64_t>() >= (*meshes)->size()) {
    return std::unexpected(std::format("{} must name one of the {} meshes",
                                       where, (*meshes)->size()));
  }
  const std::size_t number = index.get<std::size_t>();
  const JsonMembers mesh((**meshes)[number],
                         Indexed(top.Where("meshes"), number));
  if (auto only = mesh.Only({"name", "primitives"}); !only) {
    return only;
  }
  auto list = ArrayMember(mesh, "primitives");
  if (!list) return std::unexpected(list.error());
  std::vector<JsonMembers> primitives;
  GroupPolygons polygons;
  for (std::size_t at = 0; at < (*list)->size(); ++at) {
    primitives.emplace_back((**list)[at],
                            Indexed(mesh.Where("primitives"), at));
    auto entries = EntriesOf(primitives.back());
    if (!entries) return std::unexpected(entries.error());
    for (const PolygonEntry& entry : *entries) {
      (entry.kind == RoomPolygonKind::kQuad ? polygons.quads
                                            : polygons.triangles)
          .emplace_back();
    }
  }
  for (const JsonMembers& primitive : primitives) {
    if (auto read = ReadPrimitive(file, primitive, materials, polygons);
        !read) {
      return read;
    }
  }
  for (auto& slot : polygons.triangles) group.triangles.push_back(*slot);
  for (auto& slot : polygons.quads) group.quads.push_back(*slot);
  return {};
}

Result<RoomVector> VectorOf(const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  RoomVector vector{};
  if (!(*value)->is_array() || (*value)->size() != vector.size()) {
    return std::unexpected(
        std::format("{} must be 3 whole numbers", members.Where(key)));
  }
  for (std::size_t axis = 0; axis < vector.size(); ++axis) {
    const std::optional<std::int64_t> number = JsonWholeNumber((**value)[axis]);
    if (!number || *number < std::numeric_limits<std::int32_t>::min() ||
        *number > std::numeric_limits<std::int32_t>::max()) {
      return std::unexpected(
          std::format("{} must be 3 whole numbers", members.Where(key)));
    }
    vector.at(axis) = static_cast<std::int32_t>(*number);
  }
  return vector;
}

Check ReadGroupFlags(const JsonMembers& vs, RoomGroupFlags& flags) {
  const std::array<std::pair<std::string_view, bool*>, 5> booleans{{
      {"hidden", &flags.hidden},
      {"camera_facing", &flags.camera_facing},
      {"full_precision", &flags.full_precision},
      {"disabled", &flags.disabled},
      {"third_person_only", &flags.third_person_only},
  }};
  for (const auto& [key, out] : booleans) {
    auto value = vs.Boolean(key);
    if (!value) return std::unexpected(value.error());
    *out = *value;
  }
  auto subdivision = vs.Unsigned("subdivision", kSubdivisionMax);
  if (!subdivision) return std::unexpected(subdivision.error());
  flags.subdivision = static_cast<std::uint8_t>(*subdivision);
  return {};
}

Result<std::uint8_t> FacingMaskOf(const JsonMembers& vs) {
  constexpr std::string_view kKey = "culled_camera_yaws";
  auto value = vs.Get(kKey);
  if (!value) return std::unexpected(value.error());
  const std::string where = vs.Where(kKey);
  if (!(*value)->is_array()) {
    return std::unexpected(
        std::format("{} must be a list of camera yaws", where));
  }
  std::uint32_t mask = kRoomAllFacings;
  for (std::size_t index = 0; index < (*value)->size(); ++index) {
    const std::string item = std::format("{}[{}]", where, index);
    auto eighth = RoomCameraEighthOf((**value)[index], item);
    if (!eighth) return std::unexpected(eighth.error());
    if ((mask & FacingBit(*eighth)) == 0) {
      return std::unexpected(std::format("{} repeats camera yaw {}", item,
                                         RoomCameraYaw(*eighth)));
    }
    mask &= ~FacingBit(*eighth);
  }
  return static_cast<std::uint8_t>(mask);
}

Check ReadGroupValues(const JsonMembers& node, std::uint32_t number,
                      RoomGeometryGroup& group) {
  auto vs = VsExtras(node);
  if (!vs) return std::unexpected(vs.error());
  if (auto only =
          vs->Only({"group", "culled_camera_yaws", "depth_bias", "angles",
                    "hidden", "camera_facing", "full_precision", "disabled",
                    "subdivision", "third_person_only"});
      !only) {
    return only;
  }
  auto index = vs->Unsigned("group", std::numeric_limits<std::uint32_t>::max());
  if (!index) return std::unexpected(index.error());
  if (*index != number) {
    return std::unexpected(std::format("{} must be {}, the node's group",
                                       vs->Where("group"), number));
  }
  auto mask = FacingMaskOf(*vs);
  auto bias =
      vs->Integer("depth_bias", std::numeric_limits<std::int32_t>::min(),
                  std::numeric_limits<std::int32_t>::max());
  auto angles = VectorOf(*vs, "angles");
  if (!mask) return std::unexpected(mask.error());
  if (!bias) return std::unexpected(bias.error());
  if (!angles) return std::unexpected(angles.error());
  group.facing_mask = *mask;
  group.depth_bias = static_cast<std::int32_t>(*bias);
  group.angles = *angles;
  return ReadGroupFlags(*vs, group.flags);
}

Check CheckRotation(const JsonMembers& node, const RoomVector& angles) {
  Quaternion rotation{0.0, 0.0, 0.0, 1.0};
  if (const Json* value = node.Find("rotation"); value != nullptr) {
    if (!value->is_array() || value->size() != rotation.size() ||
        !std::ranges::all_of(
            *value, [](const Json& item) { return item.is_number(); })) {
      return std::unexpected(
          std::format("{} must be a quaternion", node.Where("rotation")));
    }
    for (std::size_t slot = 0; slot < rotation.size(); ++slot) {
      rotation.at(slot) = (*value)[slot].get<double>();
    }
  }
  const Quaternion expected = QuaternionOf(angles);
  double same = 0.0;
  double opposite = 0.0;
  for (std::size_t slot = 0; slot < rotation.size(); ++slot) {
    same = std::max(same, std::abs(rotation.at(slot) - expected.at(slot)));
    opposite =
        std::max(opposite, std::abs(rotation.at(slot) + expected.at(slot)));
  }
  if (std::min(same, opposite) > kRotationTolerance) {
    return std::unexpected(std::format(
        "{} must be the rotation extras.vs.angles give (edit the angles)",
        node.Where("rotation")));
  }
  return {};
}

Result<RoomGeometryGroup> ReadGroup(const ModelGltfFile& file, const Json& json,
                                    std::uint32_t number,
                                    std::span<const MaterialRead> materials) {
  const JsonMembers node(
      json,
      Indexed(JsonMembers(file.json, file.name).Where("nodes"), number + 1));
  if (auto only =
          node.Only({"name", "translation", "rotation", "mesh", "extras"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomGeometryGroup group;
  if (auto values = ReadGroupValues(node, number, group); !values) {
    return std::unexpected(values.error());
  }
  if (node.Find("translation") != nullptr) {
    auto origin = VectorOf(node, "translation");
    if (!origin) return std::unexpected(origin.error());
    group.origin = *origin;
  }
  if (auto rotation = CheckRotation(node, group.angles); !rotation) {
    return std::unexpected(rotation.error());
  }
  if (const Json* mesh = node.Find("mesh"); mesh != nullptr) {
    if (auto read = ReadMesh(file, *mesh, node.Where("mesh"), materials, group);
        !read) {
      return std::unexpected(read.error());
    }
  }
  return group;
}

Check CheckRoot(const JsonMembers& top, const Json& nodes) {
  if (nodes.empty()) {
    return std::unexpected(
        std::format("{} must hold the room node", top.Where("nodes")));
  }
  const JsonMembers root(nodes[0], Indexed(top.Where("nodes"), 0));
  if (auto only = root.Only({"name", "rotation", "children"}); !only) {
    return only;
  }
  Json children = Json::array();
  for (std::size_t index = 1; index < nodes.size(); ++index) {
    children.push_back(index);
  }
  const Json* rotation = root.Find("rotation");
  const Json* listed = root.Find("children");
  if (rotation == nullptr || *rotation != Json(kRootRotation) ||
      (nodes.size() > 1 && (listed == nullptr || *listed != children))) {
    return std::unexpected(std::format(
        "{} must turn the room 180 degrees about X ([1, 0, 0, 0]) and list "
        "every group node in order",
        root.Where("rotation")));
  }
  return {};
}

Result<RoomGeometry> ReadGeometry(const ModelGltfFile& file,
                                  const RoomReferences& references,
                                  std::span<const RoomZoneTexture> textures) {
  auto payload = ModelGltfPayload(file);
  if (!payload) return std::unexpected(payload.error());
  if (auto only = payload->Only({"schema", "schema_version"}); !only) {
    return std::unexpected(only.error());
  }
  if (auto schema =
          CheckJsonSchema(*payload, file.name, kRoomGeometryGltfSchema,
                          kRoomGeometryGltfSchemaVersion);
      !schema) {
    return std::unexpected(schema.error());
  }
  auto materials = ReadMaterials(file, references, textures);
  if (!materials) return std::unexpected(materials.error());
  const JsonMembers top(file.json, file.name);
  auto nodes = ArrayMember(top, "nodes");
  if (!nodes) return std::unexpected(nodes.error());
  if (auto root = CheckRoot(top, **nodes); !root) {
    return std::unexpected(root.error());
  }
  RoomGeometry geometry;
  for (std::size_t index = 1; index < (*nodes)->size(); ++index) {
    auto group = ReadGroup(file, (**nodes)[index],
                           static_cast<std::uint32_t>(index - 1), *materials);
    if (!group) return std::unexpected(group.error());
    geometry.groups.push_back(std::move(*group));
  }
  if (auto valid = ValidateRoomGeometry(geometry); !valid) {
    return std::unexpected(std::format("{}: {}", file.name, valid.error()));
  }
  return geometry;
}

constexpr std::array<std::string_view, 2> kViewInitNames{"identity", "zero"};

}  // namespace

std::expected<JsonDocument, std::string> RoomGeometryJson(
    const RoomGeometry& geometry, const RoomReferences& /*references*/) {
  JsonDocument json = JsonDocument::object();
  if (geometry.groups.empty()) {
    json["model"] = nullptr;
  } else {
    json["model"] = std::string(kRoomGeometryGltf);
  }
  return json;
}

std::expected<std::vector<ImageFile>, std::string> RoomGeometryFiles(
    const RoomGeometry& geometry, const RoomReferences& references,
    const RoomGeometryGltfSpec& spec) {
  std::vector<ImageFile> files;
  if (geometry.groups.empty()) return files;
  if (auto valid = ValidateRoomGeometry(geometry); !valid) {
    return std::unexpected(valid.error());
  }
  BufferWriter writer;
  auto gltf = GltfOf(geometry, references, spec, writer);
  if (!gltf) {
    return std::unexpected(
        std::format("{}: {}", kRoomGeometryGltf, gltf.error()));
  }
  if (!writer.Accessors().empty()) {
    (*gltf)["accessors"] = std::move(writer.Accessors());
    (*gltf)["bufferViews"] = std::move(writer.Views());
  }
  (*gltf)["buffers"] =
      Json::array({Json{{"uri", std::string(kRoomGeometryBuffer)},
                        {"byteLength", writer.Buffer().size()}}});
  const std::string text = FormatJsonText(*gltf);
  const auto text_bytes = std::as_bytes(std::span(text));
  files.push_back(
      ImageFile{.name = std::string(kRoomGeometryGltf),
                .bytes = Bytes(text_bytes.begin(), text_bytes.end())});
  files.push_back(ImageFile{.name = std::string(kRoomGeometryBuffer),
                            .bytes = std::move(writer.Buffer())});
  return files;
}

std::expected<RoomGeometry, std::string> RoomGeometryOf(
    const JsonDocument& json, const RoomReferences& references,
    std::string_view where, const ImageFileReader& read,
    std::span<const RoomZoneTexture> textures) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only({"model"}); !only) {
    return std::unexpected(only.error());
  }
  auto model = members.Get("model");
  if (!model) return std::unexpected(model.error());
  if ((*model)->is_null()) return RoomGeometry{};
  if (!(*model)->is_string() ||
      (*model)->get<std::string>() != kRoomGeometryGltf) {
    return std::unexpected(std::format("{} must be \"{}\" or null",
                                       members.Where("model"),
                                       kRoomGeometryGltf));
  }
  auto file = ReadModelGltf(kRoomGeometryStem, read);
  if (!file) return std::unexpected(file.error());
  auto geometry = ReadGeometry(*file, references, textures);
  if (!geometry) return std::unexpected(geometry.error());
  if (geometry->groups.empty()) {
    return std::unexpected(std::format(
        "{} has no groups; a room without geometry has \"model\": null",
        file->name));
  }
  return geometry;
}

JsonDocument RoomGeometryImportJson(const RoomGeometryImport& import) {
  JsonDocument groups = JsonDocument::array();
  for (const RoomGeometryGroupImport& group : import.groups) {
    groups.push_back(JsonDocument{
        {"flag_0200", group.flag_0200},
        {"view_init",
         kViewInitNames.at(static_cast<std::size_t>(group.view))}});
  }
  return JsonDocument{{"groups", std::move(groups)}};
}

std::expected<RoomGeometryImport, std::string> RoomGeometryImportOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only({"groups"}); !only) {
    return std::unexpected(only.error());
  }
  auto list = ArrayMember(members, "groups");
  if (!list) return std::unexpected(list.error());
  RoomGeometryImport import;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const JsonMembers group((**list)[index],
                            Indexed(members.Where("groups"), index));
    if (auto only = group.Only({"flag_0200", "view_init"}); !only) {
      return std::unexpected(only.error());
    }
    auto flag = group.Boolean("flag_0200");
    if (!flag) return std::unexpected(flag.error());
    auto view = group.String("view_init");
    if (!view) return std::unexpected(view.error());
    const auto found = std::ranges::find(kViewInitNames, *view);
    if (found == kViewInitNames.end()) {
      return std::unexpected(std::format("{} must be \"identity\" or \"zero\"",
                                         group.Where("view_init")));
    }
    import.groups.push_back(RoomGeometryGroupImport{
        .flag_0200 = *flag,
        .view =
            static_cast<RoomGroupViewInit>(found - kViewInitNames.begin())});
  }
  return import;
}

}  // namespace VS::Content
