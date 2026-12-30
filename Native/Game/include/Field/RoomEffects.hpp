#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "Content/RoomEffects.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Render/RoomDraw.hpp"

// Room effects (2842C.c:550-1456): geometry group flags, texture frame,
// scroll, image and swing animations, and the effect scripts that move
// geometry groups and play the room's sounds. Room set-up builds each slot's
// runtime state from the room's typed records (Content/RoomEffects.hpp, #198):
// a texture effect names its polygon or group by reference, and a script
// object steps through its script's commands by index. The effects change
// the room's geometry through RoomGeometryState: the groups' polygon records
// and the groups' runtime state. A group or polygon the room does not have
// is refused with a "field.effects" warning.
namespace VS::Field {
// D_800F1DD8: texture effects take the first 64 slots, scripts the rest.
inline constexpr std::size_t kRoomEffectSlotCount = 100;
inline constexpr std::size_t kRoomEffectScriptSlotBase = 64;
// sizeof(Field_RoomEffectObject): the heap block CreateRoomEffectObjects
// reserves for each script object.
inline constexpr std::size_t kRoomEffectObjectRecordBytes = 0x34;
inline constexpr std::size_t kRoomEffectUvCorners = 4;

// A handler's verdict: advance past the command, or keep the object waiting
// on it until the next update (a nonzero return in the original).
enum class RoomEffectCommandResult : std::uint8_t { kAdvance, kWait };

// func_80091C6C_t: a texture frame effect's state (Content::RoomTextureFrames).
// The UV corners are offsets from the current frame's cell.
struct TextureFrameEffect {
  Content::RoomPolygonRef polygon;
  std::uint8_t delay = 0;
  std::uint8_t base_u = 0;
  std::uint8_t base_v = 0;
  std::uint8_t frame_count = 0;
  std::uint8_t columns = 0;
  std::uint8_t frame_width = 0;
  std::uint8_t frame_height = 0;
  std::uint8_t tick = 0;
  std::uint8_t frame = 0;
  std::array<std::uint8_t, kRoomEffectUvCorners> u{};
  std::array<std::uint8_t, kRoomEffectUvCorners> v{};

  friend bool operator==(const TextureFrameEffect&,
                         const TextureFrameEffect&) = default;
};

// func_80091E10_t: a texture scroll effect's state
// (Content::RoomTextureScroll). The window scrolls inside the base rectangle
// and wraps at its edges.
struct TextureScrollEffect {
  Content::RoomPolygonRef polygon;
  std::uint8_t delay = 0;
  std::uint8_t base_u = 0;
  std::uint8_t base_v = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  std::uint8_t current_u = 0;
  std::uint8_t current_v = 0;
  std::uint8_t window_width = 0;
  std::uint8_t window_height = 0;
  std::int8_t step_u = 0;
  std::int8_t step_v = 0;
  std::uint8_t tick = 0;
  std::array<std::uint8_t, kRoomEffectUvCorners> u{};
  std::array<std::uint8_t, kRoomEffectUvCorners> v{};

  friend bool operator==(const TextureScrollEffect&,
                         const TextureScrollEffect&) = default;
};

// A VRAM rectangle (libgpu RECT).
struct RoomImageRect {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t w = 0;
  std::int16_t h = 0;

  friend bool operator==(const RoomImageRect&, const RoomImageRect&) = default;
};

enum class RoomImageCopies : std::uint8_t { kBoth, kFullOnly, kHalfOnly };

// func_80091FE8_t: a texture image effect's state
// (Content::RoomTextureImages). Copies animation cells (or a scrolling band)
// of a VRAM sheet over the room texture and its half-size copy.
struct TextureImageEffect {
  std::uint8_t tick = 0;
  std::uint8_t frame = 0;
  std::uint8_t frame_count = 0;
  std::uint8_t columns = 0;
  std::uint8_t delay = 0;
  std::int32_t scroll_step = 0;
  RoomImageRect rect;
  RoomImageCopies copies = RoomImageCopies::kBoth;

  friend bool operator==(const TextureImageEffect&,
                         const TextureImageEffect&) = default;
};

// D_800F1DD8_t2: a swing's state (Content::RoomSwing). A geometry group
// swinging on one axis toward a rest angle.
struct SwingEffect {
  std::uint32_t group = 0;
  std::uint8_t needs_reset = 0;
  std::uint8_t axis = 0;
  std::int32_t angular_velocity = 0;
  std::int32_t acceleration = 0;
  std::int32_t damping_shift = 0;
  std::int32_t angle = 0;
  std::int32_t rest_angle = 0;
  std::int32_t start_angle = 0;
  std::int32_t initial_velocity = 0;

  friend bool operator==(const SwingEffect&, const SwingEffect&) = default;
};

struct RoomEffectPosition {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;

  friend bool operator==(const RoomEffectPosition&,
                         const RoomEffectPosition&) = default;
};

struct RoomEffectVector {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;

  friend bool operator==(const RoomEffectVector&,
                         const RoomEffectVector&) = default;
};

// func_80092F74_t: one geometry group an effect script moves. The original's
// spare vector lanes carry the motion timer, the bounce count and the two
// damping factors.
struct RoomEffectObject {
  // The geometry group the object moves; none when it moves nothing.
  std::optional<std::uint32_t> group;
  // The next command's index in the object's script, or none when the
  // script has ended.
  std::optional<std::size_t> cursor;
  // Sixteen times the group position.
  RoomEffectPosition position;
  std::int32_t elapsed = 0;
  RoomEffectVector rotation;
  std::int16_t bounces = 0;
  RoomEffectVector velocity;
  std::int16_t velocity_damping = 0;
  RoomEffectVector angular_velocity;
  std::int16_t angular_damping = 0;

  friend bool operator==(const RoomEffectObject&,
                         const RoomEffectObject&) = default;
};

// The heap block a script's objects hold in the original, as the host names
// it.
enum class RoomEffectStorageId : std::uintptr_t { kNone = 0 };

// D_800E85CC: a texture effect slot's effect. Nothing in a script slot and in
// a slot whose target the geometry does not hold; such a slot stops on its
// first update, as the original's handler-less kinds do.
// clang-format's alias continuation disagrees with cpplint.
// NOLINTBEGIN
using RoomTextureEffectState =
    std::variant<std::monostate, TextureFrameEffect, TextureImageEffect,
                 TextureScrollEffect, SwingEffect>;
// NOLINTEND

// D_800F1DD8_t: one texture effect or effect script slot.
struct RoomEffectInstance {
  std::uint8_t active = 0;
  std::uint8_t update_enabled = 0;
  RoomTextureEffectState texture;
  // A script slot's script: its index in the room's effect scripts.
  std::size_t script = 0;
  RoomEffectStorageId storage = RoomEffectStorageId::kNone;
  // Advances whenever the objects are rebuilt or released.
  std::uint32_t generation = 0;
  std::vector<RoomEffectObject> objects;
};

// D_800F1DD8, D_800F1D00 and D_800F2258..D_800F225B.
struct RoomEffectState {
  std::array<RoomEffectInstance, kRoomEffectSlotCount> instances{};
  std::size_t texture_effect_count = 0;
  std::size_t script_count = 0;
  // The looping room sound, or -1 for none (zero until the first room, as
  // in the original's BSS).
  std::int16_t sound_id = 0;
  bool sound_restored = false;
};

// The room geometry the effects change, in group order: the groups' records,
// whose polygon colours and texture coordinates effects rewrite, and the
// groups' runtime state, which effects move, turn, hide and disable.
struct RoomGeometryState {
  std::span<Content::RoomGeometryGroup> records;
  std::span<Render::RoomGroupState> groups;
};

// Everything the room effects need from the loaded room and the rest of the
// game.
class RoomEffectHost {
 public:
  RoomEffectHost() = default;
  RoomEffectHost(const RoomEffectHost&) = delete;
  RoomEffectHost& operator=(const RoomEffectHost&) = delete;
  RoomEffectHost(RoomEffectHost&&) = delete;
  RoomEffectHost& operator=(RoomEffectHost&&) = delete;
  virtual ~RoomEffectHost() = default;

  // The room's geometry; empty when no room is loaded.
  [[nodiscard]] virtual RoomGeometryState Geometry() = 0;
  [[nodiscard]] virtual std::span<const Content::RoomZoneTexture> ZoneImages()
      const = 0;
  // The room's typed texture effects and effect scripts; empty when the room
  // has none.
  [[nodiscard]] virtual std::span<const Content::RoomTextureEffect>
  TextureEffects() = 0;
  [[nodiscard]] virtual std::span<const Content::RoomEffectScript>
  EffectScripts() = 0;

  // The room's sound bank and its sounds.
  [[nodiscard]] virtual bool HasSoundBank() = 0;
  virtual void PlayCenteredSound(std::int32_t sound_index) = 0;
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  virtual void PlaySound(std::int32_t sound_index, std::int32_t pan,
                         std::int32_t volume) = 0;
  virtual void StopSound(std::int32_t sound_index) = 0;
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
  virtual void FadeSound(std::int32_t sound_index, std::int32_t volume,
                         std::int32_t fade_ticks) = 0;

  // Copies a VRAM rectangle to (x, y).
  virtual void MoveImage(const RoomImageRect& source, std::int32_t x,
                         std::int32_t y) = 0;

  // The heap block the original allocates for a script's objects; none when
  // the heap refuses it.
  [[nodiscard]] virtual std::optional<RoomEffectStorageId> ReserveObjectStorage(
      std::size_t bytes) = 0;
  virtual void ReleaseObjectStorage(RoomEffectStorageId storage) = 0;

  // The collision floor query's code: a signed 15-bit height below a flag.
  [[nodiscard]] virtual std::uint16_t FloorHeightCode(int world_x,
                                                      int world_z) = 0;
  // Scripts run every command to its end at once (the skip state).
  [[nodiscard]] virtual bool FastForwarding() = 0;
};

// Geometry groups: the group's state, or null (false) for an index outside
// the room's groups, as the original's group count check.
[[nodiscard]] Render::RoomGroupState* FindRoomGeometryGroup(
    RoomGeometryState geometry, int group_index);
bool ShowRoomGeometryGroup(RoomGeometryState geometry, int group_index);
bool HideRoomGeometryGroup(RoomGeometryState geometry, int group_index);
bool SetRoomGeometryGroupPosition(RoomGeometryState geometry, int group_index,
                                  const RoomEffectPosition& position);
// Swaps the groups' facing masks, flags and depth biases (the record's first
// word).
bool SwapRoomGeometryGroupFlags(RoomGeometryState geometry,
                                int first_group_index, int second_group_index);
// Adds to the group's depth bias, wrapping at 16 bits.
bool AddRoomGeometryDepthBias(RoomGeometryState geometry, int group_index,
                              int depth_bias);
bool DisableRoomGeometryGroup(RoomGeometryState geometry, int group_index);
// Swaps the red and green of every corner colour of the group's polygons.
void SwapRoomGeometryRedGreen(RoomGeometryState geometry, int group_index);

// Texture effect handlers: false stops the effect.
bool AdvanceRoomTextureFrames(TextureFrameEffect& effect,
                              RoomGeometryState geometry);
bool ScrollRoomTextureCoordinates(TextureScrollEffect& effect,
                                  RoomGeometryState geometry);
bool AnimateRoomTextureImages(TextureImageEffect& effect, RoomEffectHost& host);
bool UpdateRoomRotationEffect(SwingEffect& effect, RoomGeometryState geometry);
// The empty texture and command handler: it always reports done.
[[nodiscard]] bool SkipRoomEffectCommand();

// Room set-up, the per-frame update and the slot controls.
void UpdateRoomEffects(RoomEffectState& state, RoomEffectHost& host);
void InitializeRoomEffects(RoomEffectState& state, RoomEffectHost& host);
void CreateRoomEffectObjects(RoomEffectInstance& instance,
                             RoomEffectHost& host);
void FinishRoomEffectSetup();
bool StartRoomEffect(RoomEffectState& state, RoomEffectHost& host,
                     int effect_index);
bool ReleaseRoomEffects(RoomEffectState& state, RoomEffectHost& host);
bool ToggleRoomEffectUpdates(RoomEffectState& state, int effect_index);
[[nodiscard]] std::uint8_t IsRoomEffectActive(const RoomEffectState& state,
                                              int effect_index);
void FinishRoomDoorRotation(RoomEffectState& state, RoomEffectHost& host,
                            int effect_index);
void FinishRoomTiltRotation(RoomEffectState& state, RoomEffectHost& host,
                            int effect_index);

// The effect script interpreter: runs each object of one script slot until
// it waits or ends; false once every object has ended. Each command's
// alternative selects its handler (D_800E85E8); skips and jumps do nothing.
bool ExecuteRoomEffectCommands(RoomEffectState& state, RoomEffectHost& host,
                               std::size_t instance_index);
RoomEffectCommandResult SetRoomEffectRadialVelocity(
    RoomEffectObject& object, const Content::RoomScriptRadialVelocity& command);
RoomEffectCommandResult SetRoomEffectVelocity(
    RoomEffectObject& object, const Content::RoomScriptVelocity& command);
RoomEffectCommandResult SetRoomEffectTransform(
    RoomEffectObject& object, const Content::RoomScriptSetTransform& command,
    RoomGeometryState geometry);
void WriteRoomEffectTransform(const RoomEffectObject& object,
                              RoomGeometryState geometry);
RoomEffectCommandResult HideRoomEffectObject(const RoomEffectObject& object,
                                             RoomGeometryState geometry);
RoomEffectCommandResult ExecuteRoomEffectShowGroup(
    const Content::RoomScriptShowGroup& command, RoomGeometryState geometry);
RoomEffectCommandResult AdvanceRoomEffectMotion(
    RoomEffectObject& object, const Content::RoomScriptAdvanceMotion& command,
    RoomEffectHost& host);
bool StepRoomEffectGravity(RoomEffectObject& object, RoomEffectHost& host);
bool StepRoomEffectDampedMotion(RoomEffectObject& object,
                                RoomGeometryState geometry);
RoomEffectCommandResult ExecuteRoomEffectPlaySound(
    const Content::RoomScriptPlaySound& command, RoomEffectState& state,
    RoomEffectHost& host);
RoomEffectCommandResult ExecuteRoomEffectStopSound(
    const Content::RoomScriptStopSound& command, RoomEffectState& state,
    RoomEffectHost& host);
RoomEffectCommandResult ExecuteRoomEffectStartEffect(
    const Content::RoomScriptStartEffect& command, RoomEffectState& state,
    RoomEffectHost& host);
RoomEffectCommandResult ExecuteRoomEffectHideGroup(
    const Content::RoomScriptHideGroup& command, RoomGeometryState geometry);
RoomEffectCommandResult ExecuteRoomEffectStopScript(
    const Content::RoomScriptStopScript& command, RoomEffectState& state,
    RoomEffectHost& host);

// The looping room sound.
void DuckRoomEffectSound(const RoomEffectState& state, RoomEffectHost& host,
                         bool ducked);
void RestoreRoomEffectSoundVolume(RoomEffectState& state, RoomEffectHost& host);
void RestartRoomEffectSound(const RoomEffectState& state, RoomEffectHost& host);
}  // namespace VS::Field
