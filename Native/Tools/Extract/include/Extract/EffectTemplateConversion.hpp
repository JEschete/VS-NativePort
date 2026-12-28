#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EffectTemplates.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {
enum class TemplateKind { kRing, kSurface, kMesh };
struct EffectTemplateSource {
  std::string_view id;
  std::string_view module;
  std::size_t offset;
  TemplateKind kind;
};

[[nodiscard]] std::span<const EffectTemplateSource> EffectTemplateSources();
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEffectTemplate(const Content::EffectTemplates& library,
                     const EffectTemplateSource& source);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertEffectTemplates(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
