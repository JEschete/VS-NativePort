#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/DrawPolygon.hpp"

namespace VS::Content {
struct EffectPackage;
struct EffectParameters;
}  // namespace VS::Content

// Effect resources (BATTLE.PRG 6F014.c:446-800 and EFFPURGE.BIN 0.c:590-975):
// the package context, the purge overlay workspace, the converted texture
// pages and CLUT palettes, and the renderer behaviors an effect's package
// configures. The packages are converted definitions
// (Content/EffectPackageLoading.hpp): each names the texture pages, palette
// and behaviors the original's EFFPURGE.BIN tables gave its effect, so nothing
// is read from the disc (#216). The cores work on typed records and reach the
// converted data, the heap, VRAM, the overlay workspace and the particle pool
// through hosts; EffectResourcesLive.hpp binds them to the live owners.
// Buffers and packages are opaque ids that are compared and never
// dereferenced here.
namespace VS::Effects {
// A buffer a host allocated or owns; kNone is no buffer.
enum class EffectBufferId : std::uintptr_t { kNone = 0 };
// One of the effect packages; kNone is no package.
enum class EffectPackageId : std::uintptr_t { kNone = 0 };

inline constexpr std::size_t kEffectRendererCapacity = 8;
// Effect textures take VRAM texture pages 24-31.
inline constexpr std::uint32_t kEffectTexturePageBase = 24;
inline constexpr std::uint32_t kEffectTexturePageCount = 8;
// The CLUT and one texture page per effect page.
inline constexpr std::size_t kTextureAssetCapacity{1 + kEffectTexturePageCount};
inline constexpr std::int32_t kTexturePagesPerRow = 16;
inline constexpr std::int16_t kTexturePageWidth = 64;
inline constexpr std::int16_t kTexturePageHeight = 256;
// Effect CLUTs fill rows 240-244 from x 768.
inline constexpr std::int16_t kEffectClutX = 768;
inline constexpr std::int16_t kEffectClutFirstRow = 240;
inline constexpr std::int16_t kEffectClutWidth = 256;
inline constexpr std::int16_t kEffectClutRows = 5;
// A set of effect CLUT rows: bit n is row 240 + n.
using EffectPaletteRows = std::uint8_t;
inline constexpr EffectPaletteRows kAllEffectPaletteRows = 0x1F;
static_assert(kAllEffectPaletteRows == (1U << kEffectClutRows) - 1U);
// The battle's system palette holds row 240 (SYSTEM.DAT's fixed image, which
// INITBTL.PRG uploads to (768, 240) at 18.c:311) unless an effect's CLUT
// fills it.
inline constexpr EffectPaletteRows kSystemPaletteRows = 1;

struct EffectSurface {
  std::uint8_t sheet = 0;
  std::uint16_t row = 0;
  std::uint16_t first_color = 0;
  Content::ImageDepth depth = Content::ImageDepth::kIndexed4;
  auto operator<=>(const EffectSurface&) const = default;
};

struct EffectMaterial {
  EffectSurface surface{};
  Render::BlendMode blend = Render::BlendMode::kAverage;
  bool semi_transparent = false;
  bool operator==(const EffectMaterial&) const = default;
};

// The system sheet and its colors occupy slot zero between package loads.
// Replacing an input invalidates future bindings, not already submitted draws.
class EffectImages {
 public:
  [[nodiscard]] bool SetSheet(std::size_t slot, Content::NativeImage image);
  [[nodiscard]] bool SetColors(std::size_t row,
                               std::span<const std::uint16_t> colors);
  [[nodiscard]] std::expected<Render::NativeTextureMaterial, std::string> Bind(
      EffectSurface surface, Render::BlendMode blend);

 private:
  std::array<std::shared_ptr<const Content::NativeImage>,
             kEffectTexturePageCount>
      sheets_{};
  using Colors = std::array<std::uint16_t, kEffectClutWidth>;
  std::array<std::shared_ptr<const Colors>, kEffectClutRows> colors_{};
  std::map<EffectSurface, std::shared_ptr<const Render::TextureInstance>>
      textures_;
};

// vs_effpurge_exec reserves the full particle pool.
inline constexpr std::int32_t kEffectParticlePoolSize = 255;
// The register timeline values (0-3) a root instance maps through the
// package's timeline map.
inline constexpr std::size_t kParameterTimelineCount = 4;

// The active package and the one SaveEffectResourceContext kept.
struct EffectResourceContext {
  EffectPackageId current{};
  EffectPackageId saved{};
  EffectPackageId action{};
  EffectPackageId secondary{};
};

// A destination buffer and the bytes it holds.
struct EffectBuffer {
  EffectBufferId id{};
  std::size_t capacity{};

  friend bool operator==(const EffectBuffer&, const EffectBuffer&) = default;
};

// One texture page (FBT) or CLUT (FBC) load: the converted image's id.
struct TextureAsset {
  std::string image;
  std::uint16_t slot{};
  bool is_clut{};

  friend bool operator==(const TextureAsset&, const TextureAsset&) = default;
};

// D_800F5638_t (6F014.c:56).
struct TextureLoadList {
  std::int32_t asset_count{};
  std::array<TextureAsset, kTextureAssetCapacity> assets{};
};

// D_800F5680 (func_800D7CFC).
enum class TextureLoadState : std::uint32_t {
  kIdle = 0,
  kLoading = 1,
  kLoaded = 2,
};

// _plgLoadState (func_800D7EF4). The original read the PLG module between
// acquiring the overlay and kLoaded; the behaviors are native, so the load
// finishes once the overlay is held.
enum class PluginLoadState : std::uint32_t {
  kIdle = 0,
  kAcquireOverlay = 1,
  kLoaded = 3,
};

// The loader allocates a texture buffer of one FBT (a 64x256-halfword page,
// 0x8000 bytes) at its first asset, as the original's reads needed, so the
// high heap sees the same allocations; converted images fill no buffer.
inline constexpr std::size_t kEffectTextureStagingBytes{0x8000};

// The loader state the original kept in BATTLE.PRG D_800F5630-D_800F5874.
struct EffectResourceState {
  EffectBuffer texture_buffer{};
  bool purge_overlay_loaded{};
  std::int32_t texture_index{};
  TextureLoadState texture_state{};
  TextureLoadList textures{};
  // Bit n set while texture page n holds an effect texture.
  std::uint32_t loaded_texture_pages{};
  PluginLoadState plugin_state{};
  std::int32_t plugin_entry_count{};
  EffectImages images{};
};

// A VRAM rectangle.
struct VramRect {
  std::int16_t x{};
  std::int16_t y{};
  std::int16_t w{};
  std::int16_t h{};

  friend bool operator==(const VramRect&, const VramRect&) = default;
};

// What a load step refused, beyond what the original did.
enum class ResourceRefusal : std::uint8_t {
  kNone,
  // A state the original's switch lacks: it returned an uninitialized value.
  kUnknownState,
  // A texture index past the load list.
  kAssetIndex,
  // A texture slot past pages 24-31 or a CLUT slot past row 244.
  kTextureSlot,
  // A CLUT without a converted palette the host could load.
  kPaletteMissing,
  // A CLUT whose converted palette is empty or ends in a partial row.
  kPaletteRows,
  // A CLUT whose converted palette has more rows than its slot reaches.
  kPaletteSlot,
  // A texture page without a converted image the host could load.
  kTextureMissing,
  // A texture page whose converted image does not fill one page.
  kTextureSize,
};

// A load step's result: pending is the original's return value.
struct ResourcePoll {
  bool pending{};
  ResourceRefusal refusal{ResourceRefusal::kNone};
};

// Where a load step left its load. A texture the host could not convert is
// skipped rather than failing the load, as the original drew whatever its
// page held; a load in a state the loader lacks fails.
enum class LoadProgress : std::uint8_t {
  kPending,
  kDone,
  kFailed,
};

[[nodiscard]] LoadProgress ProgressOf(const ResourcePoll& poll) noexcept;

// The heap, overlay workspace and VRAM the loaders drive.
class EffectResourceHost {
 public:
  virtual ~EffectResourceHost() = default;
  [[nodiscard]] virtual EffectBuffer AllocateBuffer(std::size_t bytes) = 0;
  virtual void FreeBuffer(EffectBufferId buffer) = 0;
  // The overlay workspace EFFPURGE.BIN and the PLG modules took.
  virtual void AcquirePurgeOverlayWorkspace() = 0;
  virtual void ReleasePurgeOverlayWorkspace() = 0;
  virtual void ReserveTexturePage(std::uint32_t page) = 0;
  virtual void RetireTexturePage(std::uint32_t page) = 0;
  [[nodiscard]] virtual std::optional<Content::NativeImage> LoadTexturePage(
      std::string_view image) = 0;
  virtual void UploadImage(const VramRect& area,
                           const Content::NativeImage& image) = 0;
  // The converted palette (ASSET_PIPELINE.md §6.4) `image` names: its rows of
  // kEffectClutWidth colour words, in file order. Nothing when it is missing
  // or invalid; the host reports why.
  [[nodiscard]] virtual std::optional<std::vector<std::uint16_t>> LoadPalette(
      std::string_view image) = 0;
  // Uploads `area`'s colour words, row-major.
  virtual void UploadPalette(const VramRect& area,
                             std::span<const std::uint16_t> words) = 0;
};

// The package bookkeeping outside the loader state.
class EffectLifecycleHost {
 public:
  virtual ~EffectLifecycleHost() = default;
  // Points the action and secondary packages at their requests and clears
  // the secondary package's curves.
  virtual void ResetPackageRequests() = 0;
  // Binds the resident package (E000) into `package`.
  virtual void BindEmptyPackage(EffectPackageId package) = 0;
  virtual void AcquireParticlePool(std::int32_t count) = 0;
  // Clears the blocks a new effect reloads: the current package's
  // parameters and the action package's curves and sound blocks.
  virtual void ClearReloadedBlocks() = 0;
};

// The particle pool's gravity and drag.
class ParticleForceHost {
 public:
  virtual ~ParticleForceHost() = default;
  virtual void SetParticleGravity(Core::Math::Vec3 gravity) = 0;
  virtual void SetParticleDrag(std::int32_t drag) = 0;
};

// What UpdateParticleGravityAndDrag did.
enum class ParticleForceStatus : std::uint8_t {
  kApplied,
  // No package parameters are bound (refused).
  kNoParameters,
  // A curve byte past the sampled curves (refused).
  kCurveIndex,
};

// The renderer table's pending writes: the original stored function
// pointers; an entry is set when its slot was written, with the behavior name
// the package gives the slot (empty for an original null entry). The names
// view the configuring package.
using RendererEntry = std::optional<std::string_view>;
using EffectRendererTable = std::array<RendererEntry, kEffectRendererCapacity>;

// What configuring a package refused.
enum class EffectConfigurationRefusal : std::uint8_t {
  kNone,
  // More texture pages and palette than the load list holds.
  kTextureRange,
  // More behaviors than the renderer table holds.
  kPluginRange,
};

// vs_effpurge_exec's refusals per load.
struct EffectConfiguration {
  EffectConfigurationRefusal textures{};
  EffectConfigurationRefusal plugins{};
};

// The renderer behaviors func_800F9800 calls.
class PluginUpdateHost {
 public:
  virtual ~PluginUpdateHost() = default;
  [[nodiscard]] virtual std::size_t EntryCount() = 0;
  [[nodiscard]] virtual bool HasPluginEntry(std::size_t entry) = 0;
  // Calls the entry as an update (no slot, message 2, argument 0).
  [[nodiscard]] virtual std::int32_t UpdatePlugin(std::size_t entry) = 0;
};

// The last update's result and the entries updated.
struct PluginUpdateSweep {
  std::int32_t result{};
  std::int32_t updated{};
};

// func_800D7814 (6F014.c:446): clears the loader state, resets the package
// requests, selects the secondary package and binds the empty package.
void InitializeEffectResources(EffectResourceState& state,
                               EffectResourceContext& context,
                               EffectLifecycleHost& host);
// func_800D7890 (6F014.c:460): the action package when `use_action_package`
// is nonzero, else the secondary package.
void SelectEffectResourceContext(EffectResourceContext& context,
                                 std::int32_t use_action_package) noexcept;
// func_800D78B8 (6F014.c:471).
void SaveEffectResourceContext(EffectResourceContext& context) noexcept;
// func_800D78CC (6F014.c:473).
void RestoreEffectResourceContext(EffectResourceContext& context) noexcept;

// func_800D78F0 (6F014.c:477): the particle gravity and drag at their
// curves' current samples (curve_samples[0] for none).
ParticleForceStatus UpdateParticleGravityAndDrag(
    const Content::EffectParameters* parameters,
    std::span<const std::int32_t> curve_samples, ParticleForceHost& host);

// vs_battle_loadEffPurge (6F014.c:570): acquires the overlay workspace. The
// original then read EFFPURGE.BIN for its tables, which the packages replace,
// so the load finishes at once.
ResourcePoll LoadEffectPurgeOverlay(EffectResourceState& state,
                                    EffectResourceHost& host);
// func_800D7C5C (6F014.c:592): retires the effect texture pages.
void ReleaseEffectPackageResources(EffectResourceState& state,
                                   EffectResourceHost& host);
// Native: stops the load in flight. Frees the texture staging buffer, idles
// the texture and plugin loads, releases the package resources and the
// overlay workspace. Each release clears what it freed, so a second call
// frees nothing.
void AbandonEffectResourceLoads(EffectResourceState& state,
                                EffectResourceHost& host);
// func_800D7CFC (6F014.c:612): loads and uploads one texture asset per poll.
ResourcePoll UpdateEffectTextureLoading(EffectResourceState& state,
                                        EffectResourceHost& host);
// func_800D7EF4 (6F014.c:681): acquires the overlay workspace for a
// configured plugin load and marks it loaded; the original read the effect's
// PLG module, whose renderers are native behaviors.
ResourcePoll UpdateEffectPluginLoading(EffectResourceState& state,
                                       EffectResourceHost& host);

// vs_battle_configurePlg (6F014.c:718).
void ConfigureEffectPluginLoad(EffectResourceState& state,
                               std::int32_t entry_count) noexcept;
// vs_battle_setEffectExec (6F014.c:725): false (refused) past the table.
bool SetEffectRenderer(EffectRendererTable& renderers,
                       std::string_view behavior, std::int32_t index) noexcept;
// func_800D7FFC (6F014.c:730).
void SetEffectTextureAssetCount(EffectResourceState& state,
                                std::int32_t asset_count) noexcept;
// vs_battle_configureEffectFbLoad (6F014.c:732): false (refused) past the
// load list.
bool ConfigureEffectTextureAsset(EffectResourceState& state,
                                 const TextureAsset& asset, std::int32_t index);
// func_800D8038 (6F014.c:740).
void SetEffectTextureLoadState(EffectResourceState& state,
                               TextureLoadState load_state) noexcept;
// func_800D8044 (6F014.c:742).
[[nodiscard]] TextureLoadState EffectTextureLoadState(
    const EffectResourceState& state) noexcept;
// vs_battle_setPlgLoadState (6F014.c:744).
void SetEffectPluginLoadState(EffectResourceState& state,
                              PluginLoadState load_state) noexcept;

// func_800F9800 (EFFPURGE 0.c:590): updates every behavior in table order.
// A development leftover with no callers.
PluginUpdateSweep InvokeAllPluginUpdates(PluginUpdateHost& host);
// vs_effpurge_exec (EFFPURGE 0.c:911): configures the textures and renderer
// behaviors `package` binds and resets the reloaded blocks. A null package
// (an effect nothing converted) configures no texture and no renderer, as
// the original's tables gave such an effect none to load.
EffectConfiguration ConfigureEffectResources(
    EffectResourceState& state, EffectRendererTable& renderers,
    const Content::EffectPackage* package, EffectLifecycleHost& host);
// _configureFb (EFFPURGE 0.c:925): the package's palette at index 0, then
// its texture pages. The original configured the CLUT at index 0 even for an
// effect without CLUT rows and counted one asset fewer, leaving its last FBT
// unloaded; the converter refuses such an effect, and a package without a
// palette loads its pages from index 0.
EffectConfigurationRefusal ConfigureTextureLoads(
    EffectResourceState& state, const Content::EffectPackage* package);
// The effect CLUT rows a configured load list fills: its CLUT's slot through
// row 244 when the list loads one, and the system palette's row 240. A
// refused CLUT still counts; its refusal is reported when it loads.
[[nodiscard]] EffectPaletteRows BoundEffectPaletteRows(
    const TextureLoadList& textures) noexcept;
// _configurePlg (EFFPURGE 0.c:953): the package's renderer behaviors.
EffectConfigurationRefusal ConfigurePluginLoad(
    EffectResourceState& state, EffectRendererTable& renderers,
    const Content::EffectPackage* package) noexcept;
}  // namespace VS::Effects
