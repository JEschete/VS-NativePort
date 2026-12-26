#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/ActionCategoryCatalog.hpp"
#include "Content/AssetCatalog.hpp"
#include "Content/AssetHandle.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/CreditsFontCatalog.hpp"
#include "Content/CreditsTimeline.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Content/FieldLocationCatalog.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/LearningCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/PuzzleChallengeCatalog.hpp"
#include "Content/StatusCatalog.hpp"
#include "Content/WorkshopRecipes.hpp"
#include "Core/Types.hpp"

namespace VS::Content {

class EnemyCatalog;

enum class SourceVerification { kCached, kFull };

struct SourceVerificationStats {
  std::size_t cache_hits = 0;
  std::size_t files_hashed = 0;
  u64 bytes_hashed = 0;
};

struct ConversionRequirement {
  std::string_view id;
  ConverterVersion converter;
};

// The extracted game data: what VS.Extract wrote from the user's disc
// (Native\data by default, never committed). Files keep their disc paths under
// disc\; files.tsv lists each one's first sector, size and form ("raw" = the
// disc file as is; otherwise the converted file's extension, e.g. "mkv" for
// MOV/TITLE.STR.mkv; "stream" = an interleaved file not converted), so code
// that still addresses the disc by sector finds it. catalogs\ holds the asset
// catalog (AssetCatalog.hpp), the runtime contract migrated consumers read
// assets through instead of sectors.
class DataStore {
 public:
  // Exclusive, stack-nested override of the process-wide service. Keeps the
  // exact previous instance alive (including borrowed Entry pointers), then
  // restores ownership without reopening its files. Not concurrent with Open,
  // other overrides, or readers whose current-store lifetime is not guarded.
  class ScopedOverride {
   public:
    ScopedOverride();
    ~ScopedOverride();
    ScopedOverride(const ScopedOverride&) = delete;
    ScopedOverride& operator=(const ScopedOverride&) = delete;
    ScopedOverride(ScopedOverride&&) = delete;
    ScopedOverride& operator=(ScopedOverride&&) = delete;

    void Restore() noexcept;

   private:
    std::shared_ptr<DataStore> m_previous_;
    bool m_active_ = true;
  };

  static constexpr u32 kDataSectorBytes = 2048;
  struct Entry {
    std::string path;  // disc path, e.g. "TITLE/TITLE.PRG"
    u32 lba = 0;
    u32 size = 0;
    std::string form;  // "raw", or the converted form

    u32 SectorCount() const;
    bool ContainsSector(u32 sector) const;
  };

  static constexpr const char* ManifestName = "files.tsv";

  // Reads root's files.tsv alone (the asset importer's input), sorted by lba.
  static std::expected<std::vector<Entry>, std::string> LoadManifest(
      const std::filesystem::path& root);
  // Owned resource metadata for converter preflight: file/conversion manifests
  // and the asset catalog only. Does not load gameplay/text catalogs, publish
  // caches or replace Get(). Resource readers still validate their payloads.
  // Shares Open's nonconcurrent asset-generation contract.
  static std::expected<std::unique_ptr<DataStore>, std::string> LoadResources(
      const std::filesystem::path& root);
  // Schema/file declarations for all registered table families, including a
  // pending manifest. Validates registration and enemy file ownership, not
  // source freshness, table contents or resources; performs no file/cache I/O.
  static std::expected<std::vector<CatalogTableSource>, std::string>
  CatalogSources(const ConversionManifest& manifest);
  // Opens the process-wide store (used by the C API in Content/DataAccess.h):
  // the manifest and, when root\catalogs\ holds assets.json or audio.json,
  // the asset catalog, which must then load. Each open catalog gets a fresh
  // handle generation. Catalog tables listed in manifest.json must load too.
  static std::expected<void, std::string> Open(
      const std::filesystem::path& root);
  // Open for read-only callers that repeatedly need the same extracted data
  // (the Debug test suite's real-data fixtures): the first call opens `root`;
  // later calls publish that same store again, with the same asset handle
  // generation, until files.tsv or manifest.json changes or the store is
  // evicted. The latest asset catalog stays shared independently of a bounded
  // cache of lightweight stores without assets. Relative, absolute and dotted
  // spellings of one directory are the same root. Use Open for a fresh
  // generation or a store to edit. Not concurrent with Open or overrides.
  static std::expected<void, std::string> OpenShared(
      const std::filesystem::path& root);
  static const DataStore* Get();

  const std::filesystem::path& Root() const { return m_root_; }
  const std::vector<Entry>& Entries() const { return m_entries_; }
  const Entry* Find(std::string_view path) const;
  const Entry* FindBySector(
      u32 lba) const;  // the file whose sectors include `lba`
  std::filesystem::path FileOf(const Entry& e) const;

  bool Read(const Entry& e, u64 offset, std::span<u8> out) const;
  std::expected<std::vector<u8>, std::string> ReadAll(const Entry& e) const;

  // Null when the store has no asset catalog files (synthetic test stores).
  [[nodiscard]] const AssetCatalog* Catalog() const {
    return m_catalog_ ? &*m_catalog_ : nullptr;
  }
  // The game and tools that play from this store need its catalog; the error
  // says how to make one.
  [[nodiscard]] std::expected<void, std::string> RequireCatalog() const;
  // Requires the converters used by native runtime consumers and verifies
  // that each standalone TIM, effect FBC and FBT, workshop SYD, actor SHP,
  // SEQ and WEP, and sound bank has a current output (source and dependency
  // hashes) whose files are present, and that each XA track and movie has an
  // output whose files are present. Empty placeholder files need none.
  // Original sources may reuse validated size/time/hash stamps. kFull ignores
  // stamp hits; native authoring files never use timestamp-only validation.
  [[nodiscard]] std::expected<void, std::string> RequireConversions(
      SourceVerification verification = SourceVerification::kCached,
      SourceVerificationStats* statistics = nullptr) const;
  // Validate one stable-ID output, including its physical alias owner.
  // Rehash original sources/dependencies without using or publishing stamps;
  // callers still decode and validate the current authored payload.
  [[nodiscard]] std::expected<void, std::string> RequireConversion(
      std::string_view id, ConverterVersion converter) const;
  // Fully verify selected outputs, hashing shared sources once within this
  // call only. Independent calls rehash, including after metadata-preserving
  // edits.
  [[nodiscard]] std::expected<void, std::string> RequireConversionOutputs(
      std::span<const ConversionRequirement> outputs,
      SourceVerificationStats* statistics = nullptr) const;
  [[nodiscard]] const ConversionManifest* Conversions() const {
    return m_conversion_manifest_ ? &*m_conversion_manifest_ : nullptr;
  }
  // The workshop recipe tables (catalogs\menu\), or null when manifest.json
  // lists none (synthetic test stores, data from before the tables).
  [[nodiscard]] const WorkshopRecipeCatalog* WorkshopRecipes() const {
    return m_workshop_recipes_ ? &*m_workshop_recipes_ : nullptr;
  }
  [[nodiscard]] const MaterialCatalog* Materials() const {
    return m_materials_ ? &*m_materials_ : nullptr;
  }
  // The item definitions (catalogs\items\items.csv), or null when manifest.json
  // lists none. Instances share ownership, so they outlive a replaced store.
  [[nodiscard]] const ItemCatalog* Items() const { return m_items_.get(); }
  [[nodiscard]] std::shared_ptr<const ItemCatalog> ItemsShared() const {
    return m_items_;
  }
  [[nodiscard]] const EnemyCatalog* Enemies() const { return m_enemies_.get(); }
  [[nodiscard]] std::shared_ptr<const EnemyCatalog> EnemiesShared() const {
    return m_enemies_;
  }
  [[nodiscard]] const LearningCatalog* Learning() const {
    return m_learning_ ? &*m_learning_ : nullptr;
  }
  [[nodiscard]] const StatusCatalog* StatusRules() const {
    return m_status_ ? &*m_status_ : nullptr;
  }
  [[nodiscard]] const ActionCategoryCatalog* ActionCategories() const {
    return m_action_categories_ ? &*m_action_categories_ : nullptr;
  }
  [[nodiscard]] const ActionCatalog* Actions() const {
    return m_actions_ ? &*m_actions_ : nullptr;
  }
  // An action's game-text name (EncodeActionName) by runtime index: original
  // actions, then native ones. Derived from Actions() at load and kept for the
  // store's lifetime, so presentation can borrow it; null outside the catalog.
  [[nodiscard]] const ActionNameBytes* ActionName(int runtime_index) const {
    return runtime_index >= 0 && static_cast<std::size_t>(runtime_index) <
                                     m_action_names_.size()
               ? &m_action_names_[static_cast<std::size_t>(runtime_index)]
               : nullptr;
  }
  [[nodiscard]] std::span<const ActionNameBytes> ActionNames() const {
    return m_action_names_;
  }
  // Resolve the named effect at presentation. Zero means an explicit "none";
  // an unpublished action or effect has no result.
  [[nodiscard]] std::optional<std::uint16_t> ActionEffect(
      int runtime_index) const;
  // The clear results screen's tables (catalogs\ending\), or null when
  // manifest.json lists none.
  [[nodiscard]] const EndingResultsCatalog* EndingResults() const {
    return m_ending_results_ ? &*m_ending_results_ : nullptr;
  }
  // The staff roll's font metrics (catalogs\ending\credits-font.csv), or null
  // when manifest.json lists none.
  [[nodiscard]] const CreditsFont* CreditsFontMetrics() const {
    return m_credits_font_ ? &*m_credits_font_ : nullptr;
  }
  // The staff roll's credits timeline (catalogs\ending\credits-timeline.json),
  // or null when manifest.json lists none.
  [[nodiscard]] const CreditsTimeline* StaffRollTimeline() const {
    return m_credits_timeline_ ? &*m_credits_timeline_ : nullptr;
  }
  // The field's locations and countable rooms (catalogs\world\), or null when
  // manifest.json lists none.
  [[nodiscard]] const FieldLocationCatalog* FieldLocations() const {
    return m_field_locations_ ? &*m_field_locations_ : nullptr;
  }
  [[nodiscard]] const PuzzleChallengeCatalog* PuzzleChallenges() const {
    return m_puzzle_challenges_ ? &*m_puzzle_challenges_ : nullptr;
  }
  [[nodiscard]] const NativeTextAssets* SaveText() const {
    return m_save_text_ ? &*m_save_text_ : nullptr;
  }
  [[nodiscard]] const CatalogDatabase* CatalogTables() const {
    return m_catalog_tables_ ? &*m_catalog_tables_ : nullptr;
  }
  // Reads `asset` into `out` as the original's whole-sector load did: its
  // bytes, then zeros. Refuses an asset this store's catalog did not issue
  // and a destination past the asset's load size.
  [[nodiscard]] std::expected<void, std::string> ReadAsset(
      AssetHandle asset, std::span<u8> out) const;

 private:
  std::filesystem::path m_root_;
  std::vector<Entry> m_entries_;  // sorted by lba
  std::optional<AssetCatalog> m_catalog_;
  std::optional<ConversionManifest> m_conversion_manifest_;
  std::optional<WorkshopRecipeCatalog> m_workshop_recipes_;
  std::optional<MaterialCatalog> m_materials_;
  std::shared_ptr<const ItemCatalog> m_items_;
  std::shared_ptr<const EnemyCatalog> m_enemies_;
  std::optional<LearningCatalog> m_learning_;
  std::optional<StatusCatalog> m_status_;
  std::optional<ActionCategoryCatalog> m_action_categories_;
  std::optional<ActionCatalog> m_actions_;
  std::vector<ActionNameBytes> m_action_names_;
  EffectIds m_effect_ids_;
  std::optional<EndingResultsCatalog> m_ending_results_;
  std::optional<CreditsFont> m_credits_font_;
  std::optional<CreditsTimeline> m_credits_timeline_;
  std::optional<FieldLocationCatalog> m_field_locations_;
  std::optional<PuzzleChallengeCatalog> m_puzzle_challenges_;
  std::optional<NativeTextAssets> m_save_text_;
  std::optional<CatalogDatabase> m_catalog_tables_;
};

}  // namespace VS::Content
