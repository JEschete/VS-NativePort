#include "Extract/CreditsFontConversion.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Extract/ConverterBatch.hpp"

namespace VS::Extract {
namespace {
constexpr std::string_view kSchema = "vs.credits-font-import";

std::expected<void, std::string> Write(const std::filesystem::path& staging,
                                       const std::filesystem::path& root,
                                       const ImportedCreditsFont& imported,
                                       std::string_view hash, bool preserve) {
  const auto table = Content::FormatCreditsFont(imported.definitions);
  const auto schema = Content::FormatTableSchema(Content::CreditsFontSpec());
  const auto provenance = FormatCreditsFontProvenance(imported.original, hash);
  const auto bytes = [](const std::string& text) {
    return std::as_bytes(std::span(text));
  };
  const std::array files{
      OutputBytes{Content::kCreditsFontPath, bytes(table)},
      OutputBytes{Content::kCreditsFontSchemaPath, bytes(schema)},
      OutputBytes{kCreditsFontImportPath, bytes(provenance)}};
  std::vector<OutputBytes> pending;
  for (const auto& file : files) {
    if (!preserve || !std::filesystem::exists(root / file.name)) {
      pending.push_back(file);
    }
  }
  return WriteOutputFiles(staging, pending);
}
}  // namespace

std::expected<CreditsFontSource, std::string> DecodeCreditsFontSource(
    std::span<const std::byte> bytes) {
  if (bytes.size() != kCreditsFontSourceBytes) {
    return std::unexpected(
        std::format("credits font source is {} bytes; {} expected",
                    bytes.size(), kCreditsFontSourceBytes));
  }
  CreditsFontSource source;
  std::ranges::transform(bytes, source.widths.begin(), [](std::byte byte) {
    return std::to_integer<std::uint8_t>(byte);
  });
  return source;
}

std::vector<std::byte> ReconstructCreditsFontSource(
    const CreditsFontSource& source) {
  std::vector<std::byte> bytes;
  bytes.reserve(source.widths.size());
  for (const auto width : source.widths) bytes.push_back(std::byte{width});
  return bytes;
}

std::expected<ImportedCreditsFont, std::string> DecodeCreditsFont(
    std::span<const std::byte> bytes) {
  auto source = DecodeCreditsFontSource(bytes);
  if (!source) return std::unexpected(source.error());
  ImportedCreditsFont imported{.original = *source, .definitions = {}};
  for (std::size_t bank = 0; bank < Content::kCreditsFontBankCount; ++bank) {
    for (std::size_t index = 0; index < Content::kCreditsFontBankCells;
         ++index) {
      const auto code =
          static_cast<std::uint8_t>(Content::kCreditsFontFirstCode + index);
      const auto font_bank = static_cast<Content::CreditsFontBank>(bank);
      imported.definitions.glyphs.push_back(
          {.id = Content::CreditsGlyphIdentity(font_bank, code),
           .bank = font_bank,
           .code = code,
           .advance =
               source->widths.at(Content::CreditsFontCell(font_bank, code))});
    }
  }
  // The table's own reader refuses widths the renderer cannot draw; the
  // import is that reading of the formatted table.
  auto checked = Content::ParseCreditsFont(
      Content::FormatCreditsFont(imported.definitions));
  if (!checked) return std::unexpected(checked.error());
  imported.definitions = std::move(*checked);
  return imported;
}

std::string FormatCreditsFontProvenance(const CreditsFontSource& source,
                                        std::string_view source_sha256) {
  const auto bytes = ReconstructCreditsFontSource(source);
  const auto half = std::span(bytes).first(Content::kCreditsFontBankCells);
  const auto rest = std::span(bytes).subspan(Content::kCreditsFontBankCells);
  return Content::FormatJsonText(
             {{"schema", kSchema},
              {"schema_version", 1},
              {"source", Content::kCreditsFontSource},
              {"source_sha256", source_sha256},
              {"byte_offset", kCreditsFontSourceOffset},
              {"first_bank_widths", source_bytes::Hex(half)},
              {"second_bank_widths", source_bytes::Hex(rest)}}) +
         "\n";
}

std::expected<CreditsFontSource, std::string> ParseCreditsFontProvenance(
    std::span<const std::byte> bytes) {
  auto json = Content::ParseJsonText(bytes, kCreditsFontImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers members(*json,
                                     std::string(kCreditsFontImportPath));
  auto only =
      members.Only({"schema", "schema_version", "source", "source_sha256",
                    "byte_offset", "first_bank_widths", "second_bank_widths"});
  if (!only) return std::unexpected(only.error());
  auto source =
      Content::JsonSourceOf(members, kCreditsFontImportPath, kSchema, 1);
  auto offset = members.Unsigned("byte_offset", kCreditsFontSourceOffset);
  if (!source || source->source != Content::kCreditsFontSource || !offset ||
      *offset != kCreditsFontSourceOffset) {
    return std::unexpected(
        "credits font provenance: incompatible source extent");
  }
  std::vector<std::byte> widths;
  for (const auto key : {"first_bank_widths", "second_bank_widths"}) {
    auto hex = members.String(key);
    auto bank = hex ? source_bytes::Unhex(*hex) : std::nullopt;
    if (!bank || bank->size() != Content::kCreditsFontBankCells) {
      return std::unexpected("credits font provenance: invalid source record");
    }
    widths.insert(widths.end(), bank->begin(), bank->end());
  }
  return DecodeCreditsFontSource(widths);
}

std::expected<TableConversionReport, std::string> ConvertDiscCreditsFont(
    const std::filesystem::path& root, bool force) {
  auto start = StartRun(root);
  if (!start) return std::unexpected(start.error());
  auto batch = StartBatch(start->previous, Content::kCreditsFontConverter.name,
                          Content::kCreditsFontConverter.version, force);
  const auto entry =
      std::ranges::find(start->entries, Content::kCreditsFontSource,
                        &Content::DataStore::Entry::path);
  if (entry == start->entries.end()) return TableConversionReport{};
  if (entry->form != "raw") {
    return std::unexpected("credits font import requires raw ENDING.PRG");
  }
  auto source = ReadSource(root, Content::kCreditsFontSource);
  if (!source) return std::unexpected(source.error());
  if (source->bytes.size() <
      kCreditsFontSourceOffset + kCreditsFontSourceBytes) {
    return std::unexpected(
        "ENDING.PRG is too short for the credits glyph widths at 0x777C");
  }
  Content::ConversionOutput output{
      .id = std::string(Content::kCreditsFontOutputId),
      .source = source->path,
      .source_sha256 = HashOf(*source),
      .converter = std::string(Content::kCreditsFontConverter.name),
      .files = {},
      .dependencies = {},
      .note =
          "G00788's first 224 bytes only: the staff roll glyph widths at "
          "0x777C, one per cell of the font's two 112-cell banks, preserved "
          "offline. The embedded TIMs after them are not part of this "
          "output. Not whole ENDING.PRG conversion.",
      .alias_of = {}};
  if (batch.reuse && MatchingOutput(start->previous, root, output) != nullptr) {
    return TableConversionReport{.unchanged = 1};
  }
  auto original =
      std::span(source->bytes)
          .subspan(kCreditsFontSourceOffset, kCreditsFontSourceBytes);
  auto imported = DecodeCreditsFont(original);
  if (!imported) return std::unexpected(imported.error());
  if (!std::ranges::equal(ReconstructCreditsFontSource(imported->original),
                          original)) {
    return std::unexpected("credits font exact source preservation failed");
  }
  output.files = {std::string(Content::kCreditsFontPath),
                  std::string(Content::kCreditsFontSchemaPath),
                  std::string(kCreditsFontImportPath)};
  auto published = PublishAuthoredBatch(
      start->previous, root, batch, output, force, [&](const auto& staging) {
        return Write(staging, root, *imported, output.source_sha256, !force);
      });
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace VS::Extract
