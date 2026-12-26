// CSV gameplay tables (CatalogTable.hpp).
#include "Content/CatalogTable.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Content/ConversionManifest.hpp"
#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {

constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";
constexpr std::size_t kNotFound = std::string_view::npos;
// Separates key cells; ids and integers never hold it.
constexpr char kKeySeparator = '\x1f';
constexpr unsigned char kSpace = 0x20;
constexpr unsigned char kDelete = 0x7F;

// Where ParseCsv is in the text.
struct CsvCursor {
  std::string_view text;
  std::string_view file;
  std::size_t at = 0;
  std::size_t line = 1;

  [[nodiscard]] bool AtEnd() const { return at >= text.size(); }
  [[nodiscard]] bool At(char value) const {
    return !AtEnd() && text[at] == value;
  }
  [[nodiscard]] bool AtCrLf() const {
    return At('\r') && at + 1 < text.size() && text[at + 1] == '\n';
  }
  // Consumes a line end; true also at the end of the text.
  bool EndLine() {
    if (AtEnd()) return true;
    if (At('\n')) {
      ++at;
    } else if (AtCrLf()) {
      at += 2;
    } else {
      return false;
    }
    ++line;
    return true;
  }
  [[nodiscard]] std::string Error(std::size_t where,
                                  std::string_view problem) const {
    return std::format("{}:{}: {}", file, where, problem);
  }
};

std::expected<std::string, std::string> ParseQuoted(CsvCursor& cursor) {
  const std::size_t start = cursor.line;
  ++cursor.at;
  std::string field;
  while (!cursor.AtEnd()) {
    const char value = cursor.text[cursor.at++];
    if (value == '"') {
      if (!cursor.At('"')) return field;
      ++cursor.at;
    } else if (value == '\n') {
      ++cursor.line;
    }
    field += value;
  }
  return std::unexpected(cursor.Error(start, "a quoted field is not closed"));
}

std::expected<std::string, std::string> ParseUnquoted(CsvCursor& cursor) {
  std::size_t end = cursor.text.find_first_of(",\r\n\"", cursor.at);
  if (end == kNotFound) end = cursor.text.size();
  std::string field(cursor.text.substr(cursor.at, end - cursor.at));
  cursor.at = end;
  if (cursor.At('"')) {
    return std::unexpected(
        cursor.Error(cursor.line, "a quote inside an unquoted field"));
  }
  return field;
}

std::expected<CsvRecord, std::string> ParseRecord(CsvCursor& cursor) {
  CsvRecord record{.line = cursor.line, .fields = {}};
  while (true) {
    auto field = cursor.At('"') ? ParseQuoted(cursor) : ParseUnquoted(cursor);
    if (!field) return std::unexpected(field.error());
    record.fields.push_back(std::move(*field));
    if (cursor.At(',')) {
      ++cursor.at;
      continue;
    }
    if (cursor.EndLine()) return record;
    return std::unexpected(cursor.Error(
        cursor.line, "a field must end at a comma or at the line's end"));
  }
}

bool NeedsQuotes(std::string_view field) {
  return field.find_first_of(",\"\r\n") != kNotFound;
}

std::string_view TypeName(ColumnType type) {
  switch (type) {
    case ColumnType::kId:
      return "id";
    case ColumnType::kInteger:
      return "integer";
    case ColumnType::kReference:
      return "reference";
    case ColumnType::kBytes:
      return "bytes";
    case ColumnType::kEnum:
      return "enum";
    case ColumnType::kFlags:
      return "flags";
    case ColumnType::kText:
      return "text";
  }
  return "integer";
}

bool IsLowerHexDigit(char value) {
  return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f');
}

std::string_view EnumName(const ColumnSpec& column,
                          std::span<const EnumValue> domain,
                          std::int64_t code) {
  for (const auto& value : domain) {
    if (value.code == code && code >= column.minimum &&
        code <= column.maximum) {
      return value.name;
    }
  }
  return {};
}

std::string EnumError(const ColumnSpec& column,
                      std::span<const EnumValue> domain, std::string_view cell,
                      std::string_view file, std::size_t line) {
  std::string names;
  for (const auto& value : domain) {
    if (value.code < column.minimum || value.code > column.maximum) continue;
    if (!names.empty()) names += ", ";
    names += value.name;
  }

  return CellError(
      file, line, column.name,
      std::format("'{}' is not one of [{}] or its legacy code", cell, names));
}

// The error for a row whose selector cell picks none of `column`'s variants.
std::string SelectorError(std::span<const ColumnSpec> columns,
                          const ColumnSpec& column,
                          std::span<const std::string> cells,
                          std::string_view file, std::size_t line) {
  const auto selector =
      std::ranges::find(columns, column.selector, &ColumnSpec::name);
  if (selector == columns.end()) {
    return CellError(
        file, line, column.name,
        std::format("no column '{}' picks its values", column.selector));
  }
  std::string listed;
  for (const EnumVariant& variant : column.variants) {
    for (const std::string_view cell : variant.when) {
      if (!listed.empty()) listed += ", ";
      listed += cell;
    }
  }
  const auto at = static_cast<std::size_t>(selector - columns.begin());
  return CellError(
      file, line, column.selector,
      std::format("'{}' is not one of [{}], which pick {}'s values", cells[at],
                  listed, column.name));
}

std::expected<std::int64_t, std::string> ReadFlags(const ColumnSpec& column,
                                                   std::string_view cell,
                                                   std::string_view file,
                                                   std::size_t line) {
  auto flags = ParseFlags(column.enumeration, cell);
  if (!flags) {
    return std::unexpected(CellError(file, line, column.name, flags.error()));
  }
  return *flags;
}

// Each spec column's field position in the header.
std::expected<std::vector<std::size_t>, std::string> HeaderOrder(
    const TableSpec& spec, const CsvRecord& header, std::string_view file) {
  std::vector<std::size_t> position(spec.columns.size(), kNotFound);
  bool has_label = false;
  for (std::size_t field = 0; field < header.fields.size(); ++field) {
    const std::string_view name = header.fields[field];
    if (name == kDisplayName) {
      if (has_label) {
        return std::unexpected(std::format("{}:{}: column '{}' appears twice",
                                           file, header.line, name));
      }
      has_label = true;
      continue;
    }
    const auto found =
        std::ranges::find_if(spec.columns, [name](const auto& column) {
          return column.name == name ||
                 (!column.legacy_name.empty() && column.legacy_name == name);
        });
    if (found == spec.columns.end()) {
      return std::unexpected(
          std::format("{}:{}: unknown column '{}'", file, header.line, name));
    }
    const auto column = static_cast<std::size_t>(found - spec.columns.begin());
    if (position[column] != kNotFound) {
      return std::unexpected(std::format("{}:{}: column '{}' appears twice",
                                         file, header.line, name));
    }
    position[column] = field;
  }
  for (std::size_t column = 0; column < spec.columns.size(); ++column) {
    if (position[column] == kNotFound) {
      return std::unexpected(std::format("{}:{}: missing column '{}'", file,
                                         header.line,
                                         spec.columns[column].name));
    }
  }
  return position;
}

std::expected<std::int64_t, std::string> ReadCell(
    const ColumnSpec& column, std::span<const EnumValue> domain,
    std::string_view cell, std::string_view file, std::size_t line) {
  if (column.allow_none &&
      (!column.optional || column.type != ColumnType::kReference)) {
    return std::unexpected(CellError(
        file, line, column.name, "allow_none requires an optional reference"));
  }
  if (IsExplicitNoneReference(column, cell)) return 0;
  if (cell.empty() && column.optional && column.type != ColumnType::kId) {
    return 0;
  }
  if (column.type == ColumnType::kFlags) {
    return ReadFlags(column, cell, file, line);
  }
  if (column.type == ColumnType::kEnum ||
      (column.type == ColumnType::kInteger && !domain.empty())) {
    for (const auto& value : domain) {
      if (value.name == cell && !EnumName(column, domain, value.code).empty()) {
        return value.code;
      }
    }
    for (const auto& value : column.legacy_values) {
      if (value.name == cell && !EnumName(column, domain, value.code).empty()) {
        return value.code;
      }
    }
  }
  if (column.type == ColumnType::kBytes) {
    const auto digits = static_cast<std::size_t>(2 * column.maximum);
    if (cell.size() == digits && std::ranges::all_of(cell, IsLowerHexDigit)) {
      return 0;
    }
    return std::unexpected(
        CellError(file, line, column.name,
                  std::format("'{}' is not {} bytes as lowercase hexadecimal",
                              cell, column.maximum)));
  }
  if (column.type == ColumnType::kText) {
    if (cell.empty() || std::ranges::any_of(cell, [](char value) {
          const auto byte = static_cast<unsigned char>(value);
          return byte < kSpace || byte == kDelete;
        })) {
      return std::unexpected(
          CellError(file, line, column.name,
                    "text must be non-empty and free of control characters"));
    }
    return 0;
  }
  if (column.type != ColumnType::kInteger && column.type != ColumnType::kEnum) {
    if (IsContentId(cell)) return 0;
    return std::unexpected(CellError(
        file, line, column.name,
        std::format("'{}' is not an id (lowercase letters, digits, '.', '_' "
                    "or '-')",
                    cell)));
  }
  std::int64_t value = 0;
  const auto parsed =
      std::from_chars(cell.data(), cell.data() + cell.size(), value);
  if (cell.empty() || parsed.ec != std::errc() ||
      parsed.ptr != cell.data() + cell.size()) {
    if (column.type == ColumnType::kEnum) {
      return std::unexpected(EnumError(column, domain, cell, file, line));
    }
    return std::unexpected(
        CellError(file, line, column.name,
                  std::format("'{}' is not a decimal integer", cell)));
  }
  if (value < column.minimum || value > column.maximum) {
    return std::unexpected(
        CellError(file, line, column.name,
                  std::format("{} is outside {}..{}", value, column.minimum,
                              column.maximum)));
  }
  if (column.type == ColumnType::kEnum &&
      EnumName(column, domain, value).empty()) {
    return std::unexpected(EnumError(column, domain, cell, file, line));
  }
  return value;
}

std::expected<TableRow, std::string> ReadRow(
    const TableSpec& spec, const std::vector<std::size_t>& position,
    const CsvRecord& record, std::size_t header_fields, std::string_view file) {
  if (record.fields.size() != header_fields) {
    return std::unexpected(
        std::format("{}:{}: has {} fields; the header has {}", file,
                    record.line, record.fields.size(), header_fields));
  }
  std::vector<std::string> cells;
  for (std::size_t column = 0; column < spec.columns.size(); ++column) {
    cells.push_back(record.fields[position[column]]);
  }
  return ReadTableRow(spec, cells, file, record.line);
}

std::expected<std::vector<std::size_t>, std::string> KeyColumns(
    const TableSpec& spec) {
  std::vector<std::size_t> columns;
  for (const std::string_view name : spec.key) {
    const auto found = std::ranges::find(spec.columns, name, &ColumnSpec::name);
    if (found == spec.columns.end()) {
      return std::unexpected(
          std::format("table {}: key column '{}' is not "
                      "one of its columns",
                      spec.name, name));
    }
    columns.push_back(static_cast<std::size_t>(found - spec.columns.begin()));
  }
  return columns;
}

// The key's cells, and how an error names them.
struct RowKey {
  std::string cells;
  std::string text;
};

RowKey KeyOf(const TableSpec& spec, const std::vector<std::size_t>& columns,
             const TableRow& row) {
  RowKey key;
  for (const std::size_t column : columns) {
    if (!key.text.empty()) {
      key.cells += kKeySeparator;
      key.text += ", ";
    }
    key.cells += row.cells[column];
    key.text +=
        std::format("{}={}", spec.columns[column].name, row.cells[column]);
  }
  return key;
}

struct InheritanceColumns {
  std::size_t id = 0;
  std::size_t parent = 0;
};

std::expected<InheritanceColumns, std::string> InheritedColumns(
    const TableSpec& spec) {
  const auto id = std::ranges::find(spec.columns, "id", &ColumnSpec::name);
  const auto parent =
      std::ranges::find(spec.columns, "extends", &ColumnSpec::name);
  if (spec.key.size() != 1 || spec.key.front() != "id" ||
      id == spec.columns.end() || id->type != ColumnType::kId ||
      parent == spec.columns.end() || parent->type != ColumnType::kReference ||
      !parent->optional || parent->references != spec.name) {
    return std::unexpected(std::format(
        "table {}: inheritance requires an id key and an optional extends "
        "reference to the same table",
        spec.name));
  }
  return InheritanceColumns{
      .id = static_cast<std::size_t>(id - spec.columns.begin()),
      .parent = static_cast<std::size_t>(parent - spec.columns.begin())};
}

std::expected<std::vector<std::size_t>, std::string> InheritanceParents(
    std::span<const TableRow> rows, InheritanceColumns columns,
    const ColumnSpec& parent_column) {
  std::unordered_map<std::string_view, std::size_t> by_id;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& row = rows[index];
    const auto& id = row.cells[columns.id];
    if (!by_id.emplace(id, index).second) {
      return std::unexpected(CellError(row.source, row.line, "id",
                                       std::format("duplicate id '{}'", id)));
    }
  }
  std::vector<std::size_t> parents(rows.size(), kNotFound);
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& row = rows[index];
    const auto& parent = row.cells[columns.parent];
    if (parent.empty() || IsExplicitNoneReference(parent_column, parent)) {
      continue;
    }
    const auto found = by_id.find(parent);
    if (found == by_id.end()) {
      return std::unexpected(
          CellError(row.source, row.line, "extends",
                    std::format("unknown parent '{}'", parent)));
    }
    parents[index] = found->second;
  }
  return parents;
}

enum class InheritanceState { kUnseen, kVisiting, kResolved };

std::expected<std::vector<std::size_t>, std::string> InheritanceOrder(
    std::span<const TableRow> rows, InheritanceColumns columns,
    std::span<const std::size_t> parents) {
  std::vector<InheritanceState> states(rows.size(), InheritanceState::kUnseen);
  std::vector<std::size_t> order;
  order.reserve(rows.size());
  std::vector<std::size_t> chain;
  for (std::size_t start = 0; start < rows.size(); ++start) {
    chain.clear();
    auto current = start;
    while (current != kNotFound &&
           states[current] == InheritanceState::kUnseen) {
      states[current] = InheritanceState::kVisiting;
      chain.push_back(current);
      current = parents[current];
    }
    if (current != kNotFound &&
        states[current] == InheritanceState::kVisiting) {
      const auto& row = rows[current];
      return std::unexpected(
          CellError(row.source, row.line, "extends",
                    std::format("inheritance cycle reaches '{}'",
                                row.cells[columns.id])));
    }
    for (const auto index : std::views::reverse(chain)) {
      states[index] = InheritanceState::kResolved;
      order.push_back(index);
    }
  }
  return order;
}

std::expected<void, std::string> InheritRow(const TableSpec& spec,
                                            InheritanceColumns columns,
                                            const TableRow& parent,
                                            TableRow& child) {
  auto cells = child.cells;
  for (std::size_t column = 0; column < spec.columns.size(); ++column) {
    if (column != columns.id && column != columns.parent &&
        spec.columns[column].optional && cells[column].empty()) {
      cells[column] = parent.cells[column];
    }
  }
  auto validated = ReadTableRow(spec, cells, child.source, child.line);
  if (!validated) return std::unexpected(validated.error());
  child = std::move(*validated);
  return {};
}

}  // namespace

std::expected<std::vector<CsvRecord>, std::string> ParseCsv(
    std::string_view text, std::string_view file) {
  if (text.starts_with(kByteOrderMark)) {
    text.remove_prefix(kByteOrderMark.size());
  }
  CsvCursor cursor{.text = text, .file = file};
  std::vector<CsvRecord> records;
  while (!cursor.AtEnd()) {
    if (cursor.At('\n') || cursor.AtCrLf()) {
      cursor.EndLine();
      continue;
    }
    auto record = ParseRecord(cursor);
    if (!record) return std::unexpected(record.error());
    records.push_back(std::move(*record));
  }
  return records;
}

std::string FormatCsv(std::span<const std::vector<std::string>> records) {
  std::string text;
  for (const std::vector<std::string>& record : records) {
    for (std::size_t index = 0; index < record.size(); ++index) {
      if (index != 0) text += ',';
      const std::string& field = record[index];
      if (!NeedsQuotes(field)) {
        text += field;
        continue;
      }
      text += '"';
      for (const char value : field) {
        if (value == '"') text += '"';
        text += value;
      }
      text += '"';
    }
    text += '\n';
  }
  return text;
}

std::string CellError(std::string_view file, std::size_t line,
                      std::string_view column, std::string_view problem) {
  return std::format("{}:{}: column '{}': {}", file, line, column, problem);
}

std::span<const EnumValue> RowDomain(std::span<const ColumnSpec> columns,
                                     const ColumnSpec& column,
                                     std::span<const std::string> cells) {
  if (column.variants.empty()) return column.enumeration;
  const auto selector =
      std::ranges::find(columns, column.selector, &ColumnSpec::name);
  const auto at = static_cast<std::size_t>(selector - columns.begin());
  if (selector == columns.end() || at >= cells.size()) return {};
  for (const EnumVariant& variant : column.variants) {
    if (std::ranges::find(variant.when, cells[at]) != variant.when.end()) {
      return variant.values;
    }
  }
  return {};
}

std::expected<TableRow, std::string> ReadTableRow(
    const TableSpec& spec, std::span<const std::string> cells,
    std::string_view file, std::size_t line) {
  if (cells.size() != spec.columns.size()) {
    return std::unexpected(std::format("{}:{}: expected {} cells, got {}", file,
                                       line, spec.columns.size(),
                                       cells.size()));
  }
  TableRow row{
      .line = line, .cells = {}, .values = {}, .source = std::string(file)};
  for (std::size_t column = 0; column < cells.size(); ++column) {
    const ColumnSpec& spec_column = spec.columns[column];
    const bool absent = spec_column.optional && cells[column].empty();
    const auto domain = RowDomain(spec.columns, spec_column, cells);
    if (!absent && !spec_column.variants.empty() && domain.empty()) {
      return std::unexpected(
          SelectorError(spec.columns, spec_column, cells, file, line));
    }
    auto value = ReadCell(spec_column, domain, cells[column], file, line);
    if (!value) return std::unexpected(value.error());
    if (!absent && spec_column.type == ColumnType::kInteger &&
        !domain.empty()) {
      const auto name = EnumName(spec_column, domain, *value);
      row.cells.push_back(name.empty() ? std::to_string(*value)
                                       : std::string(name));
    } else {
      row.cells.emplace_back(!absent && spec_column.type == ColumnType::kEnum
                                 ? EnumName(spec_column, domain, *value)
                                 : std::string_view(cells[column]));
    }
    if (!absent && spec_column.type == ColumnType::kFlags) {
      row.cells.back() = FormatFlags(spec_column.enumeration,
                                     static_cast<std::uint32_t>(*value));
    }
    row.values.push_back(*value);
  }
  return row;
}

std::expected<TableInheritance, std::string> ResolveTableInheritance(
    const TableSpec& spec, std::span<const TableRow> rows) {
  auto columns = InheritedColumns(spec);
  if (!columns) return std::unexpected(columns.error());
  TableInheritance result;
  auto& expanded = result.rows;
  expanded.reserve(rows.size());
  for (const auto& row : rows) {
    auto validated = ReadTableRow(spec, row.cells, row.source, row.line);
    if (!validated) return std::unexpected(validated.error());
    expanded.push_back(std::move(*validated));
  }
  auto parents =
      InheritanceParents(expanded, *columns, spec.columns[columns->parent]);
  if (!parents) return std::unexpected(parents.error());
  auto order = InheritanceOrder(expanded, *columns, *parents);
  if (!order) return std::unexpected(order.error());
  for (const auto index : *order) {
    if ((*parents)[index] == kNotFound) continue;
    auto inherited = InheritRow(spec, *columns, expanded[(*parents)[index]],
                                expanded[index]);
    if (!inherited) return std::unexpected(inherited.error());
  }
  result.order = std::move(*order);
  result.parents.reserve(parents->size());
  for (const auto parent : *parents) {
    result.parents.push_back(parent == kNotFound
                                 ? std::nullopt
                                 : std::optional<std::size_t>{parent});
  }
  return result;
}

std::expected<std::vector<TableRow>, std::string> ExpandTableInheritance(
    const TableSpec& spec, std::span<const TableRow> rows) {
  auto resolved = ResolveTableInheritance(spec, rows);
  if (!resolved) return std::unexpected(resolved.error());
  return std::move(resolved->rows);
}

std::expected<std::vector<TableRow>, std::string> ReadTable(
    const TableSpec& spec, std::string_view text, std::string_view file) {
  auto records = ParseCsv(text, file);
  if (!records) return std::unexpected(records.error());
  if (records->empty()) {
    return std::unexpected(std::format("{}: has no header line", file));
  }
  auto position = HeaderOrder(spec, records->front(), file);
  if (!position) return std::unexpected(position.error());
  auto key_columns = KeyColumns(spec);
  if (!key_columns) return std::unexpected(key_columns.error());
  std::vector<TableRow> rows;
  std::unordered_map<std::string, std::size_t> keys;
  for (std::size_t index = 1; index < records->size(); ++index) {
    auto row = ReadRow(spec, *position, (*records)[index],
                       records->front().fields.size(), file);
    if (!row) return std::unexpected(row.error());
    RowKey key = KeyOf(spec, *key_columns, *row);
    const auto [found, added] = keys.emplace(std::move(key.cells), row->line);
    if (!added) {
      return std::unexpected(
          std::format("{}:{}: repeats the key ({}) of line {}", file, row->line,
                      key.text, found->second));
    }
    rows.push_back(std::move(*row));
  }
  return rows;
}

std::string FormatTable(const TableSpec& spec,
                        std::span<const std::vector<std::string>> rows) {
  std::vector<std::vector<std::string>> records;
  records.reserve(rows.size() + 1);
  std::vector<std::string> header;
  for (const ColumnSpec& column : spec.columns) {
    header.emplace_back(column.name);
  }
  records.push_back(std::move(header));
  records.insert(records.end(), rows.begin(), rows.end());
  return FormatCsv(records);
}

std::expected<NormalizedTable, std::string> NormalizeTableText(
    const TableSpec& spec, const std::string& text, std::string_view file) {
  auto checked = ReadTable(spec, text, file);
  if (!checked) return std::unexpected(checked.error());
  auto records = ParseCsv(text, file);
  if (!records) return std::unexpected(records.error());
  auto positions = HeaderOrder(spec, records->front(), file);
  if (!positions) return std::unexpected(positions.error());
  NormalizedTable normalized{.text = text};
  auto& header = records->front().fields;
  for (std::size_t column = 0; column < spec.columns.size(); ++column) {
    const auto index = positions->at(column);
    if (header[index] != spec.columns[column].name) {
      header[index] = spec.columns[column].name;
      ++normalized.renamed_columns;
    }
    const auto& field = spec.columns[column];
    if (field.type != ColumnType::kEnum &&
        !(field.type == ColumnType::kInteger && !field.enumeration.empty()))
      continue;
    for (std::size_t row = 0; row < checked->size(); ++row) {
      auto& cell = records->at(row + 1).fields[index];
      const auto& canonical = checked->at(row).cells[column];
      if (cell != canonical) {
        cell = canonical;
        ++normalized.named_values;
      }
    }
  }
  if (normalized.renamed_columns != 0 || normalized.named_values != 0) {
    std::vector<std::vector<std::string>> rows;
    for (auto& record : *records) rows.push_back(std::move(record.fields));
    normalized.text = FormatCsv(rows);
  }
  return normalized;
}

namespace {

JsonDocument ColumnSchema(const ColumnSpec& column) {
  JsonDocument entry = JsonDocument::object();
  entry["name"] = std::string(column.name);
  entry["type"] = std::string(TypeName(column.type));
  if (!column.legacy_name.empty()) {
    entry["legacy_name"] = std::string(column.legacy_name);
  }
  if (column.type == ColumnType::kInteger) {
    entry["minimum"] = column.minimum;
    entry["maximum"] = column.maximum;
    for (const auto& value : column.enumeration) {
      entry["named_values"][std::to_string(value.code)] = value.name;
    }
  }
  if (column.type == ColumnType::kReference) {
    entry["references"] = std::string(column.references);
  }
  if (column.optional && column.type != ColumnType::kId) {
    entry["optional"] = true;
  }
  if (column.allow_none) entry["allow_none"] = true;
  if (column.type == ColumnType::kBytes) {
    entry["bytes"] = column.maximum;
  }
  if (column.type == ColumnType::kEnum || column.type == ColumnType::kFlags) {
    const auto named = [&column](std::span<const EnumValue> domain) {
      JsonDocument values = JsonDocument::object();
      for (const auto& value : domain) {
        if (value.code >= column.minimum && value.code <= column.maximum) {
          values[std::to_string(value.code)] = value.name;
        }
      }
      return values;
    };
    if (column.variants.empty()) {
      entry["enum"] = named(column.enumeration);
    } else {
      entry["selected_by"] = std::string(column.selector);
      JsonDocument variants = JsonDocument::array();
      for (const EnumVariant& variant : column.variants) {
        JsonDocument when = JsonDocument::array();
        for (const std::string_view cell : variant.when) {
          when.push_back(std::string(cell));
        }
        variants.push_back(
            {{"when", std::move(when)}, {"enum", named(variant.values)}});
      }
      entry["variants"] = std::move(variants);
    }
    entry["legacy_numeric_aliases"] = column.type == ColumnType::kEnum;
    if (!column.legacy_values.empty()) {
      JsonDocument legacy = JsonDocument::object();
      for (const auto& value : column.legacy_values) {
        legacy[std::to_string(value.code)] = value.name;
      }
      entry["legacy_values"] = std::move(legacy);
    }
    if (column.type == ColumnType::kFlags) {
      entry["separator"] = "|";
      entry["empty_set"] = "none";
    }
  }

  entry["description"] = std::string(column.description);
  return entry;
}

}  // namespace

std::string FormatTableSchema(const TableSpec& spec) {
  JsonDocument columns = JsonDocument::array();
  for (const ColumnSpec& column : spec.columns) {
    columns.push_back(ColumnSchema(column));
    if (columns.size() == 1) {
      columns.push_back(
          {{"name", kDisplayName},
           {"type", "text"},
           {"optional", true},
           {"description",
            "Informational plain-text label; not a key or gameplay value."}});
    }
  }
  JsonDocument key = JsonDocument::array();
  for (const std::string_view name : spec.key) key.push_back(std::string(name));
  JsonDocument schema = JsonDocument::object();
  schema["schema_version"] = kTableSchemaVersion;
  schema["table"] = std::string(spec.name);
  schema["description"] = std::string(spec.description);
  schema["key"] = std::move(key);
  if (!spec.legacy_alias_prefix.empty()) {
    schema["legacy_alias"] = {
        {"column", "legacy_id"},
        {"pattern", std::string(spec.legacy_alias_prefix) + "-{legacy_id:03}"},
        {"role", "compatibility only; write current semantic ids"}};
  }
  schema["columns"] = std::move(columns);
  return FormatJsonText(schema) + "\n";
}

std::string FormatFlags(std::span<const EnumValue> domain,
                        std::uint32_t flags) {
  if (flags == 0) return "none";
  std::string result;
  for (const auto& member : domain) {
    const auto mask = static_cast<std::uint32_t>(member.code);
    if ((flags & mask) == 0) continue;
    if (!result.empty()) result += '|';
    result += member.name;
    flags &= ~mask;
  }
  if (flags != 0) return {};
  return result;
}

std::expected<std::uint32_t, std::string> ParseFlags(
    std::span<const EnumValue> domain, std::string_view text) {
  if (text == "none") return 0U;
  std::uint32_t result = 0;
  while (!text.empty()) {
    const auto end = text.find('|');
    const auto name = text.substr(0, end);
    const auto found = std::ranges::find(domain, name, &EnumValue::name);
    if (found == domain.end() || found->code <= 0 || found->code > UINT32_MAX ||
        (result & static_cast<std::uint32_t>(found->code)) != 0) {
      return std::unexpected("unknown or repeated flag '" + std::string(name) +
                             "'");
    }
    result |= static_cast<std::uint32_t>(found->code);
    if (end == std::string_view::npos) return result;
    text.remove_prefix(end + 1);
  }
  return std::unexpected("empty flag member; use 'none'");
}

}  // namespace VS::Content
