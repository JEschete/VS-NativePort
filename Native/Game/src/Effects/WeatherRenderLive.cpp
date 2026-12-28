// Hand-maintained (tools/port/owned.csv).
#include "Effects/WeatherRenderLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Effects/WeatherPool.hpp"
#include "Effects/WeatherPoolLiveSupport.hpp"
#include "Effects/WeatherRender.hpp"
#include "Field/Background.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/EnvironmentLiveState.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Field/Weather.hpp"
#include "Legacy/Psx.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/LegacyPackets.hpp"
#include "Render/Render.hpp"
#include "Render/RoomTextures.hpp"
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Timers.hpp"

using VS::Core::Math::VECTOR;

using VS::Legacy::GpuHandle;

namespace VS::Effects {
namespace {
// D_800F1D98's velocity words.
constexpr std::size_t kVelocityXWord = 0;
constexpr std::size_t kVelocityYWord = 1;
constexpr std::size_t kVelocityZWord = 2;
constexpr std::uint32_t kLinkMask = 0xFFFFFF;
constexpr std::uint32_t kLengthShift = 24;
constexpr std::uint32_t kHighHalfShift = 16;
constexpr int kCollisionLayer = 0;

std::uint64_t refusedCalls = 0;
std::uint64_t droppedPackets = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void Refuse(std::string_view call, std::string_view reason) {
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn("effects", "weather draw: {} refused: {} ({} refusals)",
                      call, reason, refusedCalls);
  }
}

class LiveRenderHost final : public WeatherRenderHost {
 public:
  void BeginProjection() override {
    transform_ = Core::Math::TransformOf(Render::FrameScratchpad().view_matrix);
    projection_ = VS::Render::LiveFrameProjection();
  }

  WeatherProjection Project(const WeatherPoint& point) override {
    const auto vertex = Core::Math::ProjectVertex(transform_, projection_,
                                                  {point.x, point.y, point.z});
    return {.screen = {vertex.screen_x, vertex.screen_y},
            .depth = vertex.QuarterDepth()};
  }

  WeatherQuadProjection ProjectQuad(
      const std::array<WeatherPoint, kWeatherQuadCorners>& corners) override {
    WeatherQuadProjection result;
    for (std::size_t index = 0; index < corners.size(); ++index) {
      const auto vertex = Project(corners[index]);
      result.screens[index] = vertex.screen;
      result.depth = vertex.depth;
    }
    return result;
  }

  WeatherTransform Transform(const WeatherPoint& point) override {
    const auto result = Core::Math::RotateTranslateVertex(
                            transform_, {point.x, point.y, point.z})
                            .mac;
    return {.x = result.x, .y = result.y, .z = result.z};
  }

  std::optional<std::uint8_t> CollisionSurface(std::int32_t tile_x,
                                               std::int32_t tile_z) override {
    const Content::RoomTileCell* const cell = Field::LiveCollisionCellAt(
        static_cast<unsigned int>(tile_x), static_cast<unsigned int>(tile_z),
        kCollisionLayer);
    if (cell == nullptr) return std::nullopt;
    return static_cast<std::uint8_t>(cell->surface_kind);
  }

  std::int32_t FloorHeight(std::int16_t x, std::int16_t z) override {
    return Field::LiveFloorHeightAt(x, z);
  }

  void SubmitSplash(std::uint32_t depth, Render::DrawPolygon splash) override {
    auto bound = Field::LiveRoomTextures().BindSurface(
        splash, Render::RoomTextures::Surface::kRainSplash);
    if (!bound) {
      Refuse("rain splash", bound.error());
    } else if (!Render::SubmitFieldDraw(splash, depth)) {
      Refuse("rain splash", "field draw capacity");
    }
  }

  // addPrim in front of the scene table's entry. The original wrote past the
  // table or the primitive buffer; such a packet is dropped here.
  void Submit(std::int32_t slot, const WeatherPacket& packet) override {
    std::uint32_t* const entry =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kScene, slot);
    const std::size_t words = std::size_t{packet.size} + 1;
    std::uint32_t* const tag =
        entry != nullptr ? Render::ReserveLivePrimitiveWords(words) : nullptr;
    if (tag == nullptr || packet.size > kWeatherPacketMaxWords) {
      if (ShouldReport(droppedPackets)) {
        VS::Core::LogWarn(
            "effects",
            "weather draw: packet at slot {} has no ordering entry or "
            "buffer room; dropped ({} drops)",
            slot, droppedPackets);
      }
      return;
    }
    const auto link = static_cast<std::uint32_t>(*entry);
    tag[0] = (std::uint32_t{packet.size} << kLengthShift) | (link & kLinkMask);
    std::copy_n(packet.words.begin(), packet.size, tag + 1);
    *entry = (link & ~kLinkMask) | (GpuHandle(tag) & kLinkMask);
    VS::Render::FrameScratchpad().primitive_cursor = tag + words;
  }

 private:
  Core::Math::Transform3 transform_{};
  Core::Math::PerspectiveProjection projection_{};
};

[[nodiscard]] WeatherFrame LiveFrame() {
  return {.paused = VS::Field::areRoomUpdatesPaused != 0,
          .tick_speed = VS::State::tickSpeed,
          .velocity = {.x = VS::Field::weatherParameters[kVelocityXWord],
                       .y = VS::Field::weatherParameters[kVelocityYWord],
                       .z = VS::Field::weatherParameters[kVelocityZWord]}};
}

// The first background reference VECTOR read as an SVECTOR, as the original
// did: its x word's halves and its y word's low half.
[[nodiscard]] WeatherPoint LiveReference() {
  const VECTOR& vector = VS::Field::backgroundReferenceVectors[0];
  const auto x = static_cast<std::uint32_t>(vector.vx);
  const auto y = static_cast<std::uint32_t>(vector.vy);
  return {.x = static_cast<std::int16_t>(static_cast<std::uint16_t>(x)),
          .y = static_cast<std::int16_t>(
              static_cast<std::uint16_t>(x >> kHighHalfShift)),
          .z = static_cast<std::int16_t>(static_cast<std::uint16_t>(y))};
}

// Runs a draw over typed copies of the live buffer's particles and stores
// them back. `draw` returns whether the particles fitted.
template <typename Draw>
void RunDraw(std::string_view call, Draw draw) {
  const std::span<VS::Field::WeatherParticleRecord> buffer =
      weather_live::Buffer();
  std::vector<WeatherParticle> particles = weather_live::LoadParticles(buffer);
  weather_live::PoolHost pool;
  LiveRenderHost render;
  const bool fitted = draw(pool, render, std::span(particles));
  weather_live::StoreParticles(buffer, particles);
  if (!fitted) {
    Refuse(call, buffer.empty() ? "no particle buffer"
                                : "more particles than the buffer holds");
  }
}
}  // namespace

// decomp: BATTLE.PRG func_8008F440 (src/BATTLE/BATTLE.PRG/146C.c:17635).
void LiveDrawRainParticles() {
  const WeatherFrame frame = LiveFrame();
  const std::optional<Field::WeatherArea> area = weather_live::Area();
  RunDraw("DrawRainParticles",
          [&](WeatherPoolHost& pool, WeatherRenderHost& render,
              std::span<WeatherParticle> particles) {
            return DrawRainParticles(pool, render, frame, particles,
                                     VS::Field::weatherParticleCount, area);
          });
}

// decomp: BATTLE.PRG func_8008F9A4 (src/BATTLE/BATTLE.PRG/146C.c:17741).
void LiveInitializeRisingEmberParticles(int particle_count, int weather_kind) {
  const std::optional<Field::WeatherArea> area = weather_live::Area();
  if (!area) {
    Refuse("InitializeRisingEmberParticles", "no room record");
    return;
  }
  WeatherPoolState state = weather_live::LoadState();
  RunDraw("InitializeRisingEmberParticles",
          [&](WeatherPoolHost& pool, WeatherRenderHost& /*render*/,
              std::span<WeatherParticle> particles) {
            return InitializeRisingEmberParticles(pool, state, particles, *area,
                                                  particle_count, weather_kind);
          });
  weather_live::StoreState(state);
}

// decomp: BATTLE.PRG func_8008FA14 (src/BATTLE/BATTLE.PRG/146C.c:17755).
void LiveResetRisingEmberParticle(
    VS::Field::WeatherParticleRecord* weather_particle) {
  const std::optional<Field::WeatherArea> area = weather_live::Area();
  if (!area) {
    Refuse("ResetRisingEmberParticle", "no room record");
    return;
  }
  if (!weather_live::InBuffer(weather_particle)) {
    Refuse("ResetRisingEmberParticle", "particle outside the particle buffer");
    return;
  }
  weather_live::PoolHost pool;
  weather_live::StoreParticle(
      *weather_particle,
      ResetRisingEmberParticle(
          pool, weather_live::ParticleOf(*weather_particle), *area));
}

// decomp: BATTLE.PRG func_8008FAC8 (src/BATTLE/BATTLE.PRG/146C.c:17766).
void LiveDrawRisingEmberParticles() {
  const std::optional<Field::WeatherArea> area = weather_live::Area();
  if (!area) {
    Refuse("DrawRisingEmberParticles", "no room record");
    return;
  }
  const WeatherFrame frame = LiveFrame();
  RunDraw("DrawRisingEmberParticles",
          [&](WeatherPoolHost& pool, WeatherRenderHost& render,
              std::span<WeatherParticle> particles) {
            return DrawRisingEmberParticles(pool, render, frame, particles,
                                            VS::Field::weatherParticleCount,
                                            *area);
          });
}

// decomp: BATTLE.PRG func_8008FDC4 (src/BATTLE/BATTLE.PRG/146C.c:17938).
void LiveDrawSnowParticles() {
  const WeatherFrame frame = LiveFrame();
  const std::optional<Field::WeatherArea> area = weather_live::Area();
  RunDraw("DrawSnowParticles",
          [&](WeatherPoolHost& pool, WeatherRenderHost& render,
              std::span<WeatherParticle> particles) {
            return DrawSnowParticles(pool, render, frame, particles,
                                     VS::Field::weatherParticleCount, area);
          });
}

// decomp: BATTLE.PRG func_80090434 (src/BATTLE/BATTLE.PRG/146C.c:18072).
void LiveDrawScreenWeatherParticles() {
  const WeatherFrame frame = LiveFrame();
  const WeatherPoint reference = LiveReference();
  WeatherPoolState state = weather_live::LoadState();
  RunDraw("DrawScreenWeatherParticles",
          [&](WeatherPoolHost& pool, WeatherRenderHost& render,
              std::span<WeatherParticle> particles) {
            return DrawScreenWeatherParticles(pool, render, frame, reference,
                                              state, particles);
          });
  weather_live::StoreState(state);
}
}  // namespace VS::Effects
