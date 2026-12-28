#pragma once
#include <expected>
#include <string>

#include "Content/EffectTemplates.hpp"
#include "Effects/Templates/SurfaceCore.hpp"

namespace VS::Effects::plugins {
using RingPalette = Content::RingPalette;
using SurfaceProfile = Content::EffectProfile;
using Mesh10VertexTable = decltype(Content::EffectMesh::vertices);
using Mesh10FaceTable = decltype(Content::EffectMesh::faces);

// Check the entire library before replacing any renderer's inputs.
[[nodiscard]] std::expected<void, std::string> BindTemplates(
    Content::EffectTemplates library);
[[nodiscard]] Content::EffectTemplates BoundTemplates();
}  // namespace VS::Effects::plugins
