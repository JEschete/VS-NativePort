#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "Effects/Plugins/Plg044.hpp"
#include "Effects/Plugins/Plg047.hpp"
#include "Effects/Plugins/Plg049.hpp"
#include "Effects/Plugins/Plg050.hpp"
#include "Effects/Plugins/Plg051.hpp"
#include "Effects/Plugins/Plg053.hpp"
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
#include "Effects/Plugins/Plg129.hpp"
#include "Effects/Plugins/Plg134.hpp"
#include "Effects/Plugins/Plg135.hpp"
#include "Effects/Plugins/Plg137.hpp"
#include "Effects/Plugins/Plg138.hpp"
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
#include "Effects/Plugins/Plg166.hpp"
#include "Effects/Plugins/Plg167.hpp"
#include "Effects/Plugins/Plg169.hpp"
#include "Effects/Plugins/Plg170.hpp"
#include "Effects/Plugins/Plg236.hpp"
#include "Effects/Plugins/Plg242.hpp"
#include "Effects/Plugins/Plg250.hpp"
#include "Effects/Plugins/Plg260.hpp"
#include "Effects/Plugins/Plg263.hpp"
#include "Effects/Plugins/Plg265.hpp"
#include "Effects/Plugins/Plg272.hpp"
#include "Effects/Plugins/Plg273.hpp"
#include "Effects/Plugins/Plg291.hpp"
#include "Effects/Plugins/Plg297.hpp"
#include "Effects/Plugins/Plg300.hpp"
#include "Effects/Plugins/Plg301.hpp"
#include "Effects/Plugins/PluginData.hpp"

namespace VS::Effects::plugins {
namespace {
template <typename T>
struct Target {
  std::string_view id;
  T* data;
};

struct MeshTarget {
  std::string_view id;
  Mesh10VertexTable* vertices;
  Mesh10FaceTable* faces;
};

constexpr auto kPalettes = std::to_array<Target<RingPalette>>({
    {"absorb-magic.tiled-ring", &Plg044::tiledRingColorFactors},
    {"windbreak.closed-ring", &Plg047::closedRingColorFactors},
    {"terra-ward.open-ring", &Plg049::ringColorFactors},
    {"terra-ward.tiled-ring", &Plg049::tiledRingColorFactors},
    {"aqua-ward.open-ring", &Plg050::ringColorFactors},
    {"shadow-guard.closed-ring", &Plg051::closedRingColorFactors},
    {"phantom-shield.closed-ring", &Plg053::closedRingColorFactors},
    {"flame-sphere-1.open-ring", &Plg061::ringColorFactors},
    {"flame-sphere-1.closed-ring", &Plg061::closedRingColorFactors},
    {"gaea-strike-1.closed-ring", &Plg065::closedRingColorFactors},
    {"gaea-strike-1.open-ring", &Plg065::ringColorFactors},
    {"avalanche-1.tiled-ring", &Plg069::tiledRingColorFactors},
    {"radial-surge-1.tiled-ring", &Plg073::tiledRingColorFactors},
    {"radial-surge-1.open-ring", &Plg073::ringColorFactors},
    {"meteor-1.repeating-ring", &Plg077::ringColorFactors},
    {"meteor-1.unbound-ring", &Plg077::ringColorFactors2},
    {"tornado.open-ring", &Plg081::ringColorFactors},
    {"tornado.closed-ring", &Plg081::closedRingColorFactors},
    {"thunderbolt.closed-ring", &Plg082::closedRingColorFactors},
    {"acid-flow.tiled-ring", &Plg085::tiledRingColorFactors},
    {"judgment.closed-ring", &Plg086::closedRingColorFactors},
    {"apocalypse.closed-ring", &Plg087::closedRingColorFactors},
    {"bloody-sin.closed-ring", &Plg128::closedRingColorFactors},
    {"last-ascension.open-ring", &Plg129::ringColorFactors},
    {"last-ascension.secondary-ring", &Plg129::ringColorFactors2},
    {"wyrm-scorn.closed-ring", &Plg134::closedRingColorFactors},
    {"rending-gale.closed-ring", &Plg135::closedRingColorFactors},
    {"cherry-ronde.tiled-ring", &Plg137::tiledRingColorFactors},
    {"papillon-reel.open-ring", &Plg138::ringColorFactors},
    {"papillon-reel.tiled-ring", &Plg138::tiledRingColorFactors},
    {"advent-sign.closed-ring", &Plg142::closedRingColorFactors},
    {"advent-sign.open-ring", &Plg142::ringColorFactors},
    {"mistral-edge.tiled-ring", &Plg143::tiledRingColorFactors},
    {"mistral-edge.closed-ring", &Plg143::closedRingColorFactors},
    {"black-nebula.tiled-ring", &Plg146::tiledRingColorFactors},
    {"black-nebula.open-ring", &Plg146::ringColorFactors},
    {"bear-claw.open-ring", &Plg147::ringColorFactors},
    {"accursed-umbra.tiled-ring", &Plg148::tiledRingColorFactors},
    {"iron-ripper.open-ring", &Plg149::ringColorFactors},
    {"emetic-bomb.tiled-ring", &Plg150::tiledRingColorFactors},
    {"emetic-bomb.open-ring", &Plg150::ringColorFactors},
    {"gravis-aether.open-ring", &Plg153::ringColorFactors},
    {"trinity-pulse.closed-ring", &Plg154::closedRingColorFactors},
    {"hex-flux.closed-ring", &Plg158::closedRingColorFactors},
    {"scythe-wind.tiled-ring", &Plg160::tiledRingColorFactors},
    {"scythe-wind.open-ring", &Plg160::ringColorFactors},
    {"giga-tempest.open-ring", &Plg161::ringColorFactors},
    {"giga-tempest.secondary-ring", &Plg161::ringColorFactors2},
    {"spiral-scourge.transposed-ring", &Plg162::ringColorFactors},
    {"spiral-scourge.open-ring", &Plg162::ringColorFactors2},
    {"spiral-scourge.closed-ring", &Plg162::closedRingColorFactors},
    {"sanctus-flare.closed-ring", &Plg166::closedRingColorFactors},
    {"sanctus-flare.open-ring", &Plg166::ringColorFactors},
    {"lotus-palm.closed-ring", &Plg167::closedRingColorFactors},
    {"vermillion-aura.open-ring", &Plg169::ringColorFactors},
    {"vermillion-aura.closed-ring", &Plg169::closedRingColorFactors},
    {"retribution.open-ring", &Plg170::ringColorFactors},
    {"retribution.closed-ring", &Plg170::closedRingColorFactors},
    {"scene-smeltry-camera-roll.closed-ring", &Plg236::closedRingColorFactors},
    {"scene-smeltry-camera-roll.transposed-ring", &Plg236::ringColorFactors},
    {"scene-smeltry-camera-roll.open-ring", &Plg236::ringColorFactors2},
    {"scene-fear-of-the-fall-flag.tiled-ring", &Plg242::tiledRingColorFactors},
    {"scene-dream-of-the-holy-land-room.closed-ring",
     &Plg250::closedRingColorFactors},
    {"scene-hopes-of-the-idealist.open-ring", &Plg263::ringColorFactors},
    {"scene-hopes-of-the-idealist.transposed-ring", &Plg263::ringColorFactors2},
    {"scene-the-flayed-confessional.tiled-ring",
     &Plg265::tiledRingColorFactors},
    {"scene-battle-mode-transition.closed-ring",
     &Plg272::closedRingColorFactors},
    {"scene-prisoner-summoning.closed-ring", &Plg291::closedRingColorFactors},
    {"scene-hewn-from-nature-surface.closed-ring",
     &Plg297::closedRingColorFactors},
    {"scene-hewn-from-nature-surface.open-ring", &Plg297::ringColorFactors},
    {"scene-family-farewell-mirror.repeating-ring", &Plg300::ringColorFactors},
    {"scene-family-farewell-mirror.foreground-repeating-ring",
     &Plg300::ringColorFactors2},
    {"scene-family-farewell-transition.closed-ring",
     &Plg301::closedRingColorFactors},
});
constexpr auto kProfiles = std::to_array<Target<SurfaceProfile>>({
    {"flame-sphere-1.surface", &Plg061::surfaceVertices},
    {"meteor-1.surface", &Plg077::surfaceVertices},
    {"apocalypse.surface", &Plg087::surfaceVertices},
    {"bloody-sin.surface", &Plg128::surfaceVertices},
    {"bloody-sin.secondary-surface", &Plg128::surfaceVertices2},
    {"last-ascension.surface", &Plg129::surfaceVertices},
    {"black-nebula.mirror-surface", &Plg146::mirrorSurfaceVertices},
    {"emetic-bomb.surface", &Plg150::surfaceVertices},
    {"hex-flux.surface", &Plg158::surfaceVertices},
    {"hex-flux.mirror-surface", &Plg158::mirrorSurfaceVertices},
    {"sanctus-flare.mirror-surface", &Plg166::mirrorSurfaceVertices},
    {"retribution.mirror-surface", &Plg170::mirrorSurfaceVertices},
    {"retribution.surface", &Plg170::surfaceVertices},
    {"scene-hopes-of-the-idealist.surface", &Plg263::surfaceVertices},
    {"scene-battle-mode-transition.surface", &Plg272::surfaceVertices},
    {"scene-low-sun-transition.mirror-surface", &Plg273::mirrorSurfaceVertices},
    {"scene-hewn-from-nature-surface.mirror-surface",
     &Plg297::mirrorSurfaceVertices},
    {"scene-family-farewell-mirror.mirror-surface",
     &Plg300::mirrorSurfaceVertices},
});
constexpr auto kMeshes = std::to_array<MeshTarget>({
    {"avalanche-1.mesh", &Plg069::mesh10Vertices, &Plg069::mesh10Faces},
    {"meteor-1.mesh", &Plg077::mesh10Vertices, &Plg077::mesh10Faces},
    {"last-ascension.mesh", &Plg129::mesh10Vertices, &Plg129::mesh10Faces},
    {"cherry-ronde.mesh", &Plg137::mesh10Vertices, &Plg137::mesh10Faces},
    {"gravis-aether.mesh", &Plg153::mesh10Vertices, &Plg153::mesh10Faces},
    {"trinity-pulse.mesh", &Plg154::mesh10Vertices, &Plg154::mesh10Faces},
    {"scene-order-and-chaos-room.mesh", &Plg260::mesh10Vertices,
     &Plg260::mesh10Faces},
});

template <typename Tables, typename Targets>
std::expected<void, std::string> Check(const Tables& tables,
                                       const Targets& targets) {
  for (const auto& target : targets) {
    if (!tables.contains(target.id)) {
      return std::unexpected("missing effect template " +
                             std::string(target.id));
    }
  }
  if (tables.size() != targets.size()) {
    return std::unexpected("unbound effect template in library");
  }
  return {};
}
}  // namespace

std::expected<void, std::string> BindTemplates(
    Content::EffectTemplates library) {
  if (auto valid = Check(library.palettes, kPalettes); !valid) {
    return valid;
  }
  if (auto valid = Check(library.profiles, kProfiles); !valid) {
    return valid;
  }
  if (auto valid = Check(library.meshes, kMeshes); !valid) {
    return valid;
  }
  for (const auto& target : kPalettes) {
    *target.data = library.palettes.find(target.id)->second;
  }
  for (const auto& target : kProfiles) {
    *target.data = library.profiles.find(target.id)->second;
  }
  for (const auto& target : kMeshes) {
    auto& mesh = library.meshes.find(target.id)->second;
    *target.vertices = mesh.vertices;
    *target.faces = std::move(mesh.faces);
  }
  return {};
}

Content::EffectTemplates BoundTemplates() {
  Content::EffectTemplates library;
  for (const auto& target : kPalettes) {
    library.palettes.emplace(target.id, *target.data);
  }
  for (const auto& target : kProfiles) {
    library.profiles.emplace(target.id, *target.data);
  }
  for (const auto& target : kMeshes) {
    library.meshes.emplace(
        target.id, Content::EffectMesh{*target.vertices, *target.faces});
  }
  return library;
}
}  // namespace VS::Effects::plugins
