#pragma once

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

#include "Content/BattleNotices.hpp"
#include "Content/NativeText.hpp"
#include "Content/StatusText.hpp"
#include "Extract/SaveTextConversion.hpp"
#include "Menu/HelpArtStore.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/LearningRoot.hpp"

namespace VS::test_support {
// A real text contributor and synthetic action catalog in one isolated store.
class CommandTextFixture {
 public:
  CommandTextFixture() {
    store_.AddSaveTextSources();
    const auto opened = store_.OpenSourcesOnly();
    if (!opened) throw std::runtime_error(opened.error());
    const auto converted = Extract::ConvertSaveText(store_.Root(), false);
    if (!converted) throw std::runtime_error(converted.error());
    auto manifest = Content::LoadConversionManifest(store_.Root());
    if (!manifest || !*manifest) {
      throw std::runtime_error("missing text manifest");
    }
    base_ = std::move(**manifest);
    text = Content::JsonDocument::parse(
        ReadTestFile(store_.Root() / Content::kSaveTextPath));
    auto& strings = text["strings"];
    for (const auto id : Content::kCommandTitles) strings[id] = "Title";
    for (const auto id : Content::kActionMessages) {
      strings[id] = "{value:action}";
    }
    strings[Content::kMasteredMessage] = "{value:action}";
    strings["text.target.part.head"] = "Head";
    strings[Content::kLimbCondition] = "{value:condition} {value:limb}";
    strings["text.menu.status.limb.excellent"] = "Fit";
    strings["text.menu.status.effect.strength-down"] = "Weaker";
    strings["text.menu.status.effect.strength-up"] = "Stronger";
    for (int row = 0; row < 3; ++row) {
      strings[Content::StatusEquipmentTitle(row)] = "Title";
    }
    Publish();
  }

  void Publish(const Content::LearningCatalog* learning = nullptr) const {
    auto manifest = base_;
    const auto& root = store_.Root();
    AddActionCategoryCatalog(root, OriginalActionCategories(), manifest);
    AddActionCatalog(root, definitions, manifest);
    if (learning) AddLearningCatalog(root, *learning, manifest);
    std::ranges::sort(manifest.outputs, {}, &Content::ConversionOutput::id);
    const auto written = Extract::WriteConversionManifest(root, manifest);
    if (!written) throw std::runtime_error(written.error());
    WriteTestFile(root, Content::kSaveTextPath, Content::FormatJsonText(text));
    const auto loaded = Content::DataStore::Open(root);
    if (!loaded) throw std::runtime_error(loaded.error());
  }

  Content::ActionCatalog definitions = SyntheticActions().definitions;
  Content::JsonDocument text;

 private:
  help_art_tests::HelpArtStore store_;
  Content::ConversionManifest base_;
};
}  // namespace VS::test_support
