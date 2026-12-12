// The vs.animation-set JSON form of an ESQ animation set (AnimationSet.hpp).
#include "Content/AnimationSet.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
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

Result<void> ValidateTextureBindings(const AnimationSetDocument& document) {
  for (const auto& [selector, binding] : document.texture_bindings) {
    if (std::ranges::find(document.file.entries, selector,
                          &EsqEntry::selector) == document.file.entries.end()) {
      return std::unexpected(
          std::format("texture binding selector {} has no entry", selector));
    }
    if (binding.model_id.empty()) {
      return std::unexpected(std::format(
          "texture binding selector {} has an empty model ID", selector));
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
  if (document.skeletons.size() != document.file.entries.size()) {
    return std::unexpected("each shared entry needs one skeleton contract");
  }
  for (const auto& entry : document.file.entries) {
    const auto skeleton = document.skeletons.find(entry.selector);
    const auto where = std::format("selector {}.skeleton", entry.selector);
    if (skeleton == document.skeletons.end()) {
      return std::unexpected(where + " is missing");
    }
    if (auto valid =
            ValidateSkeleton(skeleton->second, entry.animation.bones, where);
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

Json EntryJson(const EsqEntry& entry, const AnimationSetTextureBinding* texture,
               const AnimationSkeleton& skeleton) {
  Json json = Json::object();
  json["selector"] = entry.selector;
  json["source_texture_row"] =
      entry.texture_row ? Json(*entry.texture_row) : Json(nullptr);
  json["texture_region"] = texture ? Json{{"model", texture->model_id},
                                          {"origin_y", texture->origin_y}}
                                   : Json(nullptr);
  json["bones"] = entry.animation.bones;
  json["skeleton"] = SkeletonJson(skeleton);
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

Result<EsqEntry> EntryOf(const Json& json, const std::string& where,
                         bool current) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"selector", "source_texture_row",
                                "texture_region", "bones", "bank", "skeleton"});
      !only) {
    return std::unexpected(only.error());
  }
  if (!current && json.contains("skeleton")) {
    return std::unexpected(where + ".skeleton is not a version-5 member");
  }
  EsqEntry entry;
  auto selector = members.Integer("selector", 0, kEsqMaxSelector);
  if (!selector) return std::unexpected(selector.error());
  entry.selector = static_cast<std::uint16_t>(*selector);
  auto row = TextureRowOf(members);
  if (!row) return std::unexpected(row.error());
  entry.texture_row = *row;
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

Result<void> EntriesOf(const JsonMembers& members,
                       AnimationSetDocument& document, bool current) {
  auto list = members.Get("entries");
  if (!list) return std::unexpected(list.error());
  const std::string where = members.Where("entries");
  if (!(*list)->is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  std::map<std::uint16_t, std::size_t> selectors;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const std::string at = std::format("{}[{}]", where, index);
    auto entry = EntryOf((**list)[index], at, current);
    if (!entry) return std::unexpected(entry.error());
    const auto [earlier, inserted] = selectors.emplace(entry->selector, index);
    if (!inserted) {
      return std::unexpected(std::format(
          "{}.selector {} repeats {}[{}]'s, so the game would never use it", at,
          entry->selector, where, earlier->second));
    }
    auto texture = TextureBindingOf(JsonMembers((**list)[index], at));
    if (!texture) return std::unexpected(texture.error());
    if (*texture) {
      document.texture_bindings.emplace(entry->selector, std::move(**texture));
    }
    if (current) {
      auto skeleton =
          SkeletonOf(JsonMembers((**list)[index], at), entry->animation.bones);
      if (!skeleton) return std::unexpected(skeleton.error());
      document.skeletons.emplace(entry->selector, std::move(*skeleton));
    }
    document.file.entries.push_back(std::move(*entry));
  }
  return {};
}

Result<AnimationSetDocument> ReadSet(const Json& json, std::string_view where,
                                     bool current) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only(
          {"schema", "schema_version", "source", "source_sha256", "entries"});
      !only) {
    return std::unexpected(only.error());
  }
  constexpr std::uint32_t kBeforeSkeletonVersion = 5;
  auto source = JsonSourceOf(
      members, where, kAnimationSetSchema,
      current ? kAnimationSetSchemaVersion : kBeforeSkeletonVersion);
  if (!source) return std::unexpected(source.error());
  AnimationSetDocument document;
  document.source = std::move(source->source);
  document.source_sha256 = std::move(source->source_sha256);
  if (auto entries = EntriesOf(members, document, current); !entries) {
    return std::unexpected(entries.error());
  }
  return document;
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
  if (auto valid = ValidateTextureBindings(*animation_set); !valid) {
    return std::unexpected(valid.error());
  }
  auto resolved = std::make_shared<AnimationSetTextures>();
  resolved->animation_set = std::move(animation_set);
  resolved->texture = std::move(texture);
  for (const auto& [selector, binding] :
       resolved->animation_set->texture_bindings) {
    const ActorTextureRegionDefinition* found = nullptr;
    for (const auto& region : resolved->texture->regions) {
      if (!region.model || region.model->id != binding.model_id) continue;
      if (found != nullptr) {
        return std::unexpected("ambiguous shared texture region " +
                               binding.model_id);
      }
      found = &region;
    }
    if (found == nullptr || !found->image) {
      return std::unexpected("missing shared texture region " +
                             binding.model_id);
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
    resolved->bindings.emplace(
        selector,
        AnimationSetTextureSource{.image = std::shared_ptr<const ImageDocument>(
                                      resolved->texture, found->image.get()),
                                  .origin_y = binding.origin_y});
  }
  return resolved;
}

JsonDocument AnimationSetJson(const AnimationSetDocument& document) {
  if (auto valid = ValidateTextureBindings(document); !valid) {
    throw std::invalid_argument(valid.error());
  }
  if (auto valid = ValidateSkeletons(document); !valid) {
    throw std::invalid_argument(valid.error());
  }
  Json entries = Json::array();
  for (const EsqEntry& entry : document.file.entries) {
    const auto texture = document.texture_bindings.find(entry.selector);
    entries.push_back(EntryJson(
        entry,
        texture == document.texture_bindings.end() ? nullptr : &texture->second,
        document.skeletons.at(entry.selector)));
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
  return ReadSet(json, where, true);
}

std::expected<AnimationSetDocument, std::string> AnimationSetUpgradeSourceOf(
    const JsonDocument& json, std::string_view where) {
  return ReadSet(json, where, false);
}

std::expected<void, std::string> ValidateAnimationSetDefinition(
    const AnimationSetDocument& document) {
  if (auto valid = ValidateTextureBindings(document); !valid) {
    return valid;
  }
  if (auto valid = ValidateSkeletons(document); !valid) {
    return valid;
  }
  std::map<std::uint16_t, std::size_t> selectors;
  for (std::size_t index = 0; index < document.file.entries.size(); ++index) {
    const auto& entry = document.file.entries[index];
    const auto [earlier, inserted] = selectors.emplace(entry.selector, index);
    if (!inserted) {
      return std::unexpected(std::format(
          "entries[{}].selector repeats entries[{}]", index, earlier->second));
    }
    if (entry.selector > kEsqMaxSelector ||
        (entry.texture_row && *entry.texture_row > kEsqMaxTextureRow) ||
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
