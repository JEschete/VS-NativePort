#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Battle/HudOrchestration.hpp"
#include "Render/InterfaceArt.hpp"

// Battle actor markers (the awareness and talk bubbles above actors), the
// arrow that points at an actor outside the screen, and the ability-timing
// cue's anchor. The functions reach the projection, gimmick and draw services
// through ActorMarkerWorld and keep the original packed arithmetic internally.
namespace VS::Battle {
// A screen position; the original packs it as x | y << 16.
struct MarkerScreenPoint {
  std::int16_t x = 0;
  std::int16_t y = 0;
  friend bool operator==(MarkerScreenPoint, MarkerScreenPoint) = default;
};

// The actor's target point projected to the screen with its depth.
struct ProjectedMarkerAnchor {
  MarkerScreenPoint screen;
  std::int16_t depth = 0;
};

// A camera-relative actor point before the view projection.
struct MarkerWorldPoint {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
  friend bool operator==(MarkerWorldPoint, MarkerWorldPoint) = default;
};

struct MarkerSize {
  std::uint16_t width = 0;
  std::uint16_t height = 0;
  friend bool operator==(MarkerSize, MarkerSize) = default;
};

struct ActorMarkerSprite {
  int depth = 0;
  MarkerScreenPoint position;
  MarkerSize size;
  Render::InterfaceSample texture;
};

struct MarkerFrameVertex {
  MarkerScreenPoint position;
  std::uint8_t u = 0;
  std::uint8_t v = 0;
};

inline constexpr std::size_t kMarkerQuadVertices = 4;

struct ActorMarkerFrame {
  int depth = 0;
  std::array<MarkerFrameVertex, kMarkerQuadVertices> vertices{};
};

// Rotated positions in triangle-strip order.
struct OffscreenActorArrow {
  std::array<MarkerScreenPoint, kMarkerQuadVertices> vertices{};
};

// Edges an actor's marker was clamped to (the arrow's direction flags).
enum OffscreenEdge : std::uint8_t {
  kOffscreenLeft = 1,
  kOffscreenRight = 2,
  kOffscreenTop = 4,
  kOffscreenBottom = 8,
};

class ActorMarkerWorld {
 public:
  virtual ~ActorMarkerWorld() = default;
  // BATTLE.PRG func_800A1280 with tag 251: the actor's projected target point,
  // or nothing when the actor has none.
  virtual std::optional<ProjectedMarkerAnchor> ProjectActorAnchor(
      int actor) = 0;
  // BATTLE.PRG func_800A190C with tag 255: the actor's camera-relative anchor.
  virtual std::optional<MarkerWorldPoint> ActorAnchorPosition(int actor) = 0;
  // The frame's view matrix loaded for rotation and translation, then
  // RotTransPers: the point's screen position.
  virtual MarkerScreenPoint ProjectThroughView(MarkerWorldPoint point) = 0;
  // BATTLE.PRG func_8009F858: the actor's gimmick subtype, negative for none.
  virtual int GimmickSubtype(int actor) = 0;
  // False when the draw was refused.
  virtual bool DrawSprite(const ActorMarkerSprite& sprite) = 0;
  virtual bool DrawFrame(const ActorMarkerFrame& frame) = 0;
  virtual bool DrawArrow(const OffscreenActorArrow& arrow) = 0;
};

// D_800F2260 (marker kind per actor), D_800F2274 (one bit per actor: the
// marker is drawn on the actor's far side) and D_800F2270 (markers hidden).
struct ActorMarkerState {
  std::array<std::uint8_t, kActorMarkerCount> kinds{};
  std::uint32_t sides = 0;
  std::int16_t hidden = 0;
};

// D_800F2280 (anchor, depth in vz) and D_800F2272 (remaining frames).
struct AbilityTimingCue {
  ProjectedMarkerAnchor anchor;
  std::int16_t frames = 0;
};

[[nodiscard]] std::uint32_t PackMarkerPoint(MarkerScreenPoint point);
[[nodiscard]] MarkerScreenPoint UnpackMarkerPoint(std::uint32_t packed);

// False when `actor` is outside the sixteen marker slots or a draw was
// refused; the original's early returns are accepted.
[[nodiscard]] bool DrawActorMarker(ActorMarkerWorld& world,
                                   ActorMarkerState& state, int actor,
                                   int kind);
[[nodiscard]] bool DrawActorMarkers(ActorMarkerWorld& world,
                                    ActorMarkerState& state);
// `direction` is the OffscreenEdge flags; other values draw nothing.
[[nodiscard]] bool DrawOffscreenActorArrow(ActorMarkerWorld& world,
                                           MarkerScreenPoint position,
                                           int direction);
void ShowAbilityTimingCue(ActorMarkerWorld& world, bool display_enabled,
                          AbilityTimingCue& cue, int duration_frames);
}  // namespace VS::Battle
