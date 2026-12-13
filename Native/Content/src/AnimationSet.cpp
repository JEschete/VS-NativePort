// The vs.animation-set JSON form of an ESQ animation set (AnimationSet.hpp).
#include "Content/AnimationSet.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ActorAnimation.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/EsqFile.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;

// What a document holds: version 5 binds by selector and has no skeleton
// contracts, version 6 adds them, and the current version binds explicit
// actor models.
enum class SetForm : std::uint8_t { kTextureRegions, kSkeletons, kCurrent };
constexpr std::uint32_t kTextureRegionVersion = 5;
constexpr std::uint32_t kSkeletonVersion = 6;

std::uint32_t VersionOf(SetForm form) {
  switch (form) {
    case SetForm::kTextureRegions:
      return kTextureRegionVersion;
    case SetForm::kSkeletons:
      return kSkeletonVersion;
    case SetForm::kCurrent:
      break;
  }
  return kAnimationSetSchemaVersion;
}

// No two entries share a source selector; entries authored natively have none.
Result<void> ValidateSelectors(const AnimationSetDocument& document) {
  std::map<std::uint16_t, std::size_t> selectors;
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    const auto& selector = document.entries[index].source_selector;
    if (!selector) continue;
    const auto [earlier, inserted] = selectors.emplace(*selector, index);
    if (!inserted) {
      return std::unexpected(
          std::format("entries[{}].source_selector repeats entries[{}]'s",
                      index, earlier->second));
    }
  }
  return {};
}

// Each entry lists at least one actor model; no model or legacy identity is
// listed twice, so no binding depends on entry order; and each texture region
// names a model.
Result<void> ValidateActorModels(const AnimationSetDocument& document) {
  std::map<std::uint16_t, std::size_t> legacy;
  std::map<std::string, std::size_t, std::less<>> models;
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    const auto& listed = document.entries[index].actor_models;
    if (listed.empty()) {
      return std::unexpected(std::format(
          "entries[{}].actor_models must list at least one actor model",
          index));
    }
    for (std::size_t at = 0; at < listed.size(); ++at) {
      const auto& model = listed[at];
      const auto where = std::format("entries[{}].actor_models[{}]", index, at);
      if (!IsContentId(model.model_id)) {
        return std::unexpected(where + ".model must be a content ID");
      }
      if (const auto [earlier, inserted] =
              legacy.emplace(model.legacy_model_id, index);
          !inserted) {
        return std::unexpected(std::format(
            "{} binds legacy model {}, which entries[{}] already binds", where,
            model.legacy_model_id, earlier->second));
      }
      if (const auto [earlier, inserted] =
              models.emplace(model.model_id, index);
          !inserted) {
        return std::unexpected(
            std::format("{} binds {}, which entries[{}] already binds", where,
                        model.model_id, earlier->second));
      }
      if (model.texture_region && model.texture_region->model_id.empty()) {
        return std::unexpected(where +
                               ".texture_region.model must not be empty");
      }
    }
  }
  return {};
}
Result<void> ValidateSkeleton(const AnimationSkeleton& skeleton,
                              std::size_t bones, const std::string& where) {
  if (skeleton.size() != bones || skeleton.empty()) {
    return std::unexpected(
        std::format("{} must describe exactly {} joints", where, bones));
  }
  for (std::size_t joint = 0; joint < skeleton.size(); ++joint) {
    const auto parent = skeleton[joint];
    if (joint == 0 ? parent.has_value() : !parent || *parent >= joint) {
      return std::unexpected(
          std::format("{}.parent_joints[{}] must be {}", where, joint,
                      joint == 0 ? "null for the root" : "an earlier joint"));
    }
  }
  return {};
}

Result<void> ValidateSkeletons(const AnimationSetDocument& document) {
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    const auto& entry = document.entries[index];
    if (auto valid =
            ValidateSkeleton(entry.skeleton, entry.animation.bones,
                             std::format("entries[{}].skeleton", index));
        !valid) {
      return valid;
    }
  }
  return {};
}

Json SkeletonJson(const AnimationSkeleton& skeleton) {
  Json parents = Json::array();
  for (const auto parent : skeleton) {
    parents.push_back(parent ? Json(*parent) : Json(nullptr));
  }
  return Json{{"parent_joints", std::move(parents)}};
}

Result<AnimationSkeleton> SkeletonOf(const JsonMembers& entry,
                                     std::size_t bones) {
  const auto value = entry.Get("skeleton");
  if (!value) return std::unexpected(value.error());
  const JsonMembers members(**value, entry.Where("skeleton"));
  if (auto only = members.Only({"parent_joints"}); !only) {
    return std::unexpected(only.error());
  }
  const auto parents = members.Get("parent_joints");
  if (!parents) return std::unexpected(parents.error());
  if (!(*parents)->is_array()) {
    return std::unexpected(members.Where("parent_joints") +
                           " must be an array");
  }
  AnimationSkeleton skeleton;
  for (const auto& parent : **parents) {
    if (parent.is_null()) {
      skeleton.emplace_back(std::nullopt);
      continue;
    }
    const auto number = JsonWholeNumber(parent);
    if (!number || !std::in_range<std::uint16_t>(*number)) {
      return std::unexpected(members.Where("parent_joints") +
                             " contains an invalid joint index");
    }
    skeleton.emplace_back(static_cast<std::uint16_t>(*number));
  }
  if (auto valid = ValidateSkeleton(skeleton, bones, entry.Where("skeleton"));
      !valid) {
    return std::unexpected(valid.error());
  }
  return skeleton;
}

Json TextureRegionJson(
    const std::optional<AnimationSetTextureBinding>& texture) {
  return texture ? Json{{"model", texture->model_id},
                        {"origin_y", texture->origin_y}}
                 : Json(nullptr);
}

Json EntryJson(const AnimationSetEntry& entry) {
  Json models = Json::array();
  for (const auto& model : entry.actor_models) {
    models.push_back(
        Json{{"model", model.model_id},
             {"legacy_model_id", model.legacy_model_id},
             {"texture_region", TextureRegionJson(model.texture_region)}});
  }
  Json json = Json::object();
  json["source_selector"] =
      entry.source_selector ? Json(*entry.source_selector) : Json(nullptr);
  json["actor_models"] = std::move(models);
  json["source_texture_row"] = entry.source_texture_row
                                   ? Json(*entry.source_texture_row)
                                   : Json(nullptr);
  json["bones"] = entry.animation.bones;
  json["skeleton"] = SkeletonJson(entry.skeleton);
  json["bank"] = SeqBankJson(entry.animation.bank);
  return json;
}

Result<std::optional<std::uint8_t>> TextureRowOf(const JsonMembers& members) {
  auto value = members.Get("source_texture_row");
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::nullopt;
  auto row = members.Integer("source_texture_row", 0, kEsqMaxTextureRow);
  if (!row) {
    return std::unexpected(
        std::format("{} must be null or a whole number "
                    "from 0 to {}",
                    members.Where("source_texture_row"), kEsqMaxTextureRow));
  }
  return static_cast<std::uint8_t>(*row);
}

Result<std::optional<AnimationSetTextureBinding>> TextureBindingOf(
    const JsonMembers& members) {
  const auto value = members.Get("texture_region");
  if (!value) return std::unexpected(value.error());
  if ((*value)->is_null()) return std::nullopt;
  const JsonMembers binding(**value, members.Where("texture_region"));
  if (const auto only = binding.Only({"model", "origin_y"}); !only) {
    return std::unexpected(only.error());
  }
  auto model = binding.String("model");
  if (!model) return std::unexpected(model.error());
  if (model->empty()) {
    return std::unexpected(binding.Where("model") + " must not be empty");
  }
  const auto origin =
      binding.Unsigned("origin_y", std::numeric_limits<std::uint32_t>::max());
  if (!origin) return std::unexpected(origin.error());
  return AnimationSetTextureBinding{
      .model_id = std::move(*model),
      .origin_y = static_cast<std::uint32_t>(*origin)};
}

// The actor models `entry` lists, with their texture regions.
Result<std::vector<AnimationSetActorModel>> ActorModelsOf(
    const JsonMembers& entry) {
  const auto list = entry.Get("actor_models");
  if (!list) return std::unexpected(list.error());
  const std::string where = entry.Where("actor_models");
  if (!(*list)->is_array() || (*list)->empty()) {
    return std::unexpected(where + " must be an array of at least one model");
  }
  std::vector<AnimationSetActorModel> models;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const JsonMembers members((**list)[index],
                              std::format("{}[{}]", where, index));
    if (auto only =
            members.Only({"model", "legacy_model_id", "texture_region"});
        !only) {
      return std::unexpected(only.error());
    }
    auto model = members.String("model");
    if (!model) return std::unexpected(model.error());
    if (!IsContentId(*model)) {
      return std::unexpected(members.Where("model") + " must be a content ID");
    }
    const auto legacy = members.Integer(
        "legacy_model_id", 0, std::numeric_limits<std::uint16_t>::max());
    if (!legacy) return std::unexpected(legacy.error());
    auto texture = TextureBindingOf(members);
    if (!texture) return std::unexpected(texture.error());
    models.push_back({.model_id = std::move(*model),
                      .legacy_model_id = static_cast<std::uint16_t>(*legacy),
                      .texture_region = std::move(*texture)});
  }
  return models;
}

constexpr std::array<std::string_view, 6> kCurrentEntryMembers{
    "source_selector", "actor_models", "source_texture_row",
    "bones",           "skeleton",     "bank",
};
constexpr std::array<std::string_view, 6> kSkeletonEntryMembers{
    "selector", "source_texture_row", "texture_region",
    "bones",    "skeleton",           "bank",
};
constexpr std::array<std::string_view, 5> kTextureRegionEntryMembers{
    "selector", "source_texture_row", "texture_region", "bones", "bank",
};

std::string_view SelectorKey(SetForm form) {
  return form == SetForm::kCurrent ? "source_selector" : "selector";
}

// The entry's source selector: required before version 7, which allows null
// for an entry authored natively.
Result<std::optional<std::uint16_t>> SelectorOf(const JsonMembers& members,
                                                SetForm form) {
  const std::string_view key = SelectorKey(form);
  if (form == SetForm::kCurrent) {
    auto value = members.Get(key);
    if (!value) return std::unexpected(value.error());
    if ((*value)->is_null()) return std::nullopt;
    auto selector = members.Integer(key, 0, kEsqMaxSelector);
    if (!selector) {
      return std::unexpected(
          std::format("{} must be null or a whole number from 0 to {}",
                      members.Where(key), kEsqMaxSelector));
    }
    return static_cast<std::uint16_t>(*selector);
  }
  auto selector = members.Integer(key, 0, kEsqMaxSelector);
  if (!selector) return std::unexpected(selector.error());
  return static_cast<std::uint16_t>(*selector);
}

// The members every form holds: provenance, bones and bank.
Result<AnimationSetEntry> EntryOf(const Json& json, const std::string& where,
                                  SetForm form) {
  const JsonMembers members(json, where);
  if (form == SetForm::kTextureRegions && json.is_object() &&
      json.contains("skeleton")) {
    return std::unexpected(where + ".skeleton is not a version-5 member");
  }
  const std::span<const std::string_view> keys =
      form == SetForm::kCurrent
          ? std::span<const std::string_view>(kCurrentEntryMembers)
      : form == SetForm::kSkeletons
          ? std::span<const std::string_view>(kSkeletonEntryMembers)
          : std::span<const std::string_view>(kTextureRegionEntryMembers);
  if (auto only = members.Only(keys); !only) {
    return std::unexpected(only.error());
  }
  AnimationSetEntry entry;
  auto selector = SelectorOf(members, form);
  if (!selector) return std::unexpected(selector.error());
  entry.source_selector = *selector;
  auto row = TextureRowOf(members);
  if (!row) return std::unexpected(row.error());
  entry.source_texture_row = *row;
  auto bones =
      members.Integer("bones", 1, static_cast<std::int64_t>(kSeqMaxBones));
  if (!bones) return std::unexpected(bones.error());
  entry.animation.bones = static_cast<std::uint16_t>(*bones);
  auto bank = members.Get("bank").and_then([&](const Json* value) {
    return SeqBankOf(*value, members.Where("bank"));
  });
  if (!bank) return std::unexpected(bank.error());
  entry.animation.bank = std::move(*bank);
  return entry;
}

// The rest of entry `members` holds in `form`: its actor models (or, before
// version 7, its texture region) and its skeleton.
Result<void> EntryBindingsOf(const JsonMembers& members, SetForm form,
                             AnimationSetEntry& entry,
                             AnimationSetUpgradeSource& read) {
  if (form == SetForm::kCurrent) {
    auto models = ActorModelsOf(members);
    if (!models) return std::unexpected(models.error());
    entry.actor_models = std::move(*models);
  } else {
    auto texture = TextureBindingOf(members);
    if (!texture) return std::unexpected(texture.error());
    read.texture_regions.push_back(std::move(*texture));
  }
  if (form != SetForm::kTextureRegions) {
    auto skeleton = SkeletonOf(members, entry.animation.bones);
    if (!skeleton) return std::unexpected(skeleton.error());
    entry.skeleton = std::move(*skeleton);
  }
  return {};
}

Result<void> EntriesOf(const JsonMembers& members,
                       AnimationSetUpgradeSource& read, SetForm form) {
  auto list = members.Get("entries");
  if (!list) return std::unexpected(list.error());
  const std::string where = members.Where("entries");
  if (!(*list)->is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  std::map<std::uint16_t, std::size_t> selectors;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const std::string at = std::format("{}[{}]", where, index);
    auto entry = EntryOf((**list)[index], at, form);
    if (!entry) return std::unexpected(entry.error());
    if (const auto selector = entry->source_selector) {
      const auto [earlier, inserted] = selectors.emplace(*selector, index);
      if (!inserted) {
        return std::unexpected(std::format("{}.{} {} repeats {}[{}]'s", at,
                                           SelectorKey(form), *selector, where,
                                           earlier->second));
      }
    }
    if (auto bindings = EntryBindingsOf(JsonMembers((**list)[index], at), form,
                                        *entry, read);
        !bindings) {
      return std::unexpected(bindings.error());
    }
    read.document.entries.push_back(std::move(*entry));
  }
  return {};
}

Result<AnimationSetUpgradeSource> ReadSet(const Json& json,
                                          std::string_view where,
                                          SetForm form) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only(
          {"schema", "schema_version", "source", "source_sha256", "entries"});
      !only) {
    return std::unexpected(only.error());
  }
  auto source =
      JsonSourceOf(members, where, kAnimationSetSchema, VersionOf(form));
  if (!source) return std::unexpected(source.error());
  AnimationSetUpgradeSource read;
  read.document.source = std::move(source->source);
  read.document.source_sha256 = std::move(source->source_sha256);
  if (auto entries = EntriesOf(members, read, form); !entries) {
    return std::unexpected(entries.error());
  }
  if (form == SetForm::kCurrent) {
    if (auto valid = ValidateActorModels(read.document); !valid) {
      return std::unexpected(std::format("{}: {}", where, valid.error()));
    }
  }
  return read;
}

// The indexed image of the region `binding` names in `texture`, tall enough
// for its origin.
Result<const ImageDocument*> TextureRegionImageOf(
    const ActorTextureDefinition& texture,
    const AnimationSetTextureBinding& binding) {
  const ActorTextureRegionDefinition* found = nullptr;
  for (const auto& region : texture.regions) {
    if (!region.model || region.model->id != binding.model_id) continue;
    if (found != nullptr) {
      return std::unexpected("ambiguous shared texture region " +
                             binding.model_id);
    }
    found = &region;
  }
  if (found == nullptr || !found->image) {
    return std::unexpected("missing shared texture region " + binding.model_id);
  }
  const auto& image = found->image->image;
  if (!IsIndexed(image.depth)) {
    return std::unexpected(binding.model_id +
                           ": shared texture region must be indexed");
  }
  if (auto valid = ValidateImage(image); !valid) {
    return std::unexpected(binding.model_id + ": " + valid.error());
  }
  if (binding.origin_y >= image.height) {
    return std::unexpected(binding.model_id +
                           ": shared texture origin_y is outside its image");
  }
  return found->image.get();
}
}  // namespace

AnimationSkeleton AnimationSkeletonOf(std::span<const ShpBone> bones) {
  AnimationSkeleton skeleton;
  skeleton.reserve(bones.size());
  for (std::size_t joint = 0; joint < bones.size(); ++joint) {
    skeleton.push_back(joint == 0
                           ? std::nullopt
                           : std::optional<std::uint16_t>(bones[joint].parent));
  }
  return skeleton;
}

std::expected<std::shared_ptr<const AnimationSetTextures>, std::string>
ResolveAnimationSetTextures(
    std::shared_ptr<const AnimationSetDocument> animation_set,
    std::shared_ptr<const ActorTextureDefinition> texture) {
  if (!animation_set || !texture) {
    return std::unexpected("shared texture binding needs both definitions");
  }
  if (auto valid = ValidateActorModels(*animation_set); !valid) {
    return std::unexpected(valid.error());
  }
  auto resolved = std::make_shared<AnimationSetTextures>();
  resolved->animation_set = std::move(animation_set);
  resolved->texture = std::move(texture);
  for (const auto& entry : resolved->animation_set->entries) {
    for (const auto& model : entry.actor_models) {
      if (!model.texture_region) continue;
      auto image =
          TextureRegionImageOf(*resolved->texture, *model.texture_region);
      if (!image) return std::unexpected(image.error());
      resolved->bindings.emplace(
          model.legacy_model_id,
          AnimationSetTextureSource{
              .image = std::shared_ptr<const ImageDocument>(resolved->texture,
                                                            *image),
              .origin_y = model.texture_region->origin_y});
    }
  }
  return resolved;
}

JsonDocument AnimationSetJson(const AnimationSetDocument& document) {
  if (auto valid = ValidateSelectors(document); !valid) {
    throw std::invalid_argument(valid.error());
  }
  if (auto valid = ValidateActorModels(document); !valid) {
    throw std::invalid_argument(valid.error());
  }
  if (auto valid = ValidateSkeletons(document); !valid) {
    throw std::invalid_argument(valid.error());
  }
  Json entries = Json::array();
  for (const AnimationSetEntry& entry : document.entries) {
    entries.push_back(EntryJson(entry));
  }
  Json json = Json::object();
  json["schema"] = kAnimationSetSchema;
  json["schema_version"] = kAnimationSetSchemaVersion;
  json["source"] = document.source;
  json["source_sha256"] = document.source_sha256;
  json["entries"] = std::move(entries);
  return json;
}

std::expected<AnimationSetDocument, std::string> AnimationSetOf(
    const JsonDocument& json, std::string_view where) {
  auto read = ReadSet(json, where, SetForm::kCurrent);
  if (!read) return std::unexpected(read.error());
  return std::move(read->document);
}

std::expected<AnimationSetUpgradeSource, std::string>
AnimationSetUpgradeSourceOf(const JsonDocument& json, std::string_view where) {
  const auto version = json.find("schema_version");
  const auto number =
      version == json.end() ? std::nullopt : JsonWholeNumber(*version);
  return ReadSet(json, where,
                 number == std::int64_t{kSkeletonVersion}
                     ? SetForm::kSkeletons
                     : SetForm::kTextureRegions);
}

std::expected<EsqFile, std::string> AnimationSetSourceFileOf(
    const AnimationSetDocument& document) {
  EsqFile file;
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    const auto& entry = document.entries[index];
    if (!entry.source_selector) {
      return std::unexpected(std::format(
          "entries[{}] has no source selector, so no ESQ file holds it",
          index));
    }
    file.entries.push_back({.selector = *entry.source_selector,
                            .texture_row = entry.source_texture_row,
                            .animation = entry.animation});
  }
  return file;
}

const AnimationSetEntry* FindAnimationSetEntry(
    const AnimationSetDocument& document, std::uint16_t legacy_model_id) {
  for (const AnimationSetEntry& entry : document.entries) {
    if (std::ranges::find(entry.actor_models, legacy_model_id,
                          &AnimationSetActorModel::legacy_model_id) !=
        entry.actor_models.end()) {
      return &entry;
    }
  }
  return nullptr;
}

std::expected<void, std::string> ValidateAnimationSetDefinition(
    const AnimationSetDocument& document) {
  if (auto valid = ValidateSelectors(document); !valid) {
    return valid;
  }
  if (auto valid = ValidateActorModels(document); !valid) {
    return valid;
  }
  if (auto valid = ValidateSkeletons(document); !valid) {
    return valid;
  }
  for (std::size_t index = 0; index < document.entries.size(); ++index) {
    const auto& entry = document.entries[index];
    if ((entry.source_selector && *entry.source_selector > kEsqMaxSelector) ||
        (entry.source_texture_row &&
         *entry.source_texture_row > kEsqMaxTextureRow) ||
        entry.animation.bones == 0 || entry.animation.bones > kSeqMaxBones) {
      return std::unexpected(
          std::format("entries[{}] has invalid binding metadata", index));
    }
    if (auto valid =
            ValidateSeqBank(entry.animation.bank, entry.animation.bones);
        !valid) {
      return std::unexpected(
          std::format("entries[{}].bank: {}", index, valid.error()));
    }
  }
  return {};
}

}  // namespace VS::Content
