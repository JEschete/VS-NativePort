// Hand-maintained (tools/port/owned.csv).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "Audio/Stream.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/NativeImage.hpp"
#include "Ending/DisplayHost.hpp"

// ENDING.PRG's staff roll: the credits timeline's events, the element
// renderers that scroll its text and fade its illustrations, and the frame
// loop. The host lends the credits timeline (Content/CreditsTimeline.hpp)
// and the credits font metrics (Content/CreditsFontCatalog.hpp), both
// authored data, and loads the converted staff-roll images
// (Content/EndingArt.hpp) by id.
namespace VS::Ending::Credits {
inline constexpr std::size_t kElementCount = 32;
inline constexpr std::size_t kIllustrationCount = 16;
inline constexpr std::size_t kRippleRows = 4;
inline constexpr std::size_t kRippleColumns = 16;
// The 4x16 distance grid plus the row and entry the last row of quads reads
// past it (see FillRippleGrid).
inline constexpr std::size_t kRippleGridRows = kRippleRows + 1;
inline constexpr std::size_t kRippleGridArea = kRippleGridRows * kRippleColumns;
inline constexpr std::size_t kRippleGridEntries = kRippleGridArea + 1;
inline constexpr std::uint32_t kStartButton = 1U << 11U;
// The scene ordering slot the frame is drawn from.
inline constexpr int kFrameOrderingSlot = 0x7FF;
// The staff roll's music: the converted ENDING.XA track, started at full disc
// volume (the original request's 0x7FFF word).
inline constexpr Audio::XaStreamRequest kEndingMusic{
    .stream = "audio.xa.ending",
    .volume = Audio::kMaximumXaVolume,
};

enum class ElementKind : std::uint8_t {
  kNone,
  kPhantomPainRipple,
  kFinCaption,
  kScrollingTitleLogo,
  kIllustration,
  kScrollingText,
  kScrollingCopyright,
  kBackground,
  kFadeInBackground,
  kFadeOutBackground,
  kFadeOutForSkip
};

// _creditsElement: phase 0 is a free slot, a negative phase is freed on the
// next DrawElements pass and a positive phase is drawn.
struct Element {
  ElementKind kind = ElementKind::kNone;
  std::int16_t phase = 0;
  std::uint16_t animation_frame = 0;
  std::uint16_t illustration_index = 0;
  std::uint16_t width = 0;
  std::int32_t x_fixed8 = 0;
  std::int32_t y_fixed8 = 0;
  // The timeline event that holds the element's text line.
  std::size_t text_event = 0;
};

struct RippleState {
  std::int32_t phase_angle = 0;
  std::int32_t scale_frame = 0;
  std::array<std::uint8_t, kRippleGridEntries> distance_grid{};
};

struct IllustrationState {
  std::int16_t brightness = 0;
  std::int16_t texture_page_x = 0;
  std::uint16_t palette_y = 0;
  std::array<std::uint16_t, kIllustrationCount> hold_frames{};
};

struct State {
  std::array<Element, kElementCount> elements{};
  bool has_finished = false;
  bool is_background_fading = false;
  bool was_skip_requested = false;
  std::int32_t elapsed_frames = 0;
  // Frames the timeline still waits, and its next event.
  std::int32_t event_delay_frames = 0;
  std::size_t event_cursor = 0;
  std::int16_t scroll_speed_fixed8 = 0;
  std::uint16_t background_brightness = 0;
  RippleState ripple{};
  IllustrationState illustration{};
};

struct ModelVertex {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
};

// A Gouraud quad's corner: its screen position and grey level.
struct ShadedVertex {
  ScreenPoint position{};
  std::uint8_t brightness = 0;
};

struct DisplaySettings {
  std::int16_t width = 0;
  std::int16_t height = 0;
  int projection_distance = 0;
  Render::ClearColor background{};
};

class StaffRollHost : public DisplayHost {
 public:
  // Captures an unrotated view `depth` along z and the current projection.
  virtual void BeginRippleProjection(int depth) = 0;
  // Projects a quad through the view and projection BeginRippleProjection
  // captured.
  [[nodiscard]] virtual std::array<ScreenPoint, kQuadCorners> ProjectQuad(
      const std::array<ModelVertex, kQuadCorners>& vertices) = 0;
  // Starts the converted XA track music names (kEndingMusic); a track that
  // cannot start leaves the roll silent.
  virtual void StartEndingMusic(const Audio::XaStreamRequest& music) = 0;
  // Asks a playing track to end; nothing when none plays.
  virtual void StopMusic() = 0;
  // Loads every staff-roll image (Content::EndingArtImages) and keeps them
  // until ReleaseStaffRollImages. A host that cannot load one logs why;
  // StaffRollImage is then null for it.
  virtual void LoadStaffRollImages() = 0;
  // The loaded image `id`; null when it is not loaded.
  [[nodiscard]] virtual const Content::NativeImage* StaffRollImage(
      std::string_view id) const = 0;
  virtual void ReleaseStaffRollImages() = 0;
  // The credits timeline; null when none is loaded, which skips the roll.
  [[nodiscard]] virtual const Content::CreditsTimeline* Timeline() = 0;
  // The credits font metrics; null when there are none, which skips the roll.
  [[nodiscard]] virtual const Content::CreditsFont* Font() = 0;
  // Commits the clear; false when it was refused and nothing was written.
  [[nodiscard]] virtual bool UpdateClearProgress() = 0;
  virtual void ShowClearResults() = 0;
};

// Fills the distance grid, including the entries past its 4x16 rows that the
// last row of quads reads.
void FillRippleGrid(RippleState& ripple);

void DrawPhantomPainRipple(Element& element, RippleState& ripple,
                           StaffRollHost& host);
void DrawFinCaption(Element& element, DisplayHost& host);
void DrawScrollingTitleLogo(Element& element, const State& state,
                            DisplayHost& host);
[[nodiscard]] int DistanceFromScreenCenter(int x, int y);
void ApplyRadialVertexFade(std::span<ShadedVertex, kQuadCorners> corners,
                           std::int16_t fade_step, bool fade_out);
void DrawIllustration(Element& element, State& state, StaffRollHost& host);
[[nodiscard]] std::int16_t MeasureTextWidth(std::span<const std::uint8_t> text,
                                            const Content::CreditsFont& font);
void DrawScrollingText(Element& element, const State& state,
                       StaffRollHost& host);
void DrawScrollingCopyright(Element& element, const State& state,
                            DisplayHost& host);
void DrawBackground(const State& state, DisplayHost& host);
void FadeInBackground(Element& element, State& state);
void FadeOutBackground(Element& element, State& state);
void FadeOutForSkip(Element& element, State& state, DisplayHost& host);
// Plays the staff roll from the host's timeline, starting each illustration's
// hold time from it, then commits the clear and shows its results; false when
// the commit was refused. A missing timeline or font, or a staff-roll image
// that is missing or does not fit its VRAM rectangles, skips the roll but not
// the clear.
[[nodiscard]] bool RunStaffRoll(State& state, StaffRollHost& host);
[[nodiscard]] DrawEnvironment ConfigureDrawEnvironment();
void RunFrames(State& state, StaffRollHost& host);
// The reason the loaded staff-roll image `id` cannot be uploaded (missing,
// unknown, or its depth, size or palette does not fit the registry's VRAM
// rectangles); empty when it can.
[[nodiscard]] std::string StaffRollImageRefusal(std::string_view id,
                                                const StaffRollHost& host);
// Uploads the staff-roll image `id`'s palette to its CLUT rectangle, then its
// pixels to its image rectangle; false, uploading nothing, when it is refused.
bool UploadTexture(std::string_view id, StaffRollHost& host);
void ResetElements(State& state);
int DrawElements(State& state, StaffRollHost& host);
// The first free slot after the main one, set to start `kind`; null when
// every slot is in use.
Element* AddElement(State& state, ElementKind kind);
// The main slot set to start `kind`; null while it is in use.
Element* ReserveMainElement(State& state, ElementKind kind);
// Runs the timeline's events until one yields the frame.
void ExecuteScript(State& state, StaffRollHost& host);
void DrawSmallText(ScreenPoint origin, int palette_row_offset,
                   std::span<const std::uint8_t> text, DisplayHost& host);
void InitializeDisplay(const DisplaySettings& settings, DisplayHost& host);
void PresentFrame(int ordering_slot, DisplayHost& host);
void AllocateRenderBuffers(DisplayHost& host);
void BeginFrame(DisplayHost& host);
void StartMusic(StaffRollHost& host);
void WaitForMusicEnd(StaffRollHost& host);
}  // namespace VS::Ending::Credits
