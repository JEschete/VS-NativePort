#include "Extract/FileFontConversion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ConvertedImages.hpp"
#include "Content/SystemImages.hpp"
#include "Content/TitleImages.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/VariableFontConversion.hpp"

namespace VS::Extract {
namespace {
constexpr auto kAdvanceBytes = sizeof(std::uint32_t);
constexpr auto kTableBytes = Content::kFileFontSlots * kAdvanceBytes;
struct FileFontSource {
  Content::FontMetricsSpec font;
  std::size_t offset;
};
constexpr std::array kFileFonts{
    FileFontSource{Content::kTitleFileFont, kTitleFileMetricsOffset},
    FileFontSource{Content::kDataFileFont, kDataFileMetricsOffset},
};

std::expected<void, std::string> CheckAtlas(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    const Content::FontMetricsSpec& spec, Content::ConversionOutput& output) {
  auto image = Content::LoadConvertedImageById(root, previous, spec.image);
  if (!image) return std::unexpected(image.error());
  if (spec.source == Content::kTitleImageSource) {
    const auto* identity = Content::TitleImageById(spec.image);
    if (!identity || image->provenance.source != spec.source ||
        image->provenance.source_sha256 != output.source_sha256) {
      return std::unexpected(
          "title file font: stale atlas; run VS.Extract images <dir>");
    }
    return Content::CheckTitleImage(*identity, image->image);
  }
  const auto system = ReadSource(root, Content::kSystemArtSource);
  if (!system) return std::unexpected(system.error());
  const auto hash = HashOf(*system);
  if (image->provenance.source != system->path ||
      image->provenance.source_sha256 != hash) {
    return std::unexpected(
        "data file font: stale atlas; run VS.Extract system-images <dir>");
  }
  output.dependencies.push_back({system->path, hash});
  return {};
}

std::expected<std::string, std::string> PrepareFileFont(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous, const FileFontSource& input,
    ConverterBatch& batch, bool force) {
  const auto& spec = input.font;
  const auto source = ReadSource(root, spec.source);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() < input.offset + kTableBytes) {
    return std::unexpected(source->path + ": truncated file font advances");
  }
  Content::ConversionOutput output;
  output.id = spec.id;
  output.converter = spec.converter.name;
  output.source = source->path;
  output.source_sha256 = HashOf(*source);
  output.files.emplace_back(spec.path);
  if (auto valid = CheckAtlas(root, previous, spec, output); !valid) {
    return std::unexpected(valid.error());
  }
  const auto* prior = previous.Find(output.id);
  if (!force && prior) {
    if (!batch.reuse || *prior != output) {
      return std::unexpected(output.id +
                             ": changed input; preserve edits before --force");
    }
    const auto retained = Content::LoadVariableFont(root, previous, spec);
    if (!retained) return std::unexpected(retained.error());
    batch.outputs.push_back(*prior);
    return std::string{};
  }
  if (auto owned = CheckAuthoringOwnership(previous, root, output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  batch.outputs.push_back(std::move(output));
  return DecodeFileMetrics(
      std::span(source->bytes).subspan(input.offset, kTableBytes), spec);
}
}  // namespace

std::expected<std::vector<std::byte>, std::string> EncodeFileMetrics(
    const Content::VariableFontAdvances& widths) {
  if (widths.back() != 0) {
    return std::unexpected(
        "file fonts have no early alternate continuation slot");
  }
  std::vector<std::byte> bytes;
  bytes.reserve(kTableBytes);
  for (auto width : std::span(widths).first(Content::kFileFontSlots)) {
    source_bytes::Append(bytes, width, kAdvanceBytes);
  }
  return bytes;
}

std::expected<std::string, std::string> DecodeFileMetrics(
    std::span<const std::byte> original, const Content::FontMetricsSpec& spec) {
  if (original.size() != kTableBytes) {
    return std::unexpected("file font: expected 377 original word advances");
  }
  Content::VariableFontAdvances widths{};
  for (std::size_t i = 0; i < Content::kFileFontSlots; ++i) {
    const auto advance =
        source_bytes::Read(original, i * kAdvanceBytes, kAdvanceBytes);
    if (advance > std::numeric_limits<std::uint16_t>::max()) {
      return std::unexpected(
          std::format("{}: advance {} is too large", spec.id, i));
    }
    widths.at(i) = static_cast<std::uint16_t>(advance);
  }
  const auto title = spec.source == Content::kTitleImageSource;
  const auto text = FormatVariableMetrics(
      widths, spec,
      title ? "Title file list advances" : "Data menu file list advances");
  if (!text) return std::unexpected(text.error());
  const auto parsed =
      Content::ParseVariableFont(std::as_bytes(std::span(*text)), spec);
  if (!parsed) return std::unexpected(parsed.error());
  const auto exact = EncodeFileMetrics(*parsed);
  if (!exact || !std::ranges::equal(*exact, original)) {
    return std::unexpected(
        std::format("{}: advances do not reproduce their source", spec.id));
  }
  return text;
}

std::expected<void, std::string> ConvertFileFonts(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  const auto converter = Content::kFileFontConverter;
  auto batch =
      StartBatch(start->previous, converter.name, converter.version, force);
  std::array<std::string, kFileFonts.size()> documents;
  std::vector<OutputBytes> files;
  for (std::size_t i = 0; i < kFileFonts.size(); ++i) {
    const auto& input = kFileFonts.at(i);
    auto text = PrepareFileFont(root, start->previous, input, batch, force);
    if (!text) return std::unexpected(text.error());
    if (text->empty()) continue;
    documents.at(i) = std::move(*text);
    files.push_back(
        {input.font.path, std::as_bytes(std::span(documents.at(i)))});
  }
  if (files.empty()) return {};
  auto saved = PublishPreparedBatches(root, start->previous,
                                      std::span(&batch, 1), files);
  if (!saved) return std::unexpected(saved.error());
  return {};
}
}  // namespace VS::Extract
