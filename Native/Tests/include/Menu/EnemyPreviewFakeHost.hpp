#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ActorArchetype.hpp"
#include "Content/ActorAssets.hpp"
#include "Content/SeqFile.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/WepModelFiles.hpp"
#include "Menu/Score/EncyclopediaPreview.hpp"

// The encyclopedia enemy preview host the preview tests drive
// (EncyclopediaPreviewTests.cpp) and the archetype cold read reads its
// requests from (ZudColdReadTests.cpp).
namespace VS::test_support {

constexpr auto EnemyPreviewAddress(std::uintptr_t value) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  return static_cast<Content::AssetAddress>(value);
}

inline constexpr auto kPreviewEquippedBuffer = EnemyPreviewAddress(0x40000);
inline constexpr auto kPreviewCompanionBuffer = EnemyPreviewAddress(0x50000);

// An enemy with a blade, a shield, both sequences and a companion.
[[nodiscard]] inline std::shared_ptr<Menu::Score::EnemyPreviewAssets>
NativePreviewAssets() {
  auto archetype = std::make_shared<Content::ActorArchetypeDefinition>();
  archetype->header = {.model_id = 13,
                       .blade = "blade.practice",
                       .weapon_category = 9,
                       .weapon_material = 4,
                       .shield = "shield.practice",
                       .shield_material = 5,
                       .movement_class = 6};
  archetype->body = std::make_shared<Content::ShpModelDocument>();
  auto weapon = std::make_shared<Content::WepModelDocument>();
  weapon->id = "model.weapon.practice";
  archetype->weapon = weapon;
  auto shield = std::make_shared<Content::WepModelDocument>();
  shield->id = "model.weapon.buckler";
  archetype->shield = shield;
  archetype->battle_animation = std::make_shared<Content::SeqFile>();
  archetype->common_animation = std::make_shared<Content::SeqFile>();
  auto assets = std::make_shared<Menu::Score::EnemyPreviewAssets>();
  assets->archetype = archetype;
  assets->companion = std::make_shared<Content::ShpModelDocument>();
  assets->body_texture = std::make_shared<Content::ShpModelDocument>();
  assets->companion_texture = std::make_shared<Content::ShpModelDocument>();
  return assets;
}

// Records each request, call and refusal; issues tickets from 1, in
// submission order.
struct EnemyPreviewFakeHost final : Menu::Score::EnemyPreviewHost {
  using AssetAddress = Content::AssetAddress;
  using ActorAssetOutcome = Content::ActorAssetOutcome;
  using ActorAssetTicket = Content::ActorAssetTicket;

  std::uint8_t step = 0;
  Menu::Score::EnemyPreviewFile file{.archetype = "archetype.preview-test",
                                     .palette_flag = 3,
                                     .native_assets = NativePreviewAssets()};
  std::optional<std::string> file_error;
  bool model_heap_full = false;
  // Submissions past this count are refused.
  std::size_t asset_capacity = 16;
  bool cancel_refused = false;
  std::vector<Menu::Score::EnemyPreviewPart> bound_parts;
  std::vector<Content::ActorAssetRequest> queued;
  std::map<ActorAssetTicket, ActorAssetOutcome> outcomes;
  std::uint32_t next_ticket = 1;
  std::vector<std::string> calls;
  std::vector<std::string> refusals;

  [[nodiscard]] std::uint8_t LoadStep() const override { return step; }
  void SetLoadStep(std::uint8_t value) override { step = value; }
  [[nodiscard]] std::expected<Menu::Score::EnemyPreviewFile, std::string> File(
      int preview_code) const override {
    CHECK(preview_code >= 0);
    if (file_error) return std::unexpected(*file_error);
    return file;
  }
  [[nodiscard]] AssetAddress AllocateModelBuffer(
      Menu::Score::EnemyPreviewLayout layout) override {
    const bool companion =
        layout == Menu::Score::EnemyPreviewLayout::kCompanion;
    calls.push_back(companion ? "AllocateCompanionBuffer"
                              : "AllocateEquippedBuffer");
    if (model_heap_full) return AssetAddress::kNone;
    return companion ? kPreviewCompanionBuffer : kPreviewEquippedBuffer;
  }
  void FreeModelBuffer(AssetAddress /*buffer*/) override {
    calls.emplace_back("FreeModelBuffer");
  }
  [[nodiscard]] AssetAddress ModelPart(
      AssetAddress buffer, Menu::Score::EnemyPreviewPart part) const override {
    return Content::AdvanceAddress(buffer,
                                   0x100 * static_cast<std::ptrdiff_t>(part));
  }
  [[nodiscard]] std::optional<ActorAssetTicket> SubmitAsset(
      const Content::ActorAssetRequest& request) override {
    if (queued.size() >= asset_capacity) return std::nullopt;
    queued.push_back(request);
    const auto ticket = static_cast<ActorAssetTicket>(next_ticket++);
    outcomes[ticket] = ActorAssetOutcome::kPending;
    return ticket;
  }
  void UpdateAssetQueue() override { calls.emplace_back("UpdateAssetQueue"); }
  [[nodiscard]] ActorAssetOutcome AssetOutcome(
      ActorAssetTicket ticket) override {
    const auto found = outcomes.find(ticket);
    return found == outcomes.end() ? ActorAssetOutcome::kUnknown
                                   : found->second;
  }
  void ForgetAsset(ActorAssetTicket ticket) override {
    calls.push_back("Forget:" +
                    std::to_string(static_cast<std::uint32_t>(ticket)));
    outcomes.erase(ticket);
  }
  [[nodiscard]] bool CancelAssets() override {
    calls.emplace_back("CancelAssets");
    if (cancel_refused) return false;
    for (auto& [ticket, outcome] : outcomes) {
      if (outcome == ActorAssetOutcome::kPending) {
        outcome = ActorAssetOutcome::kCancelled;
      }
    }
    return true;
  }
  [[nodiscard]] bool ReleasePart(AssetAddress /*buffer*/,
                                 Menu::Score::EnemyPreviewPart part) override {
    calls.push_back("ReleasePart:" + std::to_string(static_cast<int>(part)));
    return std::ranges::find(bound_parts, part) == bound_parts.end();
  }
  void ResetPreviewPose() override { calls.emplace_back("ResetPreviewPose"); }
  void SetWeaponDrawn(int slot, bool drawn) override {
    calls.push_back("WeaponDrawn:" + std::to_string(slot) + ":" +
                    std::to_string(static_cast<int>(drawn)));
  }
  void SetAnimation(int slot, std::uint8_t animation) override {
    calls.push_back("Animation:" + std::to_string(slot) + ":" +
                    std::to_string(animation));
  }
  void PlayAnimation(int slot, int animation, int blend_frames) override {
    calls.push_back("Play:" + std::to_string(slot) + ":" +
                    std::to_string(animation) + ":" +
                    std::to_string(blend_frames));
  }
  void InitializeAnimationPose(int slot) override {
    calls.push_back("InitializePose:" + std::to_string(slot));
  }
  void SetDisplayFlags(int slot, int flags) override {
    calls.push_back("Display:" + std::to_string(slot) + ":" +
                    std::to_string(flags));
  }
  void ClearCompanion(int slot) override {
    calls.push_back("ClearCompanion:" + std::to_string(slot));
  }
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }

  [[nodiscard]] bool Called(std::string_view call) const {
    return std::ranges::find(calls, call) != calls.end();
  }

  void LoadAll() {
    for (auto& [ticket, outcome] : outcomes) {
      outcome = ActorAssetOutcome::kLoaded;
    }
  }
};

}  // namespace VS::test_support
