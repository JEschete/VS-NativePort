#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {

using Json = JsonDocument;
template <class T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kEffectPackageSchemaId{
    "https://vs-nativeport/schemas/effects/effect-package.schema.json",
};
constexpr std::string_view kLabelPrefix = "label-";

// --- Field ranges

struct Limits {
  std::int64_t min = 0;
  std::int64_t max = 0;
};
[[nodiscard]] constexpr Limits Bits(unsigned width) {
  return {0, (std::int64_t{1} << width) - 1};
}
[[nodiscard]] constexpr Limits SignedBits(unsigned width) {
  const std::int64_t half = std::int64_t{1} << (width - 1);
  return {-half, half - 1};
}
constexpr Limits kDue = Bits(9);
constexpr Limits kNibble = Bits(4);
constexpr Limits kFiveBits = Bits(5);
constexpr Limits kSixBits = Bits(6);
constexpr Limits kSevenBits = Bits(7);
constexpr Limits kThreeBits = Bits(3);
constexpr Limits kMoveRange = SignedBits(14);
constexpr Limits kPageSlot{0, kEffectTexturePageSlots - 1};
constexpr Limits kPaletteSlot{0, kEffectPaletteRows - 1};
constexpr Limits kVramPage = kFiveBits;
constexpr Limits kVramX{0, 1008};
constexpr Limits kVramY{0, 511};
constexpr Limits kFrames{1, 255};

template <class T>
struct IsOptional : std::false_type {};
template <class T>
struct IsOptional<std::optional<T>> : std::true_type {};
template <class T>
struct IsVector : std::false_type {};
template <class T>
struct IsVector<std::vector<T>> : std::true_type {};
template <class T>
struct IsArray : std::false_type {};
template <class T, std::size_t N>
struct IsArray<std::array<T, N>> : std::true_type {};
template <class T>
struct IsVariant : std::false_type {};
template <class... T>
struct IsVariant<std::variant<T...>> : std::true_type {};

template <class T>
[[nodiscard]] constexpr Limits FieldLimits() {
  if constexpr (IsOptional<T>::value || IsVector<T>::value ||
                IsArray<T>::value) {
    return FieldLimits<typename T::value_type>();
  } else if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
    return {static_cast<std::int64_t>(std::numeric_limits<T>::min()),
            static_cast<std::int64_t>(std::numeric_limits<T>::max())};
  } else {
    return {};
  }
}

// --- Enumerations: written by name, read by name or number

template <class E>
struct EnumSpec;

template <>
struct EnumSpec<EffectTextureDepth> {
  static constexpr std::string_view kName = "texture_depth";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "indexed4"}, {1, "indexed8"}, {2, "direct16"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectBlend> {
  static constexpr std::string_view kName = "blend";
  static constexpr std::array<EnumValue, 4> kValues{
      {{0, "average"}, {1, "add"}, {2, "subtract"}, {3, "add_quarter"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectSoundSource> {
  static constexpr std::string_view kName = "sound_source";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "shared"}, {1, "room"}, {2, "package"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectSoundPosition> {
  static constexpr std::string_view kName = "sound_position";
  static constexpr std::array<EnumValue, 2> kValues{
      {{0, "centre"}, {1, "transform"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectVibrationAudience> {
  static constexpr std::string_view kName = "vibration_audience";
  static constexpr std::array<EnumValue, 4> kValues{
      {{0, "all"},
       {1, "source_is_player"},
       {2, "target_is_player"},
       {3, "any_target_is_player"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectColourTarget> {
  static constexpr std::string_view kName = "colour_target";
  static constexpr std::array<EnumValue, 5> kValues{{{0, "source"},
                                                     {1, "target"},
                                                     {2, "others"},
                                                     {3, "scene"},
                                                     {4, "background"}}};
  static constexpr std::int64_t kMax = 4;
};
template <>
struct EnumSpec<EffectParticleAnchor> {
  static constexpr std::string_view kName = "particle_anchor";
  static constexpr std::array<EnumValue, 4> kValues{{{0, "none"},
                                                     {1, "effect_origin"},
                                                     {2, "transform"},
                                                     {4, "parent_particle"}}};
  static constexpr std::int64_t kMax = 7;
};
template <>
struct EnumSpec<EffectSpawnShape> {
  static constexpr std::string_view kName = "spawn_shape";
  static constexpr std::array<EnumValue, 8> kValues{{{0, "sphere"},
                                                     {1, "box"},
                                                     {2, "cone"},
                                                     {3, "cylinder"},
                                                     {4, "disc"},
                                                     {5, "quadrilateral"},
                                                     {6, "polygon"},
                                                     {7, "unchanged"}}};
  static constexpr std::int64_t kMax = 7;
};
template <>
struct EnumSpec<EffectAttractionTarget> {
  static constexpr std::string_view kName = "attraction_target";
  static constexpr std::array<EnumValue, 4> kValues{
      {{0, "offset"}, {2, "clear"}, {3, "transform"}, {4, "keep"}}};
  static constexpr std::int64_t kMax = 7;
};
template <>
struct EnumSpec<EffectSpawnDistribution> {
  static constexpr std::string_view kName = "spawn_distribution";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "volume"}, {1, "surface"}, {2, "vertices"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectParticleDirection> {
  static constexpr std::string_view kName = "particle_direction";
  static constexpr std::array<EnumValue, 5> kValues{{{0, "directed"},
                                                     {1, "toward_origin"},
                                                     {2, "toward_source"},
                                                     {3, "toward_destination"},
                                                     {4, "actor_direction"}}};
  static constexpr std::int64_t kMax = 7;
};
template <>
struct EnumSpec<EffectAttachSource> {
  static constexpr std::string_view kName = "attach_source";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "attach_actor"}, {1, "emitter"}, {2, "receiver"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectTransformMotion> {
  static constexpr std::string_view kName = "transform_motion";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "none"}, {1, "linear"}, {2, "spline"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectTransformFacing> {
  static constexpr std::string_view kName = "transform_facing";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "none"}, {1, "saved_target"}, {2, "target"}}};
  static constexpr std::int64_t kMax = 3;
};
template <>
struct EnumSpec<EffectTransformEasing> {
  static constexpr std::string_view kName = "transform_easing";
  static constexpr std::array<EnumValue, 3> kValues{
      {{0, "linear"}, {1, "cosine"}, {2, "curve"}}};
  static constexpr std::int64_t kMax = 3;
};

template <class E>
concept NamedEnum = std::is_enum_v<E> && requires { EnumSpec<E>::kValues; };

template <NamedEnum E>
[[nodiscard]] Json EnumJson(E value) {
  const auto code = static_cast<std::int64_t>(value);
  for (const EnumValue& named : EnumSpec<E>::kValues) {
    if (named.code == code) return std::string(named.name);
  }
  return code;
}

template <NamedEnum E>
Result<void> EnumOf(const Json& json, const std::string& where, E& value) {
  if (json.is_string()) {
    const auto& name = json.get_ref<const std::string&>();
    for (const EnumValue& named : EnumSpec<E>::kValues) {
      if (named.name == name) {
        value = static_cast<E>(named.code);
        return {};
      }
    }
    return std::unexpected(
        std::format("{} '{}' is no {}", where, name, EnumSpec<E>::kName));
  }
  const std::optional<std::int64_t> number = JsonWholeNumber(json);
  if (!number || *number < 0 || *number > EnumSpec<E>::kMax) {
    return std::unexpected(
        std::format("{} must be a {} name or a number from 0 to {}", where,
                    EnumSpec<E>::kName, EnumSpec<E>::kMax));
  }
  value = static_cast<E>(*number);
  return {};
}

template <NamedEnum E>
[[nodiscard]] Json EnumRef(Json& defs) {
  const std::string name(EnumSpec<E>::kName);
  if (!defs.contains(name)) {
    Json names = Json::array();
    for (const EnumValue& named : EnumSpec<E>::kValues) {
      names.push_back(named.name);
    }
    Json named = Json::object();
    named["enum"] = std::move(names);
    Json number = Json::object();
    number["type"] = "integer";
    number["minimum"] = 0;
    number["maximum"] = EnumSpec<E>::kMax;
    defs[name] = Json::object();
    defs[name]["anyOf"] = Json::array({std::move(named), std::move(number)});
  }
  return Json{{"$ref", "#/$defs/" + name}};
}

// --- Structures: Struct<T>::Visit(v, s) names each field for the writer, the
// reader and the schema.

template <class T>
struct Struct;

template <class T>
concept Described = requires { Struct<T>::kName; };

template <class V>
struct VariantSpec;
template <>
struct VariantSpec<EffectSpriteStep> {
  static constexpr std::string_view kName = "sprite_step";
  static constexpr std::string_view kKey = "op";
};
template <>
struct VariantSpec<EffectTrack> {
  static constexpr std::string_view kName = "track";
  static constexpr std::string_view kKey = "type";
};
// Presence-keyed: the alternative whose Struct<A>::kKey member is present.
template <>
struct VariantSpec<EffectSpritePage> {
  static constexpr std::string_view kName = "sprite_page";
  static constexpr std::string_view kKey;
};
template <>
struct VariantSpec<EffectSpritePalette> {
  static constexpr std::string_view kName = "sprite_palette";
  static constexpr std::string_view kKey;
};

template <>
struct Struct<EffectAxes> {
  static constexpr std::string_view kName = "axes";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("x", s.x);
    v.Field("y", s.y);
    v.Field("z", s.z);
  }
};
template <>
struct Struct<EffectVectorRange> {
  static constexpr std::string_view kName = "vector_range";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("curve", s.curve);
    v.Field("x", s.axes.x);
    v.Field("y", s.axes.y);
    v.Field("z", s.axes.z);
  }
};
template <>
struct Struct<EffectScalarRange> {
  static constexpr std::string_view kName = "scalar_range";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("curve", s.curve);
    v.Field("value", s.value);
  }
};
template <>
struct Struct<EffectPairRange> {
  static constexpr std::string_view kName = "pair_range";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("curve", s.curve);
    v.Field("min", s.min);
    v.Field("max", s.max);
  }
};
template <>
struct Struct<EffectVectorPairRange> {
  static constexpr std::string_view kName = "vector_pair_range";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("curve", s.curve);
    v.Field("min", s.min);
    v.Field("max", s.max);
  }
};
template <>
struct Struct<EffectTexturePage> {
  static constexpr std::string_view kName = "texture_page";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("slot", s.slot, kPageSlot);
    v.Field("image", s.image);
  }
};
template <>
struct Struct<EffectPaletteBinding> {
  static constexpr std::string_view kName = "palette_binding";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("slot", s.slot, kPaletteSlot);
    v.Field("image", s.image);
  }
};
template <>
struct Struct<EffectTextureBinding> {
  static constexpr std::string_view kName = "texture_binding";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("pages", s.pages);
    v.Field("palette", s.palette);
  }
};
template <>
struct Struct<EffectImagePage> {
  static constexpr std::string_view kName = "image_page";
  static constexpr std::string_view kKey = "image";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("image", s.image);
  }
};
template <>
struct Struct<EffectVramPage> {
  static constexpr std::string_view kName = "vram_page";
  static constexpr std::string_view kKey = "vram_page";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("vram_page", s.vram_page, kVramPage);
  }
};
template <>
struct Struct<EffectImagePalette> {
  static constexpr std::string_view kName = "image_palette";
  static constexpr std::string_view kKey = "image";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("image", s.image);
    v.Field("row", s.row, kPaletteSlot);
    v.Field("entry", s.entry,
            Limits{0, std::numeric_limits<std::uint8_t>::max()});
  }
};
template <>
struct Struct<EffectVramPalette> {
  static constexpr std::string_view kName = "vram_palette";
  static constexpr std::string_view kKey = "vram_x";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("vram_x", s.vram_x, kVramX);
    v.Field("vram_y", s.vram_y, kVramY);
  }
};
template <>
struct Struct<EffectSprite> {
  static constexpr std::string_view kName = "sprite";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("page", s.page);
    v.Field("u", s.u);
    v.Field("v", s.v);
    v.Field("width", s.width);
    v.Field("height", s.height);
    v.Field("depth", s.depth);
    v.Field("semi_transparent", s.semi_transparent);
    v.Field("blend", s.blend);
    v.Field("palette", s.palette);
    v.Field("corners", s.corners);
  }
};
template <>
struct Struct<EffectSpriteFrame> {
  static constexpr std::string_view kName = "sprite_frame";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("first", s.first);
    v.Field("count", s.count);
  }
};
template <>
struct Struct<EffectSpriteChannel> {
  static constexpr std::string_view kName = "sprite_channel";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("frames", s.frames);
  }
};
template <>
struct Struct<EffectSprites> {
  static constexpr std::string_view kName = "sprites";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("channels", s.channels);
    v.Field("sprites", s.sprites);
  }
};
template <>
struct Struct<EffectShowFrame> {
  static constexpr std::string_view kName = "show_frame_step";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("frame", s.frame);
    v.Field("hold", s.hold);
    v.Field("depth", s.depth, kNibble);
  }
};
template <>
struct Struct<EffectMoveSprite> {
  static constexpr std::string_view kName = "move_step";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("x", s.x, kMoveRange);
    v.Field("y", s.y, kMoveRange);
  }
};
template <>
struct Struct<EffectRestartProgram> {
  static constexpr std::string_view kName = "restart_step";
  template <class V, class S>
  static void Visit(V& /*v*/, S& /*s*/) {}
};
template <>
struct Struct<EffectStopProgram> {
  static constexpr std::string_view kName = "stop_step";
  template <class V, class S>
  static void Visit(V& /*v*/, S& /*s*/) {}
};
template <>
struct Struct<EffectSpriteProgram> {
  static constexpr std::string_view kName = "sprite_program";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("steps", s.steps);
  }
};
template <>
struct Struct<EffectParticleKey> {
  static constexpr std::string_view kName = "particle_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due);
    v.Field("duration", s.duration);
    v.Field("variant", s.variant, kNibble);
    v.Field("particle", s.particle, kSixBits);
    v.Field("transparency", s.transparency, kSixBits);
  }
};
template <>
struct Struct<EffectSoundKey> {
  static constexpr std::string_view kName = "sound_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due, kDue);
    v.Field("sound", s.sound, kDue);
    v.Field("source", s.source);
    v.Field("position", s.position);
    v.Field("transform", s.transform, kSixBits);
  }
};
template <>
struct Struct<EffectChildKey> {
  static constexpr std::string_view kName = "child_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("actors", s.actors);
    v.Field("final_actor", s.final_actor);
    v.Field("frame", s.frame);
    v.Field("delay", s.delay);
  }
};
template <>
struct Struct<EffectRendererKey> {
  static constexpr std::string_view kName = "renderer_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due, kDue);
    v.Field("renderer", s.renderer, kThreeBits);
    v.Field("parameter", s.parameter);
  }
};
template <>
struct Struct<EffectVibrationKey> {
  static constexpr std::string_view kName = "vibration_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due, kDue);
    v.Field("pattern", s.pattern, kFiveBits);
    v.Field("audience", s.audience);
  }
};
template <>
struct Struct<EffectColourKey> {
  static constexpr std::string_view kName = "colour_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due);
    v.Field("duration", s.duration);
    v.Field("red", s.red);
    v.Field("green", s.green);
    v.Field("blue", s.blue);
    v.Field("mode", s.mode);
  }
};
template <>
struct Struct<EffectShakeKey> {
  static constexpr std::string_view kName = "shake_key";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("due", s.due, kDue);
    v.Field("channels", s.channels, kNibble);
    v.Field("curve", s.curve, kFiveBits);
    v.Field("amplitude", s.amplitude, kSevenBits);
    v.Field("step_uses_curve", s.step_uses_curve);
    v.Field("step", s.step, kSevenBits);
    v.Field("random_uses_curve", s.random_uses_curve);
    v.Field("random", s.random, kSevenBits);
  }
};
template <>
struct Struct<EffectParticleTrack> {
  static constexpr std::string_view kName = "particle_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectSoundTrack> {
  static constexpr std::string_view kName = "sound_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectChildTrack> {
  static constexpr std::string_view kName = "child_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("key", s.key);
  }
};
template <>
struct Struct<EffectRendererTrack> {
  static constexpr std::string_view kName = "renderer_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectVibrationTrack> {
  static constexpr std::string_view kName = "vibration_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectColourTrack> {
  static constexpr std::string_view kName = "colour_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("target", s.target);
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectActionTrack> {
  static constexpr std::string_view kName = "action_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectShakeTrack> {
  static constexpr std::string_view kName = "shake_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("keys", s.keys);
  }
};
template <>
struct Struct<EffectIdleTrack> {
  static constexpr std::string_view kName = "idle_track";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("kind", s.kind);
    v.Field("key_count", s.key_count);
  }
};
template <>
struct Struct<EffectTimeline> {
  static constexpr std::string_view kName = "timeline";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("tracks", s.tracks);
  }
};
template <>
struct Struct<EffectParticle> {
  static constexpr std::string_view kName = "particle";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("sprite_program", s.sprite_program);
    v.Field("sprite_channel", s.sprite_channel);
    v.Field("end_particle", s.end_particle);
    v.Field("tick_particle", s.tick_particle);
    v.Field("anchor", s.anchor);
    v.Field("shape", s.shape);
    v.Field("attraction_target", s.attraction_target);
    v.Field("distribution", s.distribution);
    v.Field("direction_mode", s.direction_mode);
    v.Field("follow_velocity", s.follow_velocity);
    v.Field("effect_view", s.effect_view);
    v.Field("rotate_spawn_offsets", s.rotate_spawn_offsets);
    v.Field("cull_below", s.cull_below);
    v.Field("transparency", s.transparency, kSixBits);
    VisitRanges(v, s);
    v.Field("red_curve", s.red_curve);
    v.Field("green_curve", s.green_curve);
    v.Field("blue_curve", s.blue_curve);
    v.Field("transform", s.transform);
    v.Field("attraction_transform", s.attraction_transform);
    v.Field("ring_segments", s.ring_segments);
    v.Field("ring_positions", s.ring_positions);
  }
  template <class V, class S>
  static void VisitRanges(V& v, S& s) {
    v.Field("position", s.position);
    v.Field("extent", s.extent);
    v.Field("inner_extent", s.inner_extent);
    v.Field("direction", s.direction);
    v.Field("direction_jitter", s.direction_jitter);
    v.Field("force", s.force);
    v.Field("acceleration", s.acceleration);
    v.Field("attraction_offset", s.attraction_offset);
    v.Field("attraction_jitter", s.attraction_jitter);
    v.Field("attraction", s.attraction);
    v.Field("mass", s.mass);
    v.Field("gravity_scale", s.gravity_scale);
    v.Field("speed", s.speed);
    v.Field("lifetime", s.lifetime);
    v.Field("count", s.count);
    v.Field("interval", s.interval);
  }
};
template <>
struct Struct<EffectParameters> {
  static constexpr std::string_view kName = "parameters";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("gravity", s.gravity);
    v.Field("drag", s.drag);
    v.Field("track_count", s.track_count);
    v.Field("timeline_map", s.timeline_map);
    v.Field("transform_count", s.transform_count);
  }
};
template <>
struct Struct<EffectTransform> {
  static constexpr std::string_view kName = "transform";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("animated", s.animated);
    v.Field("attached", s.attached);
    v.Field("keep_endpoint_bone", s.keep_endpoint_bone);
    v.Field("attach_source", s.attach_source);
    v.Field("track_attachment", s.track_attachment);
    v.Field("absolute", s.absolute);
    v.Field("targeted", s.targeted);
    v.Field("track_target", s.track_target);
    v.Field("keep_target_bone", s.keep_target_bone);
    v.Field("target_source", s.target_source);
    v.Field("motion", s.motion);
    v.Field("facing", s.facing);
    v.Field("attach_actor", s.attach_actor);
    v.Field("attach_bone", s.attach_bone);
    v.Field("target_actor", s.target_actor, kFiveBits);
    v.Field("target_bone", s.target_bone);
    v.Field("easing", s.easing);
    v.Field("from_saved_target", s.from_saved_target);
    v.Field("motion_curve", s.motion_curve);
    v.Field("steps", s.steps);
    v.Field("radius", s.radius, kNibble);
    v.Field("radius_jitter", s.radius_jitter, kNibble);
    v.Field("angle", s.angle, kNibble);
    v.Field("angle_jitter", s.angle_jitter, kNibble);
    v.Field("control_depth1", s.control_depth1, kNibble);
    v.Field("control_depth2", s.control_depth2, kNibble);
    v.Field("rotation_x", s.rotation_x);
    v.Field("rotation_y", s.rotation_y);
    v.Field("rotation_z", s.rotation_z);
    v.Field("rotation", s.rotation);
    v.Field("translation", s.translation);
    v.Field("scale", s.scale);
  }
};
template <>
struct Struct<EffectVibrationStep> {
  static constexpr std::string_view kName = "vibration_step";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("frames", s.frames, kFrames);
    v.Field("level", s.level);
  }
};
template <>
struct Struct<EffectVibrationEnvelope> {
  static constexpr std::string_view kName = "vibration_envelope";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("steps", s.steps);
    v.Field("end_level", s.end_level);
  }
};
template <>
struct Struct<EffectVibrationPattern> {
  static constexpr std::string_view kName = "vibration_pattern";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("small_motor", s.small_motor);
    v.Field("large_motor", s.large_motor);
  }
};
template <>
struct Struct<EffectPackage> {
  static constexpr std::string_view kName = "effect_package";
  template <class V, class S>
  static void Visit(V& v, S& s) {
    v.Field("texture_binding", s.texture_binding);
    v.Field("behaviors", s.behaviors);
    v.Field("sprites", s.sprites);
    v.Field("sprite_programs", s.sprite_programs);
    v.Field("timelines", s.timelines);
    v.Field("curves", s.curves);
    v.Field("particles", s.particles);
    v.Field("script", s.script);
    v.Field("parameters", s.parameters);
    v.Field("transforms", s.transforms);
    v.Field("vibrations", s.vibrations);
    v.Field("sound_programs", s.sound_programs);
    v.Field("audio_stream", s.audio_stream);
    v.Field("dangling_references", s.dangling_references);
  }
};

// --- Writing

template <class T>
[[nodiscard]] Json ToJson(const T& value);

class Writer {
 public:
  explicit Writer(Json json) : json_(std::move(json)) {}
  template <class F>
  void Field(std::string_view name, const F& value,
             std::optional<Limits> /*limits*/ = std::nullopt) {
    json_[std::string(name)] = ToJson(value);
  }
  [[nodiscard]] Json Take() { return std::move(json_); }

 private:
  Json json_;
};

template <class T>
[[nodiscard]] Json StructJson(const T& value, Json json = Json::object()) {
  Writer writer(std::move(json));
  Struct<T>::Visit(writer, value);
  return writer.Take();
}

[[nodiscard]] std::string Label(std::uint32_t index) {
  return std::format("{}{}", kLabelPrefix, index);
}

[[nodiscard]] bool IsTarget(EffectOperandRole role) {
  return role == EffectOperandRole::kTarget;
}

[[nodiscard]] Json OperandJson(const EffectOperandSpec& field,
                               std::uint32_t value) {
  switch (field.role) {
    case EffectOperandRole::kTarget:
      return Label(value);
    case EffectOperandRole::kCurve:
      return value == 0 ? Json(nullptr) : Json(value - 1);
    default:
      return value;
  }
}

[[nodiscard]] Json ScriptJson(const std::vector<EffectInstruction>& script) {
  std::set<std::uint32_t> targeted;
  for (const EffectInstruction& instruction : script) {
    const EffectOpcodeSpec* spec = FindEffectOpcode(instruction.opcode);
    if (spec == nullptr) continue;
    for (std::size_t index = 0; index < spec->operands.size(); ++index) {
      if (IsTarget(spec->operands[index].role)) {
        targeted.insert(instruction.operands.at(index));
      }
    }
  }
  Json list = Json::array();
  for (std::size_t index = 0; index < script.size(); ++index) {
    const EffectInstruction& instruction = script[index];
    const EffectOpcodeSpec* spec = FindEffectOpcode(instruction.opcode);
    Json entry = Json::object();
    if (targeted.contains(static_cast<std::uint32_t>(index))) {
      entry["label"] = Label(static_cast<std::uint32_t>(index));
    }
    entry["op"] = spec != nullptr ? spec->name : "invalid";
    if (spec == nullptr || spec->name == "invalid") {
      entry["code"] = instruction.opcode;
      list.push_back(std::move(entry));
      continue;
    }
    for (std::size_t operand = 0; operand < spec->operands.size(); ++operand) {
      const EffectOperandSpec& field = spec->operands[operand];
      if (field.role == EffectOperandRole::kFixedTarget) continue;
      entry[std::string(field.name)] =
          OperandJson(field, instruction.operands.at(operand));
    }
    list.push_back(std::move(entry));
  }
  return list;
}

[[nodiscard]] Json ActionKeyJson(const EffectActionKey& key) {
  Json json = Json::object();
  json["due"] = key.due;
  const EffectActionCommandSpec* spec = FindEffectActionCommand(key.command);
  if (spec == nullptr) {
    json["command"] = key.command;
    return json;
  }
  json["command"] = spec->name;
  for (std::size_t index = 0; index < spec->OperandCount(); ++index) {
    json[std::string(spec->operands.at(index))] = key.operands.at(index);
  }
  return json;
}

[[nodiscard]] Json HexJson(const std::vector<std::byte>& bytes) {
  std::string text;
  text.reserve(bytes.size() * 2);
  for (const std::byte value : bytes) {
    text += std::format("{:02x}", std::to_integer<unsigned>(value));
  }
  return text;
}

template <class V>
[[nodiscard]] Json VariantJson(const V& value) {
  return std::visit(
      [](const auto& alternative) {
        using A = std::decay_t<decltype(alternative)>;
        Json json = Json::object();
        if constexpr (!VariantSpec<V>::kKey.empty()) {
          json[std::string(VariantSpec<V>::kKey)] = A::kTag;
        }
        return StructJson(alternative, std::move(json));
      },
      value);
}

template <class T>
Json ToJson(const T& value) {
  if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>) {
    return value;
  } else if constexpr (NamedEnum<T>) {
    return EnumJson(value);
  } else if constexpr (std::is_integral_v<T>) {
    return static_cast<std::int64_t>(value);
  } else if constexpr (std::is_same_v<T, std::vector<std::byte>>) {
    return HexJson(value);
  } else if constexpr (std::is_same_v<T, std::vector<EffectInstruction>>) {
    return ScriptJson(value);
  } else if constexpr (std::is_same_v<T, EffectActionKey>) {
    return ActionKeyJson(value);
  } else if constexpr (IsOptional<T>::value) {
    return value ? ToJson(*value) : Json(nullptr);
  } else if constexpr (IsVector<T>::value || IsArray<T>::value) {
    Json list = Json::array();
    for (const auto& entry : value) list.push_back(ToJson(entry));
    return list;
  } else if constexpr (IsVariant<T>::value) {
    return VariantJson(value);
  } else {
    static_assert(Described<T>, "a field type the effect JSON has no form for");
    return StructJson(value);
  }
}

// --- Reading

template <class T>
Result<void> FromJson(const Json& json, const std::string& where, T& value,
                      Limits limits);

class Reader {
 public:
  explicit Reader(const JsonMembers& members) : members_(members) {}
  void Allow(std::string_view key) { keys_.push_back(key); }
  template <class F>
  void Field(std::string_view name, F& value,
             std::optional<Limits> limits = std::nullopt) {
    keys_.push_back(name);
    if (error_) return;
    auto found = members_.Get(name);
    if (!found) {
      error_ = found.error();
      return;
    }
    if (auto read = FromJson(**found, members_.Where(name), value,
                             limits.value_or(FieldLimits<F>()));
        !read) {
      error_ = read.error();
    }
  }
  [[nodiscard]] Result<void> Finish() const {
    if (auto only = members_.Only(std::span<const std::string_view>(keys_));
        !only) {
      return only;
    }
    if (error_) return std::unexpected(*error_);
    return {};
  }

 private:
  const JsonMembers& members_;
  std::vector<std::string_view> keys_;
  std::optional<std::string> error_;
};

template <class T>
Result<void> StructOf(const Json& json, const std::string& where, T& value,
                      std::string_view tag_key = {}) {
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const JsonMembers members(json, where);
  Reader reader(members);
  if (!tag_key.empty()) reader.Allow(tag_key);
  Struct<T>::Visit(reader, value);
  return reader.Finish();
}

template <class A, class V>
void AlternativeOf(const Json& json, const std::string& where,
                   std::string_view tag, V& value,
                   std::optional<Result<void>>& read) {
  constexpr std::string_view kKey = VariantSpec<V>::kKey;
  if (read) return;
  if constexpr (!kKey.empty()) {
    if (tag != A::kTag) return;
  } else {
    if (!json.contains(std::string(Struct<A>::kKey))) return;
  }
  A alternative{};
  read = StructOf(json, where, alternative, kKey);
  if (*read) value = std::move(alternative);
}

template <class V>
Result<void> VariantOf(const Json& json, const std::string& where, V& value) {
  constexpr std::string_view kKey = VariantSpec<V>::kKey;
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  std::string tag;
  if constexpr (!kKey.empty()) {
    const JsonMembers members(json, where);
    auto named = members.String(kKey);
    if (!named) return std::unexpected(named.error());
    tag = std::move(*named);
  }
  std::optional<Result<void>> read;
  [&]<std::size_t... I>(std::index_sequence<I...>) {
    (AlternativeOf<std::variant_alternative_t<I, V>>(json, where, tag, value,
                                                     read),
     ...);
  }(std::make_index_sequence<std::variant_size_v<V>>{});
  if (!read) {
    return std::unexpected(
        kKey.empty()
            ? std::format("{} matches no {}", where, VariantSpec<V>::kName)
            : std::format("{} {} '{}' is no {}", where, kKey, tag,
                          VariantSpec<V>::kName));
  }
  return *read;
}

Result<void> HexOf(const Json& json, const std::string& where,
                   std::vector<std::byte>& bytes) {
  const auto error = [&] {
    return std::unexpected(std::format(
        "{} must be a string of lowercase hexadecimal byte pairs", where));
  };
  if (!json.is_string()) return error();
  const auto& text = json.get_ref<const std::string&>();
  if (text.size() % 2 != 0) return error();
  bytes.clear();
  constexpr int kHexBase = 16;
  for (std::size_t at = 0; at < text.size(); at += 2) {
    unsigned value = 0;
    const char* first = text.data() + at;
    const auto [end, code] = std::from_chars(first, first + 2, value, kHexBase);
    if (code != std::errc() || end != first + 2 ||
        std::any_of(first, first + 2,
                    [](char c) { return c >= 'A' && c <= 'F'; })) {
      return error();
    }
    bytes.push_back(static_cast<std::byte>(value));
  }
  return {};
}

using Labels = std::map<std::string, std::uint32_t, std::less<>>;

Result<std::uint32_t> OperandOf(const JsonMembers& members,
                                const EffectOperandSpec& field,
                                const Labels& labels) {
  const std::int64_t limit = Bits(field.width).max;
  switch (field.role) {
    case EffectOperandRole::kTarget: {
      auto label = members.String(field.name);
      if (!label) return std::unexpected(label.error());
      const auto found = labels.find(*label);
      if (found == labels.end()) {
        return std::unexpected(std::format("{} names no label '{}'",
                                           members.Where(field.name), *label));
      }
      return found->second;
    }
    case EffectOperandRole::kCurve: {
      auto curve = members.Get(field.name);
      if (!curve) return std::unexpected(curve.error());
      if ((*curve)->is_null()) return 0U;
      auto index =
          members.Unsigned(field.name, static_cast<std::uint64_t>(limit - 1));
      if (!index) return std::unexpected(index.error());
      return static_cast<std::uint32_t>(*index + 1);
    }
    default: {
      auto value =
          members.Unsigned(field.name, static_cast<std::uint64_t>(limit));
      if (!value) return std::unexpected(value.error());
      return static_cast<std::uint32_t>(*value);
    }
  }
}

Result<EffectInstruction> InstructionOf(const Json& json,
                                        const std::string& where,
                                        const Labels& labels) {
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const JsonMembers members(json, where);
  auto op = members.String("op");
  if (!op) return std::unexpected(op.error());
  std::vector<std::string_view> keys{"label", "op"};
  EffectInstruction instruction;
  const EffectOpcodeSpec* spec = nullptr;
  if (*op == "invalid") {
    keys.emplace_back("code");
    auto code = members.Unsigned("code", kEffectOpcodeLimit - 1);
    if (!code) return std::unexpected(code.error());
    spec = FindEffectOpcode(static_cast<std::uint8_t>(*code));
    if (spec == nullptr || spec->name != "invalid") {
      return std::unexpected(std::format("{} is opcode {}; write it by name",
                                         members.Where("code"), *code));
    }
    instruction.opcode = static_cast<std::uint8_t>(*code);
  } else {
    spec = FindEffectOpcode(*op);
    if (spec == nullptr) {
      return std::unexpected(
          std::format("{} '{}' is no effect opcode", members.Where("op"), *op));
    }
    instruction.opcode = spec->opcode;
  }
  for (std::size_t index = 0; index < spec->operands.size(); ++index) {
    const EffectOperandSpec& field = spec->operands[index];
    if (field.role == EffectOperandRole::kFixedTarget) continue;
    keys.push_back(field.name);
    auto value = OperandOf(members, field, labels);
    if (!value) return std::unexpected(value.error());
    instruction.operands.at(index) = *value;
  }
  if (auto only = members.Only(std::span<const std::string_view>(keys));
      !only) {
    return std::unexpected(only.error());
  }
  return instruction;
}

Result<Labels> LabelsOf(const Json& json, const std::string& where) {
  Labels labels;
  for (std::size_t index = 0; index < json.size(); ++index) {
    const Json& entry = json[index];
    if (!entry.is_object() || !entry.contains("label")) continue;
    const Json& label = entry["label"];
    const std::string at = std::format("{}[{}].label", where, index);
    if (!label.is_string() || label.get_ref<const std::string&>().empty()) {
      return std::unexpected(std::format("{} must be a name", at));
    }
    if (!labels
             .emplace(label.get<std::string>(),
                      static_cast<std::uint32_t>(index))
             .second) {
      return std::unexpected(
          std::format("{} repeats label '{}'", at, label.get<std::string>()));
    }
  }
  return labels;
}

// Opcode 7 loops to the instruction at byte 0xB7.
Result<void> FixLoopTargets(std::vector<EffectInstruction>& script,
                            const std::string& where) {
  std::optional<std::uint32_t> loop;
  std::size_t at = 0;
  for (std::size_t index = 0; index < script.size(); ++index) {
    const EffectOpcodeSpec* spec = FindEffectOpcode(script[index].opcode);
    if (spec == nullptr) {
      return std::unexpected(std::format("{}[{}] has no opcode {}", where,
                                         index, script[index].opcode));
    }
    if (at == kEffectFixedLoopOffset) loop = static_cast<std::uint32_t>(index);
    at += spec->bytes;
  }
  for (std::size_t index = 0; index < script.size(); ++index) {
    const EffectOpcodeSpec* spec = FindEffectOpcode(script[index].opcode);
    if (spec == nullptr) continue;
    for (std::size_t operand = 0; operand < spec->operands.size(); ++operand) {
      if (spec->operands[operand].role != EffectOperandRole::kFixedTarget) {
        continue;
      }
      if (!loop) {
        return std::unexpected(std::format(
            "{}[{}]: {} loops to the instruction at byte {:#x}, and none "
            "starts there",
            where, index, spec->name, kEffectFixedLoopOffset));
      }
      script[index].operands.at(operand) = *loop;
    }
  }
  return {};
}

Result<void> ScriptOf(const Json& json, const std::string& where,
                      std::vector<EffectInstruction>& script) {
  if (!json.is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  auto labels = LabelsOf(json, where);
  if (!labels) return std::unexpected(labels.error());
  script.clear();
  for (std::size_t index = 0; index < json.size(); ++index) {
    auto instruction = InstructionOf(
        json[index], std::format("{}[{}]", where, index), *labels);
    if (!instruction) return std::unexpected(instruction.error());
    script.push_back(*instruction);
  }
  return FixLoopTargets(script, where);
}

Result<void> ActionKeyOf(const Json& json, const std::string& where,
                         EffectActionKey& key) {
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const JsonMembers members(json, where);
  std::vector<std::string_view> keys{"due", "command"};
  auto due = members.Unsigned("due", static_cast<std::uint64_t>(kDue.max));
  if (!due) return std::unexpected(due.error());
  key = {.due = static_cast<std::uint16_t>(*due)};
  auto command = members.Get("command");
  if (!command) return std::unexpected(command.error());
  const EffectActionCommandSpec* spec = nullptr;
  if ((*command)->is_string()) {
    spec = FindEffectActionCommand((*command)->get<std::string>());
    if (spec == nullptr) {
      return std::unexpected(std::format("{} '{}' is no action command",
                                         members.Where("command"),
                                         (*command)->get<std::string>()));
    }
    key.command = spec->command;
  } else {
    const std::optional<std::int64_t> number = JsonWholeNumber(**command);
    if (!number || *number < kEffectActionCommands ||
        *number > kEffectActionCommandLimit) {
      return std::unexpected(
          std::format("{} must be a command name or a number from {} to {}",
                      members.Where("command"), kEffectActionCommands,
                      kEffectActionCommandLimit));
    }
    key.command = static_cast<std::uint8_t>(*number);
  }
  for (std::size_t index = 0; spec != nullptr && index < spec->OperandCount();
       ++index) {
    const std::string_view name = spec->operands.at(index);
    keys.push_back(name);
    auto value =
        members.Unsigned(name, std::numeric_limits<std::uint8_t>::max());
    if (!value) return std::unexpected(value.error());
    key.operands.at(index) = static_cast<std::uint8_t>(*value);
  }
  return members.Only(std::span<const std::string_view>(keys));
}

template <class T>
Result<void> ScalarOf(const Json& json, const std::string& where, T& value,
                      Limits limits) {
  if constexpr (std::is_same_v<T, bool>) {
    if (!json.is_boolean()) {
      return std::unexpected(std::format("{} must be true or false", where));
    }
    value = json.get<bool>();
  } else if constexpr (std::is_integral_v<T>) {
    const std::optional<std::int64_t> number = JsonWholeNumber(json);
    if (!number || *number < limits.min || *number > limits.max) {
      return std::unexpected(
          std::format("{} must be a whole number from {} to {}", where,
                      limits.min, limits.max));
    }
    value = static_cast<T>(*number);
  } else {
    static_assert(std::is_same_v<T, std::string>);
    if (!json.is_string()) {
      return std::unexpected(std::format("{} must be a string", where));
    }
    value = json.get<std::string>();
  }
  return {};
}

template <class T>
Result<void> OptionalOf(const Json& json, const std::string& where, T& value,
                        Limits limits) {
  if (json.is_null()) {
    value.reset();
    return {};
  }
  typename T::value_type inner{};
  if (auto read = FromJson(json, where, inner, limits); !read) {
    return read;
  }
  value = std::move(inner);
  return {};
}

template <class T>
Result<void> ListOf(const Json& json, const std::string& where, T& value,
                    Limits limits) {
  if constexpr (IsVector<T>::value) {
    if (!json.is_array()) {
      return std::unexpected(std::format("{} must be an array", where));
    }
    value.clear();
    for (std::size_t index = 0; index < json.size(); ++index) {
      typename T::value_type entry{};
      if (auto read = FromJson(json[index], std::format("{}[{}]", where, index),
                               entry, limits);
          !read) {
        return read;
      }
      value.push_back(std::move(entry));
    }
  } else {
    if (!json.is_array() || json.size() != value.size()) {
      return std::unexpected(
          std::format("{} must be an array of {}", where, value.size()));
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
      if (auto read = FromJson(json[index], std::format("{}[{}]", where, index),
                               value.at(index), limits);
          !read) {
        return read;
      }
    }
  }
  return {};
}

template <class T>
Result<void> FromJson(const Json& json, const std::string& where, T& value,
                      Limits limits) {
  if constexpr (std::is_same_v<T, bool> || std::is_integral_v<T> ||
                std::is_same_v<T, std::string>) {
    return ScalarOf(json, where, value, limits);
  } else if constexpr (NamedEnum<T>) {
    return EnumOf(json, where, value);
  } else if constexpr (std::is_same_v<T, std::vector<std::byte>>) {
    return HexOf(json, where, value);
  } else if constexpr (std::is_same_v<T, std::vector<EffectInstruction>>) {
    return ScriptOf(json, where, value);
  } else if constexpr (std::is_same_v<T, EffectActionKey>) {
    return ActionKeyOf(json, where, value);
  } else if constexpr (IsOptional<T>::value) {
    return OptionalOf(json, where, value, limits);
  } else if constexpr (IsVector<T>::value || IsArray<T>::value) {
    return ListOf(json, where, value, limits);
  } else if constexpr (IsVariant<T>::value) {
    return VariantOf(json, where, value);
  } else {
    static_assert(Described<T>, "a field type the effect JSON has no form for");
    return StructOf(json, where, value);
  }
}

// --- Schema

template <class T>
[[nodiscard]] Json SchemaOf(Json& defs, Limits limits);

[[nodiscard]] Json Ref(std::string_view name) {
  return Json{{"$ref", std::format("#/$defs/{}", name)}};
}

[[nodiscard]] Json IntegerSchema(Limits limits) {
  Json schema = Json::object();
  schema["type"] = "integer";
  schema["minimum"] = limits.min;
  schema["maximum"] = limits.max;
  return schema;
}

[[nodiscard]] Json ObjectSchema(Json properties, Json required) {
  Json schema = Json::object();
  schema["type"] = "object";
  schema["additionalProperties"] = false;
  schema["required"] = std::move(required);
  schema["properties"] = std::move(properties);
  return schema;
}

class SchemaWriter {
 public:
  SchemaWriter(Json& defs, Json properties, Json required)
      : defs_(defs),
        properties_(std::move(properties)),
        required_(std::move(required)) {}
  template <class F>
  void Field(std::string_view name, const F& /*value*/,
             std::optional<Limits> limits = std::nullopt) {
    properties_[std::string(name)] =
        SchemaOf<F>(defs_, limits.value_or(FieldLimits<F>()));
    required_.push_back(name);
  }
  [[nodiscard]] Json Take() {
    return ObjectSchema(std::move(properties_), std::move(required_));
  }

 private:
  Json& defs_;
  Json properties_;
  Json required_;
};

template <class T>
[[nodiscard]] Json StructRef(Json& defs, std::string_view tag_key = {},
                             std::string_view tag = {}) {
  const std::string name(Struct<T>::kName);
  if (!defs.contains(name)) {
    Json properties = Json::object();
    Json required = Json::array();
    if (!tag_key.empty()) {
      properties[std::string(tag_key)] = Json{{"const", tag}};
      required.push_back(tag_key);
    }
    const T sample{};
    SchemaWriter writer(defs, std::move(properties), std::move(required));
    Struct<T>::Visit(writer, sample);
    Json schema = writer.Take();
    defs[name] = std::move(schema);
  }
  return Ref(name);
}

template <class V>
[[nodiscard]] Json VariantRef(Json& defs) {
  const std::string name(VariantSpec<V>::kName);
  if (!defs.contains(name)) {
    Json options = Json::array();
    [&]<std::size_t... I>(std::index_sequence<I...>) {
      (
          [&] {
            using A = std::variant_alternative_t<I, V>;
            if constexpr (VariantSpec<V>::kKey.empty()) {
              options.push_back(StructRef<A>(defs));
            } else {
              options.push_back(
                  StructRef<A>(defs, VariantSpec<V>::kKey, A::kTag));
            }
          }(),
          ...);
    }(std::make_index_sequence<std::variant_size_v<V>>{});
    defs[name] = Json{{"oneOf", std::move(options)}};
  }
  return Ref(name);
}

[[nodiscard]] Json OperandSchema(const EffectOperandSpec& field) {
  switch (field.role) {
    case EffectOperandRole::kTarget:
      return Ref("label");
    case EffectOperandRole::kCurve: {
      Json schema = Json::object();
      schema["anyOf"] =
          Json::array({Json{{"type", "null"}},
                       IntegerSchema({0, Bits(field.width).max - 1})});
      return schema;
    }
    default:
      return IntegerSchema(Bits(field.width));
  }
}

[[nodiscard]] Json ScriptRef(Json& defs) {
  if (!defs.contains("instruction")) {
    Json options = Json::array();
    std::vector<std::uint8_t> invalid;
    for (std::uint8_t code = 0; code < kEffectOpcodeLimit; ++code) {
      const EffectOpcodeSpec* spec = FindEffectOpcode(code);
      if (spec == nullptr) continue;
      if (spec->name == "invalid") {
        invalid.push_back(code);
        continue;
      }
      Json properties = Json::object();
      properties["label"] = Ref("label");
      properties["op"] = Json{{"const", spec->name}};
      Json required = Json::array({"op"});
      for (const EffectOperandSpec& field : spec->operands) {
        if (field.role == EffectOperandRole::kFixedTarget) continue;
        properties[std::string(field.name)] = OperandSchema(field);
        required.push_back(field.name);
      }
      options.push_back(
          ObjectSchema(std::move(properties), std::move(required)));
    }
    Json properties = Json::object();
    properties["label"] = Ref("label");
    properties["op"] = Json{{"const", "invalid"}};
    properties["code"] = Json{{"enum", invalid}};
    options.push_back(
        ObjectSchema(std::move(properties), Json::array({"op", "code"})));
    defs["instruction"] = Json{{"oneOf", std::move(options)}};
  }
  Json schema = Json::object();
  schema["type"] = "array";
  schema["items"] = Ref("instruction");
  return schema;
}

[[nodiscard]] Json ActionKeyRef(Json& defs) {
  if (!defs.contains("action_key")) {
    Json options = Json::array();
    for (std::uint8_t command = 0; command < kEffectActionCommands; ++command) {
      const EffectActionCommandSpec* spec = FindEffectActionCommand(command);
      if (spec == nullptr) continue;
      Json properties = Json::object();
      properties["due"] = IntegerSchema(kDue);
      properties["command"] = Json{{"const", spec->name}};
      Json required = Json::array({"due", "command"});
      for (std::size_t index = 0; index < spec->OperandCount(); ++index) {
        properties[std::string(spec->operands.at(index))] =
            IntegerSchema(FieldLimits<std::uint8_t>());
        required.push_back(spec->operands.at(index));
      }
      options.push_back(
          ObjectSchema(std::move(properties), std::move(required)));
    }
    Json properties = Json::object();
    properties["due"] = IntegerSchema(kDue);
    properties["command"] =
        IntegerSchema({kEffectActionCommands, kEffectActionCommandLimit});
    options.push_back(
        ObjectSchema(std::move(properties), Json::array({"due", "command"})));
    defs["action_key"] = Json{{"oneOf", std::move(options)}};
  }
  return Ref("action_key");
}

template <class T>
Json SchemaOf(Json& defs, Limits limits) {
  if constexpr (std::is_same_v<T, bool>) {
    return Json{{"type", "boolean"}};
  } else if constexpr (NamedEnum<T>) {
    return EnumRef<T>(defs);
  } else if constexpr (std::is_integral_v<T>) {
    return IntegerSchema(limits);
  } else if constexpr (std::is_same_v<T, std::string>) {
    return Json{{"type", "string"}, {"minLength", 1}};
  } else if constexpr (std::is_same_v<T, std::vector<std::byte>>) {
    return Json{{"type", "string"}, {"pattern", "^([0-9a-f]{2})*$"}};
  } else if constexpr (std::is_same_v<T, std::vector<EffectInstruction>>) {
    return ScriptRef(defs);
  } else if constexpr (std::is_same_v<T, EffectActionKey>) {
    return ActionKeyRef(defs);
  } else if constexpr (IsOptional<T>::value) {
    Json schema = Json::object();
    schema["anyOf"] =
        Json::array({Json{{"type", "null"}},
                     SchemaOf<typename T::value_type>(defs, limits)});
    return schema;
  } else if constexpr (IsVector<T>::value || IsArray<T>::value) {
    Json schema = Json::object();
    schema["type"] = "array";
    if constexpr (IsArray<T>::value) {
      schema["minItems"] = std::tuple_size_v<T>;
      schema["maxItems"] = std::tuple_size_v<T>;
    }
    schema["items"] = SchemaOf<typename T::value_type>(defs, limits);
    return schema;
  } else if constexpr (IsVariant<T>::value) {
    return VariantRef<T>(defs);
  } else {
    static_assert(Described<T>, "a field type the effect JSON has no form for");
    return StructRef<T>(defs);
  }
}

// --- Import

[[nodiscard]] Json ImportJson(const EffectPackageImport& import) {
  Json sizes = Json::array();
  for (const EffectBlockSize& size : import.block_sizes) {
    sizes.push_back(Json::array({size.type, size.bytes}));
  }
  Json patches = Json::array();
  for (const EffectBytePatch& patch : import.patches) {
    patches.push_back(Json::array({patch.offset, patch.bits}));
  }
  Json json = Json::object();
  json["bytes"] = import.bytes;
  json["block_sizes"] = std::move(sizes);
  json["patches"] = std::move(patches);
  return json;
}

// [a, b] pairs of whole numbers up to `first_max` and `second_max`.
Result<std::vector<std::pair<std::uint32_t, std::uint32_t>>> PairsOf(
    const JsonMembers& members, std::string_view key, std::int64_t first_max,
    std::int64_t second_max) {
  auto list = members.Get(key);
  if (!list) return std::unexpected(list.error());
  if (!(*list)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const Json& entry = (**list)[index];
    const std::optional<std::int64_t> first =
        entry.is_array() && entry.size() == 2 ? JsonWholeNumber(entry[0])
                                              : std::nullopt;
    const std::optional<std::int64_t> second =
        first ? JsonWholeNumber(entry[1]) : std::nullopt;
    if (!first || !second || *first < 0 || *first > first_max || *second < 1 ||
        *second > second_max) {
      return std::unexpected(std::format(
          "{}[{}] must be [a, b] with a from 0 to {} and b from 1 to {}",
          members.Where(key), index, first_max, second_max));
    }
    pairs.emplace_back(static_cast<std::uint32_t>(*first),
                       static_cast<std::uint32_t>(*second));
  }
  return pairs;
}

Result<EffectPackageImport> ImportOf(const Json& json,
                                     const std::string& where) {
  if (!json.is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const JsonMembers members(json, where);
  if (auto only = members.Only({"bytes", "block_sizes", "patches"}); !only) {
    return std::unexpected(only.error());
  }
  EffectPackageImport import;
  auto bytes =
      members.Unsigned("bytes", std::numeric_limits<std::uint32_t>::max());
  if (!bytes) return std::unexpected(bytes.error());
  import.bytes = static_cast<std::uint32_t>(*bytes);
  constexpr std::int64_t kBlockTypeMax = 13;
  constexpr std::int64_t kBlockBytesMax = 0xFFFC;
  auto sizes = PairsOf(members, "block_sizes", kBlockTypeMax, kBlockBytesMax);
  if (!sizes) return std::unexpected(sizes.error());
  for (const auto& [type, size] : *sizes) {
    import.block_sizes.push_back(
        {.type = static_cast<std::uint8_t>(type), .bytes = size});
  }
  auto patches =
      PairsOf(members, "patches", static_cast<std::int64_t>(import.bytes) - 1,
              std::numeric_limits<std::uint8_t>::max());
  if (!patches) return std::unexpected(patches.error());
  for (const auto& [offset, bits] : *patches) {
    import.patches.push_back(
        {.offset = offset, .bits = static_cast<std::uint8_t>(bits)});
  }
  return import;
}

}  // namespace

std::string FormatEffectDocument(const EffectDocument& document) {
  Json json = Json::object();
  json["schema"] = kEffectPackageSchema;
  json["schema_version"] = kEffectPackageSchemaVersion;
  json["id"] = document.id;
  if (document.origin) {
    json["source"] = document.origin->source;
    json["source_sha256"] = document.origin->source_sha256;
  }
  json["package"] = ToJson(document.package);
  return FormatJsonText(json) + "\n";
}

std::expected<EffectDocument, std::string> ParseEffectDocument(
    std::span<const std::byte> text, std::string_view where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "source",
                                "source_sha256", "package"});
      !only) {
    return std::unexpected(only.error());
  }
  EffectDocument document;
  if (members.Find("source") != nullptr ||
      members.Find("source_sha256") != nullptr) {
    auto origin = JsonSourceOf(members, where, kEffectPackageSchema,
                               kEffectPackageSchemaVersion);
    if (!origin) return std::unexpected(origin.error());
    document.origin = std::move(*origin);
  } else if (auto checked =
                 CheckJsonSchema(members, where, kEffectPackageSchema,
                                 kEffectPackageSchemaVersion);
             !checked) {
    return std::unexpected(checked.error());
  }
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  if (!id->starts_with(kEffectIdPrefix) || !IsContentId(*id)) {
    return std::unexpected(std::format(
        "{} must be 'effect.' and lowercase letters, digits, '.', '_' or '-'",
        members.Where("id")));
  }
  document.id = std::move(*id);
  auto package = members.Get("package");
  if (!package) return std::unexpected(package.error());
  if (auto read = FromJson(**package, members.Where("package"),
                           document.package, Limits{});
      !read) {
    return std::unexpected(read.error());
  }
  if (auto valid = ValidateEffectPackage(document.package, where); !valid) {
    return std::unexpected(valid.error());
  }
  return document;
}

std::string FormatEffectPackageSchema() {
  Json defs = Json::object();
  defs["label"] = Json{{"type", "string"}, {"minLength", 1}};
  const Json package = SchemaOf<EffectPackage>(defs, Limits{});
  Json schema = Json::object();
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] = kEffectPackageSchemaId;
  schema["title"] = "Effect package";
  schema["description"] =
      "One visual effect: its sprites and sprite programs, timelines of "
      "particle, sound, renderer, colour, action and shake keys, curves, "
      "particle emitters, the script that plays them, parameters, transforms, "
      "vibration patterns and sounds. Unnamed enumeration values are written "
      "as numbers; script branch targets are labels.";
  schema["type"] = "object";
  schema["additionalProperties"] = false;
  schema["required"] = {"schema", "schema_version", "id", "package"};
  schema["dependentRequired"] = {{"source", {"source_sha256"}},
                                 {"source_sha256", {"source"}}};
  schema["properties"] = {
      {"schema", {{"const", kEffectPackageSchema}}},
      {"schema_version", {{"const", kEffectPackageSchemaVersion}}},
      {"id", {{"type", "string"}, {"pattern", "^effect\\.[a-z0-9._-]+$"}}},
      {"source", {{"type", "string"}}},
      {"source_sha256", {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}},
      {"package", package},
      {std::string(kDisplayName), {{"type", "string"}}}};
  schema["$defs"] = std::move(defs);
  return FormatJsonText(schema) + "\n";
}

std::string FormatEffectImport(std::string_view id,
                               const EffectPackageImport& import) {
  Json json = Json::object();
  json["schema"] = kEffectPackageImportSchema;
  json["schema_version"] = kEffectPackageImportSchemaVersion;
  json["id"] = id;
  json["import"] = ImportJson(import);
  return FormatJsonText(json) + "\n";
}

std::expected<EffectPackageImport, std::string> ParseEffectImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "import"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto checked = CheckJsonSchema(members, where, kEffectPackageImportSchema,
                                     kEffectPackageImportSchemaVersion);
      !checked) {
    return std::unexpected(checked.error());
  }
  auto named = members.String("id");
  if (!named) return std::unexpected(named.error());
  if (*named != id) {
    return std::unexpected(std::format("{} is '{}'; expected '{}'",
                                       members.Where("id"), *named, id));
  }
  auto import = members.Get("import");
  if (!import) return std::unexpected(import.error());
  return ImportOf(**import, members.Where("import"));
}

}  // namespace VS::Content
