#pragma once

#include <cstddef>
#include <format>
#include <set>
#include <string>
#include <string_view>

#include "Extract/EffectTemplateConversion.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
inline void WriteTemplateSources(const ScratchDataRoot& root) {
  std::string listing = "lba\tsize\tform\tpath\n";
  std::size_t sector = 1;
  const auto add = [&](std::string_view name, std::size_t size) {
    root.Write(std::format("disc/{}", name), std::string(size, '\0'));
    listing += std::format("{}\t{}\traw\t{}\n", sector, size, name);
    sector += (size + 2047) / 2048;
  };
  add(Content::kEffectStylesSource,
      Extract::kScriptStyleOffset + Extract::kScriptStyleBytes);
  std::set<std::string_view> modules;
  for (const auto& source : Extract::EffectTemplateSources()) {
    if (modules.insert(source.module).second) {
      add(source.module, std::size_t{32} * 1024);
    }
  }
  root.Write(Content::DataStore::ManifestName, listing);
}
}  // namespace VS::test_support
