// Generated once from the per-overlay renderer entries it replaced (#61);
// hand-maintained since.
#include "Effects/Behaviors.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "Core/Log.hpp"
#include "Core/Math/Records.hpp"
#include "Effects/AnalyzeGrid.hpp"
#include "Effects/AnalyzeGridLive.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/BoneTrailLive.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/Plugins/Plg044.hpp"
#include "Effects/Plugins/Plg047.hpp"
#include "Effects/Plugins/Plg049.hpp"
#include "Effects/Plugins/Plg050.hpp"
#include "Effects/Plugins/Plg051.hpp"
#include "Effects/Plugins/Plg053.hpp"
#include "Effects/Plugins/Plg057.hpp"
#include "Effects/Plugins/Plg061.hpp"
#include "Effects/Plugins/Plg065.hpp"
#include "Effects/Plugins/Plg069.hpp"
#include "Effects/Plugins/Plg073.hpp"
#include "Effects/Plugins/Plg077.hpp"
#include "Effects/Plugins/Plg081.hpp"
#include "Effects/Plugins/Plg082.hpp"
#include "Effects/Plugins/Plg085.hpp"
#include "Effects/Plugins/Plg086.hpp"
#include "Effects/Plugins/Plg087.hpp"
#include "Effects/Plugins/Plg128.hpp"
#include "Effects/Plugins/Plg128Camera.hpp"
#include "Effects/Plugins/Plg128CameraLive.hpp"
#include "Effects/Plugins/Plg129.hpp"
#include "Effects/Plugins/Plg134.hpp"
#include "Effects/Plugins/Plg135.hpp"
#include "Effects/Plugins/Plg137.hpp"
#include "Effects/Plugins/Plg138.hpp"
#include "Effects/Plugins/Plg141.hpp"
#include "Effects/Plugins/Plg142.hpp"
#include "Effects/Plugins/Plg143.hpp"
#include "Effects/Plugins/Plg146.hpp"
#include "Effects/Plugins/Plg147.hpp"
#include "Effects/Plugins/Plg148.hpp"
#include "Effects/Plugins/Plg149.hpp"
#include "Effects/Plugins/Plg150.hpp"
#include "Effects/Plugins/Plg153.hpp"
#include "Effects/Plugins/Plg154.hpp"
#include "Effects/Plugins/Plg158.hpp"
#include "Effects/Plugins/Plg160.hpp"
#include "Effects/Plugins/Plg161.hpp"
#include "Effects/Plugins/Plg162.hpp"
#include "Effects/Plugins/Plg165.hpp"
#include "Effects/Plugins/Plg166.hpp"
#include "Effects/Plugins/Plg167.hpp"
#include "Effects/Plugins/Plg168.hpp"
#include "Effects/Plugins/Plg169.hpp"
#include "Effects/Plugins/Plg170.hpp"
#include "Effects/Plugins/Plg232.hpp"
#include "Effects/Plugins/Plg236.hpp"
#include "Effects/Plugins/Plg242.hpp"
#include "Effects/Plugins/Plg250.hpp"
#include "Effects/Plugins/Plg255.hpp"
#include "Effects/Plugins/Plg260.hpp"
#include "Effects/Plugins/Plg263.hpp"
#include "Effects/Plugins/Plg265.hpp"
#include "Effects/Plugins/Plg266.hpp"
#include "Effects/Plugins/Plg272.hpp"
#include "Effects/Plugins/Plg273.hpp"
#include "Effects/Plugins/Plg291.hpp"
#include "Effects/Plugins/Plg297.hpp"
#include "Effects/Plugins/Plg300.hpp"
#include "Effects/Plugins/Plg301.hpp"
#include "Effects/Plugins/PluginData.hpp"
#include "Effects/Templates/ClosedRing.hpp"
#include "Effects/Templates/Grid.hpp"
#include "Effects/Templates/Mesh10.hpp"
#include "Effects/Templates/MirrorSurface.hpp"
#include "Effects/Templates/ParticleCore.hpp"
#include "Effects/Templates/ParticleDispatch.hpp"
#include "Effects/Templates/ParticlesLive.hpp"
#include "Effects/Templates/RepeatingRings.hpp"
#include "Effects/Templates/RepeatingRingsLive.hpp"
#include "Effects/Templates/Ring.hpp"
#include "Effects/Templates/RingCore.hpp"
#include "Effects/Templates/RingsLive.hpp"
#include "Effects/Templates/RotatingSurface.hpp"
#include "Effects/Templates/Surface.hpp"
#include "Effects/Templates/SurfaceCore.hpp"
#include "Effects/Templates/SurfacesLive.hpp"
#include "Effects/Templates/TiledRing.hpp"
#include "Effects/Templates/TrailControl.hpp"
#include "Effects/Templates/TrailCore.hpp"
#include "Effects/Templates/TrailInit.hpp"
#include "Effects/Templates/TrailRender.hpp"
#include "Effects/Templates/TrailTarget.hpp"
#include "Effects/Templates/TrailUpdate.hpp"
#include "Effects/Templates/TrailsLive.hpp"
#include "Effects/TrailEmitter.hpp"
#include "Effects/TrailEmitterLive.hpp"

namespace VS::Effects {
namespace {
using Templates::kRingPaletteEntries;
using Templates::kSurfaceProfilePoints;
using Templates::RingPaletteEntry;
using Templates::RingPoint;

using RingPaletteEntries = std::array<RingPaletteEntry, kRingPaletteEntries>;

// Row intensities from the first three bytes of each palette entry.
[[nodiscard]] RingPaletteEntries PaletteOf(
    const plugins::RingPaletteBytes& entries) {
  RingPaletteEntries palette{};
  for (std::size_t index = 0; index < palette.size(); ++index) {
    const std::span<const std::uint8_t, plugins::kRingPaletteEntryBytes> entry =
        entries[index];
    palette.at(index).rows = {entry[0], entry[1], entry[2]};
  }
  return palette;
}

[[nodiscard]] RingPaletteEntries PaletteOf(
    const plugins::RingPalette& entries) {
  RingPaletteEntries palette{};
  for (std::size_t index = 0; index < palette.size(); ++index) {
    const Core::Math::CVECTOR& entry = entries[index];
    palette.at(index).rows = {entry.r, entry.g, entry.b};
  }
  return palette;
}

static_assert(sizeof(plugins::SurfaceProfile) ==
              kSurfaceProfilePoints * sizeof(Core::Math::SVECTOR));

using SurfaceProfilePoints = std::array<RingPoint, kSurfaceProfilePoints>;

// An overlay's profile table as points, row by row.
[[nodiscard]] SurfaceProfilePoints ProfileOf(
    const plugins::SurfaceProfile& rows) {
  SurfaceProfilePoints profile{};
  std::size_t next = 0;
  for (const auto& row : rows) {
    for (const Core::Math::SVECTOR& point : row) {
      profile.at(next++) = {point.vx, point.vy, point.vz};
    }
  }
  return profile;
}

// An overlay's mesh tables: each vertex's pad holds its colour, each face
// its three vertices and then its three texture offsets.
struct Mesh10Tables {
  std::array<Templates::Mesh10Vertex, Templates::kMesh10Vertices> vertices{};
  std::array<Templates::Mesh10Face, Templates::kMesh10Faces> faces{};
};

[[nodiscard]] Mesh10Tables ModelOf(const plugins::Mesh10VertexTable& vertices,
                                   const plugins::Mesh10FaceTable& faces) {
  Mesh10Tables model{};
  std::size_t next = 0;
  for (const Core::Math::SVECTOR& vertex : vertices) {
    model.vertices.at(next++) = {
        .point = {vertex.vx, vertex.vy, vertex.vz},
        .color = static_cast<std::uint16_t>(vertex.pad)};
  }
  next = 0;
  for (const auto& face : faces) {
    const std::span<const std::uint8_t, plugins::kMesh10FaceBytes> bytes = face;
    model.faces.at(next++) = {.vertices = {bytes[0], bytes[1], bytes[2]},
                              .uvs = {bytes[Templates::kMesh10Corners],
                                      bytes[Templates::kMesh10Corners + 1],
                                      bytes[Templates::kMesh10Corners + 2]}};
  }
  return model;
}

// Every template numbers its commands as RendererCommand does.
template <typename Command>
constexpr bool SameCommands(Command start, Command update, Command fade,
                            Command stop) {
  return std::to_underlying(start) ==
             std::to_underlying(RendererCommand::kStart) &&
         std::to_underlying(update) ==
             std::to_underlying(RendererCommand::kUpdate) &&
         std::to_underlying(fade) ==
             std::to_underlying(RendererCommand::kFade) &&
         std::to_underlying(stop) == std::to_underlying(RendererCommand::kStop);
}
static_assert(SameCommands(Templates::RingCommand::kCreate,
                           Templates::RingCommand::kTick,
                           Templates::RingCommand::kExpire,
                           Templates::RingCommand::kStop));
static_assert(SameCommands(Templates::SurfaceCommand::kCreate,
                           Templates::SurfaceCommand::kTick,
                           Templates::SurfaceCommand::kExpire,
                           Templates::SurfaceCommand::kStop));
static_assert(SameCommands(Templates::ParticleCommand::kCreate,
                           Templates::ParticleCommand::kTick,
                           Templates::ParticleCommand::kExpire,
                           Templates::ParticleCommand::kStop));
static_assert(SameCommands(TrailEmitterCommand::kCreate,
                           TrailEmitterCommand::kTick,
                           TrailEmitterCommand::kExpire,
                           TrailEmitterCommand::kStop));
static_assert(SameCommands(Plg128::CameraCommand::kCreate,
                           Plg128::CameraCommand::kTick,
                           Plg128::CameraCommand::kRelease,
                           Plg128::CameraCommand::kStop));

template <typename Command>
[[nodiscard]] constexpr Command CommandOf(RendererCommand command) {
  return static_cast<Command>(std::to_underlying(command));
}

bool RunEffectCamera(LiveRendererSlot& slot, RendererCommand command,
                     std::int32_t packed) {
  return Plg128::RunEffectCameraBehavior(
      slot, CommandOf<Plg128::CameraCommand>(command), packed);
}
}  // namespace

constexpr EffectBehavior kBoneTrailBehavior{
    "BATTLE.BoneTrail",
    NativeBinding{&RunBoneTrailBehavior},
};

namespace {

constexpr Templates::TrailStages kPlg057TrailStages{
    &Plg057::TrailTarget, &Plg057::TrailControl, &Plg057::TrailInit,
    &Plg057::TrailUpdate, &Plg057::TrailRender,
};
constexpr Templates::TrailStages kPlg073TrailStages{
    &Plg073::TrailTarget, &Plg073::TrailControl, &Plg073::TrailInit,
    &Plg073::TrailUpdate, &Plg073::TrailRender,
};
constexpr Templates::TrailStages kPlg086TrailStages{
    &Plg086::TrailTarget, &Plg086::TrailControl, &Plg086::TrailInit,
    &Plg086::TrailUpdate, &Plg086::TrailRender,
};
constexpr Templates::TrailStages kPlg087TrailStages{
    &Plg087::TrailTarget, &Plg087::TrailControl, &Plg087::TrailInit,
    &Plg087::TrailUpdate, &Plg087::TrailRender,
};
constexpr Templates::TrailStages kPlg128TrailStages{
    &Plg128::TrailTarget, &Plg128::TrailControl, &Plg128::TrailInit,
    &Plg128::TrailUpdate, &Plg128::TrailRender,
};
constexpr Templates::TrailStages kPlg134TrailStages{
    &Plg134::TrailTarget, &Plg134::TrailControl, &Plg134::TrailInit,
    &Plg134::TrailUpdate, &Plg134::TrailRender,
};
constexpr Templates::TrailStages kPlg137TrailStages{
    &Plg137::TrailTarget, &Plg137::TrailControl, &Plg137::TrailInit,
    &Plg137::TrailUpdate, &Plg137::TrailRender,
};
constexpr Templates::TrailStages kPlg141TrailStages{
    &Plg141::TrailTarget, &Plg141::TrailControl, &Plg141::TrailInit,
    &Plg141::TrailUpdate, &Plg141::TrailRender,
};
constexpr Templates::TrailStages kPlg146TrailStages{
    &Plg146::TrailTarget, &Plg146::TrailControl, &Plg146::TrailInit,
    &Plg146::TrailUpdate, &Plg146::TrailRender,
};
constexpr Templates::TrailStages kPlg148TrailStages{
    &Plg148::TrailTarget, &Plg148::TrailControl, &Plg148::TrailInit,
    &Plg148::TrailUpdate, &Plg148::TrailRender,
};
constexpr Templates::TrailStages kPlg242TrailStages{
    &Plg242::TrailTarget, &Plg242::TrailControl, &Plg242::TrailInit,
    &Plg242::TrailUpdate, &Plg242::TrailRender,
};
constexpr Templates::TrailStages kPlg255TrailStages{
    &Plg255::TrailTarget, &Plg255::TrailControl, &Plg255::TrailInit,
    &Plg255::TrailUpdate, &Plg255::TrailRender,
};
constexpr Templates::TrailStages kPlg265TrailStages{
    &Plg265::TrailTarget, &Plg265::TrailControl, &Plg265::TrailInit,
    &Plg265::TrailUpdate, &Plg265::TrailRender,
};
constexpr Templates::TrailStages kPlg266TrailStages{
    &Plg266::TrailTarget, &Plg266::TrailControl, &Plg266::TrailInit,
    &Plg266::TrailUpdate, &Plg266::TrailRender,
};
constexpr Templates::TrailStages kPlg291TrailStages{
    &Plg291::TrailTarget, &Plg291::TrailControl, &Plg291::TrailInit,
    &Plg291::TrailUpdate, &Plg291::TrailRender,
};

// Rings pass their overlay's palette to the instance in Ring.cpp,
// ClosedRing.cpp, TiledRing.cpp or RepeatingRings.cpp; surfaces their
// overlay's profile or model to the instance in Grid.cpp, Mesh10.cpp,
// Surface.cpp, MirrorSurface.cpp or RotatingSurface.cpp; particle sets run the
// instance in ParticleDispatch.cpp; analyze grids the instance in
// AnalyzeGrid.cpp. Those files carry the decomp provenance.
//
// Each trail is its overlay's VS_TRAIL_DISPATCH_FUNCTION instance
// (src/EFFECT/trailEffect.h:713 for five samples, trails9.h:685 for nine): the
// emitter lifecycle (TrailEmitter.cpp) with the overlay's own emission cursor
// (VS_TRAIL_CORNER_STATE) and its stage instances (TrailTarget.cpp ...
// TrailRender.cpp, which carry the decomp provenance). PLG057 shares its first
// cursor with the nine-sample trails, so its five-sample trails use the
// second; the nine-sample overlays' stages are byte-identical
// (kTrailNineStages).
constexpr auto kCatalog = std::to_array<EffectBehavior>({
    // decomp: vs_effect_analyze_0 (src/EFFECT/grids.h:40; was
    // vs_effect_analyze).
    {"PLG005.AnalyzeGrid", AnalyzeGridBinding{&Plg005::UpdateAnalyzeGrid}},
    {"PLG044.TiledRing",
     RingBinding{&Plg044::kTiledRingColorFactors, &Plg044::TiledRing}},
    {"PLG045.ParticleDispatch", ParticleSetBinding{&Plg045::ParticleDispatch}},
    {"PLG047.ClosedRing",
     RingBinding{&Plg047::kClosedRingColorFactors, &Plg047::ClosedRing}},
    {"PLG049.Ring", RingBinding{&Plg049::ringColorFactors, &Plg049::Ring}},
    {"PLG049.RotatingSurface",
     RotatingSurfaceBinding{&Plg049::RotatingSurface}},
    {"PLG049.TiledRing",
     RingBinding{&Plg049::tiledRingColorFactors, &Plg049::TiledRing}},
    {"PLG049.TrailNine",
     TrailNineBinding{{"PLG049", &Plg049::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG050.Ring", RingBinding{&Plg050::ringColorFactors, &Plg050::Ring}},
    {"PLG050.TrailNine",
     TrailNineBinding{{"PLG050", &Plg050::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG051.ClosedRing",
     RingBinding{&Plg051::kClosedRingColorFactors, &Plg051::ClosedRing}},
    // F01920, PLG052.BIN func_800F9800, src/EFFECT/PLG052.BIN/0.c:3
    // INCLUDE_ASM.
    // The original 800FA770 palette equals PLG077's 800FD9B8 palette byte for
    // byte; only its native data binding is shared, not the original
    // verification.
    {"PLG052.RepeatingRing",
     RepeatingRingBinding{&Plg077::ringColorFactors, &Plg052::RepeatingRing}},
    {"PLG053.ClosedRing",
     RingBinding{&Plg053::closedRingColorFactors, &Plg053::ClosedRing}},
    {"PLG053.Grid", GridBinding{&Plg053::Grid}},
    // decomp: func_800F9818 (src/EFFECT/PLG054.BIN/18.c:3).
    {"PLG054.AnalyzeGrid", AnalyzeGridBinding{&Plg054::UpdateAnalyzeGrid}},
    // decomp: func_800F9818 (src/EFFECT/PLG055.BIN/18.c:3).
    {"PLG055.AnalyzeGrid", AnalyzeGridBinding{&Plg055::UpdateAnalyzeGrid}},
    {"PLG057.ParticleDispatch", ParticleSetBinding{&Plg057::ParticleDispatch}},
    {"PLG057.Trail", TrailBinding{{"PLG057", &Plg057::trailEmissionCounter2,
                                   &kPlg057TrailStages}}},
    {"PLG057.TrailNine",
     TrailNineBinding{{"PLG057", &Plg057::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG061.ClosedRing",
     RingBinding{&Plg061::closedRingColorFactors, &Plg061::ClosedRing}},
    {"PLG061.Grid", GridBinding{&Plg061::Grid}},
    {"PLG061.Ring", RingBinding{&Plg061::ringColorFactors, &Plg061::Ring}},
    {"PLG061.Surface",
     SurfaceBinding{&Plg061::surfaceVertices, &Plg061::Surface}},
    {"PLG065.ClosedRing",
     RingBinding{&Plg065::closedRingColorFactors, &Plg065::ClosedRing}},
    {"PLG065.ParticleDispatch", ParticleSetBinding{&Plg065::ParticleDispatch}},
    {"PLG065.Ring", RingBinding{&Plg065::ringColorFactors, &Plg065::Ring}},
    {"PLG065.RotatingSurface",
     RotatingSurfaceBinding{&Plg065::RotatingSurface}},
    {"PLG069.Mesh10", Mesh10Binding{&Plg069::mesh10Vertices,
                                    &Plg069::mesh10Faces, &Plg069::Mesh10}},
    {"PLG069.TiledRing",
     RingBinding{&Plg069::tiledRingColorFactors, &Plg069::TiledRing}},
    {"PLG069.TrailNine",
     TrailNineBinding{{"PLG069", &Plg069::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG073.Grid", GridBinding{&Plg073::Grid}},
    {"PLG073.Ring", RingBinding{&Plg073::ringColorFactors, &Plg073::Ring}},
    {"PLG073.RotatingSurface",
     RotatingSurfaceBinding{&Plg073::RotatingSurface}},
    {"PLG073.TiledRing",
     RingBinding{&Plg073::tiledRingColorFactors, &Plg073::TiledRing}},
    {"PLG073.Trail", TrailBinding{{"PLG073", &Plg073::trailEmissionCounter,
                                   &kPlg073TrailStages}}},
    // decomp: func_800FE3EC (src/EFFECT/PLG074.BIN/F8.c:23).
    {"PLG074.AnalyzeGrid", AnalyzeGridBinding{&Plg074::UpdateAnalyzeGrid}},
    // decomp: PLG074 func_800FCFEC (src/EFFECT/trails5.h:677).
    {"PLG074.Trail",
     TrailBinding{{"PLG074", &VS::Content::plg074TrailEmissionCounter[0],
                   &kPlg074TrailStages}}},
    {"PLG077.Grid", GridBinding{&Plg077::Grid}},
    {"PLG077.Mesh10", Mesh10Binding{&Plg077::mesh10Vertices,
                                    &Plg077::mesh10Faces, &Plg077::Mesh10}},
    // F01998, PLG077.BIN func_800FA324, src/EFFECT/PLG077.BIN/18.c:37.
    {"PLG077.RepeatingRing",
     RepeatingRingBinding{&Plg077::ringColorFactors, &Plg077::RepeatingRing}},
    {"PLG077.Surface",
     SurfaceBinding{&Plg077::surfaceVertices, &Plg077::Surface}},
    {"PLG081.ClosedRing",
     RingBinding{&Plg081::closedRingColorFactors, &Plg081::ClosedRing}},
    {"PLG081.Ring", RingBinding{&Plg081::ringColorFactors, &Plg081::Ring}},
    {"PLG081.RotatingSurface",
     RotatingSurfaceBinding{&Plg081::RotatingSurface}},
    {"PLG082.ClosedRing",
     RingBinding{&Plg082::closedRingColorFactors, &Plg082::ClosedRing}},
    {"PLG082.Grid", GridBinding{&Plg082::Grid}},
    {"PLG082.ParticleDispatch", ParticleSetBinding{&Plg082::ParticleDispatch}},
    {"PLG085.Grid", GridBinding{&Plg085::Grid}},
    {"PLG085.TiledRing",
     RingBinding{&Plg085::tiledRingColorFactors, &Plg085::TiledRing}},
    {"PLG086.ClosedRing",
     RingBinding{&Plg086::closedRingColorFactors, &Plg086::ClosedRing}},
    {"PLG086.Grid", GridBinding{&Plg086::Grid}},
    {"PLG086.RotatingSurface",
     RotatingSurfaceBinding{&Plg086::RotatingSurface}},
    {"PLG086.Trail", TrailBinding{{"PLG086", &Plg086::trailEmissionCounter,
                                   &kPlg086TrailStages}}},
    {"PLG087.ClosedRing",
     RingBinding{&Plg087::closedRingColorFactors, &Plg087::ClosedRing}},
    {"PLG087.Grid", GridBinding{&Plg087::Grid}},
    {"PLG087.ParticleDispatch", ParticleSetBinding{&Plg087::ParticleDispatch}},
    {"PLG087.Surface",
     SurfaceBinding{&Plg087::surfaceVertices, &Plg087::Surface}},
    {"PLG087.Trail", TrailBinding{{"PLG087", &Plg087::trailEmissionCounter,
                                   &kPlg087TrailStages}}},
    {"PLG114.ParticleDispatch", ParticleSetBinding{&Plg114::ParticleDispatch}},
    {"PLG114.ParticleDispatch2",
     ParticleSetBinding{&Plg114::ParticleDispatch2}},
    {"PLG128.ClosedRing",
     RingBinding{&Plg128::closedRingColorFactors, &Plg128::ClosedRing}},
    {"PLG128.EffectCamera", NativeBinding{&RunEffectCamera}},
    {"PLG128.Grid", GridBinding{&Plg128::Grid}},
    {"PLG128.RotatingSurface",
     RotatingSurfaceBinding{&Plg128::RotatingSurface}},
    {"PLG128.Surface",
     SurfaceBinding{&Plg128::surfaceVertices, &Plg128::Surface}},
    {"PLG128.Surface2",
     SurfaceBinding{&Plg128::surfaceVertices2, &Plg128::Surface2}},
    {"PLG128.Trail", TrailBinding{{"PLG128", &Plg128::trailEmissionCounter,
                                   &kPlg128TrailStages}}},
    {"PLG129.Mesh10", Mesh10Binding{&Plg129::mesh10Vertices,
                                    &Plg129::mesh10Faces, &Plg129::Mesh10}},
    {"PLG129.Ring", RingBinding{&Plg129::ringColorFactors, &Plg129::Ring}},
    {"PLG129.Ring2", RingBinding{&Plg129::ringColorFactors2, &Plg129::Ring2}},
    {"PLG129.RotatingSurface",
     RotatingSurfaceBinding{&Plg129::RotatingSurface}},
    {"PLG129.Surface",
     SurfaceBinding{&Plg129::surfaceVertices, &Plg129::Surface}},
    {"PLG134.ClosedRing",
     RingBinding{&Plg134::closedRingColorFactors, &Plg134::ClosedRing}},
    {"PLG134.Trail", TrailBinding{{"PLG134", &Plg134::trailEmissionCounter,
                                   &kPlg134TrailStages}}},
    {"PLG135.ClosedRing",
     RingBinding{&Plg135::closedRingColorFactors, &Plg135::ClosedRing}},
    {"PLG135.TrailNine",
     TrailNineBinding{{"PLG135", &Plg135::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG137.Grid", GridBinding{&Plg137::Grid}},
    {"PLG137.Mesh10", Mesh10Binding{&Plg137::mesh10Vertices,
                                    &Plg137::mesh10Faces, &Plg137::Mesh10}},
    {"PLG137.TiledRing",
     RingBinding{&Plg137::tiledRingColorFactors, &Plg137::TiledRing}},
    {"PLG137.Trail", TrailBinding{{"PLG137", &Plg137::trailEmissionCounter,
                                   &kPlg137TrailStages}}},
    {"PLG138.Grid", GridBinding{&Plg138::Grid}},
    {"PLG138.Ring", RingBinding{&Plg138::ringColorFactors, &Plg138::Ring}},
    {"PLG138.RotatingSurface",
     RotatingSurfaceBinding{&Plg138::RotatingSurface}},
    {"PLG138.TiledRing",
     RingBinding{&Plg138::tiledRingColorFactors, &Plg138::TiledRing}},
    {"PLG139.Grid", GridBinding{&Plg139::Grid}},
    {"PLG139.TiledRing",
     RingBinding{&Plg085::tiledRingColorFactors, &Plg139::TiledRing}},
    {"PLG141.Trail", TrailBinding{{"PLG141", &Plg141::trailEmissionCounter,
                                   &kPlg141TrailStages}}},
    {"PLG142.ClosedRing",
     RingBinding{&Plg142::closedRingColorFactors, &Plg142::ClosedRing}},
    {"PLG142.Grid", GridBinding{&Plg142::Grid}},
    {"PLG142.Ring", RingBinding{&Plg142::ringColorFactors, &Plg142::Ring}},
    {"PLG142.RotatingSurface",
     RotatingSurfaceBinding{&Plg142::RotatingSurface}},
    {"PLG143.ClosedRing",
     RingBinding{&Plg143::closedRingColorFactors, &Plg143::ClosedRing}},
    {"PLG143.TiledRing",
     RingBinding{&Plg143::tiledRingColorFactors, &Plg143::TiledRing}},
    {"PLG146.MirrorSurface",
     MirrorSurfaceBinding{&Plg146::mirrorSurfaceVertices,
                          &Plg146::MirrorSurface}},
    {"PLG146.ParticleDispatch", ParticleSetBinding{&Plg146::ParticleDispatch}},
    {"PLG146.Ring", RingBinding{&Plg146::ringColorFactors, &Plg146::Ring}},
    {"PLG146.TiledRing",
     RingBinding{&Plg146::tiledRingColorFactors, &Plg146::TiledRing}},
    {"PLG146.Trail", TrailBinding{{"PLG146", &Plg146::trailEmissionCounter,
                                   &kPlg146TrailStages}}},
    {"PLG147.ParticleDispatch", ParticleSetBinding{&Plg147::ParticleDispatch}},
    {"PLG147.Ring", RingBinding{&Plg147::ringColorFactors, &Plg147::Ring}},
    {"PLG148.TiledRing",
     RingBinding{&Plg148::tiledRingColorFactors, &Plg148::TiledRing}},
    {"PLG148.Trail", TrailBinding{{"PLG148", &Plg148::trailEmissionCounter,
                                   &kPlg148TrailStages}}},
    {"PLG149.Ring", RingBinding{&Plg149::ringColorFactors, &Plg149::Ring}},
    {"PLG150.Grid", GridBinding{&Plg150::Grid}},
    {"PLG150.Ring", RingBinding{&Plg150::ringColorFactors, &Plg150::Ring}},
    {"PLG150.Surface",
     SurfaceBinding{&Plg150::surfaceVertices, &Plg150::Surface}},
    {"PLG150.TiledRing",
     RingBinding{&Plg150::tiledRingColorFactors, &Plg150::TiledRing}},
    {"PLG152.ClosedRing",
     RingBinding{&Plg082::closedRingColorFactors, &Plg152::ClosedRing}},
    {"PLG152.Grid", GridBinding{&Plg152::Grid}},
    {"PLG152.ParticleDispatch", ParticleSetBinding{&Plg152::ParticleDispatch}},
    {"PLG153.Mesh10", Mesh10Binding{&Plg153::mesh10Vertices,
                                    &Plg153::mesh10Faces, &Plg153::Mesh10}},
    {"PLG153.ParticleDispatch", ParticleSetBinding{&Plg153::ParticleDispatch}},
    {"PLG153.Ring", RingBinding{&Plg153::ringColorFactors, &Plg153::Ring}},
    {"PLG154.ClosedRing",
     RingBinding{&Plg154::closedRingColorFactors, &Plg154::ClosedRing}},
    {"PLG154.Mesh10", Mesh10Binding{&Plg154::mesh10Vertices,
                                    &Plg154::mesh10Faces, &Plg154::Mesh10}},
    {"PLG156.Grid", GridBinding{&Plg156::Grid}},
    {"PLG156.ParticleDispatch", ParticleSetBinding{&Plg156::ParticleDispatch}},
    {"PLG158.ClosedRing",
     RingBinding{&Plg158::closedRingColorFactors, &Plg158::ClosedRing}},
    {"PLG158.MirrorSurface",
     MirrorSurfaceBinding{&Plg158::mirrorSurfaceVertices,
                          &Plg158::MirrorSurface}},
    {"PLG158.RotatingSurface",
     RotatingSurfaceBinding{&Plg158::RotatingSurface}},
    {"PLG158.Surface",
     SurfaceBinding{&Plg158::surfaceVertices, &Plg158::Surface}},
    {"PLG160.Ring", RingBinding{&Plg160::ringColorFactors, &Plg160::Ring}},
    {"PLG160.TiledRing",
     RingBinding{&Plg160::tiledRingColorFactors, &Plg160::TiledRing}},
    {"PLG161.Grid", GridBinding{&Plg161::Grid}},
    {"PLG161.Ring", RingBinding{&Plg161::ringColorFactors, &Plg161::Ring}},
    {"PLG161.Ring2", RingBinding{&Plg161::ringColorFactors2, &Plg161::Ring2}},
    {"PLG161.RotatingSurface",
     RotatingSurfaceBinding{&Plg161::RotatingSurface}},
    {"PLG161.TrailNine",
     TrailNineBinding{{"PLG161", &Plg161::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG162.ClosedRing",
     RingBinding{&Plg162::closedRingColorFactors, &Plg162::ClosedRing}},
    {"PLG162.Ring", RingBinding{&Plg162::ringColorFactors2, &Plg162::Ring}},
    {"PLG162.RotatingSurface",
     RotatingSurfaceBinding{&Plg162::RotatingSurface}},
    // F02209, PLG162.BIN func_800F9800, src/EFFECT/PLG162.BIN/0.c:32.
    {"PLG162.TransposedRing",
     RepeatingRingBinding{&Plg162::ringColorFactors, &Plg162::TransposedRing}},
    {"PLG165.ClosedRing",
     RingBinding{&Plg086::closedRingColorFactors, &Plg165::ClosedRing}},
    {"PLG165.Grid", GridBinding{&Plg165::Grid}},
    {"PLG165.RotatingSurface",
     RotatingSurfaceBinding{&Plg165::RotatingSurface}},
    {"PLG165.TrailNine",
     TrailNineBinding{{"PLG165", &Plg165::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG166.ClosedRing",
     RingBinding{&Plg166::closedRingColorFactors, &Plg166::ClosedRing}},
    {"PLG166.MirrorSurface",
     MirrorSurfaceBinding{&Plg166::mirrorSurfaceVertices,
                          &Plg166::MirrorSurface}},
    {"PLG166.Ring", RingBinding{&Plg166::ringColorFactors, &Plg166::Ring}},
    {"PLG166.RotatingSurface",
     RotatingSurfaceBinding{&Plg166::RotatingSurface}},
    {"PLG167.ClosedRing",
     RingBinding{&Plg167::closedRingColorFactors, &Plg167::ClosedRing}},
    {"PLG167.RotatingSurface",
     RotatingSurfaceBinding{&Plg167::RotatingSurface}},
    {"PLG167.TrailNine",
     TrailNineBinding{{"PLG167", &Plg167::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG168.Grid", GridBinding{&Plg168::Grid}},
    {"PLG168.ParticleDispatch", ParticleSetBinding{&Plg168::ParticleDispatch}},
    {"PLG168.TrailNine",
     TrailNineBinding{{"PLG168", &Plg168::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG169.ClosedRing",
     RingBinding{&Plg169::closedRingColorFactors, &Plg169::ClosedRing}},
    {"PLG169.Ring", RingBinding{&Plg169::ringColorFactors, &Plg169::Ring}},
    {"PLG169.TrailNine",
     TrailNineBinding{{"PLG169", &Plg169::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG170.ClosedRing",
     RingBinding{&Plg170::closedRingColorFactors, &Plg170::ClosedRing}},
    {"PLG170.Grid", GridBinding{&Plg170::Grid}},
    {"PLG170.MirrorSurface",
     MirrorSurfaceBinding{&Plg170::mirrorSurfaceVertices,
                          &Plg170::MirrorSurface}},
    {"PLG170.Ring", RingBinding{&Plg170::ringColorFactors, &Plg170::Ring}},
    {"PLG170.RotatingSurface",
     RotatingSurfaceBinding{&Plg170::RotatingSurface}},
    {"PLG170.Surface",
     SurfaceBinding{&Plg170::surfaceVertices, &Plg170::Surface}},
    {"PLG198.Ring", RingBinding{&Plg149::ringColorFactors, &Plg198::Ring}},
    {"PLG224.ParticleDispatch", ParticleSetBinding{&Plg224::ParticleDispatch}},
    {"PLG232.TrailNine",
     TrailNineBinding{{"PLG232", &Plg232::trailEmissionCounter,
                       &Templates::kTrailNineStages}}},
    {"PLG236.ClosedRing",
     RingBinding{&Plg236::closedRingColorFactors, &Plg236::ClosedRing}},
    {"PLG236.Ring", RingBinding{&Plg236::ringColorFactors2, &Plg236::Ring}},
    {"PLG236.RotatingSurface",
     RotatingSurfaceBinding{&Plg236::RotatingSurface}},
    // F02289, PLG236.BIN func_800FB62C, src/EFFECT/PLG236.BIN/0.c:41.
    {"PLG236.TransposedRing",
     RepeatingRingBinding{&Plg236::ringColorFactors, &Plg236::TransposedRing}},
    {"PLG242.Grid", GridBinding{&Plg242::Grid}},
    {"PLG242.TiledRing",
     RingBinding{&Plg242::tiledRingColorFactors, &Plg242::TiledRing}},
    {"PLG242.Trail", TrailBinding{{"PLG242", &Plg242::trailEmissionCounter,
                                   &kPlg242TrailStages}}},
    {"PLG246.RotatingSurface",
     RotatingSurfaceBinding{&Plg246::RotatingSurface}},
    {"PLG250.ClosedRing",
     RingBinding{&Plg250::closedRingColorFactors, &Plg250::ClosedRing}},
    {"PLG250.RotatingSurface",
     RotatingSurfaceBinding{&Plg250::RotatingSurface}},
    {"PLG255.ParticleDispatch", ParticleSetBinding{&Plg255::ParticleDispatch}},
    {"PLG255.Trail", TrailBinding{{"PLG255", &Plg255::trailEmissionCounter,
                                   &kPlg255TrailStages}}},
    {"PLG260.Mesh10", Mesh10Binding{&Plg260::mesh10Vertices,
                                    &Plg260::mesh10Faces, &Plg260::Mesh10}},
    {"PLG263.ParticleDispatch", ParticleSetBinding{&Plg263::ParticleDispatch}},
    {"PLG263.Ring", RingBinding{&Plg263::ringColorFactors, &Plg263::Ring}},
    {"PLG263.Surface",
     SurfaceBinding{&Plg263::surfaceVertices, &Plg263::Surface}},
    // F02323, PLG263.BIN func_800FB0CC, src/EFFECT/PLG263.BIN/110.c:40.
    {"PLG263.TransposedRing",
     RepeatingRingBinding{&Plg263::ringColorFactors2, &Plg263::TransposedRing}},
    {"PLG265.ParticleDispatch", ParticleSetBinding{&Plg265::ParticleDispatch}},
    {"PLG265.ParticleDispatch2",
     ParticleSetBinding{&Plg265::ParticleDispatch2}},
    {"PLG265.TiledRing",
     RingBinding{&Plg265::tiledRingColorFactors, &Plg265::TiledRing}},
    {"PLG265.Trail", TrailBinding{{"PLG265", &Plg265::trailEmissionCounter,
                                   &kPlg265TrailStages}}},
    {"PLG266.ParticleDispatch", ParticleSetBinding{&Plg266::ParticleDispatch}},
    {"PLG266.ParticleDispatch2",
     ParticleSetBinding{&Plg266::ParticleDispatch2}},
    {"PLG266.Trail", TrailBinding{{"PLG266", &Plg266::trailEmissionCounter,
                                   &kPlg266TrailStages}}},
    {"PLG272.ClosedRing",
     RingBinding{&Plg272::closedRingColorFactors, &Plg272::ClosedRing}},
    {"PLG272.Grid", GridBinding{&Plg272::Grid}},
    {"PLG272.Surface",
     SurfaceBinding{&Plg272::surfaceVertices, &Plg272::Surface}},
    {"PLG273.MirrorSurface",
     MirrorSurfaceBinding{&Plg273::mirrorSurfaceVertices,
                          &Plg273::MirrorSurface}},
    {"PLG291.ClosedRing",
     RingBinding{&Plg291::closedRingColorFactors, &Plg291::ClosedRing}},
    {"PLG291.Grid", GridBinding{&Plg291::Grid}},
    {"PLG291.Trail", TrailBinding{{"PLG291", &Plg291::trailEmissionCounter,
                                   &kPlg291TrailStages}}},
    {"PLG297.ClosedRing",
     RingBinding{&Plg297::closedRingColorFactors, &Plg297::ClosedRing}},
    {"PLG297.Grid", GridBinding{&Plg297::Grid}},
    {"PLG297.MirrorSurface",
     MirrorSurfaceBinding{&Plg297::mirrorSurfaceVertices,
                          &Plg297::MirrorSurface}},
    {"PLG297.Ring", RingBinding{&Plg297::ringColorFactors, &Plg297::Ring}},
    // F02398, PLG300.BIN func_800FD198, src/EFFECT/PLG300.BIN/110.c:355.
    {"PLG300.ForegroundRepeatingRing",
     RepeatingRingBinding{&Plg300::ringColorFactors2,
                          &Plg300::ForegroundRepeatingRing}},
    {"PLG300.MirrorSurface",
     MirrorSurfaceBinding{&Plg300::mirrorSurfaceVertices,
                          &Plg300::MirrorSurface}},
    {"PLG300.ParticleDispatch", ParticleSetBinding{&Plg300::ParticleDispatch}},
    // F02397, PLG300.BIN func_800FC228, src/EFFECT/PLG300.BIN/110.c:48.
    {"PLG300.RepeatingRing",
     RepeatingRingBinding{&Plg300::ringColorFactors, &Plg300::RepeatingRing}},
    {"PLG301.ClosedRing",
     RingBinding{&Plg301::closedRingColorFactors, &Plg301::ClosedRing}},
    {"PLG301.ParticleDispatch", ParticleSetBinding{&Plg301::ParticleDispatch}},
});

static_assert(std::ranges::is_sorted(kCatalog, {}, &EffectBehavior::name));
static_assert(std::ranges::adjacent_find(kCatalog, {}, &EffectBehavior::name) ==
              kCatalog.end());
static_assert(std::ranges::all_of(kCatalog, &EffectBehavior::Complete));
static_assert(kBoneTrailBehavior.Complete());

std::uint64_t refusals = 0;

bool Refuse(std::string_view behavior, std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("effects", "behavior {}: {}; refused ({} refusals)",
                      behavior.empty() ? "(none)" : behavior, reason, refusals);
  }
  return false;
}

// Runs one command of a binding, converting the overlay's data to the shape
// its template reads.
class Runner {
 public:
  Runner(LiveRendererSlot& slot, RendererCommand command,
         std::int32_t parameter)
      : slot_(slot), command_(command), parameter_(parameter) {}

  bool operator()(const RingBinding& bound) const {
    const RingPaletteEntries palette = std::visit(
        [](const auto* data) { return PaletteOf(*data); }, bound.palette);
    return Templates::RunRingBehavior(slot_, Command<Templates::RingCommand>(),
                                      parameter_, palette, bound.instance);
  }
  bool operator()(const RepeatingRingBinding& bound) const {
    return Templates::RunRepeatingRingBehavior(
        slot_, Command<Templates::RingCommand>(), parameter_,
        PaletteOf(*bound.palette), bound.instance);
  }
  bool operator()(const GridBinding& bound) const {
    return Templates::RunGridBehavior(slot_, Surface(), parameter_,
                                      bound.instance);
  }
  bool operator()(const SurfaceBinding& bound) const {
    const SurfaceProfilePoints profile = ProfileOf(*bound.profile);
    return Templates::RunSurfaceBehavior(slot_, Surface(), parameter_,
                                         Templates::SurfaceProfile(profile),
                                         bound.instance);
  }
  bool operator()(const MirrorSurfaceBinding& bound) const {
    const SurfaceProfilePoints profile = ProfileOf(*bound.profile);
    return Templates::RunMirrorSurfaceBehavior(
        slot_, Surface(), parameter_, Templates::SurfaceProfile(profile),
        bound.instance);
  }
  bool operator()(const RotatingSurfaceBinding& bound) const {
    return Templates::RunRotatingSurfaceBehavior(slot_, Surface(), parameter_,
                                                 bound.instance);
  }
  bool operator()(const Mesh10Binding& bound) const {
    const Mesh10Tables model = ModelOf(*bound.vertices, *bound.faces);
    return Templates::RunMesh10Behavior(
        slot_, Surface(), parameter_,
        Templates::Mesh10Model{.vertices = model.vertices,
                               .faces = model.faces},
        bound.instance);
  }
  bool operator()(const ParticleSetBinding& bound) const {
    return Templates::RunParticleSetBehavior(
        slot_, Command<Templates::ParticleCommand>(), parameter_,
        bound.instance);
  }
  bool operator()(const AnalyzeGridBinding& bound) const {
    return RunAnalyzeGridBehavior(slot_, Surface(), parameter_, bound.instance);
  }
  bool operator()(const TrailBinding& bound) const {
    return RunTrailBehavior(slot_, Command<TrailEmitterCommand>(), parameter_,
                            bound.overlay);
  }
  bool operator()(const TrailNineBinding& bound) const {
    return RunTrailNineBehavior(slot_, Command<TrailEmitterCommand>(),
                                parameter_, bound.overlay);
  }
  bool operator()(const NativeBinding& bound) const {
    return bound.run(slot_, command_, parameter_);
  }

 private:
  template <typename Kind>
  [[nodiscard]] Kind Command() const {
    return CommandOf<Kind>(command_);
  }
  [[nodiscard]] Templates::SurfaceCommand Surface() const {
    return Command<Templates::SurfaceCommand>();
  }

  LiveRendererSlot& slot_;
  RendererCommand command_;
  std::int32_t parameter_;
};
}  // namespace

std::span<const EffectBehavior> BehaviorCatalog() { return kCatalog; }

std::optional<BehaviorId> FindBehavior(std::string_view name) {
  if (name == kBoneTrailBehavior.name) {
    return BehaviorId::Of(kBoneTrailBehavior);
  }
  const auto found =
      std::ranges::lower_bound(kCatalog, name, {}, &EffectBehavior::name);
  if (found == kCatalog.end() || found->name != name) {
    return std::nullopt;
  }
  return BehaviorId::Of(*found);
}

std::string_view BehaviorName(BehaviorId behavior) {
  return behavior.Valid() ? behavior.Behavior()->name : std::string_view{};
}

bool RunBehavior(BehaviorId behavior, LiveRendererSlot& slot,
                 RendererCommand command, std::int32_t parameter) {
  if (!behavior.Valid()) {
    return Refuse({}, "the slot names no behavior");
  }
  const EffectBehavior& bound = *behavior.Behavior();
  const auto value = std::to_underlying(command);
  if (value < std::to_underlying(RendererCommand::kStart) ||
      value > std::to_underlying(RendererCommand::kStop)) {
    return Refuse(bound.name, "command outside start-stop");
  }
  if (!bound.Complete()) {
    return Refuse(bound.name, "incomplete binding");
  }
  return std::visit(Runner{slot, command, parameter}, bound.binding);
}
}  // namespace VS::Effects
