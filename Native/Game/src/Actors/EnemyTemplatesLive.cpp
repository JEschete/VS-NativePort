#include "Actors/EnemyTemplatesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "Battle/Ai/ActorSettingsLive.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssetsLive.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedModels.hpp"
#include "Content/DataStore.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/NativeText.hpp"
#include "Content/ShpModelFiles.hpp"

namespace VS::Actors {
namespace {

// The weapon-category model plays its category's special banks
// (ActorAssets.cpp MaterialModelSequenceFile).
constexpr std::uint8_t kCategoryBankModel = 2;
// The material-model banks' first sector, and the category whose first bank
// stands in for a pair without one (ActorAssets.cpp).
constexpr std::uint32_t kMaterialModelFirstSector = 0x1943E;
constexpr std::size_t kFallbackCategory = 2;

using SlotResult = std::expected<EnemySpecialSlot, std::string>;

// The animation output converted from the bank that starts at `sector`.
std::expected<std::string, std::string> AnimationAt(
    const Content::DataStore& store, std::uint32_t sector) {
  const Content::DataStore::Entry* entry = store.FindBySector(sector);
  if (entry == nullptr || entry->lba != sector) {
    return std::unexpected(std::format(
        "no file starts at weapon-category bank sector {}", sector));
  }
  const Content::ConversionManifest* manifest = store.Conversions();
  if (manifest != nullptr) {
    const auto output = std::ranges::find_if(
        manifest->outputs, [entry](const Content::ConversionOutput& output) {
          return output.converter == Content::kSeqAnimationConverterName &&
                 output.source == entry->path;
        });
    if (output != manifest->outputs.end()) return output->id;
  }
  return std::unexpected(std::format("{} has no {} output", entry->path,
                                     Content::kSeqAnimationConverterName));
}

// The loaded material-model tables' bank for `category`'s slot `slot`, or its
// fallback when the pair has none.
SlotResult CategorySlot(const Content::DataStore& store, std::uint8_t category,
                        std::uint8_t slot) {
  constexpr std::size_t kModels = Content::legacy_files::kMaterialModels;
  const auto& sectors = Content::legacyMaterialModelSequenceSectorCounts;
  const auto& offsets = Content::legacyMaterialModelSequenceDiscOffsets;
  if (category >= sectors.size() || slot >= kModels) {
    return std::unexpected(std::format(
        "special animation: weapon category {} slot {} is outside the "
        "material-model tables",
        category, slot + 1));
  }
  std::size_t row = category;
  std::size_t column = slot;
  if (sectors.at(row).at(column) == 0) {
    row = kFallbackCategory;
    column = 0;
  }
  if (sectors.at(row).at(column) == 0) {
    return std::unexpected(
        "special animation: missing weapon-category fallback bank");
  }
  auto animation = AnimationAt(
      store, kMaterialModelFirstSector + offsets.at(row).at(column));
  if (!animation) return std::unexpected(animation.error());
  return EnemySpecialSlot{.animation = std::move(*animation),
                          .refuse_animation = false};
}

// The body bank of `archetype`'s slot `slot`; a slot without a bank and with
// no sectors plays nothing and refuses its animation.
SlotResult BodySlot(const Content::ActorArchetypeDefinition& archetype,
                    std::uint8_t slot) {
  if (!archetype.body) {
    return std::unexpected(archetype.id + ": missing special-animation body");
  }
  const auto& slots = archetype.body->sequence_bank_ids.special;
  if (slot >= slots.size()) {
    return std::unexpected(std::format("{}: missing special-animation slot {}",
                                       archetype.id, slot + 1));
  }
  const auto& bank_id = slots.at(slot);
  if (!bank_id) {
    const auto bytes =
        archetype.body->shp.layout.special_sequence_sizes.at(slot);
    if (bytes < Content::DataStore::kDataSectorBytes) {
      return EnemySpecialSlot{.animation = std::nullopt,
                              .refuse_animation = true};
    }
    return std::unexpected(std::format("{}: missing special-animation slot {}",
                                       archetype.id, slot + 1));
  }
  const auto bank = std::ranges::find(archetype.body->sequences, *bank_id,
                                      &Content::ShpSequenceBankDocument::id);
  if (bank == archetype.body->sequences.end()) {
    return std::unexpected(archetype.id + ": missing special-animation bank " +
                           *bank_id);
  }
  return EnemySpecialSlot{.animation = *bank_id, .refuse_animation = false};
}

std::expected<std::shared_ptr<const Content::ShpModelDocument>, std::string>
BodyTexture(const Content::DataStore& store,
            const Content::ShpModelDocument& model) {
  if (model.shp.texture) return nullptr;
  if (!model.shp.lender || store.Conversions() == nullptr) {
    return std::unexpected(model.id + ": missing texture source");
  }
  const auto source = std::format("OBJ/{:02X}.SHP", *model.shp.lender);
  const auto& outputs = store.Conversions()->outputs;
  const auto found = std::ranges::find_if(
      outputs, [&](const Content::ConversionOutput& output) {
        return output.source == source &&
               output.converter == Content::kShpModelConverterName;
      });
  if (found == outputs.end()) {
    return std::unexpected(model.id + ": no converted texture source " +
                           source);
  }
  auto texture = Content::LoadCharacterModelDefinition(store, found->id);
  if (!texture) return std::unexpected(texture.error());
  if (!(*texture)->shp.texture) {
    return std::unexpected(model.id + ": texture source has no own texture");
  }
  return texture;
}

std::expected<NativeRoomEnemyAssets, std::string> LoadRoomAssets(
    const Content::DataStore& store, const Content::EnemyDefinition& enemy) {
  auto archetype =
      Content::LoadActorArchetypeDefinition(store, enemy.archetype);
  if (!archetype) return std::unexpected(archetype.error());
  if (!(*archetype)->body) {
    return std::unexpected(enemy.id + ": archetype has no body");
  }
  auto texture = BodyTexture(store, *(*archetype)->body);
  if (!texture) return std::unexpected(texture.error());
  NativeRoomEnemyAssets result{.archetype = *archetype,
                               .body_texture = *texture};
  if (enemy.actor.secondary_body) {
    auto secondary = Content::LoadCharacterModelDefinition(
        store, *enemy.actor.secondary_body);
    if (!secondary) return std::unexpected(secondary.error());
    auto secondary_texture = BodyTexture(store, **secondary);
    if (!secondary_texture) return std::unexpected(secondary_texture.error());
    result.secondary_body = *secondary;
    result.secondary_texture = *secondary_texture;
  }
  return result;
}

}  // namespace

EnemySpecialSlotResolver LiveEnemySpecialSlots(
    const Content::DataStore& store) {
  auto scope = std::make_shared<Content::EnemyCatalogResourceScope>(store);
  return
      [&store, scope](const Content::EnemyDefinition& enemy,
                      std::uint8_t category, std::uint8_t slot) -> SlotResult {
        if (enemy.actor.legacy_model_id == kCategoryBankModel) {
          return CategorySlot(store, category, slot);
        }
        auto archetype = scope->Archetype(enemy.archetype);
        if (!archetype) return std::unexpected(archetype.error());
        return BodySlot(**archetype, slot);
      };
}

std::expected<CharacterTemplate, std::string> BuildLiveEnemyTemplate(
    std::string_view enemy_id) {
  const Content::DataStore* store = Content::DataStore::Get();
  const Content::EnemyCatalog* enemies =
      store != nullptr ? store->Enemies() : nullptr;
  if (enemies == nullptr || store->SaveText() == nullptr) {
    return std::unexpected("no enemy catalog or native text is loaded");
  }
  const auto ref = enemies->Find(enemy_id);
  if (!ref) {
    return std::unexpected(
        std::format("the enemy catalog does not define {}", enemy_id));
  }
  const auto tables = Battle::Ai::LiveActorAiSettingsTables();
  const EnemyTemplateSources sources{
      .enemies = *enemies,
      .text = store->SaveText()->catalog,
      .ai_tables = tables,
      .special_slots = LiveEnemySpecialSlots(*store)};
  auto character = BuildEnemyTemplate(sources, *ref);
  if (!character) return character;
  const auto* enemy = enemies->Get(*ref);
  if (enemy == nullptr) {
    return std::unexpected("enemy catalog reference was retired");
  }
  auto assets = LoadRoomAssets(*store, *enemy);
  if (!assets) return std::unexpected(assets.error());
  character->native_assets = std::move(*assets);
  return character;
}

bool LiveEnemyUsesSecondaryBody(std::string_view enemy_id) {
  const Content::DataStore* store = Content::DataStore::Get();
  const Content::EnemyCatalog* enemies =
      store != nullptr ? store->Enemies() : nullptr;
  const auto ref = enemies != nullptr ? enemies->Find(enemy_id) : std::nullopt;
  const Content::EnemyDefinition* enemy = ref ? enemies->Get(*ref) : nullptr;
  return enemy != nullptr && enemy->actor.secondary_body.has_value();
}

}  // namespace VS::Actors
