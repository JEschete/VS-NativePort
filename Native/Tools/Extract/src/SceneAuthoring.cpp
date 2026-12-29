#include "Extract/SceneAuthoring.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/BestiaryCatalog.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectTemplates.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/EnemyPreviews.hpp"
#include "Content/EtmFile.hpp"
#include "Content/EventScript.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/LearningCatalog.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/SequenceNames.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/TextFile.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ActionConversion.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/AudioBankConversion.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
namespace fs = std::filesystem;
using Content::DataStore;
template <typename T>
using Result = std::expected<T, std::string>;
}  // namespace

std::string FormatEditedRows(std::vector<Content::CsvRecord> records) {
  std::vector<std::vector<std::string>> fields;
  fields.reserve(records.size());
  for (auto& record : records) fields.push_back(std::move(record.fields));
  return Content::FormatCsv(fields);
}

Result<std::optional<std::string>> RenameColumnIds(
    std::string_view text, std::string_view path, std::string_view column_name,
    const std::map<std::string, std::string, std::less<>>& renamed) {
  auto records = Content::ParseCsv(text, path);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) return std::nullopt;
  const std::vector<std::string>& header = records->front().fields;
  const auto column = std::ranges::find(header, column_name);
  if (column == header.end()) return std::nullopt;
  const auto at = static_cast<std::size_t>(column - header.begin());
  bool changed = false;
  for (Content::CsvRecord& record : *records | std::views::drop(1)) {
    if (record.fields.size() <= at) continue;
    const auto found = renamed.find(record.fields[at]);
    if (found == renamed.end()) continue;
    record.fields[at] = found->second;
    changed = true;
  }
  if (!changed) return std::nullopt;
  return FormatEditedRows(*std::move(records));
}

namespace {
using Output = Content::ConversionOutput;
using Changes = std::map<std::string, std::string, std::less<>>;
using Json = Content::JsonDocument;
using Bytes = std::vector<std::byte>;
using Pending = std::map<std::string, Bytes>;
constexpr std::string_view kOldSet = "animation-set.untitled-";
constexpr std::string_view kOldTexture = "actor-texture.untitled-";

bool NeedsSceneName(const Output& output) {
  if (!output.alias_of.empty()) return false;
  return (output.converter == Content::kEsqAnimationSetConverterName &&
          output.id.starts_with(kOldSet)) ||
         (output.converter == Content::kEtmTextureConverterName &&
          output.id.starts_with(kOldTexture));
}

Result<void> PlanSceneNames(const Content::ConversionManifest& manifest,
                            const AnimationSetIdentities& names,
                            Changes& changes) {
  for (const auto& output : manifest.outputs) {
    if (!NeedsSceneName(output)) continue;
    const bool sheet = output.id.starts_with(kOldTexture);
    std::string_view source = output.source;
    if (sheet) {
      const auto set = SheetSetOf(output);
      if (!set) return std::unexpected(set.error());
      source = *set;
    }
    const auto found = names.find(source);
    if (found == names.end() ||
        !found->second.id.starts_with("animation-set.scene-")) {
      continue;
    }
    const auto previous = PreviousSetSlug(source);
    if (!previous || !output.id.ends_with("." + *previous)) {
      return std::unexpected(output.id + ": set source does not match its ID");
    }
    auto id = found->second.id;
    if (sheet) {
      auto texture = ActorTextureId(id);
      if (!texture) return std::unexpected(texture.error());
      id = std::move(*texture);
    }
    if (manifest.Find(id)) {
      return std::unexpected(id + ": identity already registered");
    }
    changes.emplace(output.id, std::move(id));
  }
  return {};
}

Bytes AsBytes(const std::string& text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

Result<void> MoveSceneResource(const fs::path& root, Output& output,
                               const std::string& id, Pending& pending) {
  const bool sheet = output.id.starts_with(kOldTexture);
  const auto prefix = [&](const std::string& key) {
    if (!sheet) {
      return std::format("{}/{}", Content::kAnimationSetDirectory,
                         AnimationSetFileName(key));
    }
    return std::format("{}/{}/", Content::kActorTextureDirectory,
                       key.substr(key.find('.') + 1));
  };
  const auto before = prefix(output.id);
  const auto after = prefix(id);
  for (auto& file : output.files) {
    if (sheet ? !file.starts_with(before) : file != before) {
      return std::unexpected(output.id + ": unexpected file " + file);
    }
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
    if (!bytes) return std::unexpected(bytes.error());
    const auto target = after + file.substr(before.size());
    if (fs::exists(root / Platform::Utf8Path(target)) ||
        pending.contains(target)) {
      return std::unexpected(target +
                             ": refusing to replace existing artwork or set");
    }
    if (sheet && file.ends_with(Content::kImageSidecarSuffix)) {
      auto doc = Content::ParseJsonText(*bytes, file);
      if (!doc) return std::unexpected(doc.error());
      const auto previous = Content::JsonMembers(*doc, file).String("id");
      auto model = std::string_view(file).substr(before.size());
      model.remove_suffix(Content::kImageSidecarSuffix.size());
      if (!previous || *previous != ActorTextureRegionId(output.id, model)) {
        return std::unexpected(file + ": mismatched region identity");
      }
      doc->at("id") = ActorTextureRegionId(id, model);
      *bytes = AsBytes(Content::FormatJsonText(*doc) + "\n");
    }
    pending.emplace(target, std::move(*bytes));
    file = target;
  }
  output.id = id;
  return {};
}

Result<void> StageSceneRequests(const fs::path& root, const Changes& changes,
                                Pending& pending) {
  const auto path = Content::kAnimationSetRequestsPath;
  auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  bool changed = false;
  for (const auto column : {"animation_set", "effect_texture"}) {
    auto renamed = RenameColumnIds(*text, path, column, changes);
    if (!renamed) return std::unexpected(renamed.error());
    if (*renamed) {
      *text = std::move(**renamed);
      changed = true;
    }
  }
  if (auto read = Content::ParseAnimationSetRequests(*text); !read) {
    return std::unexpected(read.error());
  }
  if (changed) pending.emplace(path, AsBytes(*text));
  return {};
}

void RenameReference(Json& record, std::string_view field,
                     const Changes& changes) {
  auto ref = record.find(field);
  if (ref == record.end() || !ref->is_string()) return;
  const auto found = changes.find(ref->get<std::string>());
  if (found != changes.end()) *ref = found->second;
}

void NameScriptResources(Json& script, const Changes& changes) {
  if (script.is_null() || !script.contains("instructions")) return;
  for (auto& op : script.at("instructions")) {
    if (!op.contains("op")) continue;
    const auto& name = op.at("op");
    if (name == "load_object_model") {
      RenameReference(op, "model", changes);
    } else if (name == "play_actor_effect") {
      RenameReference(op, "effect", changes);
    } else if (name == "load_sound_bank") {
      RenameReference(op, "bank", changes);
    } else if (name == "load_music_slot" || name == "load_wave_bank") {
      RenameReference(op, "music", changes);
    } else if (name == "run_special_operation" && op.contains("operation") &&
               op.at("operation") == "unlock_action") {
      RenameReference(op, "argument", changes);
    }
  }
}

Result<void> StageScenePrograms(const fs::path& root, const Output& output,
                                const Changes& changes, Pending& pending) {
  const bool room = output.converter == Content::kRoomConverterName;
  std::string path;
  if (room) {
    const auto directory = Content::RoomDirectoryOf(output.id);
    if (!directory) return std::unexpected(directory.error());
    path = std::format("{}/{}", *directory, Content::kRoomFile);
  } else {
    if (!output.id.starts_with("events.")) {
      return std::unexpected(output.id + ": invalid event registration");
    }
    path = Content::EventPath(
        output.id.substr(Content::kEventScriptDirectory.size() + 1));
  }
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(output.id + ": missing script ownership for " +
                           path);
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  auto id = Content::JsonMembers(*json, path).String("id");
  if (!id || (room ? *id : Content::EventOutputId(*id)) != output.id) {
    return std::unexpected(path + ": mismatched script identity");
  }
  const auto before = *json;
  if (room) {
    if (!json->contains("gameplay") ||
        !json->at("gameplay").contains("entry_script") ||
        !json->at("gameplay").contains("door_scripts") ||
        !json->at("gameplay").at("door_scripts").is_array()) {
      return std::unexpected(path + ": missing room programs");
    }
    auto& gameplay = json->at("gameplay");
    NameScriptResources(gameplay.at("entry_script"), changes);
    for (auto& script : gameplay.at("door_scripts")) {
      NameScriptResources(script, changes);
    }
    const Json::json_pointer triggers("/navigation/floor_triggers");
    if (json->contains(triggers)) {
      for (auto& trigger : json->at(triggers)) {
        if (trigger.contains("trap")) {
          RenameReference(trigger.at("trap"), "action", changes);
        }
      }
    }
  } else {
    if (!json->contains("script")) {
      return std::unexpected(path + ": missing script");
    }
    NameScriptResources(json->at("script"), changes);
  }
  if (*json != before) {
    pending.emplace(path, AsBytes(Content::FormatJsonText(*json) + "\n"));
  }
  return {};
}

Result<void> StageActionIds(const fs::path& root, const Output& output,
                            const Changes& changes, Pending& pending) {
  for (const auto& path : output.files) {
    if (path == kActionImportPath) {
      auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
      if (!bytes) return std::unexpected(bytes.error());
      if (auto parsed = ParseActionProvenance(*bytes); !parsed) {
        return std::unexpected(parsed.error());
      }
      auto doc = Content::ParseJsonText(*bytes, path);
      if (!doc) return std::unexpected(doc.error());
      for (auto& record : doc->at("original_records")) {
        RenameReference(record, "id", changes);
      }
      pending.emplace(path, AsBytes(Content::FormatJsonText(*doc) + "\n"));
      continue;
    }
    if (path != Content::kActionsPath && path != Content::kActionHitsPath &&
        path != Content::kBreakArtLearningPath &&
        path != Content::kItemTablePath && path != Content::kEnemyActionsPath) {
      continue;
    }
    auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
    if (!text) return std::unexpected(text.error());
    const auto column = path == Content::kActionsPath     ? "id"
                        : path == Content::kItemTablePath ? "use_action"
                                                          : "action";
    auto renamed = RenameColumnIds(*text, path, column, changes);
    if (!renamed) return std::unexpected(renamed.error());
    if (!*renamed) continue;
    if (path == Content::kActionsPath) {
      if (auto ids = Content::ReadActionIds(**renamed); !ids) {
        return std::unexpected(ids.error());
      }
    }
    pending.emplace(path, AsBytes(**renamed));
  }
  return {};
}

Result<void> StageEffectActions(const fs::path& root, const Output& output,
                                const Changes& changes, Pending& pending) {
  const auto path = Content::kActionsPath;
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(output.id + ": missing action table ownership");
  }
  auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  auto renamed = RenameColumnIds(*text, path, "effect_package", changes);
  if (!renamed) return std::unexpected(renamed.error());
  if (*renamed) {
    auto read = Content::ReadTable(Content::ActionsSpec(), **renamed, path);
    if (!read) return std::unexpected(read.error());
    pending.emplace(path, AsBytes(**renamed));
  }
  return {};
}

Result<void> StageTemplateNames(const fs::path& root, const Output& output,
                                const Changes& changes, Pending& pending) {
  const auto path = Content::kEffectTemplatesPath;
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(output.id + ": missing template library ownership");
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto doc = Content::ParseJsonText(*bytes, path);
  if (!doc) return std::unexpected(doc.error());
  bool changed = false;
  for (const auto key : {"ring_palettes", "surface_profiles", "meshes"}) {
    if (!doc->contains(key) || !doc->at(key).is_object()) {
      return std::unexpected(output.id + ": missing " + key);
    }
    Json named = Json::object();
    for (const auto& [name, value] : doc->at(key).items()) {
      const auto dot = name.find('.');
      std::string target = name;
      if (dot != std::string::npos) {
        const auto it = changes.find("effect." + name.substr(0, dot));
        if (it != changes.end()) {
          target = it->second.substr(Content::kEffectIdPrefix.size()) +
                   name.substr(dot);
          changed = true;
        }
      }
      if (named.contains(target)) {
        return std::unexpected(output.id + ": duplicate template " + target);
      }
      named[target] = value;
    }
    doc->at(key) = std::move(named);
  }
  if (changed) {
    auto renamed = AsBytes(Content::FormatJsonText(*doc) + "\n");
    auto read = Content::ParseEffectTemplates(renamed, path);
    if (!read) return std::unexpected(read.error());
    pending.emplace(path, std::move(renamed));
  }
  return {};
}

Result<std::string> MoveEffectFile(const fs::path& root,
                                   const std::string& path,
                                   const std::string& old_id,
                                   const std::string& id, Pending& pending) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  auto previous = Content::JsonMembers(*json, path).String("id");
  if (!previous) return std::unexpected(previous.error());
  const auto from = "sequence.sfx." + old_id + ".sound-";
  const auto to = "sequence.sfx." + id + ".sound-";
  std::string target;
  if (*previous == old_id && path == Content::EffectPath(old_id)) {
    target = Content::EffectPath(id);
    const Json::json_pointer slots("/package/sound_programs");
    if (!json->contains(slots)) {
      return std::unexpected(path + ": missing sound programs");
    }
    for (auto& slot : json->at(slots)) {
      if (!slot.is_string()) continue;
      const auto value = slot.get<std::string>();
      if (value.starts_with(from)) slot = to + value.substr(from.size());
    }
    json->at("id") = id;
  } else if (*previous == old_id && path == Content::EffectImportPath(old_id)) {
    target = Content::EffectImportPath(id);
    json->at("id") = id;
  } else if (previous->starts_with(from)) {
    const auto sound = to + previous->substr(from.size());
    if (path == Content::EmbeddedAudioPath(*previous)) {
      target = Content::EmbeddedAudioPath(sound);
    } else if (path == Content::EmbeddedAudioImportPath(*previous)) {
      target = Content::EmbeddedAudioImportPath(sound);
    }
    json->at("id") = sound;
  }
  if (target.empty()) {
    return std::unexpected(path + ": mismatched effect identity");
  }
  if (fs::exists(root / Platform::Utf8Path(target)) ||
      pending.contains(target)) {
    return std::unexpected(target +
                           ": refusing to replace existing effect file");
  }
  pending.emplace(target, AsBytes(Content::FormatJsonText(*json) + "\n"));
  return target;
}

Result<void> MoveEffect(const fs::path& root, Output& output,
                        const std::string& id, Pending& pending) {
  const auto number = Content::EffectPackageNumber(output.source);
  if (!number || output.id != std::format("effect.untitled-{:03}", *number) ||
      !std::ranges::contains(output.files, Content::EffectPath(output.id)) ||
      !std::ranges::contains(output.files,
                             Content::EffectImportPath(output.id))) {
    return std::unexpected(output.id + ": inconsistent package registration");
  }
  for (auto& file : output.files) {
    auto target = MoveEffectFile(root, file, output.id, id, pending);
    if (!target) return std::unexpected(target.error());
    file = *std::move(target);
  }
  output.id = id;
  return {};
}

Result<void> RenameShapeDocument(Bytes& bytes, const std::string& path,
                                 const std::string& previous,
                                 const std::string& id) {
  auto doc = Content::ParseJsonText(bytes, path);
  if (!doc) return std::unexpected(doc.error());
  const auto image = ModelImageId(previous);
  if (path.ends_with(Content::kImageSidecarSuffix)) {
    if (!doc->contains("id") || doc->at("id") != image) {
      return std::unexpected(path + ": mismatched image identity");
    }
    doc->at("id") = ModelImageId(id);
  } else {
    const Json::json_pointer owner("/asset/extras/vs/id");
    const Json::json_pointer texture("/asset/extras/vs/texture/image");
    if (!doc->contains(owner) || doc->at(owner) != previous ||
        !doc->contains(texture) || doc->at(texture) != image) {
      return std::unexpected(path + ": mismatched model or texture identity");
    }
    doc->at(owner) = id;
    doc->at(texture) = ModelImageId(id);
    const auto stem = ModelFileStem(previous);
    const auto target = ModelFileStem(id);
    for (const auto key : {"meshes", "buffers", "images"}) {
      if (!doc->contains(key) || !doc->at(key).is_array()) {
        return std::unexpected(path + ": missing " + key);
      }
      for (auto& entry : doc->at(key)) {
        if (entry.contains("name") && entry.at("name") == stem) {
          entry.at("name") = target;
        }
        if (!entry.contains("uri") || !entry.at("uri").is_string()) continue;
        const auto uri = entry.at("uri").get<std::string>();
        if (uri.starts_with(stem + ".")) {
          entry.at("uri") = target + uri.substr(stem.size());
        }
      }
    }
  }
  bytes = AsBytes(Content::FormatJsonText(*doc) + "\n");
  return {};
}

Result<void> MoveWeaponShape(const fs::path& root, Output& output,
                             const std::string& id, Pending& pending) {
  const auto prefix = std::format("{}/{}.", Content::kWepModelDirectory,
                                  ModelFileStem(output.id));
  const auto dest =
      std::format("{}/{}.", Content::kWepModelDirectory, ModelFileStem(id));
  for (auto& file : output.files) {
    if (!file.starts_with(prefix)) {
      return std::unexpected(output.id + ": unexpected file " + file);
    }
    const auto target = dest + file.substr(prefix.size());
    if (fs::exists(root / Platform::Utf8Path(target)) ||
        pending.contains(target)) {
      return std::unexpected(target +
                             ": refusing to replace existing weapon file");
    }
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
    if (!bytes) return std::unexpected(bytes.error());
    if (file.ends_with(Content::kGltfSuffix) ||
        file.ends_with(Content::kImageSidecarSuffix)) {
      if (auto named = RenameShapeDocument(*bytes, file, output.id, id);
          !named) {
        return named;
      }
    }
    pending.emplace(target, *std::move(bytes));
    file = target;
  }
  output.id = id;
  return {};
}

Result<void> MoveLoadout(const fs::path& root, Output& output,
                         const std::string& id, Pending& pending) {
  const auto path = [](std::string_view key) {
    return std::format("{}/{}.json", Content::kArchetypeDirectory,
                       ModelFileStem(key));
  };
  const auto from = path(output.id);
  const auto target = path(id);
  if (output.files.size() != 1 || output.files.front() != from) {
    return std::unexpected(output.id + ": unexpected archetype files");
  }
  if (fs::exists(root / Platform::Utf8Path(target)) ||
      pending.contains(target)) {
    return std::unexpected(target + ": refusing to replace existing archetype");
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(from));
  if (!bytes) return std::unexpected(bytes.error());
  auto doc = Content::ParseJsonText(*bytes, from);
  if (!doc) return std::unexpected(doc.error());
  if (!doc->contains("source") || doc->at("source") != output.source ||
      !doc->contains("source_sha256") ||
      doc->at("source_sha256") != output.source_sha256) {
    return std::unexpected(from + ": mismatched archetype provenance");
  }
  pending.emplace(target, *std::move(bytes));
  output.id = id;
  output.files.front() = target;
  return {};
}

Result<void> StagePreviewSchema(const fs::path& root, const Changes& changes,
                                Pending& pending) {
  const auto path = Content::kBestiarySchemaPath;
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto doc = Content::ParseJsonText(*bytes, path);
  if (!doc) return std::unexpected(doc.error());
  if (!doc->contains("columns") || !doc->at("columns").is_array()) {
    return std::unexpected(std::string(path) + ": invalid bestiary schema");
  }
  for (auto& column : doc->at("columns")) {
    if (!column.contains("name") || column.at("name") != "preview_archetype") {
      continue;
    }
    const Json::json_pointer first("/enum/0");
    if (!column.contains(first) || !column.at(first).is_string()) break;
    const auto it = changes.find(column.at(first).get<std::string>());
    if (it != changes.end()) {
      column.at(first) = it->second;
      pending.emplace(path, AsBytes(Content::FormatJsonText(*doc) + "\n"));
    }
    if (column.at(first).get<std::string>() ==
        Content::EnemyPreviewArchetype(0)) {
      return {};
    }
    break;
  }
  return std::unexpected(std::string(path) + ": unexpected preview default");
}

Result<void> StageEquipment(const fs::path& root, const Output& output,
                            const Changes& changes, Pending& pending) {
  for (const auto& path : output.files) {
    if (path.ends_with(".csv")) {
      auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
      if (!text) return std::unexpected(text.error());
      if (!text->contains("untitled-")) continue;
      const auto column =
          path == Content::kBestiaryPath ? "preview_archetype"
          : path == Content::kEnemiesPath || path == Content::kSpeciesPath
              ? "archetype"
              : "model";
      auto renamed = RenameColumnIds(*text, path, column, changes);
      if (!renamed) return std::unexpected(renamed.error());
      if (*renamed) pending.emplace(path, AsBytes(**renamed));
    } else if (path == Content::kBestiarySchemaPath) {
      if (auto schema = StagePreviewSchema(root, changes, pending); !schema) {
        return schema;
      }
    } else if (output.converter == Content::kZudArchetypeConverterName &&
               path.ends_with(".json") &&
               !path.ends_with(Content::kImageSidecarSuffix)) {
      auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
      if (!bytes) return std::unexpected(bytes.error());
      auto doc = Content::ParseJsonText(*bytes, path);
      if (!doc) return std::unexpected(doc.error());
      bool changed = false;
      for (const auto key : {"/weapon/model", "/shield/model"}) {
        const Json::json_pointer ref(key);
        if (!doc->contains(ref) || !doc->at(ref).is_string()) continue;
        const auto it = changes.find(doc->at(ref).get<std::string>());
        if (it == changes.end()) continue;
        doc->at(ref) = it->second;
        changed = true;
      }
      if (changed) {
        pending.emplace(path, AsBytes(Content::FormatJsonText(*doc) + "\n"));
      }
    }
  }
  return {};
}

Result<void> StageSceneOutput(const fs::path& root, const Output& previous,
                              const Changes& changes, ConverterBatch& batch,
                              Pending& pending) {
  auto output = previous;
  if (!output.alias_of.empty()) {
    if (auto target = changes.find(output.alias_of); target != changes.end()) {
      output.alias_of = target->second;
      output.note = "Compatibility alias of " + target->second;
    }
  } else if (auto name = changes.find(output.id); name != changes.end()) {
    const auto move =
        output.converter == Content::kEffectPackageConverter.name ? MoveEffect
        : output.converter == Content::kZudArchetypeConverterName ? MoveLoadout
        : output.converter == Content::kWepModelConverterName
            ? MoveWeaponShape
            : MoveSceneResource;
    if (auto moved = move(root, output, name->second, pending); !moved) {
      return moved;
    }
    batch.outputs.push_back(AliasOutputOf(output, previous.id));
  } else if (changes.begin()->first.starts_with("action.") &&
             (output.id == Content::kActionOutputId ||
              output.id == Content::kItemOutputId ||
              output.id == Content::kLearningOutputId ||
              output.id == Content::kEnemyCatalogOutputId)) {
    if (auto staged = StageActionIds(root, output, changes, pending); !staged) {
      return staged;
    }
  } else if (output.id == Content::kItemOutputId ||
             output.id == Content::kBestiaryId ||
             output.id == Content::kEnemyCatalogOutputId ||
             output.converter == Content::kZudArchetypeConverterName) {
    if (auto staged = StageEquipment(root, output, changes, pending); !staged) {
      return staged;
    }
  } else if (output.id == Content::kActionOutputId) {
    if (auto staged = StageEffectActions(root, output, changes, pending);
        !staged) {
      return staged;
    }
  } else if (output.id == Content::kEffectTemplatesId) {
    if (auto staged = StageTemplateNames(root, output, changes, pending);
        !staged) {
      return staged;
    }
  } else if (output.id == Content::kAnimationSetRequestsOutputId) {
    if (!std::ranges::contains(output.files,
                               Content::kAnimationSetRequestsPath)) {
      return std::unexpected(output.id + ": missing request table ownership");
    }
    if (auto table = StageSceneRequests(root, changes, pending); !table) {
      return table;
    }
  } else if (output.converter == Content::kEventScriptConverter.name ||
             output.converter == Content::kRoomConverterName) {
    if (auto scripts = StageScenePrograms(root, output, changes, pending);
        !scripts) {
      return scripts;
    }
  }
  batch.outputs.push_back(std::move(output));
  return {};
}

Result<void> StageSceneBatch(const fs::path& root,
                             const Content::ConversionManifest& manifest,
                             const Changes& changes, ConverterBatch& batch,
                             Pending& pending) {
  for (const auto& output : manifest.outputs) {
    if (output.converter != batch.name) continue;
    const auto size = pending.size();
    if (auto staged = StageSceneOutput(root, output, changes, batch, pending);
        !staged) {
      return staged;
    }
    if (pending.size() == size) continue;
    auto owned = output;
    if (changes.contains(output.id)) {
      const auto& target = batch.outputs.back();
      if (auto valid = CheckAuthoringOwnership(manifest, root, target, false);
          !valid) {
        return valid;
      }
    } else {
      std::erase_if(owned.files,
                    [&](const auto& file) { return !pending.contains(file); });
    }
    if (auto valid = CheckAuthoringOwnership(manifest, root, owned, false);
        !valid) {
      return valid;
    }
  }
  return {};
}

Result<Changes> NameAudioRecords(Json& assets,
                                 const Content::AssetCatalog& catalog) {
  Changes changes;
  for (auto& record : assets.at("assets")) {
    const auto source =
        record.at("provenance").at("disc_path").get<std::string>();
    const auto role = Content::ImportedAudioId(source);
    if (role.empty() || record.at("bytes") <= 1) continue;
    const auto prior = Content::AssetIdForDiscPath(source);
    if (!prior) return std::unexpected(source + ": invalid audio source");
    const auto id = std::format("asset.{}", role);
    if (record.at("id") == id && catalog.Find(*prior) == catalog.Find(id)) {
      changes.emplace(*prior, id);
      continue;
    }
    if (record.at("id") != *prior) continue;
    if (catalog.Find(id)) {
      return std::unexpected(id + ": audio ID already in use");
    }
    changes.emplace(*prior, id);
    record.at("id") = id;
    assets["schema_version"] = Content::kAssetCatalogSchemaVersion;
    assets["aliases"][*prior] = id;
  }
  if (assets.contains("aliases")) {
    for (auto& alias : assets.at("aliases")) {
      const auto found = changes.find(alias.get<std::string>());
      if (found != changes.end()) alias = found->second;
    }
  }
  return changes;
}

Result<Changes> StageAudioCatalogs(const fs::path& root, Pending& pending) {
  const std::string assets_path = std::format(
      "{}/{}", Content::kCatalogDirectory, Content::kAssetCatalogFile);
  const std::string audio_path = std::format(
      "{}/{}", Content::kCatalogDirectory, Content::kAudioCatalogFile);
  if (!fs::exists(root / Platform::Utf8Path(assets_path))) return Changes{};
  const auto catalog = Content::AssetCatalog::Load(root, 1);
  if (!catalog) return std::unexpected(catalog.error());
  auto load = [&root](const std::string& path) -> Result<Json> {
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
    if (!bytes) return std::unexpected(bytes.error());
    return Content::ParseJsonText(*bytes, path);
  };
  auto assets = load(assets_path);
  if (!assets) return std::unexpected(assets.error());
  auto audio = load(audio_path);
  if (!audio) return std::unexpected(audio.error());
  const auto before = *assets;
  const auto previous = *audio;
  auto changes = NameAudioRecords(*assets, *catalog);
  if (!changes) return std::unexpected(changes.error());
  for (const auto table : {"music", "sfx_banks", "wave_banks"}) {
    for (auto& entry : audio->at(table)) {
      RenameReference(entry, "asset", *changes);
    }
  }
  auto& menu = audio->at("menu");
  for (auto& sample : menu.at("sample_banks")) {
    const auto found = changes->find(sample.get<std::string>());
    if (found != changes->end()) sample = found->second;
  }
  RenameReference(menu, "effect_sample_bank", *changes);
  RenameReference(menu, "effect_programs", *changes);
  if (before == *assets && previous == *audio) return changes;
  const auto asset_text = Content::FormatJsonText(*assets) + "\n";
  const auto audio_text = Content::FormatJsonText(*audio) + "\n";
  if (auto valid =
          Content::AssetCatalog::Parse(asset_text, audio_text, root, 1);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (before != *assets) pending.emplace(assets_path, AsBytes(asset_text));
  if (previous != *audio) pending.emplace(audio_path, AsBytes(audio_text));
  return changes;
}

Result<void> StageZoneAudio(const fs::path& root,
                            const Content::ConversionManifest& manifest,
                            const Changes& changes, Pending& pending) {
  constexpr auto kZones = Content::ZoneTable::kZones;
  const auto path = Content::ZoneTablePath(kZones);
  const auto schema = Content::ZoneTableSchemaPath(kZones);
  const auto owner =
      std::ranges::find_if(manifest.outputs, [&](const Output& output) {
        return output.converter == Content::kZndTableConverterName &&
               std::ranges::contains(output.files, path);
      });
  if (owner == manifest.outputs.end()) return {};
  auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  bool changed = false;
  for (const auto field : {"music", "wave_bank"}) {
    auto renamed = RenameColumnIds(*text, path, field, changes);
    if (!renamed) return std::unexpected(renamed.error());
    if (*renamed) {
      *text = std::move(**renamed);
      changed = true;
    }
  }
  if (changed) pending.emplace(path, AsBytes(*text));
  if (!std::ranges::contains(owner->files, schema)) return {};
  auto original = Content::ReadTextFile(root / Platform::Utf8Path(schema));
  if (!original) return std::unexpected(original.error());
  const auto current =
      Content::FormatTableSchema(Content::ZoneTableSpec(kZones));
  auto prior = current;
  const auto restore = [&](std::string_view id, std::string_view old) {
    const auto pos = prior.find(id);
    if (pos != std::string::npos) prior.replace(pos, id.size(), old);
  };
  restore("asset.sequence.music.zone.wine-cellar", "asset.music.music016.dat");
  restore("asset.audio.bank.zone.wine-cellar", "asset.sound.wave0069.dat");
  if (*original == prior && prior != current) {
    pending.emplace(schema, AsBytes(current));
  }
  return {};
}

Result<std::size_t> PublishSceneChanges(
    const fs::path& root, const Content::ConversionManifest& manifest,
    const Changes& changes, std::span<const std::string_view> converters) {
  if (changes.empty()) return 0;
  Pending pending;
  std::vector<ConverterBatch> batches;
  for (const auto converter : converters) {
    const auto version = manifest.converters.find(converter);
    if (version == manifest.converters.end()) continue;
    auto& batch = batches.emplace_back(
        StartBatch(manifest, converter, version->second, false));
    if (auto staged = StageSceneBatch(root, manifest, changes, batch, pending);
        !staged) {
      return std::unexpected(staged.error());
    }
  }
  if (pending.empty()) return 0;
  std::vector<OutputBytes> files;
  for (const auto& [file, bytes] : pending) files.push_back({file, bytes});
  auto published = PublishPreparedBatches(root, manifest, batches, files);
  if (!published) return std::unexpected(published.error());
  return files.size() + 1;
}
}  // namespace

Result<std::size_t> UpgradeSceneSetIds(const fs::path& root) {
  const auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous ||
      !std::ranges::any_of((**previous).outputs, NeedsSceneName)) {
    return 0;
  }
  const auto& manifest = **previous;
  const auto entries = DataStore::LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  const auto names = ReadAnimationSetIdentities(root, *entries);
  if (!names) return std::unexpected(names.error());
  Changes changes;
  if (auto plan = PlanSceneNames(manifest, *names, changes); !plan) {
    return std::unexpected(plan.error());
  }
  constexpr std::array kConverters{
      Content::kEsqAnimationSetConverterName, Content::kEtmTextureConverterName,
      Content::kAnimationSetRequestsConverter.name,
      Content::kEventScriptConverter.name, Content::kRoomConverterName};
  return PublishSceneChanges(root, manifest, changes, kConverters);
}

Result<std::size_t> UpgradeSceneEffectIds(const fs::path& root) {
  const auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous) return 0;
  const auto& manifest = **previous;
  auto changes = ImportedEffectRenames();
  bool packages = false;
  for (const auto& output : manifest.outputs) {
    const auto it = changes.find(output.id);
    if (it == changes.end() || !output.alias_of.empty()) continue;
    if (output.converter != Content::kEffectPackageConverter.name ||
        manifest.Find(it->second)) {
      return std::unexpected(output.id + ": conflicting effect registration");
    }
    packages = true;
  }
  if (!packages) {
    if (!manifest.Find(Content::kEffectTemplatesId) ||
        !fs::exists(root / Platform::Utf8Path(Content::kEffectTemplatesPath))) {
      return 0;
    }
    constexpr std::array kTemplates{Content::kEffectTemplatesConverter.name};
    return PublishSceneChanges(root, manifest, changes, kTemplates);
  }
  constexpr std::array kConverters{Content::kEffectPackageConverter.name,
                                   Content::kEffectTemplatesConverter.name,
                                   Content::kActionCatalogConverter.name,
                                   Content::kEventScriptConverter.name,
                                   Content::kRoomConverterName};
  return PublishSceneChanges(root, manifest, changes, kConverters);
}

Result<std::size_t> UpgradeWeaponShapeIds(const fs::path& root) {
  const auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  const auto unnamed = [](const Output& output) {
    return output.alias_of.empty() &&
           output.converter == Content::kWepModelConverterName &&
           output.id.starts_with("model.weapon.untitled-");
  };
  if (!*previous || std::ranges::none_of((**previous).outputs, unnamed)) {
    return 0;
  }
  const auto& manifest = **previous;
  const auto entries = DataStore::LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  const auto names = ReadModelIdentities(root, *entries);
  if (!names) return std::unexpected(names.error());
  Changes changes;
  for (const auto& output : manifest.outputs) {
    if (!unnamed(output)) continue;
    const auto model = names->weapons.find(output.source);
    if (model == names->weapons.end()) continue;
    const auto& id = model->second.id;
    const auto old = names->previous_ids.find(id);
    if (old == names->previous_ids.end()) continue;
    if (old->second != output.id || manifest.Find(id)) {
      return std::unexpected(output.id + ": conflicting weapon registration");
    }
    changes.emplace(output.id, id);
  }
  constexpr std::array kConverters{
      Content::kWepModelConverterName, Content::kZudArchetypeConverterName,
      Content::kItemConverterName, Content::kEnemyCatalogConverter.name};
  return PublishSceneChanges(root, manifest, changes, kConverters);
}

Result<std::size_t> UpgradeArchetypeRoles(const fs::path& root) {
  auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  const auto unnamed = [](const Output& output) {
    return output.alias_of.empty() &&
           output.converter == Content::kZudArchetypeConverterName &&
           output.id.starts_with("archetype.untitled-");
  };
  if (!*previous || std::ranges::none_of((**previous).outputs, unnamed)) {
    return 0;
  }
  const auto& manifest = **previous;
  auto entries = DataStore::LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  auto names = ReadArchetypeIdentities(root, *entries);
  if (!names) return std::unexpected(names.error());
  Changes changes;
  for (const auto& output : manifest.outputs) {
    if (!unnamed(output)) continue;
    const auto found = names->find(output.source);
    if (found == names->end()) continue;
    const auto& id = found->second.id;
    auto old = PreviousArchetypeId(output.source, id);
    if (!old) return std::unexpected(old.error());
    if (old->empty()) continue;
    if (*old != output.id || manifest.Find(id)) {
      return std::unexpected(output.id +
                             ": conflicting archetype registration");
    }
    changes.emplace(output.id, id);
  }
  constexpr std::array kConverters{Content::kZudArchetypeConverterName,
                                   Content::kBestiaryConverter,
                                   Content::kEnemyCatalogConverter.name};
  return PublishSceneChanges(root, manifest, changes, kConverters);
}

Result<std::size_t> UpgradeAudioRoles(const fs::path& root) {
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  Pending pending;
  auto changes = StageAudioCatalogs(root, pending);
  if (!changes) return std::unexpected(changes.error());
  if (*loaded) {
    auto& manifest = **loaded;
    if (!changes->empty()) {
      if (auto staged = StageZoneAudio(root, manifest, *changes, pending);
          !staged) {
        return std::unexpected(staged.error());
      }
      for (const auto converter :
           {Content::kEventScriptConverter.name, Content::kRoomConverterName}) {
        const auto version = manifest.converters.find(converter);
        if (version == manifest.converters.end()) continue;
        auto batch = StartBatch(manifest, converter, version->second, false);
        if (auto staged =
                StageSceneBatch(root, manifest, *changes, batch, pending);
            !staged) {
          return std::unexpected(staged.error());
        }
      }
    }
    auto renamed = NameWaveBanks(manifest);
    if (!renamed) return std::unexpected(renamed.error());
    if (*renamed) {
      auto text = FormatConversionManifest(manifest);
      if (!text) return std::unexpected(text.error());
      pending.emplace(Content::kConversionManifestName, AsBytes(*text));
    }
  }
  std::vector<OutputBytes> files;
  for (const auto& [file, bytes] : pending) files.push_back({file, bytes});
  if (auto written = WriteOutputFiles(root, files); !written) {
    return std::unexpected(written.error());
  }
  return files.size();
}

Result<std::size_t> UpgradeActionRoles(const fs::path& root) {
  auto loaded = Content::LoadConversionManifest(root);
  if (!loaded) return std::unexpected(loaded.error());
  if (!*loaded) return 0;
  const auto& manifest = **loaded;
  const auto* owner = manifest.Find(Content::kActionOutputId);
  if (!owner) return 0;
  if (owner->converter != Content::kActionCatalogConverter.name ||
      !std::ranges::contains(owner->files, Content::kActionsPath)) {
    return std::unexpected(owner->id + ": missing action ownership");
  }
  auto text =
      Content::ReadTextFile(root / Platform::Utf8Path(Content::kActionsPath));
  if (!text) return std::unexpected(text.error());
  if (!text->contains("action.untitled-")) return 0;
  auto ids = Content::ReadActionIds(*text);
  if (!ids) return std::unexpected(ids.error());
  Changes changes;
  for (const auto& role : Content::PlaceholderActions()) {
    if (ids->at(role.legacy) == role.previous) {
      changes.emplace(role.previous, role.id);
    }
  }
  constexpr std::array kConverters{Content::kActionCatalogConverter.name,
                                   Content::kItemConverterName,
                                   Content::kLearningConverter.name,
                                   Content::kEnemyCatalogConverter.name,
                                   Content::kEventScriptConverter.name,
                                   Content::kRoomConverterName};
  return PublishSceneChanges(root, manifest, changes, kConverters);
}
}  // namespace VS::Extract
