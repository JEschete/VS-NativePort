#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ImageFiles.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectTextureConversion.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports the effect packages (#216): every EFFECT/ENNN.P into
// effects/<slug>.json with the JSON Schema, its sprites bound to the FBT pages
// and FBC palette EFFPURGE.BIN loads with it. Each assigned sound slot names
// its own editable sequence under audio/sfx. Layouts, reserved bits, gaps and
// padding stay offline under effects/import and audio/import; every output
// rebuilds its original byte for byte before publication.
namespace VS::Extract {

// One converted package and the named sequences and offline layouts it owns.
struct ConvertedEffect {
  Content::EffectDocument document;
  Content::EffectPackageImport import;
  std::vector<Content::EffectBlockStats> blocks;
  std::vector<Content::ImageFile> audio_files;
};

// Refuses a package that does not decode, validate, reload or rebuild
// exactly. `binding` gives its textures and behaviors; null binds neither.
[[nodiscard]] std::expected<ConvertedEffect, std::string> ConvertEffectPackage(
    const SourceFile& file, std::string_view id,
    const EffectPackageBinding* binding);

// Each package's effect id by number: effect.resident for E000 (the package
// the battle code keeps loaded), else its id among `played`, the effects the
// action table plays (ActionEffectIds), else its scene or timeline role. The
// actions come from SLUS_010.40 when the disc lists it, which each output then
// depends on.
[[nodiscard]] std::expected<std::map<std::uint32_t, std::string>, std::string>
NameEffectPackages(std::span<const std::uint32_t> numbers,
                   const Content::EffectIds& played);

[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEffects(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
