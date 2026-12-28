#include "Extract/EffectTemplateConversion.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Content/SourceBytes.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EffectTemplateSources.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Library = Content::EffectTemplates;
using Bytes = std::vector<std::byte>;
using View = std::span<const std::byte>;
template <typename T>
using Result = std::expected<T, std::string>;
namespace source_bytes = Content::source_bytes;
constexpr auto kConverter = Content::kEffectTemplatesConverter;
constexpr auto kTriples = Content::kEffectMeshCorners;
constexpr std::size_t kRingStride = 4;
constexpr std::size_t kZOffset = 4;
constexpr std::size_t kFourthHalf = 6;
constexpr std::size_t kVectorBytes = 8;
constexpr std::size_t kPaletteBytes = 32;
constexpr std::size_t kSurfaceBytes = 640;
constexpr std::size_t kSourceTriangles = 16;
constexpr std::size_t kTriangleBytes = kTriples * 2;
constexpr auto kVertexBytes = Content::kEffectMeshVertices * kVectorBytes;
constexpr auto kMeshBytes = kVertexBytes + kSourceTriangles * kTriangleBytes;
constexpr std::uint8_t kUvCount = 6;

Result<View> Payload(const SourceFile& file,
                     const EffectTemplateSource& source) {
  std::size_t size = kPaletteBytes;
  if (source.kind == TemplateKind::kSurface) size = kSurfaceBytes;
  if (source.kind == TemplateKind::kMesh) size = kMeshBytes;
  if (source.offset > file.bytes.size() ||
      size > file.bytes.size() - source.offset) {
    return std::unexpected(std::format("{}: {} truncated at {:#x}", file.path,
                                       source.id, source.offset));
  }
  return View(file.bytes).subspan(source.offset, size);
}

std::uint8_t Byte(View data, std::size_t offset) {
  return std::to_integer<std::uint8_t>(data[offset]);
}

std::int16_t Half(View data, std::size_t offset) {
  return std::bit_cast<std::int16_t>(
      static_cast<std::uint16_t>(source_bytes::Read(data, offset, 2)));
}

Content::EffectPoint Point(View data) {
  return {Half(data, 0), Half(data, 2), Half(data, kZOffset)};
}

Result<void> DecodeMesh(View data, Content::EffectMesh& mesh) {
  for (auto& vertex : mesh.vertices) {
    const auto color = Half(data, kFourthHalf);
    if (color < 0 || color > 1) {
      return std::unexpected("unknown vertex color selector");
    }
    vertex = {Point(data), static_cast<std::uint16_t>(color)};
    data = data.subspan(kVectorBytes);
  }
  mesh.faces.resize(kSourceTriangles);
  for (auto& face : mesh.faces) {
    for (std::size_t i = 0; i < kTriples; ++i) {
      const auto vertex = Byte(data, i);
      const auto uv = Byte(data, i + kTriples);
      if (vertex >= mesh.vertices.size() || uv % 2 || uv / 2 >= kUvCount) {
        return std::unexpected("invalid triangle vertex or UV pair offset");
      }
      face.vertices.at(i) = vertex;
      face.uvs.at(i) = static_cast<std::uint8_t>(uv / 2);
    }
    data = data.subspan(kTriangleBytes);
  }
  return {};
}

Result<void> Decode(Library& library, const EffectTemplateSource& source,
                    View data) {
  const std::string id(source.id);
  switch (source.kind) {
    case TemplateKind::kRing:
      for (auto& entry : library.palettes[id]) {
        entry.rows = {Byte(data, 0), Byte(data, 1), Byte(data, 2)};
        if (Byte(data, kRingStride - 1) != 0) {
          return std::unexpected("nonzero reserved ring byte");
        }
        data = data.subspan(kRingStride);
      }
      return {};
    case TemplateKind::kSurface:
      for (auto& point : library.profiles[id]) {
        point = Point(data);
        if (Half(data, kFourthHalf) != 0) {
          return std::unexpected("nonzero reserved profile halfword");
        }
        data = data.subspan(kVectorBytes);
      }
      return {};
    case TemplateKind::kMesh:
      return DecodeMesh(data, library.meshes[id]);
  }
  return std::unexpected("unknown template kind");
}

void WritePoint(Bytes& bytes, Content::EffectPoint point, std::uint16_t last) {
  for (auto value : {point.x, point.y, point.z}) {
    source_bytes::Append(bytes, static_cast<std::uint16_t>(value), 2);
  }
  source_bytes::Append(bytes, last, 2);
}

Result<void> WriteMesh(Bytes& bytes, const Content::EffectMesh& mesh) {
  if (mesh.faces.size() != kSourceTriangles) {
    return std::unexpected("original template requires sixteen triangles");
  }
  for (const auto& vertex : mesh.vertices) {
    if (vertex.color > 1) {
      return std::unexpected("unknown vertex color selector");
    }
    WritePoint(bytes, vertex.point, vertex.color);
  }
  for (const auto& face : mesh.faces) {
    for (auto vertex : face.vertices) {
      if (vertex >= mesh.vertices.size()) {
        return std::unexpected("invalid vertex");
      }
      bytes.push_back(static_cast<std::byte>(vertex));
    }
    for (auto uv : face.uvs) {
      if (uv >= kUvCount) return std::unexpected("invalid UV pair");
      bytes.push_back(static_cast<std::byte>(uv * 2));
    }
  }
  return {};
}

using Inputs = std::map<std::string, SourceFile, std::less<>>;
Result<Inputs> ReadInputs(const std::filesystem::path& root,
                          const RunStart& start) {
  Inputs inputs;
  for (const auto& source : kSourceTables) {
    if (inputs.contains(source.module)) continue;
    auto found = std::ranges::find(start.entries, source.module,
                                   &Content::DataStore::Entry::path);
    if (found == start.entries.end() || found->form != "raw") {
      return std::unexpected(std::string(source.module) +
                             ": expected raw module source");
    }
    auto file = ReadSource(root, source.module);
    if (!file) return std::unexpected(file.error());
    if (file->bytes.size() != found->size) {
      return std::unexpected(file->path + ": size differs from files.tsv");
    }
    inputs.emplace(found->path, std::move(*file));
  }
  return inputs;
}

Result<std::string> Convert(const Inputs& inputs) {
  Library library;
  for (const auto& source : kSourceTables) {
    auto data = Payload(inputs.at(std::string(source.module)), source);
    if (!data) return std::unexpected(data.error());
    if (auto result = Decode(library, source, *data); !result) {
      return std::unexpected(
          std::format("{}: {}: {}", source.module, source.id, result.error()));
    }
  }
  auto text = Content::FormatEffectTemplates(library);
  auto parsed = Content::ParseEffectTemplates(std::as_bytes(std::span(text)),
                                              Content::kEffectTemplatesPath);
  if (!parsed) return std::unexpected(parsed.error());
  if (*parsed != library) {
    return std::unexpected("template library changed on reload");
  }
  for (const auto& source : kSourceTables) {
    auto original = Payload(inputs.at(std::string(source.module)), source);
    auto encoded = EncodeEffectTemplate(*parsed, source);
    if (!original || !encoded || !std::ranges::equal(*encoded, *original)) {
      return std::unexpected(std::string(source.id) +
                             ": source reconstruction differs");
    }
  }
  return text;
}

Result<void> ValidateExisting(const std::filesystem::path& root,
                              const std::string& schema) {
  auto bytes =
      ReadFileBytes(root / Platform::Utf8Path(Content::kEffectTemplatesPath));
  if (!bytes) return std::unexpected(bytes.error());
  auto parsed =
      Content::ParseEffectTemplates(*bytes, Content::kEffectTemplatesPath);
  if (!parsed) return std::unexpected(parsed.error());
  if (parsed->palettes.size() + parsed->profiles.size() +
          parsed->meshes.size() !=
      kSourceTables.size()) {
    return std::unexpected("expected one definition per effect template");
  }
  for (const auto& source : kSourceTables) {
    const bool present = source.kind == TemplateKind::kMesh
                             ? parsed->meshes.contains(source.id)
                         : source.kind == TemplateKind::kSurface
                             ? parsed->profiles.contains(source.id)
                             : parsed->palettes.contains(source.id);
    if (!present) {
      return std::unexpected(std::string(source.id) +
                             ": missing effect template");
    }
  }
  auto file = ReadFileBytes(
      root / Platform::Utf8Path(Content::kEffectTemplatesSchemaPath));
  if (!file || !std::ranges::equal(*file, std::as_bytes(std::span(schema)))) {
    return std::unexpected("missing or altered effect template schema");
  }
  return {};
}
}  // namespace

std::span<const EffectTemplateSource> EffectTemplateSources() {
  return kSourceTables;
}

Result<Bytes> EncodeEffectTemplate(const Library& library,
                                   const EffectTemplateSource& source) {
  Bytes bytes;
  switch (source.kind) {
    case TemplateKind::kRing: {
      auto at = library.palettes.find(source.id);
      if (at == library.palettes.end()) break;
      for (const auto& entry : at->second) {
        for (auto row : entry.rows) {
          bytes.push_back(static_cast<std::byte>(row));
        }
        bytes.push_back(std::byte{});
      }
      return bytes;
    }
    case TemplateKind::kSurface: {
      auto at = library.profiles.find(source.id);
      if (at == library.profiles.end()) break;
      for (auto point : at->second) WritePoint(bytes, point, 0);
      return bytes;
    }
    case TemplateKind::kMesh: {
      auto at = library.meshes.find(source.id);
      if (at == library.meshes.end()) break;
      auto result = WriteMesh(bytes, at->second);
      if (!result) return std::unexpected(result.error());
      return bytes;
    }
  }
  return std::unexpected(std::string(source.id) + ": missing effect template");
}

Result<TableConversionReport> ConvertEffectTemplates(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto inputs = ReadInputs(root, *start);
  if (!inputs) return std::unexpected(inputs.error());
  auto batch =
      StartBatch(start->previous, kConverter.name, kConverter.version, force);
  Content::ConversionOutput output;
  output.id = Content::kEffectTemplatesId;
  output.converter = kConverter.name;
  output.files = {std::string(Content::kEffectTemplatesPath),
                  std::string(Content::kEffectTemplatesSchemaPath)};
  output.note =
      "Effect renderer palettes, profiles and meshes only; excludes plugin "
      "code";
  for (const auto& [path, file] : *inputs) {
    if (output.source.empty()) {
      output.source = path;
      output.source_sha256 = HashOf(file);
    } else {
      output.dependencies.push_back({path, HashOf(file)});
    }
  }
  auto write =
      RecordAuthoringOutput(start->previous, root, batch, output, force);
  if (!write) return std::unexpected(write.error());
  const auto schema = Content::FormatEffectTemplatesSchema();
  if (!*write) {
    auto valid = ValidateExisting(root, schema);
    if (!valid) return std::unexpected(valid.error());
    return TableConversionReport{.unchanged = 1};
  }
  auto text = Convert(*inputs);
  if (!text) return std::unexpected(text.error());
  const std::array files{
      OutputBytes{output.files.at(0), std::as_bytes(std::span(*text))},
      OutputBytes{output.files.at(1), std::as_bytes(std::span(schema))}};
  auto published = PublishPreparedBatches(root, start->previous,
                                          std::span(&batch, 1), files);
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
