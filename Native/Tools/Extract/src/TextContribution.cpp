#include "Extract/TextContribution.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Content/NativeText.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Content::JsonDocument;
struct ContributionState {
  JsonDocument catalog;
  JsonDocument owners;
  bool upgrading = false;
};

std::expected<JsonDocument, std::string> ReadJson(
    const std::filesystem::path& root, std::string_view path) {
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  return Content::ParseJsonText(*bytes, path);
}

std::expected<Content::SourceDependency, std::string> ReadSourceStamp(
    const Content::JsonMembers& members) {
  auto source = members.String("source");
  auto hash = members.String("source_sha256");
  if (!source || !hash || source->empty() ||
      !Content::IsLowercaseSha256(*hash)) {
    return std::unexpected(members.Where("source") +
                           ": invalid contributor source/hash");
  }
  return Content::SourceDependency{std::move(*source), std::move(*hash)};
}

std::expected<std::vector<Content::SourceDependency>, std::string> OwnerSources(
    const Content::JsonMembers& owner) {
  auto primary = ReadSourceStamp(owner);
  if (!primary) return std::unexpected(primary.error());
  std::vector<Content::SourceDependency> sources{std::move(*primary)};
  const auto* dependencies = owner.Find("dependencies");
  if (dependencies == nullptr) return sources;
  const auto where = owner.Where("dependencies");
  if (!dependencies->is_array()) {
    return std::unexpected(where + ": expected an array");
  }
  for (std::size_t index = 0; index < dependencies->size(); ++index) {
    const Content::JsonMembers item(dependencies->at(index),
                                    where + "[" + std::to_string(index) + "]");
    if (auto known = item.Only({"source", "source_sha256"}); !known) {
      return std::unexpected(known.error());
    }
    auto dependency = ReadSourceStamp(item);
    if (!dependency) return std::unexpected(dependency.error());
    if (dependency->source == sources.front().source ||
        (sources.size() > 1 && sources.back().source >= dependency->source)) {
      return std::unexpected(
          where +
          ": dependencies must be sorted without repeats or primary "
          "source ('" +
          dependency->source + "')");
    }
    sources.push_back(std::move(*dependency));
  }
  return sources;
}

std::expected<void, std::string> ValidateOwners(const JsonDocument& owners,
                                                std::int64_t version) {
  if (!owners.is_object()) {
    return std::unexpected(
        "text/strings.import.json: owners must be an object");
  }
  std::set<std::string> ids;
  for (const auto& item : owners.items()) {
    const Content::JsonMembers owner(item.value(), item.key());
    auto keys = owner.Get("ids");
    if (!keys || !(*keys)->is_array()) {
      return std::unexpected(item.key() + ": invalid text ownership record");
    }
    if (version == 1 && owner.Find("dependencies") != nullptr) {
      return std::unexpected(owner.Where("dependencies") +
                             ": not supported by ownership version 1");
    }
    if (auto sources = OwnerSources(owner); !sources) {
      return std::unexpected(sources.error());
    }
    for (const auto& id : **keys) {
      if (!id.is_string() || !ids.insert(id.get<std::string>()).second) {
        return std::unexpected(item.key() +
                               ": duplicate or invalid owned text ID");
      }
    }
  }
  return {};
}

std::expected<ContributionState, std::string> LoadState(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous) {
  const auto* existing = previous.Find(kTextCatalogId);
  ContributionState state{
      {{"schema", "vs.strings"},
       {"schema_version", 1},
       {"font", Content::kSaveFontId},
       {"scale", 1},
       {"strings", JsonDocument::object()}},
      JsonDocument::object(),
      existing == nullptr && previous.Find(Content::kSaveTextId) != nullptr};
  auto claims = Content::CheckNativeTextCatalogOwnership(
      previous, state.upgrading ? Content::kSaveTextId : kTextCatalogId);
  if (!claims) return std::unexpected(claims.error());
  if (existing != nullptr || state.upgrading) {
    auto old = ReadJson(root, Content::kSaveTextPath);
    if (!old) return std::unexpected(old.error());
    const auto serialized = Content::FormatJsonText(*old);
    auto valid =
        Content::ParseNativeStrings(std::as_bytes(std::span(serialized)));
    if (!valid) return std::unexpected(valid.error());
    state.catalog = std::move(*old);
  }
  if (existing != nullptr) {
    auto ownership = ReadJson(root, kTextOwnershipPath);
    if (!ownership) return std::unexpected(ownership.error());
    const Content::JsonMembers members(*ownership,
                                       std::string(kTextOwnershipPath));
    auto schema = members.String("schema");
    auto version = members.Integer("schema_version", 1, 2);
    auto owners = members.Get("owners");
    if (!schema || *schema != "vs.text-contributions" || !version || !owners) {
      return std::unexpected("text/strings.import.json: invalid ownership");
    }
    if (auto valid = ValidateOwners(**owners, *version); !valid) {
      return std::unexpected(valid.error());
    }
    state.owners = **owners;
  }
  return state;
}

std::expected<void, std::string> Merge(ContributionState& state,
                                       const TextContribution& contribution,
                                       bool force) {
  std::set<std::string> owned;
  auto dependencies = JsonDocument::array();
  for (const auto& source : contribution.dependencies) {
    dependencies.push_back(
        {{"source", source.source}, {"source_sha256", source.source_sha256}});
  }
  bool unchanged = false;
  if (state.owners.contains(contribution.owner)) {
    const auto& owner = state.owners.at(contribution.owner);
    for (const auto& id : owner["ids"]) owned.insert(id.get<std::string>());
    const bool same_dependencies = owner.contains("dependencies")
                                       ? owner["dependencies"] == dependencies
                                       : contribution.dependencies.empty();
    unchanged = same_dependencies &&
                owner["source"] == contribution.source.source &&
                owner["source_sha256"] == contribution.source.source_sha256;
  }
  auto& strings = state.catalog["strings"];
  if (!contribution.strings.is_object()) {
    return std::unexpected("text contribution: expected a string map");
  }
  for (const auto& [from, to] : contribution.renames) {
    const std::string old(from);
    const std::string id(to);
    if (!unchanged || !owned.contains(old) || !strings.contains(old) ||
        strings.contains(id) || contribution.strings.contains(old) ||
        !contribution.strings.contains(id)) {
      return std::unexpected(old + ": conflicting text owner migration to " +
                             id);
    }
    auto value = strings.at(old);
    strings.erase(old);
    strings[id] = std::move(value);
    owned.erase(old);
    owned.insert(id);
  }
  JsonDocument ids = JsonDocument::array();
  for (const auto& item : contribution.strings.items()) {
    if (!item.key().starts_with(contribution.prefix) ||
        !item.value().is_string()) {
      return std::unexpected(item.key() + ": invalid contributor ID/value");
    }
    const bool adopted = state.upgrading && contribution.owner == "save" &&
                         item.key().starts_with("text.save.");
    if (strings.contains(item.key()) && !owned.contains(item.key()) &&
        !adopted) {
      return std::unexpected(item.key() + ": text contribution ID collision");
    }
    if (force || (!unchanged && !adopted)) strings[item.key()] = item.value();
    ids.push_back(item.key());
  }
  if (force || !unchanged) {
    for (const auto& id : owned) {
      if (!contribution.strings.contains(id)) strings.erase(id);
    }
  }
  state.owners[contribution.owner] = {
      {"source", contribution.source.source},
      {"source_sha256", contribution.source.source_sha256},
      {"dependencies", std::move(dependencies)},
      {"ids", ids}};
  return {};
}

std::expected<Content::ConversionOutput, std::string> Registration(
    const JsonDocument& owners) {
  Content::ConversionOutput output{
      .id = std::string(kTextCatalogId),
      .source = {},
      .source_sha256 = {},
      .converter = std::string(kTextCatalogConverter),
      .files = {std::string(Content::kSaveTextPath),
                std::string(kTextOwnershipPath)},
      .dependencies = {},
      .note =
          "Shared native text; per-ID contributor ownership is recorded in "
          "strings.import.json. Authored values live only in strings.en.json.",
      .alias_of = {}};
  std::map<std::string, std::string> sources;
  for (const auto& item : owners.items()) {
    auto stamps = OwnerSources(Content::JsonMembers(item.value(), item.key()));
    if (!stamps) return std::unexpected(stamps.error());
    for (const auto& stamp : *stamps) {
      const auto [found, added] =
          sources.emplace(stamp.source, stamp.source_sha256);
      if (!added && found->second != stamp.source_sha256) {
        return std::unexpected(stamp.source +
                               ": inconsistent text source hashes");
      }
      if (output.source.empty()) {
        output.source = stamp.source;
        output.source_sha256 = stamp.source_sha256;
      }
    }
  }
  for (const auto& [source, hash] : sources) {
    if (source != output.source) output.dependencies.push_back({source, hash});
  }
  return output;
}

void AddChangedFile(PreparedTextContribution& prepared,
                    const std::filesystem::path& root, std::string_view path,
                    const JsonDocument& json) {
  auto old = ReadJson(root, path);
  if (old && *old == json) return;
  const auto text = Content::FormatJsonText(json) + "\n";
  const auto bytes = std::as_bytes(std::span(text));
  prepared.files.push_back({std::string(path), {bytes.begin(), bytes.end()}});
}
}  // namespace

std::expected<PreparedTextContribution, std::string> PrepareTextContribution(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    const TextContribution& contribution, bool force) {
  return PrepareTextContributions(root, previous, std::span(&contribution, 1),
                                  force);
}

std::expected<PreparedTextContribution, std::string> PrepareTextContributions(
    const std::filesystem::path& root,
    const Content::ConversionManifest& previous,
    std::span<const TextContribution> contributions, bool force) {
  if (contributions.empty()) {
    return std::unexpected("text contributions: missing source owners");
  }
  auto state = LoadState(root, previous);
  if (!state) return std::unexpected(state.error());
  std::set<std::string> owners;
  for (const auto& contribution : contributions) {
    if (!owners.insert(contribution.owner).second) {
      return std::unexpected(contribution.owner +
                             ": duplicate text contributor");
    }
    if (auto merged = Merge(*state, contribution, force); !merged) {
      return std::unexpected(merged.error());
    }
  }
  if (auto valid = ValidateOwners(state->owners, 2); !valid) {
    return std::unexpected(valid.error());
  }
  auto registration = Registration(state->owners);
  if (!registration) return std::unexpected(registration.error());
  PreparedTextContribution prepared{
      StartBatch(previous, kTextCatalogConverter, 1, force),
      {},
      Content::FormatJsonText(state->catalog) + "\n"};
  if (auto valid = Content::ParseNativeStrings(
          std::as_bytes(std::span(prepared.catalog_json)));
      !valid) {
    return std::unexpected(valid.error());
  }
  prepared.batch.outputs.push_back(std::move(*registration));
  AddChangedFile(prepared, root, Content::kSaveTextPath, state->catalog);
  AddChangedFile(prepared, root, kTextOwnershipPath,
                 {{"schema", "vs.text-contributions"},
                  {"schema_version", 2},
                  {"owners", state->owners}});
  return prepared;
}
}  // namespace VS::Extract
