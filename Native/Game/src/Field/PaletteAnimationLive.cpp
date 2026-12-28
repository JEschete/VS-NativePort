// Hand-maintained (tools/port/owned.csv).
// Live binding for the scene's animated colours (PaletteAnimation.cpp).
#include "Render/PaletteAnimationLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string>

#include "Actors/ActorTexture.hpp"
#include "Actors/AppearanceLive.hpp"
#include "Content/ActorAssets.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomRenderingLive.hpp"
#include "Render/Palette.hpp"
#include "Render/RoomTextures.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;

namespace VS::Render {
namespace {
namespace Math = VS::Core::Math;

constexpr const char* kChannel = "render";
constexpr int kModeLimit = std::numeric_limits<std::uint8_t>::max();
static_assert(sizeof(ClutRowColors) == kClutColorCount * sizeof(std::uint16_t),
              "the animated rows upload as one contiguous block");

PaletteAnimation liveAnimation;
std::uint64_t refusedRequests = 0;
std::uint32_t reportedSteps = 0;

constexpr auto kAnimatedActors = kAnimatedClutRowCount - kActorClutRowBase;
constexpr std::uint32_t kPulsedActorRowBase = 22;
using PaletteMask = TextureInstance::IndexMask;
struct ActorPaletteWrites {
  PaletteMask normal;
  PaletteMask pulsed;
};
std::array<ActorPaletteWrites, Content::kActorRecordSlots> actorPaletteWrites;
// Initialization can cancel an upload without discarding its colors. Keep
// authorizations staged until a later full animated block actually emits them.
std::array<PaletteMask, kAnimatedActors> stagedActorPaletteWrites;
std::array<ClutRowColors, Content::kActorRecordSlots> normalActorColors;
std::array<ClutRowColors, Content::kActorRecordSlots> pulsedActorColors;

ClutRowColors* ActorColors(Actors::ActorPaletteSource source) {
  if (source.actor_slot < 0 ||
      source.actor_slot >= Content::kActorRecordSlots) {
    return nullptr;
  }
  const auto slot = static_cast<std::size_t>(source.actor_slot);
  switch (source.palette) {
    case Actors::ActorTexturePalette::kNormal:
      return &normalActorColors[slot];
    case Actors::ActorTexturePalette::kPulsed:
      return &pulsedActorColors[slot];
  }
  return nullptr;
}

PaletteMask& WritesFor(Actors::ActorPaletteSource source) {
  auto& writes = actorPaletteWrites[source.actor_slot];
  return source.palette == Actors::ActorTexturePalette::kNormal ? writes.normal
                                                                : writes.pulsed;
}

std::optional<Actors::ActorPaletteSource> ActorSourceForRow(std::uint32_t row) {
  if (row >= kActorClutRowBase &&
      row < kActorClutRowBase + Content::kActorRecordSlots) {
    return Actors::ActorPaletteSource{static_cast<int>(row - kActorClutRowBase),
                                      Actors::ActorTexturePalette::kNormal};
  }
  if (row >= kPulsedActorRowBase &&
      row < kPulsedActorRowBase + Content::kActorRecordSlots) {
    return Actors::ActorPaletteSource{
        static_cast<int>(row - kPulsedActorRowBase),
        Actors::ActorTexturePalette::kPulsed};
  }
  return std::nullopt;
}

void CaptureActorPaletteLoad(std::uint32_t row, std::size_t first,
                             std::span<const std::uint16_t> colors) {
  const auto source = ActorSourceForRow(row);
  if (!source) return;
  auto& destination = source->palette == Actors::ActorTexturePalette::kNormal
                          ? normalActorColors[source->actor_slot]
                          : pulsedActorColors[source->actor_slot];
  ClutRowColors snapshot{};
  std::ranges::copy(colors, snapshot.begin());
  std::copy_n(snapshot.begin(), colors.size(),
              destination.begin() + static_cast<std::ptrdiff_t>(first));
}

void MarkActorPaletteLoad(std::uint32_t row, std::size_t first,
                          std::size_t count) {
  const auto source = ActorSourceForRow(row);
  if (!source) return;
  auto& writes = row < kAnimatedClutRowCount
                     ? stagedActorPaletteWrites[source->actor_slot]
                     : WritesFor(*source);
  for (std::size_t index = first; index < first + count; ++index) {
    writes.set(index);
  }
}

void ReportRefusal(const char* what) {
  if (std::has_single_bit(++refusedRequests)) {
    VS::Core::Errorf(kChannel,
                     "palette request refused: %s (%" PRIu64 " refused)", what,
                     refusedRequests);
  }
}

// The animator holds a channel whose delta-table row or frame is outside its
// table instead of reading past it; each such step counts as a refusal.
void ReportHeldSteps() {
  while (reportedSteps < liveAnimation.RefusedSteps()) {
    ++reportedSteps;
    ReportRefusal("delta-table step outside its table");
  }
}

void Upload(std::uint32_t x, std::uint32_t y, std::size_t width,
            std::size_t height, const std::uint16_t* pixels) {
  RECT rect{};
  setRECT(&rect, static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
          static_cast<std::int16_t>(width), static_cast<std::int16_t>(height));
  // LoadImage only reads the pixels; the core sized the span to the area.
  LoadImage(&rect, reinterpret_cast<std::uint32_t*>(
                       const_cast<std::uint16_t*>(pixels)));
}

ColorCode CodeOf(const TintCode& tint) {
  return {.red = tint[0], .green = tint[1], .blue = tint[2], .code = 0};
}

class LivePaletteHost final : public PaletteHost {
 public:
  void UploadClutColors(std::uint32_t row, std::uint32_t first_color,
                        std::span<const std::uint16_t> colors) override {
    if (!colors.empty()) {
      Upload(kClutVramX + first_color, kClutVramY + row, colors.size(), 1,
             colors.data());
      CaptureActorPaletteLoad(row, first_color, colors);
    }
  }
  void UploadAnimatedClutRows(
      std::span<const ClutRowColors, kAnimatedClutRowCount> rows) override {
    if (auto* textures = Field::LiveRoomTextures()) {
      if (auto refreshed = textures->Refresh(rows.first<kRoomClutRowCount>());
          !refreshed) {
        ReportRefusal(refreshed.error().c_str());
      }
    }
    Upload(kClutVramX, kClutVramY, kClutColorCount, kAnimatedClutRowCount,
           rows.front().data());
    for (std::size_t slot = 0; slot < kAnimatedActors; ++slot) {
      normalActorColors[slot] = rows[slot + kActorClutRowBase];
      actorPaletteWrites[slot].normal |= stagedActorPaletteWrites[slot];
      stagedActorPaletteWrites[slot].reset();
    }
  }
  void SetRoomBackgroundColors(const BackgroundColors& colors) override {
    VS::Field::LiveSetRoomBackgroundColors(colors.data());
  }
  void SetRoomTint(const TintCode& tint, std::int32_t blend) override {
    ColorCode code = CodeOf(tint);
    VS::Field::LiveSetRoomTint(&code, blend);
  }
  void SetActorTint(std::uint32_t actor, const TintCode& tint) override {
    ColorCode code = CodeOf(tint);
    (void)VS::Actors::SetLiveActorFadeParameters(static_cast<int>(actor),
                                                 &code);
  }
};

LivePaletteHost liveHost;

struct Request {
  ColorTransform mode = ColorTransform::kOffsetCurrent;
  std::int16_t duration = 0;
};

// The callers pass the mode and duration as words; the original kept the
// mode as a byte and divided by the duration's halfword-sized range, so wider
// values are refused rather than truncated.
bool ReadRequest(int mode, int duration, Request& request) {
  if (mode < 0 || mode > kModeLimit) {
    ReportRefusal("colour transform mode outside a byte");
    return false;
  }
  if (duration < std::numeric_limits<std::int16_t>::min() ||
      duration > std::numeric_limits<std::int16_t>::max()) {
    ReportRefusal("colour transform duration outside a halfword");
    return false;
  }
  request = {.mode = static_cast<ColorTransform>(mode),
             .duration = static_cast<std::int16_t>(duration)};
  return true;
}
}  // namespace

bool LoadLiveClutRow(std::uint32_t row, std::uint32_t first_color,
                     std::span<const std::uint16_t> colors) {
  const bool locked =
      row < kAnimatedClutRowCount && liveAnimation.palettes[row].state.locked;
  if (!LoadClutColors(liveAnimation, liveHost, row, first_color, colors)) {
    ReportRefusal("CLUT row or colour span outside VRAM or its row");
    return false;
  }
  if (!locked) MarkActorPaletteLoad(row, first_color, colors.size());
  return true;
}

void LoadLiveClutColors(const std::uint16_t* colors, std::uint32_t row,
                        std::uint32_t first_color, std::uint32_t count) {
  if (colors == nullptr && count != 0) {
    ReportRefusal("null CLUT colours");
    return;
  }
  (void)LoadLiveClutRow(row, first_color,
                        std::span<const std::uint16_t>(colors, count));
}

void CommitLiveClutRows() {
  CommitClutRows(liveAnimation, liveHost);
  Actors::RefreshLiveActorTexturePalettes();
  for (auto& writes : actorPaletteWrites) writes = {};
}

void InitializeLiveClutAnimation() { InitializeClutAnimation(liveAnimation); }

void UpdateLiveBackgroundGradientTransition() {
  UpdateBackgroundGradientTransition(liveAnimation, liveHost);
}

void UpdateLiveModelTintTransitions() {
  UpdateModelTintTransitions(liveAnimation, liveHost);
}

void UpdateLiveClutTransitions() {
  UpdateClutTransitions(liveAnimation);
  ReportHeldSteps();
}

void CaptureLiveRoomBackgroundColors() {
  const int* room = VS::Field::LiveRoomBackgroundColors();
  if (room == nullptr) {
    ReportRefusal("null room background colours");
    return;
  }
  BackgroundColors colors{};
  for (std::size_t index = 0; index < colors.size(); ++index) {
    colors[index] = room[index];
  }
  CaptureRoomBackgroundColors(liveAnimation, colors);
}

void SetLiveClutAnimationEnabled(int enabled) {
  SetClutAnimationEnabled(liveAnimation, enabled);
}

void TransformLiveRoomPalettes(int mode, int duration, int red_offset,
                               std::int16_t green_offset,
                               std::int16_t blue_offset) {
  Request request;
  if (ReadRequest(mode, duration, request)) {
    TransformRoomPalettes(
        liveAnimation, request.mode, request.duration,
        {Math::WrapSigned16(static_cast<std::uint32_t>(red_offset)),
         green_offset, blue_offset});
  }
}

void TransformLiveSceneColors(int mode, int duration, std::int16_t red_offset,
                              std::int16_t green_offset,
                              std::int16_t blue_offset) {
  Request request;
  if (ReadRequest(mode, duration, request)) {
    TransformSceneColors(liveAnimation, liveHost, request.mode,
                         request.duration,
                         {red_offset, green_offset, blue_offset});
  }
}

void TransformLiveActorColors(int mode, int duration, int actor,
                              std::int16_t red_offset,
                              std::int16_t green_offset,
                              std::int16_t blue_offset) {
  if (actor < 0) {
    ReportRefusal("negative actor for a colour transform");
    return;
  }
  Request request;
  if (ReadRequest(mode, duration, request)) {
    TransformActorColors(liveAnimation, liveHost, request.mode,
                         request.duration, static_cast<std::uint32_t>(actor),
                         {red_offset, green_offset, blue_offset});
  }
}

void TransformLiveBackgroundColors(int mode, int duration,
                                   std::int16_t red_offset,
                                   std::int16_t green_offset,
                                   std::int16_t blue_offset) {
  Request request;
  if (ReadRequest(mode, duration, request)) {
    TransformBackgroundColors(liveAnimation, liveHost, request.mode,
                              request.duration,
                              {red_offset, green_offset, blue_offset});
  }
}

const PaletteAnimation& LivePaletteAnimation() noexcept {
  return liveAnimation;
}

std::uint64_t RefusedLivePaletteRequestCount() noexcept {
  return refusedRequests;
}
}  // namespace VS::Render

namespace VS::Actors {
std::expected<ActorPaletteView, std::string> LiveActorPalette(
    ActorPaletteSource source) {
  const auto* colors = Render::ActorColors(source);
  if (colors == nullptr) {
    return std::unexpected("actor palette source has an invalid slot or role");
  }
  return ActorPaletteView{*colors, Render::WritesFor(source)};
}

bool LoadLiveActorPalette(ActorPaletteSource source, std::size_t first,
                          std::span<const std::uint16_t> colors) {
  if (Render::ActorColors(source) == nullptr ||
      first > Render::kClutColorCount) {
    Render::ReportRefusal("actor palette source or color offset is invalid");
    return false;
  }
  const auto base = source.palette == ActorTexturePalette::kNormal
                        ? Render::kActorClutRowBase
                        : Render::kPulsedActorRowBase;
  return Render::LoadLiveClutRow(
      static_cast<std::uint32_t>(base + source.actor_slot),
      static_cast<std::uint32_t>(first), colors);
}

void DiscardLiveActorPaletteUpdates() {
  for (auto& writes : Render::actorPaletteWrites) writes = {};
  for (auto& writes : Render::stagedActorPaletteWrites) writes.reset();
}
}  // namespace VS::Actors
