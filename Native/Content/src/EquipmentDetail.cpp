#include "Content/EquipmentDetail.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <span>
#include <string>

#include "Content/ItemHelpText.hpp"

namespace VS::Content {
namespace {
struct Argument {
  std::string_view role;
  std::string_view id;
};

std::expected<void, std::string> AppendLine(
    NativeText& output, const NativeTextCatalog& catalog, std::string_view line,
    std::span<const Argument> arguments,
    std::span<const TextToken> material = {}) {
  const auto format = catalog.Find(line);
  if (!format) return std::unexpected(format.error());
  std::uint8_t palette = 0;
  for (std::size_t i = 0; i < format->size(); ++i) {
    const auto& token = (*format)[i];
    if (token.kind != TextTokenKind::kArgument) {
      if (token.kind == TextTokenKind::kPalette) palette = token.palette;
      output.push_back(token);
      continue;
    }
    const auto found =
        std::ranges::find(arguments, token.identity, &Argument::role);
    if (found == arguments.end()) {
      return std::unexpected(std::format("{}: unknown role {} at token {}",
                                         line, token.identity, i));
    }
    auto tokens = material;
    if (found->role != "material" || material.empty()) {
      const auto field = catalog.Find(found->id);
      if (!field) return std::unexpected(field.error());
      tokens = *field;
    }
    output.insert(output.end(), tokens.begin(), tokens.end());
    if (std::ranges::any_of(tokens, [](const auto& part) {
          return part.kind == TextTokenKind::kPalette;
        })) {
      output.push_back({TextTokenKind::kPalette, {}, 0, palette});
    }
  }
  return {};
}
}  // namespace

std::expected<NativeText, std::string> BindEquipmentHelp(
    const NativeTextCatalog& catalog, std::string_view help,
    const EquipmentDetail& detail) {
  NativeText text;
  if (!help.empty()) {
    const auto field = catalog.Find(help);
    if (!field) return std::unexpected(field.error());
    text.assign(field->begin(), field->end());
  }
  if (detail.empty()) return text;
  if (!detail.title.empty()) {
    const std::array values{Argument{"prefix", detail.prefix},
                            Argument{"title", detail.title}};
    if (auto result = AppendLine(text, catalog, kClassLine, values); !result) {
      return std::unexpected(result.error());
    }
  }
  if (std::ranges::any_of(text, [](const auto& token) {
        return token.kind == TextTokenKind::kPalette;
      })) {
    text.push_back({TextTokenKind::kPalette, {}, 0, 0});
  }
  const std::array values{
      Argument{"material", detail.material},
      Argument{"category", detail.category}, Argument{"damage", detail.damage},
      Argument{"hands", detail.hands}, Argument{"grip", detail.grip}};
  if (auto result =
          AppendLine(text, catalog, detail.line, values, detail.material_name);
      !result) {
    return std::unexpected(result.error());
  }
  return text;
}
}  // namespace VS::Content
