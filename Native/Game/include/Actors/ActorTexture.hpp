#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

#include "Content/NativeImage.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Render/ModelGeometry.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Actors {

struct ActorRecord;

enum class ActorTexturePalette : std::uint8_t { kNormal, kPulsed };

struct ActorPaletteSource {
  int actor_slot = 0;
  ActorTexturePalette palette = ActorTexturePalette::kNormal;
};

// Emitted colors and new bindings not yet consumed by texture presentation.
struct ActorPaletteView {
  std::span<const std::uint16_t> colors;
  Render::TextureInstance::IndexMask supplied{};
};

// Producer identities; shared/companion selectors are resolved by the binding.
[[nodiscard]] std::expected<ActorPaletteView, std::string> LiveActorPalette(
    ActorPaletteSource source);
[[nodiscard]] bool LoadLiveActorPalette(ActorPaletteSource source,
                                        std::size_t first,
                                        std::span<const std::uint16_t> colors);
void RefreshLiveActorTexturePalettes();
void DiscardLiveActorPaletteUpdates();

struct ActorTextureResource {
  // The resolved texture lender, which need not be the geometry's definition.
  std::shared_ptr<const Content::ShpModelDocument> definition;
  std::shared_ptr<const Content::NativeImage> image;
};

[[nodiscard]]
std::expected<std::shared_ptr<const ActorTextureResource>, std::string>
BuildActorTexture(std::shared_ptr<const Content::ShpModelDocument> definition);

class ActorTextureInstance {
 public:
  // A footprint limits palette validation to the texels the drawing faces
  // sample; without one every texel counts.
  [[nodiscard]] static std::expected<ActorTextureInstance, std::string> Create(
      std::shared_ptr<const ActorTextureResource> resource,
      std::shared_ptr<const Render::TextureFootprint> footprint = {});

  [[nodiscard]]
  static std::expected<std::shared_ptr<Render::TextureInstance>, std::string>
  BindUpdateTarget(const std::shared_ptr<ActorTextureInstance>& instance);

  [[nodiscard]] const ActorTextureResource& Resource() const noexcept {
    return *resource_;
  }
  [[nodiscard]] const Render::TextureInstance& Texture() const noexcept {
    return texture_;
  }

  // Unwritten entries stay unbound, even when the import preview padded them.
  [[nodiscard]] std::expected<void, std::string> UpdatePalette(
      ActorTexturePalette palette, std::size_t first,
      std::span<const std::uint16_t> colors);
  [[nodiscard]] std::expected<void, std::string> MergePalette(
      ActorTexturePalette palette, const ActorTextureInstance& source,
      ActorTexturePalette source_palette);
  [[nodiscard]] std::expected<void, std::string> RefreshPalette(
      ActorTexturePalette palette, const ActorPaletteView& source);
  [[nodiscard]] std::expected<void, std::string> ValidatePalette(
      ActorTexturePalette palette) const;

  [[nodiscard]] std::expected<void, std::string> ReplacePatches(
      std::span<const Render::TexturePatch> patches);
  void Restore();

 private:
  ActorTextureInstance(std::shared_ptr<const ActorTextureResource> resource,
                       Render::TextureInstance texture);

  std::shared_ptr<const ActorTextureResource> resource_;
  Render::TextureInstance texture_;
};

// Validates every used index in the normal and, when selected, pulsed row.
// The returned material retains the instance, including subsequent updates.
[[nodiscard]] std::expected<Render::NativeModelSurface, std::string>
BindActorTextureSurface(
    const std::shared_ptr<const ActorTextureInstance>& instance,
    bool uses_pulsed_palette, Render::BlendMode blend);

[[nodiscard]] std::shared_ptr<ActorTextureInstance> LiveActorTexture(
    const ActorRecord& actor);

}  // namespace VS::Actors
