#pragma once

#include <expected>
#include <string>

#include "Content/ShpFile.hpp"
#include "Render/ModelGeometry.hpp"

namespace VS::Render {

// Compiles typed geometry for the renderer without source headers, offsets or
// polygon records. Source-only fields remain in the authoring definition.
[[nodiscard]] std::expected<ModelMesh, std::string> BuildModelMesh(
    const Content::ShpModel& model);

}  // namespace VS::Render
