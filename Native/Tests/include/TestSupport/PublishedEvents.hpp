#pragma once

#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "nlohmann/json.hpp"

namespace VS::test_support {
// Writes a conversion manifest with the event converter and `outputs` under
// `root`, then opens it.
inline void OpenEventStore(const ScratchDataRoot& root,
                           std::vector<Content::ConversionOutput> outputs) {
  Content::ConversionManifest manifest;
  manifest.converters.emplace(Content::kEventScriptConverter.name,
                              Content::kEventScriptConverter.version);
  manifest.outputs = std::move(outputs);
  const auto written = Extract::WriteConversionManifest(root.Root(), manifest);
  if (!written) FAIL(written.error());
  root.Open();
}

// Publishes `document` as the only event of a scratch store, under the
// manifest output the event conversion writes, and opens it. The store keeps
// the event's original EVT file only as the source the manifest's hash names;
// nothing reads its instructions.
inline void PublishEvent(const ScratchDataRoot& root,
                         const nlohmann::json& document,
                         const std::string& source) {
  const auto id = document.at("id").get<std::string>();
  const auto path = document.at("source").get<std::string>();
  root.Write("disc/" + path, source);
  root.Write(Content::DataStore::ManifestName,
             "lba\tsize\tform\tpath\n0\t" + std::to_string(source.size()) +
                 "\traw\t" + path + "\n");
  root.Write(Content::EventPath(id), document.dump(2));
  OpenEventStore(
      root, {{.id = Content::EventOutputId(id),
              .source = path,
              .source_sha256 = document.at("source_sha256").get<std::string>(),
              .converter = std::string(Content::kEventScriptConverter.name),
              .files = {Content::EventPath(id)},
              .dependencies = {},
              .note = {},
              .alias_of = {}}});
}

// Writes `document` as an event file of a scratch store whose manifest
// publishes no event and has no disc files, and opens it: an authored event
// is registered by its file alone.
inline void PublishAuthoredEvent(const ScratchDataRoot& root,
                                 const nlohmann::json& document) {
  root.Write(Content::DataStore::ManifestName, "lba\tsize\tform\tpath\n");
  root.Write(Content::EventPath(document.at("id").get<std::string>()),
             document.dump(2));
  OpenEventStore(root, {});
}
}  // namespace VS::test_support
