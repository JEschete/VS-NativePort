#include "Actors/EnemyTemplates.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "Actors/ActorRoster.hpp"
#include "Actors/ActorSpawning.hpp"
#include "Actors/BattleActorState.hpp"
#include "Battle/Ai/ActorSettings.hpp"
#include "Content/ActionCatalog.hpp"
#include "Content/ActorArchetype.hpp"
#include "Content/ArmorTemplateCatalog.hpp"
#include "Content/BodyPlanCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EnemyCatalog.hpp"
#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplate.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/GameplayDomains.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/LoadoutCatalog.hpp"
#include "Content/MaterialCatalog.hpp"
#include "Content/NativeText.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/WeaponComponentCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Content/ZoneTables.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Actors {
namespace {

namespace Ai = Battle::Ai;

static_assert(kActorNameBytes == Content::kZoneNameBytes);
static_assert(kActorNameBytes == Items::kNameBytes);
static_assert(kLimbTypes == Items::kPartTypeSlots);
static_assert(kLimbTypes == Content::kDamageTypes.size());
static_assert(kInitialLimbAffinities == Content::kPartAffinities.size());
static_assert(kInitialLimbAffinities == Items::kAffinityCount);
static_assert(Items::kClassCount == Content::kEnemyClasses.size());
static_assert(kDpSplashTargets == kActorLimbs);
static_assert(kEnemySpecialSlots <= kLimbActionFieldMask);
static_assert(Content::kBareHandsWeaponCategory == kUnarmedWeaponCategory);

// Limb actions in [141, 224) play a special animation; the rest never do.
constexpr std::uint16_t kFirstSpecialAnimationAction = 141;
constexpr std::uint16_t kFirstItemAction = 224;
constexpr std::uint32_t kWanderRestartMask = 31;
constexpr std::string_view kWeaponSourcePrefix = "OBJ/";
constexpr int kHexBase = 16;
// The equipment model number of WEP model `model`: the <NN> of the disc file
// OBJ/<NN>.WEP its output in `manifest` was converted from.
std::optional<std::uint32_t> WeaponModelNumber(
    const Content::ConversionManifest& manifest, std::string_view model) {
  const Content::ConversionOutput* output = manifest.Find(model);
  if (output == nullptr ||
      output->converter != Content::kWepModelConverterName) {
    return std::nullopt;
  }
  const std::string_view source = output->source;
  if (!source.starts_with(kWeaponSourcePrefix) ||
      !source.ends_with(Content::kWepExtension)) {
    return std::nullopt;
  }
  const auto digits = source.substr(kWeaponSourcePrefix.size(),
                                    source.size() - kWeaponSourcePrefix.size() -
                                        Content::kWepExtension.size());
  std::uint32_t number = 0;
  const auto parsed = std::from_chars(
      digits.data(), digits.data() + digits.size(), number, kHexBase);
  if (parsed.ec != std::errc() || parsed.ptr != digits.data() + digits.size() ||
      digits.size() != 2) {
    return std::nullopt;
  }
  return number;
}

// The legacy number a part's sub id counts from: its own kind's for blades,
// grips and gems, the shield range's for everything worn.
std::int64_t SubIdBase(Content::ItemKind kind) {
  const auto counted = kind == Content::ItemKind::kBlade ||
                               kind == Content::ItemKind::kGrip ||
                               kind == Content::ItemKind::kGem
                           ? kind
                           : Content::ItemKind::kShield;
  const auto range = std::ranges::find(Content::kItemKindRanges, counted,
                                       &Content::ItemKindRange::kind);
  return static_cast<std::int64_t>(range->first) - 1;
}

class TemplateBuilder {
 public:
  TemplateBuilder(const EnemyTemplateSources& sources,
                  const Content::EnemyDefinition& enemy)
      : sources_(sources), enemy_(enemy) {}

  std::expected<CharacterTemplate, std::string> Build() {
    static constexpr std::array kSteps{
        &TemplateBuilder::Identity,   &TemplateBuilder::Name,
        &TemplateBuilder::Stats,      &TemplateBuilder::Body,
        &TemplateBuilder::Weapon,     &TemplateBuilder::Shield,
        &TemplateBuilder::Accessory,  &TemplateBuilder::Armor,
        &TemplateBuilder::Drops,      &TemplateBuilder::Actions,
        &TemplateBuilder::AiSettings,
    };
    for (const auto step : kSteps) {
      (this->*step)();
      if (error_) {
        return std::unexpected(std::format("{}: {}", enemy_.id, *error_));
      }
    }
    Finalize();
    return result_;
  }

 private:
  const Content::EnemyCatalogDependencies& Dependencies() const {
    return sources_.enemies.Dependencies();
  }
  const Content::EquipmentTemplateCatalog& Equipment() const {
    return Dependencies().equipment;
  }

  void Refuse(std::string message) {
    if (!error_) error_ = scope_ + std::move(message);
  }

  template <std::integral To>
  To Within(std::string_view field, std::integral auto value, std::int64_t low,
            std::int64_t high) {
    if (std::cmp_less(value, low) || std::cmp_greater(value, high)) {
      Refuse(std::format("{} {} is outside the live {}..{}", field, value, low,
                         high));
      return static_cast<To>(low);
    }
    return static_cast<To>(value);
  }

  template <std::integral To>
  To Fit(std::string_view field, std::integral auto value) {
    return Within<To>(field, value, std::numeric_limits<To>::min(),
                      std::numeric_limits<To>::max());
  }

  template <std::size_t kFrom, std::size_t kTo>
  void Ratings(std::string_view field,
               const std::array<std::int32_t, kFrom>& from,
               std::array<std::int8_t, kTo>& to) {
    static_assert(kFrom <= kTo);
    for (std::size_t at = 0; at < kFrom; ++at) {
      to.at(at) = Fit<std::int8_t>(std::format("{} {}", field, at), from[at]);
    }
  }

  std::optional<std::size_t> PlanIndex(std::string_view part) {
    const auto found = std::ranges::find(plan_->parts, part,
                                         &Content::BodyPartDefinition::part);
    if (found == plan_->parts.end()) {
      Refuse(std::format("part '{}' is not in body plan {}", part, plan_->id));
      return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(plan_->parts.begin(), found));
  }

  std::uint8_t Material(std::string_view id) {
    const auto* material = Equipment().Components().Items().Material(id);
    const auto appearance = material == nullptr
                                ? std::nullopt
                                : Content::MaterialAppearance(*material);
    if (!appearance) {
      Refuse(std::format("material {} has no native appearance", id));
      return 0;
    }
    return *appearance;
  }

  std::optional<std::string> NameMarkup(const std::string& id) {
    const auto text = sources_.text.Find(id);
    if (!text) {
      Refuse(text.error());
      return std::nullopt;
    }
    auto markup = Content::FormatNativeText(*text, id);
    if (!markup) {
      Refuse(markup.error());
      return std::nullopt;
    }
    return *markup;
  }

  std::optional<Content::ZoneNameBytes> EncodedName(const std::string& id) {
    const auto markup = NameMarkup(id);
    if (!markup) return std::nullopt;
    auto bytes = Content::EncodeZoneName(*markup, id);
    if (!bytes) {
      Refuse(bytes.error());
      return std::nullopt;
    }
    return *bytes;
  }

  std::optional<std::string> EncodedEnemyName(const std::string& id) {
    const auto markup = NameMarkup(id);
    if (!markup) return std::nullopt;
    auto bytes = Content::EncodeZoneNameText(*markup, id);
    if (!bytes) {
      Refuse(bytes.error());
      return std::nullopt;
    }
    std::string name;
    name.reserve(bytes->size());
    for (const std::byte byte : *bytes) {
      name.push_back(std::bit_cast<char>(byte));
    }
    return name;
  }

  void Identify(const Content::ItemCatalog& items, Content::ItemRef ref,
                Items::EquipmentPart& part) {
    const auto* item = items.Get(ref);
    if (item == nullptr) {
      Refuse("equipment names an item its catalog did not issue");
      return;
    }
    if (!item->legacy_id) {
      Refuse("equipment definition has no supported presentation mapping");
      return;
    }
    part.id = Fit<std::uint16_t>("item number", *item->legacy_id);
    part.sub_id = Fit<std::int8_t>(
        "item sub id",
        static_cast<std::int64_t>(*item->legacy_id) - SubIdBase(item->kind));
  }

  void Attributes(const Content::EquipmentAttributes& from,
                  Items::EquipmentPart& to) {
    to.strength = from.strength;
    to.intelligence = from.intelligence;
    to.agility = from.agility;
  }

  void Durability(const Content::EquipmentDurability& from,
                  Items::EquipmentPart& to) {
    to.current_dp = Fit<std::uint16_t>("dp", from.dp);
    to.max_dp = Fit<std::uint16_t>("max dp", from.max_dp);
    to.current_pp = Fit<std::uint16_t>("pp", from.pp);
    to.max_pp = Fit<std::uint16_t>("max pp", from.max_pp);
  }

  std::int8_t ModelNumber(std::string_view model) {
    const auto number = WeaponModelNumber(sources_.models, model);
    if (!number) {
      Refuse(std::format("model {} is not an equipment WEP model", model));
      return 0;
    }
    return std::bit_cast<std::int8_t>(Fit<std::uint8_t>("model", *number));
  }

  std::optional<Content::EquipmentTemplateRef> FindTemplate(
      Content::LoadoutEquipmentKind kind, const std::string& id) {
    auto ref = Equipment().Find(kind, id);
    if (!ref) Refuse(std::format("equipment {} is not in its catalog", id));
    return ref;
  }

  // --- Steps ----------------------------------------------------------------

  void Identity() {
    const auto& dependencies = Dependencies();
    species_ = dependencies.species.Get(enemy_.species);
    loadout_ = dependencies.loadouts.Get(enemy_.loadout);
    loot_ = dependencies.loot.Get(enemy_.loot);
    if (species_ == nullptr || loadout_ == nullptr || loot_ == nullptr) {
      Refuse("a species, loadout or loot reference its catalog did not issue");
      return;
    }
    plan_ = dependencies.species.BodyPlans().Get(species_->body_plan);
    if (plan_ == nullptr) {
      Refuse("species " + species_->id + " names a body plan not issued");
      return;
    }
    if (!species_->legacy_kind) {
      Refuse("species " + species_->id +
             " has no legacy kind, which the live actor's sub type needs");
      return;
    }
    result_.sub_type =
        Fit<std::uint16_t>("legacy kind", *species_->legacy_kind);
    result_.enemy_class = static_cast<std::uint8_t>(species_->enemy_class);
    if (plan_->parts.empty() || enemy_.parts.size() != plan_->parts.size()) {
      Refuse(std::format("body plan {} has {} parts; enemy has {}", plan_->id,
                         plan_->parts.size(), enemy_.parts.size()));
      return;
    }
    result_.limbs.resize(plan_->parts.size());
    equipment_.armor.resize(plan_->parts.size());
    equipment_.drop_chances.armor.resize(plan_->parts.size());
    for (std::size_t at = 0; at < plan_->parts.size(); ++at) {
      if (enemy_.parts[at].part != plan_->parts[at].part) {
        Refuse("parts are not in body-plan order");
        return;
      }
    }
    if (!enemy_.actor.legacy_model_id) {
      Refuse("no legacy model id, which the live actor needs");
      return;
    }
    result_.model_id = *enemy_.actor.legacy_model_id;
    if (enemy_.actor.model_less != (result_.model_id == kBareModel)) {
      Refuse("model_less disagrees with the legacy model id");
    }
  }

  void Name() {
    if (!enemy_.name) return;
    if (const auto name = EncodedEnemyName(*enemy_.name)) result_.name = *name;
  }

  void Stats() {
    const auto& stats = enemy_.stats;
    result_.hp = Fit<std::int32_t>("hp", stats.hp);
    result_.mp = Fit<std::int32_t>("mp", stats.mp);
    result_.strength = Fit<std::int32_t>("strength", stats.strength);
    result_.intelligence =
        Fit<std::int32_t>("intelligence", stats.intelligence);
    result_.agility = Fit<std::int32_t>("agility", stats.agility);
    result_.reach = Within<std::uint8_t>("reach", stats.reach, 0, kReachMask);
    result_.recovery_delay_bonus =
        Within<std::uint8_t>("recovery delay bonus", stats.recovery_delay_bonus,
                             0, kRecoveryDelayBonusMask);
    const auto& movement = enemy_.movement;
    result_.material =
        Fit<std::uint8_t>("movement class", movement.movement_class);
    result_.walk_speed = Fit<std::uint32_t>("walk speed", movement.walk_speed);
    result_.gait_class = Fit<std::uint8_t>("gait class", movement.gait_class);
    result_.run_speed = Fit<std::uint32_t>("run speed", movement.run_speed);
    result_.status_immunities =
        std::bit_cast<std::int32_t>(enemy_.status_immunities);
  }

  void Limb(const Content::EnemyPartDefinition& part, LimbTemplate& limb) {
    limb.hp = Fit<std::int32_t>("hp", part.hp);
    limb.agility_defense_bonus = std::bit_cast<std::uint8_t>(
        Fit<std::int8_t>("agility defense bonus", part.agility_defense_bonus));
    limb.chain_evasion = Fit<std::uint8_t>("chain evasion", part.chain_evasion);
    Ratings("type", part.types, limb.types);
    Ratings("affinity", part.affinities, limb.affinities);
    limb.dp_splash.resize(plan_->parts.size());
    for (const auto& share : part.damage_shares) {
      if (const auto target = PlanIndex(share.target_part)) {
        limb.dp_splash.at(*target) =
            Fit<std::uint8_t>("damage share", share.percent);
      }
    }
  }

  void Body() {
    for (std::size_t at = 0; at < plan_->parts.size() && !error_; ++at) {
      scope_ = "part " + enemy_.parts[at].part + ": ";
      auto& limb = result_.limbs.at(at);
      Limb(enemy_.parts[at], limb);
      const auto& part = plan_->parts[at];
      limb.anchor_bone = part.bone;
      if (!part.name.empty()) {
        const auto encoded = Content::EncodeZoneNameText(part.name, part.id);
        if (!encoded) {
          Refuse(encoded.error());
          return;
        }
        for (const auto byte : *encoded) {
          limb.display_name.push_back(std::bit_cast<char>(byte));
        }
        limb.compact_name = "#";
        for (const auto symbol : part.name) {
          limb.compact_name.push_back(static_cast<char>(
              std::toupper(static_cast<unsigned char>(symbol))));
        }
      }
    }
    scope_.clear();
    if (enemy_.mobility.size() != result_.mobility_limbs.size()) {
      Refuse(std::format("{} mobility parts; the live actor has {}",
                         enemy_.mobility.size(),
                         result_.mobility_limbs.size()));
      return;
    }
    for (std::size_t at = 0; at < result_.mobility_limbs.size(); ++at) {
      const auto& mobility = enemy_.mobility[at];
      const auto index = PlanIndex(mobility.part);
      if (!index) return;
      // The live cripple check skips exactly the mobility slots naming limb 0.
      if (mobility.status_check != (*index != 0)) {
        Refuse("mobility part " + mobility.part +
               " has a status check the live actor cannot express");
        return;
      }
      result_.mobility_limbs.at(at) =
          Fit<std::uint32_t>("mobility part", *index);
    }
    if (const auto target = PlanIndex(enemy_.default_target_part)) {
      result_.default_target_limb =
          Fit<std::uint32_t>("default target part", *target);
    }
  }

  void Gems(const Content::TemplateGemSockets& sockets, std::uint32_t capacity,
            std::span<Items::EquipmentPart> parts) {
    const auto& components = Equipment().Components();
    for (std::size_t at = 0; at < sockets.size(); ++at) {
      if (!sockets[at]) continue;
      if (at >= capacity || at >= parts.size()) {
        Refuse(std::format("gem socket {} is beyond the live capacity", at));
        return;
      }
      const auto* gem = components.Gem(*sockets[at]);
      if (gem == nullptr) {
        Refuse("a gem its catalog did not issue");
        return;
      }
      auto& part = parts[at];
      Identify(components.Items(), gem->item, part);
      Attributes(gem->attributes, part);
      part.gem_effects = Fit<std::uint8_t>("gem effect", gem->effect);
      Ratings("class", gem->classes, part.classes);
      Ratings("affinity", gem->affinities, part.affinities);
    }
  }

  void Blade(const Content::BladeTemplateDefinition& blade,
             Items::WeaponSpawnLoadout& weapon) {
    auto& part = weapon.blade;
    Identify(Equipment().Components().Items(), blade.item, part);
    part.weapon_model_id = ModelNumber(blade.model);
    part.category = Fit<std::uint8_t>("category", blade.category);
    Attributes(blade.attributes, part);
    Durability(blade.durability, part);
    part.damage_type = Fit<std::uint8_t>("damage type", blade.damage_type);
    part.cost_type = Fit<std::uint8_t>("cost type", blade.cost_type);
    part.cost = Fit<std::uint8_t>("cost", blade.cost);
    part.recovery_delay =
        Fit<std::uint8_t>("recovery delay", blade.recovery_delay);
    part.range.range = Fit<std::uint8_t>("range x", blade.range.x);
    part.range.range_y = Fit<std::uint8_t>("range y", blade.range.y);
    part.range.range_z = Fit<std::uint8_t>("range z", blade.range.z);
    part.range.SetAttackShape(Within<std::uint8_t>(
        "range shape", blade.range.shape, 0, Items::kAttackShapeBitsMask));
    part.range.SetAttackShapeAngle(Within<std::uint8_t>(
        "range pitch", blade.range.pitch, 0, kAttackShapeAngleMask));
    Ratings("class", blade.classes, part.classes);
    Ratings("affinity", blade.affinities, part.affinities);
    part.material_id = blade.material;
    weapon.material = Material(blade.material);
  }

  std::uint32_t Grip(const Content::GripTemplateDefinition& grip,
                     Items::EquipmentPart& part) {
    Identify(Equipment().Components().Items(), grip.item, part);
    part.category = Fit<std::uint8_t>("category", grip.category);
    Attributes(grip.attributes, part);
    part.gem_slots = Within<std::uint8_t>("gem capacity", grip.gem_capacity, 0,
                                          Items::kWeaponGemCount);
    Ratings("type", grip.types, part.types);
    return part.gem_slots;
  }

  void Weapon() {
    scope_ = "weapon: ";
    auto& weapon = equipment_.weapon;
    std::optional<std::string> name = loadout_->unarmed_name;
    if (loadout_->weapon) {
      const auto ref = FindTemplate(Content::LoadoutEquipmentKind::kWeapon,
                                    *loadout_->weapon);
      const auto* definition = ref ? Equipment().Weapon(*ref) : nullptr;
      const auto* blade =
          definition != nullptr
              ? Equipment().Components().Blade(definition->blade)
              : nullptr;
      if (blade == nullptr) {
        Refuse("a weapon without a blade its catalog issued");
        return;
      }
      Blade(*blade, weapon);
      std::uint32_t capacity = 0;
      if (definition->grip) {
        const auto* grip = Equipment().Components().Grip(*definition->grip);
        if (grip == nullptr) {
          Refuse("a grip its catalog did not issue");
          return;
        }
        capacity = Grip(*grip, weapon.grip);
      }
      Gems(definition->gems, capacity, weapon.gems);
      name = definition->name;
      if (weapon.blade.weapon_model_id != 0) {
        weapon_category_ = weapon.blade.category;
      }
    }
    if (name) {
      if (const auto bytes = EncodedName(*name)) {
        weapon.name = std::bit_cast<Items::ItemName>(*bytes);
      }
    }
    scope_.clear();
  }

  // A shield, accessory or armour part; returns its material code.
  std::uint8_t Worn(const Content::ArmorTemplateDefinition& worn,
                    Items::EquipmentPart& part) {
    Identify(Equipment().ArmorTemplates().Items(), worn.item, part);
    part.category = Fit<std::uint8_t>("category", worn.category);
    Attributes(worn.attributes, part);
    Durability(worn.durability, part);
    part.gem_slots = Within<std::uint8_t>("gem capacity", worn.gem_capacity, 0,
                                          Items::kWeaponGemCount);
    Ratings("type", worn.types, part.types);
    Ratings("class", worn.classes, part.classes);
    Ratings("affinity", worn.affinities, part.affinities);
    part.material_id = worn.material;
    return Material(worn.material);
  }

  const Content::ArmorTemplateDefinition* FindWorn(
      Content::LoadoutEquipmentKind kind, const std::string& id) {
    const auto ref = FindTemplate(kind, id);
    const auto* worn = ref ? Equipment().Armor(*ref) : nullptr;
    if (ref && worn == nullptr) Refuse(id + " is not a worn template");
    return worn;
  }

  void Shield() {
    if (!loadout_->shield) return;
    scope_ = "shield: ";
    const auto ref =
        FindTemplate(Content::LoadoutEquipmentKind::kShield, *loadout_->shield);
    const auto* shield = ref ? Equipment().Shield(*ref) : nullptr;
    const auto* base = shield != nullptr
                           ? Equipment().ArmorTemplates().Get(shield->base)
                           : nullptr;
    if (base == nullptr) {
      Refuse("a shield without a base its catalog issued");
      return;
    }
    auto& loadout = equipment_.shield;
    loadout.material = Worn(*base, loadout.base);
    if (!base->model) {
      Refuse("a shield base without a model");
      return;
    }
    loadout.base.weapon_model_id = ModelNumber(*base->model);
    Gems(shield->gems, base->gem_capacity, loadout.gems);
    scope_.clear();
  }

  void Accessory() {
    if (!loadout_->accessory) return;
    scope_ = "accessory: ";
    if (const auto* accessory = FindWorn(
            Content::LoadoutEquipmentKind::kAccessory, *loadout_->accessory)) {
      auto& part = equipment_.accessory.equipment;
      // The accessory keeps its material in its own part.
      part.material = Worn(*accessory, part);
    }
    scope_.clear();
  }

  void Armor() {
    for (const auto& binding : loadout_->armor) {
      scope_ = "armor " + binding.part + ": ";
      const auto limb = PlanIndex(binding.part);
      const auto* armor =
          FindWorn(Content::LoadoutEquipmentKind::kArmor, binding.armor);
      if (!limb || armor == nullptr) return;
      auto& init = equipment_.armor.at(*limb);
      init.material = Worn(*armor, init.equipment);
      init.opaque32 = static_cast<std::uint8_t>(init.material != 0);
    }
    scope_.clear();
  }

  std::uint8_t* DropRate(Content::EnemyLootSource source, std::size_t limb) {
    switch (source) {
      case Content::EnemyLootSource::kWeapon:
        return &equipment_.weapon.drop_rate;
      case Content::EnemyLootSource::kShield:
        return &equipment_.shield.drop_rate;
      case Content::EnemyLootSource::kAccessory:
        return &equipment_.accessory.drop_rate;
      case Content::EnemyLootSource::kArmor:
        return &equipment_.armor.at(limb).drop_rate;
    }
    return nullptr;
  }

  void Drops() {
    std::optional<std::size_t> last;
    for (const auto& roll : loot_->rolls) {
      scope_ = "loot roll " + roll.id + ": ";
      const auto armor = roll.source == Content::EnemyLootSource::kArmor;
      std::size_t limb = 0;
      if (armor) {
        const auto index = PlanIndex(roll.limb);
        if (!index) return;
        limb = *index;
      } else if (!roll.limb.empty()) {
        Refuse("only an armour roll names a limb");
        return;
      }
      const auto rank =
          (static_cast<std::size_t>(roll.source) * plan_->parts.size()) + limb;
      if (last && rank <= *last) {
        Refuse("rolls are not in the live draw order");
        return;
      }
      last = rank;
      const Items::DropChance chance{.numerator = roll.chance.numerator,
                                     .denominator = roll.chance.denominator};
      switch (roll.source) {
        case Content::EnemyLootSource::kWeapon:
          equipment_.drop_chances.weapon = chance;
          break;
        case Content::EnemyLootSource::kShield:
          equipment_.drop_chances.shield = chance;
          break;
        case Content::EnemyLootSource::kAccessory:
          equipment_.drop_chances.accessory = chance;
          break;
        case Content::EnemyLootSource::kArmor:
          equipment_.drop_chances.armor.at(limb) = chance;
          break;
      }
      std::uint8_t* const legacy_rate = DropRate(roll.source, limb);
      if (legacy_rate == nullptr) {
        Refuse("unknown equipment source");
        return;
      }
      *legacy_rate =
          roll.chance.denominator == Content::kImportedDropDenominator
              ? static_cast<std::uint8_t>(roll.chance.numerator)
              : 0;
    }
    scope_.clear();
  }

  std::uint16_t ActionIndex(const std::optional<std::string>& id) {
    if (!id) return 0;
    const auto& actions = Dependencies().actions.actions;
    const auto found =
        std::ranges::find(actions, *id, &Content::ActionRule::id);
    if (found == actions.end() || found == actions.begin() ||
        std::ranges::count(actions, *id, &Content::ActionRule::id) != 1) {
      Refuse("action " + *id + " has no live action index");
      return 0;
    }
    return static_cast<std::uint16_t>(std::distance(actions.begin(), found));
  }

  const std::expected<EnemySpecialSlot, std::string>& Slot(std::size_t slot) {
    auto& cached = slots_.at(slot);
    if (!cached) {
      cached = sources_.special_slots(enemy_, weapon_category_,
                                      static_cast<std::uint8_t>(slot));
    }
    return *cached;
  }

  std::uint8_t SpecialSlot(const Content::EnemyActionBinding& binding,
                           std::uint16_t action) {
    const EnemySpecialSlot wanted{.animation = binding.animation,
                                  .refuse_animation = binding.refuse_animation};
    if (wanted == EnemySpecialSlot{}) return 0;
    if (action != 0 &&
        (action < kFirstSpecialAnimationAction || action >= kFirstItemAction)) {
      Refuse(std::format("action {} plays no special animation", action));
      return 0;
    }
    if (!sources_.special_slots) {
      Refuse("missing special-animation resolver");
      return 0;
    }
    const std::string* failure = nullptr;
    for (std::size_t slot = 0; slot < kEnemySpecialSlots; ++slot) {
      const auto& played = Slot(slot);
      if (played && *played == wanted) {
        return static_cast<std::uint8_t>(slot + 1);
      }
      if (!played && failure == nullptr) failure = &played.error();
    }
    Refuse(failure != nullptr ? *failure
                              : "no special-animation slot plays " +
                                    binding.animation.value_or("the refusal"));
    return 0;
  }

  void Actions() {
    for (std::size_t at = 0; at < result_.limbs.size(); ++at) {
      const auto& part = enemy_.parts[at];
      scope_ = "part " + part.part + ": ";
      auto& actions = result_.limbs.at(at).actions;
      actions.reserve(part.actions.size());
      for (std::size_t slot = 0; slot < part.actions.size(); ++slot) {
        const auto& binding = part.actions[slot];
        const std::uint16_t action_id = ActionIndex(binding.action);
        const std::uint8_t effect_model = SpecialSlot(binding, action_id);
        if (error_) return;
        actions.push_back({.action_id = action_id,
                           .effect_model = effect_model,
                           .index = slot});
      }
    }
    scope_.clear();
  }

  template <typename Table, typename Value>
  std::uint32_t TableIndex(std::string_view field, const Table& table,
                           Value value) {
    for (std::size_t at = 0; at < table.size(); ++at) {
      if (std::cmp_equal(table[at], value)) {
        return static_cast<std::uint32_t>(at);
      }
    }
    Refuse(std::format("{} {} is not in the live table", field, value));
    return 0;
  }

  std::uint32_t WanderPreset(const Content::EnemyAiParameters& ai) {
    const auto& presets = sources_.ai_tables.wander_presets;
    for (std::size_t at = 0; at < presets.size(); ++at) {
      const auto& preset = presets[at];
      if (preset.move_period == ai.wander_move_period &&
          preset.rest_period == ai.wander_rest_period &&
          (preset.rate & kWanderRestartMask) == ai.wander_restart_exponent) {
        return static_cast<std::uint32_t>(at);
      }
    }
    Refuse("the wander timing is not a live wander preset");
    return 0;
  }

  std::uint32_t Flags(const Content::EnemyAiParameters& ai) const {
    const auto flags = std::to_array<std::pair<bool, Ai::AiWordField>>({
        {ai.approaches_target_point, Ai::kSettingsBit7Field},
        {ai.walks_to_waypoints, Ai::kActionMovementField},
        {ai.chases_lost_target, Ai::kSettingsBit13Field},
        {ai.area_lock, Ai::kAreaLockField},
        {ai.ignores_line_of_sight, Ai::kSettingsBit15Field},
        {ai.decays_hostility, Ai::kSettingsBit23Field},
        {ai.shares_ally_hostility, Ai::kSettingsBit24Field},
        {ai.hostile_on_harm, Ai::kSettingsBit25Field},
        {ai.hostile_on_unprovoked_harm, Ai::kSettingsBit26Field},
        {ai.can_ally_with_ashley, Ai::kSettingsBit27Field},
    });
    std::uint32_t word = 0;
    for (const auto& [set, field] : flags) {
      if (set) word |= field.Place(1);
    }
    return word;
  }

  void AiSettings() {
    scope_ = "ai: ";
    const auto& ai = enemy_.ai;
    const auto& tables = sources_.ai_tables;
    std::uint32_t word = Flags(ai);
    word |= Ai::kFacingDelayScaleField.Place(TableIndex(
        "facing turn scale", tables.facing_delay_scales, ai.facing_turn_scale));
    word |= Ai::kWanderPresetField.Place(WanderPreset(ai));
    word |= Ai::kStepHeightField.Place(
        TableIndex("step height", tables.step_heights, ai.step_height));
    word |= Ai::kTileStepLimitField.Place(
        Within<std::uint32_t>("tile step limit", ai.tile_step_limit, 1,
                              Ai::kTileStepLimitField.mask + 1) -
        1);
    word |= Ai::kViewAngleField.Place(
        TableIndex("view angle", tables.view_angles, ai.view_angle));
    word |= Ai::kPerceptionRangeField.Place(
        TableIndex("perception range", tables.perception_ranges_squared,
                   ai.perception_range_squared));
    word |= Ai::kRelationCategoryField.Place(
        Within<std::uint32_t>("relation category", ai.relation_category, 0,
                              Ai::kRelationCategoryField.mask));
    word |= Ai::kSettingsBits28Field.Place(Within<std::uint32_t>(
        "flee rule", ai.flee_rule, 0, Ai::kSettingsBits28Field.mask));
    word |= Ai::kSettingsBits30Field.Place(
        TableIndex("avoided trap marks", tables.terrain_reject_masks,
                   ai.avoided_trap_marks));
    const auto orbiting = result_.sub_type >= Ai::kFirstOrbitingBossSubType &&
                          result_.sub_type < Ai::kFirstOrbitingBossSubType +
                                                 Ai::kOrbitingBossSubTypeCount;
    if (ai.orbiting_boss != orbiting) {
      Refuse("orbiting_boss disagrees with the species' legacy kind");
    }
    result_.ai_settings = std::bit_cast<std::int32_t>(word);
    scope_.clear();
  }

  void Finalize() {
    result_.blade_model =
        std::bit_cast<std::uint8_t>(equipment_.weapon.blade.weapon_model_id);
    result_.blade_category = equipment_.weapon.blade.category;
    result_.weapon_material = equipment_.weapon.material;
    result_.shield_model =
        std::bit_cast<std::uint8_t>(equipment_.shield.base.weapon_model_id);
    result_.shield_material = equipment_.shield.material;
    result_.archetype = enemy_.archetype;
    result_.equipment = equipment_;
  }

  const EnemyTemplateSources& sources_;
  const Content::EnemyDefinition& enemy_;
  CharacterTemplate result_;
  TemplateEquipment equipment_;
  std::optional<std::string> error_;
  std::string scope_;
  const Content::SpeciesDefinition* species_ = nullptr;
  const Content::BodyPlanDefinition* plan_ = nullptr;
  const Content::LoadoutDefinition* loadout_ = nullptr;
  const Content::EnemyLootDefinition* loot_ = nullptr;
  std::uint8_t weapon_category_ = kUnarmedWeaponCategory;
  std::array<std::optional<std::expected<EnemySpecialSlot, std::string>>,
             kEnemySpecialSlots>
      slots_;
};

}  // namespace

std::expected<CharacterTemplate, std::string> BuildEnemyTemplate(
    const EnemyTemplateSources& sources, Content::EnemyRef enemy) {
  const auto* definition = sources.enemies.Get(enemy);
  if (definition == nullptr) {
    return std::unexpected(
        std::string("an enemy reference the enemy catalog did not issue"));
  }
  return TemplateBuilder(sources, *definition).Build();
}

}  // namespace VS::Actors
