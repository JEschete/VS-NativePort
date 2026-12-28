#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EffectStyles.hpp"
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
// G00220/221 followed by G00224-226. The intervening handler and cursor
// are not style data.
inline constexpr std::size_t kTrailOffset = 0x83AE8;
inline constexpr std::size_t kTrailBytes = 60;
inline constexpr std::size_t kScriptStyleOffset = 0x83B2C;
inline constexpr std::size_t kScriptStyleBytes = 200;
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeEffectStyles(const Content::EffectStyles& styles);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertEffectTemplates(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
