#include <algorithm>
#include <array>
#include <expected>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <utility>

#include "Content/FontMetrics.hpp"
#include "Content/SystemImages.hpp"
#include "Extract/CompactFontConversion.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/VariableFontConversion.hpp"

namespace VS::Extract {
namespace {
using Text = std::expected<std::string, std::string>;

Text ImportCompact(const SourceFile& battle, const std::filesystem::path& root,
                   const Content::ConversionManifest& previous) {
  if (battle.bytes.size() < kCompactMetricsOffset + kCompactMetricsBytes) {
    return std::unexpected("BATTLE.PRG: truncated compact font");
  }
  const auto bytes = std::span(battle.bytes)
                         .subspan(kCompactMetricsOffset, kCompactMetricsBytes);
  const auto json = DecodeCompactMetrics(bytes);
  if (!json) return std::unexpected(json.error());
  const auto hud = Content::LoadCompactFontAtlas(root, previous);
  if (!hud) return std::unexpected(hud.error());
  const auto text = Content::FormatJsonText(*json) + "\n";
  const auto parsed =
      Content::ParseCompactFont(std::as_bytes(std::span(text)), *hud);
  if (!parsed) return std::unexpected(parsed.error());
  const auto round_trip = EncodeCompactMetrics(*parsed);
  if (!round_trip) return std::unexpected(round_trip.error());
  if (!std::ranges::equal(*round_trip, bytes)) {
    return std::unexpected(
        "BATTLE.PRG: compact metrics do not reproduce the source");
  }
  return text;
}

Text ImportVariable(const SourceFile& battle, const std::filesystem::path& root,
                    const Content::ConversionManifest& previous) {
  if (battle.bytes.size() < kVariableMetricsOffset + kVariableMetricsBytes) {
    return std::unexpected("BATTLE.PRG: truncated variable font");
  }
  const auto specs = Content::SystemImageSpecs(Content::kSystemArtSource);
  const auto spec = std::ranges::find(specs, Content::SystemImage::kPrimaryFont,
                                      &Content::SystemImageSpec::role);
  if (spec == specs.end()) {
    return std::unexpected("missing primary font identity");
  }
  const auto image = Content::LoadSystemImage(root, previous, *spec);
  if (!image) return std::unexpected(image.error());
  return DecodeVariableMetrics(
      std::span(battle.bytes)
          .subspan(kVariableMetricsOffset, kVariableMetricsBytes));
}

template <typename Import, typename Load>
std::expected<void, std::string> ConvertFont(
    const std::filesystem::path& root, bool force,
    const Content::FontMetricsSpec& spec, Import import_font, Load load_font) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto* atlas = start->previous.Find(spec.image);
  if (!atlas) {
    return std::unexpected(
        std::format("{} requires VS.Extract system-images first", spec.id));
  }
  const auto system = ReadSource(root, Content::kSystemArtSource);
  if (!system) return std::unexpected(system.error());
  if (HashOf(*system) != atlas->source_sha256) {
    return std::unexpected(std::format(
        "{}: stale atlas; run VS.Extract system-images <dir>", spec.id));
  }
  const auto source = ReadSource(root, Content::kFontMetricsSource);
  if (!source) return std::unexpected(source.error());
  const auto converter = spec.converter;
  auto batch =
      StartBatch(start->previous, converter.name, converter.version, force);
  Content::ConversionOutput output;
  output.id = spec.id;
  output.converter = converter.name;
  output.source = source->path;
  output.source_sha256 = HashOf(*source);
  output.dependencies.push_back({atlas->source, atlas->source_sha256});
  output.files.emplace_back(spec.path);
  if (const auto* previous = start->previous.Find(output.id);
      previous && !force) {
    if (!batch.reuse || *previous != output) {
      return std::unexpected(std::format(
          "{} inputs changed; preserve edits before --force", spec.id));
    }
    auto kept = load_font(root, start->previous);
    if (!kept) return std::unexpected(kept.error());
    return {};
  }
  auto owned = CheckAuthoringOwnership(start->previous, root, output, force);
  if (!owned) return std::unexpected(owned.error());
  const auto text = import_font(*source, root, start->previous);
  if (!text) return std::unexpected(text.error());
  batch.outputs.push_back(std::move(output));
  const std::array files{
      OutputBytes{spec.path, std::as_bytes(std::span(*text))}};
  auto saved = PublishPreparedBatches(root, start->previous,
                                      std::span(&batch, 1), files);
  if (!saved) return std::unexpected(saved.error());
  return {};
}
}  // namespace

std::expected<void, std::string> ConvertCompactFont(
    const std::filesystem::path& root, bool force) {
  return ConvertFont(root, force, Content::kCompactFontSpec, ImportCompact,
                     Content::LoadCompactFont);
}

std::expected<void, std::string> ConvertVariableFont(
    const std::filesystem::path& root, bool force) {
  return ConvertFont(root, force, Content::kVariableFontSpec, ImportVariable,
                     [](const auto& directory, const auto& previous) {
                       return Content::LoadVariableFont(directory, previous);
                     });
}
}  // namespace VS::Extract
