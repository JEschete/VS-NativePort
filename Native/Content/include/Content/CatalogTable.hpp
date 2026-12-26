#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// CSV gameplay tables (ASSET_PIPELINE.md §1.1, §4): one table per file, each
// described by a <table>.schema.json that lists its columns' types, ranges and
// references. Reading is strict: the header names every column exactly once
// (in any order), with an optional informational display_name column. Each
// gameplay cell holds its column's type within its range, and the
// key columns are unique together. Errors give the file, line and column, so
// a typo is reported instead of being read as zero.
namespace VS::Content {

inline constexpr std::string_view kCsvSuffix = ".csv";
inline constexpr std::string_view kTableSchemaSuffix = ".schema.json";
inline constexpr std::uint32_t kTableSchemaVersion = 1;

enum class ColumnType : std::uint8_t {
  kId,         // a content id (IsContentId)
  kInteger,    // a decimal integer within [minimum, maximum]
  kReference,  // the id of a row in the table `references` names
  kBytes,      // `maximum` bytes as lowercase hexadecimal, two digits each
  kEnum,       // a named value; numeric aliases are accepted for legacy imports
  kFlags,      // named set members separated by '|'; "none" is the empty set
  kText,       // readable text without control characters; empty only when
               // optional
};

struct EnumValue {
  std::int64_t code;
  std::string_view name;
};

// One of the value lists of an enum column whose meaning depends on another
// cell of its row: rows whose selector cell is one of `when` name `values`.
struct EnumVariant {
  std::span<const std::string_view> when;
  std::span<const EnumValue> values;
};

struct ColumnSpec {
  std::string_view name;
  ColumnType type = ColumnType::kInteger;
  std::int64_t minimum = 0;
  std::int64_t maximum = 0;     // kBytes: the byte count
  std::string_view references;  // kReference only
  std::string_view description;
  // For integers these are optional names, not a closed domain.
  std::span<const EnumValue> enumeration{};
  std::string_view legacy_name{};
  // An empty value is absent, distinct from numeric zero or named "none".
  // IDs remain required. For references/text, absence means no row/text.
  bool optional = false;
  // kEnum: earlier names of renamed values, by code. Cells may still spell
  // them; they read, and authoring normalizes them, as the current name.
  std::span<const EnumValue> legacy_values{};
  // kEnum: when `variants` is not empty, the row's cell in column `selector`
  // picks the variant whose values the cell names; `enumeration` is unused.
  std::string_view selector{};
  std::span<const EnumVariant> variants{};
  // Optional references only: "none" explicitly clears an inherited value,
  // while an empty cell still means no override. Opt-in per column.
  bool allow_none = false;
};

inline constexpr std::string_view kNoneReference = "none";
[[nodiscard]] constexpr bool IsExplicitNoneReference(const ColumnSpec& column,
                                                     std::string_view cell) {
  return column.type == ColumnType::kReference && column.optional &&
         column.allow_none && cell == kNoneReference;
}

// An enum column over values coded 0 to size - 1.
constexpr ColumnSpec EnumColumn(std::string_view name,
                                std::span<const EnumValue> values,
                                std::string_view description) {
  return {.name = name,
          .type = ColumnType::kEnum,
          .minimum = 0,
          .maximum = static_cast<std::int64_t>(values.size()) - 1,
          .references = {},
          .description = description,
          .enumeration = values};
}

struct TableSpec {
  std::string_view name;  // the file stem, e.g. combination-blade-results
  std::string_view description;
  std::span<const ColumnSpec> columns;
  std::span<const std::string_view> key;  // unique together
  std::string_view legacy_alias_prefix{};
};

// One CSV record: its first line in the file and its fields.
struct CsvRecord {
  std::size_t line = 0;
  std::vector<std::string> fields;
};

// RFC 4180 records: comma-separated, '"'-quoted fields with "" for a quote,
// CRLF or LF line ends. A leading UTF-8 byte order mark and blank lines are
// ignored. Errors name `file` and the line.
[[nodiscard]] std::expected<std::vector<CsvRecord>, std::string> ParseCsv(
    std::string_view text, std::string_view file);
// The records as CSV with LF line ends, quoting only fields that need it.
[[nodiscard]] std::string FormatCsv(
    std::span<const std::vector<std::string>> records);

// One data row in the spec's column order. Numeric/enum/flags values are in
// `values`, meaningful only for nonempty cells; absent and textual cells hold
// 0 there. Optional display_name metadata is not part of these cells, so it
// cannot change a consumer's column positions.
struct TableRow {
  std::size_t line = 0;
  std::vector<std::string> cells;
  std::vector<std::int64_t> values;
  std::string source;
};

// "<file>:<line>: column '<column>': <problem>".
[[nodiscard]] std::string CellError(std::string_view file, std::size_t line,
                                    std::string_view column,
                                    std::string_view problem);

// The values `column` names in a row whose cells, in `columns` order, begin
// with `cells`: the enumeration, or for a column with variants the variant
// its selector cell picks (none when no variant lists that cell, or the row
// has no selector cell yet).
[[nodiscard]] std::span<const EnumValue> RowDomain(
    std::span<const ColumnSpec> columns, const ColumnSpec& column,
    std::span<const std::string> cells);

// The data rows of `text` checked against `spec`. References are checked
// for their id syntax only (an optional reference may also be empty); the
// caller resolves them.
[[nodiscard]] std::expected<std::vector<TableRow>, std::string> ReadTable(
    const TableSpec& spec, std::string_view text, std::string_view file);
// Validates cells already ordered by the spec, retaining their source location.
[[nodiscard]] std::expected<TableRow, std::string> ReadTableRow(
    const TableSpec& spec, std::span<const std::string> cells,
    std::string_view file, std::size_t line);
// Expands a table keyed by `id`, with an optional self-reference `extends`.
// Empty optional fields inherit; present scalars (including zero/none and
// references to whole lists) replace. IDs and parent links never inherit.
// Call after layer merging, before typed validation/cache publication.
// Refuses duplicate IDs, missing parents, cycles and invalid merged rows.
// Keeps input order and child source locations; does not modify its inputs.
// Required final fields and join-table/map merges remain the typed loader's
// responsibility.
[[nodiscard]] std::expected<std::vector<TableRow>, std::string>
ExpandTableInheritance(const TableSpec& spec, std::span<const TableRow> rows);

// The same expansion with its validated graph, for joined-map inheritance.
// All indices refer to rows in input order; order visits parents first.
struct TableInheritance {
  std::vector<TableRow> rows;
  std::vector<std::optional<std::size_t>> parents;
  std::vector<std::size_t> order;
};
[[nodiscard]] std::expected<TableInheritance, std::string>
ResolveTableInheritance(const TableSpec& spec, std::span<const TableRow> rows);
// `rows` (cells in the spec's column order) under the spec's header.
[[nodiscard]] std::string FormatTable(
    const TableSpec& spec, std::span<const std::vector<std::string>> rows);

// The <table>.schema.json text, ending in a newline.
[[nodiscard]] std::string FormatTableSchema(const TableSpec& spec);

[[nodiscard]] std::string FormatFlags(std::span<const EnumValue> domain,
                                      std::uint32_t flags);
// The bits `text` names as FormatFlags writes them: "none", or '|'-joined
// names; refuses an unknown or repeated name and an empty member.
[[nodiscard]] std::expected<std::uint32_t, std::string> ParseFlags(
    std::span<const EnumValue> domain, std::string_view text);

struct NormalizedTable {
  std::string text;
  std::size_t renamed_columns = 0;
  std::size_t named_values = 0;
};

// Rewrites only legacy header aliases and enum spellings, retaining labels,
// column/row order and all other cells. Already canonical text is unchanged.
[[nodiscard]] std::expected<NormalizedTable, std::string> NormalizeTableText(
    const TableSpec& spec, const std::string& text, std::string_view file);

}  // namespace VS::Content
