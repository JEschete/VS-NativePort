#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "Content/ShpFile.hpp"
#include "Render/ModelGeometry.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {

// Compiles typed geometry for the renderer without source headers, offsets or
// polygon records. Source-only fields remain in the authoring definition.
[[nodiscard]] std::expected<ModelMesh, std::string> BuildModelMesh(
    const Content::ShpModel& model);

// The texels of a `width` x `height` image that `mesh`'s faces can sample: a
// texel is sampled when a face's UV hull holds a point whose floor is that
// texel. UVs beyond the image mark nothing.
[[nodiscard]] TextureFootprint ModelTextureFootprint(const ModelMesh& mesh,
                                                     std::uint32_t width,
                                                     std::uint32_t height);

}  // namespace VS::Render
