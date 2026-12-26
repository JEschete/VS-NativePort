#pragma once

#include <filesystem>
#include <string>
#include <tuple>
#include <utility>

#include "Content/ActionCatalog.hpp"
#include "Content/JsonText.hpp"
#include "Content/LearningCatalog.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace VS::test_support {
// Four Break Arts for each of the ten weapon categories and 22 battle
// abilities, each Break Art naming its native action identity.
inline Content::LearningCatalog DefaultLearningCatalog() {
  Content::LearningCatalog learning;
  for (int category = 0; category < 10; ++category) {
    for (int tier = 1; tier <= 4; ++tier) {
      learning.break_arts.push_back(
          {Content::BreakArtLearningId(category, tier), category, tier,
           Content::BreakArtActionIdentity(category, tier), tier * 100});
    }
  }
  for (int order = 1; order <= 22; ++order) {
    learning.battle_abilities.push_back(
        {Content::AbilityLearningId(order), order, order * 100});
  }
  return learning;
}

// Appends a native action for each Break Art the learning catalog names.
inline void AddBreakArtActions(const Content::LearningCatalog& learning,
                               Content::ActionCatalog& actions) {
  for (const auto& art : learning.break_arts) {
    Content::ActionRule action{};
    action.id = art.action;
    action.name = "Native break art";
    action.kind = 3;
    actions.native_actions.push_back(std::move(action));
  }
}

// Writes the learning tables under `root` and registers their conversion; the
// actions they name must be published too.
inline void AddLearningCatalog(const std::filesystem::path& root,
                               const Content::LearningCatalog& learning,
                               Content::ConversionManifest& manifest) {
  WriteTestFile(root, Content::kBreakArtLearningPath,
                Content::FormatBreakArtLearning(learning));
  WriteTestFile(root, Content::kAbilityLearningPath,
                Content::FormatAbilityLearning(learning));
  WriteTestFile(root, "catalogs/battle/break-art-learning.schema.json",
                Content::FormatTableSchema(Content::BreakArtLearningSpec()));
  WriteTestFile(root, "catalogs/battle/battle-ability-learning.schema.json",
                Content::FormatTableSchema(Content::AbilityLearningSpec()));
  manifest.converters.emplace(Content::kLearningConverter.name,
                              Content::kLearningConverter.version);
  manifest.outputs.push_back(
      {.id = std::string(Content::kLearningOutputId),
       .source = std::string(Content::kLearningSource),
       .source_sha256 = std::string(64, 'a'),
       .converter = std::string(Content::kLearningConverter.name),
       .files = {std::string(Content::kBreakArtLearningPath),
                 std::string(Content::kAbilityLearningPath)},
       .dependencies = {},
       .note = {},
       .alias_of = {}});
}

class LearningRoot : public ScratchDataRoot {
 public:
  LearningRoot()
      : ScratchDataRoot("test-learning"),
        definitions(DefaultLearningCatalog()) {}

  Content::LearningCatalog definitions;
  Content::ActionCatalog actions = SyntheticActions().definitions;
  void Publish() const {
    PublishCached(
        std::tie(definitions, actions),
        [this](const std::filesystem::path& root) {
          WriteTestFile(root, Content::DataStore::ManifestName,
                        "lba\tsize\tform\tpath\n");
          Content::ConversionManifest manifest;
          auto published = actions;
          AddBreakArtActions(definitions, published);
          AddActionCategoryCatalog(root, OriginalActionCategories(), manifest);
          AddActionCatalog(root, published, manifest);
          AddLearningCatalog(root, definitions, manifest);
          auto written = Extract::WriteConversionManifest(root, manifest);
          if (!written) FAIL(written.error());
        });
  }
};
}  // namespace VS::test_support
