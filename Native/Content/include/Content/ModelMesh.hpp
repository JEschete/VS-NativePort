#pragma once

#include <expected>
#include <string>

#include "Content/ShpFile.hpp"
#include "Render/ModelGeometry.hpp"

namespace VS::Content {

// Compiles typed geometry for the renderer without source headers, offsets or
// polygon records. Source-only fields remain in the authoring definition.
[[nodiscard]] std::expected<Render::ModelMesh, std::string> BuildModelMesh(
    const ShpModel& model);

}  // namespace VS::Content
