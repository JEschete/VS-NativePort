#include "Content/EmbeddedAudio.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Content/AudioSequenceImport.hpp"

namespace VS::Content {
namespace {
bool SoundId(std::string_view id) {
  return IsContentId(id) && id.starts_with("sequence.sfx.") &&
         !id.ends_with('.');
}

ImageFile File(std::string name, std::string_view json) {
  const auto bytes = std::as_bytes(std::span(json));
  return {std::move(name), {bytes.begin(), bytes.end()}};
}
}  // namespace

std::string EmbeddedAudioPath(std::string_view id) {
  return std::format("audio/sfx/{}.seq.json", id);
}
std::string EmbeddedAudioImportPath(std::string_view id) {
  return std::format("audio/import/{}.json", id);
}

std::expected<EmbeddedAudio, std::string> ReadEmbeddedAudio(
    const ImageFileReader& read, std::string_view id) {
  if (!SoundId(id)) {
    return std::unexpected(std::format("invalid sound sequence id '{}'", id));
  }
  const auto path = EmbeddedAudioPath(id);
  const auto bytes = read(path);
  if (!bytes) return std::unexpected("missing sound sequence " + path);
  auto sequence = ParseAudioSequence(*bytes, path);
  if (!sequence) return std::unexpected(sequence.error());
  if (sequence->program.music || sequence->id != id) {
    return std::unexpected(std::format("{}: expected sound bank {}", path, id));
  }
  return EmbeddedAudio{std::string(id), std::make_shared<const AudioSequence>(
                                            std::move(*sequence))};
}

std::expected<std::vector<std::byte>, std::string> RebuildEmbeddedAudio(
    const ImageFileReader& read, const EmbeddedAudio& audio) {
  if (!SoundId(audio.id) || !audio.sequence || audio.sequence->id != audio.id ||
      audio.sequence->program.music) {
    return std::unexpected(audio.id + ": unresolved sound reference");
  }
  auto bytes = read(EmbeddedAudioImportPath(audio.id));
  if (!bytes) return std::unexpected(audio.id + ": missing sound import");
  auto original = ParseSequenceImport(*bytes, audio.id);
  if (!original) return std::unexpected(original.error());
  if (original->source != SequenceSource::kBank &&
      original->source != SequenceSource::kEffect) {
    return std::unexpected(audio.id + ": expected an embedded program source");
  }
  return RebuildAudioSequence(*audio.sequence, *original);
}

std::expected<std::vector<ImageFile>, std::string> EncodeEmbeddedAudio(
    std::span<const std::byte> source, SequenceSource kind,
    std::string_view id) {
  if (!SoundId(id) ||
      (kind != SequenceSource::kBank && kind != SequenceSource::kEffect)) {
    return std::unexpected(
        std::format("{}: invalid embedded sound source", id));
  }
  auto imported = ImportAudioSequence(source, kind, id);
  if (!imported) return std::unexpected(imported.error());
  auto json = FormatAudioSequence(imported->sequence);
  if (!json) return std::unexpected(json.error());
  std::vector<ImageFile> files;
  files.push_back(File(EmbeddedAudioPath(id), *json));
  files.push_back(File(EmbeddedAudioImportPath(id),
                       FormatSequenceImport(imported->original, id)));
  const auto read = FileListReader(files);
  auto bound = ReadEmbeddedAudio(read, id);
  if (!bound) return std::unexpected(bound.error());
  if (*bound->sequence != imported->sequence) {
    return std::unexpected(std::string(id) + ": sound changed on reload");
  }
  auto rebuilt = RebuildEmbeddedAudio(read, *bound);
  if (!rebuilt) return std::unexpected(rebuilt.error());
  if (!std::ranges::equal(*rebuilt, source)) {
    return std::unexpected(std::string(id) + ": sound reconstruction differs");
  }
  return files;
}
}  // namespace VS::Content
