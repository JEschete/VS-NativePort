#include "CombatLab/CharacterInspector.hpp"

#include <lodepng.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "CombatLab/Canvas.hpp"
#include "Content/DataStore.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeImage.hpp"
#include "Diagnostics/AnimationPreview.hpp"
#include "Platform/Paths.hpp"
#include "nlohmann/json.hpp"

namespace VS::combat_lab {
namespace {
using Json = nlohmann::json;
using Bytes = std::vector<unsigned char>;
constexpr int kLeft = 16;
constexpr int kRight = 352;
constexpr int kHeadingTop = 24;
constexpr int kControlsTop = 44;
constexpr int kTop = 76;
constexpr int kSceneWidth = 320;
constexpr int kSceneHeight = 240;
constexpr int kAtlasWidth = 256;
constexpr int kAtlasHeight = 200;
constexpr int kDetailsTop = 334;
constexpr int kPaletteTop = 292;
constexpr int kLine = 16;
constexpr std::size_t kColorChannels = 4;
constexpr std::array<std::string_view, 2> kPaletteNames{"normal", "pulsed"};
std::string_view SequenceKindName(Content::ActorSequenceKind kind) {
  using Kind = Content::ActorSequenceKind;
  switch (kind) {
    case Kind::kEmbedded:
      return "embedded";
    case Kind::kCommon:
      return "common";
    case Kind::kBattle:
      return "battle";
    case Kind::kSpecial:
      return "special";
  }
  return "unknown";
}

std::expected<Bytes, std::string> PreviewRgba(const Content::NativeImage& image,
                                              std::size_t palette) {
  if (const auto valid = Content::ValidateImage(image); !valid) {
    return std::unexpected(valid.error());
  }
  if (palette >= image.palettes.size()) {
    return std::unexpected("preview palette is outside the image");
  }
  Bytes rgba;
  rgba.reserve(image.indices.size() * kColorChannels);
  for (const auto index : image.indices) {
    const auto color = Content::ColorOfWord(image.palettes[palette][index]);
    rgba.insert(rgba.end(), {color.red, color.green, color.blue, color.alpha});
  }
  return rgba;
}

std::expected<Bytes, std::string> PreviewPng(const Content::NativeImage& image,
                                             std::size_t palette) {
  const auto rgba = PreviewRgba(image, palette);
  if (!rgba) return std::unexpected(rgba.error());
  Bytes png;
  const auto error = lodepng::encode(png, *rgba, image.width, image.height);
  if (error != 0) return std::unexpected(lodepng_error_text(error));
  return png;
}

std::expected<void, std::string> WriteBytes(
    const std::filesystem::path& path, std::span<const unsigned char> bytes) {
  std::ofstream output(path, std::ios::binary);
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  output.close();
  if (!output) {
    return std::unexpected(
        std::format("cannot write {}", Platform::PathText(path)));
  }
  return {};
}

// The archetype and which of its declared parts the actor does not use.
std::string ArchetypeLine(const Game::CharacterInspection& character) {
  if (!character.archetype) return "ARCHETYPE: NONE";
  const auto& archetype = *character.archetype;
  std::string unbound;
  std::size_t bound = 0;
  for (const auto& part : archetype.parts) {
    if (part.bound) {
      ++bound;
    } else {
      unbound +=
          std::format(" {}", Game::CharacterArchetypeRoleName(part.role));
    }
  }
  return std::format("ARCHETYPE: {}  BOUND {}/{}{}", archetype.id, bound,
                     archetype.parts.size(),
                     unbound.empty() ? "" : "  UNBOUND:" + unbound);
}

Json CaptureMetadata(const Game::CharacterInspection& character,
                     std::size_t palette, std::uint64_t tick) {
  Json sequences = Json::array();
  for (const auto& sequence : character.sequences) {
    sequences.push_back(
        {{"kind", SequenceKindName(sequence.kind)},
         {"id", sequence.id.empty() ? Json(nullptr) : Json(sequence.id)},
         {"source",
          sequence.source.empty() ? Json(nullptr) : Json(sequence.source)},
         {"clips", sequence.clips},
         {"playing", sequence.playing}});
  }
  Json banks = Json::array();
  for (const auto& bank : character.shared_banks) {
    Json peers = Json::array();
    for (const auto& peer : bank.peers) {
      peers.push_back(
          {{"actor_slot", peer.actor_slot},
           {"shared_slots", peer.shared_slots},
           {"playing", peer.playing},
           {"clip", peer.clip ? Json(*peer.clip) : Json(nullptr)},
           {"pose_frame",
            peer.pose_frame ? Json(*peer.pose_frame) : Json(nullptr)},
           {"shares_texture_instance", peer.shares_texture_instance
                                           ? Json(*peer.shares_texture_instance)
                                           : Json(nullptr)}});
    }
    banks.push_back(
        {{"slot", bank.slot},
         {"source", bank.source.empty() ? Json(nullptr) : Json(bank.source)},
         {"association_verified", bank.entry.has_value()},
         {"entry", bank.entry ? Json(*bank.entry) : Json(nullptr)},
         {"source_selector",
          bank.source_selector ? Json(*bank.source_selector) : Json(nullptr)},
         {"playing", bank.playing},
         {"peers", std::move(peers)}});
  }
  const auto& image = character.texture.Image();
  Json archetype(nullptr);
  if (character.archetype) {
    Json parts = Json::array();
    for (const auto& part : character.archetype->parts) {
      const auto text = [](const std::string& value) {
        return value.empty() ? Json(nullptr) : Json(value);
      };
      parts.push_back({{"role", Game::CharacterArchetypeRoleName(part.role)},
                       {"declared_id", text(part.declared_id)},
                       {"resource_id", text(part.resource_id)},
                       {"source", text(part.source)},
                       {"bound", part.bound}});
    }
    archetype = {{"enemy_id", character.archetype->enemy_id},
                 {"id", character.archetype->id},
                 {"source", character.archetype->source},
                 {"parts", std::move(parts)}};
  }
  return {{"purpose", "read-only production presentation capture"},
          {"logical_tick", tick},
          {"actor_slot", character.actor_slot},
          {"source_model", character.source_model},
          {"model_source", character.model_source},
          {"texture_source", character.texture_source},
          {"archetype", std::move(archetype)},
          {"bones", character.bones},
          {"animation", character.animation},
          {"pose_frame", character.pose_frame},
          {"clip", character.clip ? Json(*character.clip) : Json(nullptr)},
          {"clip_length", character.clip_length ? Json(*character.clip_length)
                                                : Json(nullptr)},
          {"sequences", std::move(sequences)},
          {"selected_shared_slot", character.selected_shared_slot},
          {"shared_banks", std::move(banks)},
          {"palette", kPaletteNames.at(palette)},
          {"atlas",
           {{"preview", "atlas.png"},
            {"indices", "atlas.indices.u8"},
            {"width", image.width},
            {"height", image.height},
            {"index_depth_bits", Content::BitsPerPixel(image.depth)},
            {"palette_words", image.palettes.at(palette)}}},
          {"preview_policy",
           "RGBA derivatives; STP blending is not baked in. "
           "Palette bindings are verified for used indices only; "
           "unused palette padding is not authorized."},
          {"expressions", Json::array()}};
}

struct ExpressionExport {
  std::string name;
  Bytes png;
  Content::NativeImage image;
};

std::expected<std::vector<ExpressionExport>, std::string> CaptureExpressions(
    const Game::CharacterInspection& character, std::size_t palette,
    Json& metadata) {
  std::vector<ExpressionExport> exports;
  for (std::size_t channel = 0; channel < character.channels.size();
       ++channel) {
    const auto& binding = character.channels[channel];
    if (!binding.source || !binding.sheet ||
        binding.playback.current_frame == 0) {
      continue;
    }
    const std::size_t frame = binding.playback.current_frame - 1;
    auto image = Game::InspectCharacterExpression(
        character, {.channel = channel, .frame = frame}, palette);
    if (!image) {
      return std::unexpected(
          std::format("channel {}: {}", channel, image.error()));
    }
    auto png = PreviewPng(*image, 0);
    if (!png) return std::unexpected(png.error());
    const auto name = std::format("channel-{}-frame-{}", channel, frame);
    metadata["expressions"].push_back(
        {{"channel", channel},
         {"frame", frame},
         {"timeline", binding.playback.timeline},
         {"timeline_key", binding.playback.key_index},
         {"timeline_ticks", binding.playback.ticks},
         {"source_image", binding.source->image->id},
         {"source_origin_y", binding.source->origin_y},
         {"overlay", binding.sheet->overlay},
         {"preview", name + ".png"},
         {"indices", name + ".indices.u8"},
         {"width", image->width},
         {"height", image->height},
         {"palette_words", image->palettes.front()}});
    exports.push_back({name, *std::move(png), *std::move(image)});
  }
  return exports;
}

void DrawAtlas(Canvas& canvas, const Content::NativeImage& image,
               std::size_t palette) {
  const auto rgba = PreviewRgba(image, palette);
  if (!rgba) {
    canvas.Text(kRight, kTop, rgba.error());
    return;
  }
  std::vector<std::uint32_t> pixels;
  pixels.reserve(image.indices.size());
  for (std::size_t offset = 0; offset < rgba->size();
       offset += kColorChannels) {
    const auto color =
        std::uint32_t{(*rgba)[offset]} |
        (std::uint32_t{(*rgba)[offset + 1]} << Content::kEditorChannelBits) |
        (std::uint32_t{(*rgba)[offset + 2]}
         << (2 * Content::kEditorChannelBits)) |
        (std::uint32_t{Content::kOpaqueAlpha}
         << (3 * Content::kEditorChannelBits));
    pixels.push_back(color);
  }
  const auto width = static_cast<int>(image.width);
  const auto height = static_cast<int>(image.height);
  const double scale =
      std::min(double{kAtlasWidth} / width, double{kAtlasHeight} / height);
  canvas.Image(pixels, width, height,
               {.x = kRight,
                .y = kTop,
                .width = std::max(1, static_cast<int>(width * scale)),
                .height = std::max(1, static_cast<int>(height * scale))});
}
}  // namespace

void DrawCharacterInspector(Canvas& canvas, int actor, std::size_t palette,
                            std::uint64_t tick,
                            std::span<const std::uint32_t> scene,
                            int scene_width, int scene_height,
                            std::string_view message) {
  canvas.Clear();
  canvas.Text(
      kLeft, kHeadingTop,
      std::format("CHARACTER INSPECTION - ACTOR {} - TICK {}", actor, tick));
  canvas.Text(kLeft, kControlsTop,
              "F9 CLOSE  PGUP/PGDN ACTOR  SHIFT-F12 PALETTE  F12 EXPORT");
  if (!scene.empty()) {
    canvas.Image(
        scene, scene_width, scene_height,
        {.x = kLeft, .y = kTop, .width = kSceneWidth, .height = kSceneHeight});
  }
  const auto character = Game::InspectLiveCharacter(actor);
  if (!character) {
    canvas.Text(kLeft, kDetailsTop, character.error());
    return;
  }
  const auto bank = std::ranges::find(character->shared_banks,
                                      character->selected_shared_slot,
                                      &Game::CharacterBankInspection::slot);
  const auto bank_source = bank == character->shared_banks.end() ? "NONE"
                           : bank->source.empty()                ? "UNRESOLVED"
                                                                 : bank->source;
  if (const auto bound = character->texture.ValidatePalette(palette); bound) {
    DrawAtlas(canvas, character->texture.Image(), palette);
  } else {
    canvas.Text(kRight, kTop, bound.error());
  }
  canvas.Text(kRight, kPaletteTop,
              std::format("PALETTE: {}", kPaletteNames.at(palette)));
  std::size_t peers = 0;
  std::size_t shared_textures = 0;
  std::size_t unknown_textures = 0;
  if (bank != character->shared_banks.end()) {
    peers = bank->peers.size();
    for (const auto& peer : bank->peers) {
      if (!peer.shares_texture_instance) {
        ++unknown_textures;
      } else if (*peer.shares_texture_instance) {
        ++shared_textures;
      }
    }
  }
  const auto own = std::ranges::find_if(
      character->sequences, &Game::CharacterSequenceInspection::playing);
  const auto own_bank =
      own == character->sequences.end()
          ? std::string("NONE")
          : std::format("{} {}", SequenceKindName(own->kind),
                        own->id.empty() ? "UNRESOLVED" : own->id);
  const auto lines = std::to_array<std::string>(
      {std::format("MODEL: {}  TEXTURE: {}", character->model_source,
                   character->texture_source),
       ArchetypeLine(*character),
       std::format("BONES {}  ANIMATION {}  CLIP {}  POSE FRAME {} / {}",
                   character->bones, character->animation,
                   character->clip ? std::to_string(*character->clip) : "NONE",
                   character->pose_frame,
                   character->clip_length
                       ? std::to_string(*character->clip_length)
                       : "-"),
       std::format("OWN SEQ: {}", own_bank),
       std::format("SHARED SLOT {}: {}", character->selected_shared_slot,
                   bank_source),
       std::format("SAME ENTRY PEERS {}  SHARED TEXTURE {}  UNKNOWN {}", peers,
                   shared_textures, unknown_textures),
       std::format("CHANNEL FRAMES {} / {}  F6 PAUSE  F7 STEP",
                   character->channels[0].playback.current_frame,
                   character->channels[1].playback.current_frame),
       std::string(message)});
  for (std::size_t line = 0; line < lines.size(); ++line) {
    canvas.Text(kLeft, kDetailsTop + static_cast<int>(line) * kLine,
                lines[line]);
  }
}

std::expected<void, std::string> ExportCharacterInspection(
    const Game::CharacterInspection& character, std::size_t palette,
    std::uint64_t tick, const std::filesystem::path& directory) {
  if (palette >= kPaletteNames.size()) {
    return std::unexpected("unknown actor palette");
  }
  if (const auto bound = character.texture.ValidatePalette(palette); !bound) {
    return std::unexpected(bound.error());
  }
  auto png = PreviewPng(character.texture.Image(), palette);
  if (!png) return std::unexpected(png.error());
  auto metadata = CaptureMetadata(character, palette, tick);
  auto expressions = CaptureExpressions(character, palette, metadata);
  if (!expressions) return std::unexpected(expressions.error());
  std::error_code error;
  if (!directory.parent_path().empty()) {
    std::filesystem::create_directories(directory.parent_path(), error);
  }
  if (error || !std::filesystem::create_directory(directory, error)) {
    return std::unexpected(
        std::format("export directory {}: {}", Platform::PathText(directory),
                    error ? error.message() : "already exists"));
  }
  if (const auto saved = WriteBytes(directory / "atlas.png", *png); !saved) {
    return saved;
  }
  if (const auto saved = WriteBytes(directory / "atlas.indices.u8",
                                    character.texture.Image().indices);
      !saved) {
    return saved;
  }
  for (const auto& expression : *expressions) {
    if (const auto saved =
            WriteBytes(directory / (expression.name + ".png"), expression.png);
        !saved) {
      return saved;
    }
    if (const auto saved =
            WriteBytes(directory / (expression.name + ".indices.u8"),
                       expression.image.indices);
        !saved) {
      return saved;
    }
  }
  const auto text = metadata.dump(2) + "\n";
  return WriteBytes(
      directory / "capture.json",
      {reinterpret_cast<const unsigned char*>(text.data()), text.size()});
}

namespace {

std::expected<std::vector<std::uint8_t>, std::string> ReadFileBytes(
    const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return std::unexpected(
        std::format("cannot read {}", Platform::PathText(path)));
  }
  return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
}

std::expected<std::vector<std::uint8_t>, std::string> PreviewBytes(
    const Game::AnimationPreview& preview) {
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr) return std::unexpected("no data store is open");
  return Game::WriteAnimationPreviewGlb(*store, preview);
}

std::expected<Game::AnimationPreview, std::string> SamplePreview(
    std::string_view model, std::string_view animation) {
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr) return std::unexpected("no data store is open");
  return Game::SampleAnimationPreview(
      *store,
      {.model = std::string(model), .animation = std::string(animation)});
}

}  // namespace

std::expected<std::string, std::string> ExportAnimationPreview(
    std::string_view model, std::string_view animation,
    const std::filesystem::path& glb) {
  const auto preview = SamplePreview(model, animation);
  if (!preview) return std::unexpected(preview.error());
  const auto bytes = PreviewBytes(*preview);
  if (!bytes) return std::unexpected(bytes.error());
  const auto joints = Game::AnimationPreviewJoints(*bytes);
  if (!joints) return std::unexpected(joints.error());
  auto fidelity = Game::AnimationPreviewFidelity(*preview, *bytes);
  if (!fidelity) return std::unexpected(fidelity.error());
  Content::JsonDocument unplayable = Content::JsonDocument::array();
  for (const auto& clip : preview->unplayable) {
    Content::JsonDocument item = Content::JsonDocument::object();
    item["clip"] = clip.clip;
    item["reason"] = clip.reason;
    unplayable.push_back(std::move(item));
  }
  (*fidelity)["clips"] = preview->clips.size();
  (*fidelity)["unplayable"] = std::move(unplayable);
  std::error_code error;
  if (!glb.parent_path().empty()) {
    std::filesystem::create_directories(glb.parent_path(), error);
  }
  if (const auto saved = WriteBytes(glb, *bytes); !saved) {
    return std::unexpected(saved.error());
  }
  const auto text = joints->dump() + "\n";
  auto sidecar = glb;
  sidecar += ".joints.json";
  if (const auto saved = WriteBytes(
          sidecar,
          {reinterpret_cast<const unsigned char*>(text.data()), text.size()});
      !saved) {
    return std::unexpected(saved.error());
  }
  return fidelity->dump(2);
}

std::expected<std::pair<std::string, bool>, std::string>
CheckAnimationPreviewFile(std::string_view model, std::string_view animation,
                          const std::filesystem::path& glb) {
  const auto candidate = ReadFileBytes(glb);
  if (!candidate) return std::unexpected(candidate.error());
  const auto preview = SamplePreview(model, animation);
  if (!preview) return std::unexpected(preview.error());
  const auto reference = PreviewBytes(*preview);
  if (!reference) return std::unexpected(reference.error());
  const auto check = Game::CheckAnimationPreview(*reference, *candidate);
  if (!check) return std::unexpected(check.error());
  return std::pair{check->report.dump(2), check->passed};
}

}  // namespace VS::combat_lab
