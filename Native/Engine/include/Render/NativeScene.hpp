#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Render/NativeRenderer.hpp"

namespace VS::Render {
inline constexpr std::size_t kSceneQuadCorners = 4;
using NativeQuad = std::array<NativeVertex, kSceneQuadCorners>;

[[nodiscard]] NativeQuad SpriteVertices(NativeRect source, int x, int y,
                                        std::uint8_t brightness);

// Screen-local resources. A cancelled screen may own the presentation but
// must never deselect a target belonging to its successor.
class NativeScene {
 public:
  explicit NativeScene(NativeRenderer& renderer);
  ~NativeScene();
  NativeScene(const NativeScene&) = delete;
  NativeScene& operator=(const NativeScene&) = delete;

  [[nodiscard]] NativeTargetHandle Target(NativeTargetDescription description);
  [[nodiscard]] NativeTextureHandle Texture(const Content::NativeImage& image,
                                            std::uint32_t palette = 0);
  [[nodiscard]] NativeTextureHandle Texture(NativeTextureUpload upload);
  [[nodiscard]] NativeTextureHandle Capture(NativeTargetHandle target,
                                            NativeRect area);
  void Update(NativeTextureHandle handle, NativeTextureUpload upload);
  [[nodiscard]] NativeMaterialHandle Material(NativeMaterial material);
  void Present(NativeTargetHandle target, bool visible);
  void Begin(NativeTargetHandle target, NativeFrameOptions options);
  void Draw(NativeMaterialHandle material, const NativeQuad& vertices,
            NativeSortKey order);
  void Finish();

 private:
  NativeRenderer& renderer_;
  std::vector<NativeTargetHandle> targets_;
  std::vector<NativeTextureHandle> textures_;
  std::vector<NativeMaterialHandle> materials_;
  bool drawing_ = false;
};
}  // namespace VS::Render
