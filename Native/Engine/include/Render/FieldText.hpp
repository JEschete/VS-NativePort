#pragma once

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
struct TextLayout;
struct DrawPolygon;

void VisitFieldPolygon(const DrawPolygon& polygon);
void QueueFieldShade(const void* boundary, std::uint8_t brightness);
void QueueFieldGradient(const void* boundary, std::uint32_t x,
                        std::uint32_t width, std::uint8_t left,
                        std::uint8_t right);
void QueueFieldShadeRow(const void* boundary, int x, int y, int width,
                        std::uint8_t brightness);

enum class RowFade { kNone, kIn, kOut };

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
  // Closed-frame operation. The field keeps its logical dimensions and the
  // displayed picture; queued draws retain their logical clips and UVs.
  [[nodiscard]] std::expected<void, std::string> Reconfigure(
      NativeExtent pixels);
  void SetVisible(bool enabled);
  void Reset();
  void Row(const TextLayout& text, int x, int y, RowFade fade);

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

[[nodiscard]] FieldText* LiveFieldText() noexcept;
}  // namespace VS::Render
