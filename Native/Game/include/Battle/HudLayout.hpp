#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "Render/DisplayControl.hpp"

namespace VS::Render {
struct DrawPolygon;
}

namespace VS::Battle {
enum class HudItem : std::size_t {
  kHealth,
  kMagic,
  kRisk,
  kBody,
  kBuffs,
  kBattle,
  kMap,
  kTimer,
  kCount
};

inline constexpr int kHudBaseScale = 100;
inline constexpr int kHudWidth = 320;
inline constexpr int kHudDefaultGrid = 8;
inline constexpr auto kHudItems = static_cast<std::size_t>(HudItem::kCount);

struct HudPlacement {
  int x = 0;
  int y = 0;
  int scale = kHudBaseScale;
  bool operator==(const HudPlacement&) const = default;
};

struct HudLayout {
  HudLayout();
  std::array<HudPlacement, kHudItems> items{};
  int width = kHudWidth;
  int grid = kHudDefaultGrid;
  bool snap = false;
  bool labels = true;
  bool operator==(const HudLayout&) const = default;
};

enum class HudView { kField, kMenu, kOptions };
enum class HudSample { kOff, kShort, kLong };

class HudEditor {
 public:
  void Load(std::filesystem::path file);
  [[nodiscard]] std::expected<void, std::string> Enable(bool enabled);
  [[nodiscard]] std::expected<void, std::string> Save();
  [[nodiscard]] bool Begin();
  void Cancel();
  void BeginFrame(int side = 0, HudView view = HudView::kField);
  [[nodiscard]] HudView View() const { return view_; }
  void Process(std::uint32_t pressed, std::uint32_t repeat);
  void Grab(int x, int y);
  void Drag(int x, int y);
  void Release();
  void Resize(bool grow);
  [[nodiscard]] bool Editing() const { return editing_; }
  [[nodiscard]] HudSample Sample() const { return sample_; }
  [[nodiscard]] bool ResetPending() const { return reset_pending_; }
  [[nodiscard]] const HudLayout& Layout() const {
    return editing_ ? draft_ : saved_;
  }
  [[nodiscard]] HudItem Selection() const { return selected_; }
  [[nodiscard]] Render::ScreenRect Bounds(HudItem item) const;
  [[nodiscard]] std::string Heading() const;
  void DrawGuides() const;
  void Transform(HudItem item, Render::DrawPolygon& draw) const;
  void Place(HudItem item, std::size_t first);
  [[nodiscard]] bool ShowLabels() const;

 private:
  bool Active() const;
  HudPlacement Placement(HudItem item) const;
  void Move(int x, int y);
  std::filesystem::path file_;
  std::string error_;
  HudLayout saved_, draft_;
  HudView view_ = HudView::kField;
  HudSample sample_ = HudSample::kOff;
  int side_ = 0;
  std::array<bool, kHudItems> drawn_{};
  bool enabled_ = false;
  bool editing_ = false;
  bool reset_pending_ = false;
  HudItem selected_ = HudItem::kHealth;
  std::optional<Render::ScreenVertex> grab_;
};

HudEditor& LiveHudEditor();
}  // namespace VS::Battle
