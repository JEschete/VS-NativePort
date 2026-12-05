// The authored and provenance JSON of the room's lighting, texture effects
// and effect scripts (RoomEffects.hpp).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomEffects.hpp"

namespace VS::Content {
namespace {

template <class T>
using Result = std::expected<T, std::string>;

constexpr std::int64_t kU8Max = std::numeric_limits<std::uint8_t>::max();
constexpr std::int64_t kU16Max = std::numeric_limits<std::uint16_t>::max();
constexpr std::int64_t kU32Max = std::numeric_limits<std::uint32_t>::max();
constexpr std::int64_t kS8Max = std::numeric_limits<std::int8_t>::max();
constexpr std::int64_t kS8Min = -kS8Max - 1;
constexpr std::int64_t kS16Min = std::numeric_limits<std::int16_t>::min();
constexpr std::int64_t kS16Max = std::numeric_limits<std::int16_t>::max();
constexpr std::int64_t kS32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kS32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::size_t kPairSize = 2;
constexpr std::size_t kTripleSize = 3;
constexpr std::size_t kPaddingSize = 4;

constexpr std::array<std::string_view, 4> kKindNames{
    "frames",
    "images",
    "scroll",
    "swing",
};
constexpr std::size_t kOpcodes = std::variant_size_v<RoomScriptCommand>;
template <typename Command>
constexpr std::size_t kOp = RoomScriptOpcode<Command>();
constexpr std::array<std::string_view, kOpcodes> kOpNames{
    "radial-velocity", "velocity",       "skip",       "hide-object",
    "show-group",      "advance-motion", "play-sound", "stop-sound",
    "set-transform",   "start-effect",   "hide-group", "jump",
    "stop-script",
};
constexpr std::array<std::string_view, 3> kAxisNames{"y", "x", "z"};
constexpr std::array<std::string_view, 3> kMotionNames{
    "none",
    "gravity",
    "damped",
};
constexpr std::array<std::string_view, 2> kSoundModeNames{"centred", "silent"};
constexpr std::array<std::string_view, 2> kLayerNames{"floor", "ceiling"};
constexpr std::string_view kUntilStillName = "until-still";
constexpr std::string_view kEndLabel = "end";
constexpr std::string_view kLabelPrefix = "c";

// ------------------------------------------------------------ shared readers

[[nodiscard]] std::string Path(std::string_view where, std::size_t index) {
  return std::format("{}[{}]", where, index);
}

[[nodiscard]] Result<std::int64_t> WholeOf(const JsonDocument& value,
                                           std::string_view where,
                                           std::int64_t min, std::int64_t max) {
  const std::optional<std::int64_t> number = JsonWholeNumber(value);
  if (!number || *number < min || *number > max) {
    return std::unexpected(std::format(
        "{} must be a whole number from {} to {}", where, min, max));
  }
  return *number;
}

// `count` whole numbers from `min` to `max`.
[[nodiscard]] Result<std::vector<std::int64_t>> NumbersOf(
    const JsonDocument& value, std::string_view where, std::size_t count,
    std::int64_t min, std::int64_t max) {
  if (!value.is_array() || value.size() != count) {
    return std::unexpected(
        std::format("{} must be an array of {} whole numbers", where, count));
  }
  std::vector<std::int64_t> numbers;
  for (std::size_t index = 0; index < count; ++index) {
    auto number = WholeOf(value[index], Path(where, index), min, max);
    if (!number) return std::unexpected(std::move(number).error());
    numbers.push_back(*number);
  }
  return numbers;
}

[[nodiscard]] Result<std::vector<std::int64_t>> MemberNumbers(
    const JsonMembers& members, std::string_view key, std::size_t count,
    std::int64_t min, std::int64_t max) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(std::move(value).error());
  return NumbersOf(**value, members.Where(key), count, min, max);
}

[[nodiscard]] Result<const JsonDocument*> MemberArray(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return value;
  if (!(*value)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  return value;
}

template <std::size_t N>
[[nodiscard]] Result<std::size_t> NameOf(
    const JsonMembers& members, std::string_view key,
    const std::array<std::string_view, N>& names) {
  auto text = members.String(key);
  if (!text) return std::unexpected(std::move(text).error());
  const auto found = std::ranges::find(names, std::string_view(*text));
  if (found == names.end()) {
    std::string list;
    for (const std::string_view name : names) {
      list += std::format("{}'{}'", list.empty() ? "" : ", ", name);
    }
    return std::unexpected(std::format("{} '{}' is not one of {}",
                                       members.Where(key), *text, list));
  }
  return static_cast<std::size_t>(found - names.begin());
}

// A field read straight into a record member; `Read` sets it.
template <class T>
[[nodiscard]] Result<void> ReadInto(const JsonMembers& members,
                                    std::string_view key, std::int64_t min,
                                    std::int64_t max, T& field) {
  auto number = members.Integer(key, min, max);
  if (!number) return std::unexpected(std::move(number).error());
  field = static_cast<T>(*number);
  return {};
}

struct Field8 {
  std::string_view key;
  std::uint8_t* field;
};

[[nodiscard]] Result<void> ReadBytes(const JsonMembers& members,
                                     std::span<const Field8> fields) {
  for (const Field8& entry : fields) {
    if (auto read = ReadInto(members, entry.key, 0, kU8Max, *entry.field);
        !read) {
      return read;
    }
  }
  return {};
}

// --------------------------------------------------------------- lighting

[[nodiscard]] JsonDocument RgbJson(const RoomLightingRgb& rgb) {
  return JsonDocument::array({rgb.red, rgb.green, rgb.blue});
}

[[nodiscard]] Result<RoomLightingRgb> RgbOf(const JsonDocument& value,
                                            std::string_view where) {
  auto numbers = NumbersOf(value, where, kTripleSize, 0, kU8Max);
  if (!numbers) return std::unexpected(std::move(numbers).error());
  return RoomLightingRgb{.red = static_cast<std::uint8_t>((*numbers)[0]),
                         .green = static_cast<std::uint8_t>((*numbers)[1]),
                         .blue = static_cast<std::uint8_t>((*numbers)[2])};
}

[[nodiscard]] JsonDocument TrianglesJson(
    const std::vector<RoomLightingTriangle>& triangles) {
  JsonDocument list = JsonDocument::array();
  for (const RoomLightingTriangle& triangle : triangles) {
    JsonDocument corners = JsonDocument::array();
    JsonDocument colors = JsonDocument::array();
    for (std::size_t corner = 0; corner < kRoomLightingCorners; ++corner) {
      corners.push_back(JsonDocument::array(
          {triangle.corners.at(corner).x, triangle.corners.at(corner).z}));
      colors.push_back(RgbJson(triangle.colors.at(corner)));
    }
    list.push_back(
        {{"corners", std::move(corners)}, {"colors", std::move(colors)}});
  }
  return list;
}

[[nodiscard]] JsonDocument LightingJson(
    const std::optional<RoomLighting>& lighting) {
  if (!lighting) return nullptr;
  return {{"fallback", {{"rgb", RgbJson(lighting->fallback.rgb)}}},
          {"floor", TrianglesJson(lighting->floor)},
          {"ceiling", TrianglesJson(lighting->ceiling)}};
}

[[nodiscard]] Result<RoomLightingTriangle> TriangleOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"corners", "colors"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  auto corners = MemberArray(members, "corners");
  if (!corners) return std::unexpected(std::move(corners).error());
  auto colors = MemberArray(members, "colors");
  if (!colors) return std::unexpected(std::move(colors).error());
  if ((*corners)->size() != kRoomLightingCorners ||
      (*colors)->size() != kRoomLightingCorners) {
    return std::unexpected(
        std::format("{} must have three corners and three colors", where));
  }
  RoomLightingTriangle triangle;
  for (std::size_t corner = 0; corner < kRoomLightingCorners; ++corner) {
    auto point =
        NumbersOf((**corners)[corner], Path(members.Where("corners"), corner),
                  kPairSize, kS16Min, kS16Max);
    if (!point) return std::unexpected(std::move(point).error());
    triangle.corners.at(corner) = {.x = static_cast<std::int16_t>((*point)[0]),
                                   .z = static_cast<std::int16_t>((*point)[1])};
    auto color =
        RgbOf((**colors)[corner], Path(members.Where("colors"), corner));
    if (!color) return std::unexpected(std::move(color).error());
    triangle.colors.at(corner) = *color;
  }
  return triangle;
}

[[nodiscard]] Result<std::vector<RoomLightingTriangle>> TrianglesOf(
    const JsonMembers& members, std::string_view key) {
  auto list = MemberArray(members, key);
  if (!list) return std::unexpected(std::move(list).error());
  std::vector<RoomLightingTriangle> triangles;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto triangle =
        TriangleOf((**list)[index], Path(members.Where(key), index));
    if (!triangle) return std::unexpected(std::move(triangle).error());
    triangles.push_back(*triangle);
  }
  return triangles;
}

[[nodiscard]] Result<std::optional<RoomLighting>> LightingOf(
    const JsonDocument& json, const std::string& where) {
  if (json.is_null()) return std::nullopt;
  const JsonMembers members(json, where);
  if (auto only = members.Only({"fallback", "floor", "ceiling"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  auto fallback = members.Get("fallback");
  if (!fallback) return std::unexpected(std::move(fallback).error());
  const JsonMembers fallback_members(**fallback, members.Where("fallback"));
  if (auto only = fallback_members.Only({"rgb"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomLighting lighting;
  auto rgb = fallback_members.Get("rgb");
  if (!rgb) return std::unexpected(std::move(rgb).error());
  auto color = RgbOf(**rgb, fallback_members.Where("rgb"));
  if (!color) return std::unexpected(std::move(color).error());
  lighting.fallback.rgb = *color;
  auto floor = TrianglesOf(members, "floor");
  if (!floor) return std::unexpected(std::move(floor).error());
  lighting.floor = *std::move(floor);
  auto ceiling = TrianglesOf(members, "ceiling");
  if (!ceiling) return std::unexpected(std::move(ceiling).error());
  lighting.ceiling = *std::move(ceiling);
  return lighting;
}

// -------------------------------------------------------- texture effects

[[nodiscard]] JsonDocument UvJson(RoomEffectUv uv) {
  return JsonDocument::array({uv.u, uv.v});
}

[[nodiscard]] Result<RoomEffectUv> UvOf(const JsonMembers& members,
                                        std::string_view key) {
  auto numbers = MemberNumbers(members, key, kPairSize, 0, kU8Max);
  if (!numbers) return std::unexpected(std::move(numbers).error());
  return RoomEffectUv{.u = static_cast<std::uint8_t>((*numbers)[0]),
                      .v = static_cast<std::uint8_t>((*numbers)[1])};
}

[[nodiscard]] JsonDocument CornersJson(const std::vector<RoomEffectUv>& uvs) {
  JsonDocument list = JsonDocument::array();
  for (const RoomEffectUv uv : uvs) {
    list.push_back(UvJson(uv));
  }
  return list;
}

[[nodiscard]] Result<std::vector<RoomEffectUv>> CornersOf(
    const JsonMembers& members) {
  auto list = MemberArray(members, "corners");
  if (!list) return std::unexpected(std::move(list).error());
  std::vector<RoomEffectUv> corners;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto uv = NumbersOf((**list)[index], Path(members.Where("corners"), index),
                        kPairSize, 0, kU8Max);
    if (!uv) return std::unexpected(std::move(uv).error());
    corners.push_back({.u = static_cast<std::uint8_t>((*uv)[0]),
                       .v = static_cast<std::uint8_t>((*uv)[1])});
  }
  return corners;
}

[[nodiscard]] JsonDocument PolygonJson(RoomPolygonRef polygon) {
  return {{"group", polygon.group},
          {polygon.kind == RoomPolygonKind::kTriangle ? "triangle" : "quad",
           polygon.index}};
}

[[nodiscard]] Result<RoomPolygonRef> PolygonOf(const JsonMembers& parent) {
  auto json = parent.Get("polygon");
  if (!json) return std::unexpected(std::move(json).error());
  const JsonMembers members(**json, parent.Where("polygon"));
  if (auto only = members.Only({"group", "triangle", "quad"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  const bool triangle = members.Find("triangle") != nullptr;
  if (triangle == (members.Find("quad") != nullptr)) {
    return std::unexpected(
        std::format("{} must have exactly one of 'triangle' and 'quad'",
                    parent.Where("polygon")));
  }
  RoomPolygonRef polygon{.kind = triangle ? RoomPolygonKind::kTriangle
                                          : RoomPolygonKind::kQuad};
  if (auto group = ReadInto(members, "group", 0, kU32Max, polygon.group);
      !group) {
    return std::unexpected(std::move(group).error());
  }
  if (auto index = ReadInto(members, triangle ? "triangle" : "quad", 0, kU32Max,
                            polygon.index);
      !index) {
    return std::unexpected(std::move(index).error());
  }
  return polygon;
}

void AddFrames(JsonDocument& json, const RoomTextureFrames& frames) {
  json["polygon"] = PolygonJson(frames.polygon);
  json["base"] = UvJson(frames.base);
  json["frame_size"] = UvJson(frames.frame_size);
  json["frames"] = frames.frames;
  json["columns"] = frames.columns;
  json["delay"] = frames.delay;
  json["tick"] = frames.tick;
  json["frame"] = frames.frame;
  json["corners"] = CornersJson(frames.corners);
}

void AddScroll(JsonDocument& json, const RoomTextureScroll& scroll) {
  json["polygon"] = PolygonJson(scroll.polygon);
  json["base"] = UvJson(scroll.base);
  json["extent"] = UvJson(scroll.extent);
  json["position"] = UvJson(scroll.position);
  json["window"] = UvJson(scroll.window);
  json["step"] = JsonDocument::array({scroll.step_u, scroll.step_v});
  json["delay"] = scroll.delay;
  json["tick"] = scroll.tick;
  json["corners"] = CornersJson(scroll.corners);
}

void AddImages(JsonDocument& json, const RoomTextureImages& images) {
  json["sheet"] = {{"x", images.sheet.x},
                   {"y", images.sheet.y},
                   {"w", images.sheet.w},
                   {"h", images.sheet.h}};
  if (images.cells) {
    json["cells"] = {{"frames", images.cells->frames},
                     {"columns", images.cells->columns}};
  } else {
    json["band_step"] = images.band_step;
  }
  json["delay"] = images.delay;
  json["tick"] = images.tick;
  json["frame"] = images.frame;
}

void AddSwing(JsonDocument& json, const RoomSwing& swing) {
  json["group"] = swing.group;
  json["axis"] = kAxisNames.at(std::to_underlying(swing.axis) - 1);
  json["start"] = swing.start_angle;
  json["rest"] = swing.rest_angle;
  json["initial_velocity"] = swing.initial_velocity;
  json["acceleration"] = swing.acceleration;
  json["damping_shift"] = swing.damping_shift;
}

[[nodiscard]] JsonDocument TextureEffectJson(const RoomTextureEffect& effect) {
  JsonDocument json{{"kind", kKindNames.at(effect.effect.index())},
                    {"active", effect.starts_active}};
  std::visit(
      [&json](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, RoomTextureFrames>) {
          AddFrames(json, value);
        } else if constexpr (std::is_same_v<T, RoomTextureScroll>) {
          AddScroll(json, value);
        } else if constexpr (std::is_same_v<T, RoomTextureImages>) {
          AddImages(json, value);
        } else {
          AddSwing(json, value);
        }
      },
      effect.effect);
  return json;
}

[[nodiscard]] Result<RoomTextureFrames> FramesOf(const JsonMembers& members) {
  if (auto only = members.Only({"kind", "active", "polygon", "base",
                                "frame_size", "frames", "columns", "delay",
                                "tick", "frame", "corners"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomTextureFrames frames;
  auto polygon = PolygonOf(members);
  if (!polygon) return std::unexpected(std::move(polygon).error());
  frames.polygon = *polygon;
  auto base = UvOf(members, "base");
  if (!base) return std::unexpected(std::move(base).error());
  frames.base = *base;
  auto size = UvOf(members, "frame_size");
  if (!size) return std::unexpected(std::move(size).error());
  frames.frame_size = *size;
  const std::array<Field8, 5> bytes{{{"frames", &frames.frames},
                                     {"columns", &frames.columns},
                                     {"delay", &frames.delay},
                                     {"tick", &frames.tick},
                                     {"frame", &frames.frame}}};
  if (auto read = ReadBytes(members, bytes); !read) {
    return std::unexpected(std::move(read).error());
  }
  auto corners = CornersOf(members);
  if (!corners) return std::unexpected(std::move(corners).error());
  frames.corners = *std::move(corners);
  return frames;
}

[[nodiscard]] Result<RoomTextureScroll> ScrollOf(const JsonMembers& members) {
  if (auto only = members.Only({"kind", "active", "polygon", "base", "extent",
                                "position", "window", "step", "delay", "tick",
                                "corners"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomTextureScroll scroll;
  auto polygon = PolygonOf(members);
  if (!polygon) return std::unexpected(std::move(polygon).error());
  scroll.polygon = *polygon;
  const std::array<std::pair<std::string_view, RoomEffectUv*>, 4> uvs{{
      {"base", &scroll.base},
      {"extent", &scroll.extent},
      {"position", &scroll.position},
      {"window", &scroll.window},
  }};
  for (const auto& [key, field] : uvs) {
    auto uv = UvOf(members, key);
    if (!uv) return std::unexpected(std::move(uv).error());
    *field = *uv;
  }
  auto step = MemberNumbers(members, "step", kPairSize, kS8Min, kS8Max);
  if (!step) return std::unexpected(std::move(step).error());
  scroll.step_u = static_cast<std::int8_t>((*step)[0]);
  scroll.step_v = static_cast<std::int8_t>((*step)[1]);
  const std::array<Field8, 2> bytes{
      {{"delay", &scroll.delay}, {"tick", &scroll.tick}}};
  if (auto read = ReadBytes(members, bytes); !read) {
    return std::unexpected(std::move(read).error());
  }
  auto corners = CornersOf(members);
  if (!corners) return std::unexpected(std::move(corners).error());
  scroll.corners = *std::move(corners);
  return scroll;
}

[[nodiscard]] Result<RoomEffectImageRect> SheetOf(const JsonMembers& parent) {
  auto json = parent.Get("sheet");
  if (!json) return std::unexpected(std::move(json).error());
  const JsonMembers members(**json, parent.Where("sheet"));
  if (auto only = members.Only({"x", "y", "w", "h"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomEffectImageRect sheet;
  const std::array<std::pair<std::string_view, std::int16_t*>, 4> fields{
      {{"x", &sheet.x}, {"y", &sheet.y}, {"w", &sheet.w}, {"h", &sheet.h}}};
  for (const auto& [key, field] : fields) {
    if (auto read = ReadInto(members, key, kS16Min, kS16Max, *field); !read) {
      return std::unexpected(std::move(read).error());
    }
  }
  return sheet;
}

[[nodiscard]] Result<RoomImageCells> CellsOf(const JsonMembers& parent,
                                             std::string_view key) {
  const JsonMembers members(*parent.Find(key), parent.Where(key));
  if (auto only = members.Only({"frames", "columns"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomImageCells cells;
  const std::array<Field8, 2> bytes{
      {{"frames", &cells.frames}, {"columns", &cells.columns}}};
  if (auto read = ReadBytes(members, bytes); !read) {
    return std::unexpected(std::move(read).error());
  }
  return cells;
}

[[nodiscard]] Result<RoomTextureImages> ImagesOf(const JsonMembers& members,
                                                 std::string_view where) {
  if (auto only = members.Only({"kind", "active", "sheet", "cells", "band_step",
                                "delay", "tick", "frame"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomTextureImages images;
  auto sheet = SheetOf(members);
  if (!sheet) return std::unexpected(std::move(sheet).error());
  images.sheet = *sheet;
  const bool has_cells = members.Find("cells") != nullptr;
  if (has_cells == (members.Find("band_step") != nullptr)) {
    return std::unexpected(std::format(
        "{} must have exactly one of 'cells' and 'band_step'", where));
  }
  if (has_cells) {
    auto cells = CellsOf(members, "cells");
    if (!cells) return std::unexpected(std::move(cells).error());
    images.cells = *cells;
  } else if (auto step = ReadInto(members, "band_step", kS32Min, kS32Max,
                                  images.band_step);
             !step) {
    return std::unexpected(std::move(step).error());
  }
  const std::array<Field8, 3> bytes{{{"delay", &images.delay},
                                     {"tick", &images.tick},
                                     {"frame", &images.frame}}};
  if (auto read = ReadBytes(members, bytes); !read) {
    return std::unexpected(std::move(read).error());
  }
  return images;
}

[[nodiscard]] Result<RoomSwing> SwingOf(const JsonMembers& members) {
  if (auto only =
          members.Only({"kind", "active", "group", "axis", "start", "rest",
                        "initial_velocity", "acceleration", "damping_shift"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomSwing swing;
  if (auto group = ReadInto(members, "group", 0, kU32Max, swing.group);
      !group) {
    return std::unexpected(std::move(group).error());
  }
  auto axis = NameOf(members, "axis", kAxisNames);
  if (!axis) return std::unexpected(std::move(axis).error());
  swing.axis = static_cast<RoomSwingAxis>(*axis + 1);
  const std::array<std::pair<std::string_view, std::int32_t*>, 5> words{{
      {"start", &swing.start_angle},
      {"rest", &swing.rest_angle},
      {"initial_velocity", &swing.initial_velocity},
      {"acceleration", &swing.acceleration},
      {"damping_shift", &swing.damping_shift},
  }};
  for (const auto& [key, field] : words) {
    if (auto read = ReadInto(members, key, kS32Min, kS32Max, *field); !read) {
      return std::unexpected(std::move(read).error());
    }
  }
  return swing;
}

[[nodiscard]] Result<RoomTextureEffect> TextureEffectOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  auto kind = NameOf(members, "kind", kKindNames);
  if (!kind) return std::unexpected(std::move(kind).error());
  RoomTextureEffect effect;
  auto active = members.Boolean("active");
  if (!active) return std::unexpected(std::move(active).error());
  effect.starts_active = *active;
  const auto store = [&effect](auto decoded) -> Result<RoomTextureEffect> {
    if (!decoded) return std::unexpected(std::move(decoded).error());
    effect.effect = *std::move(decoded);
    return effect;
  };
  switch (*kind) {
    case 0:
      return store(FramesOf(members));
    case 1:
      return store(ImagesOf(members, where));
    case 2:
      return store(ScrollOf(members));
    default:
      return store(SwingOf(members));
  }
}

// ----------------------------------------------------------- effect scripts

[[nodiscard]] JsonDocument VectorJson(const RoomScriptVector& vector) {
  return JsonDocument::array({vector[0], vector[1], vector[2]});
}

[[nodiscard]] std::string Label(std::uint32_t command) {
  return std::format("{}{}", kLabelPrefix, command);
}

// The command's operands (the op and label are added by the caller).
[[nodiscard]] JsonDocument CommandOperandsJson(const RoomScriptCommand& command,
                                               std::size_t count) {
  JsonDocument json = JsonDocument::object();
  std::visit(
      [&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        constexpr bool kGroup = std::is_same_v<T, RoomScriptShowGroup> ||
                                std::is_same_v<T, RoomScriptHideGroup>;
        if constexpr (std::is_same_v<T, RoomScriptRadialVelocity>) {
          json["centre"] = VectorJson(value.centre);
          json["speed"] = value.speed;
          json["damping"] = value.damping;
        } else if constexpr (std::is_same_v<T, RoomScriptVelocity>) {
          json["velocity"] = VectorJson(value.velocity);
          json["damping"] = value.damping;
          json["spin"] = VectorJson(value.spin);
          json["spin_damping"] = value.spin_damping;
        } else if constexpr (kGroup) {
          json["group"] = value.group;
        } else if constexpr (std::is_same_v<T, RoomScriptAdvanceMotion>) {
          json["duration"] = value.duration ? JsonDocument(*value.duration)
                                            : JsonDocument(kUntilStillName);
          json["motion"] = kMotionNames.at(std::to_underlying(value.motion));
        } else if constexpr (std::is_same_v<T, RoomScriptPlaySound>) {
          json["sound"] = value.sound;
          json["mode"] = kSoundModeNames.at(std::to_underlying(value.mode));
        } else if constexpr (std::is_same_v<T, RoomScriptStopSound>) {
          json["sound"] = value.sound;
        } else if constexpr (std::is_same_v<T, RoomScriptSetTransform>) {
          json["position"] = JsonDocument::array(
              {value.position[0], value.position[1], value.position[2]});
          json["rotation"] = VectorJson(value.rotation);
        } else if constexpr (std::is_same_v<T, RoomScriptStartEffect>) {
          json[value.effect.kind == RoomEffectSlotKind::kTextureEffect
                   ? "texture_effect"
                   : "script"] = value.effect.index;
        } else if constexpr (std::is_same_v<T, RoomScriptJump>) {
          json["to"] = value.command == count ? std::string(kEndLabel)
                                              : Label(value.command);
        } else if constexpr (std::is_same_v<T, RoomScriptStopScript>) {
          json["script"] = value.script;
        }
      },
      command);
  return json;
}

[[nodiscard]] JsonDocument ScriptJson(const RoomEffectScript& script) {
  std::vector<bool> targets(script.commands.size(), false);
  for (const RoomScriptCommand& command : script.commands) {
    if (const auto* jump = std::get_if<RoomScriptJump>(&command);
        jump != nullptr && jump->command < targets.size()) {
      targets[jump->command] = true;
    }
  }
  JsonDocument objects = JsonDocument::array();
  for (const std::optional<std::uint32_t>& group : script.objects) {
    objects.push_back(group ? JsonDocument(*group) : JsonDocument(nullptr));
  }
  JsonDocument commands = JsonDocument::array();
  for (std::size_t index = 0; index < script.commands.size(); ++index) {
    const RoomScriptCommand& command = script.commands[index];
    JsonDocument json = JsonDocument::object();
    if (targets[index]) {
      json["label"] = Label(static_cast<std::uint32_t>(index));
    }
    json["op"] = kOpNames.at(command.index());
    json.update(CommandOperandsJson(command, script.commands.size()));
    commands.push_back(std::move(json));
  }
  return {{"active", script.starts_active},
          {"objects", std::move(objects)},
          {"commands", std::move(commands)}};
}

[[nodiscard]] Result<RoomScriptVector> VectorOf(const JsonMembers& members,
                                                std::string_view key) {
  auto numbers = MemberNumbers(members, key, kTripleSize, kS16Min, kS16Max);
  if (!numbers) return std::unexpected(std::move(numbers).error());
  return RoomScriptVector{static_cast<std::int16_t>((*numbers)[0]),
                          static_cast<std::int16_t>((*numbers)[1]),
                          static_cast<std::int16_t>((*numbers)[2])};
}

[[nodiscard]] Result<RoomScriptCommand> RadialOf(const JsonMembers& members) {
  RoomScriptRadialVelocity radial;
  auto centre = VectorOf(members, "centre");
  if (!centre) return std::unexpected(std::move(centre).error());
  radial.centre = *centre;
  if (auto speed = ReadInto(members, "speed", 0, kU16Max, radial.speed);
      !speed) {
    return std::unexpected(std::move(speed).error());
  }
  if (auto damping = ReadInto(members, "damping", 0, kU16Max, radial.damping);
      !damping) {
    return std::unexpected(std::move(damping).error());
  }
  return radial;
}

[[nodiscard]] Result<RoomScriptCommand> VelocityOf(const JsonMembers& members) {
  RoomScriptVelocity velocity;
  auto linear = VectorOf(members, "velocity");
  if (!linear) return std::unexpected(std::move(linear).error());
  velocity.velocity = *linear;
  auto spin = VectorOf(members, "spin");
  if (!spin) return std::unexpected(std::move(spin).error());
  velocity.spin = *spin;
  if (auto damping =
          ReadInto(members, "damping", kS16Min, kS16Max, velocity.damping);
      !damping) {
    return std::unexpected(std::move(damping).error());
  }
  if (auto damping = ReadInto(members, "spin_damping", kS16Min, kS16Max,
                              velocity.spin_damping);
      !damping) {
    return std::unexpected(std::move(damping).error());
  }
  return velocity;
}

[[nodiscard]] Result<RoomScriptCommand> MotionOf(const JsonMembers& members) {
  RoomScriptAdvanceMotion advance;
  auto duration = members.Get("duration");
  if (!duration) return std::unexpected(std::move(duration).error());
  if (!(*duration)->is_string() ||
      (*duration)->get<std::string>() != kUntilStillName) {
    auto ticks = members.Integer("duration", 0, kU32Max);
    if (!ticks) {
      return std::unexpected(
          std::format("{} or '{}'", ticks.error(), kUntilStillName));
    }
    advance.duration = static_cast<std::uint32_t>(*ticks);
  }
  auto motion = NameOf(members, "motion", kMotionNames);
  if (!motion) return std::unexpected(std::move(motion).error());
  advance.motion = static_cast<RoomScriptMotion>(*motion);
  return advance;
}

[[nodiscard]] Result<RoomScriptCommand> SoundOf(const JsonMembers& members,
                                                bool play) {
  std::uint32_t sound = 0;
  if (auto read = ReadInto(members, "sound", 0, kU32Max, sound); !read) {
    return std::unexpected(std::move(read).error());
  }
  if (!play) return RoomScriptStopSound{sound};
  auto mode = NameOf(members, "mode", kSoundModeNames);
  if (!mode) return std::unexpected(std::move(mode).error());
  return RoomScriptPlaySound{.sound = sound,
                             .mode = static_cast<RoomScriptSoundMode>(*mode)};
}

[[nodiscard]] Result<RoomScriptCommand> TransformOf(
    const JsonMembers& members) {
  RoomScriptSetTransform transform;
  auto position =
      MemberNumbers(members, "position", kTripleSize, kS32Min, kS32Max);
  if (!position) return std::unexpected(std::move(position).error());
  for (std::size_t axis = 0; axis < kTripleSize; ++axis) {
    transform.position.at(axis) = static_cast<std::int32_t>((*position)[axis]);
  }
  auto rotation = VectorOf(members, "rotation");
  if (!rotation) return std::unexpected(std::move(rotation).error());
  transform.rotation = *rotation;
  return transform;
}

[[nodiscard]] Result<RoomScriptCommand> StartEffectOf(
    const JsonMembers& members, std::string_view where) {
  const bool texture = members.Find("texture_effect") != nullptr;
  if (texture == (members.Find("script") != nullptr)) {
    return std::unexpected(std::format(
        "{} must have exactly one of 'texture_effect' and 'script'", where));
  }
  RoomScriptStartEffect start{{.kind = texture
                                           ? RoomEffectSlotKind::kTextureEffect
                                           : RoomEffectSlotKind::kScript}};
  if (auto read = ReadInto(members, texture ? "texture_effect" : "script", 0,
                           kU32Max, start.effect.index);
      !read) {
    return std::unexpected(std::move(read).error());
  }
  return start;
}

[[nodiscard]] Result<RoomScriptCommand> IndexOf(const JsonMembers& members,
                                                std::size_t op) {
  std::uint32_t index = 0;
  if (auto read = ReadInto(members,
                           op == kOp<RoomScriptStopScript> ? "script" : "group",
                           0, kU32Max, index);
      !read) {
    return std::unexpected(std::move(read).error());
  }
  if (op == kOp<RoomScriptShowGroup>) {
    return RoomScriptShowGroup{index};
  }
  if (op == kOp<RoomScriptHideGroup>) {
    return RoomScriptHideGroup{index};
  }
  return RoomScriptStopScript{index};
}

// The members each op takes besides "op" and "label".
[[nodiscard]] std::vector<std::string_view> OperandKeys(std::size_t op) {
  constexpr std::array<std::array<std::string_view, 4>, kOpcodes> kKeys{
      {{"centre", "speed", "damping"},
       {"velocity", "damping", "spin", "spin_damping"},
       {},
       {},
       {"group"},
       {"duration", "motion"},
       {"sound", "mode"},
       {"sound"},
       {"position", "rotation"},
       {"texture_effect", "script"},
       {"group"},
       {"to"},
       {"script"}}};
  std::vector<std::string_view> keys{"op", "label"};
  for (const std::string_view key : kKeys.at(op)) {
    if (!key.empty()) keys.push_back(key);
  }
  return keys;
}

// Reads one command; a jump's target label is left in `to`.
[[nodiscard]] Result<RoomScriptCommand> CommandOf(const JsonMembers& members,
                                                  const std::string& where,
                                                  std::string& to) {
  auto op = NameOf(members, "op", kOpNames);
  if (!op) return std::unexpected(std::move(op).error());
  if (auto only = members.Only(OperandKeys(*op)); !only) {
    return std::unexpected(std::move(only).error());
  }
  switch (*op) {
    case kOp<RoomScriptRadialVelocity>:
      return RadialOf(members);
    case kOp<RoomScriptVelocity>:
      return VelocityOf(members);
    case kOp<RoomScriptSkip>:
      return RoomScriptSkip{};
    case kOp<RoomScriptHideObject>:
      return RoomScriptHideObject{};
    case kOp<RoomScriptAdvanceMotion>:
      return MotionOf(members);
    case kOp<RoomScriptPlaySound>:
    case kOp<RoomScriptStopSound>:
      return SoundOf(members, *op == kOp<RoomScriptPlaySound>);
    case kOp<RoomScriptSetTransform>:
      return TransformOf(members);
    case kOp<RoomScriptStartEffect>:
      return StartEffectOf(members, where);
    case kOp<RoomScriptJump>: {
      auto label = members.String("to");
      if (!label) return std::unexpected(std::move(label).error());
      to = *std::move(label);
      return RoomScriptJump{};
    }
    default:
      return IndexOf(members, *op);
  }
}

struct PendingJump {
  std::size_t command = 0;
  std::string to;
};

// Gives each jump the index of its label's command; "end" is the count.
[[nodiscard]] Result<void> ResolveLabels(
    std::vector<RoomScriptCommand>& commands,
    const std::vector<std::string>& labels,
    const std::vector<PendingJump>& jumps, std::string_view where) {
  for (const PendingJump& jump : jumps) {
    std::size_t target = commands.size();
    if (jump.to != kEndLabel) {
      const auto found = std::ranges::find(labels, jump.to);
      if (jump.to.empty() || found == labels.end()) {
        return std::unexpected(std::format("{}.to names no label '{}'",
                                           Path(where, jump.command), jump.to));
      }
      target = static_cast<std::size_t>(found - labels.begin());
    }
    std::get<RoomScriptJump>(commands[jump.command]).command =
        static_cast<std::uint32_t>(target);
  }
  return {};
}

[[nodiscard]] Result<std::vector<RoomScriptCommand>> CommandsOf(
    const JsonMembers& parent) {
  auto list = MemberArray(parent, "commands");
  if (!list) return std::unexpected(std::move(list).error());
  const std::string where = parent.Where("commands");
  std::vector<RoomScriptCommand> commands;
  std::vector<std::string> labels;
  std::vector<PendingJump> jumps;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const std::string path = Path(where, index);
    const JsonMembers members((**list)[index], path);
    std::string label;
    if (members.Find("label") != nullptr) {
      auto text = members.String("label");
      if (!text) return std::unexpected(std::move(text).error());
      if (text->empty() || *text == kEndLabel ||
          std::ranges::find(labels, *text) != labels.end()) {
        return std::unexpected(
            std::format("{} '{}' is empty, 'end' or another command's label",
                        members.Where("label"), *text));
      }
      label = *std::move(text);
    }
    std::string to;
    auto command = CommandOf(members, path, to);
    if (!command) return std::unexpected(std::move(command).error());
    if (std::holds_alternative<RoomScriptJump>(*command)) {
      jumps.push_back({.command = index, .to = std::move(to)});
    }
    commands.push_back(*std::move(command));
    labels.push_back(std::move(label));
  }
  if (auto resolved = ResolveLabels(commands, labels, jumps, where);
      !resolved) {
    return std::unexpected(std::move(resolved).error());
  }
  return commands;
}

[[nodiscard]] Result<RoomEffectScript> ScriptOf(const JsonDocument& json,
                                                const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"active", "objects", "commands"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomEffectScript script;
  auto active = members.Boolean("active");
  if (!active) return std::unexpected(std::move(active).error());
  script.starts_active = *active;
  auto objects = MemberArray(members, "objects");
  if (!objects) return std::unexpected(std::move(objects).error());
  for (std::size_t index = 0; index < (*objects)->size(); ++index) {
    const JsonDocument& object = (**objects)[index];
    if (object.is_null()) {
      script.objects.emplace_back(std::nullopt);
      continue;
    }
    auto group =
        WholeOf(object, Path(members.Where("objects"), index), 0, kU32Max);
    if (!group) {
      return std::unexpected(std::format("{} or null", group.error()));
    }
    script.objects.emplace_back(static_cast<std::uint32_t>(*group));
  }
  auto commands = CommandsOf(members);
  if (!commands) return std::unexpected(std::move(commands).error());
  script.commands = *std::move(commands);
  return script;
}

// -------------------------------------------------------- import readers

template <class T, class Read>
[[nodiscard]] Result<std::vector<T>> ListOf(const JsonMembers& members,
                                            std::string_view key,
                                            const Read& read) {
  auto list = MemberArray(members, key);
  if (!list) return std::unexpected(std::move(list).error());
  std::vector<T> items;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto item = read((**list)[index], Path(members.Where(key), index));
    if (!item) return std::unexpected(std::move(item).error());
    items.push_back(*std::move(item));
  }
  return items;
}

[[nodiscard]] Result<RoomLightingCornerTags> CornerTagsOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"layer", "triangle", "tags"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomLightingCornerTags tags;
  auto layer = NameOf(members, "layer", kLayerNames);
  if (!layer) return std::unexpected(std::move(layer).error());
  tags.layer = static_cast<RoomLightingLayer>(*layer);
  if (auto read = ReadInto(members, "triangle", 0, kU32Max, tags.triangle);
      !read) {
    return std::unexpected(std::move(read).error());
  }
  auto values = MemberNumbers(members, "tags", kTripleSize, 0, kU8Max);
  if (!values) return std::unexpected(std::move(values).error());
  for (std::size_t corner = 0; corner < kTripleSize; ++corner) {
    tags.tags.at(corner) = static_cast<std::uint8_t>((*values)[corner]);
  }
  return tags;
}

[[nodiscard]] Result<void> TextureImportBytesOf(const JsonMembers& members,
                                                RoomTextureEffectImport& part) {
  const std::array<std::pair<std::string_view, std::optional<std::uint8_t>*>, 2>
      bytes{{{"needs_reset", &part.needs_reset},
             {"byte_13", &part.scroll_byte_13}}};
  for (const auto& [key, field] : bytes) {
    if (members.Find(key) == nullptr) continue;
    auto value = members.Integer(key, 0, kU8Max);
    if (!value) return std::unexpected(std::move(value).error());
    *field = static_cast<std::uint8_t>(*value);
  }
  const std::array<std::pair<std::string_view, std::optional<std::int32_t>*>, 2>
      words{{{"angle", &part.swing_angle}, {"velocity", &part.swing_velocity}}};
  for (const auto& [key, field] : words) {
    if (members.Find(key) == nullptr) continue;
    auto value = members.Integer(key, kS32Min, kS32Max);
    if (!value) return std::unexpected(std::move(value).error());
    *field = static_cast<std::int32_t>(*value);
  }
  return {};
}

[[nodiscard]] Result<RoomTextureEffectImport> TextureImportOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only =
          members.Only({"slot", "needs_reset", "byte_13", "padding",
                        "hidden_corner", "angle", "velocity", "band_cells"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomTextureEffectImport part;
  if (auto read = ReadInto(members, "slot", 0, kU32Max, part.slot); !read) {
    return std::unexpected(std::move(read).error());
  }
  if (auto read = TextureImportBytesOf(members, part); !read) {
    return std::unexpected(std::move(read).error());
  }
  if (members.Find("padding") != nullptr) {
    auto padding = MemberNumbers(members, "padding", kPaddingSize, 0, kU8Max);
    if (!padding) return std::unexpected(std::move(padding).error());
    part.scroll_padding.emplace();
    for (std::size_t index = 0; index < kPaddingSize; ++index) {
      part.scroll_padding->at(index) =
          static_cast<std::uint8_t>((*padding)[index]);
    }
  }
  if (members.Find("hidden_corner") != nullptr) {
    auto uv = UvOf(members, "hidden_corner");
    if (!uv) return std::unexpected(std::move(uv).error());
    part.hidden_corner = *uv;
  }
  if (members.Find("band_cells") != nullptr) {
    auto cells = CellsOf(members, "band_cells");
    if (!cells) return std::unexpected(std::move(cells).error());
    part.band_cells = *cells;
  }
  return part;
}

[[nodiscard]] Result<RoomScriptCommandImport> ScriptImportOf(
    const JsonDocument& json, const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"script", "command", "rotation_high"}); !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomScriptCommandImport part;
  if (auto read = ReadInto(members, "script", 0, kU32Max, part.script); !read) {
    return std::unexpected(std::move(read).error());
  }
  if (auto read = ReadInto(members, "command", 0, kU32Max, part.command);
      !read) {
    return std::unexpected(std::move(read).error());
  }
  auto high = MemberNumbers(members, "rotation_high", kTripleSize, 0, kU16Max);
  if (!high) return std::unexpected(std::move(high).error());
  for (std::size_t axis = 0; axis < kTripleSize; ++axis) {
    part.rotation_high.at(axis) = static_cast<std::uint16_t>((*high)[axis]);
  }
  return part;
}

[[nodiscard]] JsonDocument TextureImportJson(
    const RoomTextureEffectImport& part) {
  JsonDocument json{{"slot", part.slot}};
  if (part.needs_reset) json["needs_reset"] = *part.needs_reset;
  if (part.scroll_byte_13) json["byte_13"] = *part.scroll_byte_13;
  if (part.scroll_padding) {
    json["padding"] = JsonDocument::array();
    for (const std::uint8_t value : *part.scroll_padding) {
      json["padding"].push_back(value);
    }
  }
  if (part.hidden_corner) json["hidden_corner"] = UvJson(*part.hidden_corner);
  if (part.swing_angle) json["angle"] = *part.swing_angle;
  if (part.swing_velocity) json["velocity"] = *part.swing_velocity;
  if (part.band_cells) {
    json["band_cells"] = {{"frames", part.band_cells->frames},
                          {"columns", part.band_cells->columns}};
  }
  return json;
}

}  // namespace

std::expected<JsonDocument, std::string> RoomEffectsJson(
    const RoomEffects& effects, const RoomReferences& /*references*/) {
  if (auto valid = ValidateRoomEffects(effects, nullptr); !valid) {
    return std::unexpected(std::move(valid).error());
  }
  JsonDocument textures = JsonDocument::array();
  for (const RoomTextureEffect& effect : effects.texture_effects) {
    textures.push_back(TextureEffectJson(effect));
  }
  JsonDocument scripts = JsonDocument::array();
  for (const RoomEffectScript& script : effects.effect_scripts) {
    scripts.push_back(ScriptJson(script));
  }
  return JsonDocument{{"lighting", LightingJson(effects.lighting)},
                      {"texture_effects", std::move(textures)},
                      {"effect_scripts", std::move(scripts)}};
}

std::expected<RoomEffects, std::string> RoomEffectsOf(
    const JsonDocument& json, const RoomReferences& /*references*/,
    std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only =
          members.Only({"lighting", "texture_effects", "effect_scripts"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomEffects effects;
  auto lighting_json = members.Get("lighting");
  if (!lighting_json) return std::unexpected(std::move(lighting_json).error());
  auto lighting = LightingOf(**lighting_json, members.Where("lighting"));
  if (!lighting) return std::unexpected(std::move(lighting).error());
  effects.lighting = *std::move(lighting);
  auto textures =
      ListOf<RoomTextureEffect>(members, "texture_effects", TextureEffectOf);
  if (!textures) return std::unexpected(std::move(textures).error());
  effects.texture_effects = *std::move(textures);
  auto scripts = ListOf<RoomEffectScript>(members, "effect_scripts", ScriptOf);
  if (!scripts) return std::unexpected(std::move(scripts).error());
  effects.effect_scripts = *std::move(scripts);
  if (auto valid = ValidateRoomEffects(effects, nullptr); !valid) {
    return std::unexpected(std::format("{}: {}", where, valid.error()));
  }
  return effects;
}

JsonDocument RoomEffectsImportJson(const RoomEffectsImport& import) {
  JsonDocument tags = JsonDocument::array();
  for (const RoomLightingCornerTags& part : import.lighting_corner_tags) {
    tags.push_back({{"layer", kLayerNames.at(std::to_underlying(part.layer))},
                    {"triangle", part.triangle},
                    {"tags", JsonDocument::array(
                                 {part.tags[0], part.tags[1], part.tags[2]})}});
  }
  JsonDocument textures = JsonDocument::array();
  for (const RoomTextureEffectImport& part : import.texture_effects) {
    textures.push_back(TextureImportJson(part));
  }
  JsonDocument commands = JsonDocument::array();
  for (const RoomScriptCommandImport& part : import.script_commands) {
    commands.push_back(
        {{"script", part.script},
         {"command", part.command},
         {"rotation_high",
          JsonDocument::array({part.rotation_high[0], part.rotation_high[1],
                               part.rotation_high[2]})}});
  }
  JsonDocument json = JsonDocument::object();
  if (import.lighting_fallback_code) {
    json["lighting_fallback_code"] = *import.lighting_fallback_code;
  }
  json["lighting_corner_tags"] = std::move(tags);
  json["texture_effects"] = std::move(textures);
  json["script_commands"] = std::move(commands);
  return json;
}

std::expected<RoomEffectsImport, std::string> RoomEffectsImportOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only =
          members.Only({"lighting_fallback_code", "lighting_corner_tags",
                        "texture_effects", "script_commands"});
      !only) {
    return std::unexpected(std::move(only).error());
  }
  RoomEffectsImport import;
  if (members.Find("lighting_fallback_code") != nullptr) {
    auto code = members.Integer("lighting_fallback_code", 0, kU8Max);
    if (!code) return std::unexpected(std::move(code).error());
    import.lighting_fallback_code = static_cast<std::uint8_t>(*code);
  }
  auto tags = ListOf<RoomLightingCornerTags>(members, "lighting_corner_tags",
                                             CornerTagsOf);
  if (!tags) return std::unexpected(std::move(tags).error());
  import.lighting_corner_tags = *std::move(tags);
  auto textures = ListOf<RoomTextureEffectImport>(members, "texture_effects",
                                                  TextureImportOf);
  if (!textures) return std::unexpected(std::move(textures).error());
  import.texture_effects = *std::move(textures);
  auto commands = ListOf<RoomScriptCommandImport>(members, "script_commands",
                                                  ScriptImportOf);
  if (!commands) return std::unexpected(std::move(commands).error());
  import.script_commands = *std::move(commands);
  return import;
}

}  // namespace VS::Content
