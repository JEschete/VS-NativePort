#include "Extract/AnimationAuthoring.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "Content/ActorAnimation.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/AnimationSet.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/JsonText.hpp"
#include "Content/SeqEventForms.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Extract/AnimationSetNaming.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/ModelAuthoring.hpp"
#include "Extract/ModelNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/ZudConversion.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
namespace fs = std::filesystem;
using Json = Content::JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;

// A converter or schema version the named event form replaces.
using VersionStep = AuthoringVersionStep;

constexpr std::uint32_t kNamedEventsVersion = 2;
constexpr std::uint32_t kMappedSetVersion = 3;
constexpr std::uint32_t kNamedMotionSetVersion = 4;
constexpr std::uint32_t kTextureRegionSetVersion = 5;

// The versions that wrote events as [frame, op, arguments...] arrays. A
// character model moves to the version that still numbers its polygons
// (UpgradeModelAuthoring), and an archetype to the version that still numbers
// its header (UpgradeArchetypeAuthoring); those name them next.
constexpr std::array kConverters{
    VersionStep{.name = Content::kShpModelConverterName,
                .from = 2,
                .to = kNumberedPolygonShpVersion},
    VersionStep{.name = Content::kSeqAnimationConverterName,
                .from = 1,
                .to = kNamedEventsVersion},
    VersionStep{.name = Content::kEsqAnimationSetConverterName,
                .from = 1,
                .to = kMappedSetVersion},
    VersionStep{.name = Content::kEsqAnimationSetConverterName,
                .from = 2,
                .to = kMappedSetVersion},
    VersionStep{.name = Content::kZudArchetypeConverterName,
                .from = 1,
                .to = kNumberedHeaderArchetypeVersion},
};
constexpr std::array kSchemas{
    VersionStep{.name = Content::kShpModelSchema,
                .from = 2,
                .to = kNumberedPolygonShpVersion},
    VersionStep{.name = Content::kActorAnimationSchema,
                .from = 1,
                .to = kNamedEventsVersion},
    VersionStep{.name = Content::kAnimationSetSchema,
                .from = 1,
                .to = kMappedSetVersion},
    VersionStep{.name = Content::kActorArchetypeSchema,
                .from = 1,
                .to = kNumberedHeaderArchetypeVersion},
};

constexpr std::array kMotionConverters{
    VersionStep{Content::kSeqAnimationConverterName, kNamedEventsVersion,
                kLegacySeqAnimationVersion},
    VersionStep{Content::kEsqAnimationSetConverterName, kMappedSetVersion,
                kNamedMotionSetVersion},
    VersionStep{Content::kShpModelConverterName, 5, kByteLayoutShpVersion},
    VersionStep{Content::kZudArchetypeConverterName, 5, kByteLayoutShpVersion},
};
constexpr std::array kMotionSchemas{
    VersionStep{Content::kActorAnimationSchema, kNamedEventsVersion,
                Content::kActorAnimationSchemaVersion},
    VersionStep{Content::kAnimationSetSchema, kMappedSetVersion,
                kNamedMotionSetVersion},
    VersionStep{Content::kShpModelSchema, 5, kByteLayoutShpVersion},
    VersionStep{Content::kActorArchetypeSchema, kNamedHeaderArchetypeVersion,
                kItemNumberArchetypeSchemaVersion},
};

// The versions that wrote gimmick commands as numbers, which the current ones
// name (Content/SeqEventForms.hpp kGimmickCommand). Only the bank and
// archetype converters write the op.
constexpr std::array kGimmickConverters{
    VersionStep{Content::kSeqAnimationConverterName,
                kSemanticSeqAnimationVersion,
                Content::kSeqAnimationConverterVersion},
    VersionStep{Content::kZudArchetypeConverterName, kReadableArchetypeVersion,
                kItemNumberArchetypeVersion},
};
constexpr std::array kGimmickSchemas{
    VersionStep{Content::kActorAnimationSchema, kNamedEventsVersion,
                Content::kActorAnimationSchemaVersion},
    VersionStep{Content::kActorArchetypeSchema, kNamedHeaderArchetypeVersion,
                kItemNumberArchetypeSchemaVersion},
};

constexpr std::int64_t kByteMax = std::numeric_limits<std::uint8_t>::max();
constexpr std::int64_t kWordMax = std::numeric_limits<std::uint16_t>::max();
// A legacy event is its frame and op, then its arguments.
constexpr std::size_t kLegacyHeader = 2;

const VersionStep* FindStep(std::span<const VersionStep> steps,
                            std::string_view name) {
  for (const VersionStep& step : steps) {
    if (step.name == name) return &step;
  }
  return nullptr;
}

Result<Content::SeqEvent> LegacyEventOf(const Json& json,
                                        const std::string& where) {
  if (!json.is_array() || json.size() < kLegacyHeader) {
    return std::unexpected(std::format(
        "{} must be an array of a frame, an op and its arguments", where));
  }
  Content::SeqEvent event;
  auto frame = AuthoringNumber(json[0], kWordMax, where + "[0]");
  if (!frame) return std::unexpected(frame.error());
  event.frame = static_cast<std::uint16_t>(*frame);
  auto op = AuthoringNumber(json[1], kByteMax, where + "[1]");
  if (!op) return std::unexpected(op.error());
  event.op = static_cast<std::uint8_t>(*op);
  for (std::size_t index = kLegacyHeader; index < json.size(); ++index) {
    auto argument = AuthoringNumber(json[index], kByteMax,
                                    std::format("{}[{}]", where, index));
    if (!argument) return std::unexpected(argument.error());
    event.arguments.push_back(static_cast<std::uint8_t>(*argument));
  }
  return event;
}

Result<Content::EsqFile> ImportedSet(const fs::path& root,
                                     const Content::AnimationSetDocument& set) {
  auto source = ReadSource(root, set.source);
  if (!source) return std::unexpected(source.error());
  if (HashOf(*source) != set.source_sha256) {
    return std::unexpected(set.source + ": source hash changed during upgrade");
  }
  auto program = ReadSource(root, "BATTLE/BATTLE.PRG");
  if (!program) return std::unexpected(program.error());
  constexpr auto kEnd =
      Content::kSeqEventLengthsAt + Content::kSeqEventLengthCount;
  if (program->bytes.size() < kEnd) {
    return std::unexpected("BATTLE/BATTLE.PRG is shorter than its event table");
  }
  std::array<std::uint8_t, Content::kSeqEventLengthCount> lengths{};
  const auto table = std::span(program->bytes)
                         .subspan(Content::kSeqEventLengthsAt, lengths.size());
  std::ranges::transform(table, lengths.begin(), [](std::byte byte) {
    return std::to_integer<std::uint8_t>(byte);
  });
  return Content::DecodeEsqFile(source->bytes, lengths);
}

Result<Json> SetValidationForm(const Json& node, const std::string& where) {
  Json current = node;
  if (current.value("schema_version", 0) != kNamedMotionSetVersion) {
    return current;
  }
  current["schema_version"] = kTextureRegionSetVersion;
  const auto entries = current.find("entries");
  if (entries != current.end() && entries->is_array()) {
    for (std::size_t index = 0; index < entries->size(); ++index) {
      auto& entry = (*entries)[index];
      if (!entry.is_object()) continue;
      const Content::JsonMembers members(
          entry, std::format("{}.entries[{}]", where, index));
      if (auto only =
              members.Only({"selector", "texture_row", "bones", "bank"});
          !only) {
        return std::unexpected(only.error());
      }
      auto row = members.Get("texture_row");
      if (!row) return std::unexpected(row.error());
      Json named = Json::object();
      for (auto member = entry.begin(); member != entry.end(); ++member) {
        if (member.key() == "texture_row") {
          named["source_texture_row"] = member.value();
          named["texture_region"] = nullptr;
        } else {
          named[member.key()] = member.value();
        }
      }
      entry = std::move(named);
    }
  }
  return current;
}

Result<void> UpgradeSetMappings(const fs::path& root, Json& json,
                                const std::string& where) {
  Json current = json;
  if (auto named = UpgradeMotionDocument(current, where); !named) {
    return std::unexpected(named.error());
  }
  auto form = SetValidationForm(current, where);
  if (!form) return std::unexpected(form.error());
  auto set = Content::AnimationSetUpgradeSourceOf(*form, where);
  if (!set) return std::unexpected(set.error());
  std::optional<Content::EsqFile> original;
  const auto& entries = set->document.entries;
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const auto& entry = entries[index];
    const auto& bank = entry.animation.bank;
    for (std::size_t animation = 0; animation < bank.map.size(); ++animation) {
      const auto* clip =
          std::get_if<std::optional<std::uint8_t>>(&bank.map[animation]);
      if (clip == nullptr || !*clip || **clip < bank.clips.size()) continue;
      if (!original) {
        auto imported = ImportedSet(root, set->document);
        if (!imported) return std::unexpected(imported.error());
        original = std::move(*imported);
      }
      const auto source = std::ranges::find(
          original->entries, entry.source_selector,
          [](const Content::EsqEntry& candidate) {
            return std::optional<std::uint16_t>(candidate.selector);
          });
      const Content::SeqUnavailable* unavailable = nullptr;
      if (source != original->entries.end() &&
          animation < source->animation.bank.map.size()) {
        unavailable = std::get_if<Content::SeqUnavailable>(
            &source->animation.bank.map[animation]);
      }
      if (unavailable == nullptr || unavailable->source_clip != **clip) {
        return std::unexpected(std::format(
            "{}.entries[{}].bank.map[{}] names missing clip {}, not an "
            "original unavailable mapping",
            where, index, animation, **clip));
      }
      json["entries"][index]["bank"]["map"][animation] = {
          {"unavailable_source_clip", **clip}};
    }
  }
  return {};
}

class Upgrader {
 public:
  Upgrader(const fs::path& root, AnimationAuthoringReport& report)
      : root_(root), report_(report) {}

  // Moves every document under `node` still at its previous version to the
  // current one, naming the events of those documents' scripts.
  Result<void> Walk(Json& node, bool converting, const std::string& where) {
    if (node.is_array()) {
      for (std::size_t index = 0; index < node.size(); ++index) {
        auto walked =
            Walk(node[index], converting, std::format("{}[{}]", where, index));
        if (!walked) return walked;
      }
      return {};
    }
    if (!node.is_object()) return {};
    bool upgrade_set = false;
    auto current = DocumentVersion(node, where, upgrade_set);
    if (!current) return std::unexpected(current.error());
    if (*current) converting = !**current;
    for (auto member = node.begin(); member != node.end(); ++member) {
      const std::string at = std::format("{}.{}", where, member.key());
      if (converting && member.key() == "events" && member->is_array()) {
        if (auto named = NameEvents(*member, at); !named) {
          return named;
        }
      } else if (auto walked = Walk(*member, converting, at); !walked) {
        return walked;
      }
    }
    return upgrade_set ? UpgradeSetMappings(root_, node, where)
                       : Result<void>{};
  }

 private:
  // Whether `node` is a document already at its current version, or nothing
  // when it is no document this migration knows; a previous version moves to
  // the current one.
  Result<std::optional<bool>> DocumentVersion(Json& node,
                                              const std::string& where,
                                              bool& upgrade_set) {
    const auto schema = node.find("schema");
    if (schema == node.end() || !schema->is_string()) return std::nullopt;
    const VersionStep* step =
        FindStep(kSchemas, schema->get_ref<const std::string&>());
    if (step == nullptr) return std::nullopt;
    const auto version = node.find("schema_version");
    const std::optional<std::int64_t> number =
        version == node.end() ? std::nullopt
                              : Content::JsonWholeNumber(*version);
    const auto* final = FindStep(kMotionSchemas, step->name);
    if ((step->name == Content::kAnimationSetSchema && number &&
         *number >= kTextureRegionSetVersion &&
         *number <= Content::kAnimationSetSchemaVersion) ||
        number == step->to ||
        (final != nullptr && number && *number > step->to &&
         *number <= final->to)) {
      return true;
    }
    upgrade_set = step->name == Content::kAnimationSetSchema;
    if (upgrade_set && number == 2) {
      *version = step->to;
      ++report_.documents;
      return true;
    }
    if (number != step->from) {
      return std::unexpected(
          std::format("{}.schema_version must be {} or {} for {}", where,
                      step->from, step->to, step->name));
    }
    *version = step->to;
    ++report_.documents;
    return false;
  }

  Result<void> NameEvents(Json& events, const std::string& where) {
    for (std::size_t index = 0; index < events.size(); ++index) {
      const std::string at = std::format("{}[{}]", where, index);
      auto event = LegacyEventOf(events[index], at);
      if (!event) return std::unexpected(event.error());
      Json named = Content::SeqEventJson(*event);
      auto back = Content::SeqEventOf(named, at);
      if (!back) return std::unexpected(back.error());
      if (*back != *event) {
        return std::unexpected(
            std::format("{} does not read back from its named form", at));
      }
      events[index] = std::move(named);
      ++report_.events;
    }
    return {};
  }

  const fs::path& root_;
  AnimationAuthoringReport& report_;
};

bool IsJsonFile(std::string_view file) {
  return file.ends_with(".json") || file.ends_with(Content::kGltfSuffix);
}

Result<void> NameCommands(Json& commands, const std::string& where) {
  if (!commands.is_array()) {
    return std::unexpected(where + " must be an array");
  }
  if (commands.empty() || commands.front().is_object()) return {};
  constexpr std::size_t kFields = 1 + Content::kSeqAxes;
  constexpr std::size_t kZField = 3;
  if (commands.size() % kFields != 0) {
    return std::unexpected(where + " must hold frames, x, y, z groups");
  }
  Json named = Json::array();
  for (std::size_t at = 0; at < commands.size(); at += kFields) {
    named.push_back({{"frames", commands[at]},
                     {"delta_per_frame",
                      {{"x", commands[at + 1]},
                       {"y", commands[at + 2]},
                       {"z", commands[at + kZField]}}}});
  }
  commands = std::move(named);
  return {};
}

// Names the gimmick commands the versions before
// Content::kActorAnimationSchemaVersion wrote as numbers; a command with no
// name keeps its number (Content/SeqEventForms.hpp kGimmickCommand).
void NameGimmickCommands(Json& events) {
  if (!events.is_array()) return;
  for (auto& event : events) {
    const auto op = event.is_object() ? event.find("op") : event.end();
    if (op == event.end() || !op->is_string()) continue;
    const auto* form =
        Content::FindSeqEventForm(op->get_ref<const std::string&>());
    if (form == nullptr || form->skipped) continue;
    for (const Content::SeqEventField& field : form->Fields()) {
      if (field.kind != Content::SeqEventFieldKind::kGimmickCommand) continue;
      const auto value = event.find(std::string(field.name));
      if (value == event.end()) continue;
      const std::optional<std::int64_t> number =
          Content::JsonWholeNumber(*value);
      if (!number || *number < 0 || *number > kByteMax) continue;
      if (const auto name = Content::SeqGimmickCommandName(
              static_cast<std::uint8_t>(*number))) {
        *value = std::string(*name);
      }
    }
  }
}

Result<void> NameBankFields(Json& bank, const std::string& where) {
  if (!bank.is_object() || !bank.contains("clips") ||
      !bank.contains("motion") || !bank["clips"].is_array() ||
      !bank["motion"].is_array()) {
    return std::unexpected(where + " must hold clip and motion arrays");
  }
  for (std::size_t index = 0; index < bank["clips"].size(); ++index) {
    auto& clip = bank["clips"][index];
    if (!clip.is_object() || !clip.contains("flags")) {
      return std::unexpected(
          std::format("{}.clips[{}].flags is missing", where, index));
    }
    auto& flags = clip["flags"];
    if (!flags.is_array()) {
      auto bits = AuthoringNumber(
          flags, Content::kSeqHasInitialScales | Content::kSeqHasScaleTracks,
          std::format("{}.clips[{}].flags", where, index));
      if (!bits) return std::unexpected(bits.error());
      flags = Content::SeqClipFlagsJson(static_cast<std::uint8_t>(*bits));
    }
  }
  for (std::size_t index = 0; index < bank["motion"].size(); ++index) {
    auto& element = bank["motion"][index];
    if (!element.is_object()) continue;
    if (const auto events = element.find("events"); events != element.end()) {
      NameGimmickCommands(*events);
    }
    if (!element.contains("commands")) continue;
    auto named =
        NameCommands(element["commands"],
                     std::format("{}.motion[{}].commands", where, index));
    if (!named) return named;
  }
  return {};
}

enum class MotionForm { kOther, kLegacy, kNamed };

Result<void> ValidateMotionDocument(const Json& node,
                                    const std::string& where) {
  const auto& schema = node["schema"].get_ref<const std::string&>();
  if (schema == Content::kActorAnimationSchema) {
    auto read = Content::ActorAnimationOf(node, where);
    if (!read) return std::unexpected(read.error());
  } else if (schema == Content::kAnimationSetSchema) {
    if (Content::JsonWholeNumber(node.at("schema_version")) ==
        std::int64_t{Content::kAnimationSetSchemaVersion}) {
      auto read = Content::AnimationSetOf(node, where);
      if (!read) return std::unexpected(read.error());
      return {};
    }
    auto form = SetValidationForm(node, where);
    if (!form) return std::unexpected(form.error());
    auto read = Content::AnimationSetUpgradeSourceOf(*form, where);
    if (!read) return std::unexpected(read.error());
  } else if (schema == Content::kActorArchetypeSchema) {
    if (Content::JsonWholeNumber(node.at("schema_version")) ==
        std::int64_t{Content::kActorArchetypeSchemaVersion}) {
      auto read = Content::ActorArchetypeOf(node, where);
      if (!read) return std::unexpected(read.error());
      return {};
    }
    auto read = ItemNumberArchetypeOf(node, where);
    if (!read) return std::unexpected(read.error());
  } else if (schema == Content::kShpModelSchema) {
    const Content::JsonMembers members(node, where);
    Content::ShpModel model;
    auto header = ReadUpgradingModelHeader(node, where, model);
    if (!header) return std::unexpected(header.error());
    auto embedded = members.Get("sequence");
    if (!embedded) return std::unexpected(embedded.error());
    auto owned = members.Get("sequences");
    if (!owned) return std::unexpected(owned.error());
    if (!(*owned)->is_array()) {
      return std::unexpected(members.Where("sequences") + " must be an array");
    }
  }
  return {};
}

Result<MotionForm> MotionDocumentVersion(Json& node,
                                         std::span<const VersionStep> schemas,
                                         const std::string& where,
                                         std::size_t& documents) {
  const auto schema = node.find("schema");
  if (schema == node.end() || !schema->is_string()) return MotionForm::kOther;
  const auto* step = FindStep(schemas, schema->get_ref<const std::string&>());
  if (step == nullptr) return MotionForm::kOther;
  const auto version = node.find("schema_version");
  const auto number =
      version == node.end() ? std::nullopt : Content::JsonWholeNumber(*version);
  if (number == step->to || (step->name == Content::kAnimationSetSchema &&
                             number && *number >= kTextureRegionSetVersion &&
                             *number <= Content::kAnimationSetSchemaVersion)) {
    return MotionForm::kNamed;
  }
  // Naming is idempotent, so a version between the steps names what it still
  // numbers.
  if (number && *number >= step->from && *number < step->to) {
    *version = step->to;
    ++documents;
    return MotionForm::kLegacy;
  }
  if (number && *number > 0 && *number < step->from) {
    return MotionForm::kOther;
  }
  return std::unexpected(std::format(
      "{}.schema_version must be from {} to {} for motion authoring", where,
      step->from, step->to));
}

Result<void> WalkMotion(Json& node, MotionForm form,
                        std::span<const VersionStep> schemas,
                        const std::string& where, std::size_t& documents) {
  if (node.is_array()) {
    for (std::size_t index = 0; index < node.size(); ++index) {
      auto walked = WalkMotion(node[index], form, schemas,
                               std::format("{}[{}]", where, index), documents);
      if (!walked) return walked;
    }
    return {};
  }
  if (!node.is_object()) return {};
  if (node.contains("schema")) {
    auto document = MotionDocumentVersion(node, schemas, where, documents);
    if (!document) return std::unexpected(document.error());
    form = *document;
  }
  for (auto member = node.begin(); member != node.end(); ++member) {
    const auto at = std::format("{}.{}", where, member.key());
    if (form != MotionForm::kOther &&
        (member.key() == "bank" ||
         (member.key() == "sequence" && !member->is_null()))) {
      if (form == MotionForm::kLegacy) {
        auto named = NameBankFields(*member, at);
        if (!named) return named;
      }
      auto parsed = Content::SeqBankOf(*member, at);
      if (!parsed) return std::unexpected(parsed.error());
      continue;
    }
    auto walked = WalkMotion(*member, form, schemas, at, documents);
    if (!walked) return walked;
  }
  if (node.contains("schema") && form != MotionForm::kOther) {
    return ValidateMotionDocument(node, where);
  }
  return {};
}

// Moves every document of `schemas` under `json` to its step's `to` version,
// naming what its banks still number; the documents moved.
Result<std::size_t> UpgradeMotionDocuments(Json& json,
                                           std::span<const VersionStep> schemas,
                                           const std::string& where) {
  std::size_t documents = 0;
  auto walked = WalkMotion(json, MotionForm::kOther, schemas, where, documents);
  if (!walked) return std::unexpected(walked.error());
  return documents;
}

std::expected<AnimationAuthoringReport, std::string> UpgradeMotionOutputs(
    const fs::path& root, std::span<const VersionStep> converters,
    std::span<const VersionStep> schemas) {
  AnimationAuthoringReport report;
  auto written = UpgradeConverterOutputs(
      root, converters, IsJsonFile,
      [&](const std::string& file, Json& json) -> Result<bool> {
        auto changed = UpgradeMotionDocuments(json, schemas, file);
        if (!changed) return std::unexpected(changed.error());
        report.documents += *changed;
        return *changed != 0;
      });
  if (!written) return std::unexpected(written.error());
  report.written = *written;
  return report;
}

Result<Content::AnimationSetTextureBinding> ImportedTextureBinding(
    const Content::EsqFile& original, std::uint8_t row,
    const Content::ConversionManifest& manifest, const std::string& where) {
  const Content::EsqEntry* region = nullptr;
  std::uint8_t first_row = 0;
  for (const auto& entry : original.entries) {
    if (!entry.texture_row || *entry.texture_row > row) continue;
    if (region == nullptr || *entry.texture_row > first_row) {
      region = &entry;
      first_row = *entry.texture_row;
    } else if (*entry.texture_row == first_row) {
      return std::unexpected(where + ": ambiguous original texture regions");
    }
  }
  if (region == nullptr) {
    return std::unexpected(where +
                           ": row precedes every original texture region");
  }
  const auto source =
      ShpLenderPath(static_cast<std::int16_t>(region->selector));
  const Content::ConversionOutput* model = nullptr;
  for (const auto& output : manifest.outputs) {
    if (output.source != source ||
        output.converter != Content::kShpModelConverterName) {
      continue;
    }
    if (model != nullptr) {
      return std::unexpected(where + ": ambiguous native model " + source);
    }
    model = &output;
  }
  if (model == nullptr || model->id.empty()) {
    return std::unexpected(where + ": missing native model registration for " +
                           source);
  }
  return Content::AnimationSetTextureBinding{
      .model_id = model->id,
      .origin_y = static_cast<std::uint32_t>(row - first_row)};
}

Result<bool> UpgradeTextureBindings(const fs::path& root, Json& json,
                                    const Content::ConversionManifest& manifest,
                                    const std::string& where) {
  const Content::JsonMembers members(json, where);
  const auto version =
      members.Unsigned("schema_version", Content::kAnimationSetSchemaVersion);
  if (!version) return std::unexpected(version.error());
  if (*version == Content::kAnimationSetSchemaVersion) {
    auto current = Content::AnimationSetOf(json, where);
    if (!current) return std::unexpected(current.error());
    return false;
  }
  if (*version > kNamedMotionSetVersion) {
    auto current = Content::AnimationSetUpgradeSourceOf(json, where);
    if (!current) return std::unexpected(current.error());
    return false;
  }
  if (*version != kNamedMotionSetVersion) {
    return std::unexpected(where + ": texture bindings need a version 4 set");
  }
  auto current = SetValidationForm(json, where);
  if (!current) return std::unexpected(current.error());
  auto document = Content::AnimationSetUpgradeSourceOf(*current, where);
  if (!document) return std::unexpected(document.error());
  std::optional<Content::EsqFile> original;
  const auto& entries = document->document.entries;
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const auto& row = entries[index].source_texture_row;
    if (!row) continue;
    if (!original) {
      auto imported = ImportedSet(root, document->document);
      if (!imported) return std::unexpected(imported.error());
      original = std::move(*imported);
    }
    const auto binding = ImportedTextureBinding(
        *original, *row, manifest,
        std::format("{}.entries[{}].texture_row", where, index));
    if (!binding) return std::unexpected(binding.error());
    (*current)["entries"][index]["texture_region"] =
        Json{{"model", binding->model_id}, {"origin_y", binding->origin_y}};
  }
  if (auto valid = Content::AnimationSetUpgradeSourceOf(*current, where);
      !valid) {
    return std::unexpected(valid.error());
  }
  json = std::move(*current);
  return true;
}

Result<AnimationAuthoringReport> UpgradeSharedTextureAuthoring(
    const fs::path& root) {
  const auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  if (!*manifest) return AnimationAuthoringReport{};
  constexpr std::array kSteps{
      VersionStep{Content::kEsqAnimationSetConverterName,
                  kNamedMotionSetVersion, kTextureRegionSetVersion}};
  AnimationAuthoringReport report;
  auto written = UpgradeConverterOutputs(
      root, kSteps, IsJsonFile,
      [&](const std::string& file, Json& json) -> Result<bool> {
        auto changed = UpgradeTextureBindings(root, json, **manifest, file);
        if (!changed) return std::unexpected(changed.error());
        if (*changed) ++report.documents;
        return changed;
      });
  if (!written) return std::unexpected(written.error());
  report.written = *written;
  return report;
}

// The files `takes` accepts of every output whose converter is at its step's
// `from` version, moving those converters to their `to` versions; whether any
// moved. Other versions are left for the converters to reconvert.
bool PlanFiles(Content::ConversionManifest& manifest,
               std::span<const VersionStep> steps,
               const std::function<bool(std::string_view)>& takes,
               std::set<std::string>& files) {
  bool moved = false;
  for (const VersionStep& step : steps) {
    const auto found = manifest.converters.find(step.name);
    if (found == manifest.converters.end() || found->second != step.from) {
      continue;
    }
    found->second = step.to;
    moved = true;
    for (const Content::ConversionOutput& output : manifest.outputs) {
      if (output.converter != step.name) continue;
      for (const std::string& file : output.files) {
        if (takes(file)) files.insert(file);
      }
    }
  }
  return moved;
}

std::expected<bool, std::string> PrepareJsonOutput(
    const fs::path& root, const fs::path& destination, const std::string& file,
    const std::function<std::expected<bool, std::string>(Json&)>& edit) {
  const fs::path path = root / Platform::Utf8Path(file);
  std::error_code error;
  if (!fs::exists(path, error)) {
    if (error) {
      return std::unexpected(Platform::PathText(path) + ": " + error.message());
    }
    return false;
  }
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, file);
  if (!json) return std::unexpected(json.error());
  auto edited = edit(*json);
  if (!edited || !*edited) return edited;
  const std::string text = Content::FormatJsonText(*json) + "\n";
  const std::array outputs{
      OutputBytes{.name = file, .bytes = std::as_bytes(std::span(text))}};
  if (auto written = WriteOutputFiles(destination, outputs); !written) {
    return std::unexpected(written.error());
  }
  return true;
}

}  // namespace

std::expected<bool, std::string> EditJsonOutput(
    const fs::path& root, const std::string& file,
    const std::function<std::expected<bool, std::string>(Json&)>& edit) {
  return PrepareJsonOutput(root, root, file, edit);
}

Json LabeledJson(const Json& numbered, Json named) {
  const auto label = numbered.find(std::string(Content::kDisplayName));
  if (label == numbered.end()) return named;
  Json labeled = Json::object();
  labeled[std::string(Content::kDisplayName)] = *label;
  for (auto member = named.begin(); member != named.end(); ++member) {
    labeled[member.key()] = std::move(member.value());
  }
  return labeled;
}

std::expected<std::int64_t, std::string> AuthoringNumber(
    const Json& value, std::int64_t max, const std::string& where) {
  const std::optional<std::int64_t> number = Content::JsonWholeNumber(value);
  if (!number || *number < 0 || *number > max) {
    return std::unexpected(
        std::format("{} must be a whole number from 0 to {}", where, max));
  }
  return *number;
}

std::expected<std::size_t, std::string> UpgradeConverterOutputs(
    const fs::path& root, std::span<const AuthoringVersionStep> steps,
    const std::function<bool(std::string_view)>& takes,
    const std::function<Result<bool>(const std::string&, Json&)>& upgrade) {
  auto manifest = Content::LoadConversionManifest(root);
  if (!manifest) return std::unexpected(manifest.error());
  if (!*manifest) return 0;
  std::set<std::string> files;
  if (!PlanFiles(**manifest, steps, takes, files)) return 0;
  OutputStaging staging;
  auto destination = staging.Create(root);
  if (!destination) return std::unexpected(destination.error());
  std::size_t written = 0;
  // One file at a time: the character models alone are over 100 MB of JSON.
  for (const std::string& file : files) {
    auto edited = PrepareJsonOutput(root, *destination, file, [&](Json& json) {
      return upgrade(file, json);
    });
    if (!edited) return std::unexpected(edited.error());
    if (*edited) ++written;
  }
  if (auto published = WriteRegisteredFiles(root, **manifest, staging.Files());
      !published) {
    return std::unexpected(published.error());
  }
  return written + 1;
}

std::expected<AnimationAuthoringReport, std::string> UpgradeAnimationAuthoring(
    const fs::path& root) {
  AnimationAuthoringReport report;
  auto written = UpgradeConverterOutputs(
      root, kConverters, IsJsonFile,
      [&](const std::string& file, Json& json) -> Result<bool> {
        const std::size_t before = report.documents;
        Upgrader upgrader(root, report);
        if (auto walked = upgrader.Walk(json, false, file); !walked) {
          return std::unexpected(walked.error());
        }
        return report.documents != before;
      });
  if (!written) return std::unexpected(written.error());
  report.written = *written;
  auto motion = UpgradeMotionAuthoring(root);
  if (!motion) return std::unexpected(motion.error());
  report.documents += motion->documents;
  report.written += motion->written;
  auto textures = UpgradeSharedTextureAuthoring(root);
  if (!textures) return std::unexpected(textures.error());
  report.documents += textures->documents;
  report.written += textures->written;
  auto bindings = UpgradeAnimationSetBindings(root);
  if (!bindings) return std::unexpected(bindings.error());
  report.documents += bindings->documents;
  report.written += bindings->written;
  auto ids = UpgradeAnimationSetIds(root);
  if (!ids) return std::unexpected(ids.error());
  report.written += ids->written;
  auto textures_named = UpgradeActorTextureIds(root);
  if (!textures_named) return std::unexpected(textures_named.error());
  report.written += textures_named->written;
  auto scenes = UpgradeSceneSetIds(root);
  if (!scenes) return std::unexpected(scenes.error());
  report.written += *scenes;
  return report;
}

std::expected<std::size_t, std::string> UpgradeMotionDocument(
    Json& json, const std::string& where) {
  return UpgradeMotionDocuments(json, kMotionSchemas, where);
}

std::expected<AnimationAuthoringReport, std::string> UpgradeMotionAuthoring(
    const fs::path& root) {
  return UpgradeMotionOutputs(root, kMotionConverters, kMotionSchemas);
}

std::expected<AnimationAuthoringReport, std::string> UpgradeGimmickAuthoring(
    const fs::path& root) {
  return UpgradeMotionOutputs(root, kGimmickConverters, kGimmickSchemas);
}

}  // namespace VS::Extract
