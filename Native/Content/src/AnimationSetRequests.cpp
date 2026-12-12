// The shared animation set request table (AnimationSetRequests.hpp).
#include "Content/AnimationSetRequests.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AnimationSet.hpp"
#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EtmFile.hpp"
#include "Content/TextFile.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {

constexpr std::size_t kRequestColumn = 0;
constexpr std::size_t kSetColumn = 1;
constexpr std::size_t kTextureColumn = 2;

std::string Rerun(const DataStore& store) {
  return std::format(" (run VS.Extract authoring {})",
                     Platform::PathText(store.Root()));
}

// Whether `id` is a registered output of `converter`, not an alias.
std::expected<void, std::string> CheckReference(
    const ConversionManifest& manifest, const AnimationSetRequest& request,
    std::string_view column, std::string_view id, std::string_view converter) {
  const ConversionOutput* const output = manifest.Find(id);
  if (output == nullptr || output->converter != converter) {
    return std::unexpected(std::format(
        "{}: request {} column '{}': {} is not a registered {} output",
        kAnimationSetRequestsPath, request.legacy_request, column, id,
        converter));
  }
  if (!output->alias_of.empty()) {
    return std::unexpected(
        std::format("{}: request {} column '{}': {} is a compatibility alias "
                    "of {}",
                    kAnimationSetRequestsPath, request.legacy_request, column,
                    id, output->alias_of));
  }
  return {};
}

}  // namespace

const AnimationSetRequest* AnimationSetRequests::Find(
    std::int32_t legacy_request) const {
  const auto found = std::ranges::lower_bound(
      requests, legacy_request, {}, [](const AnimationSetRequest& request) {
        return std::int32_t{request.legacy_request};
      });
  return found != requests.end() && found->legacy_request == legacy_request
             ? &*found
             : nullptr;
}

const TableSpec& AnimationSetRequestsSpec() {
  static constexpr std::array kColumns{
      ColumnSpec{.name = "legacy_request",
                 .maximum = std::numeric_limits<std::int16_t>::max(),
                 .references = {},
                 .description =
                     "The shared bank number a battle request names (its "
                     "model number), a compatibility mapping, not an "
                     "identity."},
      ColumnSpec{.name = "animation_set",
                 .type = ColumnType::kReference,
                 .references = "animation-sets",
                 .description = "The shared animation set the request loads."},
      ColumnSpec{.name = "effect_texture",
                 .type = ColumnType::kReference,
                 .references = "actor-textures",
                 .description =
                     "The effect texture an effect-bank or texture request "
                     "loads; empty when the request has none.",
                 .optional = true},
  };
  static constexpr std::array<std::string_view, 1> kKey{"legacy_request"};
  static constexpr TableSpec kSpec{
      .name = "animation-set-requests",
      .description =
          "The shared animation set and effect texture each legacy battle "
          "request number loads.",
      .columns = kColumns,
      .key = kKey};
  return kSpec;
}

std::string FormatAnimationSetRequests(const AnimationSetRequests& table) {
  std::vector<std::vector<std::string>> rows;
  rows.reserve(table.requests.size());
  for (const AnimationSetRequest& request : table.requests) {
    rows.push_back({std::to_string(request.legacy_request),
                    request.animation_set, request.effect_texture});
  }
  return FormatTable(AnimationSetRequestsSpec(), rows);
}

std::expected<AnimationSetRequests, std::string> ParseAnimationSetRequests(
    std::string_view text) {
  auto rows =
      ReadTable(AnimationSetRequestsSpec(), text, kAnimationSetRequestsPath);
  if (!rows) return std::unexpected(rows.error());
  AnimationSetRequests table;
  table.requests.reserve(rows->size());
  for (const TableRow& row : *rows) {
    table.requests.push_back({.legacy_request = static_cast<std::uint16_t>(
                                  row.values[kRequestColumn]),
                              .animation_set = row.cells[kSetColumn],
                              .effect_texture = row.cells[kTextureColumn]});
  }
  std::ranges::sort(table.requests, {}, &AnimationSetRequest::legacy_request);
  return table;
}

std::expected<std::shared_ptr<const AnimationSetRequests>, std::string>
LoadAnimationSetRequests(const DataStore& store) {
  const ConversionManifest* const manifest = store.Conversions();
  const ConversionOutput* const output =
      manifest == nullptr ? nullptr
                          : manifest->Find(kAnimationSetRequestsOutputId);
  if (output == nullptr) {
    return std::unexpected(std::format(
        "{} is not registered{}", kAnimationSetRequestsOutputId, Rerun(store)));
  }
  if (auto valid = store.RequireConversion(kAnimationSetRequestsOutputId,
                                           kAnimationSetRequestsConverter);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (std::ranges::find(output->files, kAnimationSetRequestsPath) ==
      output->files.end()) {
    return std::unexpected(
        std::format("{} does not list {}{}", kAnimationSetRequestsOutputId,
                    kAnimationSetRequestsPath, Rerun(store)));
  }
  auto text = ReadTextFile(store.Root() /
                           Platform::Utf8Path(kAnimationSetRequestsPath));
  if (!text) return std::unexpected(text.error());
  auto table = ParseAnimationSetRequests(*text);
  if (!table) return std::unexpected(table.error());
  for (const AnimationSetRequest& request : table->requests) {
    if (auto valid = CheckReference(*manifest, request, "animation_set",
                                    request.animation_set,
                                    kEsqAnimationSetConverterName);
        !valid) {
      return std::unexpected(valid.error());
    }
    if (request.effect_texture.empty()) continue;
    if (auto valid =
            CheckReference(*manifest, request, "effect_texture",
                           request.effect_texture, kEtmTextureConverterName);
        !valid) {
      return std::unexpected(valid.error());
    }
  }
  return std::make_shared<const AnimationSetRequests>(*std::move(table));
}

}  // namespace VS::Content
