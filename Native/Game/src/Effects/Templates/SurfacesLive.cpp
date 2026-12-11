// Hand-maintained (tools/port/owned.csv).
#include "Effects/Templates/SurfacesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Core/Math/ScalarMath.hpp"
#include "Core/RandomLive.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/Templates/Grid.hpp"
#include "Effects/Templates/Mesh10.hpp"
#include "Effects/Templates/RingCore.hpp"
#include "Effects/Templates/SurfaceCore.hpp"
#include "Effects/Templates/TemplateLiveState.hpp"
#include "Effects/Templates/TemplateServicesLive.hpp"
#include "Render/LegacyPackets.hpp"

namespace VS::Effects::Templates {
namespace {
using Core::Math::Vec3;

constexpr std::size_t kWordBytes = 4;

static_assert(sizeof(VS::Render::GridPacket) == kGridPacketWords * kWordBytes);
static_assert(sizeof(VS::Render::Mesh10Packet) ==
              kMesh10PacketWords * kWordBytes);
static_assert(sizeof(VS::Render::SurfacePacket) ==
              kRingPacketWords * kWordBytes);
static_assert(sizeof(VS::Render::MirrorSurfacePacket) ==
              kRingPacketWords * kWordBytes);
static_assert(sizeof(VS::Render::RotatingSurfacePacket) ==
              kRingPacketWords * kWordBytes);

template <typename Live>
concept AnimatedRecord = requires(Live& live) { live.texture; };

template <typename Live>
concept TurningRecord = requires(Live& live) { live.angle; };

[[nodiscard]] GridState RecordOf(const LiveGridState& live) {
  return {.lifetime = live.lifetime,
          .definition_index = live.effect,
          .u = live.u,
          .v = live.v,
          .u_scroll = live.u_scroll,
          .v_scroll = live.v_scroll,
          .tpage = static_cast<std::uint16_t>(live.tpage),
          .clut = static_cast<std::uint16_t>(live.clut),
          .x_spacing = live.x_spacing,
          .x_speed = live.x_speed,
          .z_spacing = live.z_spacing,
          .z_speed = live.z_speed,
          .x_phase = live.x_phase,
          .z_phase = live.z_phase,
          .age = live.age};
}

void StoreRecord(LiveGridState& live, const GridState& state) {
  live.lifetime = state.lifetime;
  live.effect = state.definition_index;
  live.u = state.u;
  live.v = state.v;
  live.u_scroll = state.u_scroll;
  live.v_scroll = state.v_scroll;
  live.tpage = static_cast<std::int16_t>(state.tpage);
  live.clut = static_cast<std::int16_t>(state.clut);
  live.x_spacing = state.x_spacing;
  live.x_speed = state.x_speed;
  live.z_spacing = state.z_spacing;
  live.z_speed = state.z_speed;
  live.x_phase = state.x_phase;
  live.z_phase = state.z_phase;
  live.age = state.age;
}

[[nodiscard]] Mesh10State RecordOf(const LiveMesh10State& live) {
  return {.lifetime = live.lifetime,
          .definition_index = live.effect,
          .age = live.age,
          .rotation = {live.rotation.vx, live.rotation.vy, live.rotation.vz}};
}

void StoreRecord(LiveMesh10State& live, const Mesh10State& state) {
  live.lifetime = state.lifetime;
  live.effect = state.definition_index;
  live.age = state.age;
  live.rotation.vx = state.rotation.x;
  live.rotation.vy = state.rotation.y;
  live.rotation.vz = state.rotation.z;
}

// The three sheet records: the surface and the mirrored surface keep no
// angle, and each keeps as many row intensities as it has rows.
template <typename Live>
[[nodiscard]] SheetState RecordOf(const Live& live) {
  SheetState state{.lifetime = live.lifetime,
                   .definition_index = live.effect,
                   .radius = live.radius,
                   .radius_speed = live.radius_speed,
                   .height = live.height,
                   .height_speed = live.height_speed,
                   .age = live.age};
  if constexpr (TurningRecord<Live>) {
    state.angle = live.angle;
  }
  std::ranges::copy(live.factors, state.factors.begin());
  return state;
}

template <typename Live>
void StoreRecord(Live& live, const SheetState& state) {
  constexpr std::size_t kRows = std::tuple_size_v<decltype(Live::factors)>;
  live.lifetime = state.lifetime;
  live.effect = state.definition_index;
  live.radius = state.radius;
  live.radius_speed = state.radius_speed;
  live.height = state.height;
  live.height_speed = state.height_speed;
  live.age = state.age;
  if constexpr (TurningRecord<Live>) {
    live.angle = state.angle;
  }
  std::ranges::copy(std::span(state.factors).template first<kRows>(),
                    std::span(live.factors).begin());
}

// One template's host over its state (`Live`) in the slot; every
// service is LiveTemplateServices'.
template <typename Record, typename Live>
class LiveSurfaceHost final : public SurfaceRecordHost<Record> {
 public:
  LiveSurfaceHost(LiveRendererSlot& slot, std::string_view name)
      : slot_(slot), services_(name) {}

  // decomp: src/EFFECT/grids.h:40-62, src/EFFECT/meshes10.h:52-256,
  // src/EFFECT/surfaces.h:62-373, mirroredSurfaces.h:56-94 and
  // src/EFFECT/rotatingSurfaces.h:65-103 (the create command). The original
  // allocated the state unchecked and left the reserved fields as the heap held
  // them.
  void Create(const Record& state,
              std::optional<SurfaceAnimation> animation) override {
    auto* live = static_cast<Live*>(services_.AllocateState(sizeof(Live)));
    if (live == nullptr) {
      return;
    }
    *live = Live{};
    slot_.state.Adopt(live);
    StoreState(state);
    if constexpr (AnimatedRecord<Live>) {
      if (animation.has_value()) {
        services_.StartAnimation(live->texture, *animation);
      }
    }
  }

  [[nodiscard]] std::optional<Record> State() const override {
    const Live* live = LiveState();
    if (live == nullptr) {
      return std::nullopt;
    }
    return RecordOf(*live);
  }

  void StoreState(const Record& state) override {
    Live* live = LiveState();
    if (live != nullptr) {
      StoreRecord(*live, state);
    }
  }

  [[nodiscard]] std::optional<SurfaceDefinition> CreateDefinition(
      std::uint8_t definition_index) override {
    return services_.CreateDefinition(definition_index);
  }
  [[nodiscard]] std::span<const std::uint8_t> FactorCurve(
      std::uint8_t curve) override {
    return services_.FactorCurve(curve);
  }
  [[nodiscard]] std::optional<SurfaceTickInputs> BeginTick(
      std::uint8_t definition_index) override {
    return services_.BeginTick(definition_index);
  }
  [[nodiscard]] std::int32_t SampleCurve(std::int32_t curve,
                                         std::int32_t distance) override {
    return services_.SampleCurve(curve, distance);
  }
  [[nodiscard]] std::int32_t Rand() override {
    return VS::Core::NextBiosRand();
  }
  void PublishScratch(const SurfaceScratch& scratch) override {
    PublishSurfaceScratch(scratch);
  }
  void BeginProjection(bool effect_view) override {
    services_.BeginProjection(effect_view);
  }
  [[nodiscard]] RingProjection Project(RingPoint point) override {
    return services_.Project(point);
  }
  [[nodiscard]] std::optional<RingTexture> AdvanceTexture() override {
    if constexpr (AnimatedRecord<Live>) {
      Live* live = LiveState();
      if (live != nullptr) {
        return services_.AdvanceTexture(live->texture);
      }
    }
    return std::nullopt;
  }
  void Submit(std::span<const std::uint32_t> packet,
              std::int32_t depth) override {
    services_.Submit(packet, depth);
  }
  [[nodiscard]] Vec3 TransformByActor(RingPoint point) override {
    return services_.TransformByActor(point);
  }
  void EmitParticleEvent(std::uint8_t event, Vec3 position) override {
    services_.EmitParticleEvent(event, position);
  }

 private:
  [[nodiscard]] Live* LiveState() const { return slot_.state.As<Live>(); }

  LiveRendererSlot& slot_;
  LiveTemplateServices services_;
};

// Runs one renderer command of `instance` over the slot's `Live` state;
// `inputs` (a profile or a model) go between the packed parameter and the
// host.
template <typename Record, typename Live, typename Instance, typename... Args>
bool RunSurfaceEntry(LiveRendererSlot& slot, SurfaceCommand command,
                     std::int32_t packed, std::string_view name,
                     Instance instance, const Args&... inputs) {
  LiveSurfaceHost<Record, Live> host(slot, name);
  return instance(command, packed, inputs..., host);
}
}  // namespace

bool RunGridBehavior(LiveRendererSlot& slot, SurfaceCommand command,
                     std::int32_t packed, GridInstance instance) {
  return RunSurfaceEntry<GridState, LiveGridState>(slot, command, packed,
                                                   "grid", instance);
}

bool RunSurfaceBehavior(LiveRendererSlot& slot, SurfaceCommand command,
                        std::int32_t packed, SurfaceProfile profile,
                        SheetInstance instance) {
  return RunSurfaceEntry<SheetState, LiveSurfaceState>(
      slot, command, packed, "surface", instance, profile);
}

bool RunMirrorSurfaceBehavior(LiveRendererSlot& slot, SurfaceCommand command,
                              std::int32_t packed, SurfaceProfile profile,
                              SheetInstance instance) {
  return RunSurfaceEntry<SheetState, LiveMirrorSurfaceState>(
      slot, command, packed, "mirrored surface", instance, profile);
}

bool RunRotatingSurfaceBehavior(LiveRendererSlot& slot, SurfaceCommand command,
                                std::int32_t packed,
                                RotatingSurfaceInstance instance) {
  return RunSurfaceEntry<SheetState, LiveRotatingSurfaceState>(
      slot, command, packed, "rotating surface", instance);
}

bool RunMesh10Behavior(LiveRendererSlot& slot, SurfaceCommand command,
                       std::int32_t packed, Mesh10Model model,
                       Mesh10Instance instance) {
  return RunSurfaceEntry<Mesh10State, LiveMesh10State>(slot, command, packed,
                                                       "mesh", instance, model);
}
}  // namespace VS::Effects::Templates
