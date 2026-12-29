#include "Content/EventScriptLoading.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "Content/ConversionManifest.hpp"
#include "Content/EventReferences.hpp"
#include "Content/EventScript.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/NativeText.hpp"

namespace VS::Content {
namespace {
constexpr std::string_view kRerunEvents = " (run VS.Extract events <dir>)";
}  // namespace

std::expected<void, std::string> ResolveEventText(
    EventScript& script, const NativeTextCatalog* catalog,
    std::string_view path) {
  for (auto& line : script.text) {
    if (!line.Shared()) continue;
    if (!catalog) {
      return std::unexpected(
          std::format("{}: missing text catalog for {}", path, line.id));
    }
    const auto found = catalog->dialog.find(line.id);
    if (found == catalog->dialog.end()) {
      return std::unexpected(
          std::format("{}: missing dialog {}", path, line.id));
    }
    line.markup = found->second;
  }
  return {};
}

std::expected<std::shared_ptr<const EventScript>, std::string> LoadEventScript(
    const DataStore& store, std::string_view id) {
  const std::string output_id = EventOutputId(id);
  if (!IsContentId(output_id)) {
    return std::unexpected(std::format("invalid event id '{}'", id));
  }
  const ConversionManifest* const manifest = store.Conversions();
  const ConversionOutput* const output =
      manifest == nullptr ? nullptr : manifest->Find(output_id);
  const std::string path = EventPath(id);
  if (output != nullptr) {
    if (output->converter != kEventScriptConverter.name ||
        std::ranges::find(output->files, path) == output->files.end()) {
      return std::unexpected(std::format("no {} output publishes {}{}",
                                         kEventScriptConverter.name, path,
                                         kRerunEvents));
    }
    if (auto current =
            store.RequireConversion(output_id, kEventScriptConverter);
        !current) {
      return std::unexpected(current.error() + std::string(kRerunEvents));
    }
  }
  auto bytes = DirectoryFileReader(store.Root())(path);
  if (!bytes) {
    return std::unexpected(
        output != nullptr
            ? std::format("cannot read {}{}", path, kRerunEvents)
            : std::format("no {} output publishes {} and no authored event "
                          "is there{}",
                          kEventScriptConverter.name, path, kRerunEvents));
  }
  auto references = LoadEventReferences(store);
  if (!references) return std::unexpected(references.error());
  auto document =
      ParseEventDocument(*bytes, path, references->get(), store.Actions());
  if (!document) return std::unexpected(document.error());
  if (output == nullptr && document->origin) {
    return std::unexpected(std::format(
        "{}: converted from {}, but no {} output publishes it{}", path,
        document->origin->source, kEventScriptConverter.name, kRerunEvents));
  }
  if (EventStorageKey(document->id) != EventStorageKey(id)) {
    return std::unexpected(std::format("{}: its id is '{}'; expected '{}'",
                                       path, document->id, id));
  }
  const auto* text = store.SaveText();
  if (auto resolved = ResolveEventText(document->script,
                                       text ? &text->catalog : nullptr, path);
      !resolved) {
    return std::unexpected(resolved.error());
  }
  if (auto valid = ValidateEventScript(document->script, path); !valid) {
    return std::unexpected(valid.error());
  }
  return std::make_shared<const EventScript>(std::move(document->script));
}
}  // namespace VS::Content
