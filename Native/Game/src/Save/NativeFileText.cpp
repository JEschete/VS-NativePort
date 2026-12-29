#include "Save/NativeFileText.hpp"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/NativeText.hpp"
#include "Content/SaveScreenAssets.hpp"
#include "Core/Log.hpp"
#include "Render/ImmediateDisplay.hpp"
#include "Render/NativeTextDraw.hpp"
#include "Render/NativeTextLayout.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Game::Save {
// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct NativeFileTextSession {
  std::shared_ptr<const Render::TextureInstance> atlas;
  double scale;
  std::map<std::string, Render::TextLayout, std::less<>> layouts;
  std::string selected;
};

NativeFileTextResources::NativeFileTextResources() = default;
NativeFileTextResources::~NativeFileTextResources() = default;

namespace {
NativeFileTextResources& DefaultResources() {
  static NativeFileTextResources resources;
  return resources;
}
constexpr std::string_view kYes = "text.save.choice.yes";
constexpr std::string_view kNo = "text.save.choice.no";
}  // namespace

void ResetNativeFileText() { ResetNativeFileText(DefaultResources()); }

void ResetNativeFileText(NativeFileTextResources& resources) {
  resources.session_.reset();
}

void BeginNativeFileText() { BeginNativeFileText(DefaultResources()); }

void BeginNativeFileText(NativeFileTextResources& resources) {
  ResetNativeFileText(resources);
  const auto* store = Content::DataStore::Get();
  // Headless policy/host fixtures have no asset catalog or renderer.
  if (store == nullptr || store->Catalog() == nullptr) return;
  const auto* source = store->SaveText();
  if (source == nullptr) {
    throw std::runtime_error(
        "Native save text is missing; run VS.Extract text <datadir>");
  }
  auto atlas = Render::TextureInstance::Create(
      std::make_shared<Content::NativeImage>(source->atlas.image));
  if (!atlas) throw std::runtime_error(atlas.error());
  auto session = std::make_unique<NativeFileTextSession>(NativeFileTextSession{
      std::make_shared<Render::TextureInstance>(*std::move(atlas)),
      source->catalog.scale,
      {},
      {}});
  for (const auto& [id, text] : source->catalog.strings) {
    if (!id.starts_with("text.save.") ||
        id.starts_with(Content::kSaveScreenMessagePrefix)) {
      continue;
    }
    const bool choice = id == kYes || id == kNo;
    const Render::TextBox box{choice ? 100.0 : 304.0, choice ? 16.0 : 30.0,
                              source->catalog.scale};
    auto bound = Content::BindNativeText(text, {}, id);
    if (!bound) throw std::runtime_error(bound.error());
    auto layout = Render::LayoutNativeText(*bound, source->font, box);
    if (!layout) throw std::runtime_error(id + ": " + layout.error());
    session->layouts.emplace(id, std::move(*layout));
  }
  if (!session->layouts.contains(kYes) || !session->layouts.contains(kNo)) {
    throw std::runtime_error("Native save text: missing Yes/No choice ID");
  }
  resources.session_ = std::move(session);
}

void SelectNativeFileText(std::string_view id) {
  SelectNativeFileText(DefaultResources(), id);
}

void SelectNativeFileText(NativeFileTextResources& resources,
                          std::string_view id) {
  if (!resources.session_) return;
  const auto found = resources.session_->layouts.find(id);
  if (found == resources.session_->layouts.end()) {
    throw std::runtime_error(std::string(id) + ": missing save prompt ID");
  }
  resources.session_->selected = id;
  Core::LogInfo("save.text", "{} scale={} glyphs={} size={}x{}", id,
                resources.session_->scale, found->second.glyphs.size(),
                found->second.width, found->second.height);
}

void DrawNativeFileText(bool confirmation) {
  DrawNativeFileText(DefaultResources(), confirmation);
}

void DrawNativeFileText(const NativeFileTextResources& resources,
                        bool confirmation) {
  if (!resources.session_ || resources.session_->selected.empty()) return;
  const auto& session = *resources.session_;
  const auto& layouts = session.layouts;
  const std::array draws{
      Render::NativeTextDraw{&layouts.at(session.selected), 8, 190},
      Render::NativeTextDraw{&layouts.at(std::string(kYes)), 24, 18},
      Render::NativeTextDraw{&layouts.at(std::string(kNo)), 24, 38}};
  auto result = Render::NativeTextGeometry(
      std::span(draws).first(confirmation ? draws.size() : 1), session.atlas);
  if (!result) throw std::runtime_error(result.error());
  if (!Render::DrawImmediate(*result))
    throw std::runtime_error("save text requires a waiting picture");
}
}  // namespace VS::Game::Save
