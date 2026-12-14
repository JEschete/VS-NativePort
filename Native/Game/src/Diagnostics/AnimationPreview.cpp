#include "Diagnostics/AnimationPreview.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ModelRendering.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Game {
namespace {

namespace math = Core::Math;
using Json = Content::JsonDocument;
using Bytes = std::vector<std::uint8_t>;

static_assert(std::endian::native == std::endian::little);

constexpr std::size_t kAxes = 3;
constexpr std::size_t kQuaternionParts = kPreviewQuaternionParts;
constexpr std::size_t kW = 3;  // a quaternion's scalar part
constexpr std::size_t kMatrixOrder = 4;
constexpr std::size_t kTranslationColumn = 3;
constexpr std::size_t kInfluencesPerSet = 4;
constexpr std::string_view kArchetypePrefix = "archetype.";
using Vector3 = std::array<double, kAxes>;
using Quaternion = PreviewQuaternion;
// Column-major, as glTF stores it.
using Matrix4 = std::array<double, Content::kShpMatrixElements>;

// BuildActorModelPose's units: 4096 angle units per turn, Q12 matrices and
// Q6 bone scales (64 is 1.0).
constexpr std::int32_t kAnglesPerTurn = 4096;
constexpr std::int32_t kRotationMask = kAnglesPerTurn - 1;
constexpr int kFixedFractionBits = 12;
constexpr int kPoseScaleFractionBits = 6;
constexpr std::int32_t kPoseScaleOne = 1 << kPoseScaleFractionBits;
constexpr std::uint8_t kFirstCameraFacingTag = 7;
constexpr std::uint8_t kLastCameraFacingTag = 9;

constexpr std::uint32_t kGlbMagic = 0x46546C67;  // "glTF"
constexpr std::uint32_t kGlbVersion = 2;
constexpr std::uint32_t kGlbJsonChunk = 0x4E4F534A;  // "JSON"
constexpr std::uint32_t kGlbBinChunk = 0x004E4942;   // "BIN\0"
constexpr std::size_t kGlbWord = sizeof(std::uint32_t);
constexpr std::size_t kGlbHeaderBytes = 12;
constexpr std::size_t kGlbChunkHeaderBytes = 8;
constexpr std::uint8_t kJsonPadding = 0x20;
constexpr std::uint32_t kGltfByte = 5120;
constexpr std::uint32_t kGltfShort = 5122;
constexpr std::string_view kPngMimeType = "image/png";
constexpr std::string_view kGenerator = "VS animation preview";
constexpr std::string_view kJointsSchema = "vs.animation-preview-joints";
constexpr std::string_view kTravel = "in place";

// Times this close are the same frame: far below 1/30 s, far above float
// rounding of the frame times.
constexpr double kTimeEpsilon = 1e-4;
constexpr double kSlerpLinear = 0.9995;
// Rest positions match to 1/100 unit; SHP positions are whole units.
constexpr double kVertexKeyResolution = 100.0;
constexpr double kJointsResolution = 1e6;

constexpr std::size_t At(std::size_t column, std::size_t row) {
  return column * kMatrixOrder + row;
}

// --- Bytes and GLB containers.

void Align(Bytes& bytes, std::uint8_t fill) {
  while (bytes.size() % kGlbWord != 0) bytes.push_back(fill);
}

void Append(Bytes& bytes, std::span<const std::byte> values) {
  for (const std::byte value : values) {
    bytes.push_back(std::to_integer<std::uint8_t>(value));
  }
}

void AppendWord(Bytes& bytes, std::uint32_t value) {
  Append(bytes, std::as_bytes(std::span(&value, 1)));
}

template <typename Value>
Value ReadValue(std::span<const std::uint8_t> bytes, std::size_t offset) {
  Value value{};
  std::memcpy(&value, bytes.subspan(offset, sizeof value).data(), sizeof value);
  return value;
}

Bytes Glb(const Json& json, Bytes bin) {
  const std::string text = json.dump();
  Bytes chunk;
  Append(chunk, std::as_bytes(std::span(text)));
  Align(chunk, kJsonPadding);
  Align(bin, 0);
  Bytes glb;
  AppendWord(glb, kGlbMagic);
  AppendWord(glb, kGlbVersion);
  AppendWord(glb, static_cast<std::uint32_t>(kGlbHeaderBytes +
                                             kGlbChunkHeaderBytes * 2 +
                                             chunk.size() + bin.size()));
  AppendWord(glb, static_cast<std::uint32_t>(chunk.size()));
  AppendWord(glb, kGlbJsonChunk);
  glb.insert(glb.end(), chunk.begin(), chunk.end());
  AppendWord(glb, static_cast<std::uint32_t>(bin.size()));
  AppendWord(glb, kGlbBinChunk);
  glb.insert(glb.end(), bin.begin(), bin.end());
  return glb;
}

struct GlbParts {
  Json json;
  Bytes bin;
};

std::expected<GlbParts, std::string> ParseGlb(
    std::span<const std::uint8_t> glb) {
  if (glb.size() < kGlbHeaderBytes ||
      ReadValue<std::uint32_t>(glb, 0) != kGlbMagic ||
      ReadValue<std::uint32_t>(glb, kGlbWord) != kGlbVersion) {
    return std::unexpected("not a glTF 2.0 binary (.glb) file");
  }
  const auto length = ReadValue<std::uint32_t>(glb, kGlbWord * 2);
  if (length > glb.size()) {
    return std::unexpected("the file is shorter than its header says");
  }
  std::optional<GlbParts> parts;
  Bytes bin;
  std::size_t offset = kGlbHeaderBytes;
  while (offset + kGlbChunkHeaderBytes <= length) {
    const auto size = ReadValue<std::uint32_t>(glb, offset);
    const auto type = ReadValue<std::uint32_t>(glb, offset + kGlbWord);
    offset += kGlbChunkHeaderBytes;
    if (size > length - offset) return std::unexpected("a chunk overruns");
    const auto chunk = glb.subspan(offset, size);
    if (type == kGlbJsonChunk && !parts) {
      auto json = Content::ParseJsonText(std::as_bytes(chunk), "JSON chunk");
      if (!json) return std::unexpected(json.error());
      parts = GlbParts{.json = std::move(*json), .bin = {}};
    } else if (type == kGlbBinChunk && bin.empty()) {
      bin.assign(chunk.begin(), chunk.end());
    }
    offset += size;
  }
  if (!parts) return std::unexpected("the file has no JSON chunk");
  parts->bin = std::move(bin);
  return std::move(*parts);
}

// --- Production sampling.

struct BoundBank {
  std::shared_ptr<const Content::SeqBank> bank;
  std::optional<std::size_t> entry;
};

std::expected<BoundBank, std::string> OwnBank(const Content::DataStore& store,
                                              std::string_view id) {
  auto document = Content::LoadCharacterAnimationDefinition(store, id);
  if (!document) return std::unexpected(document.error());
  const std::shared_ptr<const Content::ShpSequenceBankDocument>& loaded =
      *document;
  return BoundBank{.bank = std::shared_ptr<const Content::SeqBank>(
                       loaded, &loaded->animation.file.bank),
                   .entry = std::nullopt};
}

// The entry production binds for the model: the set's actor model binding
// names the model's legacy identity, which BindSharedActorSequence matches.
std::expected<BoundBank, std::string> SharedBank(
    const Content::DataStore& store,
    const std::shared_ptr<const Content::ShpModelDocument>& model,
    std::string_view id) {
  auto set = Content::LoadAnimationSetDefinition(store, id);
  if (!set) return std::unexpected(set.error());
  const std::shared_ptr<const Content::AnimationSetDocument>& document = *set;
  std::optional<std::uint16_t> legacy;
  for (const Content::AnimationSetEntry& entry : document->entries) {
    for (const Content::AnimationSetActorModel& actor_model :
         entry.actor_models) {
      if (actor_model.model_id == model->id) {
        legacy = actor_model.legacy_model_id;
      }
    }
  }
  if (!legacy) {
    return std::unexpected(
        std::format("{} has no entry for {}", id, model->id));
  }
  Content::ActorAssetRecord actor;
  actor.native_model = model;
  actor.bone_count = static_cast<std::uint8_t>(model->shp.bones.size());
  actor.model_id = *legacy;
  const Content::SharedSequenceBank bank{.native_definition = document,
                                         .native_textures = nullptr};
  if (!Content::BindSharedActorSequence(bank, 0, actor) ||
      actor.native_shared_sequences[0] == nullptr) {
    return std::unexpected(std::format("{} does not bind {}", id, model->id));
  }
  BoundBank bound{.bank = actor.native_shared_sequences[0],
                  .entry = std::nullopt};
  for (std::size_t entry = 0; entry < document->entries.size(); ++entry) {
    if (&document->entries[entry].animation.bank == bound.bank.get()) {
      bound.entry = entry;
    }
  }
  return bound;
}

// An archetype's battle bank, or its common bank when it has no battle bank
// (#200), played on the archetype's own body.
std::expected<BoundBank, std::string> ArchetypeBank(
    const Content::DataStore& store,
    const std::shared_ptr<const Content::ShpModelDocument>& model,
    std::string_view id) {
  auto archetype = Content::LoadActorArchetypeDefinition(store, id);
  if (!archetype) return std::unexpected(archetype.error());
  const Content::ActorArchetypeDefinition& definition = **archetype;
  if (!definition.body || definition.body->id != model->id) {
    return std::unexpected(std::format("{}'s body is not {}", id, model->id));
  }
  const std::shared_ptr<const Content::SeqFile>& file =
      definition.battle_animation ? definition.battle_animation
                                  : definition.common_animation;
  if (!file) return std::unexpected(std::format("{} has no animation", id));
  return BoundBank{
      .bank = std::shared_ptr<const Content::SeqBank>(file, &file->bank),
      .entry = std::nullopt};
}

std::expected<std::vector<Actors::PoseKeys>, std::string> SampleClip(
    const Content::SeqBank& bank, std::size_t clip, std::size_t bones) {
  Actors::SkeletalPose pose;
  auto cursors = Actors::StartNativePoseTracks(bank, clip, bones, pose);
  if (!cursors) return std::unexpected(cursors.error());
  std::vector<Actors::PoseKeys> frames{pose.keys};
  for (int frame = 1; frame < bank.clips[clip].length; ++frame) {
    if (Actors::ApplyNativePoseTracks(
            bank, clip, bones, {.first = frame, .last = frame}, pose, *cursors)
            .overrun) {
      return std::unexpected(std::format("frame {} reads past a track", frame));
    }
    frames.push_back(pose.keys);
  }
  return frames;
}

std::vector<std::size_t> AnimationsOf(const Content::SeqBank& bank,
                                      std::size_t clip) {
  std::vector<std::size_t> animations;
  for (std::size_t animation = 0; animation < bank.map.size(); ++animation) {
    const auto mapped = Content::ResolveSeqMapping(bank, animation);
    if (mapped && mapped->has_value() && **mapped == clip) {
      animations.push_back(animation);
    }
  }
  return animations;
}

std::vector<std::size_t> LiveOnlyBones(
    std::span<const Content::ShpBone> bones) {
  std::vector<std::size_t> live;
  for (std::size_t bone = 1; bone < bones.size(); ++bone) {
    const std::uint8_t tag = bones[bone].auxiliary_tag;
    if (bones[bone].pose_lock_slot != 0 ||
        (tag >= kFirstCameraFacingTag && tag <= kLastCameraFacingTag)) {
      live.push_back(bone);
    }
  }
  return live;
}

bool ValidParents(std::span<const Content::ShpBone> bones) {
  for (std::size_t bone = 1; bone < bones.size(); ++bone) {
    if (bones[bone].parent >= bone) return false;
  }
  return true;
}

// The angles BuildActorModelPose builds a bone's rotation from: the key
// halved, and masked to one turn for every bone after the root.
math::Angles3 BoneAngles(const Actors::PoseKeys& keys, std::size_t bone) {
  const Actors::PoseVector& key = keys.rotations[bone];
  if (bone == 0) return {key.x >> 1, key.y >> 1, key.z >> 1};
  const auto masked = [](std::int16_t value) {
    return static_cast<std::int16_t>(value >> 1) & kRotationMask;
  };
  return {masked(key.x), masked(key.y), masked(key.z)};
}

math::Vec3 RootOffset(const Actors::PoseKeys& keys) {
  const Actors::PoseVector& key = keys.rotations[Actors::kRootPoseKey];
  constexpr std::int32_t kUnit = Actors::kUnitActorScale;
  return Actors::ActorRootOffset({key.x, key.y, key.z}, {kUnit, kUnit, kUnit},
                                 kUnit);
}

using Cumulative = std::array<std::int32_t, kAxes>;

// Each bone's scale times its parents', as BuildActorModelPose accumulates it.
std::vector<Cumulative> CumulativeScales(
    std::span<const Content::ShpBone> bones, const Actors::PoseKeys& keys) {
  std::vector<Cumulative> cumulative(bones.size());
  for (std::size_t bone = 0; bone < bones.size(); ++bone) {
    const Actors::PoseVector& key = keys.scales[bone];
    const Cumulative local{key.x, key.y, key.z};
    for (std::size_t axis = 0; axis < kAxes; ++axis) {
      cumulative[bone][axis] =
          bone == 0 ? local[axis]
                    : static_cast<std::int32_t>(
                          (static_cast<std::int64_t>(
                               cumulative[bones[bone].parent][axis]) *
                           local[axis]) >>
                          kPoseScaleFractionBits);
    }
  }
  return cumulative;
}

// Whether a bone's parent scales its axes unequally, which a glTF node
// hierarchy cannot hold (it would shear the child's rotation).
bool Sheared(std::span<const Content::ShpBone> bones,
             const Actors::PoseKeys& keys) {
  const std::vector<Cumulative> cumulative = CumulativeScales(bones, keys);
  for (std::size_t bone = 1; bone < bones.size(); ++bone) {
    const Cumulative& parent = cumulative[bones[bone].parent];
    if (parent[0] != parent[1] || parent[1] != parent[2]) return true;
  }
  return false;
}

math::Vec3 BonePosition(const math::Transform3& parent,
                        std::int32_t parent_length) {
  const std::int16_t local =
      math::WrapSigned16(0U - static_cast<std::uint32_t>(parent_length));
  const std::array<std::int32_t, kAxes> origin{
      parent.translation.x, parent.translation.y, parent.translation.z};
  std::array<std::int32_t, kAxes> position{};
  for (std::size_t row = 0; row < kAxes; ++row) {
    position[row] = static_cast<std::int32_t>(
        ((static_cast<std::int64_t>(parent.rotation.m[row][0]) * local) >>
         kFixedFractionBits) +
        origin[row]);
  }
  return {position[0], position[1], position[2]};
}

Quaternion Multiply(const Quaternion& left, const Quaternion& right) {
  return {left[kW] * right[0] + left[0] * right[kW] + left[1] * right[2] -
              left[2] * right[1],
          left[kW] * right[1] - left[0] * right[2] + left[1] * right[kW] +
              left[2] * right[0],
          left[kW] * right[2] + left[0] * right[1] - left[1] * right[0] +
              left[2] * right[kW],
          left[kW] * right[kW] - left[0] * right[0] - left[1] * right[1] -
              left[2] * right[2]};
}

Quaternion AxisTurn(std::size_t axis, std::int32_t angle) {
  const double half = std::numbers::pi * angle / kAnglesPerTurn;
  Quaternion turn{0, 0, 0, std::cos(half)};
  turn[axis] = std::sin(half);
  return turn;
}

double Dot(const Quaternion& left, const Quaternion& right) {
  double dot = 0;
  for (std::size_t part = 0; part < kQuaternionParts; ++part) {
    dot += left[part] * right[part];
  }
  return dot;
}

Quaternion Normalized(Quaternion value) {
  const double length = std::sqrt(Dot(value, value));
  if (length > 0) {
    for (double& part : value) part /= length;
  }
  return value;
}

// --- Preview writing.

std::string ClipName(std::size_t clip) {
  return std::format("clip{:02}", clip);
}

struct PreviewModelFiles {
  Content::ModelGltfFile gltf;
  std::filesystem::path directory;
};

std::expected<PreviewModelFiles, std::string> ReadPreviewModel(
    const Content::DataStore& store, std::string_view model) {
  const Content::ConversionManifest* const manifest = store.Conversions();
  const Content::ConversionOutput* const output =
      manifest != nullptr ? manifest->Find(model) : nullptr;
  const Content::ConversionOutput* const files =
      output != nullptr ? manifest->FilesOf(*output) : nullptr;
  if (files == nullptr) {
    return std::unexpected(std::format("{} is not a converted output", model));
  }
  const auto gltf = std::ranges::find_if(files->files, [](const auto& file) {
    return file.ends_with(Content::kGltfSuffix);
  });
  if (gltf == files->files.end()) {
    return std::unexpected(std::format("{} has no glTF file", model));
  }
  const std::filesystem::path path = store.Root() / *gltf;
  PreviewModelFiles result{.gltf = {}, .directory = path.parent_path()};
  auto read = Content::ReadModelGltf(
      path.stem().string(), Content::DirectoryFileReader(result.directory));
  if (!read) return std::unexpected(read.error());
  result.gltf = std::move(*read);
  return result;
}

std::size_t AppendView(Json& json, Bytes& bin,
                       std::span<const std::byte> bytes) {
  Align(bin, 0);
  Json view = Json::object();
  view["buffer"] = 0;
  view["byteOffset"] = bin.size();
  view["byteLength"] = bytes.size();
  Append(bin, bytes);
  json["bufferViews"].push_back(std::move(view));
  return json["bufferViews"].size() - 1;
}

// The model's payload stays in its own .gltf; the preview keeps only what
// draws the mesh.
void StripPayload(Json& json) {
  Json& asset = json.at("asset");
  asset.erase("extras");
  asset["generator"] = std::string(kGenerator);
  for (Json& mesh : json.at("meshes")) {
    for (Json& primitive : mesh.at("primitives")) primitive.erase("extras");
  }
}

// Copies only the views accessors read: a payload view, such as the sound
// bytes, stays in the model's .bin.
std::expected<void, std::string> CopyDrawnViews(
    Json& json, std::span<const std::byte> buffer, Bytes& bin) {
  const Json views = std::exchange(json["bufferViews"], Json::array());
  std::vector<std::optional<std::size_t>> kept(views.size());
  for (Json& accessor : json.at("accessors")) {
    if (!accessor.contains("bufferView")) continue;
    const auto index = accessor.at("bufferView").get<std::size_t>();
    if (index >= views.size()) {
      return std::unexpected("an accessor names a missing buffer view");
    }
    if (!kept[index]) {
      const Json& view = views.at(index);
      const auto offset = view.value("byteOffset", std::size_t{0});
      const auto length = view.at("byteLength").get<std::size_t>();
      if (offset > buffer.size() || length > buffer.size() - offset) {
        return std::unexpected(
            std::format("buffer view {} overruns the buffer", index));
      }
      kept[index] = AppendView(json, bin, buffer.subspan(offset, length));
      for (const std::string_view key : {"byteStride", "target"}) {
        if (view.contains(key)) json["bufferViews"].back()[key] = view.at(key);
      }
    }
    accessor["bufferView"] = *kept[index];
  }
  return {};
}

std::expected<void, std::string> EmbedImages(
    Json& json, const Content::ImageFileReader& read, Bytes& bin) {
  if (!json.contains("images")) return {};
  for (Json& image : json.at("images")) {
    const std::string uri = image.value("uri", std::string{});
    if (uri.empty() || uri.starts_with('.') ||
        uri.find_first_of("/\\:") != std::string::npos) {
      return std::unexpected(
          std::format("image \"{}\" is not a file beside the model", uri));
    }
    const Content::ImageFileBytes bytes = read(uri);
    if (!bytes) return std::unexpected(std::format("{} is missing", uri));
    const std::size_t view = AppendView(json, bin, *bytes);
    image.erase("uri");
    image["bufferView"] = view;
    image["mimeType"] = std::string(kPngMimeType);
  }
  return {};
}

// The floats of one animation's buffer view and the accessors into it.
struct AnimationView {
  Json* json = nullptr;
  std::size_t view = 0;
  std::size_t count = 0;
  std::vector<float> data;

  std::size_t Add(std::span<const float> values, std::string_view type) {
    Json accessor = Json::object();
    accessor["bufferView"] = view;
    accessor["byteOffset"] = data.size() * sizeof(float);
    accessor["componentType"] = Content::kGltfFloat;
    accessor["count"] = count;
    accessor["type"] = std::string(type);
    data.insert(data.end(), values.begin(), values.end());
    (*json)["accessors"].push_back(std::move(accessor));
    return (*json)["accessors"].size() - 1;
  }
};

std::vector<float> RotationTrack(std::span<const Actors::PoseKeys> frames,
                                 std::size_t bone) {
  std::vector<float> values;
  Quaternion previous{0, 0, 0, 1};
  for (const Actors::PoseKeys& keys : frames) {
    Quaternion rotation = PreviewRotation(BoneAngles(keys, bone));
    if (Dot(rotation, previous) < 0) {
      for (double& part : rotation) part = -part;
    }
    previous = rotation;
    for (const double part : rotation) {
      values.push_back(static_cast<float>(part));
    }
  }
  return values;
}

std::vector<float> ScaleTrack(std::span<const Actors::PoseKeys> frames,
                              std::size_t bone) {
  std::vector<float> values;
  for (const Actors::PoseKeys& keys : frames) {
    const Actors::PoseVector& key = keys.scales[bone];
    for (const std::int16_t part : {key.x, key.y, key.z}) {
      values.push_back(static_cast<float>(part) /
                       static_cast<float>(kPoseScaleOne));
    }
  }
  return values;
}

std::vector<float> RootTrack(std::span<const Actors::PoseKeys> frames) {
  std::vector<float> values;
  for (const Actors::PoseKeys& keys : frames) {
    const math::Vec3 offset = RootOffset(keys);
    for (const std::int32_t part : {offset.x, offset.y, offset.z}) {
      values.push_back(static_cast<float>(part));
    }
  }
  return values;
}

void AddClip(Json& json, Bytes& bin, std::span<const Content::ShpBone> bones,
             const AnimationPreviewClip& clip) {
  AnimationView view{.json = &json,
                     .view = json.at("bufferViews").size(),
                     .count = clip.frames.size(),
                     .data = {}};
  std::vector<float> times;
  for (std::size_t frame = 0; frame < clip.frames.size(); ++frame) {
    times.push_back(static_cast<float>(frame) /
                    static_cast<float>(kAnimationPreviewFramesPerSecond));
  }
  const std::size_t input = view.Add(times, "SCALAR");
  json["accessors"][input]["min"] = Json::array({times.front()});
  json["accessors"][input]["max"] = Json::array({times.back()});
  Json samplers = Json::array();
  Json channels = Json::array();
  const auto add = [&](std::size_t bone, std::string_view path,
                       std::span<const float> values, std::string_view type) {
    Json sampler = Json::object();
    sampler["input"] = input;
    sampler["output"] = view.Add(values, type);
    sampler["interpolation"] = "STEP";
    samplers.push_back(std::move(sampler));
    Json target = Json::object();
    target["node"] = Content::kShpFirstBoneNode + bone;
    target["path"] = std::string(path);
    Json channel = Json::object();
    channel["sampler"] = samplers.size() - 1;
    channel["target"] = std::move(target);
    channels.push_back(std::move(channel));
  };
  for (std::size_t bone = 0; bone < bones.size(); ++bone) {
    add(bone, "rotation", RotationTrack(clip.frames, bone), "VEC4");
    add(bone, "scale", ScaleTrack(clip.frames, bone), "VEC3");
  }
  add(0, "translation", RootTrack(clip.frames), "VEC3");
  AppendView(json, bin, std::as_bytes(std::span(view.data)));
  Json extras = Json::object();
  extras["clip"] = clip.clip;
  extras["animations"] = clip.animations;
  extras["frames"] = clip.frames.size();
  Json animation = Json::object();
  animation["name"] = ClipName(clip.clip);
  animation["samplers"] = std::move(samplers);
  animation["channels"] = std::move(channels);
  animation["extras"]["vs"] = std::move(extras);
  json["animations"].push_back(std::move(animation));
}

Json Marker(const AnimationPreview& preview) {
  Json marker = Json::object();
  marker["schema"] = std::string(kAnimationPreviewSchema);
  marker["schema_version"] = kAnimationPreviewSchemaVersion;
  marker["model"] = preview.source.model;
  marker["animation"] = preview.source.animation;
  if (preview.entry) marker["entry"] = *preview.entry;
  marker["frames_per_second"] = kAnimationPreviewFramesPerSecond;
  marker["travel"] = std::string(kTravel);
  if (!preview.live_only_bones.empty()) {
    marker["live_only_bones"] = preview.live_only_bones;
  }
  return marker;
}

// --- glTF evaluation: the reference's and a candidate's skeleton and skin.

struct Trs {
  Vector3 translation{};
  Quaternion rotation{0, 0, 0, 1};
  Vector3 scale{1, 1, 1};
  std::optional<Matrix4> matrix;
};

enum class TargetPath : std::uint8_t { kTranslation, kRotation, kScale };
enum class Interpolation : std::uint8_t { kStep, kLinear };

struct Channel {
  std::size_t node = 0;
  TargetPath path = TargetPath::kTranslation;
  Interpolation interpolation = Interpolation::kLinear;
  std::vector<double> times;
  std::vector<double> values;
};

struct GltfAnimation {
  std::string name;
  std::vector<Channel> channels;
  std::vector<double> times;  // the longest input: one per frame
  Json extras;
};

struct Influence {
  std::size_t joint = 0;  // into GltfModel::joints
  double weight = 0;
};

struct Vertex {
  Vector3 position{};
  std::vector<Influence> influences;
};

struct Joint {
  std::size_t node = 0;
  Matrix4 inverse_bind{};
};

struct GltfModel {
  Json json;
  Bytes bin;
  std::vector<std::string> names;
  std::vector<std::optional<std::size_t>> parents;
  std::vector<std::vector<std::size_t>> children;
  std::vector<std::size_t> order;  // every parent before its children
  std::vector<Trs> rest;
  std::vector<GltfAnimation> animations;
  std::vector<Joint> joints;          // of every skinned mesh node
  std::vector<std::size_t> skeleton;  // each joint node once
  std::vector<Vertex> vertices;
  Json marker;
};

Matrix4 Identity() {
  Matrix4 matrix{};
  for (std::size_t axis = 0; axis < kMatrixOrder; ++axis) {
    matrix[At(axis, axis)] = 1;
  }
  return matrix;
}

std::size_t ComponentsOf(std::string_view type) {
  static constexpr std::array<std::pair<std::string_view, std::size_t>, 7>
      kTypes{{{"SCALAR", 1},
              {"VEC2", 2},
              {"VEC3", 3},
              {"VEC4", 4},
              {"MAT2", 4},
              {"MAT3", 9},
              {"MAT4", 16}}};
  const auto found = std::ranges::find(
      kTypes, type, &std::pair<std::string_view, std::size_t>::first);
  return found == kTypes.end() ? 0 : found->second;
}

std::size_t ComponentBytes(std::uint32_t type) {
  if (type == kGltfByte || type == Content::kGltfUnsignedByte) {
    return sizeof(std::uint8_t);
  }
  if (type == kGltfShort || type == Content::kGltfUnsignedShort) {
    return sizeof(std::uint16_t);
  }
  if (type == Content::kGltfUnsignedInt || type == Content::kGltfFloat) {
    return sizeof(float);
  }
  return 0;
}

template <typename Component>
double ComponentOf(std::span<const std::uint8_t> bytes, std::size_t offset,
                   bool normalized) {
  const auto value = static_cast<double>(ReadValue<Component>(bytes, offset));
  if (!normalized || std::is_floating_point_v<Component>) return value;
  return std::max(
      value / static_cast<double>(std::numeric_limits<Component>::max()), -1.0);
}

double ComponentValue(std::span<const std::uint8_t> bytes, std::size_t offset,
                      std::uint32_t type, bool normalized) {
  if (type == kGltfByte) {
    return ComponentOf<std::int8_t>(bytes, offset, normalized);
  }
  if (type == Content::kGltfUnsignedByte) {
    return ComponentOf<std::uint8_t>(bytes, offset, normalized);
  }
  if (type == kGltfShort) {
    return ComponentOf<std::int16_t>(bytes, offset, normalized);
  }
  if (type == Content::kGltfUnsignedShort) {
    return ComponentOf<std::uint16_t>(bytes, offset, normalized);
  }
  if (type == Content::kGltfUnsignedInt) {
    return ComponentOf<std::uint32_t>(bytes, offset, normalized);
  }
  return ComponentOf<float>(bytes, offset, normalized);
}

// Accessor `index`'s elements, `components` values each.
std::expected<std::vector<double>, std::string> ReadAccessor(
    const GltfModel& model, const Json& index_json, std::size_t components) {
  const auto index = index_json.get<std::size_t>();
  const Json& accessor = model.json.at("accessors").at(index);
  if (accessor.contains("sparse")) {
    return std::unexpected(std::format("accessor {} is sparse", index));
  }
  const auto type = accessor.at("componentType").get<std::uint32_t>();
  const std::size_t bytes = ComponentBytes(type);
  if (ComponentsOf(accessor.at("type").get<std::string>()) != components ||
      bytes == 0) {
    return std::unexpected(
        std::format("accessor {} has the wrong type", index));
  }
  const auto count = accessor.at("count").get<std::size_t>();
  std::vector<double> values(count * components);
  if (!accessor.contains("bufferView") || count == 0) return values;
  const Json& view = model.json.at("bufferViews")
                         .at(accessor.at("bufferView").get<std::size_t>());
  const std::size_t view_start = view.value("byteOffset", std::size_t{0});
  const std::size_t view_end =
      view_start + view.at("byteLength").get<std::size_t>();
  const std::size_t start =
      view_start + accessor.value("byteOffset", std::size_t{0});
  const std::size_t element = components * bytes;
  const std::size_t stride = view.value("byteStride", element);
  if (view.value("buffer", std::size_t{0}) != 0 ||
      view_end > model.bin.size() ||
      start + stride * (count - 1) + element > view_end) {
    return std::unexpected(std::format("accessor {} overruns its data", index));
  }
  const bool normalized = accessor.value("normalized", false);
  for (std::size_t item = 0; item < count; ++item) {
    for (std::size_t part = 0; part < components; ++part) {
      values[item * components + part] = ComponentValue(
          model.bin, start + item * stride + part * bytes, type, normalized);
    }
  }
  return values;
}

template <std::size_t Size>
std::array<double, Size> NumbersOf(const Json& node, std::string_view key,
                                   std::array<double, Size> fallback) {
  if (!node.contains(key)) return fallback;
  for (std::size_t part = 0; part < Size; ++part) {
    fallback[part] = node.at(key).at(part).get<double>();
  }
  return fallback;
}

Trs RestOf(const Json& node) {
  Trs trs;
  if (node.contains("matrix")) {
    trs.matrix = NumbersOf(node, "matrix", Identity());
    return trs;
  }
  trs.translation = NumbersOf(node, "translation", trs.translation);
  trs.rotation = NumbersOf(node, "rotation", trs.rotation);
  trs.scale = NumbersOf(node, "scale", trs.scale);
  return trs;
}

std::expected<void, std::string> ReadNodes(GltfModel& model) {
  const Json nodes = model.json.value("nodes", Json::array());
  const std::size_t count = nodes.size();
  model.names.resize(count);
  model.parents.assign(count, std::nullopt);
  model.children.assign(count, {});
  model.rest.resize(count);
  for (std::size_t node = 0; node < count; ++node) {
    const Json& item = nodes.at(node);
    model.names[node] = item.value("name", std::string{});
    model.rest[node] = RestOf(item);
    for (const Json& child : item.value("children", Json::array())) {
      const auto index = child.get<std::size_t>();
      if (index >= count || model.parents[index]) {
        return std::unexpected(std::format("node {} has a bad child", node));
      }
      model.parents[index] = node;
      model.children[node].push_back(index);
    }
  }
  std::vector<std::size_t> pending;
  for (std::size_t node = 0; node < count; ++node) {
    if (!model.parents[node]) pending.push_back(node);
  }
  while (!pending.empty()) {
    const std::size_t node = pending.back();
    pending.pop_back();
    model.order.push_back(node);
    pending.insert(pending.end(), model.children[node].begin(),
                   model.children[node].end());
  }
  if (model.order.size() != count) {
    return std::unexpected("the nodes form a cycle");
  }
  return {};
}

Json ExtrasOf(const Json& item) {
  if (item.contains("extras") && item.at("extras").is_object() &&
      item.at("extras").contains("vs")) {
    return item.at("extras").at("vs");
  }
  return nullptr;
}

std::expected<std::optional<Channel>, std::string> ReadChannel(
    const GltfModel& model, const Json& samplers, const Json& item) {
  const Json& target = item.at("target");
  const std::string path = target.value("path", std::string{});
  Channel channel;
  std::size_t width = kAxes;
  if (path == "rotation") {
    channel.path = TargetPath::kRotation;
    width = kQuaternionParts;
  } else if (path == "scale") {
    channel.path = TargetPath::kScale;
  } else if (path != "translation" || !target.contains("node")) {
    return std::nullopt;
  }
  channel.node = target.at("node").get<std::size_t>();
  if (channel.node >= model.rest.size()) {
    return std::unexpected("a channel targets a missing node");
  }
  const Json& sampler = samplers.at(item.at("sampler").get<std::size_t>());
  const std::string interpolation =
      sampler.value("interpolation", std::string{"LINEAR"});
  if (interpolation == "STEP") {
    channel.interpolation = Interpolation::kStep;
  } else if (interpolation != "LINEAR") {
    return std::unexpected(std::format("{} is not evaluated", interpolation));
  }
  auto times = ReadAccessor(model, sampler.at("input"), 1);
  if (!times) return std::unexpected(times.error());
  auto values = ReadAccessor(model, sampler.at("output"), width);
  if (!values) return std::unexpected(values.error());
  if (values->size() != times->size() * width) {
    return std::unexpected("a sampler's output does not match its input");
  }
  channel.times = std::move(*times);
  channel.values = std::move(*values);
  return channel;
}

std::expected<void, std::string> ReadAnimations(GltfModel& model) {
  if (!model.json.contains("animations")) return {};
  for (const Json& item : model.json.at("animations")) {
    GltfAnimation animation{.name = item.value("name", std::string{}),
                            .channels = {},
                            .times = {},
                            .extras = ExtrasOf(item)};
    for (const Json& channel : item.at("channels")) {
      auto read = ReadChannel(model, item.at("samplers"), channel);
      if (!read) {
        return std::unexpected(
            std::format("animation {}: {}", animation.name, read.error()));
      }
      if (!read->has_value()) continue;
      Channel& added = animation.channels.emplace_back(std::move(**read));
      if (added.times.size() > animation.times.size()) {
        animation.times = added.times;
      }
    }
    model.animations.push_back(std::move(animation));
  }
  return {};
}

std::expected<void, std::string> AddJoints(GltfModel& model, const Json& skin) {
  const Json& joints = skin.at("joints");
  std::vector<double> matrices;
  if (skin.contains("inverseBindMatrices")) {
    auto read = ReadAccessor(model, skin.at("inverseBindMatrices"),
                             Content::kShpMatrixElements);
    if (!read) return std::unexpected(read.error());
    matrices = std::move(*read);
  }
  if (!matrices.empty() &&
      matrices.size() != joints.size() * Content::kShpMatrixElements) {
    return std::unexpected("a skin's inverse bind matrices do not fit it");
  }
  for (std::size_t joint = 0; joint < joints.size(); ++joint) {
    Joint entry{.node = joints.at(joint).get<std::size_t>(),
                .inverse_bind = Identity()};
    if (entry.node >= model.rest.size()) {
      return std::unexpected("a skin names a missing node");
    }
    if (!matrices.empty()) {
      std::ranges::copy(
          std::span(matrices).subspan(joint * Content::kShpMatrixElements,
                                      Content::kShpMatrixElements),
          entry.inverse_bind.begin());
    }
    model.joints.push_back(entry);
  }
  return {};
}

std::expected<void, std::string> AddInfluences(
    const GltfModel& model, const Json& attributes, std::size_t set,
    std::span<Vertex> vertices, std::pair<std::size_t, std::size_t> skin) {
  auto joints = ReadAccessor(
      model, attributes.at(std::format("JOINTS_{}", set)), kInfluencesPerSet);
  if (!joints) return std::unexpected(joints.error());
  auto weights = ReadAccessor(
      model, attributes.at(std::format("WEIGHTS_{}", set)), kInfluencesPerSet);
  if (!weights) return std::unexpected(weights.error());
  const std::size_t values = vertices.size() * kInfluencesPerSet;
  if (joints->size() != values || weights->size() != values) {
    return std::unexpected("a skin attribute does not match the positions");
  }
  for (std::size_t value = 0; value < values; ++value) {
    const double weight = (*weights)[value];
    const auto joint = static_cast<std::size_t>((*joints)[value]);
    if (weight <= 0) continue;
    if (joint >= skin.second) {
      return std::unexpected("a vertex names a joint outside its skin");
    }
    vertices[value / kInfluencesPerSet].influences.push_back(
        {.joint = skin.first + joint, .weight = weight});
  }
  return {};
}

std::expected<void, std::string> AddSkinnedMesh(
    GltfModel& model, const Json& mesh,
    std::pair<std::size_t, std::size_t> skin) {
  for (const Json& primitive : mesh.at("primitives")) {
    const Json& attributes = primitive.at("attributes");
    auto positions = ReadAccessor(model, attributes.at("POSITION"), kAxes);
    if (!positions) return std::unexpected(positions.error());
    std::vector<Vertex> vertices(positions->size() / kAxes);
    for (std::size_t vertex = 0; vertex < vertices.size(); ++vertex) {
      std::ranges::copy(std::span(*positions).subspan(vertex * kAxes, kAxes),
                        vertices[vertex].position.begin());
    }
    for (std::size_t set = 0;
         attributes.contains(std::format("JOINTS_{}", set)); ++set) {
      if (auto added = AddInfluences(model, attributes, set, vertices, skin);
          !added) {
        return added;
      }
    }
    model.vertices.insert(model.vertices.end(),
                          std::make_move_iterator(vertices.begin()),
                          std::make_move_iterator(vertices.end()));
  }
  return {};
}

std::expected<void, std::string> ReadSkins(GltfModel& model) {
  const Json nodes = model.json.value("nodes", Json::array());
  for (const Json& node : nodes) {
    if (!node.contains("mesh") || !node.contains("skin")) continue;
    const std::size_t first = model.joints.size();
    const Json& skin =
        model.json.at("skins").at(node.at("skin").get<std::size_t>());
    if (auto added = AddJoints(model, skin); !added) {
      return added;
    }
    const Json& mesh =
        model.json.at("meshes").at(node.at("mesh").get<std::size_t>());
    if (auto added =
            AddSkinnedMesh(model, mesh, {first, model.joints.size() - first});
        !added) {
      return added;
    }
  }
  for (const Joint& joint : model.joints) {
    if (std::ranges::find(model.skeleton, joint.node) == model.skeleton.end()) {
      model.skeleton.push_back(joint.node);
    }
  }
  return {};
}

std::expected<GltfModel, std::string> ReadGltfModel(
    std::span<const std::uint8_t> glb) {
  try {
    auto parts = ParseGlb(glb);
    if (!parts) return std::unexpected(parts.error());
    GltfModel model;
    model.json = std::move(parts->json);
    model.bin = std::move(parts->bin);
    for (const auto read : {ReadNodes, ReadAnimations, ReadSkins}) {
      if (auto done = read(model); !done) {
        return std::unexpected(done.error());
      }
    }
    if (model.json.contains("scenes")) {
      const auto scene = model.json.value("scene", std::size_t{0});
      model.marker = ExtrasOf(model.json.at("scenes").at(scene));
    }
    return model;
  } catch (const Json::exception& error) {
    return std::unexpected(std::format("malformed glTF: {}", error.what()));
  }
}

Matrix4 Multiply(const Matrix4& left, const Matrix4& right) {
  Matrix4 product{};
  for (std::size_t column = 0; column < kMatrixOrder; ++column) {
    for (std::size_t row = 0; row < kMatrixOrder; ++row) {
      for (std::size_t inner = 0; inner < kMatrixOrder; ++inner) {
        product[At(column, row)] +=
            left[At(inner, row)] * right[At(column, inner)];
      }
    }
  }
  return product;
}

Matrix4 LocalMatrix(const Trs& trs) {
  if (trs.matrix) return *trs.matrix;
  const auto [x, y, z, w] = Normalized(trs.rotation);
  const std::array<Vector3, kAxes> rotation{{
      {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
      {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
      {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)},
  }};  // [row][column]
  Matrix4 matrix{};
  for (std::size_t row = 0; row < kAxes; ++row) {
    for (std::size_t column = 0; column < kAxes; ++column) {
      matrix[At(column, row)] = rotation[row][column] * trs.scale[column];
    }
    matrix[At(kTranslationColumn, row)] = trs.translation[row];
  }
  matrix[At(kTranslationColumn, kTranslationColumn)] = 1;
  return matrix;
}

struct KeyPair {
  std::size_t first = 0;
  std::size_t second = 0;
  double weight = 0;
};

KeyPair KeysAt(const Channel& channel, double time) {
  const std::vector<double>& times = channel.times;
  const auto after = std::ranges::upper_bound(times, time + kTimeEpsilon);
  if (after == times.begin()) return {};
  const auto first =
      static_cast<std::size_t>(std::distance(times.begin(), after) - 1);
  if (channel.interpolation == Interpolation::kStep ||
      first + 1 >= times.size() ||
      std::abs(times[first] - time) <= kTimeEpsilon) {
    return {.first = first, .second = first, .weight = 0};
  }
  const double span = times[first + 1] - times[first];
  return {.first = first,
          .second = first + 1,
          .weight = span > 0 ? (time - times[first]) / span : 0};
}

template <std::size_t Width>
std::array<double, Width> KeyValue(const Channel& channel, std::size_t key) {
  std::array<double, Width> value{};
  std::ranges::copy(std::span(channel.values).subspan(key * Width, Width),
                    value.begin());
  return value;
}

Vector3 SampleVector(const Channel& channel, double time) {
  const KeyPair keys = KeysAt(channel, time);
  const Vector3 from = KeyValue<kAxes>(channel, keys.first);
  const Vector3 to = KeyValue<kAxes>(channel, keys.second);
  Vector3 value{};
  for (std::size_t axis = 0; axis < kAxes; ++axis) {
    value[axis] = from[axis] + (to[axis] - from[axis]) * keys.weight;
  }
  return value;
}

Quaternion SampleRotation(const Channel& channel, double time) {
  const KeyPair keys = KeysAt(channel, time);
  const Quaternion from = KeyValue<kQuaternionParts>(channel, keys.first);
  Quaternion to = KeyValue<kQuaternionParts>(channel, keys.second);
  double dot = Dot(from, to);
  if (dot < 0) {
    for (double& part : to) part = -part;
    dot = -dot;
  }
  double from_weight = 1 - keys.weight;
  double to_weight = keys.weight;
  if (dot < kSlerpLinear) {
    const double angle = std::acos(dot);
    from_weight = std::sin(from_weight * angle) / std::sin(angle);
    to_weight = std::sin(to_weight * angle) / std::sin(angle);
  }
  Quaternion value{};
  for (std::size_t part = 0; part < kQuaternionParts; ++part) {
    value[part] = from[part] * from_weight + to[part] * to_weight;
  }
  return Normalized(value);
}

std::vector<Matrix4> WorldMatrices(const GltfModel& model,
                                   const GltfAnimation* animation,
                                   double time) {
  std::vector<Trs> pose = model.rest;
  if (animation != nullptr) {
    for (const Channel& channel : animation->channels) {
      Trs& trs = pose[channel.node];
      switch (channel.path) {
        case TargetPath::kTranslation:
          trs.translation = SampleVector(channel, time);
          break;
        case TargetPath::kRotation:
          trs.rotation = SampleRotation(channel, time);
          break;
        case TargetPath::kScale:
          trs.scale = SampleVector(channel, time);
          break;
      }
    }
  }
  std::vector<Matrix4> world(pose.size());
  for (const std::size_t node : model.order) {
    const Matrix4 local = LocalMatrix(pose[node]);
    const std::optional<std::size_t>& parent = model.parents[node];
    world[node] = parent ? Multiply(world[*parent], local) : local;
  }
  return world;
}

std::vector<Matrix4> JointMatrices(const GltfModel& model,
                                   std::span<const Matrix4> world) {
  std::vector<Matrix4> joints;
  joints.reserve(model.joints.size());
  for (const Joint& joint : model.joints) {
    joints.push_back(Multiply(world[joint.node], joint.inverse_bind));
  }
  return joints;
}

Vector3 Transform(const Matrix4& matrix, const Vector3& point) {
  Vector3 moved{};
  for (std::size_t row = 0; row < kAxes; ++row) {
    moved[row] = matrix[At(kTranslationColumn, row)];
    for (std::size_t column = 0; column < kAxes; ++column) {
      moved[row] += matrix[At(column, row)] * point[column];
    }
  }
  return moved;
}

Vector3 Head(const Matrix4& matrix) { return Transform(matrix, {}); }

Vector3 Skin(const Vertex& vertex, std::span<const Matrix4> joints) {
  Vector3 sum{};
  double total = 0;
  for (const Influence& influence : vertex.influences) {
    const Vector3 moved = Transform(joints[influence.joint], vertex.position);
    for (std::size_t axis = 0; axis < kAxes; ++axis) {
      sum[axis] += moved[axis] * influence.weight;
    }
    total += influence.weight;
  }
  if (total > 0) {
    for (double& axis : sum) axis /= total;
  }
  return sum;
}

double Distance(const Vector3& left, const Vector3& right) {
  double sum = 0;
  for (std::size_t axis = 0; axis < kAxes; ++axis) {
    sum += (left[axis] - right[axis]) * (left[axis] - right[axis]);
  }
  return std::sqrt(sum);
}

// --- Comparison.

struct Worst {
  double error = 0;
  std::string animation;
  std::size_t frame = 0;
  std::size_t item = 0;
};

void Note(Worst& worst, double error, const std::string& animation,
          std::size_t frame, std::size_t item) {
  if (error > worst.error) {
    worst = {
        .error = error, .animation = animation, .frame = frame, .item = item};
  }
}

Json WorstJson(const Worst& worst, std::string_view item, Json name) {
  Json json = Json::object();
  json["error"] = worst.error;
  json["animation"] = worst.animation;
  json["frame"] = worst.frame;
  json[std::string(item)] = std::move(name);
  return json;
}

struct ExtrasCheck {
  std::string status;
  Json differences = Json::array();
};

Json Difference(const std::string& field, const Json& reference,
                const Json& candidate) {
  Json difference = Json::object();
  difference["field"] = field;
  difference["reference"] = reference;
  difference["candidate"] = candidate;
  return difference;
}

ExtrasCheck CompareExtras(const Json& reference, const Json& candidate) {
  ExtrasCheck check;
  if (candidate.is_null()) {
    check.status = reference.is_null() ? "intact" : "stripped";
    return check;
  }
  if (!reference.is_object() || !candidate.is_object()) {
    check.status = reference == candidate ? "intact" : "altered";
    return check;
  }
  for (const auto& [field, value] : reference.items()) {
    const Json other = candidate.contains(field) ? candidate.at(field) : Json{};
    if (other != value) {
      check.differences.push_back(Difference(field, value, other));
    }
  }
  for (const auto& [field, value] : candidate.items()) {
    if (!reference.contains(field)) {
      check.differences.push_back(Difference(field, nullptr, value));
    }
  }
  check.status = check.differences.empty() ? "intact" : "altered";
  return check;
}

using Coordinate = std::int64_t;
using VertexKey = std::tuple<Coordinate, Coordinate, Coordinate, std::string>;

// Where a vertex rests and the joint that moves it most: what a re-export
// keeps when it reorders, splits or merges vertices.
std::optional<VertexKey> KeyOf(const GltfModel& model, const Vertex& vertex,
                               std::span<const Matrix4> rest) {
  if (vertex.influences.empty()) return std::nullopt;
  const Influence& dominant =
      *std::ranges::max_element(vertex.influences, {}, &Influence::weight);
  const Vector3 position = Skin(vertex, rest);
  const auto round = [](double value) {
    return static_cast<std::int64_t>(
        std::llround(value * kVertexKeyResolution));
  };
  return VertexKey{round(position[0]), round(position[1]), round(position[2]),
                   model.names[model.joints[dominant.joint].node]};
}

struct Matching {
  std::vector<std::size_t> reference;  // one reference vertex per rest key
  std::vector<std::pair<std::size_t, std::size_t>> vertices;  // candidate, key
  std::size_t unmatched = 0;  // candidate vertices resting at no key
  std::size_t uncovered = 0;  // keys no candidate vertex rests at
  std::vector<std::tuple<std::string, std::size_t, std::size_t>> joints;
  Json missing_joints = Json::array();
};

void MatchVertices(const GltfModel& reference, const GltfModel& candidate,
                   Matching& matching) {
  const auto reference_rest =
      JointMatrices(reference, WorldMatrices(reference, nullptr, 0));
  const auto candidate_rest =
      JointMatrices(candidate, WorldMatrices(candidate, nullptr, 0));
  std::map<VertexKey, std::size_t> keys;
  for (std::size_t vertex = 0; vertex < reference.vertices.size(); ++vertex) {
    auto key = KeyOf(reference, reference.vertices[vertex], reference_rest);
    if (key && !keys.contains(*key)) {
      keys.emplace(std::move(*key), matching.reference.size());
      matching.reference.push_back(vertex);
    }
  }
  std::vector<bool> covered(matching.reference.size(), false);
  for (std::size_t vertex = 0; vertex < candidate.vertices.size(); ++vertex) {
    const auto key =
        KeyOf(candidate, candidate.vertices[vertex], candidate_rest);
    const auto found = key ? keys.find(*key) : keys.end();
    if (found == keys.end()) {
      ++matching.unmatched;
      continue;
    }
    matching.vertices.emplace_back(vertex, found->second);
    covered[found->second] = true;
  }
  matching.uncovered =
      static_cast<std::size_t>(std::ranges::count(covered, false));
}

Matching Match(const GltfModel& reference, const GltfModel& candidate) {
  Matching matching;
  MatchVertices(reference, candidate, matching);
  for (const std::size_t node : reference.skeleton) {
    const std::string& name = reference.names[node];
    const auto found = std::ranges::find(candidate.names, name);
    if (name.empty() || found == candidate.names.end()) {
      matching.missing_joints.push_back(name);
      continue;
    }
    matching.joints.emplace_back(name, node,
                                 static_cast<std::size_t>(std::distance(
                                     candidate.names.begin(), found)));
  }
  return matching;
}

struct MotionErrors {
  Worst joints;
  Worst vertices;
  std::size_t frames = 0;
};

void CompareAnimation(const GltfModel& reference,
                      const GltfAnimation& reference_animation,
                      const GltfModel& candidate,
                      const GltfAnimation& candidate_animation,
                      const Matching& matching, MotionErrors& errors) {
  const std::string& name = reference_animation.name;
  for (std::size_t frame = 0; frame < reference_animation.times.size();
       ++frame) {
    const double time = reference_animation.times[frame];
    const auto expected = WorldMatrices(reference, &reference_animation, time);
    const auto actual = WorldMatrices(candidate, &candidate_animation, time);
    for (std::size_t joint = 0; joint < matching.joints.size(); ++joint) {
      const auto& [joint_name, from, to] = matching.joints[joint];
      Note(errors.joints, Distance(Head(expected[from]), Head(actual[to])),
           name, frame, joint);
    }
    const auto expected_joints = JointMatrices(reference, expected);
    const auto actual_joints = JointMatrices(candidate, actual);
    std::vector<Vector3> moved;
    moved.reserve(matching.reference.size());
    for (const std::size_t vertex : matching.reference) {
      moved.push_back(Skin(reference.vertices[vertex], expected_joints));
    }
    for (const auto& [vertex, key] : matching.vertices) {
      Note(
          errors.vertices,
          Distance(moved[key], Skin(candidate.vertices[vertex], actual_joints)),
          name, frame, vertex);
    }
    ++errors.frames;
  }
}

Json MotionJson(const Matching& matching, const MotionErrors& errors,
                std::size_t candidate_vertices) {
  Json json = Json::object();
  json["frames"] = errors.frames;
  Json joints = Json::object();
  joints["compared"] = matching.joints.size();
  joints["missing"] = matching.missing_joints;
  joints["max_error"] = errors.joints.error;
  joints["worst"] =
      WorstJson(errors.joints, "joint",
                errors.joints.item < matching.joints.size()
                    ? Json(std::get<0>(matching.joints[errors.joints.item]))
                    : Json{});
  json["joints"] = std::move(joints);
  Json vertices = Json::object();
  vertices["reference"] = matching.reference.size();
  vertices["candidate"] = candidate_vertices;
  vertices["unmatched"] = matching.unmatched;
  vertices["uncovered"] = matching.uncovered;
  vertices["max_error"] = errors.vertices.error;
  vertices["worst"] =
      WorstJson(errors.vertices, "vertex", errors.vertices.item);
  json["vertices"] = std::move(vertices);
  return json;
}

// --- Fidelity to production.

struct FidelityErrors {
  Worst translation;
  Worst matrix;
  std::size_t frames = 0;
  std::size_t sheared = 0;
};

void CompareProduction(const GltfModel& model, const GltfAnimation& animation,
                       std::span<const Content::ShpBone> bones,
                       const AnimationPreviewClip& clip, std::size_t frame,
                       FidelityErrors& errors) {
  const Actors::PoseKeys& keys = clip.frames[frame];
  if (Sheared(bones, keys)) {
    ++errors.sheared;
    return;
  }
  ++errors.frames;
  const auto world = WorldMatrices(model, &animation, animation.times[frame]);
  const auto drawn = PreviewProductionPose(bones, keys);
  for (std::size_t bone = 0; bone < drawn.size(); ++bone) {
    const Matrix4& matrix = world.at(Content::kShpFirstBoneNode + bone);
    const math::Transform3& expected = drawn[bone];
    const std::array<std::int32_t, kAxes> translation{
        expected.translation.x, expected.translation.y, expected.translation.z};
    for (std::size_t row = 0; row < kAxes; ++row) {
      // The root node's half turn about X, undone.
      const double flip = row == 0 ? 1 : -1;
      Note(errors.translation,
           std::abs(flip * matrix[At(kTranslationColumn, row)] -
                    translation[row]),
           animation.name, frame, bone);
      for (std::size_t column = 0; column < kAxes; ++column) {
        Note(errors.matrix,
             std::abs(flip * matrix[At(column, row)] -
                      static_cast<double>(expected.rotation.m[row][column]) /
                          math::kQ12Unit),
             animation.name, frame, bone);
      }
    }
  }
}

}  // namespace

PreviewQuaternion PreviewRotation(math::Angles3 angles) noexcept {
  return Multiply(Multiply(AxisTurn(2, angles.z), AxisTurn(1, angles.y)),
                  AxisTurn(0, angles.x));
}

std::vector<math::Transform3> PreviewProductionPose(
    std::span<const Content::ShpBone> bones, const Actors::PoseKeys& keys) {
  if (bones.size() > Actors::kMaxPoseBones || !ValidParents(bones)) return {};
  const std::vector<Cumulative> cumulative = CumulativeScales(bones, keys);
  std::vector<math::Mat3> rotations(bones.size());
  std::vector<math::Transform3> pose(bones.size());
  for (std::size_t bone = 0; bone < bones.size(); ++bone) {
    const math::Mat3 local =
        math::BuildEulerRotationMatrixQuadrant(BoneAngles(keys, bone));
    math::Vec3 translation = RootOffset(keys);
    rotations[bone] = local;
    if (bone != 0) {
      const std::size_t parent = bones[bone].parent;
      rotations[bone] =
          math::PremultiplyRotationMatrix(rotations[parent], local);
      translation = BonePosition(pose[parent], bones[parent].length);
    }
    const Cumulative& scale = cumulative[bone];
    pose[bone] = {.rotation = math::ScaleMatrixColumns(
                      rotations[bone],
                      {scale[0] * kPoseScaleOne, scale[1] * kPoseScaleOne,
                       scale[2] * kPoseScaleOne}),
                  .translation = translation};
  }
  return pose;
}

std::expected<AnimationPreview, std::string> SampleAnimationPreview(
    const Content::DataStore& store, const AnimationPreviewSource& source) {
  auto model = Content::LoadCharacterModelDefinition(store, source.model);
  if (!model) return std::unexpected(model.error());
  AnimationPreview preview;
  preview.source = source;
  preview.model = *model;
  const std::span<const Content::ShpBone> bones = preview.model->shp.bones;
  if (bones.empty() || bones.size() > Actors::kMaxPoseBones ||
      !ValidParents(bones)) {
    return std::unexpected(
        std::format("{} has no skeleton a pose can hold", source.model));
  }
  const bool owned =
      std::ranges::any_of(preview.model->sequences,
                          [&](const Content::ShpSequenceBankDocument& bank) {
                            return bank.id == source.animation;
                          });
  auto bound = owned ? OwnBank(store, source.animation)
               : source.animation.starts_with(kArchetypePrefix)
                   ? ArchetypeBank(store, preview.model, source.animation)
                   : SharedBank(store, preview.model, source.animation);
  if (!bound) return std::unexpected(bound.error());
  preview.bank = bound->bank;
  preview.entry = bound->entry;
  for (std::size_t clip = 0; clip < preview.bank->clips.size(); ++clip) {
    auto frames = SampleClip(*preview.bank, clip, bones.size());
    if (!frames) {
      preview.unplayable.push_back({.clip = clip, .reason = frames.error()});
      continue;
    }
    preview.clips.push_back({.clip = clip,
                             .animations = AnimationsOf(*preview.bank, clip),
                             .frames = std::move(*frames)});
  }
  if (preview.clips.empty()) {
    return std::unexpected(
        std::format("{} plays no clip of {}", source.model, source.animation));
  }
  preview.live_only_bones = LiveOnlyBones(bones);
  return preview;
}

std::expected<std::vector<std::uint8_t>, std::string> WriteAnimationPreviewGlb(
    const Content::DataStore& store, const AnimationPreview& preview) {
  if (!preview.model || preview.clips.empty()) {
    return std::unexpected("the preview has no model or clips");
  }
  auto files = ReadPreviewModel(store, preview.source.model);
  if (!files) return std::unexpected(files.error());
  try {
    Json json = files->gltf.json;
    StripPayload(json);
    Bytes bin;
    if (auto copied = CopyDrawnViews(json, files->gltf.buffer, bin); !copied) {
      return std::unexpected(copied.error());
    }
    if (auto embedded = EmbedImages(
            json, Content::DirectoryFileReader(files->directory), bin);
        !embedded) {
      return std::unexpected(embedded.error());
    }
    json["animations"] = Json::array();
    for (const AnimationPreviewClip& clip : preview.clips) {
      AddClip(json, bin, preview.model->shp.bones, clip);
    }
    Json buffer = Json::object();
    buffer["byteLength"] = bin.size();
    json["buffers"] = Json::array({std::move(buffer)});
    const auto scene = json.value("scene", std::size_t{0});
    json.at("scenes").at(scene)["extras"]["vs"] = Marker(preview);
    return Glb(json, std::move(bin));
  } catch (const Json::exception& error) {
    return std::unexpected(
        std::format("{}: {}", files->gltf.name, error.what()));
  }
}

std::expected<Content::JsonDocument, std::string> AnimationPreviewJoints(
    std::span<const std::uint8_t> glb) {
  auto model = ReadGltfModel(glb);
  if (!model) return std::unexpected(model.error());
  Json joints = Json::array();
  for (const std::size_t node : model->skeleton) {
    joints.push_back(model->names[node]);
  }
  Json animations = Json::array();
  for (const GltfAnimation& animation : model->animations) {
    Json frames = Json::array();
    for (const double time : animation.times) {
      const auto world = WorldMatrices(*model, &animation, time);
      Json frame = Json::array();
      for (const std::size_t node : model->skeleton) {
        Json matrix = Json::array();
        for (const double value : world[node]) {
          matrix.push_back(std::round(value * kJointsResolution) /
                           kJointsResolution);
        }
        frame.push_back(std::move(matrix));
      }
      frames.push_back(std::move(frame));
    }
    Json entry = Json::object();
    entry["name"] = animation.name;
    entry["times"] = animation.times;
    entry["frames"] = std::move(frames);
    animations.push_back(std::move(entry));
  }
  Json json = Json::object();
  json["schema"] = std::string(kJointsSchema);
  json["schema_version"] = kAnimationPreviewSchemaVersion;
  json["joints"] = std::move(joints);
  json["animations"] = std::move(animations);
  return json;
}

std::expected<Content::JsonDocument, std::string> AnimationPreviewFidelity(
    const AnimationPreview& preview, std::span<const std::uint8_t> glb) {
  if (!preview.model) return std::unexpected("the preview has no model");
  auto model = ReadGltfModel(glb);
  if (!model) return std::unexpected(model.error());
  const std::span<const Content::ShpBone> bones = preview.model->shp.bones;
  FidelityErrors errors;
  for (const AnimationPreviewClip& clip : preview.clips) {
    const std::string name = ClipName(clip.clip);
    const auto found =
        std::ranges::find(model->animations, name, &GltfAnimation::name);
    if (found == model->animations.end() ||
        found->times.size() != clip.frames.size()) {
      return std::unexpected(std::format("the file does not hold {}", name));
    }
    for (std::size_t frame = 0; frame < clip.frames.size(); ++frame) {
      CompareProduction(*model, *found, bones, clip, frame, errors);
    }
  }
  Json json = Json::object();
  json["frames"] = errors.frames;
  json["sheared_frames"] = errors.sheared;
  json["max_translation_error"] = errors.translation.error;
  json["worst_translation"] =
      WorstJson(errors.translation, "bone", errors.translation.item);
  json["max_matrix_error"] = errors.matrix.error;
  json["worst_matrix"] = WorstJson(errors.matrix, "bone", errors.matrix.item);
  return json;
}

std::expected<AnimationPreviewCheck, std::string> CheckAnimationPreview(
    std::span<const std::uint8_t> reference,
    std::span<const std::uint8_t> candidate) {
  auto expected = ReadGltfModel(reference);
  if (!expected) return std::unexpected("reference: " + expected.error());
  auto actual = ReadGltfModel(candidate);
  if (!actual) return std::unexpected("candidate: " + actual.error());
  const Matching matching = Match(*expected, *actual);
  const ExtrasCheck marker = CompareExtras(expected->marker, actual->marker);
  MotionErrors errors;
  Json missing = Json::array();
  std::map<std::string, std::size_t> extras;
  for (const GltfAnimation& animation : expected->animations) {
    const auto found = std::ranges::find(actual->animations, animation.name,
                                         &GltfAnimation::name);
    if (found == actual->animations.end()) {
      missing.push_back(animation.name);
      continue;
    }
    ++extras[CompareExtras(animation.extras, found->extras).status];
    CompareAnimation(*expected, animation, *actual, *found, matching, errors);
  }
  Json report = Json::object();
  report["candidate_generator"] =
      actual->json.contains("asset")
          ? actual->json.at("asset").value("generator", std::string{})
          : std::string{};
  report["tolerance"] = kAnimationPreviewTolerance;
  report["marker"]["status"] = marker.status;
  report["marker"]["differences"] = marker.differences;
  report["animations"]["reference"] = expected->animations.size();
  report["animations"]["candidate"] = actual->animations.size();
  report["animations"]["missing"] = missing;
  report["animations"]["extras"] = extras;
  report["motion"] = MotionJson(matching, errors, actual->vertices.size());
  const bool passed = marker.status == "intact" && missing.empty() &&
                      matching.missing_joints.empty() &&
                      matching.unmatched == 0 && matching.uncovered == 0 &&
                      !matching.reference.empty() && errors.frames > 0 &&
                      errors.joints.error <= kAnimationPreviewTolerance &&
                      errors.vertices.error <= kAnimationPreviewTolerance;
  report["passed"] = passed;
  return AnimationPreviewCheck{.report = std::move(report), .passed = passed};
}

}  // namespace VS::Game
