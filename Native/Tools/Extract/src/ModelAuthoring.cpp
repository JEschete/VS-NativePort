// The model authoring upgrade (ModelAuthoring.hpp).
#include "Extract/ModelAuthoring.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ActorArchetype.hpp"
#include "Content/DataStore.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/JsonText.hpp"
#include "Content/SequenceDirectory.hpp"
#include "Content/ShpFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/ZudConversion.hpp"

namespace VS::Extract {
namespace {
namespace fs = std::filesystem;
using Json = Content::JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;

using VersionStep = AuthoringVersionStep;
constexpr std::uint32_t kBankReferenceVersion = 5;
constexpr std::uint32_t kSoundViewSchema = 7;

// The converters whose outputs hold numbered polygon entries. A ZUD's own
// body is a character model; the archetype moves on from the version that
// named its header (UpgradeArchetypeAuthoring).
constexpr std::array kConverters{
    VersionStep{.name = Content::kShpModelConverterName,
                .from = kNumberedPolygonShpVersion,
                .to = kBankReferenceVersion},
    VersionStep{.name = Content::kShpModelConverterName,
                .from = kBankReferenceVersion - 1,
                .to = kBankReferenceVersion},
    VersionStep{.name = Content::kWepModelConverterName,
                .from = kNumberedPolygonWepVersion,
                .to = kByteLayoutWepVersion},
    VersionStep{.name = Content::kZudArchetypeConverterName,
                .from = kNamedHeaderArchetypeVersion,
                .to = kBankReferenceVersion},
    VersionStep{.name = Content::kZudArchetypeConverterName,
                .from = kBankReferenceVersion - 1,
                .to = kBankReferenceVersion},
};

struct SchemaStep {
  VersionStep version;
  bool weapon = false;  // a WEP's polygons are never coloured (WepFile.cpp)
};

constexpr std::array kSchemas{
    SchemaStep{.version = {.name = Content::kShpModelSchema,
                           .from = kNumberedPolygonShpVersion,
                           .to = kBankReferenceVersion},
               .weapon = false},
    SchemaStep{.version = {.name = Content::kWepModelSchema,
                           .from = kNumberedPolygonWepVersion,
                           .to = kByteLayoutWepVersion},
               .weapon = true},
};

// The converters whose outputs hold the byte layout; the readable payload
// replaces it in their every model (UpgradeReadable). The models end at the
// versions with the ids the disc files suggest; UpgradeModelIds names them.
constexpr std::array kReadableConverters{
    VersionStep{.name = Content::kShpModelConverterName,
                .from = kByteLayoutShpVersion,
                .to = kLegacyShpModelVersion},
    VersionStep{.name = Content::kZudArchetypeConverterName,
                .from = kByteLayoutShpVersion,
                .to = kReadableArchetypeVersion},
    VersionStep{.name = Content::kWepModelConverterName,
                .from = kByteLayoutWepVersion,
                .to = kLegacyWepModelVersion},
};

// The converter whose named outputs still keep each rotation's pad beside
// its angles (UpgradeReadable).
constexpr std::array kPadConverters{
    VersionStep{.name = Content::kWepModelConverterName,
                .from = kNamedWepModelVersion,
                .to = Content::kWepModelConverterVersion},
};

// The layout members the readable form renames, from their old names.
struct RenamedMember {
  std::string_view from;
  std::string_view to;
};
constexpr std::array kRenamedLayoutMembers{
    RenamedMember{.from = "shadow_radius_expand_rate", .to = "shadow_scale_z"},
    RenamedMember{.from = "shadow_radius_shrink_rate", .to = "shadow_scale_x"},
};

constexpr std::int64_t kByteMax = std::numeric_limits<std::uint8_t>::max();
constexpr std::int64_t kHalfwordMax = std::numeric_limits<std::uint16_t>::max();
constexpr std::int64_t kOrderMax = std::numeric_limits<std::uint32_t>::max();
constexpr std::string_view kLegacyMaterialPrefix = "flags_";
constexpr std::size_t kLegacyMaterialDigits = 2;
constexpr int kHexBase = 16;

// The values a model's polygon entries are read against.
struct ModelHeader {
  Content::ShpPolygonCounts counts{};
  bool colored = false;
};

struct PayloadUpgrade {
  std::optional<ModelHeader> numbered_header;
  bool changed = false;
};

template <std::size_t N>
Result<std::array<std::uint16_t, N>> LegacyHalfwords(const Json& payload,
                                                     std::string_view key,
                                                     const std::string& where) {
  const std::string at = std::format("{}.{}", where, key);
  const auto found = payload.find(std::string(key));
  if (found == payload.end() || !found->is_array() || found->size() != N) {
    return std::unexpected(
        std::format("{} must be an array of {} numbers", at, N));
  }
  std::array<std::uint16_t, N> values{};
  for (std::size_t index = 0; index < N; ++index) {
    auto number = AuthoringNumber((*found)[index], kHalfwordMax,
                                  std::format("{}[{}]", at, index));
    if (!number) return std::unexpected(number.error());
    values.at(index) = static_cast<std::uint16_t>(*number);
  }
  return values;
}

const SchemaStep* FindSchema(const Json& payload) {
  const auto schema = payload.find("schema");
  if (schema == payload.end() || !schema->is_string()) return nullptr;
  for (const SchemaStep& step : kSchemas) {
    if (step.version.name == schema->get_ref<const std::string&>()) {
      return &step;
    }
  }
  return nullptr;
}

// `payload` with its numbered counts and limb ranges in their named members,
// in the same places.
Json NamedPayload(Json& payload, const SchemaStep& step,
                  const Content::ShpPolygonCounts& counts,
                  const Content::ShpLimbRanges& ranges) {
  Json named = Json::object();
  for (auto member = payload.begin(); member != payload.end(); ++member) {
    const std::string& key = member.key();
    if (key == "schema_version") {
      named[key] = step.version.to;
    } else if (key == "polygon_counts") {
      named[key] = Content::ShpPolygonCountsJson(counts);
    } else if (key == "limb_ranges") {
      named["body_part_polygons"] = Content::ShpBodyPartPolygonsJson(ranges);
    } else {
      named[key] = std::move(member.value());
    }
  }
  return named;
}

// --- The bones kByteLayoutShpVersion wrote.

bool IsByteBone(const Json& bone) {
  return bone.is_object() && bone.contains("limb_ids");
}

Result<Content::ShpBone> ByteBoneOf(const Json& json,
                                    const std::string& where) {
  const Content::JsonMembers members(json, where);
  if (auto only = members.Only({"length", "parent", "reserved5", "tag",
                                "limb_ids", "auxiliary_tag", "reserved9",
                                "joint_init", "pose_lock_slot", "reserved13"});
      !only) {
    return std::unexpected(only.error());
  }
  Content::ShpBone bone;
  auto length =
      members.Integer("length", std::numeric_limits<std::int32_t>::min(),
                      std::numeric_limits<std::int32_t>::max());
  if (!length) return std::unexpected(length.error());
  bone.length = static_cast<std::int32_t>(*length);
  const auto byte = [&](std::string_view key,
                        std::uint8_t& out) -> Result<void> {
    auto value = members.Unsigned(key, kByteMax);
    if (!value) return std::unexpected(value.error());
    out = static_cast<std::uint8_t>(*value);
    return {};
  };
  for (const auto& [key, out] :
       std::initializer_list<std::pair<std::string_view, std::uint8_t*>>{
           {"parent", &bone.parent},
           {"reserved5", &bone.reserved5},
           {"tag", &bone.tag},
           {"limb_ids", &bone.limb_ids},
           {"auxiliary_tag", &bone.auxiliary_tag},
           {"reserved9", &bone.reserved9},
           {"pose_lock_slot", &bone.pose_lock_slot}}) {
    if (auto read = byte(key, *out); !read) {
      return std::unexpected(read.error());
    }
  }
  auto joint = members.Unsigned("joint_init", kHalfwordMax);
  if (!joint) return std::unexpected(joint.error());
  bone.joint_init = static_cast<std::uint16_t>(*joint);
  auto found = members.Get("reserved13");
  if (!found) return std::unexpected(found.error());
  const Json& tail = **found;
  const std::string at = members.Where("reserved13");
  if (!tail.is_array() || tail.size() != bone.reserved13.size()) {
    return std::unexpected(std::format("{} must be an array of {} bytes", at,
                                       bone.reserved13.size()));
  }
  for (std::size_t index = 0; index < tail.size(); ++index) {
    auto value = AuthoringNumber(tail[index], kByteMax,
                                 std::format("{}[{}]", at, index));
    if (!value) return std::unexpected(value.error());
    bone.reserved13.at(index) = static_cast<std::uint8_t>(*value);
  }
  return bone;
}

// The bones `bones` in the current form (Content::ShpBonesJson): a list in
// the byte form is rewritten, any other is left to the reader.
Result<Json> CurrentModelBones(const Json& bones, const std::string& where) {
  if (!bones.is_array() || !std::ranges::any_of(bones, IsByteBone)) {
    return bones;
  }
  Content::ShpModel model;
  for (std::size_t index = 0; index < bones.size(); ++index) {
    auto bone = ByteBoneOf(bones[index], std::format("{}[{}]", where, index));
    if (!bone) return std::unexpected(bone.error());
    model.bones.push_back(*bone);
  }
  return Content::ShpBonesJson(model);
}

// Moves the model payload `payload` to the version the byte layout wrote;
// nothing when it is there already or later.
Result<PayloadUpgrade> UpgradePayload(Json& payload, const std::string& where) {
  const SchemaStep* step = FindSchema(payload);
  if (step == nullptr) {
    return std::unexpected(std::format("{} is no {} or {} payload", where,
                                       Content::kShpModelSchema,
                                       Content::kWepModelSchema));
  }
  const auto version = payload.find("schema_version");
  const std::optional<std::int64_t> number =
      version == payload.end() ? std::nullopt
                               : Content::JsonWholeNumber(*version);
  const bool numbered = number == step->version.from;
  const bool previous_named = step->version.name == Content::kShpModelSchema &&
                              number == step->version.to - 1;
  if (number && *number >= step->version.to) return PayloadUpgrade{};
  if (!numbered && !previous_named) {
    if (step->version.name == Content::kShpModelSchema) {
      return std::unexpected(
          std::format("{}.schema_version must be {}, {}, or at least {} for {}",
                      where, step->version.from, step->version.to - 1,
                      step->version.to, step->version.name));
    }
    return std::unexpected(
        std::format("{}.schema_version must be {} or at least {} for {}", where,
                    step->version.from, step->version.to, step->version.name));
  }
  if (previous_named) {
    payload["schema_version"] = step->version.to;
    return PayloadUpgrade{.numbered_header = std::nullopt, .changed = true};
  }
  ModelHeader header;
  if (!step->weapon) {
    const auto colored = payload.find("colored");
    if (colored == payload.end() || !colored->is_boolean()) {
      return std::unexpected(
          std::format("{}.colored must be true or false", where));
    }
    header.colored = colored->get<bool>();
  }
  auto counts =
      LegacyHalfwords<Content::kShpPartCount>(payload, "polygon_counts", where);
  if (!counts) return std::unexpected(counts.error());
  auto ranges = LegacyHalfwords<Content::kShpLimbRangeCount>(
      payload, "limb_ranges", where);
  if (!ranges) return std::unexpected(ranges.error());
  header.counts = *counts;
  Json named = NamedPayload(payload, *step, *counts, *ranges);
  Content::ShpModel model;
  auto read = ReadUpgradingModelHeader(named, where, model);
  if (!read) return std::unexpected(read.error());
  if (*read != *counts || model.limb_ranges != *ranges) {
    return std::unexpected(
        std::format("{} does not read back from its named form", where));
  }
  payload = std::move(named);
  return PayloadUpgrade{.numbered_header = header, .changed = true};
}

template <std::size_t N>
Result<void> AddSequenceBankReferences(
    const Json& layout, std::string_view lba_key, std::string_view size_key,
    const std::string& where, std::span<const Content::DataStore::Entry> files,
    std::array<std::optional<std::string>, N>& references) {
  const auto lbas = layout.find(std::string(lba_key));
  const auto sizes = layout.find(std::string(size_key));
  const std::string lba_where = std::format("{}.{}", where, lba_key);
  const std::string size_where = std::format("{}.{}", where, size_key);
  if (lbas == layout.end() || !lbas->is_array() || lbas->size() != N) {
    return std::unexpected(
        std::format("{} must be an array of {} LBAs", lba_where, N));
  }
  if (sizes == layout.end() || !sizes->is_array() || sizes->size() != N) {
    return std::unexpected(
        std::format("{} must be an array of {} byte sizes", size_where, N));
  }
  for (std::size_t index = 0; index < N; ++index) {
    const std::string at = std::format("{}[{}]", lba_where, index);
    auto lba = AuthoringNumber((*lbas)[index], kOrderMax, at);
    if (!lba) return std::unexpected(lba.error());
    auto size = AuthoringNumber((*sizes)[index], kOrderMax,
                                std::format("{}[{}]", size_where, index));
    if (!size) return std::unexpected(size.error());
    const std::uint32_t sectors = static_cast<std::uint32_t>(*size) >> 11;
    if (sectors == 0) continue;
    const auto file =
        std::ranges::lower_bound(files, static_cast<std::uint32_t>(*lba), {},
                                 &Content::DataStore::Entry::lba);
    if (file == files.end() || file->lba != *lba ||
        !file->path.ends_with(Content::kSeqExtension) ||
        file->SectorCount() != sectors) {
      return std::unexpected(std::format(
          "{} names {} sectors at LBA {}, which is no SEQ files.tsv lists", at,
          sectors, *lba));
    }
    auto id = SeqAnimationIdForDiscPath(file->path);
    if (!id) return std::unexpected(id.error());
    references.at(index) = std::move(*id);
  }
  return {};
}

Result<void> UpgradeSequenceBanks(
    Json& payload, std::span<const Content::DataStore::Entry> files,
    const std::string& where, bool map_layout_references) {
  const auto layout = payload.find("layout");
  if (layout == payload.end() || !layout->is_object()) {
    return std::unexpected(std::format("{}.layout must be an object", where));
  }
  auto sequences = payload.find("sequences");
  if (sequences == payload.end() || !sequences->is_array()) {
    return std::unexpected(std::format("{}.sequences must be an array", where));
  }
  Json named = Json::array();
  std::set<std::string, std::less<>> known;
  for (std::size_t index = 0; index < sequences->size(); ++index) {
    Json& animation = (*sequences)[index];
    const std::string item = std::format("{}.sequences[{}]", where, index);
    if (!animation.is_object()) {
      return std::unexpected(
          std::format("{} must be an animation object", item));
    }
    const auto source = animation.find("source");
    if (source == animation.end() || !source->is_string()) {
      return std::unexpected(std::format("{}.source must be a string", item));
    }
    auto id = SeqAnimationIdForDiscPath(source->get_ref<const std::string&>());
    if (!id) return std::unexpected(id.error());
    if (!known.insert(*id).second) {
      return std::unexpected(
          std::format("{}.source duplicates a sequence bank ID", item));
    }
    Json bank = Json::object();
    bank["id"] = *id;
    bank["animation"] = std::move(animation);
    named.push_back(std::move(bank));
  }

  Content::ShpSequenceBankReferences references;
  if (map_layout_references) {
    if (auto added = AddSequenceBankReferences(*layout, "battle_sequence_lbas",
                                               "battle_sequence_sizes", where,
                                               files, references.battle);
        !added) {
      return added;
    }
    if (auto added = AddSequenceBankReferences(*layout, "special_sequence_lbas",
                                               "special_sequence_sizes", where,
                                               files, references.special);
        !added) {
      return added;
    }
  }
  const auto check = [&](const auto& slots,
                         std::string_view kind) -> Result<void> {
    for (std::size_t index = 0; index < slots.size(); ++index) {
      if (slots[index] && !known.contains(*slots[index])) {
        return std::unexpected(std::format(
            "{}.sequence_bank_ids.{}[{}] has no owned sequence definition "
            "\"{}\"",
            where, kind, index, *slots[index]));
      }
    }
    return {};
  };
  if (auto valid = check(references.battle, "battle"); !valid) {
    return valid;
  }
  if (auto valid = check(references.special, "special"); !valid) {
    return valid;
  }
  const auto json_ids = [](const auto& slots) {
    Json list = Json::array();
    for (const auto& id : slots) {
      list.push_back(id ? Json(*id) : Json(nullptr));
    }
    return list;
  };
  payload["sequences"] = std::move(named);
  payload["sequence_bank_ids"] = {{"battle", json_ids(references.battle)},
                                  {"special", json_ids(references.special)}};
  return {};
}

Result<Content::ShpPolygonEntry> LegacyEntryOf(const Json& json,
                                               const std::string& where) {
  // [ordinal, corners, flags, extra]
  constexpr std::array<std::int64_t, 4> kMaxima{
      kOrderMax, Content::kShpMaxCorners, kByteMax, kByteMax};
  if (!json.is_array() || json.size() != kMaxima.size()) {
    return std::unexpected(
        std::format("{} must be [ordinal, corners, flags, extra]", where));
  }
  std::array<std::int64_t, kMaxima.size()> values{};
  for (std::size_t index = 0; index < values.size(); ++index) {
    auto number = AuthoringNumber(json[index], kMaxima.at(index),
                                  std::format("{}[{}]", where, index));
    if (!number) return std::unexpected(number.error());
    values.at(index) = *number;
  }
  const auto [order, corners, flags, extra] = values;
  return Content::ShpPolygonEntry{.order = static_cast<std::size_t>(order),
                                  .corners = static_cast<std::uint8_t>(corners),
                                  .flags = static_cast<std::uint8_t>(flags),
                                  .extra = static_cast<std::uint8_t>(extra)};
}

// The member `key` of `object`, or null when `object` is no object or lacks
// it.
Json* Member(Json& object, std::string_view key) {
  if (!object.is_object()) return nullptr;
  const auto found = object.find(std::string(key));
  return found == object.end() ? nullptr : &*found;
}

class PolygonNamer {
 public:
  PolygonNamer(const ModelHeader& header, ModelAuthoringReport& report)
      : header_(header), report_(report) {}

  // Names the polygon entries of every primitive of every mesh of `gltf`.
  Result<void> NameMeshes(Json& gltf, const std::string& where) {
    const auto meshes = gltf.find("meshes");
    if (meshes == gltf.end() || !meshes->is_array()) {
      return std::unexpected(std::format("{}.meshes must be an array", where));
    }
    for (std::size_t mesh = 0; mesh < meshes->size(); ++mesh) {
      const std::string at =
          std::format("{}.meshes[{}].primitives", where, mesh);
      Json& object = (*meshes)[mesh];
      const auto primitives =
          object.is_object() ? object.find("primitives") : object.end();
      if (primitives == object.end() || !primitives->is_array()) {
        return std::unexpected(std::format("{} must be an array", at));
      }
      for (std::size_t index = 0; index < primitives->size(); ++index) {
        if (auto named = NamePrimitive((*primitives)[index],
                                       std::format("{}[{}]", at, index));
            !named) {
          return named;
        }
      }
    }
    return {};
  }

 private:
  Result<void> NamePrimitive(Json& primitive, const std::string& where) {
    const std::string at =
        std::format("{}.extras.{}.{}", where, Content::kShpExtrasKey,
                    Content::kShpPolygonsKey);
    Json* polygons = Member(primitive, "extras");
    polygons = polygons == nullptr ? nullptr
                                   : Member(*polygons, Content::kShpExtrasKey);
    polygons = polygons == nullptr
                   ? nullptr
                   : Member(*polygons, Content::kShpPolygonsKey);
    if (polygons == nullptr || !polygons->is_array()) {
      return std::unexpected(std::format("{} must be an array", at));
    }
    for (std::size_t index = 0; index < polygons->size(); ++index) {
      if (auto named =
              NameEntry((*polygons)[index], std::format("{}[{}]", at, index));
          !named) {
        return named;
      }
    }
    return {};
  }

  Result<void> NameEntry(Json& json, const std::string& where) {
    auto entry = LegacyEntryOf(json, where);
    if (!entry) return std::unexpected(entry.error());
    auto named =
        Content::ShpPolygonEntryJson(*entry, header_.counts, header_.colored);
    if (!named) {
      return std::unexpected(std::format("{}: {}", where, named.error()));
    }
    auto back = Content::ShpPolygonEntryOf(*named, where, header_.counts,
                                           header_.colored);
    if (!back) return std::unexpected(back.error());
    if (*back != *entry) {
      return std::unexpected(
          std::format("{} does not read back from its named form", where));
    }
    json = std::move(*named);
    ++report_.polygons;
    return {};
  }

  const ModelHeader& header_;
  ModelAuthoringReport& report_;
};

// flags_<two hex digits>[_<variant>] as the style name the digits' primitive
// flags have (Content::ShpMaterialName), keeping the variant; nothing for
// other names.
std::optional<std::string> NamedMaterial(std::string_view legacy) {
  if (!legacy.starts_with(kLegacyMaterialPrefix)) return std::nullopt;
  const std::string_view rest = legacy.substr(kLegacyMaterialPrefix.size());
  if (rest.size() < kLegacyMaterialDigits) return std::nullopt;
  const std::string_view digits = rest.substr(0, kLegacyMaterialDigits);
  const std::string_view variant = rest.substr(kLegacyMaterialDigits);
  if (!variant.empty() && !variant.starts_with('_')) return std::nullopt;
  unsigned flags = 0;
  const auto [end, error] = std::from_chars(
      digits.data(), digits.data() + digits.size(), flags, kHexBase);
  if (error != std::errc() || end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  return Content::ShpMaterialName(
             static_cast<std::uint8_t>(flags & Content::kShpPrimitiveFlags)) +
         std::string(variant);
}

void NameMaterials(Json& gltf) {
  const auto materials = gltf.find("materials");
  if (materials == gltf.end() || !materials->is_array()) return;
  for (Json& material : *materials) {
    if (!material.is_object()) continue;
    const auto name = material.find("name");
    if (name == material.end() || !name->is_string()) continue;
    if (auto named = NamedMaterial(name->get_ref<const std::string&>())) {
      *name = std::move(*named);
    }
  }
}

Json* PayloadOf(Json& gltf) {
  Json* asset = Member(gltf, "asset");
  Json* extras = asset == nullptr ? nullptr : Member(*asset, "extras");
  return extras == nullptr ? nullptr : Member(*extras, Content::kShpExtrasKey);
}

// Moves the model `gltf` holds to its current version; whether it did.
Result<bool> UpgradeModel(Json& gltf, const std::string& file,
                          ModelAuthoringReport& report,
                          std::span<const Content::DataStore::Entry> files) {
  Json* payload = PayloadOf(gltf);
  const std::string where =
      std::format("{}.asset.extras.{}", file, Content::kShpExtrasKey);
  if (payload == nullptr || !payload->is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  auto header = UpgradePayload(*payload, where);
  if (!header) return std::unexpected(header.error());
  if (!header->changed) return false;
  if (header->numbered_header) {
    PolygonNamer namer(*header->numbered_header, report);
    if (auto named = namer.NameMeshes(gltf, file); !named) {
      return std::unexpected(named.error());
    }
    NameMaterials(gltf);
  }
  const auto schema = payload->find("schema");
  if (schema != payload->end() && schema->is_string() &&
      schema->get_ref<const std::string&>() == Content::kShpModelSchema) {
    // ZUD bodies preserve the layout but do not own OBJ sequence banks.
    const auto source = payload->find("source");
    const bool shp_source =
        source != payload->end() && source->is_string() &&
        source->get_ref<const std::string&>().ends_with(Content::kShpExtension);
    if (auto banks = UpgradeSequenceBanks(*payload, files, where, shp_source);
        !banks) {
      return std::unexpected(banks.error());
    }
  }
  ++report.models;
  return true;
}

bool IsGltfFile(std::string_view file) {
  return file.ends_with(Content::kGltfSuffix);
}

// --- The readable payload.

template <std::size_t N>
Result<void> ReadByteBankIds(const Json& ids, std::string_view kind,
                             const std::string& where,
                             std::array<std::optional<std::string>, N>& out) {
  const std::string at = std::format("{}.{}", where, kind);
  const auto list = ids.find(std::string(kind));
  if (list == ids.end() || !list->is_array() || list->size() != N) {
    return std::unexpected(
        std::format("{} must be an array of {} IDs or nulls", at, N));
  }
  for (std::size_t index = 0; index < N; ++index) {
    const Json& id = (*list)[index];
    if (id.is_null()) continue;
    if (!id.is_string()) {
      return std::unexpected(
          std::format("{}[{}] must be a bank ID or null", at, index));
    }
    out.at(index) = id.get<std::string>();
  }
  return {};
}

Result<Content::ShpSequenceBankReferences> ByteBankIdsOf(
    const Json& payload, const std::string& where) {
  const std::string at = where + ".sequence_bank_ids";
  const auto ids = payload.find("sequence_bank_ids");
  if (ids == payload.end() || !ids->is_object() || ids->size() != 2) {
    return std::unexpected(std::format("{} must hold battle and special", at));
  }
  Content::ShpSequenceBankReferences banks;
  if (auto read = ReadByteBankIds(*ids, "battle", at, banks.battle); !read) {
    return std::unexpected(read.error());
  }
  if (auto read = ReadByteBankIds(*ids, "special", at, banks.special); !read) {
    return std::unexpected(read.error());
  }
  return banks;
}

Result<Content::ShpLayout> ByteLayoutOf(const Json& payload,
                                        const std::string& where) {
  const auto layout = payload.find("layout");
  if (layout == payload.end() || !layout->is_object()) {
    return std::unexpected(std::format("{}.layout must be an object", where));
  }
  Json renamed = Json::object();
  for (auto member = layout->begin(); member != layout->end(); ++member) {
    std::string key = member.key();
    for (const auto& [from, to] : kRenamedLayoutMembers) {
      if (key == from) key = to;
    }
    renamed[key] = member.value();
  }
  auto native = Content::ShpLayoutOf(renamed);
  if (!native) {
    return std::unexpected(std::format("{}.{}", where, native.error()));
  }
  return *native;
}

Result<Json> ReadableTexture(const Json& payload, const std::string& where) {
  const std::string at = where + ".texture";
  const auto texture = payload.find("texture");
  if (texture == payload.end() || !texture->is_object()) {
    return std::unexpected(std::format("{} must be an object", at));
  }
  const Content::JsonMembers members(*texture, at);
  if (members.Find("image") != nullptr) {
    if (auto only = members.Only({"image", "palette_words"}); !only) {
      return std::unexpected(only.error());
    }
    auto image = members.Get("image");
    auto words = members.Get("palette_words");
    if (!image || !words) {
      return std::unexpected(image ? words.error() : image.error());
    }
    return Json{{"image", **image}, {"palette_row_colors", **words}};
  }
  if (auto only = members.Only({"lender", "uv_scale"}); !only) {
    return std::unexpected(only.error());
  }
  auto lender =
      members.Integer("lender", std::numeric_limits<std::int32_t>::min(),
                      std::numeric_limits<std::int32_t>::max());
  if (!lender) return std::unexpected(lender.error());
  auto model =
      ShpModelIdForDiscPath(ShpLenderPath(static_cast<std::int32_t>(*lender)));
  if (!model) {
    return std::unexpected(
        std::format("{}: {}", members.Where("lender"), model.error()));
  }
  auto scale = members.Get("uv_scale");
  if (!scale) return std::unexpected(scale.error());
  return Json{
      {"lender", *model}, {"legacy_lender", *lender}, {"uv_scale", **scale}};
}

// `payload` (vs.shp-model at kByteLayoutShpVersion) in the readable form,
// with its members in the order the writer gives them
// (Content::ShpModelPayload).
Result<Json> ReadableShpPayload(const Json& payload, const std::string& where) {
  auto layout = ByteLayoutOf(payload, where);
  if (!layout) return std::unexpected(layout.error());
  auto banks = ByteBankIdsOf(payload, where);
  if (!banks) return std::unexpected(banks.error());
  auto texture = ReadableTexture(payload, where);
  if (!texture) return std::unexpected(texture.error());
  std::uint32_t sequence_word = Content::ShpFile{}.sequence_word;
  if (const auto word = payload.find("sequence_word"); word != payload.end()) {
    auto value = AuthoringNumber(*word, kOrderMax, where + ".sequence_word");
    if (!value) return std::unexpected(value.error());
    sequence_word = static_cast<std::uint32_t>(*value);
  }
  Json readable = Json::object();
  for (auto member = payload.begin(); member != payload.end(); ++member) {
    const std::string& key = member.key();
    if (key == "schema_version") {
      const auto sound = payload.find("sound");
      readable[key] = sound != payload.end() && sound->is_string()
                          ? Content::kShpModelSchemaVersion
                          : kSoundViewSchema;
    } else if (key == "layout") {
      readable[key] = Content::ShpLayoutPayloadJson(*layout);
    } else if (key == "bones") {
      auto bones = CurrentModelBones(member.value(), where + ".bones");
      if (!bones) return std::unexpected(bones.error());
      readable[key] = std::move(*bones);
    } else if (key == "texture") {
      readable[key] = *texture;
    } else if (key != "sequence_word" && key != "sequence_bank_ids") {
      readable[key] = member.value();
    }
  }
  readable["sequence_slots"] = Content::ShpSequenceSlotsJson(*banks, *layout);
  if (sequence_word != Content::ShpFile{}.sequence_word) {
    readable["unread"] = Json{{"sequence_word", sequence_word}};
  }
  auto back = Content::ShpLayoutSlotsOf(readable["layout"],
                                        readable["sequence_slots"], where);
  if (!back) return std::unexpected(back.error());
  if (back->layout != *layout || back->banks != *banks) {
    return std::unexpected(std::format(
        "{}.layout and sequence_slots do not read back as its layout and "
        "sequence_bank_ids",
        where));
  }
  return readable;
}

// `rotations`, each {x, y, z, reserved6} as kStoredPadWepSchemaVersion and
// earlier wrote them, in the readable form.
Result<Json> ReadableRotations(const Json& rotations,
                               const std::string& where) {
  if (!rotations.is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  constexpr std::int64_t kMin = std::numeric_limits<std::int16_t>::min();
  constexpr std::int64_t kMax = std::numeric_limits<std::int16_t>::max();
  std::vector<Content::WepBoneRotation> read(rotations.size());
  for (std::size_t bone = 0; bone < rotations.size(); ++bone) {
    const Content::JsonMembers members(rotations[bone],
                                       std::format("{}[{}]", where, bone));
    if (auto only = members.Only({"x", "y", "z", "reserved6"}); !only) {
      return std::unexpected(only.error());
    }
    Content::WepBoneRotation& rotation = read[bone];
    for (const auto& [key, out] :
         {std::pair{"x", &rotation.x}, std::pair{"y", &rotation.y},
          std::pair{"z", &rotation.z},
          std::pair{"reserved6", &rotation.reserved6}}) {
      auto value = members.Integer(key, kMin, kMax);
      if (!value) return std::unexpected(value.error());
      *out = static_cast<std::int16_t>(*value);
    }
  }
  return Content::WepBoneRotationsJson(read);
}

// `payload` (vs.wep-model at kByteLayoutWepVersion) in the readable form.
Result<Json> ReadableWepPayload(const Json& payload, const std::string& where) {
  auto texture = ReadableTexture(payload, where);
  if (!texture) return std::unexpected(texture.error());
  Json readable = Json::object();
  for (auto member = payload.begin(); member != payload.end(); ++member) {
    const std::string& key = member.key();
    if (key == "schema_version") {
      readable[key] = Content::kWepModelSchemaVersion;
    } else if (key == "bones") {
      auto bones = CurrentModelBones(member.value(), where + ".bones");
      if (!bones) return std::unexpected(bones.error());
      readable[key] = std::move(*bones);
    } else if (key == "texture") {
      readable[key] = *texture;
    } else if (key == "bone_rotations") {
      auto rotations = ReadableRotations(member.value(), where + "." + key);
      if (!rotations) return std::unexpected(rotations.error());
      readable[key] = std::move(*rotations);
    } else {
      readable[key] = member.value();
    }
  }
  return readable;
}

// Moves the pad halfword of each rotation of a weapon payload at
// kStoredPadWepSchemaVersion under "unread".
Result<bool> UpgradeStoredPad(Json& payload, const std::string& where) {
  const auto rotations = payload.find("bone_rotations");
  if (rotations == payload.end()) {
    return std::unexpected(std::format("{}.bone_rotations is missing", where));
  }
  auto readable = ReadableRotations(*rotations, where + ".bone_rotations");
  if (!readable) return std::unexpected(readable.error());
  *rotations = std::move(*readable);
  payload["schema_version"] = Content::kWepModelSchemaVersion;
  return true;
}

// Moves the model `gltf` holds from the byte layout to the readable form;
// whether it did.
Result<bool> UpgradeReadable(Json& gltf, const std::string& file,
                             ModelAuthoringReport& report) {
  Json* payload = PayloadOf(gltf);
  const std::string where =
      std::format("{}.asset.extras.{}", file, Content::kShpExtrasKey);
  if (payload == nullptr || !payload->is_object()) {
    return std::unexpected(std::format("{} must be an object", where));
  }
  const auto schema = payload->find("schema");
  const std::string name = schema != payload->end() && schema->is_string()
                               ? schema->get<std::string>()
                               : std::string();
  const bool shp = name == Content::kShpModelSchema;
  const bool wep = name == Content::kWepModelSchema;
  if (!shp && !wep) {
    return std::unexpected(std::format("{} is no {} or {} payload", where,
                                       Content::kShpModelSchema,
                                       Content::kWepModelSchema));
  }
  const std::int64_t byte_form =
      shp ? kByteLayoutShpVersion : kByteLayoutWepVersion;
  const std::int64_t current =
      shp ? Content::kShpModelSchemaVersion : Content::kWepModelSchemaVersion;
  const auto version = payload->find("schema_version");
  const std::optional<std::int64_t> number =
      version == payload->end() ? std::nullopt
                                : Content::JsonWholeNumber(*version);
  if (number == current || (shp && number == kSoundViewSchema)) return false;
  if (wep && number == kStoredPadWepSchemaVersion) {
    ++report.readable;
    return UpgradeStoredPad(*payload, where);
  }
  if (number != byte_form) {
    return std::unexpected(
        std::format("{}.schema_version must be {} or {} for {}", where,
                    byte_form, current, name));
  }
  auto readable = shp ? ReadableShpPayload(*payload, where)
                      : ReadableWepPayload(*payload, where);
  if (!readable) return std::unexpected(readable.error());
  Content::ShpModel model;
  if (auto header = Content::ReadShpModelHeader(
          Content::JsonMembers(*readable, where), model);
      !header) {
    return std::unexpected(header.error());
  }
  *payload = std::move(*readable);
  ++report.readable;
  return true;
}

bool UsesView(const Json& value, std::size_t index) {
  if (!value.is_structured()) return false;
  if (value.is_object()) {
    const auto view = value.find("bufferView");
    if (view != value.end() && *view == index) return true;
  }
  for (const Json& child : value) {
    if (UsesView(child, index)) return true;
  }
  return false;
}

// The old writer appended a dedicated, aligned view after all geometry.
// Refuse non-exclusive or rearranged views instead of dropping authored data.
Result<std::vector<Content::ImageFile>> DetachSound(
    Content::ModelGltfFile& gltf, Json& sound, std::string_view model_id) {
  const auto index = Content::JsonWholeNumber(sound);
  if (!index || *index < 0 || gltf.views.empty() ||
      !std::cmp_equal(*index, gltf.views.size() - 1) ||
      UsesView(gltf.json, gltf.views.size() - 1)) {
    return std::unexpected(gltf.name + ": sound must own the last buffer view");
  }
  const auto view = gltf.views.back();
  auto& views = gltf.json.at("bufferViews");
  if (view.stride != 0 || view.length == 0 ||
      view.offset + view.length != gltf.buffer.size() ||
      views.back().contains("target")) {
    return std::unexpected(gltf.name + ": invalid trailing sound view");
  }
  std::size_t end = 0;
  for (const auto& other : std::span(gltf.views).first(gltf.views.size() - 1)) {
    end = std::max(end, other.offset + other.length);
  }
  if (end > view.offset) {
    return std::unexpected(gltf.name + ": sound overlaps another buffer view");
  }
  const auto bytes = std::span(gltf.buffer).subspan(view.offset);
  const auto id = Content::ShpSoundId(model_id);
  auto files =
      Content::EncodeEmbeddedAudio(bytes, Content::SequenceSource::kBank, id);
  if (!files) return std::unexpected(gltf.name + ": " + files.error());
  const auto read = Content::FileListReader(*files);
  auto audio = Content::ReadEmbeddedAudio(read, id);
  if (!audio) return std::unexpected(audio.error());
  auto rebuilt = Content::RebuildEmbeddedAudio(read, *audio);
  if (!rebuilt || !std::ranges::equal(*rebuilt, bytes)) {
    return std::unexpected(gltf.name + ": sound does not rebuild exactly");
  }
  // Remove only the alignment padding the previous writer inserted.
  const auto gap = std::span(gltf.buffer).subspan(end, view.offset - end);
  const bool padding =
      gap.size() < 4 && view.offset % 4 == 0 &&
      std::ranges::all_of(
          gap, [](std::byte byte) { return byte == std::byte{}; });
  gltf.buffer.resize(padding ? end : view.offset);
  views.erase(views.end() - 1);
  gltf.json.at("buffers").front().at("byteLength") = gltf.buffer.size();
  sound = id;
  return files;
}

bool ListsFile(const Content::ConversionOutput& output,
               const std::string& file) {
  return std::ranges::find(output.files, file) != output.files.end();
}

Result<void> CheckModelOwners(const Content::ConversionManifest& manifest,
                              const Content::ConversionOutput& output,
                              const std::string& file) {
  if (!ListsFile(output, file)) {
    return std::unexpected(output.id + ": missing model registration " + file);
  }
  for (const auto& owner : manifest.outputs) {
    if (owner.id == output.id || !ListsFile(owner, file)) continue;
    if (owner.converter != Content::kSeqAnimationConverterName ||
        output.converter != Content::kShpModelConverterName ||
        std::ranges::none_of(owner.dependencies, [&](const auto& dependency) {
          return dependency.source == output.source &&
                 dependency.source_sha256 == output.source_sha256;
        })) {
      return std::unexpected(file + ": also owned by " + owner.id);
    }
  }
  return {};
}

Result<void> CheckModelInputs(const Content::ConversionOutput& output,
                              SourceHashes& hashes) {
  const auto check = [&](const std::string& path,
                         const std::string& expected) -> Result<void> {
    auto actual = hashes.Of(path);
    if (!actual) return std::unexpected(actual.error());
    if (*actual != expected) {
      return std::unexpected(path + ": model input changed before upgrade");
    }
    return {};
  };
  auto source = check(output.source, output.source_sha256);
  if (!source) return source;
  for (const auto& dependency : output.dependencies) {
    auto valid = check(dependency.source, dependency.source_sha256);
    if (!valid) return valid;
  }
  return {};
}

Result<void> UpgradeBodySound(const fs::path& root, SourceHashes& hashes,
                              const Content::ConversionManifest& manifest,
                              Content::ConversionOutput& output,
                              std::vector<Content::ImageFile>& pending) {
  const bool own = output.converter == Content::kZudArchetypeConverterName;
  const auto count = std::ranges::count_if(output.files, IsGltfFile);
  if (own && count == 0) return {};
  if (count != 1) return std::unexpected(output.id + ": expected one model");
  if (auto valid = CheckModelInputs(output, hashes); !valid) {
    return valid;
  }
  const std::string_view directory =
      own ? Content::kArchetypeDirectory : Content::kShpModelDirectory;
  const auto stem = ModelFileStem(output.id);
  const auto file = std::format("{}/{}.gltf", directory, stem);
  const auto bin = std::format("{}/{}.bin", directory, stem);
  for (const auto& path : {file, bin}) {
    auto valid = CheckModelOwners(manifest, output, path);
    if (!valid) return valid;
  }
  const auto read = Content::DirectoryFileReader(root);
  std::vector<Content::ImageFile> changed;
  std::size_t buffer_bytes = 0;
  const auto local = [&](const std::string& name) -> Content::ImageFileBytes {
    const auto path = Content::ShpModelFilePath(directory, name);
    if (!ListsFile(output, path)) return std::nullopt;
    if (auto replacement = Content::FileListReader(changed)(path)) {
      return replacement;
    }
    auto bytes = read(path);
    if (bytes && path == bin) buffer_bytes = bytes->size();
    return bytes;
  };
  auto gltf = Content::ReadModelGltf(stem, local);
  if (!gltf) return std::unexpected(gltf.error());
  auto members = Content::ModelGltfPayload(*gltf);
  if (!members) return std::unexpected(members.error());
  Json* payload = PayloadOf(gltf->json);
  if (!payload || !payload->is_object() || !payload->contains("sound")) {
    return std::unexpected(file + ": missing model sound");
  }
  const auto id = own ? "model." + output.id : output.id;
  const bool current =
      payload->contains("schema_version") &&
      payload->at("schema_version") == Content::kShpModelSchemaVersion;
  auto identity = Content::ReadModelIdentity(
      *members, Content::kShpModelSchema,
      current ? Content::kShpModelSchemaVersion : kSoundViewSchema,
      "a character model");
  if (!identity) return std::unexpected(identity.error());
  if (identity->id != id || identity->source != output.source ||
      identity->source_sha256 != output.source_sha256) {
    return std::unexpected(file + ": mismatched model identity or provenance");
  }
  if (!current) {
    auto& sound = payload->at("sound");
    if (!sound.is_null()) {
      if (buffer_bytes != gltf->buffer.size()) {
        return std::unexpected(bin + ": unclaimed bytes after the sound view");
      }
      auto audio = DetachSound(*gltf, sound, id);
      if (!audio) return std::unexpected(audio.error());
      auto owner = output;
      owner.files.clear();
      for (const auto& score : *audio) owner.files.push_back(score.name);
      auto owned = CheckAuthoringOwnership(manifest, root, owner, false);
      if (!owned) return owned;
      for (auto& score : *audio) {
        if (ListsFile(output, score.name)) {
          return std::unexpected(file + ": sound file already registered");
        }
        output.files.push_back(score.name);
        changed.push_back(std::move(score));
      }
      changed.push_back({.name = bin, .bytes = std::move(gltf->buffer)});
    }
    payload->at("schema_version") = Content::kShpModelSchemaVersion;
    const auto text = Content::FormatJsonText(gltf->json) + "\n";
    const auto bytes = std::as_bytes(std::span(text));
    changed.push_back({.name = file, .bytes = {bytes.begin(), bytes.end()}});
  }
  auto model = Content::DecodeShpModelFiles(stem, local);
  if (!model) return std::unexpected(file + ": " + model.error());
  if (model->sound_sequence &&
      !ListsFile(output,
                 Content::EmbeddedAudioImportPath(model->sound_sequence->id))) {
    return std::unexpected(file + ": missing sound import registration");
  }
  std::ranges::move(changed, std::back_inserter(pending));
  return {};
}

}  // namespace

Result<std::size_t> UpgradeModelSounds(
    const fs::path& root, const Content::ConversionManifest& manifest) {
  std::vector<ConverterBatch> batches;
  std::vector<Content::ImageFile> pending;
  SourceHashes hashes(root);
  constexpr std::array versions{
      VersionStep{.name = Content::kShpModelConverterName,
                  .from = kSoundViewShpVersion,
                  .to = Content::kShpModelConverterVersion},
      VersionStep{.name = Content::kZudArchetypeConverterName,
                  .from = kSoundViewZudVersion,
                  .to = Content::kZudArchetypeConverterVersion}};
  for (const auto& step : versions) {
    auto found = manifest.converters.find(step.name);
    if (found == manifest.converters.end() || found->second != step.from) {
      continue;
    }
    auto batch = StartBatch(manifest, step.name, step.to, false);
    for (const auto& output : manifest.outputs) {
      if (output.converter != step.name) continue;
      auto& upgraded = batch.outputs.emplace_back(output);
      if (!output.alias_of.empty()) continue;
      auto valid = UpgradeBodySound(root, hashes, manifest, upgraded, pending);
      if (!valid) return std::unexpected(valid.error());
    }
    batches.push_back(std::move(batch));
  }
  if (batches.empty()) return 0;
  std::vector<OutputBytes> files;
  for (const auto& file : pending) {
    files.push_back({.name = file.name, .bytes = file.bytes});
  }
  auto published = PublishPreparedBatches(root, manifest, batches, files);
  if (!published) return std::unexpected(published.error());
  return pending.size();
}

std::expected<Content::ShpPolygonCounts, std::string> ReadUpgradingModelHeader(
    const Json& payload, const std::string& where, Content::ShpModel& model) {
  Json header = Json::object();
  for (const std::string_view key :
       {"polygon_counts", "body_part_polygons", "bones"}) {
    const auto found = payload.find(std::string(key));
    if (found != payload.end()) header[std::string(key)] = *found;
  }
  if (const auto bones = header.find("bones"); bones != header.end()) {
    auto current = CurrentModelBones(*bones, where + ".bones");
    if (!current) return std::unexpected(current.error());
    *bones = std::move(*current);
  }
  return Content::ReadShpModelHeader(Content::JsonMembers(header, where),
                                     model);
}

std::expected<ModelAuthoringReport, std::string> UpgradeModelAuthoring(
    const fs::path& root) {
  ModelAuthoringReport report;
  auto files = Content::DataStore::LoadManifest(root);
  if (!files) return std::unexpected(files.error());
  auto written = UpgradeConverterOutputs(
      root, kConverters, IsGltfFile, [&](const std::string& file, Json& json) {
        return UpgradeModel(json, file, report, *files);
      });
  if (!written) return std::unexpected(written.error());
  report.written = *written;
  auto motion = UpgradeMotionAuthoring(root);
  if (!motion) return std::unexpected(motion.error());
  report.motion_documents = motion->documents;
  report.written += motion->written;
  auto readable =
      UpgradeConverterOutputs(root, kReadableConverters, IsGltfFile,
                              [&](const std::string& file, Json& json) {
                                return UpgradeReadable(json, file, report);
                              });
  if (!readable) return std::unexpected(readable.error());
  report.written += *readable;
  auto named = UpgradeModelIds(root);
  if (!named) return std::unexpected(named.error());
  report.named = named->renamed;
  report.written += named->written;
  auto padded =
      UpgradeConverterOutputs(root, kPadConverters, IsGltfFile,
                              [&](const std::string& file, Json& json) {
                                return UpgradeReadable(json, file, report);
                              });
  if (!padded) return std::unexpected(padded.error());
  report.written += *padded;
  auto gimmicks = UpgradeGimmickAuthoring(root);
  if (!gimmicks) return std::unexpected(gimmicks.error());
  report.motion_documents += gimmicks->documents;
  report.written += gimmicks->written;
  auto archetypes = UpgradeModelIds(root);
  if (!archetypes) return std::unexpected(archetypes.error());
  report.named += archetypes->renamed;
  report.written += archetypes->written;
  const auto shapes = UpgradeWeaponShapeIds(root);
  if (!shapes) return std::unexpected(shapes.error());
  report.written += *shapes;
  const auto roles = UpgradeActorRoles(root);
  if (!roles) return std::unexpected(roles.error());
  report.written += *roles;
  const auto loadouts = UpgradeArchetypeRoles(root);
  if (!loadouts) return std::unexpected(loadouts.error());
  report.written += *loadouts;
  return report;
}

}  // namespace VS::Extract
