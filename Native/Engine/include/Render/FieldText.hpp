#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>

namespace VS::Content {
struct BattleImages;
struct NativeImage;
}  // namespace VS::Content

namespace VS::Render {
class NativeRenderer;
class InterfaceArt;
struct NativeExtent;
enum class NativeTargetHandle : std::uint64_t;
struct TextLayout;
struct DrawPolygon;

void VisitFieldPolygon(const DrawPolygon& polygon);
void QueueFieldShade(std::size_t boundary, std::uint8_t brightness);
void QueueFieldGradient(std::size_t boundary, std::uint32_t x,
                        std::uint32_t width, std::uint8_t left,
                        std::uint8_t right);

enum class RowFade { kNone, kIn, kOut };

// Extra logical columns on each side of the original projection. Round
// 16:9 to the nearest even raster width so the center stays pixel aligned.
enum class FieldAspect : int {
  kOriginal = 0,
  k16x10 = 32,
  kFill16x9 = 39,
  k16x9 = 53,
  k21x9 = 120
};
struct FieldWindow {
  std::uint32_t width, height, top;
  float aspect;
};
[[nodiscard]] int LiveFieldSide() noexcept;
[[nodiscard]] bool LiveTextureStability() noexcept;

// The field has separate drawing and displayed buffers. Immediate draws
// still affect the last draw buffer until the next swap. A host owns this
// session inside its device lifetime, including when no menu is open.
class FieldText {
 public:
  explicit FieldText(NativeRenderer& renderer);
  ~FieldText();
  FieldText(const FieldText&) = delete;
  FieldText& operator=(const FieldText&) = delete;

  void BindFont(const Content::NativeImage& glyphs,
                const Content::NativeImage& colors);
  void BindInterface(const Content::BattleImages& images);
  [[nodiscard]] const InterfaceArt& Art() const;
  void Begin();
  [[nodiscard]] std::expected<void, std::string> SetAspect(FieldAspect aspect);
  void FrameScene(bool expandable, bool authored = false);
  void FrameFixedArt();
  [[nodiscard]] int DisplayedSide() const noexcept;
  [[nodiscard]] FieldWindow DisplayedWindow() const noexcept;
  // Closed-frame operation. The field keeps its logical dimensions and the
  // displayed picture; queued draws retain their logical clips and UVs.
  [[nodiscard]] std::expected<void, std::string> Reconfigure(
      NativeExtent pixels);
  void SetVisible(bool enabled);
  [[nodiscard]] std::expected<void, std::string> SetInterpolation(bool enabled);
  void SetTextureStability(bool enabled);
  void SetSharpSceneEdges(bool enabled);
  void SetBlackRoomLoading(bool enabled);
  void DiscardMotion();
  void TrackScene(int zone, int room, int mode, int fields);
  [[nodiscard]] NativeTargetHandle Sample(NativeTargetHandle displayed,
                                          float fraction);
  void Reset();
  void Row(const TextLayout& text, int x, int y, RowFade fade);

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

[[nodiscard]] FieldText* LiveFieldText() noexcept;
}  // namespace VS::Render
