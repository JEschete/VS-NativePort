#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AppearanceLiveState.hpp"
#include "Actors/ModelRenderingLive.hpp"
#include "Actors/ModelRenderingLiveState.hpp"
#include "Actors/Movement.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/Textures.hpp"
#include "Actors/WeaponModel.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hud.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/ConvertedImages.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/OverlayWorkspaceLive.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/RoomRenderingLiveState.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/ActorPreviewLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/Status/ActorStatus.hpp"
#include "Menu/Status/ActorSwitchingLive.hpp"
#include "Menu/Status/LimbControllersLive.hpp"
#include "Menu/Status/TerminalControllersLiveInternal.hpp"
#include "Render/Camera.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/ModelDraw.hpp"
#include "Render/ModelGeometryLive.hpp"
#include "Render/ModelWorkspace.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/Textures.hpp"

namespace status_terminal_live_tests {
namespace st = VS::Menu::Status;
namespace fw = VS::Menu::Framework;
namespace memory = VS::Core::Memory;
using equipment_detail_tests::ArrayRestore;
using equipment_detail_tests::ValueRestore;
inline constexpr std::size_t kArenaBytes = 0x400000;
inline constexpr std::size_t kPrimitiveWords = 0x20000 / sizeof(std::uint32_t);
inline constexpr std::size_t kOrderingWords = 0x2088 / sizeof(std::uint32_t);
inline constexpr int kSourceModel = 1;
inline constexpr int kSourceBattleSequence = 2;
inline constexpr int kAssetPollLimit = 256;
using Row = fw::MenuRow;
inline constexpr auto kRowBytes = fw::kRowCount * sizeof(Row);
inline constexpr auto kTypeBytes = fw::kRowTypeCount * sizeof(int);
inline constexpr auto kDataBytes = fw::kStringBufferBytes + kTypeBytes;
inline constexpr auto kWorkspaceBytes = kRowBytes + kDataBytes;

[[nodiscard]] inline std::vector<std::uint8_t> ReadOriginal(const char* path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    throw std::runtime_error(std::string("missing original asset: ") + path);
  }
  return {std::istreambuf_iterator<char>(stream), {}};
}

struct FrameRestore {
  st::TerminalFrame previous = st::terminal_live::LoadFrame();
  ~FrameRestore() { st::terminal_live::StoreFrame(previous); }
};

struct GeometryRestore {
  VS::Core::Math::PerspectiveProjection saved =
      VS::Render::LiveFrameProjection();
  GeometryRestore() {
    VS::Render::LiveFrameProjection().SetScreenOffset(160, 112);
  }
  ~GeometryRestore() { VS::Render::LiveFrameProjection() = saved; }
  GeometryRestore(const GeometryRestore&) = delete;
  GeometryRestore& operator=(const GeometryRestore&) = delete;
};

struct MainMenuScope {
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.menu_row_y_offset)>
      y{VS::Menu::Framework::SessionState().main_menu.menu_row_y_offset};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.selected_row)>
      selected{VS::Menu::Framework::SessionState().main_menu.selected_row};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.sub_menu_id)>
      submenu{VS::Menu::Framework::SessionState().main_menu.sub_menu_id};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.sub_menu_page)>
      page{VS::Menu::Framework::SessionState().main_menu.sub_menu_page};
  ValueRestore<decltype(VS::Menu::Framework::SessionState()
                            .main_menu.sub_menu_row_count)>
      rows{VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.sub_menu_row_info)>
      info{VS::Menu::Framework::SessionState().main_menu.sub_menu_row_info};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.action_menu_state)>
      action{VS::Menu::Framework::SessionState().main_menu.action_menu_state};
  ValueRestore<decltype(VS::Menu::Framework::SessionState()
                            .main_menu.background_fade_step)>
      fade{VS::Menu::Framework::SessionState().main_menu.background_fade_step};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.cursor_color)>
      cursor{VS::Menu::Framework::SessionState().main_menu.cursor_color};
  ValueRestore<decltype(VS::Menu::Framework::SessionState()
                            .main_menu.display_action_cost)>
      cost{VS::Menu::Framework::SessionState().main_menu.display_action_cost};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.hide_menu)>
      hidden{VS::Menu::Framework::SessionState().main_menu.hide_menu};
  ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.items_list_row)>
      list{VS::Menu::Framework::SessionState().main_menu.items_list_row};
  ValueRestore<VS::Menu::Framework::TrackedItems> items{
      VS::Menu::Framework::SessionItemRows()};
  MainMenuScope() { fw::ResetLiveMainMenuStatics(); }
  ~MainMenuScope() { fw::ResetLiveMainMenuStatics(); }
};

struct VramRestore {
  VS::Legacy::RECT area{0, 0, 1024, 512};
  std::vector<std::uint32_t> pixels =
      std::vector<std::uint32_t>(1024 * 512 / 2);
  VramRestore() { VS::Legacy::StoreImage(&area, pixels.data()); }
  ~VramRestore() { VS::Legacy::LoadImage(&area, pixels.data()); }
};

struct AssetStateRestore {
  ArrayRestore<VS::Content::LegacyActorAssetRequest,
               VS::Content::kActorAssetRequestCount>
      requests{VS::Content::legacyActorAssetRequests.data()};
  ValueRestore<std::uint8_t> model_phase{VS::Content::legacyModelLoadPhase};
  ValueRestore<unsigned char> parse_phase{VS::Content::modelParseResetFlag};
  ValueRestore<bool> parse_bound{VS::Content::modelParseBoundRecord};
  ValueRestore<std::uint8_t> effect_phase{VS::Content::legacyEtmLoadPhase};
  ValueRestore<int> peak{VS::Content::assetQueuePeakUsage};
  ValueRestore<int> load_phase{VS::Content::lastLoadPhaseSnapshot};
  ValueRestore<int> ticks{VS::Content::assetQueueFrameTicks};
  ValueRestore<int> kind{VS::Content::lastAssetRequestType};
  ArrayRestore<VS::Render::TextureSlot, VS::Content::kActorTextureSlots>
      actor_textures{VS::Render::legacyActorTextureSlots};
  ArrayRestore<VS::Render::TextureSlot, VS::Content::kWeaponTextureSlots>
      weapon_textures{VS::Render::legacyWeaponTextureSlots};
  ValueRestore<VS::Render::TexturePageTable> texture_pages{
      VS::Render::LiveTexturePages()};
  ArrayRestore<std::uint8_t, VS::Actors::kTextureSlotOriginBytes>
      texture_origins{VS::Actors::textureSlotOrigins.data()};
  ArrayRestore<std::uint8_t, VS::Actors::kTextureSlotRowOffsetBytes>
      texture_rows{VS::Actors::textureSlotRowOffsets.data()};
  ArrayRestore<VS::Field::GimmickInstance*,
               std::size(VS::Field::gimmickInstances)>
      gimmicks{VS::Field::gimmickInstances.data()};
  ValueRestore<char> forced_overrides{VS::Actors::forcedModelOverrides};
  ValueRestore<std::uint8_t> bank_index{VS::Actors::sharedSequenceBankIndex};
  ValueRestore<char> update_complete{VS::Actors::isActorUpdateComplete};
  ValueRestore<std::uint8_t> pushed_gimmick{VS::Actors::pushedGimmickIndex};
  ValueRestore<decltype(VS::Content::objectDataLoadStep)> equipment_step{
      VS::Content::objectDataLoadStep};
  ValueRestore<void*> sequence_work{VS::Actors::sequenceWorkBuffer};
};

struct AudioRestore {
  ArrayRestore<VS::Audio::CommandHandler,
               std::size(VS::Audio::Mixer::kCommandHandlers)>
      handlers{VS::Audio::Mixer::kCommandHandlers};
  ValueRestore<VS::Audio::LegacyCommandArguments> arguments{
      VS::Audio::Driver::commandArguments};
  ValueRestore<VS::Audio::CommandParams> parameters{
      VS::Audio::Mixer::commandParams};
  ValueRestore<VS::Audio::DriverFlags> controls{
      VS::Audio::Driver::controlLatches};
  ValueRestore<VS::Audio::VoiceScheduler> voices{
      VS::Audio::Mixer::voiceScheduler};
  ArrayRestore<VS::Audio::SeqChannel,
               std::size(VS::Audio::SoundEffects::channels)>
      effects{VS::Audio::SoundEffects::channels};
};

struct PreviewOwner {
  std::span<std::byte> arena;
  VS::Actors::ActorRecord* source = nullptr;

  ~PreviewOwner() {
    const bool source_live =
        source != nullptr && memory::LivePayloadCapacity(source).has_value();
    const void* model = source_live ? source->instance.model : nullptr;
    if (VS::Actors::actorRecords[1] != nullptr &&
        memory::LivePayloadCapacity(VS::Actors::actorRecords[1])) {
      fw::ReleaseLiveActorPreview();
    }
    if (source_live) {
      if (VS::Actors::actorRecords[0] == source) {
        static_cast<void>(VS::Content::ReleaseLiveActorModel(0));
      }
      memory::FreeLiveFromLowEnd(source);
    }
    VS::Render::ForgetLiveModelExtent(model);
    VS::Actors::ForgetSequenceBanks(arena.data(), arena.size());
  }
};

struct Fixture {
  GeometryRestore geometry;
  VramRestore vram;
  equipment_detail_tests::LiveFixture framework;
  MainMenuScope main_menu;
  FrameRestore saved_frame;
  ValueRestore<st::terminal_live::TerminalProgramState> saved_terminal{
      st::terminal_live::TerminalState()};
  ValueRestore<VS::Render::FrameScratch> saved_scratch{
      VS::Render::FrameScratchpad()};
  ValueRestore<int> saved_projection{VS::Render::projectionDistance};
  ValueRestore<int> saved_framebuffer{VS::Render::frameBuf};
  ValueRestore<void*> saved_primitives{VS::Render::legacyPrimitiveBuffers[0]};
  ValueRestore<void*> saved_ordering{VS::Render::legacyOrderingTables[0]};
  ValueRestore<void*> saved_current_ordering{
      VS::Render::legacyCurrentOrderingTable};
  ValueRestore<char> saved_owner{VS::Content::overlayWorkspaceOwner};
  ValueRestore<decltype(VS::Battle::hudHidden)> saved_hud{
      VS::Battle::hudHidden};
  ValueRestore<decltype(VS::Battle::lowerScreenUiState)> saved_lower_ui{
      VS::Battle::lowerScreenUiState};
  ValueRestore<decltype(VS::Field::isFieldRenderingEnabled)> saved_field{
      VS::Field::isFieldRenderingEnabled};
  menu_session_tests::SavedMenuControl saved_control;
  ValueRestore<std::span<fw::MenuRow>> saved_rows{
      VS::Menu::Framework::SessionWorkspace().rows};
  ValueRestore<std::span<char>> saved_strings{
      VS::Menu::Framework::SessionWorkspace().strings};
  ValueRestore<std::span<int>> saved_types{
      VS::Menu::Framework::SessionWorkspace().row_types};
  ValueRestore<VS::Menu::Framework::TrackedItems> saved_list_text{
      VS::Menu::Framework::SessionItemRows()};
  ValueRestore<VS::Menu::Framework::ItemNameRows> saved_names{
      VS::Menu::Framework::ItemNames()};
  ValueRestore<std::uint16_t*> saved_help{VS::Menu::Framework::itemHelp};
  ValueRestore<std::uint16_t*> saved_menu12{VS::Menu::Framework::menu12Text};
  ValueRestore<VS::Menu::Framework::MenuMemory> saved_memory{
      VS::Menu::Framework::SessionMenuMemory()};
  ValueRestore<VS::Menu::StringContext> saved_context{
      VS::Battle::stringContext};
  ValueRestore<decltype(VS::Menu::Framework::State::submenu_states)>
      saved_submenus{VS::Menu::Framework::SessionState().submenu_states};
  ArrayRestore<VS::Battle::Actor*, std::size(VS::Battle::actors)> saved_actors{
      VS::Battle::actors.data()};
  ArrayRestore<VS::Actors::ActorRecord*, std::size(VS::Actors::actorRecords)>
      saved_models{VS::Actors::actorRecords.data()};
  ArrayRestore<VS::Actors::WeaponModel*, std::size(VS::Actors::weaponModels)>
      saved_weapons{VS::Actors::weaponModels};
  ValueRestore<VS::Core::Math::VECTOR> saved_scale{VS::Actors::roomActorScale};
  ValueRestore<VS::Actors::SkeletonPose> saved_pose{VS::Actors::skeletonPose};
  ValueRestore<VS::Core::Math::MATRIX> saved_root_matrix{
      VS::Actors::skeletonRootMatrix};
  ValueRestore<VS::Core::Math::MATRIX> saved_bone_camera{
      VS::Actors::boneMatrixScratch};
  ValueRestore<VS::Core::Math::MATRIX> saved_camera_basis{
      VS::Render::cameraBasisMatrix};
  ValueRestore<VS::Actors::ModelRenderContext> saved_model_context{
      VS::Actors::modelRenderContext};
  ValueRestore<char> saved_sequence_index{
      VS::Actors::lastResolvedSequenceIndex};
  ValueRestore<std::remove_reference_t<decltype(*VS::Render::ModelWorkspace())>>
      saved_model_workspace{*VS::Render::ModelWorkspace()};
  AssetStateRestore saved_assets;
  AudioRestore saved_audio;
  ArrayRestore<std::uint16_t, std::size(st::statusStrings)> saved_status_text{
      st::statusStrings};
  ArrayRestore<std::uint16_t, std::size(VS::Battle::statusStrings)>
      saved_battle_text{VS::Battle::statusStrings.data()};
  ValueRestore<fw::EquipmentDetailsState> saved_details{
      fw::SessionEquipmentDetails()};
  ArrayRestore<std::uint8_t, std::size(VS::Menu::Framework::animationIndices)>
      saved_animation{VS::Menu::Framework::animationIndices};
  VS::Content::DataStore::ScopedOverride store;
  std::vector<std::byte> arena = std::vector<std::byte>(kArenaBytes);
  memory::ScopedLiveGameHeap heap{arena};
  PreviewOwner preview_owner{arena};
  std::vector<std::uint32_t> primitives =
      std::vector<std::uint32_t>(kPrimitiveWords);
  std::array<std::uint32_t, kOrderingWords> ordering{};
  VS::Battle::ActorStats stats{};
  VS::Battle::Actor actor{};
  void* workspace = nullptr;
  void* text = nullptr;

  Fixture() {
    fw::EndProgramState(fw::MenuProgram::kMenu4);
    st::terminal_live::StoreFrame({.selected_actor = 1});
    actor.stats = &stats;
    actor.kind = 1;
    std::ranges::fill(stats.name, static_cast<char>(0xE7));
    stats.name[0] = 0x51;
    VS::Battle::actors[0] = &actor;
    for (auto& limb : stats.limbs) {
      limb.name_index = 1;
      limb.hp = limb.max_hp = 100;
    }
    workspace = memory::AllocateLiveFromHighEnd(kWorkspaceBytes);
    text = memory::AllocateLiveFromHighEnd(fw::kItemTextBytes);
    if (workspace == nullptr || text == nullptr) {
      throw std::runtime_error("terminal Live fixture allocation failed");
    }
    std::memset(workspace, 0, kWorkspaceBytes);
    auto* const rows = static_cast<fw::MenuRow*>(workspace);
    auto* const strings = reinterpret_cast<char*>(rows + fw::kRowCount);
    fw::Workspace& lent = fw::SessionWorkspace();
    lent.rows = {rows, fw::kRowCount};
    lent.strings = {strings, fw::kStringBufferBytes};
    lent.row_types = {reinterpret_cast<int*>(strings + fw::kStringBufferBytes),
                      fw::kRowTypeCount};
    VS::Content::overlayWorkspaceOwner = 6;
    BindText();
    BindFrame();
    BindPreview();
    BindFrame();
  }
  ~Fixture() { fw::EndProgramState(fw::MenuProgram::kMenu4); }

  static VS::Content::AssetAddress Address(const void* pointer) {
    return static_cast<VS::Content::AssetAddress>(
        reinterpret_cast<std::uintptr_t>(pointer));
  }
  static void DrainAssets() {
    const auto refused = VS::Content::LiveActorAssetRefusals();
    for (int tick = 0; tick < kAssetPollLimit; ++tick) {
      const int pending = VS::Content::UpdateLiveActorAssetQueue();
      if (VS::Content::LiveActorAssetRefusals() != refused) {
        throw std::runtime_error("production actor asset queue refused setup");
      }
      if (pending == 0) {
        return;
      }
    }
    throw std::runtime_error("production actor asset queue did not drain");
  }
  static VS::Content::ConvertedSource NativeSource(std::string_view path) {
    namespace content = VS::Content;
    const auto* store = content::DataStore::Get();
    const auto* entry = store == nullptr ? nullptr : store->Find(path);
    if (entry == nullptr) {
      throw std::runtime_error("missing original asset: " + std::string(path));
    }
    const bool model = path.ends_with(content::kShpExtension);
    auto source = content::FindConvertedSource(
        *store,
        {.lba = entry->lba,
         .rounded_size = static_cast<std::uint64_t>(entry->SectorCount()) *
                         content::DataStore::kDataSectorBytes,
         .extension = model ? content::kShpExtension : content::kSeqExtension,
         .converter = model ? content::kShpModelConverterName
                            : content::kSeqAnimationConverterName});
    if (!source) throw std::runtime_error(source.error());
    return *source;
  }
  static std::shared_ptr<const VS::Content::SeqFile> NativeSequence(
      std::string_view path) {
    const auto source = NativeSource(path);
    const auto bank = VS::Content::LoadCharacterAnimationDefinition(
        *VS::Content::DataStore::Get(), source.conversion->id);
    if (!bank) throw std::runtime_error(bank.error());
    return {*bank, &(*bank)->animation.file};
  }
  // Resolves an original disc path to its converted native definition and
  // queues the request with it.
  static void LoadAsset(std::string_view path,
                        VS::Content::ActorAssetRequest request) {
    namespace content = VS::Content;
    if (path.ends_with(content::kShpExtension)) {
      const auto* store = content::DataStore::Get();
      const auto definition = content::LoadCharacterModelDefinition(
          *store, NativeSource(path).conversion->id);
      if (!definition) throw std::runtime_error(definition.error());
      const auto texture =
          content::LoadCharacterTextureDefinition(*store, **definition);
      if (!texture) throw std::runtime_error(texture.error());
      request.native_model = *definition;
      request.native_texture = *texture;
    } else {
      request.native_sequence = NativeSequence(path);
    }
    if (content::QueueLiveActorAsset(request) < 0) {
      throw std::runtime_error("production actor asset queue is full");
    }
    DrainAssets();
  }
  static void LoadTextureOrigins() {
    const auto image = ReadOriginal(R"(Native\data\disc\BATTLE\BATTLE.PRG)");
    const auto entries = VS::Content::ModuleDataEntries();
    for (void* target :
         {static_cast<void*>(VS::Actors::textureSlotOrigins.data()),
          static_cast<void*>(VS::Actors::textureSlotRowOffsets.data())}) {
      const auto entry = std::ranges::find(
          entries, target, &VS::Content::ModuleDataEntry::target);
      if (entry == entries.end() ||
          !VS::Content::CopyModuleDataEntry(*entry, image)) {
        throw std::runtime_error(
            "could not load original texture slot origins");
      }
    }
  }
  void BindPreview() {
    namespace content = VS::Content;
    if (std::ranges::any_of(
            VS::Content::legacyActorAssetRequests,
            [](const auto& request) { return request.asset_kind != 0; }) ||
        VS::Content::legacyModelLoadPhase != 0 ||
        VS::Content::modelParseResetFlag != 0 ||
        VS::Content::modelParseBoundRecord) {
      throw std::runtime_error("terminal fixture requires an idle asset queue");
    }
    const auto opened = VS::Content::DataStore::OpenShared(R"(Native\data)");
    if (!opened) throw std::runtime_error(opened.error());
    LoadTextureOrigins();
    VS::Actors::InitializeLiveActorModelResources();
    preview_owner.source = static_cast<VS::Actors::ActorRecord*>(
        memory::AllocateLiveFromLowEnd(sizeof(VS::Actors::ActorRecord)));
    if (preview_owner.source == nullptr) {
      throw std::runtime_error("source actor owner allocation failed");
    }
    *preview_owner.source = {};
    LoadAsset("OBJ/01.SHP", {.kind = static_cast<std::uint8_t>(
                                 content::ActorAssetKind::kActorModelParse),
                             .target_slot = 0,
                             .model_id = kSourceModel,
                             .destination = Address(preview_owner.source),
                             .sub_kind = 0xFF});
    LoadAsset("OBJ/01_COM.SEQ", {.kind = static_cast<std::uint8_t>(
                                     content::ActorAssetKind::kSequenceParse),
                                 .target_slot = 0});
    LoadAsset("OBJ/01_BT2.SEQ", {.kind = static_cast<std::uint8_t>(
                                     content::ActorAssetKind::kSequenceParse),
                                 .target_slot = 0,
                                 .model_id = kSourceBattleSequence});
    const auto refused = content::LiveActorAssetRefusals();
    fw::LoadLiveActorPreview(0);
    const auto* preview = VS::Actors::actorRecords[1];
    if (content::LiveActorAssetRefusals() != refused || preview == nullptr ||
        preview->instance.bone_count == 0 ||
        !VS::Render::ValidateLiveActorModel(*preview) ||
        !content::LiveActorSequenceResources(1).native_common ||
        !content::LiveActorSequenceResources(1).native_battle) {
      throw std::runtime_error(
          "production actor preview did not acquire its owners");
    }
  }

  void BindText() const {
    auto bytes =
        std::span(static_cast<std::uint8_t*>(text), fw::kItemTextBytes);
    std::ranges::fill(bytes, std::uint8_t{0xE7});
    VS::Menu::Framework::ItemNames() =
        static_cast<char (*)[fw::kItemNameRowBytes]>(text);
    VS::Menu::Framework::itemHelp =
        reinterpret_cast<std::uint16_t*>(bytes.data() + fw::kItemNamesBytes);
    VS::Menu::Framework::menu12Text = reinterpret_cast<std::uint16_t*>(
        bytes.data() + fw::kItemNamesBytes + fw::kItemHelpBytes);
    std::fill_n(VS::Menu::Framework::itemHelp,
                equipment_detail_tests::kHelpEntries, std::uint16_t{4000});
    VS::Menu::Framework::itemHelp[4000] = 0xE751;
    std::ranges::fill(st::statusStrings, std::uint16_t{0xE7E7});
    std::fill_n(st::statusStrings, 61, std::uint16_t{400});
    st::statusStrings[400] = 0xE741;
    st::statusStrings[253] = 0x00FF;
    st::statusStrings[254] = 0xFF8F;
    st::statusStrings[255] = 0xE701;
    std::ranges::fill(VS::Battle::statusStrings, std::uint16_t{0xE7E7});
    VS::Battle::statusStrings[1] = 400;
    VS::Battle::statusStrings[400] = 0xE731;
    std::ranges::fill(VS::Menu::Framework::animationIndices, std::uint8_t{10});
  }
  void BindFrame() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = primitives.data();
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyCurrentOrderingTable = ordering.data();
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + equipment_detail_tests::kSceneOrderingEntry;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    VS::Render::FrameScratchpad().view_matrix = {};
    VS::Render::FrameScratchpad().camera = {};
    BeginFrame();
  }
  void BeginFrame() {
    VS::Render::FrameScratchpad().primitive_cursor = primitives.data();
    VS::Legacy::ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
  void IdleRows() const {
    for (std::size_t row = 0; row < fw::kRowCount; ++row) {
      fw::LiveMenuRow(static_cast<int>(row)).state = fw::RowState::kIdle;
    }
  }
  [[nodiscard]] std::uint8_t* State() const {
    return &VS::Menu::Framework::SessionState().submenu_states[4];
  }
};
}  // namespace status_terminal_live_tests
