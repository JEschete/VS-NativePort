#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/AnimationSet.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Extract/AnimationAuthoring.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/ShpModelConversion.hpp"

// The esq-json converter (ASSET_PIPELINE.md §6.2.2, #206): each OBJ\E*.ESQ
// shared animation set becomes a vs.animation-set JSON file under
// models\animation-sets\ (Content/AnimationSet.hpp), recorded in
// manifest.json.
//
// The game loads a set by its number through BATTLE.PRG's set file tables
// and binds each actor to the first entry whose selector is its model's kind
// (BATTLE.PRG's kind table) or its model number. The converter resolves that
// search once, offline: each entry records the actor models it binds
// (registration and legacy model number), so native loads use no kind table
// or entry order. It checks that every set is one the tables name, and that
// every entry binds a model files.tsv lists with the bones the entry animates.
// The output records BATTLE.PRG (the tables and the event stride table) and
// the models each set binds as dependencies. Each set takes its semantic id
// (AnimationSetNaming.hpp); the id its disc file suggests stays an alias.
namespace VS::Extract {

// The id a set's disc file suggests, animation-set.<directories>.<stem>,
// lowercase (OBJ/E001.ESQ -> animation-set.obj.e001): the set's id before
// semantic naming, now a compatibility alias in manifest.json.
[[nodiscard]] std::expected<std::string, std::string> LegacyAnimationSetId(
    std::string_view disc_path);

// The set file each set number of BATTLE.PRG `program`'s set file tables
// loads, for every number with sectors. Each must be a raw .ESQ of `entries`
// at that sector with that many sectors.
[[nodiscard]] std::expected<std::map<std::uint32_t, std::string>, std::string>
SharedSetFiles(const SourceFile& program,
               std::span<const Content::DataStore::Entry> entries);

// The game's event stride table (kSeqEventLengthsAt), read from BATTLE.PRG
// `program`, which must be long enough to hold it.
[[nodiscard]] std::expected<SeqEventTable, std::string> ProgramEventTable(
    const SourceFile& program);

struct EsqConversion {
  SourceFile set;
  std::string id;  // animation-set.entrance-to-darkness
  SeqEventTable events;
  // BATTLE.PRG and the models the set binds, sorted by source.
  std::vector<Content::SourceDependency> dependencies;
  // Each entry's joint hierarchy and the actor models it binds, by entry.
  std::vector<Content::AnimationSkeleton> skeletons{};
  std::vector<std::vector<Content::AnimationSetActorModel>> actor_models{};
  // The model each entry's texture row is for, by entry; empty when the entry
  // has no texture row.
  std::vector<std::string> texture_models{};
};

// Moves version 5 and 6 sets to explicit actor models (and version 5 sets to
// skeleton contracts), derived from their verified sources; edits and labels
// are kept, and a set the sources do not verify fails without writing.
[[nodiscard]] std::expected<AnimationAuthoringReport, std::string>
UpgradeAnimationSetBindings(const std::filesystem::path& root);

// Moves version 7 sets to their semantic ids: renames each file, keeps the
// id its disc file suggests as an alias and rewrites the request table's set
// ids. Edits are kept; a run interrupted after moving files resumes.
[[nodiscard]] std::expected<AnimationAuthoringReport, std::string>
UpgradeAnimationSetIds(const std::filesystem::path& root);

// Stage one reference column without publishing until all owners are ready.
[[nodiscard]] std::expected<std::optional<std::string>, std::string>
RenameRequestIds(
    std::string_view text, std::string_view column,
    const std::map<std::string, std::string, std::less<>>& renamed);

// Replaces every id `renamed` maps in `column` of the animation set request
// table under `root`; whether it rewrote the table (false without one).
[[nodiscard]] std::expected<bool, std::string> RenameAnimationSetRequestIds(
    const std::filesystem::path& root, std::string_view column,
    const std::map<std::string, std::string, std::less<>>& renamed);

// One set's JSON file and manifest entry. The ESQ must decode strictly, and
// the file must read back to the same document and rebuild the exact source
// bytes.
[[nodiscard]] std::expected<ConvertedModel, std::string> ConvertEsqAnimationSet(
    const EsqConversion& conversion);

// Converts every ESQ files.tsv lists under `root`, then records them in
// root\manifest.json. An output whose source, dependencies and converter
// version are unchanged and whose file exists is kept as it is (so edits to
// it survive) unless `force`. Every set converts before anything is written.
[[nodiscard]] std::expected<ModelConversionReport, std::string>
ConvertDiscAnimationSets(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
