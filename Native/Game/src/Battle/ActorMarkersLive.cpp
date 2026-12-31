// Hand-maintained (tools/port/owned.csv).
#include "Battle/ActorMarkersLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Actors/SkeletonLive.hpp"
#include "Battle/ActorMarkers.hpp"
#include "Battle/Feedback.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/Render.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Battle {
namespace {
constexpr int kAnchorTag = 251;
constexpr int kAnchorPositionTag = 255;

std::uint64_t refusals = 0;

// Report dropped draws at powers of two so a full frame cannot flood the log.
void Refuse(const char* what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("battle.markers",
                      "Actor marker drawing refused: {} ({} refusals)", what,
                      refusals);
  }
}

const Render::InterfaceArt* Artwork() {
  const auto* field = Render::LiveFieldText();
  if (!field) Refuse("no field scene");
  return field ? &field->Art() : nullptr;
}

bool Emit(int depth, const Render::DrawPolygon& draw) {
  if (Render::SubmitSceneOverlay(depth, std::span(&draw, 1),
                                 Render::OverlaySpace::kScene)) {
    return true;
  }
  Refuse("field scene refused marker geometry");
  return false;
}

class LiveActorMarkerWorld final : public ActorMarkerWorld {
 public:
  std::optional<ProjectedMarkerAnchor> ProjectActorAnchor(int actor) override {
    SVECTOR screen{};
    if (Actors::ProjectLiveActorTaggedBone(actor, kAnchorTag, &screen, 0) !=
        0) {
      return std::nullopt;
    }
    return ProjectedMarkerAnchor{.screen = {.x = screen.vx, .y = screen.vy},
                                 .depth = screen.vz};
  }
  std::optional<MarkerWorldPoint> ActorAnchorPosition(int actor) override {
    SVECTOR position{};
    if (Actors::LiveActorTaggedBonePosition(actor, kAnchorPositionTag,
                                            &position, 0) != 0) {
      return std::nullopt;
    }
    return MarkerWorldPoint{
        .x = position.vx, .y = position.vy, .z = position.vz};
  }
  MarkerScreenPoint ProjectThroughView(MarkerWorldPoint point) override {
    const auto transform =
        Core::Math::TransformOf(Render::FrameScratchpad().view_matrix);
    const auto projection = VS::Render::LiveFrameProjection();
    const auto projected = Core::Math::ProjectVertex(
        transform, projection, {.x = point.x, .y = point.y, .z = point.z});
    return {.x = projected.screen_x, .y = projected.screen_y};
  }
  int GimmickSubtype(int actor) override {
    return VS::Field::GimmickSubtypeEntry(actor);
  }
  bool DrawSprite(const ActorMarkerSprite& sprite) override {
    const auto* art = Artwork();
    if (!art) return false;
    return Emit(
        sprite.depth,
        art->Rectangle(sprite.texture,
                       {static_cast<std::int16_t>(
                            Render::ScreenCoordinate(sprite.position.x)),
                        static_cast<std::int16_t>(
                            Render::ScreenCoordinate(sprite.position.y)),
                        static_cast<std::int16_t>(sprite.size.width),
                        static_cast<std::int16_t>(sprite.size.height)}));
  }
  bool DrawFrame(const ActorMarkerFrame& frame) override {
    const auto* art = Artwork();
    if (!art) return false;
    Render::DrawPolygon draw{
        .material = {.textured = true,
                     .native_texture =
                         art->Material(Render::InterfaceSheet::kMenu,
                                       Render::InterfacePalette::kMarker),
                     .dither = true},
        .corner_count = Render::kDrawQuadCorners};
    for (std::size_t i = 0; i < frame.vertices.size(); ++i) {
      const auto& vertex = frame.vertices.at(i);
      draw.corners.at(i) = {.x = vertex.position.x,
                            .y = vertex.position.y,
                            .u = vertex.u,
                            .v = vertex.v};
    }
    Render::TintRectangle(draw, Render::kInterfaceNeutralTint);
    return Emit(frame.depth, draw);
  }
  bool DrawArrow(const OffscreenActorArrow& arrow) override {
    const auto* art = Artwork();
    if (!art) return false;
    const auto corner = [](MarkerScreenPoint point, std::uint16_t u,
                           std::uint16_t v) {
      return Render::DrawCorner{.x = point.x, .y = point.y, .u = u, .v = v};
    };
    const auto& [a, b, c, d] = arrow.vertices;
    constexpr int kArrowDepth = -4;
    constexpr std::uint16_t kFirst = 48;
    constexpr std::uint16_t kLast = 63;
    return Emit(
        kArrowDepth,
        {.material = {.textured = true,
                      .raw_texture = true,
                      .native_texture =
                          art->Material(Render::InterfaceSheet::kHud,
                                        Render::InterfacePalette::kPointer),
                      .dither = false},
         .corner_count = Render::kDrawQuadCorners,
         .corners = {corner(a, kFirst, kFirst), corner(b, kLast, kFirst),
                     corner(c, kFirst, kLast), corner(d, kLast, kLast)}});
  }
};

ActorMarkerState ReadMarkers() {
  ActorMarkerState state;
  const auto kinds =
      std::span(VS::Battle::actorMarkers).first<kActorMarkerCount>();
  std::ranges::transform(kinds, state.kinds.begin(), [](char kind) {
    return static_cast<std::uint8_t>(kind);
  });
  state.sides = static_cast<std::uint32_t>(VS::Battle::actorMarkerSides);
  state.hidden = VS::Battle::actorMarkersHidden;
  return state;
}

void WriteMarkers(const ActorMarkerState& state) {
  const auto kinds =
      std::span(VS::Battle::actorMarkers).first<kActorMarkerCount>();
  std::ranges::transform(state.kinds, kinds.begin(), [](std::uint8_t kind) {
    return static_cast<char>(kind);
  });
  VS::Battle::actorMarkerSides = static_cast<int>(state.sides);
}
}  // namespace

// A draw the frame cannot take was reported by the world and is dropped; the
// markers already drawn and the side bits stay.
// decomp: F00731 func_80095C18 (src/BATTLE/BATTLE.PRG/2842C.c:2399).
void LiveDrawActorMarker(int actor, int kind) {
  if (actor < 0 || static_cast<std::size_t>(actor) >= kActorMarkerCount) {
    Refuse("actor slot outside the sixteen marker slots");
    return;
  }
  LiveActorMarkerWorld world;
  ActorMarkerState state = ReadMarkers();
  static_cast<void>(DrawActorMarker(world, state, actor, kind));
  WriteMarkers(state);
}

// decomp: F00733 func_8009627C (src/BATTLE/BATTLE.PRG/2842C.c:2570).
void LiveDrawActorMarkers() {
  LiveActorMarkerWorld world;
  ActorMarkerState state = ReadMarkers();
  static_cast<void>(DrawActorMarkers(world, state));
  WriteMarkers(state);
}

// decomp: F00737 func_8009651C (src/BATTLE/BATTLE.PRG/2842C.c:2642).
void LiveDrawOffscreenActorArrow(SVECTOR* position, int direction) {
  if (position == nullptr) {
    Refuse("off-screen arrow without a position");
    return;
  }
  LiveActorMarkerWorld world;
  static_cast<void>(DrawOffscreenActorArrow(
      world, {.x = position->vx, .y = position->vy}, direction));
}

// decomp: F00740 func_80096FF0 (src/BATTLE/BATTLE.PRG/2842C.c:2838).
void LiveShowAbilityTimingCue(int cue_duration_frames) {
  LiveActorMarkerWorld world;
  SVECTOR& position = VS::Battle::abilityTimingCuePosition;
  AbilityTimingCue cue{
      .anchor = {.screen = {.x = position.vx, .y = position.vy},
                 .depth = position.vz},
      .frames = VS::Battle::abilityTimingCueFrames};
  ShowAbilityTimingCue(world,
                       VS::Input::LiveSettings().ability_timing_display != 0,
                       cue, cue_duration_frames);
  position.vx = cue.anchor.screen.x;
  position.vy = cue.anchor.screen.y;
  position.vz = cue.anchor.depth;
  VS::Battle::abilityTimingCueFrames = cue.frames;
}
}  // namespace VS::Battle
