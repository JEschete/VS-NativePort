// Hand-maintained (tools/port/owned.csv).
// Live binding for the screen overlays (ScreenOverlay.cpp).
#include "Render/ScreenOverlayLive.hpp"

#include <array>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Core/Diagnostics.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/TransitionsLiveState.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/FrameCaptureLive.hpp"
#include "Render/FramebufferEffects.hpp"
#include "Render/ScreenTransition.hpp"

using VS::Core::Math::CVECTOR;

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

constexpr const char* kChannel = "render";
// Preserve the high-heap admission limit shared with the countdown and menus.
constexpr std::size_t kWorkspaceBytes = 0x2D0;
using EffectPlans = std::array<FramebufferEffectFrame, kFrameBufferCount>;
static_assert(sizeof(EffectPlans) <= kWorkspaceBytes);

FramebufferEffect liveEffect;
EffectPlans* livePlans = nullptr;
std::uint64_t refusedOverlays = 0;

void ReportRefusal(const char* what) {
  if (std::has_single_bit(++refusedOverlays)) {
    VS::Core::Errorf(kChannel,
                     "screen overlay refused: %s (%" PRIu64 " refused)", what,
                     refusedOverlays);
  }
}

[[nodiscard]] std::size_t CurrentBuffer() {
  return static_cast<std::size_t>(LiveFrameIndex() & 1);
}

// The strip transform held by the draw rather than loaded into the shared GTE
// state (EC-03).
class LiveScreenTransformer final : public ScreenTransformer {
 public:
  void LoadTransform(const Math::Transform3& transform) override {
    transform_ = transform;
  }
  // SDK RotTrans: MAC1-3.
  Math::Vec3 Transform(std::int16_t x, std::int16_t y) override {
    return Math::RotateTranslateVertex(transform_, {x, y, 0}).mac;
  }

 private:
  Math::Transform3 transform_{Math::IdentityRotation(), {}};
};

// decomp: BATTLE.PRG func_8007D41C (src/BATTLE/BATTLE.PRG/146C.c:9285): every
// slot's quad and sprite before its first frame.
class LiveEffectTarget final : public FramebufferEffectTarget {
 public:
  [[nodiscard]] bool Ready() const override { return livePlans != nullptr; }
  bool Acquire(const FramebufferEffectTint& tint) override {
    void* memory = Core::Memory::AllocateLiveFromHighEnd(kWorkspaceBytes);
    if (memory == nullptr) {
      ReportRefusal("no heap block for the framebuffer effect plans");
      return false;
    }
    livePlans = std::construct_at(static_cast<EffectPlans*>(memory));
    for (auto& plan : *livePlans) plan.tint = tint;
    return true;
  }
  void Release() override {
    if (livePlans != nullptr) {
      std::destroy_at(livePlans);
      Core::Memory::FreeLiveFromHighEnd(livePlans);
      livePlans = nullptr;
    }
  }
  void Forget() override { livePlans = nullptr; }
  bool Submit(const FramebufferEffectFrame& frame) override {
    if (!livePlans) return false;
    auto& plan = livePlans->at(CurrentBuffer());
    plan = frame;
    return SubmitFieldHistory(plan);
  }
};

class LiveTransitionTarget final : public ScreenTransitionTarget {
 public:
  void DrawFade(const ScreenTransitionFade& fade) override {
    auto quad = TransitionFade(fade);
    const int side = LiveFieldSide();
    for (auto& corner : quad.corners) {
      corner.x =
          static_cast<std::int16_t>(corner.x + (corner.x == 0 ? -side : side));
    }
    if (!SubmitFieldOverlay(OverlayLayer::kTransition, std::array{quad},
                            OverlaySpace::kScene)) {
      ReportRefusal("field scene refused the transition fade");
    }
  }
  void DrawWipe(const ScreenTransitionWipe& wipe) override {
    auto polygons = TransitionWipe(wipe);
    const int side = LiveFieldSide();
    if (side) {
      constexpr int kCenter = 160;
      for (auto& quad : polygons) {
        for (auto& corner : quad.corners) {
          corner.x = static_cast<std::int16_t>(corner.x + (corner.x - kCenter) *
                                                              side / kCenter);
        }
      }
    }
    if (!SubmitFieldOverlay(OverlayLayer::kTransition, polygons,
                            OverlaySpace::kScene)) {
      ReportRefusal("field scene refused the transition wipe");
    }
  }
};
}  // namespace

// decomp: BATTLE.PRG drawScreenTransition (src/BATTLE/BATTLE.PRG/146C.c:1925;
// was _drawScreenTransition).
void DrawLiveScreenTransition() {
  ScreenTransition transition{
      VS::Field::screenTransitionAlpha, VS::Field::screenTransitionStep,
      VS::Field::screenTransitionEffect, VS::Field::screenTransitionWipeAngle,
      VS::Field::screenTransitionSpeed};
  LiveScreenTransformer transformer;
  LiveTransitionTarget target;
  DrawScreenTransition(transition, target, transformer);
  VS::Field::screenTransitionAlpha = transition.alpha;
  VS::Field::screenTransitionStep = transition.step;
}

// decomp: BATTLE.PRG func_8007D360 (src/BATTLE/BATTLE.PRG/146C.c:9258).
void ResetLiveFramebufferEffect() { ResetFramebufferEffect(liveEffect); }

// decomp: BATTLE.PRG func_8007D3F8 (src/BATTLE/BATTLE.PRG/146C.c:9269).
void InitializeLiveFramebufferEffect() {
  LiveEffectTarget target;
  InitializeFramebufferEffect(liveEffect, target);
}

bool AbandonLiveFrameBeforeHeapReset() {
  if (livePlans != nullptr) {
    const auto capacity = Core::Memory::LivePayloadCapacity(livePlans);
    if (!capacity.has_value() || *capacity < kWorkspaceBytes) {
      ReportRefusal("framebuffer plans no longer belong to the live heap");
      return false;
    }
  }
  AbandonFieldFrame();
  LiveEffectTarget target;
  target.Release();
  ResetFramebufferEffect(liveEffect);
  return true;
}

// decomp: BATTLE.PRG func_8007D734 (src/BATTLE/BATTLE.PRG/146C.c:9311).
void DrawLiveFramebufferEffect() {
  LiveEffectTarget target;
  LiveScreenTransformer transformer;
  if (DrawFramebufferEffect(liveEffect, target, transformer) ==
      FramebufferEffectDraw::kRefused) {
    ReportRefusal(
        "framebuffer effect without a workspace or active field layer");
  }
}

// decomp: BATTLE.PRG func_8007DD50 (src/BATTLE/BATTLE.PRG/146C.c:9417).
void SetLiveFramebufferEffectEnabled(int enabled) {
  LiveEffectTarget target;
  static_cast<void>(
      SetFramebufferEffectEnabled(liveEffect, target, enabled != 0));
}

// decomp: BATTLE.PRG func_8007DDAC (src/BATTLE/BATTLE.PRG/146C.c:9420).
void SetLiveFramebufferEffectRotation(int roll_angle) {
  SetFramebufferEffectRoll(liveEffect.settings, roll_angle);
}

// decomp: BATTLE.PRG func_8007DDB8 (src/BATTLE/BATTLE.PRG/146C.c:9422).
void SetLiveFramebufferEffectScale(const FramebufferEffectTranslation* scale) {
  if (scale == nullptr) {
    ReportRefusal("null framebuffer effect scale");
    return;
  }
  SetFramebufferEffectScale(liveEffect.settings, {scale->x, scale->y});
}

// decomp: BATTLE.PRG func_8007DDD4 (src/BATTLE/BATTLE.PRG/146C.c:9428).
void SetLiveFramebufferEffectTint(const CVECTOR* tint) {
  if (tint == nullptr) {
    ReportRefusal("null framebuffer effect tint");
    return;
  }
  SetFramebufferEffectTint(liveEffect.settings, {tint->r, tint->g, tint->b});
}

// decomp: BATTLE.PRG func_8007DDF8 (src/BATTLE/BATTLE.PRG/146C.c:9430).
void SetLiveFramebufferEffectOffset(
    const FramebufferEffectTranslation* offset) {
  if (offset == nullptr) {
    ReportRefusal("null framebuffer effect offset");
    return;
  }
  SetFramebufferEffectOffset(liveEffect.settings, {offset->x, offset->y});
}

// decomp: BATTLE.PRG func_8007DE2C (src/BATTLE/BATTLE.PRG/146C.c:9432).
void SetLiveFramebufferEffectBlendMode(int blend_mode) {
  SetFramebufferEffectBlendMode(liveEffect.settings, blend_mode);
}

// decomp: BATTLE.PRG func_8007DE44 (src/BATTLE/BATTLE.PRG/146C.c:9436). A
// depth past the table is ignored, as in the original.
void SetLiveFramebufferEffectDepth(std::uint32_t ordering_depth) {
  static_cast<void>(
      SetFramebufferEffectDepth(liveEffect.settings, ordering_depth));
}

// decomp: BATTLE.PRG func_8007DE5C (src/BATTLE/BATTLE.PRG/146C.c:9443).
void SetLiveFramebufferPreviousFrame(int use_previous_frame) {
  SetFramebufferEffectPreviousFrame(liveEffect.settings, use_previous_frame);
}

// decomp: BATTLE.PRG func_8007DE88 (src/BATTLE/BATTLE.PRG/146C.c:9449).
void ReadLiveFramebufferEffectScale(FramebufferEffectTranslation* output) {
  if (output == nullptr) {
    ReportRefusal("null framebuffer effect scale output");
    return;
  }
  const FramebufferEffectPair scale =
      ReadFramebufferEffectScale(liveEffect.settings);
  output->x = scale.x;
  output->y = scale.y;
  output->reserved08 = 0;
}

// decomp: BATTLE.PRG func_8007DEA8 (src/BATTLE/BATTLE.PRG/146C.c:9456).
void ReadLiveFramebufferEffectTint(CVECTOR* output) {
  if (output == nullptr) {
    ReportRefusal("null framebuffer effect tint output");
    return;
  }
  const FramebufferEffectTint tint =
      ReadFramebufferEffectTint(liveEffect.settings);
  output->r = tint.red;
  output->g = tint.green;
  output->b = tint.blue;
}

// decomp: BATTLE.PRG func_8007DECC (src/BATTLE/BATTLE.PRG/146C.c:9458).
void ReadLiveFramebufferEffectOffset(FramebufferEffectTranslation* output) {
  if (output == nullptr) {
    ReportRefusal("null framebuffer effect offset output");
    return;
  }
  const FramebufferEffectPair offset =
      ReadFramebufferEffectOffset(liveEffect.settings);
  output->x = offset.x;
  output->y = offset.y;
}

bool IsLiveFramebufferEffectShowing() noexcept {
  return liveEffect.phase == FramebufferEffectPhase::kStarting ||
         liveEffect.phase == FramebufferEffectPhase::kDrawing;
}

const FramebufferEffect& LiveFramebufferEffect() noexcept { return liveEffect; }

bool HasLiveFramebufferEffectWorkspace() noexcept {
  return livePlans != nullptr;
}

std::uint64_t RefusedLiveScreenOverlayCount() noexcept {
  return refusedOverlays;
}
}  // namespace VS::Render
