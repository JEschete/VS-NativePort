// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectResourcesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/StreamControlLive.hpp"
#include "Content/AudioStream.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/NativeImage.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/EffectResources.hpp"
#include "Effects/EffectTransformDefinitions.hpp"
#include "Effects/Package.hpp"
#include "Effects/PackageBinding.hpp"
#include "Effects/ParticlePoolLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/Transforms.hpp"
#include "Render/PageSpace.hpp"
#include "Render/TexturePagesLive.hpp"

using VS::Core::Math::VECTOR;

static_assert(std::size(VS::Effects::effectRenderers) ==
              VS::Effects::kEffectRendererCapacity);

namespace VS::Effects {
namespace {
namespace Memory = VS::Core::Memory;

struct ResourceStorage {
  // decomp: D_800F5630 (D_800F5630@BATTLE/BATTLE.PRG)
  // decomp: D_800F5638 (D_800F5638@BATTLE/BATTLE.PRG)
  // decomp: vs_battle_pfileBuf (vs_battle_pfileBuf@BATTLE/BATTLE.PRG)
  // decomp: D_800F5680 (D_800F5680@BATTLE/BATTLE.PRG)
  // decomp: D_800F5684 (D_800F5684@BATTLE/BATTLE.PRG)
  // decomp: vs_battle_pFileLoadContext
  // (vs_battle_pFileLoadContext@BATTLE/BATTLE.PRG)
  // decomp: D_800F568C (D_800F568C@BATTLE/BATTLE.PRG)
  // decomp: _plgLoadState (_plgLoadState@BATTLE/BATTLE.PRG)
  // decomp: _plgLoadContext (_plgLoadContext@BATTLE/BATTLE.PRG)
  // decomp: D_800F56A0 (D_800F56A0@BATTLE/BATTLE.PRG)
  // decomp: _plgEntryPointCount (_plgEntryPointCount@BATTLE/BATTLE.PRG)
  // decomp: D_800F5874 (D_800F5874@BATTLE/BATTLE.PRG)
  EffectResourceState state;
  EffectImages system_images;
  // The package the action's effect configured, which binds it too.
  std::uint32_t configured_number = 0;
  Content::SharedEffectDocument configured;
};

ResourceStorage& Resources() {
  static ResourceStorage storage;
  return storage;
}

// The owner tag of the overlay workspace and the effect texture pages.
constexpr int kEffectOwnerTag = 2;
// E000.P, the empty package every battle binds.
constexpr std::uint32_t kEmptyPackageNumber = 0;

std::uint64_t refusedCalls = 0;
std::uint64_t bindRefusals = 0;
std::uint64_t paletteErrors = 0;
std::uint64_t textureErrors = 0;

// True on the 1st, 2nd, 4th, 8th... occurrence, to keep repeated
// diagnostics readable.
[[nodiscard]] bool ShouldReport(std::uint64_t& count) {
  return std::has_single_bit(++count);
}

void ReportRefusal(const char* entry, const char* reason) {
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn("effects",
                      "effect resources: {} refused: {} ({} refusals)", entry,
                      reason, refusedCalls);
  }
}

// A package's sound bank, owned by its record.
using SoundBankOwner = std::unique_ptr<const Audio::SoundEffectBank>;

// The blocks a package views in the converted package that bound them.
enum class ViewedBlock : std::uint8_t {
  kSource,
  kSprites,
  kSpritePrograms,
  kTimelines,
  kCurves,
  kScript,
  kParameters,
  kVibrations,
  kCount,
};

// A package's runtime records and the converted packages its views point
// into, each kept until a package with that block replaces it.
struct PackageRecord {
  std::array<Content::SharedEffectDocument,
             static_cast<std::size_t>(ViewedBlock::kCount)>
      documents;
  std::vector<LiveParticleDefinition> particles;
  std::vector<LivePackageTexture> textures;
  std::vector<EffectMaterial> materials;
  std::vector<TransformDefinition> transforms;
  SoundBankOwner sound_bank;
  // The identity the bound stream is named by; compared, never read.
  std::byte stream_identity{};
};

struct RecordSlot {
  const LiveEffectPackage* package;
  std::unique_ptr<PackageRecord> record;
};

// The records by package, kept for the process (the action and secondary
// packages and those tests bind), so no package's views outlive them.
[[nodiscard]] PackageRecord& RecordFor(const LiveEffectPackage& package) {
  static std::vector<RecordSlot> records;
  const auto found = std::ranges::find(records, &package, &RecordSlot::package);
  if (found != records.end()) return *found->record;
  return *records
              .emplace_back(
                  RecordSlot{.package = &package,
                             .record = std::make_unique<PackageRecord>()})
              .record;
}

// What a converted package binds, built before anything is bound so that a
// refused package binds nothing.
struct PreparedPackage {
  std::optional<std::vector<LivePackageTexture>> textures;
  std::vector<EffectMaterial> materials;
  std::optional<std::vector<LiveParticleDefinition>> particles;
  std::optional<std::vector<TransformDefinition>> transforms;
  SoundBankOwner sound_bank;
  std::optional<Content::AudioStreamInfo> stream;
};

[[nodiscard]] std::expected<std::vector<LivePackageTexture>, std::string>
PrepareTextures(const Content::EffectPackage& source,
                EffectPaletteRows palette_rows) {
  auto textures = PackageTexturesOf(*source.sprites, source.texture_binding);
  if (!textures) return std::unexpected(textures.error());
  const PaletteCheck check = CheckPaletteReferences(*textures, palette_rows);
  if (check.fault != PaletteFault::kNone) {
    return std::unexpected(std::format(
        "sprite {} (CLUT 0x{:04X}) {}; loaded effect CLUT rows 0x{:02X} (bit "
        "n: row 240 + n)",
        check.texture, check.clut, DescribePaletteFault(check.fault),
        palette_rows));
  }
  return textures;
}

[[nodiscard]] std::expected<SoundBankOwner, std::string> PrepareSoundBank(
    const Content::EffectPackage& source) {
  if (!source.sound_sequences || source.sound_programs) {
    return std::unexpected(
        std::string("effect requires named sound sequences"));
  }
  for (const auto& entry : *source.sound_sequences) {
    if (entry && (!entry->sequence || entry->sequence->id != entry->id ||
                  entry->sequence->program.sounds.size() != 1 ||
                  !entry->sequence->program.sounds.front())) {
      return std::unexpected(entry->id + ": missing effect sound");
    }
  }
  return std::make_unique<const Audio::SoundEffectBank>(
      *source.sound_sequences);
}

[[nodiscard]] std::expected<Content::AudioStreamInfo, std::string>
PrepareStream(const std::string& id) {
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr) {
    return std::unexpected(std::string("no extracted-data store is open"));
  }
  return Content::LoadAudioStreamInfo(store->Root(), id);
}

[[nodiscard]] std::expected<PreparedPackage, std::string> Prepare(
    const Content::EffectPackage& source, EffectPaletteRows palette_rows) {
  PreparedPackage prepared;
  if (source.sprites) {
    auto textures = PrepareTextures(source, palette_rows);
    if (!textures) return std::unexpected(textures.error());
    prepared.textures = std::move(*textures);
    prepared.materials.reserve(source.sprites->sprites.size());
    for (const auto& sprite : source.sprites->sprites) {
      auto binding = EffectMaterialOf(sprite, source.texture_binding);
      if (!binding) return std::unexpected(binding.error());
      prepared.materials.push_back(*binding);
    }
  }
  if (source.particles) {
    prepared.particles.emplace();
    prepared.particles->reserve(source.particles->size());
    for (const Content::EffectParticle& particle : *source.particles) {
      prepared.particles->push_back(ParticleDefinitionOf(particle));
    }
  }
  if (source.transforms) {
    prepared.transforms.emplace();
    prepared.transforms->reserve(source.transforms->size());
    for (const Content::EffectTransform& transform : *source.transforms) {
      prepared.transforms->push_back(TransformDefinitionOf(transform));
    }
  }
  if (source.sound_sequences || source.sound_programs) {
    auto bank = PrepareSoundBank(source);
    if (!bank) return std::unexpected(bank.error());
    prepared.sound_bank = std::move(*bank);
  }
  if (source.audio_stream) {
    auto stream = PrepareStream(*source.audio_stream);
    if (!stream) return std::unexpected(stream.error());
    prepared.stream = std::move(*stream);
  }
  return prepared;
}

// Each sprite channel's frames; tables past the package's channels are
// cleared. E084 (Gravity) authors channel 1 but supplies only channel 0: in
// the action package its channel 1 shares channel 0's frames.
void BindTextureTables(LiveEffectPackage& package,
                       const Content::EffectSprites& sprites) {
  package.texture_tables = {};
  const std::size_t count =
      std::min(sprites.channels.size(), package.texture_tables.size());
  for (std::size_t table = 0; table < count; ++table) {
    package.texture_tables.at(table) = sprites.channels[table].frames;
  }
  package.texture_table_count = static_cast<std::int32_t>(count);
  if (&package == &actionPackage &&
      actionRequest.effect_id == kGravityEffectId && count == 1) {
    package.texture_tables[1] = package.texture_tables[0];
    package.texture_table_count = 2;
    VS::Core::LogDebug(
        "effects.material",
        "E084 material channel 1 shares authored source table 0");
  }
}

// Points `package` at the blocks `document` has and the records built from
// them; the blocks it lacks keep the previous package's.
void Publish(LiveEffectPackage& package, PackageRecord& record,
             const Content::SharedEffectDocument& document,
             PreparedPackage prepared) {
  const Content::EffectPackage& source = document->package;
  const auto keep = [&record, &document](ViewedBlock block) {
    record.documents.at(static_cast<std::size_t>(block)) = document;
  };
  keep(ViewedBlock::kSource);
  package.source = &source;
  if (source.sprites) {
    keep(ViewedBlock::kSprites);
    record.textures = std::move(*prepared.textures);
    package.textures = record.textures;
    record.materials = std::move(prepared.materials);
    package.materials = record.materials;
    BindTextureTables(package, *source.sprites);
  }
  if (source.sprite_programs) {
    keep(ViewedBlock::kSpritePrograms);
    package.sprite_programs = *source.sprite_programs;
  }
  if (source.timelines) {
    keep(ViewedBlock::kTimelines);
    package.timelines = *source.timelines;
  }
  if (source.curves) {
    keep(ViewedBlock::kCurves);
    package.curves = &*source.curves;
  }
  if (prepared.particles) {
    record.particles = std::move(*prepared.particles);
    package.particle_definitions = record.particles;
  }
  if (source.script) {
    keep(ViewedBlock::kScript);
    package.script = &*source.script;
  }
  if (source.parameters) {
    keep(ViewedBlock::kParameters);
    package.parameters = &*source.parameters;
    // Block 9 counts block 10's transforms, or those still bound without one.
    package.transform_count =
        source.transforms ? source.transforms->size()
                          : source.parameters->transform_count.value_or(0);
  }
  if (prepared.transforms) {
    record.transforms = std::move(*prepared.transforms);
    package.transform_definitions = record.transforms;
  }
  if (source.vibrations) {
    keep(ViewedBlock::kVibrations);
    package.vibrations = *source.vibrations;
  }
  if (prepared.sound_bank != nullptr) {
    // The new bank is bound before the previous one is released.
    static_cast<void>(Audio::LiveBindRoomSfxBank(
        reinterpret_cast<std::uintptr_t>(prepared.sound_bank->Handle())));
    record.sound_bank = std::move(prepared.sound_bank);
    package.sound_bank = record.sound_bank.get();
  }
  if (prepared.stream) {
    package.auxiliary_sound = &record.stream_identity;
    package.auxiliary_sound_handle = Audio::BindLiveRoomCutsceneStream(
        *prepared.stream, &record.stream_identity);
  }
}

// The converted package of EFFECT/ENNN.P from the open store; E000.P, which
// every battle binds, is loaded once per store.
[[nodiscard]] std::expected<Content::SharedEffectDocument, std::string>
LoadPackage(std::uint32_t number) {
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr) {
    return std::unexpected(std::string("no extracted-data store is open"));
  }
  if (number != kEmptyPackageNumber) {
    return Content::LoadEffectPackage(*store, number);
  }
  static const Content::DataStore* empty_store = nullptr;
  static Content::SharedEffectDocument empty;
  if (empty == nullptr || empty_store != store) {
    auto loaded = Content::LoadEffectPackage(*store, number);
    if (!loaded) return loaded;
    empty = *std::move(loaded);
    empty_store = store;
  }
  return empty;
}

// The ids name only kNone; the live addresses they carry are made here.
template <typename Id, typename T>
[[nodiscard]] Id IdOf(T* pointer) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Id>(reinterpret_cast<std::uintptr_t>(pointer));
}

template <typename T, typename Id>
[[nodiscard]] T* PointerOf(Id id) {
  return reinterpret_cast<T*>(static_cast<std::uintptr_t>(id));
}

[[nodiscard]] EffectBuffer BufferOf(const void* pointer) {
  if (pointer == nullptr) return {};
  return {.id = IdOf<EffectBufferId>(pointer),
          .capacity = Memory::LivePayloadCapacity(pointer).value_or(0)};
}

// The converted image (ASSET_PIPELINE.md §6.4) `image` names.
std::expected<Content::ImageDocument, std::string> LoadLiveConvertedImage(
    std::string_view image) {
  const Content::DataStore* const store = Content::DataStore::Get();
  if (store == nullptr) {
    return std::unexpected("no extracted-data store is open");
  }
  const Content::ConversionManifest* const manifest = store->Conversions();
  if (manifest == nullptr) {
    return std::unexpected("the open store has no conversion manifest");
  }
  return Content::LoadConvertedImageById(store->Root(), *manifest, image);
}
}  // namespace

std::expected<std::vector<std::uint16_t>, std::string> LoadLiveEffectPalette(
    std::string_view image_id) {
  auto loaded = LoadLiveConvertedImage(image_id);
  if (!loaded) return std::unexpected(loaded.error());
  Content::NativeImage& image = loaded->image;
  if (image.depth != Content::ImageDepth::kDirect16 ||
      image.width != static_cast<std::uint32_t>(kEffectClutWidth)) {
    return std::unexpected(std::format("{} is not a {}-entry effect palette",
                                       image_id, kEffectClutWidth));
  }
  return std::move(image.texels);
}

std::expected<Content::NativeImage, std::string> LoadLiveEffectTexture(
    std::string_view image_id) {
  auto loaded = LoadLiveConvertedImage(image_id);
  if (!loaded) return std::unexpected(loaded.error());
  const Content::NativeImage& image = loaded->image;
  if (!Content::IsIndexed(image.depth) ||
      image.width != static_cast<std::uint32_t>(kTexturePageWidth) *
                         Content::PixelsPerHalfword(image.depth) ||
      image.height != static_cast<std::uint32_t>(kTexturePageHeight)) {
    return std::unexpected(
        std::format("{} is not an indexed {}x{}-word effect texture page",
                    image_id, kTexturePageWidth, kTexturePageHeight));
  }
  return std::move(loaded->image);
}

bool BindLiveSystemEffectImages(const Content::NativeImage& sheet,
                                const Content::NativeImage& palette) {
  EffectImages system;
  if (palette.depth != Content::ImageDepth::kDirect16 ||
      palette.width != kEffectClutWidth || palette.height != 1 ||
      !system.SetSheet(0, sheet) || !system.SetColors(0, palette.texels)) {
    return false;
  }
  Resources().system_images = std::move(system);
  Resources().state.images = Resources().system_images;
  return true;
}

std::expected<Render::NativeTextureMaterial, std::string> BindLiveEffectSurface(
    EffectSurface surface, Render::BlendMode blend) {
  return Resources().state.images.Bind(surface, blend);
}

namespace {
class LiveResourceHost final : public EffectResourceHost {
 public:
  EffectBuffer AllocateBuffer(std::size_t bytes) override {
    return BufferOf(Memory::AllocateLiveFromHighEnd(bytes));
  }

  void FreeBuffer(EffectBufferId buffer) override {
    Memory::FreeLiveFromHighEnd(PointerOf<const void>(buffer));
  }

  void AcquirePurgeOverlayWorkspace() override {
    static_cast<void>(Content::AcquireLiveOverlayWorkspace(kEffectOwnerTag));
  }

  void ReleasePurgeOverlayWorkspace() override {
    if (Resources().state.purge_overlay_loaded) {
      Content::ReleaseLiveOverlayWorkspace(kEffectOwnerTag);
    }
  }

  void ReserveTexturePage(std::uint32_t page) override {
    static_cast<void>(
        Render::ReserveLiveTexturePageRange(page, 1, kEffectOwnerTag));
  }

  void RetireTexturePage(std::uint32_t page) override {
    static_cast<void>(
        Render::RetireLiveTexturePageRange(page, 1, kEffectOwnerTag));
  }

  std::optional<Content::NativeImage> LoadTexturePage(
      std::string_view image) override {
    auto page = LoadLiveEffectTexture(image);
    if (page) return std::move(*page);
    if (ShouldReport(textureErrors)) {
      VS::Core::LogError("effects", "effect texture {}: {} ({} errors)", image,
                         page.error(), textureErrors);
    }
    return std::nullopt;
  }

  void UploadImage(const VramRect& area,
                   const Content::NativeImage& image) override {
    const auto words = Content::PackedWords(image);
    Render::GamePages().Upload(
        {.x = area.x, .y = area.y, .w = area.w, .h = area.h}, words.data());
  }

  std::optional<std::vector<std::uint16_t>> LoadPalette(
      std::string_view image) override {
    auto palette = LoadLiveEffectPalette(image);
    if (palette) return std::move(*palette);
    if (ShouldReport(paletteErrors)) {
      VS::Core::LogError("effects", "effect palette {}: {} ({} errors)", image,
                         palette.error(), paletteErrors);
    }
    return std::nullopt;
  }

  void UploadPalette(const VramRect& area,
                     std::span<const std::uint16_t> words) override {
    Render::GamePages().Upload(
        {.x = area.x, .y = area.y, .w = area.w, .h = area.h}, words.data());
  }
};

[[nodiscard]] EffectResourceHost& ResourceHost() {
  static LiveResourceHost host;
  return host;
}

// The request pointers, the particle pool and the reloaded block pointers of
// the battle's package records.
class LiveLifecycleHost final : public EffectLifecycleHost {
 public:
  void ResetPackageRequests() override {
    secondaryPackage.curves = nullptr;
    secondaryPackage.request = &secondaryRequest;
    actionPackage.request = &actionRequest;
  }

  void BindEmptyPackage(EffectPackageId package) override {
    VS::Effects::package = PointerOf<LiveEffectPackage>(package);
    if (VS::Effects::package == nullptr) {
      ReportRefusal("bind empty package", "no package");
      return;
    }
    static_cast<void>(BindLiveEffectPackageNumber(*VS::Effects::package,
                                                  kEmptyPackageNumber));
  }

  void AcquireParticlePool(std::int32_t count) override {
    LiveAcquireParticlePool(count);
  }

  void ClearReloadedBlocks() override {
    if (VS::Effects::package != nullptr) {
      VS::Effects::package->parameters = nullptr;
    }
    actionPackage.curves = nullptr;
    actionPackage.sound_bank = nullptr;
    actionPackage.auxiliary_sound = nullptr;
  }
};

[[nodiscard]] EffectLifecycleHost& LifecycleHost() {
  static LiveLifecycleHost host;
  return host;
}

// The particle pool's gravity and drag records.
class LiveParticleForceHost final : public ParticleForceHost {
 public:
  void SetParticleGravity(Core::Math::Vec3 gravity) override {
    VECTOR vector{gravity.x, gravity.y, gravity.z, 0};
    LiveSetParticleGravity(&vector);
  }

  void SetParticleDrag(std::int32_t drag) override {
    int value = drag;
    LiveSetParticleDrag(&value);
  }
};

// The behaviors, called as updates. The original passed each EFFPURGE.BIN
// entry point a null slot, which a behavior cannot run on: every behavior is
// refused and counts as 0.
class LivePluginUpdateHost final : public PluginUpdateHost {
 public:
  std::size_t EntryCount() override { return BehaviorCatalog().size(); }

  bool HasPluginEntry(std::size_t entry) override {
    return entry < BehaviorCatalog().size();
  }

  std::int32_t UpdatePlugin(std::size_t entry) override {
    if (ShouldReport(slotlessUpdates)) {
      VS::Core::LogWarn("effects",
                        "plugin update: behavior {} called without a renderer "
                        "slot; refused ({} refusals)",
                        BehaviorCatalog()[entry].name, slotlessUpdates);
    }
    return 0;
  }

 private:
  static inline std::uint64_t slotlessUpdates = 0;
};

// The behavior `name` names; none for an empty name or a name the catalog
// lacks (reported).
[[nodiscard]] BehaviorId NamedBehavior(std::string_view name) {
  if (name.empty()) {
    return {};
  }
  if (const std::optional<BehaviorId> behavior = FindBehavior(name)) {
    return *behavior;
  }
  static std::uint64_t unknown = 0;
  if (ShouldReport(unknown)) {
    VS::Core::LogWarn("effects",
                      "renderer behavior {} is not in the behavior catalog; "
                      "published as none ({} unresolved)",
                      name, unknown);
  }
  return {};
}

void PublishRenderers(const EffectRendererTable& renderers) {
  for (std::size_t i = 0; i < renderers.size(); ++i) {
    if (const RendererEntry& entry = renderers.at(i)) {
      effectRenderers[i] = NamedBehavior(*entry);
    }
  }
}

[[nodiscard]] const char* RefusalReason(ResourceRefusal refusal) {
  switch (refusal) {
    case ResourceRefusal::kUnknownState:
      return "a load state the original's switch lacks";
    case ResourceRefusal::kAssetIndex:
      return "a texture index past the load list";
    case ResourceRefusal::kTextureSlot:
      return "a texture slot past the effect pages";
    case ResourceRefusal::kPaletteMissing:
      return "a CLUT without a loadable converted palette";
    case ResourceRefusal::kPaletteRows:
      return "a CLUT palette that is empty or ends in a partial 256-entry row";
    case ResourceRefusal::kPaletteSlot:
      return "a CLUT palette with more rows than its slot reaches by row 244";
    case ResourceRefusal::kTextureMissing:
      return "a texture page without a loadable converted image";
    case ResourceRefusal::kTextureSize:
      return "a texture page image that does not fill one 64x256-word page";
    case ResourceRefusal::kNone:
      break;
  }
  return "nothing";
}

using LoadStep = ResourcePoll (*)(EffectResourceState&, EffectResourceHost&);

LoadProgress PollLoader(const char* entry, LoadStep step) {
  const ResourcePoll poll = step(Resources().state, ResourceHost());
  if (poll.refusal != ResourceRefusal::kNone) {
    ReportRefusal(entry, RefusalReason(poll.refusal));
  }
  return ProgressOf(poll);
}

using ContextStep = void (*)(EffectResourceContext&) noexcept;

void UpdateContext(ContextStep step) {
  EffectResourceContext context = LoadLiveEffectResourceContext();
  step(context);
  StoreLiveEffectResourceContext(context);
}

void ReportConfiguration(const EffectConfiguration& configuration,
                         std::uint32_t effect_id) {
  if (configuration.textures == EffectConfigurationRefusal::kNone &&
      configuration.plugins == EffectConfigurationRefusal::kNone) {
    return;
  }
  if (ShouldReport(refusedCalls)) {
    VS::Core::LogWarn(
        "effects",
        "effect resources: effect {}'s package refused: textures {}, "
        "behaviors {} ({} refusals)",
        effect_id, static_cast<int>(configuration.textures),
        static_cast<int>(configuration.plugins), refusedCalls);
  }
}
}  // namespace

bool BindLiveEffectPackage(LiveEffectPackage& package,
                           const Content::SharedEffectDocument& document,
                           EffectPaletteRows palette_rows) {
  if (document == nullptr) {
    ReportRefusal("bind package", "no converted package");
    return false;
  }
  auto prepared = Prepare(document->package, palette_rows);
  if (!prepared) {
    if (ShouldReport(bindRefusals)) {
      VS::Core::LogError(
          "effects",
          "effect package {} refused, nothing bound: {}; action effect {} "
          "({} refusals)",
          document->id, prepared.error(), actionRequest.effect_id,
          bindRefusals);
    }
    return false;
  }
  Publish(package, RecordFor(package), document, *std::move(prepared));
  return true;
}

bool BindLiveEffectPackageNumber(LiveEffectPackage& package,
                                 std::uint32_t number) {
  ResourceStorage& storage = Resources();
  auto document =
      storage.configured != nullptr && storage.configured_number == number
          ? std::expected<Content::SharedEffectDocument, std::string>(
                storage.configured)
          : LoadPackage(number);
  storage.configured.reset();
  if (!document) {
    if (ShouldReport(bindRefusals)) {
      VS::Core::LogError(
          "effects", "effect package E{:03}: {}, nothing bound ({} refusals)",
          number, document.error(), bindRefusals);
    }
    return false;
  }
  // The resident empty package (E000.P) samples only the system palette; a
  // loaded package samples the rows its effect's configured CLUT fills.
  const EffectPaletteRows palette_rows =
      number == kEmptyPackageNumber
          ? kSystemPaletteRows
          : BoundEffectPaletteRows(Resources().state.textures);
  return BindLiveEffectPackage(package, *document, palette_rows);
}

bool LiveEffectPackagePublished(std::uint32_t number) {
  const Content::DataStore* const store = Content::DataStore::Get();
  return store != nullptr && Content::EffectPackagePublished(*store, number);
}

std::size_t LiveParticleDefinitionCount() {
  return VS::Effects::package != nullptr
             ? VS::Effects::package->particle_definitions.size()
             : 0;
}

std::size_t LiveEffectCurveCount() {
  return VS::Effects::package != nullptr &&
                 VS::Effects::package->curves != nullptr
             ? std::min(VS::Effects::package->curves->size(),
                        kEffectCurveCapacity)
             : 0;
}

EffectResourceState LoadLiveEffectResourceState() { return Resources().state; }

void StoreLiveEffectResourceState(const EffectResourceState& state) {
  Resources().state = state;
}

void LiveReleaseEffectPurgeOverlay() {
  ResourceHost().ReleasePurgeOverlayWorkspace();
  Resources().state.purge_overlay_loaded = false;
}

EffectResourceContext LoadLiveEffectResourceContext() {
  return {.current = IdOf<EffectPackageId>(VS::Effects::package),
          .saved = IdOf<EffectPackageId>(savedPackage),
          .action = IdOf<EffectPackageId>(&actionPackage),
          .secondary = IdOf<EffectPackageId>(&secondaryPackage)};
}

void StoreLiveEffectResourceContext(const EffectResourceContext& context) {
  VS::Effects::package = PointerOf<LiveEffectPackage>(context.current);
  savedPackage = PointerOf<LiveEffectPackage>(context.saved);
}

// decomp: BATTLE.PRG func_800D7814 (src/BATTLE/BATTLE.PRG/6E4CC.c:75)
void LiveInitializeEffectResources() {
  LiveReleaseEffectPurgeOverlay();
  Resources().system_images = {};
  EffectResourceContext context = LoadLiveEffectResourceContext();
  InitializeEffectResources(Resources().state, context, LifecycleHost());
  StoreLiveEffectResourceContext(context);
}

// decomp: BATTLE.PRG func_800D7890 (src/BATTLE/BATTLE.PRG/6E4CC.c:89)
void LiveSelectEffectResourceContext(int use_primary_context) {
  EffectResourceContext context = LoadLiveEffectResourceContext();
  SelectEffectResourceContext(context, use_primary_context);
  StoreLiveEffectResourceContext(context);
}

// decomp: BATTLE.PRG func_800D78B8 (src/BATTLE/BATTLE.PRG/6E4CC.c:100)
void LiveSaveEffectResourceContext() {
  UpdateContext(&SaveEffectResourceContext);
}

// decomp: BATTLE.PRG func_800D78CC (src/BATTLE/BATTLE.PRG/6E4CC.c:102)
void LiveRestoreEffectResourceContext() {
  UpdateContext(&RestoreEffectResourceContext);
}

// decomp: BATTLE.PRG func_800D78F0 (src/BATTLE/BATTLE.PRG/6E4CC.c:106)
void LiveUpdateParticleGravityAndDrag() {
  LiveParticleForceHost host;
  const ParticleForceStatus status = UpdateParticleGravityAndDrag(
      VS::Effects::package != nullptr ? VS::Effects::package->parameters
                                      : nullptr,
      LiveEffectCurveSamples(), host);
  if (status == ParticleForceStatus::kNoParameters) {
    ReportRefusal("particle forces", "no block-9 parameters");
  } else if (status == ParticleForceStatus::kCurveIndex) {
    ReportRefusal("particle forces", "a curve past the sampled curves");
  }
}

// decomp: BATTLE.PRG loadEffPurge (src/BATTLE/BATTLE.PRG/6E4CC.c:199; was
// vs_battle_loadEffPurge)
LoadProgress LiveLoadEffectPurgeOverlay() {
  return PollLoader("purge overlay load", &LoadEffectPurgeOverlay);
}

// decomp: BATTLE.PRG func_800D7C5C (src/BATTLE/BATTLE.PRG/6E4CC.c:221)
void LiveReleaseEffectPackageResources() {
  ReleaseEffectPackageResources(Resources().state, ResourceHost());
  Resources().state.images = Resources().system_images;
}

void LiveAbandonEffectResourceLoads() {
  AbandonEffectResourceLoads(Resources().state, ResourceHost());
  Resources().state.images = Resources().system_images;
}

// decomp: BATTLE.PRG func_800D7CFC (src/BATTLE/BATTLE.PRG/6E4CC.c:241)
LoadProgress LiveUpdateEffectTextureLoading() {
  return PollLoader("texture load", &UpdateEffectTextureLoading);
}

// decomp: BATTLE.PRG func_800D7EF4 (src/BATTLE/BATTLE.PRG/6E4CC.c:310)
LoadProgress LiveUpdateEffectPluginLoading() {
  return PollLoader("plugin load", &UpdateEffectPluginLoading);
}

// decomp: BATTLE.PRG vs_battle_setEffectExec
// (src/BATTLE/BATTLE.PRG/6E4CC.c:354)
bool LiveSetEffectRenderer(std::string_view behavior, int index) {
  EffectRendererTable renderers{};
  if ((!behavior.empty() && !FindBehavior(behavior)) ||
      !SetEffectRenderer(renderers, behavior, index)) {
    ReportRefusal("set renderer", "an unknown behavior or a slot past 7");
    return false;
  }
  PublishRenderers(renderers);
  return true;
}

// decomp: EFFPURGE.BIN func_800F9800 (src/EFFECT/EFFPURGE.BIN/0.c:609)
int LiveInvokeAllPluginUpdates() {
  LivePluginUpdateHost host;
  return InvokeAllPluginUpdates(host).result;
}

// decomp: EFFPURGE.BIN vs_effpurge_exec (src/EFFECT/EFFPURGE.BIN/0.c:930)
void LiveConfigureEffectResources() {
  const std::uint32_t effect_id = actionRequest.effect_id;
  ResourceStorage& storage = Resources();
  storage.configured.reset();
  if (LiveEffectPackagePublished(effect_id)) {
    auto document = LoadPackage(effect_id);
    if (document) {
      storage.configured = *std::move(document);
      storage.configured_number = effect_id;
    } else if (ShouldReport(bindRefusals)) {
      VS::Core::LogError("effects",
                         "effect package E{:03}: {}; configured nothing ({} "
                         "refusals)",
                         effect_id, document.error(), bindRefusals);
    }
  }
  EffectRendererTable renderers{};
  const EffectConfiguration configuration = ConfigureEffectResources(
      storage.state, renderers,
      storage.configured != nullptr ? &storage.configured->package : nullptr,
      LifecycleHost());
  PublishRenderers(renderers);
  ReportConfiguration(configuration, effect_id);
}
}  // namespace VS::Effects
