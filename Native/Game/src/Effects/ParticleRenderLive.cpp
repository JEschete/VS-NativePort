// decomp: func_800D6E44 (src/BATTLE/BATTLE.PRG/6E4CC.c:73) live binding.
// C counterpart: rood-boi pc/src/effect_particles.c:86-368,
// revision 3be5ba38b008cad919a2b1ca196432c8d4817335 (CC0-1.0).
#include "Effects/ParticleRenderLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/Package.hpp"
#include "Effects/ParticleRender.hpp"
#include "Effects/ParticleTextureAnimationLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/TransformsLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Camera.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/PageSpace.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "nlohmann/json.hpp"

using VS::Core::Math::MATRIX;
using VS::Core::Math::SVECTOR;

using VS::Legacy::GpuHandle;

namespace VS::Effects {
namespace {
constexpr unsigned kAttached = 0x20000;
constexpr unsigned kCullBelow = 0x80000;
constexpr unsigned kFollowVelocity = 0x10000;
constexpr int kFixedShift = 12;
constexpr int kVelocityShift = 5;
constexpr unsigned kPrimitiveBytes = 0x20000;
constexpr unsigned kQuadWords = 10;
constexpr unsigned kModeWords = 3;
constexpr unsigned kLinkMask = 0xFFFFFF;
constexpr unsigned kLengthShift = 24;
constexpr unsigned kHalfShift = 16;
constexpr unsigned kHalfMask = 0xFFFF;
constexpr unsigned kSemiTransparentQuad = 0x2E000000;
constexpr unsigned kTexturedQuad = 0x2C000000;
constexpr std::uint32_t kEnableTextureWindow = 0xE1000200;
constexpr std::uint32_t kRestoreDrawMode = 0xE1000000;
constexpr std::size_t kSpatialDimensions = 3;

enum QuadWord {
  kTag,
  kColor,
  kPosition0,
  kTexture0,
  kPosition1,
  kTexture1,
  kPosition2,
  kTexture2,
  kPosition3,
  kTexture3
};

[[noreturn]] void Fail(const char* message) {
  VS::Core::Errorf("effects", "%s", message);
  std::abort();
}

void Require(bool condition, const char* message) {
  if (!condition) Fail(message);
}

std::int16_t Half(int value) {
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

unsigned Packed(int x, int y) {
  return (static_cast<unsigned>(x) & kHalfMask) |
         (static_cast<unsigned>(y) << kHalfShift);
}

void Link(std::uint32_t* packet, unsigned length, std::uint32_t* ordering) {
  packet[0] = (*ordering & kLinkMask) | (length << kLengthShift);
  *ordering = (*ordering & ~kLinkMask) | GpuHandle(packet);
}

void CheckCapacity(unsigned quads) {
  const auto base = reinterpret_cast<std::uintptr_t>(
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1]);
  const auto cursor = reinterpret_cast<std::uintptr_t>(
      VS::Render::FrameScratchpad().primitive_cursor);
  const auto bytes = (static_cast<std::uint64_t>(quads) * kQuadWords +
                      std::uint64_t{kModeWords} * 2) *
                     sizeof(std::uint32_t);
  Require(base != 0 && cursor >= base && cursor - base <= kPrimitiveBytes &&
              bytes <= kPrimitiveBytes - (cursor - base),
          "Particle rendering exceeds the native frame packet buffer");
}

void Mode(std::uint32_t word, std::uint32_t* ordering) {
  auto* packet = static_cast<std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  Link(packet, 1, ordering);
  packet[1] = word;
  packet[2] = 0;
  VS::Render::FrameScratchpad().primitive_cursor = packet + kModeWords;
}

std::optional<std::uint32_t> ColorSample(unsigned curve, unsigned age) {
  if (curve == 0) return std::nullopt;
  const LiveEffectCurves* curves = VS::Effects::package->curves;
  Require(curves != nullptr && curve <= LiveEffectCurveCount() &&
              curve <= curves->size() && !(*curves)[curve - 1].empty(),
          "Particle color references an invalid effect curve");
  return static_cast<std::uint32_t>(VS::Effects::LiveSampleEffectCurve(
      static_cast<int>(curve), static_cast<int>(age)));
}

void TraceParticle(const LiveParticle& node, SVECTOR point,
                   VS::Core::Math::Word xy, VS::Core::Math::Word depth,
                   VS::Core::Math::Word flags, std::string_view outcome,
                   const std::uint32_t* first_quad = nullptr,
                   unsigned quad_count = 0) {
  if (!VS::Render::GamePages().IsEffectPathTraceEnabled() ||
      !VS::Core::IsLogEnabled(VS::Core::LogLevel::Trace, "effect-path")) {
    return;
  }
  const bool attached = (node.emit_flags & kAttached) != 0;
  const auto matrix = [](const MATRIX& value) -> nlohmann::json {
    return {{"rotation",
             {{value.m[0][0], value.m[0][1], value.m[0][2]},
              {value.m[1][0], value.m[1][1], value.m[1][2]},
              {value.m[2][0], value.m[2][1], value.m[2][2]}}},
            {"translation", {value.t[0], value.t[1], value.t[2]}}};
  };
  const MATRIX* view = &VS::Render::FrameScratchpad().view_matrix;
  std::array<std::int64_t, kSpatialDimensions> world{point.vx, point.vy,
                                                     point.vz};
  nlohmann::json transform = nullptr;
  if (attached) {
    const auto& slot = currentInstance->transforms[node.transform_index];
    view = &slot.view;
    transform = matrix(slot.world);
    const std::array<int, kSpatialDimensions> local{point.vx, point.vy,
                                                    point.vz};
    for (std::size_t row = 0; row < world.size(); ++row) {
      std::int64_t value = 0;
      for (std::size_t axis = 0; axis < local.size(); ++axis) {
        value += std::int64_t{slot.world.m[row][axis]} * local[axis];
      }
      world[row] = (value >> kFixedShift) + slot.world.t[row];
    }
  }
  auto commands = nlohmann::json::array();
  for (unsigned index = 0; index < quad_count; ++index) {
    commands.push_back(reinterpret_cast<std::uintptr_t>(
        first_quad + std::size_t{index} * kQuadWords + 1));
  }
  const VS::Render::ScreenOffset offset =
      VS::Render::GetLiveProjectionScreenOffset();
  nlohmann::json record{
      {"kind", "particle"},
      {"pool", reinterpret_cast<std::uintptr_t>(particlePool)},
      {"slot", &node - particlePool},
      {"instance", reinterpret_cast<std::uintptr_t>(currentInstance)},
      {"effect_id", currentInstance
                        ? nlohmann::json(currentInstance->context.effect_id)
                        : nlohmann::json(nullptr)},
      {"age", node.age},
      {"lifetime", node.lifetime},
      {"emit_flags", node.emit_flags},
      {"attached", attached},
      {"transform_index", node.transform_index},
      {"position_q12",
       {node.motion.position.vx, node.motion.position.vy,
        node.motion.position.vz}},
      {"velocity_raw",
       {node.motion.velocity.vx, node.motion.velocity.vy,
        node.motion.velocity.vz}},
      {"local_point", {point.vx, point.vy, point.vz}},
      {"world_point", world},
      {"world_transform", std::move(transform)},
      {"view_transform", matrix(*view)},
      {"camera_transform", matrix(VS::Render::FrameScratchpad().view_matrix)},
      {"projection_distance", VS::Render::projectionDistance},
      {"projection_offset", {offset.x, offset.y}},
      {"screen",
       outcome == "below-ground"
           ? nlohmann::json(nullptr)
           : nlohmann::json::array({Half(xy), Half(xy >> kHalfShift)})},
      {"depth", depth},
      {"projection_flags", flags},
      {"outcome", outcome},
      {"command_addresses", std::move(commands)}};
  VS::Core::LogTrace("effect-path", "{}", record.dump());
}

std::size_t PoolSlot(const LiveParticle* node) {
  const auto base = reinterpret_cast<std::uintptr_t>(particlePool);
  const auto address = reinterpret_cast<std::uintptr_t>(node);
  Require(address >= base && (address - base) % sizeof(*node) == 0 &&
              (address - base) / sizeof(*node) <
                  static_cast<unsigned>(particleCapacity),
          "Particle render list exceeds its native pool");
  return (address - base) / sizeof(*node);
}

std::vector<std::size_t> CollectParticleSlots(const LiveParticle* head) {
  std::vector<std::size_t> slots;
  if (head == nullptr) return slots;
  Require(VS::Effects::package != nullptr &&
              !VS::Effects::package->textures.empty(),
          "Particle rendering requires a loaded effect package");
  Require(particlePool != nullptr && particleCapacity > 0,
          "Particle rendering requires its native pool");
  for (const auto* node = head; node != nullptr; node = node->next) {
    Require(slots.size() < static_cast<unsigned>(particleCapacity),
            "Particle render list exceeds its native pool");
    slots.push_back(PoolSlot(node));
  }
  return slots;
}

class LiveParticleRenderer final : public ParticleRenderer {
 public:
  void AdvanceTextureAnimation(std::size_t particle) override {
    LiveAdvanceParticleTextureAnimation(&Node(particle).texture_animation);
  }

  [[nodiscard]] std::optional<ParticleProjection> Project(
      std::size_t particle) override {
    const auto& node = Node(particle);
    point_ = {Half((node.motion.position.vx >> kFixedShift) +
                   node.texture_animation.frame_offset_x),
              Half((node.motion.position.vy >> kFixedShift) +
                   node.texture_animation.frame_offset_y),
              Half(node.motion.position.vz >> kFixedShift), 0};
    xy_ = depth_ = flags_ = 0;
    const MATRIX* matrix = &Render::FrameScratchpad().view_matrix;
    if ((node.emit_flags & kAttached) != 0) {
      Require(currentInstance != nullptr &&
                  node.transform_index < std::size(currentInstance->transforms),
              "Attached particle has no valid native transform");
      const auto& transform = currentInstance->transforms[node.transform_index];
      if ((node.emit_flags & kCullBelow) != 0) {
        const auto world = Core::Math::RotateTranslateVertex(
            Core::Math::TransformOf(transform.world),
            Core::Math::PositionOf(point_));
        if (world.mac.y > 0) return std::nullopt;
      }
      matrix = &transform.view;
    } else if ((node.emit_flags & kCullBelow) != 0 && point_.vy > 0) {
      return std::nullopt;
    }
    transform_ = Core::Math::TransformOf(*matrix);
    projection_ = VS::Render::LiveFrameProjection();
    const auto result = Core::Math::ProjectVertex(
        transform_, projection_, Core::Math::PositionOf(point_));
    xy_ = result.PackedScreen();
    depth_ = result.QuarterDepth();
    flags_ = static_cast<Core::Math::Word>(result.flag);
    return ParticleProjection{{result.screen_x, result.screen_y},
                              result.QuarterDepth()};
  }

  [[nodiscard]] ParticleAppearance Appearance(
      std::size_t particle) const override {
    const auto& node = Node(particle);
    return {static_cast<ParticleDepthMode>(
                node.variant != 0 ? node.variant
                                  : node.texture_animation.frame_flags),
            (static_cast<unsigned>(node.emit_flags) & kFollowVelocity) != 0,
            node.transparency, node.texture_animation.rotation};
  }

  [[nodiscard]] std::int32_t NearClip() const override {
    return VS::Render::nearClip;
  }

  [[nodiscard]] std::int32_t ProjectionDistance() const override {
    return VS::Render::projectionDistance;
  }

  [[nodiscard]] std::optional<ParticleTextureFrame> TextureFrame(
      std::size_t particle) const override {
    const auto* info = Node(particle).texture_animation.texture_info;
    if (info == nullptr) return std::nullopt;
    return ParticleTextureFrame{info->first, info->count};
  }

  [[nodiscard]] ParticleScreenPoint ProjectVelocityLead(
      std::size_t particle) override {
    const auto& node = Node(particle);
    const Core::Math::Position3 lead{
        Half(point_.vx + (node.motion.velocity.vx >> kVelocityShift)),
        Half(point_.vy + (node.motion.velocity.vy >> kVelocityShift)),
        Half(point_.vz + (node.motion.velocity.vz >> kVelocityShift))};
    const auto projected =
        Core::Math::ProjectVertex(transform_, projection_, lead);
    return {projected.screen_x, projected.screen_y};
  }

  void SetRotation(std::size_t particle, std::int16_t rotation) override {
    Node(particle).texture_animation.rotation = rotation;
  }

  [[nodiscard]] ParticleColorSamples ColorSamples(
      std::size_t particle) override {
    const auto& node = Node(particle);
    const auto age = static_cast<std::uint8_t>(node.age + 1);
    return {ColorSample(node.color_curves[0], age),
            ColorSample(node.color_curves[1], age),
            ColorSample(node.color_curves[2], age)};
  }

  [[nodiscard]] ParticleTexture Texture(std::uint32_t index) const override {
    const std::span<const LivePackageTexture> textures =
        VS::Effects::package->textures;
    Require(index < textures.size(),
            "Particle frame references a sprite the effect package lacks");
    const LivePackageTexture& texture = textures[index];
    ParticleTexture typed{};
    for (std::size_t corner = 0; corner < kParticleQuadCorners; ++corner) {
      typed.corners.at(corner) = {texture.corners.at(corner).x,
                                  texture.corners.at(corner).y};
    }
    typed.u = texture.u;
    typed.v = texture.v;
    typed.w = texture.w;
    typed.h = texture.h;
    typed.clut = texture.clut;
    typed.tpage = texture.tpage;
    return typed;
  }

  void Culled(std::size_t particle, ParticleCullReason reason) override {
    TraceParticle(Node(particle), point_, xy_, depth_, flags_,
                  reason == ParticleCullReason::kBelowGround ? "below-ground"
                                                             : "depth-clip");
  }

  void BeginParticle(std::size_t particle, int bucket,
                     std::uint32_t quad_count) override {
    CheckCapacity(quad_count);
    Mode(kEnableTextureWindow, Ordering(bucket));
    TraceParticle(Node(particle), point_, xy_, depth_, flags_, "draw",
                  static_cast<const std::uint32_t*>(
                      VS::Render::FrameScratchpad().primitive_cursor),
                  quad_count);
  }

  void DrawQuad(int bucket, const ParticleQuad& quad) override {
    auto* packet = static_cast<std::uint32_t*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    Link(packet, kQuadWords - 1, Ordering(bucket));
    packet[kColor] = quad.color | (quad.semi_transparent ? kSemiTransparentQuad
                                                         : kTexturedQuad);
    constexpr std::array<QuadWord, kParticleQuadCorners> kPositions{
        kPosition0, kPosition1, kPosition2, kPosition3};
    for (std::size_t corner = 0; corner < kParticleQuadCorners; ++corner) {
      packet[kPositions.at(corner)] =
          Packed(quad.vertices.at(corner).x, quad.vertices.at(corner).y);
    }
    packet[kTexture0] =
        quad.uv[0] | (static_cast<unsigned>(quad.clut) << kHalfShift);
    packet[kTexture1] =
        quad.uv[1] | (static_cast<unsigned>(quad.tpage) << kHalfShift);
    packet[kTexture2] = quad.uv[2];
    packet[kTexture3] = quad.uv.back();
    VS::Render::FrameScratchpad().primitive_cursor = packet + kQuadWords;
  }

  void EndParticle(int bucket) override {
    Mode(kRestoreDrawMode, Ordering(bucket));
  }

  void Finish(std::size_t particles, std::size_t quads) override {
    VS::Core::Debugf("particles", "rendered_nodes=%zu quads=%zu", particles,
                     quads);
  }

 private:
  static LiveParticle& Node(std::size_t particle) {
    return particlePool[particle];
  }

  static std::uint32_t* Ordering(int bucket) {
    return static_cast<std::uint32_t*>(
               VS::Render::FrameScratchpad().ordering_table) +
           bucket;
  }

  SVECTOR point_{};
  Core::Math::Transform3 transform_{};
  Core::Math::PerspectiveProjection projection_{};
  VS::Core::Math::Word xy_ = 0;
  VS::Core::Math::Word depth_ = 0;
  VS::Core::Math::Word flags_ = 0;
};
}  // namespace

void DrawLiveEffectParticleList(LiveParticle* head) {
  DrawLiveAnimatedSpriteParticles(head);
}

void DrawLiveAnimatedSpriteParticles(LiveParticle* head) {
  if (head == nullptr) return;
  const auto slots = CollectParticleSlots(head);
  LiveParticleRenderer renderer;
  DrawAnimatedSpriteParticles(slots, renderer);
}

}  // namespace VS::Effects
