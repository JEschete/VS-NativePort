// Hand-maintained tests for converted effect packages played through
// production (#216): an action effect requested as combat requests it loads
// its converted textures and package from a data store, plays its tracks,
// reloads the menu module and returns every resource. An edited package JSON
// plays its edit without a P file being rebuilt, a package past the byte
// form's limits plays through the same consumer, and abandoning or replacing
// the effect in any phase leaves nothing held.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/SoundBanksLive.hpp"
#include "Audio/StreamControlLive.hpp"
#include "Content/CdDrive.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/ModuleData.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/ActionRequest.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/BoneTrail.hpp"
#include "Effects/CameraLiveState.hpp"
#include "Effects/EffectInstances.hpp"
#include "Effects/EffectInstancesLive.hpp"
#include "Effects/EffectResourcesLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/Instance.hpp"
#include "Effects/Package.hpp"
#include "Effects/Particles.hpp"
#include "Effects/PrimaryEffect.hpp"
#include "Effects/PrimaryEffectLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/Paths.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/TexturePages.hpp"
#include "Render/TexturePagesLive.hpp"
#include "State/PlayTime.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "nlohmann/json.hpp"

namespace {
namespace content = VS::Content;
namespace fx = VS::Effects;
namespace render = VS::Render;
using fx::PrimaryEffectPhase;
using Json = nlohmann::json;

constexpr std::uint16_t kSwallowSlash = 141;
constexpr std::string_view kResidentId = "effect.resident";
constexpr std::string_view kSwallowSlashId = "effect.swallow-slash";
// The menu module the effect reloads as it ends: an empty read of its
// sector.
constexpr int kMenuSector = 0x14C08;
// More frames than any phase of E141 takes.
constexpr int kFrameLimit = 900;

// The original package documents and the files a scratch store needs.
struct ExtractedEffect {
  Json resident;
  Json swallow_slash;
  std::string resident_source;
  std::string swallow_slash_source;
  std::vector<content::ConversionOutput> outputs;
  std::vector<std::pair<std::string, std::string>> files;
  std::vector<std::pair<std::string, std::uint32_t>> converters;
  // BATTLE.PRG, whose handler table the effect scripts dispatch through.
  std::vector<std::uint8_t> battle_module;
};

// The images `package` binds.
std::vector<std::string> BoundImages(const Json& package) {
  std::vector<std::string> images;
  const Json& binding = package.at("texture_binding");
  for (const Json& page : binding.at("pages")) {
    images.push_back(page.at("image").get<std::string>());
  }
  if (binding.contains("palette") && !binding.at("palette").is_null()) {
    images.push_back(binding.at("palette").at("image").get<std::string>());
  }
  return images;
}

// Reads E000 and E141, their converted images and their manifest outputs
// from the extracted store, which must stay open while this runs.
std::optional<ExtractedEffect> ReadExtractedEffect() {
  const auto models = VS::test_support::ExtractedModels();
  if (!models) return std::nullopt;
  const content::DataStore& store =
      VS::test_support::ExtractedSharedStore(*models);
  const content::ConversionManifest* const manifest = store.Conversions();
  REQUIRE(manifest != nullptr);
  ExtractedEffect effect;
  const auto read = [&store](std::string_view path) {
    return VS::test_support::ReadTestFile(store.Root() /
                                          VS::Platform::Utf8Path(path));
  };
  effect.resident = Json::parse(read(content::EffectPath(kResidentId)));
  effect.swallow_slash =
      Json::parse(read(content::EffectPath(kSwallowSlashId)));
  effect.resident_source = read("disc/EFFECT/E000.P");
  effect.swallow_slash_source = read("disc/EFFECT/E141.P");
  const content::DataStore::Entry* const battle =
      store.Find("BATTLE/BATTLE.PRG");
  REQUIRE(battle != nullptr);
  auto battle_module = store.ReadAll(*battle);
  if (!battle_module) FAIL(battle_module.error());
  effect.battle_module = std::move(battle_module).value();
  std::vector<std::string> ids{std::string(kResidentId),
                               std::string(kSwallowSlashId)};
  for (const Json* document : {&effect.resident, &effect.swallow_slash}) {
    std::ranges::copy(BoundImages(document->at("package")),
                      std::back_inserter(ids));
  }
  std::ranges::sort(ids);
  for (const std::string& id : ids) {
    const content::ConversionOutput* const output = manifest->Find(id);
    REQUIRE(output != nullptr);
    content::ConversionOutput copy = *output;
    copy.dependencies.clear();
    effect.converters.emplace_back(copy.converter,
                                   manifest->converters.at(copy.converter));
    for (const std::string& file : copy.files) {
      if (file != content::EffectPath(copy.id)) {
        effect.files.emplace_back(file, read(file));
      }
    }
    effect.outputs.push_back(std::move(copy));
  }
  return effect;
}

// Publishes E000 and `swallow_slash` (E141) as the effects of a scratch
// store and opens it. The store keeps both P files only as the sources the
// manifest hashes name; the runtime reads the JSON.
void PublishEffects(const VS::test_support::ScratchDataRoot& root,
                    const ExtractedEffect& effect, const Json& swallow_slash) {
  root.Write("disc/EFFECT/E000.P", effect.resident_source);
  root.Write("disc/EFFECT/E141.P", effect.swallow_slash_source);
  root.Write("disc/MENU/MAINMENU.PRG", "");
  root.Write(content::DataStore::ManifestName,
             "lba\tsize\tform\tpath\n0\t" +
                 std::to_string(effect.resident_source.size()) +
                 "\traw\tEFFECT/E000.P\n40000\t" +
                 std::to_string(effect.swallow_slash_source.size()) +
                 "\traw\tEFFECT/E141.P\n" + std::to_string(kMenuSector) +
                 "\t0\traw\tMENU/MAINMENU.PRG\n");
  root.Write(content::EffectPath(kResidentId), effect.resident.dump(2));
  root.Write(content::EffectPath(kSwallowSlashId), swallow_slash.dump(2));
  for (const auto& [path, bytes] : effect.files) root.Write(path, bytes);
  content::ConversionManifest manifest;
  manifest.converters.insert(effect.converters.begin(),
                             effect.converters.end());
  manifest.outputs = effect.outputs;
  const auto written =
      VS::Extract::WriteConversionManifest(root.Root(), manifest);
  if (!written) FAIL(written.error());
  root.Open();
}

// The frame records the renderers draw into: a whole primitive buffer and
// ordering table, restored afterwards.
struct FrameScope {
  render::FrameScratch saved_frame = render::FrameScratchpad();
  void* saved_buffer = render::legacyPrimitiveBuffers[0];
  void* saved_table = render::legacyOrderingTables[0];
  void* saved_overlay_table = render::legacyCurrentOrderingTable;
  int saved_framebuffer = render::frameBuf;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x20000 / 4, 0);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(0x2088 / 4);

  FrameScope() {
    render::frameBuf = 0;
    render::legacyPrimitiveBuffers[0] = storage.data();
    render::legacyOrderingTables[0] = ordering.data();
    render::legacyCurrentOrderingTable = ordering.data();
    Begin();
  }
  FrameScope(const FrameScope&) = delete;
  FrameScope& operator=(const FrameScope&) = delete;
  FrameScope(FrameScope&&) = delete;
  FrameScope& operator=(FrameScope&&) = delete;
  ~FrameScope() {
    render::FrameScratchpad() = saved_frame;
    render::legacyPrimitiveBuffers[0] = saved_buffer;
    render::legacyOrderingTables[0] = saved_table;
    render::legacyCurrentOrderingTable = saved_overlay_table;
    render::frameBuf = saved_framebuffer;
  }
  // A new frame: an empty primitive buffer and ordering table.
  void Begin() {
    render::packetScratch.primitive_cursor = storage.data();
    render::packetScratch.ordering_table = ordering.data() + 18;
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
};

// The disc queue, drive, effect loaders, texture pages, particle pool,
// effect runtime and game heap a battle's effect runtime owns, saved and
// emptied; the runtime is then started as a battle starts it. The action and
// secondary packages are left bound to the store's documents, which their
// records keep alive: a saved copy would view the replaced records.
class ProductionScope {
 public:
  explicit ProductionScope(std::span<const std::uint8_t> battle_module)
      : saved_handlers_(std::to_array(fx::scriptOpcodeHandlers)),
        saved_context_(fx::LoadLiveEffectResourceContext()),
        saved_resources_(fx::LoadLiveEffectResourceState()),
        saved_primary_(fx::LivePrimaryEffectState()),
        saved_token_(fx::primaryToken),
        saved_action_request_(fx::actionRequest),
        saved_secondary_request_(fx::secondaryRequest),
        saved_primaries_(fx::primaryInstances),
        saved_secondaries_(fx::secondaryInstances),
        saved_current_(fx::currentInstance),
        saved_reload_(fx::menuReloadSlot),
        saved_variant_(fx::actionVariant),
        saved_buffer_index_(fx::effectBufferIndex),
        saved_camera_(fx::savedActionCamera),
        saved_effect_camera_(fx::effectCamera),
        saved_owner_(content::overlayWorkspaceOwner),
        saved_counts_(content::discRequestCounts),
        saved_drive_(content::discDriveState),
        saved_play_time_(VS::State::playTime),
        saved_read_buffer_(content::legacyDiscReadBuffer),
        saved_pages_(render::LiveTexturePages()),
        saved_capacity_(fx::particleCapacity),
        saved_free_(fx::freeParticles),
        saved_used_(fx::usedParticleCount),
        saved_pool_(fx::particlePool),
        saved_references_(fx::particlePoolReferences),
        saved_drag_(fx::particleDrag),
        saved_gravity_(fx::particleGravity) {
    REQUIRE(saved_resources_.texture_buffer.id == fx::EffectBufferId::kNone);
    const auto tables = content::ModulePointerTables();
    const auto handlers = std::ranges::find(
        tables, reinterpret_cast<void**>(fx::scriptOpcodeHandlers),
        &content::ModulePointerTable::target);
    REQUIRE(handlers != tables.end());
    REQUIRE(content::RelocateModulePointerTable(*handlers, battle_module,
                                                content::ModuleSymbols()));
    std::ranges::copy(fx::effectRenderers, saved_renderers_.begin());
    std::ranges::copy(fx::tokenBitmaps, saved_tokens_.begin());
    std::memcpy(saved_slots_.data(), content::discRequestSlots.data(),
                sizeof content::discRequestSlots);
    std::memset(content::discRequestSlots.data(), 0,
                sizeof content::discRequestSlots);
    content::discRequestCounts = content::DiscRequestCounts{};
    content::discDriveState.state = content::DiscDriveState::kIdle;
    fx::StoreLiveEffectResourceState({});
    content::overlayWorkspaceOwner = 0;
    render::InitializeLiveTexturePages();
    initial_pages_ = render::LiveTexturePages();
    fx::particlePool = nullptr;
    fx::freeParticles = nullptr;
    fx::usedParticleCount = 0;
    fx::particleCapacity = 0;
    fx::LiveInitEffectRuntime();
  }
  ProductionScope(const ProductionScope&) = delete;
  ProductionScope& operator=(const ProductionScope&) = delete;
  ProductionScope(ProductionScope&&) = delete;
  ProductionScope& operator=(ProductionScope&&) = delete;
  ~ProductionScope() {
    fx::LiveAbandonActionEffect();
    fx::LiveClearPrimaryEffects();
    fx::LiveAbandonEffectResourceLoads();
    static_cast<void>(VS::Audio::UnbindLiveRoomCutsceneStream());
    static_cast<void>(VS::Audio::LiveUnbindRoomSfxBank());
    fx::StoreLiveEffectResourceContext(saved_context_);
    fx::StoreLiveEffectResourceState(saved_resources_);
    fx::StoreLivePrimaryEffectState(saved_primary_);
    fx::primaryToken = saved_token_;
    fx::actionRequest = saved_action_request_;
    fx::secondaryRequest = saved_secondary_request_;
    fx::primaryInstances = saved_primaries_;
    fx::secondaryInstances = saved_secondaries_;
    fx::currentInstance = saved_current_;
    fx::menuReloadSlot = saved_reload_;
    fx::actionVariant = saved_variant_;
    fx::effectBufferIndex = saved_buffer_index_;
    fx::savedActionCamera = saved_camera_;
    fx::effectCamera = saved_effect_camera_;
    std::ranges::copy(saved_renderers_, std::begin(fx::effectRenderers));
    std::ranges::copy(saved_tokens_, std::begin(fx::tokenBitmaps));
    content::overlayWorkspaceOwner = saved_owner_;
    std::memcpy(content::discRequestSlots.data(), saved_slots_.data(),
                sizeof content::discRequestSlots);
    content::discRequestCounts = saved_counts_;
    content::discDriveState = saved_drive_;
    VS::State::playTime = saved_play_time_;
    content::legacyDiscReadBuffer = saved_read_buffer_;
    render::LiveTexturePages() = saved_pages_;
    fx::particleCapacity = saved_capacity_;
    fx::freeParticles = saved_free_;
    fx::usedParticleCount = saved_used_;
    fx::particlePool = saved_pool_;
    fx::particlePoolReferences = saved_references_;
    fx::particleDrag = saved_drag_;
    fx::particleGravity = saved_gravity_;
    std::ranges::copy(saved_handlers_, std::begin(fx::scriptOpcodeHandlers));
  }

  // One battle frame: the effect runtime, the disc queue and the texture
  // page retirements. Returns the runtime's busy bits.
  int Frame() {
    frame_.Begin();
    const int busy = fx::LiveUpdateEffectRuntime();
    content::UpdateLiveDiscQueue();
    render::AdvanceLiveTexturePageRetirements();
    return busy;
  }

  // Runs frames until no effect plays, as combat waits on the busy bits.
  void Settle() {
    for (int frame = 0; frame < kFrameLimit && Frame() != 0; ++frame) {
    }
    CHECK(Frame() == 0);
  }

  // Nothing the effect took is still held.
  void CheckReleased() const {
    CheckInstancesReleased();
    CheckResourcesReleased();
    CheckLoadsReleased();
  }

 private:
  static void CheckInstancesReleased() {
    CHECK(fx::LivePrimaryEffectState().phase == PrimaryEffectPhase::kIdle);
    CHECK(fx::primaryInstances == nullptr);
    CHECK(fx::secondaryInstances == nullptr);
    CHECK(fx::currentInstance == nullptr);
    CHECK(fx::menuReloadSlot == nullptr);
    CHECK(fx::primaryToken == 0);
    for (std::size_t word = 0; word < fx::kEffectTokenWords; ++word) {
      CAPTURE(word);
      CHECK(std::span(fx::tokenBitmaps)[word] == 0);
    }
  }

  static void CheckResourcesReleased() {
    const fx::EffectResourceState resources = fx::LoadLiveEffectResourceState();
    CHECK(resources.texture_buffer.id == fx::EffectBufferId::kNone);
    CHECK_FALSE(resources.purge_overlay_loaded);
    CHECK(resources.images.SheetCount() == 0);
    CHECK(content::overlayWorkspaceOwner == 0);
    CHECK(fx::particlePoolReferences == 0);
    CHECK(fx::particlePool == nullptr);
    CHECK(VS::Core::Memory::GameHeap().Empty());
  }

  void CheckLoadsReleased() const {
    CHECK(content::discRequestCounts.waiting == 0);
    CHECK(content::discRequestCounts.reading == 0);
    CHECK(std::ranges::none_of(content::discRequestSlots, [](const auto& slot) {
      return slot.state != content::DiscRequestState::kFree;
    }));
    CHECK(render::LiveTexturePages() == initial_pages_);
  }

  struct alignas(VS::Core::Memory::kHeapUnitBytes) Arena {
    std::array<std::byte, std::size_t{16} * 131072> bytes{};
  };
  std::unique_ptr<Arena> arena_ = std::make_unique<Arena>();
  VS::Core::Memory::ScopedLiveGameHeap heap_{arena_->bytes};
  FrameScope frame_;
  decltype(std::to_array(fx::scriptOpcodeHandlers)) saved_handlers_;
  fx::EffectResourceContext saved_context_;
  fx::EffectResourceState saved_resources_;
  fx::PrimaryEffectState saved_primary_;
  char saved_token_;
  fx::LiveActionEffectRequest saved_action_request_;
  fx::LiveActionEffectRequest saved_secondary_request_;
  fx::LiveEffectInstance* saved_primaries_;
  fx::LiveEffectInstance* saved_secondaries_;
  fx::LiveEffectInstance* saved_current_;
  content::DiscQueueSlot* saved_reload_;
  std::uint8_t saved_variant_;
  std::uint8_t saved_buffer_index_;
  fx::LiveEffectCamera saved_camera_;
  fx::LiveEffectCamera saved_effect_camera_;
  char saved_owner_;
  content::DiscRequestCounts saved_counts_;
  content::DiscDrive saved_drive_;
  VS::State::PlayTime saved_play_time_;
  decltype(content::legacyDiscReadBuffer) saved_read_buffer_;
  render::TexturePageTable saved_pages_;
  render::TexturePageTable initial_pages_{};
  std::int32_t saved_capacity_;
  fx::LiveParticle* saved_free_;
  std::int32_t saved_used_;
  fx::LiveParticle* saved_pool_;
  std::int32_t saved_references_;
  std::int32_t saved_drag_;
  VS::Core::Math::VECTOR saved_gravity_;
  std::array<fx::BehaviorId, std::size(fx::effectRenderers)> saved_renderers_{};
  std::array<int, std::size(fx::tokenBitmaps)> saved_tokens_{};
  std::array<content::DiscQueueSlot, 32> saved_slots_{};
};

// Swallow Slash from a point to a point. A point's pad names the actor its
// impacts reach; kNoActor is past the actor slots and is no world label, so
// they reach nothing and the effect needs no battle.
constexpr std::int16_t kNoActor = 0x40;
fx::LiveActionEffectRequest SwallowSlashRequest() {
  fx::LiveActionEffectRequest request{};
  request.effect_id = kSwallowSlash;
  request.count = 1;
  request.source.type = fx::kPositionEndpoint;
  request.source.position = {.vx = 0, .vy = -400, .vz = 0, .pad = kNoActor};
  std::span(request.targets)[0].type = fx::kPositionEndpoint;
  std::span(request.targets)[0].position = {
      .vx = 0, .vy = -400, .vz = 600, .pad = kNoActor};
  return request;
}

// What playing an action effect showed.
struct Playback {
  std::vector<std::pair<int, PrimaryEffectPhase>> phases;
  int attached_frame = -1;
  std::optional<fx::BehaviorId> attached;
  std::size_t sprite_count = 0;
  std::int32_t first_u = -1;
  std::uint16_t first_frame = 0;
  // Frames a secondary effect the action spawned was playing.
  int secondary_frames = 0;
  int frames = 0;
};

// Plays `request` as combat does: it starts its track once the package
// waits for one, and runs until the effect and the secondary effects it
// spawned have ended, or `stop` (a phase) is reached.
Playback Play(ProductionScope& scope, fx::LiveActionEffectRequest request,
              std::optional<PrimaryEffectPhase> stop = std::nullopt) {
  Playback playback;
  const int token = fx::LiveBeginActionEffect(&request, 0, 0);
  CHECK(token != 0);
  PrimaryEffectPhase phase = fx::LivePrimaryEffectState().phase;
  playback.phases.emplace_back(0, phase);
  for (int frame = 1; frame <= kFrameLimit; ++frame) {
    if (phase == stop) break;
    if (phase == PrimaryEffectPhase::kAwaitingTrack) {
      playback.sprite_count = fx::actionPackage.textures.size();
      if (!fx::actionPackage.textures.empty()) {
        playback.first_u = fx::actionPackage.textures.front().u;
      }
      if (!fx::actionPackage.texture_tables[0].empty()) {
        playback.first_frame = fx::actionPackage.texture_tables[0][0].first;
      }
      CHECK(fx::LiveStartEffectTrack(0) == 1);
    }
    const int busy = scope.Frame();
    if (playback.attached_frame < 0 && fx::primaryInstances != nullptr &&
        fx::primaryInstances->context.renderer != nullptr) {
      playback.attached_frame = frame;
      playback.attached = fx::primaryInstances->context.renderer->behavior;
    }
    if (fx::secondaryInstances != nullptr) ++playback.secondary_frames;
    const PrimaryEffectPhase next = fx::LivePrimaryEffectState().phase;
    if (next != phase) {
      playback.phases.emplace_back(frame, next);
      phase = next;
    }
    playback.frames = frame;
    if (phase == PrimaryEffectPhase::kIdle && busy == 0) break;
  }
  return playback;
}

// The frame `playback` entered `phase`, or -1.
int FrameOf(const Playback& playback, PrimaryEffectPhase phase) {
  const auto found = std::ranges::find(
      playback.phases, phase, &std::pair<int, PrimaryEffectPhase>::second);
  return found != playback.phases.end() ? found->first : -1;
}

void CheckPlayedToIdle(const Playback& playback) {
  for (const auto& [frame, phase] : playback.phases) {
    UNSCOPED_INFO("frame " << frame << ": phase "
                           << static_cast<int>(std::to_underlying(phase)));
  }
  REQUIRE(playback.phases.back().second == PrimaryEffectPhase::kIdle);
  CHECK(FrameOf(playback, PrimaryEffectPhase::kPlayingTracks) > 0);
  CHECK(FrameOf(playback, PrimaryEffectPhase::kReloadingMenu) >
        FrameOf(playback, PrimaryEffectPhase::kPlayingTracks));
}

std::expected<std::vector<std::byte>, std::string> NoStream(
    std::string_view /*id*/) {
  return {};
}

// The edit demonstration's changes to E141: PLG134's trail for PLG141's, the
// renderer key due 8 frames sooner and the first sprite one texel right.
void EditSwallowSlash(Json& swallow_slash) {
  Json& package = swallow_slash.at("package");
  REQUIRE(package.at("behaviors").at(0) == "PLG141.Trail");
  package["behaviors"][0] = "PLG134.Trail";
  Json& track = package.at("timelines").at(0).at("tracks").at(0);
  REQUIRE(track.at("type") == "renderers");
  Json& key = track.at("keys").at(0);
  REQUIRE(key.at("due") == 12);
  key["due"] = 4;
  Json& sprite = package.at("sprites").at("sprites").at(0);
  sprite["u"] = sprite.at("u").get<int>() + 1;
}
}  // namespace

// Swallow Slash (E141) plays from its converted package: it loads its
// textures and package, attaches PLG141's trail when its renderer key is due,
// spawns the secondary effects its script names, reloads the menu module and
// returns every resource it and they took.
TEST_CASE("A converted action effect plays through production and frees all",
          "[effects][effect-production][extract]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, effect->swallow_slash);
  ProductionScope scope{effect->battle_module};
  const Playback playback = Play(scope, SwallowSlashRequest());
  CheckPlayedToIdle(playback);
  CHECK(FrameOf(playback, PrimaryEffectPhase::kLoadingTextures) > 0);
  CHECK(FrameOf(playback, PrimaryEffectPhase::kAwaitingTrack) > 0);
  CHECK(playback.sprite_count == 26);
  REQUIRE(playback.attached.has_value());
  CHECK(playback.attached == fx::FindBehavior("PLG141.Trail"));
  CHECK(playback.attached_frame >
        FrameOf(playback, PrimaryEffectPhase::kPlayingTracks));
  CHECK(playback.secondary_frames > 0);
  scope.CheckReleased();
}

// The edit demonstration: E141's JSON names PLG134's trail, makes its
// renderer key due 8 frames sooner and moves its first sprite one texel.
// Production plays all three without E141.P being rebuilt: the store keeps
// the original P file, whose hash the manifest still names.
TEST_CASE("An edited effect package plays its edits through production",
          "[effects][effect-production][extract]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  Playback original;
  {
    const VS::test_support::ScratchDataRoot root("effect-production");
    PublishEffects(root, *effect, effect->swallow_slash);
    ProductionScope scope{effect->battle_module};
    original = Play(scope, SwallowSlashRequest());
    CheckPlayedToIdle(original);
  }
  Json edited = effect->swallow_slash;
  EditSwallowSlash(edited);
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, edited);
  ProductionScope scope{effect->battle_module};
  const Playback playback = Play(scope, SwallowSlashRequest());
  CheckPlayedToIdle(playback);
  CHECK(fx::effectRenderers[0] == fx::FindBehavior("PLG134.Trail"));
  REQUIRE(playback.attached.has_value());
  CHECK(playback.attached == fx::FindBehavior("PLG134.Trail"));
  CHECK(playback.attached_frame == original.attached_frame - 8);
  CHECK(playback.first_u == original.first_u + 1);
  scope.CheckReleased();
}

// The native package can pass what the P form holds: 3000 more sprites make
// the sprite block larger than its 16-bit size reaches, and channel 0 opens
// on the last one. The byte form refuses it; production binds every sprite
// and plays the effect to its end.
TEST_CASE("An effect package past the byte form plays through production",
          "[effects][effect-production][extract]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  constexpr std::size_t kAdded = 3000;
  Json edited = effect->swallow_slash;
  Json& sprites = edited.at("package").at("sprites");
  const std::size_t count = sprites.at("sprites").size();
  const Json first = sprites.at("sprites").at(0);
  for (std::size_t index = 0; index < kAdded; ++index) {
    sprites["sprites"].push_back(first);
  }
  const std::size_t last = count + kAdded - 1;
  sprites["channels"][0]["frames"][0]["first"] = last;
  const std::string text = edited.dump(2);
  const auto parsed =
      content::ParseEffectDocument(std::as_bytes(std::span(text)), "large");
  REQUIRE(parsed.has_value());
  if (!parsed) return;
  const auto encoded =
      content::EncodeEffectPackage(parsed->package, nullptr, NoStream, "large");
  REQUIRE_FALSE(encoded.has_value());
  if (!encoded) CHECK(encoded.error().contains("the byte form holds at most"));
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, edited);
  ProductionScope scope{effect->battle_module};
  const Playback playback = Play(scope, SwallowSlashRequest());
  CheckPlayedToIdle(playback);
  CHECK(playback.sprite_count == count + kAdded);
  CHECK(playback.first_frame == last);
  scope.CheckReleased();
}

// Combat abandons an effect in any phase (a cancelled action, a room or
// battle reset); each abandon returns everything, and the effect plays again
// after it.
TEST_CASE("Abandoning an action effect in any phase frees all it took",
          "[effects][effect-production][extract]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, effect->swallow_slash);
  ProductionScope scope{effect->battle_module};
  const Playback full = Play(scope, SwallowSlashRequest());
  CheckPlayedToIdle(full);
  for (const auto& [frame, phase] : full.phases) {
    if (phase == PrimaryEffectPhase::kIdle) continue;
    CAPTURE(std::to_underlying(phase));
    static_cast<void>(Play(scope, SwallowSlashRequest(), phase));
    REQUIRE(fx::LivePrimaryEffectState().phase == phase);
    fx::LiveAbandonActionEffect();
    scope.Settle();
    scope.CheckReleased();
  }
  CheckPlayedToIdle(Play(scope, SwallowSlashRequest()));
  scope.CheckReleased();
}

namespace {
void CheckSecondaryTrail(ProductionScope& scope,
                         const fx::LiveEffectScript& script, bool waiting) {
  fx::LiveActionEffectTarget point{};
  for (int repeat = 0; repeat < 3; ++repeat) {
    fx::LiveEffectSpawnRequest spawn{};
    spawn.source = spawn.emit_from = spawn.target = spawn.emit_to = &point;
    spawn.script = &script;
    spawn.token = static_cast<std::uint8_t>(fx::LiveAllocateEffectToken());
    auto* instance = fx::LiveCreateSecondaryEffectInstance(&spawn);
    REQUIRE(instance);
    fx::LiveSetSecondaryEffectPhase(
        std::to_underlying(fx::SecondaryEffectPhase::kStarting), instance);
    static_cast<void>(scope.Frame());
    REQUIRE(fx::particlePoolReferences == 1);
    static_cast<void>(scope.Frame());
    if (waiting) {
      REQUIRE(fx::secondaryInstances == instance);
      REQUIRE(instance->context.renderer != nullptr);
      CHECK_FALSE(instance->context.renderer->state.Empty());
      static_cast<void>(scope.Frame());
    }
    scope.CheckReleased();
  }
}
}  // namespace

TEST_CASE(
    "Secondary trail scripts release their owners on wait, end or refusal",
    "[effect-production][extract][secondary-cleanup]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, effect->swallow_slash);
  ProductionScope scope{effect->battle_module};
  const auto trail = fx::BoneTrailConfig{.life = 1}.Pack();
  const content::EffectInstruction attach{.opcode = 5, .operands = {0, trail}};
  const content::EffectInstruction end{.opcode = 3};
  CheckSecondaryTrail(scope,
                      {attach,
                       {.opcode = 6, .operands = {3}},
                       {.opcode = 0, .operands = {1}},
                       end},
                      true);
  CheckSecondaryTrail(scope, {attach, end}, false);
  CheckSecondaryTrail(scope, {attach}, false);
}

// Played three times in a row, then begun again while playing (a new action
// replaces the running one), the effect ends with nothing held each time.
TEST_CASE("Repeated and replaced action effects free all they took",
          "[effects][effect-production][extract]") {
  const auto effect = ReadExtractedEffect();
  if (!effect) SKIP("Extracted Native/data is unavailable");
  const VS::test_support::ScratchDataRoot root("effect-production");
  PublishEffects(root, *effect, effect->swallow_slash);
  ProductionScope scope{effect->battle_module};
  for (int round = 0; round < 3; ++round) {
    CAPTURE(round);
    CheckPlayedToIdle(Play(scope, SwallowSlashRequest()));
    scope.CheckReleased();
  }
  static_cast<void>(
      Play(scope, SwallowSlashRequest(), PrimaryEffectPhase::kPlayingTracks));
  REQUIRE(fx::LivePrimaryEffectState().phase ==
          PrimaryEffectPhase::kPlayingTracks);
  CheckPlayedToIdle(Play(scope, SwallowSlashRequest()));
  scope.CheckReleased();
}
