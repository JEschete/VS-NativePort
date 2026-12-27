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
#include <variant>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"

// Effect packages (EFFECT\Ennn.P, ASSET_PIPELINE.md §6.4, #216): one effect's
// sprites, sprite programs, timelines, curves, particle emitters, script,
// parameters, transforms, vibration patterns and sounds as typed definitions.
// effects\<slug>.json names its sound sequences under audio\sfx. The original
// bytes rebuild with the effect and sequence imports (offline only).
namespace VS::Content {

// Version 2: the original's dangling references are listed in the package.
// Version 3: the package names its renderer behaviors.
// Version 4: sprites hold their semi-transparency (#627).
// Version 5: block 12 names editable sound sequences (#501).
inline constexpr ConverterVersion kEffectPackageConverter{
    .name = "p-json",
    .version = 5,
};
inline constexpr std::string_view kEffectPackageSchemaPath{
    "effects/effect-package.schema.json",
};
inline constexpr std::string_view kEffectPackageSchema = "vs.effect-package";
inline constexpr std::uint32_t kEffectPackageSchemaVersion = 1;
inline constexpr std::string_view kEffectPackageImportSchema{
    "vs.effect-package-import",
};
inline constexpr std::uint32_t kEffectPackageImportSchemaVersion = 1;

// The runtime's budgets: curves a package binds, sprite channels (texture
// tables), effect texture page slots (VRAM pages 24-31) and the FBC palette
// rows (VRAM rows 240-244 from x 768).
inline constexpr std::size_t kEffectCurveBudget = 32;
inline constexpr std::size_t kEffectSpriteChannelBudget = 4;
inline constexpr std::uint8_t kEffectTexturePageSlots = 8;
inline constexpr std::uint8_t kEffectFirstTexturePage = 24;
inline constexpr std::uint16_t kEffectPaletteFirstRow = 240;
inline constexpr std::uint16_t kEffectPaletteRows = 5;
inline constexpr std::uint16_t kEffectPaletteX = 768;
// The transforms an instance holds: block 10's count, the parameters' count
// and every transform a particle or sound names.
inline constexpr std::size_t kEffectTransformBudget = 16;
// The renderer slots a package's behaviors fill.
inline constexpr std::size_t kEffectBehaviorBudget = 8;

// A quantity that runs from `start` to `end` as its curve's sample runs from 0
// to 128 (value = start + (end - start) * sample / 128). With no curve the
// sample is 0: the value is `start`.
using EffectSpan = std::array<std::int16_t, 2>;
// A curve of the package's curves by index; nothing for none.
using EffectCurveRef = std::optional<std::uint8_t>;

struct EffectAxes {
  EffectSpan x{};
  EffectSpan y{};
  EffectSpan z{};
  friend bool operator==(const EffectAxes&, const EffectAxes&) = default;
};
struct EffectVectorRange {
  EffectCurveRef curve;
  EffectAxes axes;
  friend bool operator==(const EffectVectorRange&,
                         const EffectVectorRange&) = default;
};
struct EffectScalarRange {
  EffectCurveRef curve;
  EffectSpan value{};
  friend bool operator==(const EffectScalarRange&,
                         const EffectScalarRange&) = default;
};
// Each particle draws a value uniformly between `min` and `max`.
struct EffectPairRange {
  EffectCurveRef curve;
  EffectSpan min{};
  EffectSpan max{};
  friend bool operator==(const EffectPairRange&,
                         const EffectPairRange&) = default;
};
struct EffectVectorPairRange {
  EffectCurveRef curve;
  EffectAxes min;
  EffectAxes max;
  friend bool operator==(const EffectVectorPairRange&,
                         const EffectVectorPairRange&) = default;
};

// --- Texture binding (EFFECT\EFFPURGE.BIN, request N loads package N)

// A texture page the effect uploads to VRAM page 24 + slot.
struct EffectTexturePage {
  std::uint8_t slot = 0;
  std::string image;  // the converted FBT page's image id
  friend bool operator==(const EffectTexturePage&,
                         const EffectTexturePage&) = default;
};
// The FBC palette the effect uploads to rows 240 + slot to 244 from x 768.
struct EffectPaletteBinding {
  std::uint8_t slot = 0;
  std::string image;  // the converted FBC's palette image id
  friend bool operator==(const EffectPaletteBinding&,
                         const EffectPaletteBinding&) = default;
};
struct EffectTextureBinding {
  std::vector<EffectTexturePage> pages;
  std::optional<EffectPaletteBinding> palette;
  friend bool operator==(const EffectTextureBinding&,
                         const EffectTextureBinding&) = default;
};

// --- Block 1: sprites and their channels (texture tables)

enum class EffectTextureDepth : std::uint8_t {
  kIndexed4,
  kIndexed8,
  kDirect16,
};
enum class EffectBlend : std::uint8_t {
  kAverage,
  kAdd,
  kSubtract,
  kAddQuarter
};

// The texture page a sprite samples: a bound page's image, or a VRAM page the
// effect does not upload (0-31).
struct EffectImagePage {
  std::string image;
  friend bool operator==(const EffectImagePage&,
                         const EffectImagePage&) = default;
};
struct EffectVramPage {
  std::uint8_t vram_page = 0;
  friend bool operator==(const EffectVramPage&,
                         const EffectVramPage&) = default;
};
using EffectSpritePage = std::variant<EffectImagePage, EffectVramPage>;

// The palette a sprite draws with: a row and first entry of the bound FBC, or
// a VRAM position the effect does not upload (x a multiple of 16).
struct EffectImagePalette {
  std::string image;
  std::uint8_t row = 0;
  std::uint16_t entry = 0;
  friend bool operator==(const EffectImagePalette&,
                         const EffectImagePalette&) = default;
};
struct EffectVramPalette {
  std::uint16_t vram_x = 0;
  std::uint16_t vram_y = 0;
  friend bool operator==(const EffectVramPalette&,
                         const EffectVramPalette&) = default;
};
using EffectSpritePalette = std::variant<EffectImagePalette, EffectVramPalette>;

inline constexpr std::size_t kEffectSpriteCorners = 4;
// One sprite: a texel rectangle and the quad it is drawn on, as corner
// offsets from the particle's centre (x0, y0 to x3, y3). A semi-transparent
// sprite blends by `blend`; an opaque one keeps `blend` but draws over.
struct EffectSprite {
  EffectSpritePage page;
  std::uint8_t u = 0;
  std::uint8_t v = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  EffectTextureDepth depth = EffectTextureDepth::kIndexed4;
  bool semi_transparent = false;
  EffectBlend blend = EffectBlend::kAverage;
  EffectSpritePalette palette;
  std::array<std::int16_t, 2 * kEffectSpriteCorners> corners{};
  friend bool operator==(const EffectSprite&, const EffectSprite&) = default;
};

// A sprite program frame: `count` sprites from `first`, drawn together.
struct EffectSpriteFrame {
  std::uint16_t first = 0;
  std::uint16_t count = 0;
  friend bool operator==(const EffectSpriteFrame&,
                         const EffectSpriteFrame&) = default;
};
// A particle's texture channel: the frames its sprite program steps through.
struct EffectSpriteChannel {
  std::vector<EffectSpriteFrame> frames;
  friend bool operator==(const EffectSpriteChannel&,
                         const EffectSpriteChannel&) = default;
};
struct EffectSprites {
  std::vector<EffectSpriteChannel> channels;
  std::vector<EffectSprite> sprites;
  friend bool operator==(const EffectSprites&, const EffectSprites&) = default;
};

// --- Block 2: sprite programs (particle texture animation)

// Shows frame `frame` of the particle's channel for `hold` ticks (held in
// steps of 2), drawn at `depth` when the particle has no depth variant.
struct EffectShowFrame {
  static constexpr std::string_view kTag = "show_frame";
  std::uint16_t frame = 0;
  std::uint8_t hold = 0;
  std::uint8_t depth = 0;
  friend bool operator==(const EffectShowFrame&,
                         const EffectShowFrame&) = default;
};
// Moves the sprite by (x, y) and continues.
struct EffectMoveSprite {
  static constexpr std::string_view kTag = "move";
  std::int16_t x = 0;
  std::int16_t y = 0;
  friend bool operator==(const EffectMoveSprite&,
                         const EffectMoveSprite&) = default;
};
struct EffectRestartProgram {
  static constexpr std::string_view kTag = "restart";
  friend bool operator==(const EffectRestartProgram&,
                         const EffectRestartProgram&) = default;
};
struct EffectStopProgram {
  static constexpr std::string_view kTag = "stop";
  friend bool operator==(const EffectStopProgram&,
                         const EffectStopProgram&) = default;
};
// clang-format's alias continuation disagrees with cpplint.
// NOLINTBEGIN
using EffectSpriteStep = std::variant<EffectShowFrame, EffectMoveSprite,
                                      EffectRestartProgram, EffectStopProgram>;
// NOLINTEND
struct EffectSpriteProgram {
  std::vector<EffectSpriteStep> steps;
  friend bool operator==(const EffectSpriteProgram&,
                         const EffectSpriteProgram&) = default;
};
// The sprite depth modes by number (ParticleDepthMode); 9-15 draw as actual.
inline constexpr std::uint8_t kEffectSpriteDepthLimit = 15;

// --- Block 3: timelines

// Emits particle emitter `particle` on frame `due`, with transparency mode
// `transparency` (0: the emitter's) and depth variant `variant` (0: none);
// the key lasts `duration` frames.
struct EffectParticleKey {
  std::uint8_t due = 0;
  std::uint8_t duration = 0;
  std::uint8_t variant = 0;
  std::uint8_t particle = 0;
  std::uint8_t transparency = 0;
  friend bool operator==(const EffectParticleKey&,
                         const EffectParticleKey&) = default;
};
enum class EffectSoundSource : std::uint8_t { kShared, kRoom, kPackage };
enum class EffectSoundPosition : std::uint8_t {
  kCentre,
  kTransform,
};
struct EffectSoundKey {
  std::uint16_t due = 0;
  std::uint16_t sound = 0;
  EffectSoundSource source = EffectSoundSource::kShared;
  EffectSoundPosition position = EffectSoundPosition::kCentre;
  std::uint8_t transform = 0;
  friend bool operator==(const EffectSoundKey&,
                         const EffectSoundKey&) = default;
};
inline constexpr std::size_t kEffectChildActors = 6;
struct EffectChildKey {
  std::array<std::uint8_t, kEffectChildActors> actors{};
  std::uint8_t final_actor = 0;
  std::uint8_t frame = 0;
  std::uint8_t delay = 0;
  friend bool operator==(const EffectChildKey&,
                         const EffectChildKey&) = default;
};
// Hands renderer `renderer` its `parameter` (low half 0-0x40FF).
struct EffectRendererKey {
  std::uint16_t due = 0;
  std::uint8_t renderer = 0;
  std::uint32_t parameter = 0;
  friend bool operator==(const EffectRendererKey&,
                         const EffectRendererKey&) = default;
};
enum class EffectVibrationAudience : std::uint8_t {
  kAll,
  kSourceIsPlayer,
  kTargetIsPlayer,
  kAnyTargetIsPlayer,
};
struct EffectVibrationKey {
  std::uint16_t due = 0;
  std::uint8_t pattern = 0;
  EffectVibrationAudience audience = EffectVibrationAudience::kAll;
  friend bool operator==(const EffectVibrationKey&,
                         const EffectVibrationKey&) = default;
};
enum class EffectColourTarget : std::uint8_t {
  kSource,
  kTarget,
  kOthers,
  kScene,
  kBackground,
};
// Shifts colours by the signed channel offsets over `duration` frames.
struct EffectColourKey {
  std::int16_t due = 0;
  std::int16_t duration = 0;
  std::int8_t red = 0;
  std::int8_t green = 0;
  std::int8_t blue = 0;
  std::uint8_t mode = 0;
  friend bool operator==(const EffectColourKey&,
                         const EffectColourKey&) = default;
};
// An action control command (ActionControlCommand) and the operands it reads
// (EffectActionCommandSpec); commands from 16 do nothing.
struct EffectActionKey {
  std::uint16_t due = 0;
  std::uint8_t command = 0;
  std::array<std::uint8_t, 2> operands{};
  friend bool operator==(const EffectActionKey&,
                         const EffectActionKey&) = default;
};
inline constexpr std::uint8_t kEffectActionCommands = 16;
inline constexpr std::uint8_t kEffectActionCommandLimit = 127;
struct EffectActionCommandSpec {
  std::uint8_t command = 0;
  std::string_view name;
  // The operands the command reads, in key order; unnamed ones are unread.
  std::array<std::string_view, 2> operands{};
  [[nodiscard]] std::size_t OperandCount() const noexcept {
    return operands[0].empty() ? 0 : (operands[1].empty() ? 1 : 2);
  }
};
// Command `command`'s spec; nothing from 16.
[[nodiscard]] const EffectActionCommandSpec* FindEffectActionCommand(
    std::uint8_t command);
[[nodiscard]] const EffectActionCommandSpec* FindEffectActionCommand(
    std::string_view name);
struct EffectShakeKey {
  std::uint16_t due = 0;
  std::uint8_t channels = 0;  // bit mask of the four shake channels
  std::uint8_t curve = 0;     // segmented vibration pattern
  std::uint8_t amplitude = 0;
  bool step_uses_curve = false;
  std::uint8_t step = 0;
  bool random_uses_curve = false;
  std::uint8_t random = 0;
  friend bool operator==(const EffectShakeKey&,
                         const EffectShakeKey&) = default;
};

struct EffectParticleTrack {
  static constexpr std::string_view kTag = "particles";
  std::vector<EffectParticleKey> keys;
  friend bool operator==(const EffectParticleTrack&,
                         const EffectParticleTrack&) = default;
};
struct EffectSoundTrack {
  static constexpr std::string_view kTag = "sounds";
  std::vector<EffectSoundKey> keys;
  friend bool operator==(const EffectSoundTrack&,
                         const EffectSoundTrack&) = default;
};
// A child effect track reads one key whatever its key count.
struct EffectChildTrack {
  static constexpr std::string_view kTag = "children";
  EffectChildKey key;
  friend bool operator==(const EffectChildTrack&,
                         const EffectChildTrack&) = default;
};
struct EffectRendererTrack {
  static constexpr std::string_view kTag = "renderers";
  std::vector<EffectRendererKey> keys;
  friend bool operator==(const EffectRendererTrack&,
                         const EffectRendererTrack&) = default;
};
struct EffectVibrationTrack {
  static constexpr std::string_view kTag = "vibrations";
  std::vector<EffectVibrationKey> keys;
  friend bool operator==(const EffectVibrationTrack&,
                         const EffectVibrationTrack&) = default;
};
struct EffectColourTrack {
  static constexpr std::string_view kTag = "colours";
  EffectColourTarget target = EffectColourTarget::kSource;
  std::vector<EffectColourKey> keys;
  friend bool operator==(const EffectColourTrack&,
                         const EffectColourTrack&) = default;
};
struct EffectActionTrack {
  static constexpr std::string_view kTag = "actions";
  std::vector<EffectActionKey> keys;
  friend bool operator==(const EffectActionTrack&,
                         const EffectActionTrack&) = default;
};
struct EffectShakeTrack {
  static constexpr std::string_view kTag = "shakes";
  std::vector<EffectShakeKey> keys;
  friend bool operator==(const EffectShakeTrack&,
                         const EffectShakeTrack&) = default;
};
// A track of a kind the dispatcher has no tick for (0, 11, from 14): it never
// plays. Its keys are kept as reserved bytes.
struct EffectIdleTrack {
  static constexpr std::string_view kTag = "idle";
  std::uint8_t kind = 0;
  std::uint8_t key_count = 0;
  friend bool operator==(const EffectIdleTrack&,
                         const EffectIdleTrack&) = default;
};
// clang-format's alias continuation disagrees with cpplint.
// NOLINTBEGIN
using EffectTrack =
    std::variant<EffectParticleTrack, EffectSoundTrack, EffectChildTrack,
                 EffectRendererTrack, EffectVibrationTrack, EffectColourTrack,
                 EffectActionTrack, EffectShakeTrack, EffectIdleTrack>;
// NOLINTEND
struct EffectTimeline {
  std::vector<EffectTrack> tracks;
  friend bool operator==(const EffectTimeline&,
                         const EffectTimeline&) = default;
};

// --- Block 5: particle emitters

enum class EffectParticleAnchor : std::uint8_t {
  kNone,
  kEffectOrigin,
  kTransform,
  kParentParticle = 4,
};
enum class EffectSpawnShape : std::uint8_t {
  kSphere,
  kBox,
  kCone,
  kCylinder,
  kDisc,
  kQuadrilateral,
  kPolygon,
  kUnchanged,
};
// Where an emitted particle's attraction target is: the offset, cleared to
// the origin, the attraction transform plus jitter, or left as it was.
enum class EffectAttractionTarget : std::uint8_t {
  kOffset,
  kClear = 2,
  kTransform,
  kKeep,
};
enum class EffectSpawnDistribution : std::uint8_t {
  kVolume,
  kSurface,
  kVertices,
};
enum class EffectParticleDirection : std::uint8_t {
  kDirected,
  kTowardOrigin,
  kTowardSource,
  kTowardDestination,
  kActorDirection,
};
struct EffectParticle {
  std::uint8_t sprite_program = 0;  // block 2 program
  std::uint8_t sprite_channel = 0;  // block 1 channel
  // Emitters emitted when a particle ends and on each of its ticks.
  std::optional<std::uint8_t> end_particle;
  std::optional<std::uint8_t> tick_particle;
  EffectParticleAnchor anchor = EffectParticleAnchor::kNone;
  EffectSpawnShape shape = EffectSpawnShape::kSphere;
  EffectAttractionTarget attraction_target = EffectAttractionTarget::kOffset;
  EffectSpawnDistribution distribution = EffectSpawnDistribution::kVolume;
  EffectParticleDirection direction_mode = EffectParticleDirection::kDirected;
  bool follow_velocity = false;       // flag 0x10000
  bool effect_view = false;           // flag 0x20000
  bool rotate_spawn_offsets = false;  // flag 0x40000
  bool cull_below = false;            // flag 0x80000
  std::uint8_t transparency = 0;      // mode; 0 inherits
  EffectVectorRange position;
  EffectVectorRange extent;
  EffectScalarRange inner_extent;
  EffectVectorRange direction;
  EffectVectorRange direction_jitter;
  EffectVectorPairRange force;
  EffectVectorPairRange acceleration;
  EffectVectorRange attraction_offset;
  EffectVectorRange attraction_jitter;
  EffectPairRange attraction;
  EffectPairRange mass;
  EffectPairRange gravity_scale;
  EffectPairRange speed;
  EffectPairRange lifetime;
  EffectScalarRange count;
  EffectScalarRange interval;
  // Curves the particle's red, green and blue sample at its age.
  EffectCurveRef red_curve;
  EffectCurveRef green_curve;
  EffectCurveRef blue_curve;
  std::uint8_t transform = 0;
  std::uint8_t attraction_transform = 0;
  std::uint8_t ring_segments = 0;
  std::uint8_t ring_positions = 0;
  friend bool operator==(const EffectParticle&,
                         const EffectParticle&) = default;
};

// --- Block 8: the effect script

// One instruction: its opcode and operands in the opcode's operand order.
// Branch targets are instruction indices.
inline constexpr std::size_t kEffectOperandLimit = 4;
struct EffectInstruction {
  std::uint8_t opcode = 0;
  std::array<std::uint32_t, kEffectOperandLimit> operands{};
  friend bool operator==(const EffectInstruction&,
                         const EffectInstruction&) = default;
};

enum class EffectOperandRole : std::uint8_t {
  kValue,
  // An instruction index stored as the byte offset of that instruction.
  kTarget,
  // An instruction index the VM fixes at byte 0xB7 (opcode 7); no bytes.
  kFixedTarget,
  // A curve of the package plus one; 0 is none.
  kCurve,
  // A particle emitter of the package.
  kParticle,
  // A timeline of the package.
  kTimeline,
};
struct EffectOperandSpec {
  std::string_view name;
  std::uint8_t bit = 0;  // in the little-endian operand bytes
  std::uint8_t width = 0;
  EffectOperandRole role = EffectOperandRole::kValue;
};
struct EffectOpcodeSpec {
  std::uint8_t opcode = 0;
  std::string_view name;
  std::uint8_t bytes = 1;  // with the opcode byte
  std::span<const EffectOperandSpec> operands;
};
// Opcodes from 49 end the instance; the gaps below report an invalid
// instruction and yield (their spec is named "invalid").
inline constexpr std::uint8_t kEffectOpcodeLimit = 49;
inline constexpr std::uint16_t kEffectFixedLoopOffset = 0xB7;
[[nodiscard]] const EffectOpcodeSpec* FindEffectOpcode(std::uint8_t opcode);
[[nodiscard]] const EffectOpcodeSpec* FindEffectOpcode(std::string_view name);

// --- Block 9: parameters

struct EffectParameters {
  EffectVectorRange gravity;
  EffectScalarRange drag;
  // The tracks the primary effect plays.
  std::uint8_t track_count = 0;
  // The timelines a root instance's register timeline values 0-3 map to
  // (nothing keeps the value); 2 or 4 entries.
  std::vector<std::optional<std::uint8_t>> timeline_map;
  // The transforms a package without block 10 uses from the transform block
  // still bound; a package with block 10 counts its own and leaves this
  // empty.
  std::optional<std::uint8_t> transform_count;
  friend bool operator==(const EffectParameters&,
                         const EffectParameters&) = default;
};

// --- Block 10: transforms

enum class EffectAttachSource : std::uint8_t {
  kAttachActor,
  kEmitter,
  kReceiver,
};
enum class EffectTransformMotion : std::uint8_t {
  kNone,
  kLinear,
  kSpline,
};
enum class EffectTransformFacing : std::uint8_t {
  kNone,
  kSavedTarget,
  kTarget,
};
enum class EffectTransformEasing : std::uint8_t {
  kLinear,
  kCosine,
  kCurve,
};
struct EffectTransform {
  bool animated = false;
  bool attached = false;
  bool keep_endpoint_bone = false;
  EffectAttachSource attach_source = EffectAttachSource::kAttachActor;
  bool track_attachment = false;
  bool absolute = false;
  bool targeted = false;
  bool track_target = false;
  bool keep_target_bone = false;
  EffectAttachSource target_source = EffectAttachSource::kAttachActor;
  EffectTransformMotion motion = EffectTransformMotion::kNone;
  EffectTransformFacing facing = EffectTransformFacing::kNone;
  // An actor (0-15), 0x10 camera, 0x11 camera offset, 0x12 effect origin,
  // 0xFF none.
  std::uint8_t attach_actor = 0;
  std::uint8_t attach_bone = 0;
  std::uint8_t target_actor = 0;
  std::uint8_t target_bone = 0;
  EffectTransformEasing easing = EffectTransformEasing::kLinear;
  // The motion runs from the saved target back to the start.
  bool from_saved_target = false;
  std::uint8_t motion_curve = 0;   // 0-based; sampled as curve motion_curve
  std::uint8_t steps = 0;          // limit: the motion takes steps + 1 steps
  std::uint8_t radius = 0;         // x32
  std::uint8_t radius_jitter = 0;  // x32
  // Spline shape nibbles: angle, angle jitter, control depths (eighths - 8).
  std::uint8_t angle = 0;
  std::uint8_t angle_jitter = 0;
  std::uint8_t control_depth1 = 0;
  std::uint8_t control_depth2 = 0;
  // 4096 per turn.
  std::uint16_t rotation_x = 0;
  std::uint16_t rotation_y = 0;
  std::uint16_t rotation_z = 0;
  EffectVectorRange rotation;
  EffectVectorRange translation;
  EffectVectorRange scale;
  friend bool operator==(const EffectTransform&,
                         const EffectTransform&) = default;
};

// --- Block 11: vibration patterns (also the segmented shake curves)

struct EffectVibrationStep {
  std::uint8_t frames = 0;
  std::uint8_t level = 0;
  friend bool operator==(const EffectVibrationStep&,
                         const EffectVibrationStep&) = default;
};
// Steps toward each level over its frames; `end_level` is the end marker's.
struct EffectVibrationEnvelope {
  std::vector<EffectVibrationStep> steps;
  std::uint8_t end_level = 0;
  friend bool operator==(const EffectVibrationEnvelope&,
                         const EffectVibrationEnvelope&) = default;
};
struct EffectVibrationPattern {
  EffectVibrationEnvelope small_motor;
  EffectVibrationEnvelope large_motor;
  friend bool operator==(const EffectVibrationPattern&,
                         const EffectVibrationPattern&) = default;
};

// --- The package

// Block 12, indexed by sound number. Slot zero is always unset. The byte
// programs exist only in the original package codec, never in authored JSON.
using EffectSoundProgram = std::optional<std::vector<std::byte>>;
using EffectSoundSequences = std::vector<std::optional<EmbeddedAudio>>;

struct EffectPackage {
  EffectTextureBinding texture_binding;
  // The behavior each renderer slot runs, in slot order (the original's
  // EFFPURGE.BIN entry points); null leaves its slot without one.
  std::vector<std::optional<std::string>> behaviors;
  std::optional<EffectSprites> sprites;                             // 1
  std::optional<std::vector<EffectSpriteProgram>> sprite_programs;  // 2
  std::optional<std::vector<EffectTimeline>> timelines;             // 3
  std::optional<std::vector<std::vector<std::uint8_t>>> curves;     // 4
  std::optional<std::vector<EffectParticle>> particles;             // 5
  std::optional<std::vector<EffectInstruction>> script;             // 8
  std::optional<EffectParameters> parameters;                       // 9
  std::optional<std::vector<EffectTransform>> transforms;           // 10
  std::optional<std::vector<EffectVibrationPattern>> vibrations;    // 11
  std::optional<EffectSoundSequences> sound_sequences;              // 12
  std::optional<std::vector<EffectSoundProgram>> sound_programs;    // offline
  // Block 13: the converted AKAO stream's id (audio/streams/akao/<id>).
  std::optional<std::string> audio_stream;
  // The JSON pointers (within the package) of the original's references past
  // the end of their block, in package order. The runtime refuses each where
  // it is used; every other reference must resolve.
  std::vector<std::string> dangling_references;
  friend bool operator==(const EffectPackage&, const EffectPackage&) = default;
};

// --- The original byte form (import and offline exactness only)

// A byte the original holds as `canonical ^ bits`.
struct EffectBytePatch {
  std::uint32_t offset = 0;
  std::uint8_t bits = 0;
  friend bool operator==(const EffectBytePatch&,
                         const EffectBytePatch&) = default;
};
// A block whose original payload is longer than its canonical encoding.
struct EffectBlockSize {
  std::uint8_t type = 0;
  std::uint32_t bytes = 0;  // payload, without the block header
  friend bool operator==(const EffectBlockSize&,
                         const EffectBlockSize&) = default;
};
// What the canonical encoding does not reproduce: the block payload sizes
// that differ, the original's size and the bytes that differ (reserved
// fields, ignored bits, gaps and padding).
struct EffectPackageImport {
  std::uint32_t bytes = 0;
  std::vector<EffectBlockSize> block_sizes;
  std::vector<EffectBytePatch> patches;
  friend bool operator==(const EffectPackageImport&,
                         const EffectPackageImport&) = default;
};

// One block of a decoded original: its payload size and the bytes the
// import patches, all in bits the typed form does not hold.
struct EffectBlockStats {
  std::uint8_t type = 0;
  std::uint32_t bytes = 0;
  std::uint32_t patched = 0;
};

struct DecodedEffectPackage {
  EffectPackage package;
  EffectPackageImport import;
  std::vector<EffectBlockStats> blocks;
};

// The block 13 stream's bytes by its id.
// clang-format's alias continuation disagrees with cpplint.
// NOLINTBEGIN
using EffectStreamBytes =
    std::function<std::expected<std::vector<std::byte>, std::string>(
        std::string_view id)>;
// NOLINTEND

// A whole package; `binding` names the texture pages and palette its sprites
// sample (none: every sprite keeps VRAM positions). `where` names it in
// errors.
[[nodiscard]] std::expected<DecodedEffectPackage, std::string>
DecodeEffectPackage(std::span<const std::byte> bytes,
                    const EffectTextureBinding* binding,
                    std::string_view where);
// The canonical encoding, or with `import` the original bytes. Named sounds
// require `read` for their sequences and offline layout files.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEffectPackage(const EffectPackage& package,
                    const EffectPackageImport* import,
                    const EffectStreamBytes& stream, std::string_view where,
                    const ImageFileReader& read = {});
// The JSON pointers of the references in `package` that name an entry past
// the end of their block (or an empty curve), in package order. A reference
// into a block the package lacks names the previous package's block (the
// runtime keeps it) and is not checked.
[[nodiscard]] std::vector<std::string> FindDanglingEffectReferences(
    const EffectPackage& package);
// Nothing when the runtime can play `package`: its budgets hold, its script
// branches land on instructions, its sprites sample bound images, its sound
// bank numbers every program, and each reference resolves or is listed in
// `dangling_references`. Otherwise the first problem.
[[nodiscard]] std::expected<void, std::string> ValidateEffectPackage(
    const EffectPackage& package, std::string_view where);

// --- JSON

// effects/<slug>.json: the effect's id, the disc file it came from and the
// package.
struct EffectDocument {
  std::string id;
  std::optional<JsonSource> origin;
  EffectPackage package;
};
// Returns no text for an offline package still holding raw sound programs.
[[nodiscard]] std::string FormatEffectDocument(const EffectDocument& document);
// With `read`, resolve each named sound to a typed owner. Without it, parse
// just the authoring document and leave the sequence owners unset.
[[nodiscard]] std::expected<EffectDocument, std::string> ParseEffectDocument(
    std::span<const std::byte> text, std::string_view where,
    const ImageFileReader& read = {});
// The committed JSON Schema (Native\Content\schemas\effects\).
[[nodiscard]] std::string FormatEffectPackageSchema();

// effects/import/<slug>.json.
[[nodiscard]] std::string FormatEffectImport(std::string_view id,
                                             const EffectPackageImport& import);
[[nodiscard]] std::expected<EffectPackageImport, std::string> ParseEffectImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where);

inline constexpr std::string_view kEffectIdPrefix = "effect.";
[[nodiscard]] std::string EffectPath(std::string_view id);
[[nodiscard]] std::string EffectImportPath(std::string_view id);
// The package number disc file EFFECT/ENNN.P names, or nothing for another
// path.
[[nodiscard]] std::optional<std::uint32_t> EffectPackageNumber(
    std::string_view path);

}  // namespace VS::Content
