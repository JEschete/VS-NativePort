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
#include "Extract/SceneAuthoring.hpp"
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

Result<void> ValidateExisting(const std::filesystem::path& root) {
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

Result<Bytes> EncodeEffectStyles(const Content::EffectStyles& styles) {
  Bytes bytes;
  const auto channels = [&](std::uint8_t r, std::uint8_t g, std::uint8_t b,
                            std::uint8_t last) {
    for (auto value : {r, g, b, last}) {
      bytes.push_back(static_cast<std::byte>(value));
    }
  };
  for (auto color : styles.additive) {
    channels(color.r, color.g, color.b, 0);
  }
  for (auto color : styles.distortion) {
    channels(color.r, color.g, color.b, 0);
  }
  for (auto value : styles.variants) {
    bytes.push_back(static_cast<std::byte>(value));
  }
  for (const auto& pair : styles.paired) {
    for (auto c : pair) {
      channels(c.red, c.green, c.blue, 0);
    }
  }
  for (const auto& table : styles.tables) {
    for (const auto& [c, definition] : table) {
      if (!std::in_range<std::uint8_t>(definition)) {
        return std::unexpected("particle definition exceeds source byte");
      }
      channels(c.red, c.green, c.blue, static_cast<std::uint8_t>(definition));
    }
  }
  return bytes;
}

namespace {
Result<std::string> ConvertStyles(View image) {
  static_assert((Content::kTrailColors + Content::kDistortionColors) *
                    kRingStride ==
                kTrailBytes);
  static_assert(
      Content::kVariantCount +
          Content::kPresetCount * kRingStride *
              (Content::PairedColorPreset{}.size() + Content::kTableEntries) ==
      kScriptStyleBytes);
  if (image.size() < kScriptStyleOffset + kScriptStyleBytes) {
    return std::unexpected("BATTLE.PRG: truncated effect style tables");
  }
  const auto trails = image.subspan(kTrailOffset, kTrailBytes);
  const auto scripts = image.subspan(kScriptStyleOffset, kScriptStyleBytes);
  Content::EffectStyles styles;
  auto remaining = trails;
  const auto next = [&]() {
    const auto value = Byte(remaining, 0);
    remaining = remaining.subspan(1);
    return value;
  };
  const auto color = [&]() {
    const Content::TrailColor result{next(), next(), next()};
    next();
    return result;
  };
  std::ranges::generate(styles.additive, color);
  std::ranges::generate(styles.distortion, color);
  remaining = scripts;
  std::ranges::generate(styles.variants, next);
  for (auto& pair : styles.paired) {
    for (auto& curves : pair) {
      curves = {next(), next(), next()};
      next();
    }
  }
  for (auto& table : styles.tables) {
    for (auto& entry : table) {
      entry = {{next(), next(), next()}, next()};
    }
  }
  const auto text = Content::FormatEffectStyles(styles);
  auto parsed = Content::ParseEffectStyles(std::as_bytes(std::span(text)),
                                           Content::kEffectStylesPath);
  if (!parsed) return std::unexpected(parsed.error());
  auto encoded = EncodeEffectStyles(*parsed);
  if (*parsed != styles || !encoded ||
      encoded->size() != trails.size() + scripts.size() ||
      !std::ranges::equal(View(*encoded).first(kTrailBytes), trails) ||
      !std::ranges::equal(View(*encoded).subspan(kTrailBytes), scripts)) {
    return std::unexpected(
        "BATTLE.PRG: effect styles or reserved bytes changed on reload");
  }
  return text;
}

struct Documents {
  std::string templates;
  std::string styles;
  std::string template_schema = Content::FormatEffectTemplatesSchema();
  std::string style_schema = Content::FormatEffectStylesSchema();
  std::vector<OutputBytes> files;

  void Add(std::string_view path, const std::string& text) {
    files.push_back({path, std::as_bytes(std::span(text))});
  }

  Result<void> PrepareSchema(const std::filesystem::path& root,
                             std::string_view path, const std::string& schema,
                             bool force) {
    const auto file = root / Platform::Utf8Path(path);
    if (force || !std::filesystem::exists(file)) {
      Add(path, schema);
      return {};
    }
    auto bytes = ReadFileBytes(file);
    if (!bytes) return std::unexpected(bytes.error());
    if (!std::ranges::equal(*bytes, std::as_bytes(std::span(schema)))) {
      return std::unexpected(std::string(path) + ": altered effect schema");
    }
    return {};
  }
};

Result<bool> PrepareStyles(const std::filesystem::path& root,
                           const RunStart& start, ConverterBatch& batch,
                           Documents& docs, bool force) {
  auto source = ReadSource(root, Content::kEffectStylesSource);
  if (!source) return std::unexpected(source.error());
  const auto record = std::ranges::find(start.entries, source->path,
                                        &Content::DataStore::Entry::path);
  if (record == start.entries.end() || record->form != "raw" ||
      source->bytes.size() != record->size) {
    return std::unexpected(
        "BATTLE.PRG: expected a registered raw battle module");
  }
  Content::ConversionOutput output;
  output.id = Content::kEffectStylesId;
  output.source = source->path;
  output.source_sha256 = HashOf(*source);
  output.converter = kConverter.name;
  output.files = {Content::kEffectStylesPath,
                  std::string(Content::kEffectStylesSchemaPath)};
  output.note =
      "Bone trail colors, action register values and particle presets";
  auto write = RecordAuthoringOutput(start.previous, root, batch,
                                     std::move(output), force);
  if (!write) return std::unexpected(write.error());
  auto schema = docs.PrepareSchema(root, Content::kEffectStylesSchemaPath,
                                   docs.style_schema, force);
  if (!schema) return std::unexpected(schema.error());
  const auto path = root / Platform::Utf8Path(Content::kEffectStylesPath);
  if (!force && std::filesystem::exists(path)) {
    auto data = ReadFileBytes(path);
    if (!data) return std::unexpected(data.error());
    auto parsed = Content::ParseEffectStyles(*data, Content::kEffectStylesPath);
    if (!parsed) return std::unexpected(parsed.error());
    return *write;
  }
  auto styles = ConvertStyles(source->bytes);
  if (!styles) return std::unexpected(styles.error());
  docs.styles = *std::move(styles);
  docs.Add(Content::kEffectStylesPath, docs.styles);
  return true;
}

Content::ConversionOutput TemplateOutput(const Inputs& inputs) {
  Content::ConversionOutput output;
  output.id = Content::kEffectTemplatesId;
  output.converter = kConverter.name;
  output.files = {std::string(Content::kEffectTemplatesPath),
                  std::string(Content::kEffectTemplatesSchemaPath)};
  output.note =
      "Effect renderer palettes, profiles and meshes only; excludes plugin "
      "code";
  for (const auto& [path, file] : inputs) {
    if (output.source.empty()) {
      output.source = path;
      output.source_sha256 = HashOf(file);
    } else {
      output.dependencies.push_back({path, HashOf(file)});
    }
  }
  return output;
}
}  // namespace

Result<TableConversionReport> ConvertEffectTemplates(
    const std::filesystem::path& root, bool force) {
  if (!force) {
    if (auto upgrade = UpgradeSceneEffectIds(root); !upgrade) {
      return std::unexpected(upgrade.error());
    }
  }
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto inputs = ReadInputs(root, *start);
  if (!inputs) return std::unexpected(inputs.error());
  auto batch =
      StartBatch(start->previous, kConverter.name, kConverter.version, force);
  Documents docs;
  auto write = RecordAuthoringOutput(start->previous, root, batch,
                                     TemplateOutput(*inputs), force);
  if (!write) return std::unexpected(write.error());
  auto schema = docs.PrepareSchema(root, Content::kEffectTemplatesSchemaPath,
                                   docs.template_schema, force);
  if (!schema) return std::unexpected(schema.error());
  if (force || !std::filesystem::exists(
                   root / Platform::Utf8Path(Content::kEffectTemplatesPath))) {
    auto text = Convert(*inputs);
    if (!text) return std::unexpected(text.error());
    docs.templates = *std::move(text);
    docs.Add(Content::kEffectTemplatesPath, docs.templates);
  } else {
    auto valid = ValidateExisting(root);
    if (!valid) return std::unexpected(valid.error());
  }
  auto prepared = PrepareStyles(root, *start, batch, docs, force);
  if (!prepared) return std::unexpected(prepared.error());
  const std::size_t converted = static_cast<std::size_t>(*write) + *prepared;
  if (!converted) return TableConversionReport{.unchanged = 2};
  auto published = PublishPreparedBatches(root, start->previous,
                                          std::span(&batch, 1), docs.files);
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = converted,
                               .unchanged = 2 - converted,
                               .removed = *published};
}
}  // namespace VS::Extract
