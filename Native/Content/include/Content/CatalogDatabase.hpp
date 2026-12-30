#pragma once

#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "Content/CatalogTable.hpp"

namespace VS::Content {

[[nodiscard]] std::expected<std::vector<std::filesystem::path>, std::string>
LoadCatalogLayerRoots(const std::filesystem::path& root);

struct CatalogTableSource {
  TableSpec spec;
  std::filesystem::path file;  // Relative to each data/layer root.
};

struct PendingCatalogTable {
  std::filesystem::path file;  // Must name one declared base table.
  std::string csv;
};

// Identities from a separately validated producer (for example archetype
// JSON), not a second authored CSV table. Load snapshots these sets into
// read-only SQL identity tables and includes them in the cache contract.
struct CatalogIdentitySource {
  std::string table;
  std::vector<std::string> ids;
};

struct CatalogConflict {
  std::string table;
  std::string key;
  std::string previous_source;
  std::string winning_source;
};

// CSV is authoritative. Unchanged content can open a compiled SQLite cache
// read-only; otherwise a private immutable database is built.
// catalog-layers.json optionally lists patch/mod roots in increasing
// precedence.
class CatalogDatabase {
 public:
  ~CatalogDatabase();
  CatalogDatabase(CatalogDatabase&&) noexcept;
  CatalogDatabase& operator=(CatalogDatabase&&) noexcept;
  CatalogDatabase(const CatalogDatabase&) = delete;
  CatalogDatabase& operator=(const CatalogDatabase&) = delete;

  [[nodiscard]] static std::expected<CatalogDatabase, std::string> Load(
      const std::filesystem::path& root,
      std::span<const CatalogTableSource> sources, bool use_cache = true,
      std::span<const CatalogIdentitySource> identities = {});
  // Compile just these tables with their patches, ignoring other families'
  // patches. A partial database must never replace the gameplay cache.
  [[nodiscard]] static std::expected<CatalogDatabase, std::string> LoadSubset(
      const std::filesystem::path& root,
      std::span<const CatalogTableSource> sources,
      std::span<const CatalogIdentitySource> identities);
  // Compile pending base CSVs with their declared schemas, unchanged base
  // tables and current layers. Never reads/writes the cache or replaces files;
  // typed consumers must validate this snapshot before converter publication.
  [[nodiscard]] static std::expected<CatalogDatabase, std::string> Preview(
      const std::filesystem::path& root,
      std::span<const CatalogTableSource> sources,
      std::span<const PendingCatalogTable> pending,
      std::span<const CatalogIdentitySource> identities = {});
  [[nodiscard]] std::expected<std::vector<TableRow>, std::string> Read(
      const TableSpec& spec) const;
  [[nodiscard]] std::span<const CatalogConflict> Conflicts() const;
  [[nodiscard]] bool CacheHit() const;
  // Only publish after typed consumers have validated the compiled records.
  // Base/patch files are never written; publication is an atomic replacement.
  [[nodiscard]] std::expected<void, std::string> PublishCache() const;

 private:
  enum class Mode { kCached, kUncached, kPreview, kSubset };
  [[nodiscard]] static std::expected<CatalogDatabase, std::string> Compile(
      const std::filesystem::path& root,
      std::span<const CatalogTableSource> sources,
      std::span<const CatalogIdentitySource> identities, Mode mode,
      std::span<const PendingCatalogTable> pending);
  struct State;
  explicit CatalogDatabase(std::unique_ptr<State> state);
  std::unique_ptr<State> state_;
};

}  // namespace VS::Content
