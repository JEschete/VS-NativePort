#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomReferences.hpp"

// Typed room records for the room's light, texture effects and effect scripts
// (MPD room sections 4, 11 and 12, ASSET_PIPELINE.md §6.3, #198). The runtime
// readers are Render/RoomLighting.hpp (SampleRoomLighting) and
// Field/RoomEffects.hpp (SetUpTextureEffects, the texture effect handlers,
// the effect script interpreter); each field cites the native code that gives
// it its meaning. The records hold no MPD limits: slot counts, byte widths and
// offsets belong to the legacy encoder. Polygons and groups are named through
// RoomGeometryLayout.hpp, never by byte offset.
//
// Units: lighting positions are world x and z; colours are 0-255 channels;
// texture coordinates are texels in the polygon's page; angles are 4096 to a
// turn; script positions are world units times 16 (kSubunitScale) and their
// velocities those units per tick; delays and durations are ticks.
namespace VS::Content {

// ---------------------------------------------------------------- lighting

// One lighting corner position (RoomLighting.hpp RoomLightPoint).
struct RoomLightingPoint {
  std::int16_t x = 0;
  std::int16_t z = 0;
  bool operator==(const RoomLightingPoint&) const = default;
};

struct RoomLightingRgb {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  bool operator==(const RoomLightingRgb&) const = default;
};

inline constexpr std::size_t kRoomLightingCorners = 3;

// A triangle whose corner colours SampleRoomLighting interpolates for a
// point inside it (InterpolateRoomLightTriangle: the first corner weights
// colour 0, the second colour 2, the third colour 1; a triangle whose
// NCLIP(c0, c2, c1) is not positive never matches). Its bounding box is the
// corners' (the loader derives it).
struct RoomLightingTriangle {
  std::array<RoomLightingPoint, kRoomLightingCorners> corners{};
  std::array<RoomLightingRgb, kRoomLightingCorners> colors{};
  bool operator==(const RoomLightingTriangle&) const = default;
};

// The colour SampleRoomLighting returns when no triangle holds the point. The
// fallback word's top byte reaches no reader, so it is import provenance
// (RoomEffectsImport::lighting_fallback_code).
struct RoomLightingFallback {
  RoomLightingRgb rgb;
  bool operator==(const RoomLightingFallback&) const = default;
};

// The first triangle of a layer that holds the point wins.
struct RoomLighting {
  RoomLightingFallback fallback;
  // Sampled for actors (RoomLightingLive.cpp).
  std::vector<RoomLightingTriangle> floor;
  // Read only through RoomLightLayer::kCeiling, which no live caller asks.
  std::vector<RoomLightingTriangle> ceiling;
  bool operator==(const RoomLighting&) const = default;
};

// --------------------------------------------------------- texture effects

// A texel position or size in a polygon's texture page.
struct RoomEffectUv {
  std::uint8_t u = 0;
  std::uint8_t v = 0;
  bool operator==(const RoomEffectUv&) const = default;
};

// Kind 0 (AdvanceRoomTextureFrames): each time the delay passes, the frame
// advances (wrapping at `frames`) and the polygon's corners become `corners`
// plus the frame's cell, base + (frame_size.u * (frame % columns),
// frame_size.v * (frame / columns)).
struct RoomTextureFrames {
  RoomPolygonRef polygon;
  RoomEffectUv base;
  RoomEffectUv frame_size;
  std::uint8_t frames = 0;
  std::uint8_t columns = 0;  // never 0 (DivideCell)
  std::uint8_t delay = 0;    // ticks between frames (TickPassed)
  std::uint8_t tick = 0;     // start state of the delay counter
  std::uint8_t frame = 0;    // start frame
  // One offset per polygon corner: three for a triangle, four for a quad.
  std::vector<RoomEffectUv> corners;
  bool operator==(const RoomTextureFrames&) const = default;
};

// Kind 2 (ScrollRoomTextureCoordinates): each time the delay passes, the
// window moves by `step` inside the base rectangle (WrapScroll wraps it at the
// edges) and the polygon's corners become `corners` plus its position.
struct RoomTextureScroll {
  RoomPolygonRef polygon;
  RoomEffectUv base;
  RoomEffectUv extent;
  RoomEffectUv position;  // start position of the window
  RoomEffectUv window;
  std::int8_t step_u = 0;
  std::int8_t step_v = 0;
  std::uint8_t delay = 0;
  std::uint8_t tick = 0;
  std::vector<RoomEffectUv> corners;
  bool operator==(const RoomTextureScroll&) const = default;
};

// A rectangle in the frame zone TIM headers use (AnimateRoomTextureImages
// moves it 320 columns left and 256 rows down to reach VRAM).
struct RoomEffectImageRect {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t w = 0;
  std::int16_t h = 0;
  bool operator==(const RoomEffectImageRect&) const = default;
};

// An image sheet of animation cells (NextImageCell): cells 1..frames copy over
// cell 0, `columns` to a row.
struct RoomImageCells {
  std::uint8_t frames = 0;
  std::uint8_t columns = 0;  // never 0 (DivideCell)
  bool operator==(const RoomImageCells&) const = default;
};

// Kind 1 (AnimateRoomTextureImages): each time the delay passes, the next
// cell (or, for a band, the right half scrolled `band_step` rows) is copied
// over the sheet's first cell and its half-size copy. A copy lying wholly on
// texels the zone supplies no texture for (MAP146's page 704 cells, the
// half-size band at (464, 0) in MAP102 and MAP136) only moves those texels,
// which no room polygon samples.
struct RoomTextureImages {
  RoomEffectImageRect sheet;
  // Exactly one: cells, or a nonzero band step.
  std::optional<RoomImageCells> cells;
  std::int32_t band_step = 0;
  std::uint8_t delay = 0;
  std::uint8_t tick = 0;
  std::uint8_t frame = 0;  // start cell, or start band row
  bool operator==(const RoomTextureImages&) const = default;
};

// UpdateRoomRotationEffect's axis byte: 1 turns about Y (and sets the group's
// 0x6000 flags), 2 about X, anything else about Z.
enum class RoomSwingAxis : std::uint8_t { kY = 1, kX = 2, kZ = 3 };

// Kind 6 (UpdateRoomRotationEffect): a geometry group swinging toward the rest
// angle. Each start resets the angle to `start_angle` and the velocity to
// `initial_velocity`; each tick adds the velocity to the angle and eight times
// the acceleration to the velocity. Near rest the velocity reverses, shifted
// right by `damping_shift`; under 0x21 the swing stops and swaps start and
// rest, negating velocity and acceleration (ReverseSwing).
struct RoomSwing {
  std::uint32_t group = 0;
  RoomSwingAxis axis = RoomSwingAxis::kY;
  std::int32_t start_angle = 0;
  std::int32_t rest_angle = 0;
  std::int32_t initial_velocity = 0;
  std::int32_t acceleration = 0;
  std::int32_t damping_shift = 0;
  bool operator==(const RoomSwing&) const = default;
};

// One texture effect; its index in the room is its effect slot, which event
// 0x79, switches, chests, platforms and script start-effect commands name.
struct RoomTextureEffect {
  // SetUpTextureEffects: the effect runs from the room's start.
  bool starts_active = true;
  std::variant<RoomTextureFrames, RoomTextureImages, RoomTextureScroll,
               RoomSwing>
      effect;
  bool operator==(const RoomTextureEffect&) const = default;
};

// ----------------------------------------------------------- effect scripts

inline constexpr std::size_t kRoomScriptAxes = 3;
using RoomScriptVector = std::array<std::int16_t, kRoomScriptAxes>;

// Op 0 (SetRoomEffectRadialVelocity): pushes the object away from `centre`
// (world units) at `speed` less its distance, a quarter of that per tick,
// damped by (damping + 1) / 16 per tick.
struct RoomScriptRadialVelocity {
  RoomScriptVector centre{};
  std::uint16_t speed = 0;
  std::uint16_t damping = 0;
  bool operator==(const RoomScriptRadialVelocity&) const = default;
};

// Op 1 (SetRoomEffectVelocity): velocity and spin, each damped by
// damping / 16 per tick.
struct RoomScriptVelocity {
  RoomScriptVector velocity{};
  std::int16_t damping = 0;
  RoomScriptVector spin{};
  std::int16_t spin_damping = 0;
  bool operator==(const RoomScriptVelocity&) const = default;
};

// Op 2 (SkipRoomEffectCommand): does nothing.
struct RoomScriptSkip {
  bool operator==(const RoomScriptSkip&) const = default;
};

// Op 3 (HideRoomEffectObject): hides the object's group (its flags become
// 0x100).
struct RoomScriptHideObject {
  bool operator==(const RoomScriptHideObject&) const = default;
};

// Ops 4 and 10 (ShowRoomGeometryGroup, HideRoomGeometryGroup).
struct RoomScriptShowGroup {
  std::uint32_t group = 0;
  bool operator==(const RoomScriptShowGroup&) const = default;
};
struct RoomScriptHideGroup {
  std::uint32_t group = 0;
  bool operator==(const RoomScriptHideGroup&) const = default;
};

// AdvanceRoomEffectMotion's motion: 1 falls under gravity and bounces off the
// floor (StepRoomEffectGravity), 2 moves with damping
// (StepRoomEffectDampedMotion), 0 holds still.
enum class RoomScriptMotion : std::uint8_t { kNone, kGravity, kDamped };

// Op 5 (AdvanceRoomEffectMotion): moves the object for `duration` ticks, or
// until it stops moving when there is no duration.
struct RoomScriptAdvanceMotion {
  std::optional<std::uint32_t> duration;
  RoomScriptMotion motion = RoomScriptMotion::kNone;
  bool operator==(const RoomScriptAdvanceMotion&) const = default;
};

// ExecuteRoomEffectPlaySound's mode: 0 plays centred; any other value plays
// silent at the centre pan until the room's sound is restored.
enum class RoomScriptSoundMode : std::uint8_t { kCentred, kSilent };

// Ops 6 and 7: a sound of the room's sound bank (its sound effects,
// RoomGameplay.hpp RoomSoundEffect); the commands do nothing without one
// (HasSoundBank).
struct RoomScriptPlaySound {
  std::uint32_t sound = 0;
  RoomScriptSoundMode mode = RoomScriptSoundMode::kCentred;
  bool operator==(const RoomScriptPlaySound&) const = default;
};
struct RoomScriptStopSound {
  std::uint32_t sound = 0;
  bool operator==(const RoomScriptStopSound&) const = default;
};

// Op 8 (SetRoomEffectTransform): places the object's group.
struct RoomScriptSetTransform {
  std::array<std::int32_t, kRoomScriptAxes> position{};  // world units times 16
  RoomScriptVector rotation{};
  bool operator==(const RoomScriptSetTransform&) const = default;
};

// A room effect slot as StartRoomEffect takes it: a texture effect or an
// effect script, by its index in the room.
enum class RoomEffectSlotKind : std::uint8_t { kTextureEffect, kScript };
struct RoomEffectSlotRef {
  RoomEffectSlotKind kind = RoomEffectSlotKind::kScript;
  std::uint32_t index = 0;
  bool operator==(const RoomEffectSlotRef&) const = default;
};

// Op 9 (StartRoomEffect): starts an effect (a script rebuilds its objects).
struct RoomScriptStartEffect {
  RoomEffectSlotRef effect;
  bool operator==(const RoomScriptStartEffect&) const = default;
};

// Op 11: continues at command `command` of the same script (RunObjectScript;
// in fast-forward it yields first). `command` may be the commands' count,
// the script's end.
struct RoomScriptJump {
  std::uint32_t command = 0;
  bool operator==(const RoomScriptJump&) const = default;
};

// Op 12 (ExecuteRoomEffectStopScript): stops a script and frees its objects.
struct RoomScriptStopScript {
  std::uint32_t script = 0;
  bool operator==(const RoomScriptStopScript&) const = default;
};

// One command; the alternative's index is the legacy opcode.
// clang-format's alias continuation disagrees with cpplint.
// NOLINTBEGIN
using RoomScriptCommand =
    std::variant<RoomScriptRadialVelocity, RoomScriptVelocity, RoomScriptSkip,
                 RoomScriptHideObject, RoomScriptShowGroup,
                 RoomScriptAdvanceMotion, RoomScriptPlaySound,
                 RoomScriptStopSound, RoomScriptSetTransform,
                 RoomScriptStartEffect, RoomScriptHideGroup, RoomScriptJump,
                 RoomScriptStopScript>;
// NOLINTEND

// The legacy opcode of the command alternative `Command`.
template <typename Command, std::size_t Opcode = 0>
[[nodiscard]] consteval std::size_t RoomScriptOpcode() {
  static_assert(Opcode < std::variant_size_v<RoomScriptCommand>,
                "not a RoomScriptCommand alternative");
  if constexpr (std::is_same_v<Command, std::variant_alternative_t<
                                            Opcode, RoomScriptCommand>>) {
    return Opcode;
  } else {
    return RoomScriptOpcode<Command, Opcode + 1>();
  }
}

// One effect script; its index is the script's id. Every object runs the
// commands from the first with its own cursor (CreateRoomEffectObjects).
struct RoomEffectScript {
  bool starts_active = false;  // SetUpEffectScript
  // Each object's geometry group; nothing for an object that moves nothing
  // (MakeEffectObject).
  std::vector<std::optional<std::uint32_t>> objects;
  std::vector<RoomScriptCommand> commands;
  bool operator==(const RoomEffectScript&) const = default;
};

// ------------------------------------------------------------------ family

struct RoomEffects {
  // Nothing when the room has no lighting section (SampleRoomLighting then
  // gives grey 0x808080 with code 0).
  std::optional<RoomLighting> lighting;
  std::vector<RoomTextureEffect> texture_effects;
  std::vector<RoomEffectScript> effect_scripts;
  bool operator==(const RoomEffects&) const = default;
};

enum class RoomLightingLayer : std::uint8_t { kFloor, kCeiling };

// The unread top bytes of a lighting triangle's three corner colour words,
// when they are not 0x30, 0, 0.
struct RoomLightingCornerTags {
  RoomLightingLayer layer = RoomLightingLayer::kFloor;
  std::uint32_t triangle = 0;
  std::array<std::uint8_t, kRoomLightingCorners> tags{};
  bool operator==(const RoomLightingCornerTags&) const = default;
};

// The stride padding of a scroll effect record (+0x1C).
inline constexpr std::size_t kRoomScrollPaddingBytes = 4;

// Bytes of one texture effect record that no reader uses, when they differ
// from the canonical encoding (in parentheses).
struct RoomTextureEffectImport {
  std::uint32_t slot = 0;
  // +4, which SetUpTextureEffects overwrites with 1 (1; swings 0).
  std::optional<std::uint8_t> needs_reset;
  // Scroll +0x13 (0) and the stride padding at +0x1C (base u and base v as
  // halfwords).
  std::optional<std::uint8_t> scroll_byte_13;
  std::optional<std::array<std::uint8_t, kRoomScrollPaddingBytes>>
      scroll_padding;
  // The fourth corner offset of a triangle target (0, 0).
  std::optional<RoomEffectUv> hidden_corner;
  // A swing's angle and velocity, which each start resets (start angle,
  // initial velocity).
  std::optional<std::int32_t> swing_angle;
  std::optional<std::int32_t> swing_velocity;
  // A band's cell count and columns, which bands never read (0, 0).
  std::optional<RoomImageCells> band_cells;
  bool operator==(const RoomTextureEffectImport&) const = default;
};

// The high halfwords of a set-transform command's rotation words, which the
// handler does not read, when they are not the low halves' sign.
struct RoomScriptCommandImport {
  std::uint32_t script = 0;
  std::uint32_t command = 0;
  std::array<std::uint16_t, kRoomScriptAxes> rotation_high{};
  bool operator==(const RoomScriptCommandImport&) const = default;
};

// The lighting fallback word's canonical top byte.
inline constexpr std::uint8_t kRoomLightingFallbackCode = 0x30;

// What the authored records do not keep, for an exact rebuild only.
struct RoomEffectsImport {
  // The lighting fallback word's top byte when it is not
  // kRoomLightingFallbackCode. The original sampler passed it on as the actor
  // tint's code byte, which no reader uses: model packets mask colours to
  // 24 bits and the transitions and shadows take only red, green and blue.
  std::optional<std::uint8_t> lighting_fallback_code;
  std::vector<RoomLightingCornerTags> lighting_corner_tags;
  std::vector<RoomTextureEffectImport> texture_effects;
  std::vector<RoomScriptCommandImport> script_commands;
  bool operator==(const RoomEffectsImport&) const = default;
};

struct RoomEffectsDecoded {
  RoomEffects records;
  RoomEffectsImport import;
  bool operator==(const RoomEffectsDecoded&) const = default;
};

// Decodes the lighting, texture effect and effect script sections, naming
// polygons and groups through the layout of the file's geometry section.
// Refuses what the encoder would not rebuild byte for byte and what the
// runtime would cut short: lengths that the records do not fill exactly,
// texture effect kinds the walk stops at, targets that are not polygon or
// group record starts, a polygon whose type byte disagrees with its record,
// unknown axes, motions and sound modes, nonzero header, padding, tail and
// terminator bytes, command sizes that are not the opcode's, jumps that do
// not land on a command of their script, more slots than the runtime has.
// Errors name the section and record.
[[nodiscard]] std::expected<RoomEffectsDecoded, std::string> DecodeRoomEffects(
    const MpdFile& file);

// Checks the references: polygons, groups and corner counts against `layout`
// (skipped without one), slots, scripts and jump targets within the room,
// cells with columns, images with exactly one of cells and band step; and the
// runtime's domains: 64 texture effects, 36 scripts and sounds 0 to 0xFFFF.
[[nodiscard]] std::expected<void, std::string> ValidateRoomEffects(
    const RoomEffects& effects, const RoomGeometryLayout* layout);

// Writes the three sections of `file`. With the decoded import it rebuilds
// the original bytes; without one it writes the canonical encoding. Refuses
// what ValidateRoomEffects refuses and what the MPD sections cannot hold (255
// objects, group ids past 127, durations of 0x8000 ticks and more, ...).
[[nodiscard]] std::expected<void, std::string> EncodeRoomEffects(
    const RoomEffects& effects, const RoomEffectsImport* import,
    const RoomGeometryLayout& layout, MpdFile& file);

// The room document's `effects` object and back. This family names no other
// asset; image sheets stay in the zone TIM frame.
[[nodiscard]] std::expected<JsonDocument, std::string> RoomEffectsJson(
    const RoomEffects& effects, const RoomReferences& references);
[[nodiscard]] std::expected<RoomEffects, std::string> RoomEffectsOf(
    const JsonDocument& json, const RoomReferences& references,
    std::string_view where);

// The provenance file's `effects` object and back.
[[nodiscard]] JsonDocument RoomEffectsImportJson(
    const RoomEffectsImport& import);
[[nodiscard]] std::expected<RoomEffectsImport, std::string> RoomEffectsImportOf(
    const JsonDocument& json, std::string_view where);

}  // namespace VS::Content
