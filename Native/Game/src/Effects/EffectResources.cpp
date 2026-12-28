// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectResources.hpp"  // NOLINT(build/include): typed API

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/EffectPackage.hpp"
#include "Core/Math/Interpolation.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Effects {
bool EffectImages::SetSheet(std::size_t slot, Content::NativeImage image) {
  if (slot >= sheets_.size() || !Content::IsIndexed(image.depth) ||
      image.width !=
          kTexturePageWidth * Content::PixelsPerHalfword(image.depth) ||
      image.height != kTexturePageHeight || !Content::ValidateImage(image)) {
    return false;
  }
  sheets_.at(slot) =
      std::make_shared<const Content::NativeImage>(std::move(image));
  textures_.clear();
  return true;
}

bool EffectImages::SetColors(std::size_t row,
                             std::span<const std::uint16_t> colors) {
  if (row >= colors_.size() || colors.empty() ||
      colors.size() % kEffectClutWidth != 0 ||
      colors.size() / kEffectClutWidth > colors_.size() - row) {
    return false;
  }
  while (!colors.empty()) {
    auto next = std::make_shared<Colors>();
    std::ranges::copy(colors.first(kEffectClutWidth), next->begin());
    colors_.at(row++) = std::move(next);
    colors = colors.subspan(kEffectClutWidth);
  }
  textures_.clear();
  return true;
}

std::expected<Render::NativeTextureMaterial, std::string> EffectImages::Bind(
    EffectSurface surface, Render::BlendMode blend) {
  if (blend > Render::BlendMode::kAddQuarter) {
    return std::unexpected("unknown effect blend");
  }
  if (auto found = textures_.find(surface); found != textures_.end()) {
    return Render::NativeTextureMaterial{found->second, 0, blend};
  }
  const std::size_t slot = surface.sheet;
  if (slot >= sheets_.size() || !sheets_.at(slot)) {
    return std::unexpected(std::format("effect sheet {} is not bound", slot));
  }
  const auto& source = *sheets_.at(slot);
  if (source.depth != surface.depth) {
    return std::unexpected(std::format("effect sheet {} depth mismatch", slot));
  }
  const auto count = Content::PaletteCapacity(source.depth);
  if (surface.row >= colors_.size() || !colors_.at(surface.row) ||
      surface.first_color + count > kEffectClutWidth) {
    return std::unexpected(std::format("effect palette {}:{} is not bound",
                                       surface.row, surface.first_color));
  }
  const auto palette =
      std::span(*colors_.at(surface.row)).subspan(surface.first_color, count);
  Content::NativeImage image = source;
  image.palettes = {std::vector<std::uint16_t>(palette.begin(), palette.end())};
  // Eight-bit sprite U coordinates can span two adjacent 128-pixel sheets.
  if (image.depth == Content::ImageDepth::kIndexed8 &&
      slot + 1 < sheets_.size()) {
    const auto& right = sheets_.at(slot + 1);
    if (right && right->depth == image.depth) {
      image.width += right->width;
      image.indices.resize(std::size_t{image.width} * image.height);
      for (std::size_t y = 0; y < image.height; ++y) {
        auto destination =
            std::span(image.indices).subspan(y * image.width, image.width);
        std::ranges::copy(
            std::span(source.indices).subspan(y * source.width, source.width),
            destination.begin());
        std::ranges::copy(
            std::span(right->indices).subspan(y * right->width, right->width),
            destination.last(right->width).begin());
      }
    }
  }
  auto built = Render::TextureInstance::Create(
      std::make_shared<const Content::NativeImage>(std::move(image)));
  if (!built) return std::unexpected(built.error());
  auto texture =
      std::make_shared<const Render::TextureInstance>(*std::move(built));
  textures_.emplace(surface, texture);
  return Render::NativeTextureMaterial{std::move(texture), 0, blend};
}

namespace {
namespace Math = VS::Core::Math;
// One past the last effect texture page.
constexpr auto kPageEnd = kEffectTexturePageBase + kEffectTexturePageCount;

template <typename T>
[[nodiscard]] std::optional<T> TableEntry(std::span<const T> table,
                                          std::int64_t index) noexcept {
  if (index < 0 || static_cast<std::uint64_t>(index) >= table.size()) {
    return std::nullopt;
  }
  return table[static_cast<std::size_t>(index)];
}

[[nodiscard]] Math::ScalarSpan SpanOf(
    const Content::EffectSpan& span) noexcept {
  return {span[0], span[1]};
}

// A curve's current sample: curve_samples[0] for none, else the curve's
// entry after it.
[[nodiscard]] std::optional<std::int32_t> CurveWeight(
    std::span<const std::int32_t> curve_samples,
    Content::EffectCurveRef curve) noexcept {
  return TableEntry(curve_samples, curve ? std::int64_t{*curve} + 1 : 0);
}

// The VRAM rectangle of an effect texture or CLUT in `slot`, or nullopt for
// a slot past pages 24-31 or CLUT rows 240-244.
[[nodiscard]] std::optional<VramRect> TextureArea(
    const TextureAsset& asset) noexcept {
  if (asset.is_clut) {
    if (asset.slot > static_cast<std::uint16_t>(kEffectClutRows)) {
      return std::nullopt;
    }
    return VramRect{
        .x = kEffectClutX,
        .y = static_cast<std::int16_t>(kEffectClutFirstRow + asset.slot),
        .w = kEffectClutWidth,
        .h = static_cast<std::int16_t>(kEffectClutRows - asset.slot)};
  }
  if (asset.slot >= kEffectTexturePageCount) return std::nullopt;
  const auto page =
      static_cast<std::int32_t>(kEffectTexturePageBase + asset.slot);
  return VramRect{.x = static_cast<std::int16_t>((page % kTexturePagesPerRow) *
                                                 kTexturePageWidth),
                  .y = static_cast<std::int16_t>((page / kTexturePagesPerRow) *
                                                 kTexturePageHeight),
                  .w = kTexturePageWidth,
                  .h = kTexturePageHeight};
}

// Uploads a texture page from its converted image, reserving and recording
// it.
ResourceRefusal UploadTexture(EffectResourceState& state,
                              EffectResourceHost& host,
                              const TextureAsset& asset) {
  const auto area = TextureArea(asset);
  if (!area) return ResourceRefusal::kTextureSlot;
  const auto image = host.LoadTexturePage(asset.image);
  if (!image) return ResourceRefusal::kTextureMissing;
  if (!state.images.SetSheet(asset.slot, *image)) {
    return ResourceRefusal::kTextureSize;
  }
  const std::uint32_t page = kEffectTexturePageBase + asset.slot;
  host.ReserveTexturePage(page);
  state.loaded_texture_pages |= 1U << page;
  host.UploadImage(*area, *image);
  return ResourceRefusal::kNone;
}

// Uploads a CLUT from its converted palette: the file's rows, then 0x0000
// (never drawn) through the rest of the slot. The original uploaded the slot
// from its one-sector FBC read, whose bytes past the file are the sector's
// zero padding; only slot 0's last row lay past that read, in stale staging
// bytes, and is zero here too.
ResourceRefusal UploadPalette(EffectResourceState& state,
                              EffectResourceHost& host,
                              const TextureAsset& asset) {
  const auto area = TextureArea(asset);
  if (!area) return ResourceRefusal::kTextureSlot;
  const auto palette = host.LoadPalette(asset.image);
  if (!palette) return ResourceRefusal::kPaletteMissing;
  constexpr auto kRowWords = static_cast<std::size_t>(kEffectClutWidth);
  const std::size_t slot_words = kRowWords * static_cast<std::size_t>(area->h);
  if (palette->empty() || palette->size() % kRowWords != 0) {
    return ResourceRefusal::kPaletteRows;
  }
  if (palette->size() > slot_words) return ResourceRefusal::kPaletteSlot;
  std::vector<std::uint16_t> words(slot_words, std::uint16_t{0});
  std::ranges::copy(*palette, words.begin());
  if (!state.images.SetColors(asset.slot, words)) {
    return ResourceRefusal::kPaletteSlot;
  }
  host.UploadPalette(*area, words);
  return ResourceRefusal::kNone;
}

// func_800D7CFC's state 1: uploads the current asset and moves to the next.
// Each asset is its converted image, ready at once, where the original read a
// texture page from the disc over several polls.
ResourcePoll LoadNextTexture(EffectResourceState& state,
                             EffectResourceHost& host) {
  const auto index = state.texture_index;
  if (index < 0 ||
      static_cast<std::size_t>(index) >= state.textures.assets.size()) {
    state.texture_state = TextureLoadState::kLoaded;
    return {.pending = true, .refusal = ResourceRefusal::kAssetIndex};
  }
  // Allocated at the first asset, as the original did for its texture reads,
  // so the high heap sees the same allocations.
  if (state.texture_buffer.id == EffectBufferId::kNone) {
    state.texture_buffer = host.AllocateBuffer(kEffectTextureStagingBytes);
  }
  const auto& asset = state.textures.assets[static_cast<std::size_t>(index)];
  const ResourceRefusal refusal = asset.is_clut
                                      ? UploadPalette(state, host, asset)
                                      : UploadTexture(state, host, asset);
  ++state.texture_index;
  if (state.textures.asset_count == state.texture_index) {
    SetEffectTextureLoadState(state, TextureLoadState::kLoaded);
  }
  return {.pending = true, .refusal = refusal};
}

void RefusePluginLoad(EffectResourceState& state) noexcept {
  ConfigureEffectPluginLoad(state, 0);
  SetEffectPluginLoadState(state, PluginLoadState::kIdle);
}

void AcquirePurgeOverlay(EffectResourceState& state, EffectResourceHost& host) {
  if (!state.purge_overlay_loaded) {
    host.AcquirePurgeOverlayWorkspace();
    state.purge_overlay_loaded = true;
  }
}
}  // namespace

// decomp: BATTLE.PRG func_800D7814 (src/BATTLE/BATTLE.PRG/6E4CC.c:75)
void InitializeEffectResources(EffectResourceState& state,
                               EffectResourceContext& context,
                               EffectLifecycleHost& host) {
  state.texture_buffer = {};
  state.loaded_texture_pages = 0;
  state.images = {};
  state.purge_overlay_loaded = false;
  host.ResetPackageRequests();
  SelectEffectResourceContext(context, 0);
  host.BindEmptyPackage(context.current);
}

// decomp: BATTLE.PRG func_800D7890 (src/BATTLE/BATTLE.PRG/6E4CC.c:89)
void SelectEffectResourceContext(EffectResourceContext& context,
                                 std::int32_t use_action_package) noexcept {
  context.current =
      use_action_package == 0 ? context.secondary : context.action;
}

// decomp: BATTLE.PRG func_800D78B8 (src/BATTLE/BATTLE.PRG/6E4CC.c:100)
void SaveEffectResourceContext(EffectResourceContext& context) noexcept {
  context.saved = context.current;
}

// decomp: BATTLE.PRG func_800D78CC (src/BATTLE/BATTLE.PRG/6E4CC.c:102)
void RestoreEffectResourceContext(EffectResourceContext& context) noexcept {
  context.current = context.saved;
}

// decomp: BATTLE.PRG func_800D78F0 (src/BATTLE/BATTLE.PRG/6E4CC.c:106)
ParticleForceStatus UpdateParticleGravityAndDrag(
    const Content::EffectParameters* parameters,
    std::span<const std::int32_t> curve_samples, ParticleForceHost& host) {
  if (parameters == nullptr) return ParticleForceStatus::kNoParameters;
  const auto gravity_weight =
      CurveWeight(curve_samples, parameters->gravity.curve);
  const auto drag_weight = CurveWeight(curve_samples, parameters->drag.curve);
  if (!gravity_weight || !drag_weight) return ParticleForceStatus::kCurveIndex;
  const Content::EffectAxes& gravity = parameters->gravity.axes;
  host.SetParticleGravity(Math::InterpolateSevenBitVector(
      {SpanOf(gravity.x), SpanOf(gravity.y), SpanOf(gravity.z)},
      *gravity_weight));
  host.SetParticleDrag(Math::InterpolateSevenBitScalar(
      SpanOf(parameters->drag.value), *drag_weight));
  return ParticleForceStatus::kApplied;
}

LoadProgress ProgressOf(const ResourcePoll& poll) noexcept {
  if (poll.pending) return LoadProgress::kPending;
  return poll.refusal == ResourceRefusal::kUnknownState ? LoadProgress::kFailed
                                                        : LoadProgress::kDone;
}

// decomp: BATTLE.PRG loadEffPurge (src/BATTLE/BATTLE.PRG/6E4CC.c:199; was
// vs_battle_loadEffPurge)
ResourcePoll LoadEffectPurgeOverlay(EffectResourceState& state,
                                    EffectResourceHost& host) {
  AcquirePurgeOverlay(state, host);
  return {.pending = false};
}

// decomp: BATTLE.PRG func_800D7C5C (src/BATTLE/BATTLE.PRG/6E4CC.c:221)
void ReleaseEffectPackageResources(EffectResourceState& state,
                                   EffectResourceHost& host) {
  state.images = {};
  for (std::uint32_t page = kEffectTexturePageBase; page < kPageEnd; ++page) {
    const std::uint32_t bit = 1U << page;
    if ((state.loaded_texture_pages & bit) != 0) {
      host.RetireTexturePage(page);
      state.loaded_texture_pages &= ~bit;
    }
  }
}

void AbandonEffectResourceLoads(EffectResourceState& state,
                                EffectResourceHost& host) {
  if (state.texture_buffer.id != EffectBufferId::kNone) {
    host.FreeBuffer(state.texture_buffer.id);
    state.texture_buffer = {};
  }
  state.texture_index = 0;
  SetEffectTextureLoadState(state, TextureLoadState::kIdle);
  SetEffectPluginLoadState(state, PluginLoadState::kIdle);
  ReleaseEffectPackageResources(state, host);
  if (state.purge_overlay_loaded) {
    host.ReleasePurgeOverlayWorkspace();
    state.purge_overlay_loaded = false;
  }
}

// decomp: BATTLE.PRG func_800D7CFC (src/BATTLE/BATTLE.PRG/6E4CC.c:241)
ResourcePoll UpdateEffectTextureLoading(EffectResourceState& state,
                                        EffectResourceHost& host) {
  if (state.texture_state == TextureLoadState::kIdle &&
      state.textures.asset_count != 0) {
    state.texture_index = 0;
    SetEffectTextureLoadState(state, TextureLoadState::kLoading);
  }
  switch (state.texture_state) {
    case TextureLoadState::kLoading:
      return LoadNextTexture(state, host);
    case TextureLoadState::kLoaded:
      if (state.texture_buffer.id != EffectBufferId::kNone) {
        host.FreeBuffer(state.texture_buffer.id);
        state.texture_buffer = {};
      }
      return {.pending = false};
    case TextureLoadState::kIdle:
      return {.pending = false};
  }
  return {.pending = false, .refusal = ResourceRefusal::kUnknownState};
}

// decomp: BATTLE.PRG func_800D7EF4 (src/BATTLE/BATTLE.PRG/6E4CC.c:310)
ResourcePoll UpdateEffectPluginLoading(EffectResourceState& state,
                                       EffectResourceHost& host) {
  switch (state.plugin_state) {
    case PluginLoadState::kAcquireOverlay:
      AcquirePurgeOverlay(state, host);
      SetEffectPluginLoadState(state, PluginLoadState::kLoaded);
      return {.pending = false};
    case PluginLoadState::kIdle:
    case PluginLoadState::kLoaded:
      return {.pending = false};
  }
  return {.pending = false, .refusal = ResourceRefusal::kUnknownState};
}

// decomp: BATTLE.PRG vs_battle_configurePlg (src/BATTLE/BATTLE.PRG/6E4CC.c:347)
void ConfigureEffectPluginLoad(EffectResourceState& state,
                               std::int32_t entry_count) noexcept {
  state.plugin_entry_count = entry_count;
}

// decomp: BATTLE.PRG vs_battle_setEffectExec
// (src/BATTLE/BATTLE.PRG/6E4CC.c:354)
bool SetEffectRenderer(EffectRendererTable& renderers,
                       std::string_view behavior, std::int32_t index) noexcept {
  if (index < 0 || static_cast<std::size_t>(index) >= renderers.size()) {
    return false;
  }
  renderers.at(static_cast<std::size_t>(index)) = behavior;
  return true;
}

// decomp: BATTLE.PRG func_800D7FFC (src/BATTLE/BATTLE.PRG/6E4CC.c:359)
void SetEffectTextureAssetCount(EffectResourceState& state,
                                std::int32_t asset_count) noexcept {
  state.textures.asset_count = asset_count;
}

// decomp: BATTLE.PRG vs_battle_configureEffectFbLoad
// (src/BATTLE/BATTLE.PRG/6E4CC.c:361)
bool ConfigureEffectTextureAsset(EffectResourceState& state,
                                 const TextureAsset& asset,
                                 std::int32_t index) {
  if (index < 0 ||
      static_cast<std::size_t>(index) >= state.textures.assets.size()) {
    return false;
  }
  state.textures.assets.at(static_cast<std::size_t>(index)) = asset;
  return true;
}

// decomp: BATTLE.PRG func_800D8038 (src/BATTLE/BATTLE.PRG/6E4CC.c:369)
void SetEffectTextureLoadState(EffectResourceState& state,
                               TextureLoadState load_state) noexcept {
  state.texture_state = load_state;
}

// decomp: BATTLE.PRG func_800D8044 (src/BATTLE/BATTLE.PRG/6E4CC.c:371)
TextureLoadState EffectTextureLoadState(
    const EffectResourceState& state) noexcept {
  return state.texture_state;
}

// decomp: BATTLE.PRG vs_battle_setPlgLoadState
// (src/BATTLE/BATTLE.PRG/6E4CC.c:373)
void SetEffectPluginLoadState(EffectResourceState& state,
                              PluginLoadState load_state) noexcept {
  state.plugin_state = load_state;
}

// decomp: EFFPURGE.BIN func_800F9800 (src/EFFECT/EFFPURGE.BIN/0.c:609)
PluginUpdateSweep InvokeAllPluginUpdates(PluginUpdateHost& host) {
  PluginUpdateSweep sweep{};
  const std::size_t count = host.EntryCount();
  for (std::size_t entry = 0; entry < count; ++entry) {
    if (!host.HasPluginEntry(entry)) continue;
    sweep.result = host.UpdatePlugin(entry);
    ++sweep.updated;
  }
  return sweep;
}

// decomp: EFFPURGE.BIN vs_effpurge_exec (src/EFFECT/EFFPURGE.BIN/0.c:930)
EffectConfiguration ConfigureEffectResources(
    EffectResourceState& state, EffectRendererTable& renderers,
    const Content::EffectPackage* package, EffectLifecycleHost& host) {
  EffectConfiguration configuration{};
  SetEffectTextureLoadState(state, TextureLoadState::kIdle);
  configuration.textures = ConfigureTextureLoads(state, package);
  configuration.plugins = ConfigurePluginLoad(state, renderers, package);
  host.AcquireParticlePool(kEffectParticlePoolSize);
  host.ClearReloadedBlocks();
  return configuration;
}

// decomp: EFFPURGE.BIN configureFb (src/EFFECT/EFFPURGE.BIN/0.c:944)
EffectConfigurationRefusal ConfigureTextureLoads(
    EffectResourceState& state, const Content::EffectPackage* package) {
  state.textures = {};
  if (package == nullptr) return EffectConfigurationRefusal::kNone;
  const Content::EffectTextureBinding& binding = package->texture_binding;
  const std::size_t palettes = binding.palette ? 1 : 0;
  if (palettes + binding.pages.size() > kTextureAssetCapacity) {
    return EffectConfigurationRefusal::kTextureRange;
  }
  std::int32_t index = 0;
  if (binding.palette) {
    ConfigureEffectTextureAsset(state,
                                {.image = binding.palette->image,
                                 .slot = binding.palette->slot,
                                 .is_clut = true},
                                index++);
  }
  for (const Content::EffectTexturePage& page : binding.pages) {
    ConfigureEffectTextureAsset(
        state, {.image = page.image, .slot = page.slot, .is_clut = false},
        index++);
  }
  SetEffectTextureAssetCount(state, index);
  return EffectConfigurationRefusal::kNone;
}

EffectPaletteRows BoundEffectPaletteRows(
    const TextureLoadList& textures) noexcept {
  const TextureAsset& clut = textures.assets[0];
  if (textures.asset_count <= 0 || !clut.is_clut ||
      clut.slot >= static_cast<std::uint16_t>(kEffectClutRows)) {
    return kSystemPaletteRows;
  }
  const unsigned below_slot = (1U << clut.slot) - 1U;
  return static_cast<EffectPaletteRows>(kSystemPaletteRows |
                                        (kAllEffectPaletteRows & ~below_slot));
}

// decomp: EFFPURGE.BIN configurePlg (src/EFFECT/EFFPURGE.BIN/0.c:972)
EffectConfigurationRefusal ConfigurePluginLoad(
    EffectResourceState& state, EffectRendererTable& renderers,
    const Content::EffectPackage* package) noexcept {
  const std::size_t count =
      package != nullptr ? package->behaviors.size() : std::size_t{0};
  if (count > renderers.size()) {
    RefusePluginLoad(state);
    return EffectConfigurationRefusal::kPluginRange;
  }
  ConfigureEffectPluginLoad(state, static_cast<std::int32_t>(count));
  for (std::size_t i = 0; i < count; ++i) {
    const std::optional<std::string>& behavior = package->behaviors[i];
    SetEffectRenderer(
        renderers, behavior ? std::string_view{*behavior} : std::string_view{},
        static_cast<std::int32_t>(i));
  }
  SetEffectPluginLoadState(state, count != 0 ? PluginLoadState::kAcquireOverlay
                                             : PluginLoadState::kIdle);
  return EffectConfigurationRefusal::kNone;
}
}  // namespace VS::Effects
