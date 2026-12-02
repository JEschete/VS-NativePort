#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <variant>

#include "Effects/AnalyzeGridLive.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/Plugins/PluginData.hpp"
#include "Effects/Templates/ParticlesLive.hpp"
#include "Effects/Templates/RingsLive.hpp"
#include "Effects/Templates/SurfacesLive.hpp"
#include "Effects/TrailEmitterLive.hpp"

// The effect behavior catalog: every renderer an effect slot can run, by name.
// Each behavior binds a template instance to the overlay module data it reads
// (palettes, profiles, models, emission cursors and stage sets), replacing the
// original's table of renderer function addresses (EFFPURGE.BIN entry points)
// and its untyped renderer state. A slot holds a BehaviorId; RunBehavior
// validates the id, the command and the binding before running the template.
namespace VS::Effects {
struct RingBinding {
  // A ring palette as the overlay stores it: bytes (open and repeating rings)
  // or colours (closed and tiled rings).
  using Palette = std::variant<const plugins::RingPaletteBytes*,
                               const plugins::RingPalette*>;

  Palette palette;
  Templates::RingInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const {
    return instance != nullptr &&
           std::visit([](const auto* data) { return data != nullptr; },
                      palette);
  }
};

// An independent closed repeating ring (RepeatingRingsLive.hpp).
struct RepeatingRingBinding {
  const plugins::RingPaletteBytes* palette = nullptr;
  Templates::RingInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const {
    return palette != nullptr && instance != nullptr;
  }
};

struct GridBinding {
  Templates::GridInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const { return instance != nullptr; }
};

// A Surface or MirrorSurface instance with its overlay's profile.
struct SurfaceBinding {
  const plugins::SurfaceProfile* profile = nullptr;
  Templates::SheetInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const {
    return profile != nullptr && instance != nullptr;
  }
};

struct MirrorSurfaceBinding {
  const plugins::SurfaceProfile* profile = nullptr;
  Templates::SheetInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const {
    return profile != nullptr && instance != nullptr;
  }
};

struct RotatingSurfaceBinding {
  Templates::RotatingSurfaceInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const { return instance != nullptr; }
};

struct Mesh10Binding {
  const plugins::Mesh10VertexTable* vertices = nullptr;
  const plugins::Mesh10FaceTable* faces = nullptr;
  Templates::Mesh10Instance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const {
    return vertices != nullptr && faces != nullptr && instance != nullptr;
  }
};

struct ParticleSetBinding {
  Templates::ParticleInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const { return instance != nullptr; }
};

struct AnalyzeGridBinding {
  AnalyzeGridInstance instance = nullptr;

  [[nodiscard]] constexpr bool Complete() const { return instance != nullptr; }
};

// A five-sample trail emitter: the overlay's emission cursor and stages.
struct TrailBinding {
  LiveTrailOverlay overlay;

  [[nodiscard]] constexpr bool Complete() const {
    return overlay.corner != nullptr && overlay.stages != nullptr;
  }
};

struct TrailNineBinding {
  LiveTrailNineOverlay overlay;

  [[nodiscard]] constexpr bool Complete() const {
    return overlay.corner != nullptr && overlay.stages != nullptr;
  }
};

// A renderer with its own runner: the bone trail, the PLG128 effect camera
// and test doubles.
struct NativeBinding {
  bool (*run)(LiveRendererSlot& slot, RendererCommand command,
              std::int32_t parameter) = nullptr;

  [[nodiscard]] constexpr bool Complete() const { return run != nullptr; }
};

struct EffectBehavior {
  using Binding =
      std::variant<RingBinding, RepeatingRingBinding, GridBinding,
                   SurfaceBinding, MirrorSurfaceBinding, RotatingSurfaceBinding,
                   Mesh10Binding, ParticleSetBinding, AnalyzeGridBinding,
                   TrailBinding, TrailNineBinding, NativeBinding>;

  // "PLGnnn.<Template>" for an overlay's behavior; "BATTLE.BoneTrail".
  std::string_view name;
  Binding binding;

  [[nodiscard]] constexpr bool Complete() const {
    return !name.empty() &&
           std::visit([](const auto& bound) { return bound.Complete(); },
                      binding);
  }
};

// BATTLE.PRG's bone trail (BoneTrailLive.hpp), the effect script's renderer 0.
extern const EffectBehavior kBoneTrailBehavior;

// The overlay behaviors, sorted by name.
[[nodiscard]] std::span<const EffectBehavior> BehaviorCatalog();
// The behavior named `name` (an overlay behavior or the bone trail); nothing
// for an unknown name.
[[nodiscard]] std::optional<BehaviorId> FindBehavior(std::string_view name);
// The behavior's name; empty for the invalid id.
[[nodiscard]] std::string_view BehaviorName(BehaviorId behavior);
// Runs `command` of the behavior over `slot`; false once the renderer has
// finished. An invalid id, a command outside kStart-kStop or an incomplete
// binding is refused with a diagnostic and returns false.
[[nodiscard]] bool RunBehavior(BehaviorId behavior, LiveRendererSlot& slot,
                               RendererCommand command, std::int32_t parameter);
}  // namespace VS::Effects
