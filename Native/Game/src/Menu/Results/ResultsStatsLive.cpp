// Hand-maintained (tools/port/owned.csv).
// Binds the typed results stat award (ResultsStats.cpp) to
// VS::Battle::characterState->stats.
#include "Menu/Results/ResultsStatsLive.hpp"

#include <cstdint>
#include <optional>

#include "Battle/AbilityState.hpp"
#include "Battle/Actor.hpp"
#include "Battle/StatValues.hpp"
#include "Core/Diagnostics.hpp"
#include "Menu/Results/ResultsStats.hpp"

namespace VS::Menu::Results {
namespace {
VS::Battle::ActorStats* LiveStats(const char* entry) {
  if (VS::Battle::characterState == nullptr) {
    VS::Core::Warnf("menu.results", "%s refused: no character state", entry);
    return nullptr;
  }
  if (VS::Battle::characterState->stats == nullptr) {
    VS::Core::Warnf("menu.results", "%s refused: character has no stat record",
                    entry);
    return nullptr;
  }
  return VS::Battle::characterState->stats;
}

// The live stats are 32-bit (#593). Ashley keeps the original 999 caps, so
// her values always fit the halfword view the award was written against; a
// value that does not is reported and clamped.
template <typename Half>
Half HalfwordOf(std::int32_t value, const char* entry, const char* field) {
  bool exact = true;
  const Half half = VS::Battle::NarrowStat<Half>(value, exact);
  if (!exact) {
    VS::Core::Warnf("menu.results", "%s: Ashley's %s %d exceeds its halfword",
                    entry, field, value);
  }
  return half;
}

class LiveAshleyStatHost final : public AshleyStatHost {
 public:
  explicit LiveAshleyStatHost(const char* entry) : entry_(entry) {}
  std::optional<AshleyResultStats> ReadAshleyStats() override {
    const VS::Battle::ActorStats* stats = LiveStats(entry_);
    if (stats == nullptr) return std::nullopt;
    const auto vital = [this](std::int32_t value, const char* field) {
      return HalfwordOf<std::int16_t>(value, entry_, field);
    };
    const auto attribute = [this](std::int32_t value, const char* field) {
      return HalfwordOf<std::uint16_t>(value, entry_, field);
    };
    return AshleyResultStats{
        .current_hp = vital(stats->current_hp, "HP"),
        .max_hp = vital(stats->max_hp, "maximum HP"),
        .current_mp = vital(stats->current_mp, "MP"),
        .max_mp = vital(stats->max_mp, "maximum MP"),
        .strength = attribute(stats->strength, "strength"),
        .total_strength = attribute(stats->total_strength, "total strength"),
        .intelligence = attribute(stats->intelligence, "intelligence"),
        .total_intelligence =
            attribute(stats->total_intelligence, "total intelligence"),
        .agility = attribute(stats->agility, "agility"),
        .total_agility = attribute(stats->total_agility, "total agility"),
    };
  }
  void WriteAshleyStats(const AshleyResultStats& view) override {
    VS::Battle::ActorStats* stats = LiveStats(entry_);
    if (stats == nullptr) return;
    stats->current_hp = view.current_hp;
    stats->max_hp = view.max_hp;
    stats->current_mp = view.current_mp;
    stats->max_mp = view.max_mp;
    stats->strength = view.strength;
    stats->total_strength = view.total_strength;
    stats->intelligence = view.intelligence;
    stats->total_intelligence = view.total_intelligence;
    stats->agility = view.agility;
    stats->total_agility = view.total_agility;
  }

 private:
  const char* entry_;
};

}  // namespace

std::optional<AshleyResultStats> ReadLiveAshleyResultStats() {
  LiveAshleyStatHost host("ReadLiveAshleyResultStats");
  return host.ReadAshleyStats();
}

void WriteLiveAshleyResultStats(const AshleyResultStats& stats) {
  LiveAshleyStatHost host("WriteLiveAshleyResultStats");
  host.WriteAshleyStats(stats);
}

void ApplyLiveStrengthBonus(int amount) {
  LiveAshleyStatHost host("ApplyLiveStrengthBonus");
  ApplyStrengthBonus(host, amount);
}

void ApplyLiveIntelligenceBonus(int amount) {
  LiveAshleyStatHost host("ApplyLiveIntelligenceBonus");
  ApplyIntelligenceBonus(host, amount);
}

void ApplyLiveAgilityBonus(int amount) {
  LiveAshleyStatHost host("ApplyLiveAgilityBonus");
  ApplyAgilityBonus(host, amount);
}

void ApplyLiveHpBonus(int amount) {
  LiveAshleyStatHost host("ApplyLiveHpBonus");
  ApplyHpBonus(host, amount);
}

void ApplyLiveMpBonus(int amount) {
  LiveAshleyStatHost host("ApplyLiveMpBonus");
  ApplyMpBonus(host, amount);
}
}  // namespace VS::Menu::Results
