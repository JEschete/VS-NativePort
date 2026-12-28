#include "Content/EffectTemplates.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <string>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/EffectStyles.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;
constexpr std::string_view kSchema = "vs.effect-templates";
constexpr std::uint32_t kVersion = 1;
using Name = std::string_view;
constexpr auto kRows = std::to_array<Name>({"inner", "middle", "outer"});
constexpr auto kColors = std::to_array<Name>({"primary", "secondary"});
constexpr auto kUvs = std::to_array<Name>({
    "top-center",
    "middle-left-quarter",
    "middle-right-quarter",
    "bottom-left",
    "bottom-center",
    "bottom-right",
});
constexpr auto kAxes = std::to_array<Name>({"x_q12", "y_q12", "z_q12"});
constexpr int kLow = std::numeric_limits<std::int16_t>::min();
constexpr int kHigh = std::numeric_limits<std::int16_t>::max();
constexpr int kMaxIntensity = std::numeric_limits<std::uint8_t>::max();

template <typename Read>
Result<void> ReadArray(const Json& list, const std::string& where,
                       std::size_t size, Read read) {
  if (!list.is_array() || list.size() != size) {
    return std::unexpected(std::format("{}: expected {} entries", where, size));
  }
  for (std::size_t i = 0; i < size; ++i) {
    auto result = read(i, list.at(i), std::format("{}[{}]", where, i));
    if (!result) return result;
  }
  return {};
}

Result<void> ReadPalette(RingPalette& palette, const Json& data,
                         const std::string& where) {
  return ReadArray(data, where, palette.size(),
                   [&](std::size_t i, const Json& row,
                       const std::string& path) -> Result<void> {
                     JsonMembers fields(row, path);
                     if (auto valid = fields.Only(kRows); !valid) {
                       return valid;
                     }
                     for (std::size_t j = 0; j < kRows.size(); ++j) {
                       auto value = fields.Unsigned(kRows[j], kMaxIntensity);
                       if (!value) return std::unexpected(value.error());
                       palette.at(i).rows.at(j) =
                           static_cast<std::uint8_t>(*value);
                     }
                     return {};
                   });
}

Result<EffectPoint> ReadPoint(const JsonMembers& fields) {
  auto x = fields.Integer(kAxes[0], kLow, kHigh);
  auto y = fields.Integer(kAxes[1], kLow, kHigh);
  auto z = fields.Integer(kAxes[2], kLow, kHigh);
  if (!x) return std::unexpected(x.error());
  if (!y) return std::unexpected(y.error());
  if (!z) return std::unexpected(z.error());
  return EffectPoint{static_cast<std::int16_t>(*x),
                     static_cast<std::int16_t>(*y),
                     static_cast<std::int16_t>(*z)};
}

Result<void> ReadProfile(EffectProfile& profile, const Json& data,
                         const std::string& where) {
  return ReadArray(
      data, where, kProfileRows,
      [&](std::size_t row, const Json& points, const std::string& band) {
        return ReadArray(points, band, kProfileColumns,
                         [&](std::size_t column, const Json& item,
                             const std::string& path) -> Result<void> {
                           JsonMembers fields(item, path);
                           if (auto valid = fields.Only(kAxes); !valid) {
                             return valid;
                           }
                           auto point = ReadPoint(fields);
                           if (!point) return std::unexpected(point.error());
                           profile.at(row * kProfileColumns + column) = *point;
                           return {};
                         });
      });
}

Result<std::uint8_t> Choice(const JsonMembers& fields, std::string_view key,
                            std::span<const std::string_view> choices) {
  auto name = fields.String(key);
  if (!name) return std::unexpected(name.error());
  const auto at = std::ranges::find(choices, *name);
  if (at == choices.end()) {
    return std::unexpected(fields.Where(key) + ": unknown " + *name);
  }
  return static_cast<std::uint8_t>(at - choices.begin());
}

Result<void> ReadFace(EffectMeshFace& face, const Json& data,
                      const std::string& where, std::size_t vertex_count) {
  return ReadArray(data, where, face.vertices.size(),
                   [&](std::size_t i, const Json& item,
                       const std::string& path) -> Result<void> {
                     JsonMembers fields(item, path);
                     if (auto valid = fields.Only({"vertex", "uv"}); !valid) {
                       return valid;
                     }
                     auto index = fields.Unsigned("vertex", vertex_count - 1);
                     if (!index) return std::unexpected(index.error());
                     auto uv = Choice(fields, "uv", kUvs);
                     if (!uv) return std::unexpected(uv.error());
                     face.vertices.at(i) = static_cast<std::uint8_t>(*index);
                     face.uvs.at(i) = *uv;
                     return {};
                   });
}

Result<void> ReadMesh(EffectMesh& mesh, const Json& data,
                      const std::string& where) {
  JsonMembers fields(data, where);
  if (auto valid = fields.Only({"vertices", "triangles"}); !valid) {
    return valid;
  }
  auto vertices = fields.Get("vertices");
  if (!vertices) return std::unexpected(vertices.error());
  auto loaded = ReadArray(
      **vertices, fields.Where("vertices"), mesh.vertices.size(),
      [&](std::size_t i, const Json& item,
          const std::string& path) -> Result<void> {
        JsonMembers vertex(item, path);
        if (auto valid =
                vertex.Only({kAxes[0], kAxes[1], kAxes[2], "color_curve"});
            !valid) {
          return valid;
        }
        auto point = ReadPoint(vertex);
        if (!point) return std::unexpected(point.error());
        auto color = Choice(vertex, "color_curve", kColors);
        if (!color) return std::unexpected(color.error());
        mesh.vertices.at(i) = {*point, *color};
        return {};
      });
  if (!loaded) return loaded;
  auto faces = fields.Find("triangles");
  if (!faces || !faces->is_array() || faces->empty()) {
    return std::unexpected(fields.Where("triangles") +
                           ": expected a nonempty triangle list");
  }
  mesh.faces.resize(faces->size());
  for (std::size_t i = 0; i < faces->size(); ++i) {
    auto result = ReadFace(mesh.faces[i], faces->at(i),
                           std::format("{}.triangles[{}]", where, i),
                           mesh.vertices.size());
    if (!result) return result;
  }
  return {};
}

template <typename Tables, typename Read>
Result<void> ReadTables(const JsonMembers& fields, std::string_view key,
                        Tables& tables, Read read) {
  const auto* entries = fields.Find(key);
  if (!entries || !entries->is_object()) {
    return std::unexpected(fields.Where(key) + ": expected definitions by ID");
  }
  for (const auto& [id, item] : entries->items()) {
    const auto path = fields.Where(key) + "." + id;
    if (!IsContentId(id)) {
      return std::unexpected(path + ": invalid template id");
    }
    auto result = read(tables[id], item, path);
    if (!result) return result;
  }
  return {};
}

Json Point(EffectPoint p) {
  return {{kAxes[0], p.x}, {kAxes[1], p.y}, {kAxes[2], p.z}};
}

Json Mesh(const EffectMesh& mesh) {
  Json vertices = Json::array();
  for (const auto& v : mesh.vertices) {
    auto vertex = Point(v.point);
    vertex["color_curve"] = kColors.at(v.color);
    vertices.push_back(std::move(vertex));
  }
  Json triangles = Json::array();
  for (const auto& face : mesh.faces) {
    Json triangle = Json::array();
    for (std::size_t i = 0; i < face.vertices.size(); ++i) {
      triangle.push_back(
          {{"vertex", face.vertices[i]}, {"uv", kUvs.at(face.uvs[i])}});
    }
    triangles.push_back(std::move(triangle));
  }
  return {{"vertices", std::move(vertices)},
          {"triangles", std::move(triangles)}};
}

Json Object(Json fields) {
  auto names = Json::array();
  for (const auto& key : fields.items()) names.push_back(key.key());
  fields["display_name"] = {{"type", "string"}};
  return {{"type", "object"},
          {"properties", std::move(fields)},
          {"required", std::move(names)},
          {"additionalProperties", false}};
}
Json Fixed(std::size_t count, Json item) {
  return {{"type", "array"},
          {"minItems", count},
          {"maxItems", count},
          {"items", std::move(item)}};
}
Json Named(Json item) {
  return {{"type", "object"},
          {"propertyNames", {{"pattern", "^[a-z0-9_.-]+$"}}},
          {"additionalProperties", std::move(item)}};
}
}  // namespace

Result<EffectTemplates> ParseEffectTemplates(std::span<const std::byte> text,
                                             std::string_view where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  JsonMembers fields(*json, std::string(where));
  if (auto valid = fields.Only({"schema", "schema_version", "ring_palettes",
                                "surface_profiles", "meshes"});
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid = CheckJsonSchema(fields, where, kSchema, kVersion); !valid) {
    return std::unexpected(valid.error());
  }
  EffectTemplates library;
  auto rings =
      ReadTables(fields, "ring_palettes", library.palettes, ReadPalette);
  if (!rings) return std::unexpected(rings.error());
  auto profiles =
      ReadTables(fields, "surface_profiles", library.profiles, ReadProfile);
  if (!profiles) return std::unexpected(profiles.error());
  auto meshes = ReadTables(fields, "meshes", library.meshes, ReadMesh);
  if (!meshes) return std::unexpected(meshes.error());
  return library;
}

std::string FormatEffectTemplates(const EffectTemplates& library) {
  Json palettes = Json::object();
  for (const auto& [id, palette] : library.palettes) {
    auto& values = palettes[id];
    for (const auto& row : palette) {
      values.push_back({{kRows[0], row.rows[0]},
                        {kRows[1], row.rows[1]},
                        {kRows[2], row.rows[2]}});
    }
  }
  Json profiles = Json::object();
  for (const auto& [id, profile] : library.profiles) {
    for (std::size_t row = 0; row < kProfileRows; ++row) {
      auto points = Json::array();
      for (std::size_t column = 0; column < kProfileColumns; ++column) {
        points.push_back(Point(profile.at(row * kProfileColumns + column)));
      }
      profiles[id].push_back(std::move(points));
    }
  }
  Json meshes = Json::object();
  for (const auto& [id, mesh] : library.meshes) {
    meshes[id] = Mesh(mesh);
  }
  return FormatJsonText({{"schema", kSchema},
                         {"schema_version", kVersion},
                         {"ring_palettes", std::move(palettes)},
                         {"surface_profiles", std::move(profiles)},
                         {"meshes", std::move(meshes)}}) +
         "\n";
}

std::string FormatEffectTemplatesSchema() {
  const Json intensity = {
      {"type", "integer"}, {"minimum", 0}, {"maximum", kMaxIntensity}};
  const Json axis = {
      {"type", "integer"}, {"minimum", kLow}, {"maximum", kHigh}};
  const auto row = Object(
      {{kRows[0], intensity}, {kRows[1], intensity}, {kRows[2], intensity}});
  Json axes = {{kAxes[0], axis}, {kAxes[1], axis}, {kAxes[2], axis}};
  const auto profile =
      Fixed(kProfileRows, Fixed(kProfileColumns, Object(axes)));
  axes["color_curve"] = {{"enum", kColors}};
  const auto vertices = EffectMesh{}.vertices.size();
  const auto corner = Object(
      {{"vertex",
        {{"type", "integer"}, {"minimum", 0}, {"maximum", vertices - 1}}},
       {"uv", {{"enum", kUvs}}}});
  const auto mesh = Object(
      {{"vertices", Fixed(vertices, Object(axes))},
       {"triangles",
        {{"type", "array"}, {"minItems", 1}, {"items", Fixed(3, corner)}}}});
  auto schema =
      Object({{"schema", {{"const", kSchema}}},
              {"schema_version", {{"const", kVersion}}},
              {"ring_palettes", Named(Fixed(RingPalette{}.size(), row))},
              {"surface_profiles", Named(profile)},
              {"meshes", Named(mesh)}});
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] =
      "https://vs-nativeport/schemas/effects/templates/library.schema.json";
  return FormatJsonText(schema) + "\n";
}

namespace {
template <typename T>
Result<T> ReadRegistered(const DataStore& store, Name id, Name path,
                         Result<T> (*parse)(std::span<const std::byte>, Name)) {
  const auto* manifest = store.Conversions();
  const auto* output = manifest ? manifest->Find(id) : nullptr;
  if (!output || output->converter != kEffectTemplatesConverter.name ||
      !std::ranges::contains(output->files, path)) {
    return std::unexpected(std::string(id) +
                           " missing; run VS.Extract effect-templates <dir>");
  }
  const std::array required{kEffectTemplatesConverter};
  if (auto current = CheckRequiredConverters(*manifest, required); !current) {
    return std::unexpected(current.error());
  }
  const auto text = DirectoryFileReader(store.Root())(std::string(path));
  if (!text) {
    return std::unexpected("cannot read " + std::string(path));
  }
  return parse(*text, path);
}

constexpr Name kStyleSchema = "vs.effect-styles";
constexpr auto kLastDefinition = std::numeric_limits<std::uint32_t>::max();
static_assert(kPresetCount == kPartAffinities.size());

template <typename Array, typename Read>
Result<void> ReadList(const JsonMembers& fields, Name name, Array& items,
                      Read read) {
  auto list = fields.Get(name);
  if (!list) return std::unexpected(list.error());
  return ReadArray(
      **list, fields.Where(name), items.size(),
      [&](std::size_t i, const Json& item, const std::string& path) {
        return read(items.at(i), item, path);
      });
}

Result<void> ReadTint(TrailColor& color, const Json& item,
                      const std::string& path) {
  JsonMembers fields(item, path);
  if (auto valid = fields.Only({"red", "green", "blue"}); !valid) {
    return valid;
  }
  auto red = fields.Unsigned("red", kMaxIntensity);
  auto green = fields.Unsigned("green", kMaxIntensity);
  auto blue = fields.Unsigned("blue", kMaxIntensity);
  if (!red) return std::unexpected(red.error());
  if (!green) return std::unexpected(green.error());
  if (!blue) return std::unexpected(blue.error());
  color = {static_cast<std::uint8_t>(*red), static_cast<std::uint8_t>(*green),
           static_cast<std::uint8_t>(*blue)};
  return {};
}

Result<void> ReadRegister(std::uint8_t& value, const Json& item,
                          const std::string& path) {
  const auto number = JsonWholeNumber(item);
  if (!number || !std::in_range<std::uint8_t>(*number)) {
    return std::unexpected(path + ": expected register value 0..255");
  }
  value = static_cast<std::uint8_t>(*number);
  return {};
}

Result<std::uint8_t> ReadCurve(const JsonMembers& fields, Name key) {
  const auto* item = fields.Find(key);
  if (item && item->is_null()) return 0;
  auto index = fields.Unsigned(key, kMaxIntensity - 1);
  if (!index) return std::unexpected(index.error());
  return static_cast<std::uint8_t>(*index + 1);
}

Result<void> ReadCurves(ParticleColorCurves& curves, const Json& item,
                        const std::string& path) {
  JsonMembers fields(item, path);
  if (auto valid = fields.Only({"red_curve", "green_curve", "blue_curve"});
      !valid) {
    return valid;
  }
  auto red = ReadCurve(fields, "red_curve");
  auto green = ReadCurve(fields, "green_curve");
  auto blue = ReadCurve(fields, "blue_curve");
  if (!red) return std::unexpected(red.error());
  if (!green) return std::unexpected(green.error());
  if (!blue) return std::unexpected(blue.error());
  curves = {*red, *green, *blue};
  return {};
}

Result<void> ReadAssignment(ColorPresetEntry& entry, const Json& item,
                            const std::string& path) {
  JsonMembers fields(item, path);
  if (auto valid = fields.Only({"definition", "curves"}); !valid) {
    return valid;
  }
  auto definition = fields.Unsigned("definition", kLastDefinition);
  if (!definition) return std::unexpected(definition.error());
  entry.definition = static_cast<std::uint32_t>(*definition);
  auto curves = fields.Get("curves");
  if (!curves) return std::unexpected(curves.error());
  return ReadCurves(entry.curves, **curves, fields.Where("curves"));
}

Result<void> ReadPresets(EffectStyles& styles, const JsonMembers& fields) {
  auto presets = fields.Get("particle_presets");
  if (!presets) return std::unexpected(presets.error());
  JsonMembers entries(**presets, fields.Where("particle_presets"));
  std::array<Name, kPresetCount> names{};
  std::ranges::transform(kPartAffinities, names.begin(), &EnumValue::name);
  if (auto valid = entries.Only(names); !valid) {
    return valid;
  }
  for (const auto& affinity : kPartAffinities) {
    auto preset = entries.Get(affinity.name);
    if (!preset) return std::unexpected(preset.error());
    JsonMembers members(**preset, entries.Where(affinity.name));
    if (auto valid = members.Only({"paired", "assignments"}); !valid) {
      return valid;
    }
    const auto index = static_cast<std::size_t>(affinity.code);
    auto pair =
        ReadList(members, "paired", styles.paired.at(index), ReadCurves);
    if (!pair) return pair;
    auto table = ReadList(members, "assignments", styles.tables.at(index),
                          ReadAssignment);
    if (!table) return table;
  }
  return {};
}

Json TrailColors(std::span<const TrailColor> colors) {
  auto result = Json::array();
  for (auto c : colors) {
    result.push_back({{"red", c.r}, {"green", c.g}, {"blue", c.b}});
  }
  return result;
}
Json ColorCurves(ParticleColorCurves c) {
  const auto index = [](std::uint8_t value) {
    return value == 0 ? Json(nullptr) : Json(value - 1);
  };
  return {{"red_curve", index(c.red)},
          {"green_curve", index(c.green)},
          {"blue_curve", index(c.blue)}};
}
}  // namespace

Result<EffectTemplates> LoadEffectTemplates(const DataStore& store) {
  return ReadRegistered(store, kEffectTemplatesId, kEffectTemplatesPath,
                        ParseEffectTemplates);
}

Result<EffectStyles> LoadEffectStyles(const DataStore& store) {
  return ReadRegistered(store, kEffectStylesId, kEffectStylesPath,
                        ParseEffectStyles);
}

Result<EffectStyles> ParseEffectStyles(std::span<const std::byte> text,
                                       Name where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  JsonMembers fields(*json, std::string(where));
  if (auto valid = fields.Only(
          {"schema", "schema_version", "additive_trail", "distortion_trail",
           "register_by_action_variant", "particle_presets"});
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid = CheckJsonSchema(fields, where, kStyleSchema, kVersion);
      !valid) {
    return std::unexpected(valid.error());
  }
  EffectStyles styles;
  auto additive = ReadList(fields, "additive_trail", styles.additive, ReadTint);
  if (!additive) return std::unexpected(additive.error());
  auto distortion =
      ReadList(fields, "distortion_trail", styles.distortion, ReadTint);
  if (!distortion) return std::unexpected(distortion.error());
  auto variants = ReadList(fields, "register_by_action_variant",
                           styles.variants, ReadRegister);
  if (!variants) return std::unexpected(variants.error());
  auto presets = ReadPresets(styles, fields);
  if (!presets) return std::unexpected(presets.error());
  return styles;
}

std::string FormatEffectStyles(const EffectStyles& styles) {
  Json presets = Json::object();
  for (const auto& affinity : kPartAffinities) {
    const auto index = static_cast<std::size_t>(affinity.code);
    auto& preset = presets[std::string(affinity.name)];
    for (auto color : styles.paired.at(index)) {
      preset["paired"].push_back(ColorCurves(color));
    }
    for (const auto& entry : styles.tables.at(index)) {
      preset["assignments"].push_back({{"definition", entry.definition},
                                       {"curves", ColorCurves(entry.curves)}});
    }
  }
  return FormatJsonText({{"schema", kStyleSchema},
                         {"schema_version", kVersion},
                         {"additive_trail", TrailColors(styles.additive)},
                         {"distortion_trail", TrailColors(styles.distortion)},
                         {"register_by_action_variant", styles.variants},
                         {"particle_presets", std::move(presets)}}) +
         "\n";
}

std::string FormatEffectStylesSchema() {
  const Json byte = {
      {"type", "integer"}, {"minimum", 0}, {"maximum", kMaxIntensity}};
  const auto tint = Object({{"red", byte}, {"green", byte}, {"blue", byte}});
  const Json ref = {{"type", Json::array({"integer", "null"})},
                    {"minimum", 0},
                    {"maximum", kMaxIntensity - 1}};
  const auto curves =
      Object({{"red_curve", ref}, {"green_curve", ref}, {"blue_curve", ref}});
  const auto assignment = Object(
      {{"definition",
        {{"type", "integer"}, {"minimum", 0}, {"maximum", kLastDefinition}}},
       {"curves", curves}});
  const auto preset =
      Object({{"paired", Fixed(PairedColorPreset{}.size(), curves)},
              {"assignments", Fixed(kTableEntries, assignment)}});
  Json presets = Json::object();
  for (const auto& affinity : kPartAffinities) {
    presets[std::string(affinity.name)] = {{"$ref", "#/$defs/preset"}};
  }
  auto schema =
      Object({{"schema", {{"const", kStyleSchema}}},
              {"schema_version", {{"const", kVersion}}},
              {"additive_trail", Fixed(kTrailColors, tint)},
              {"distortion_trail", Fixed(kDistortionColors, tint)},
              {"register_by_action_variant", Fixed(kVariantCount, byte)},
              {"particle_presets", Object(std::move(presets))}});
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] =
      "https://vs-nativeport/schemas/effects/templates/styles.schema.json";
  schema["$defs"] = {{"preset", preset}};
  return FormatJsonText(schema) + "\n";
}
}  // namespace VS::Content
