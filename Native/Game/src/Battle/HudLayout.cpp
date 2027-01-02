#include "Battle/HudLayout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Core/Log.hpp"
#include "Input/Actions.hpp"
#include "Platform/AtomicFile.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFont.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/UiLayout.hpp"
#include "nlohmann/json.hpp"

namespace VS::Battle {
namespace {
using Rect = Render::ScreenRect;
using Json = nlohmann::ordered_json;
constexpr int kHeight = 224;
constexpr int kBase = kHudBaseScale, kMin = 75, kMax = 200, kStep = 25;
constexpr int kVersion = 1, kWideVersion = 2;
constexpr std::array kGrids{0, 4, 8, 16};
struct Widget {
  std::string_view name;
  Rect box;
};
constexpr std::array<Widget, kHudItems> kWidgets{{
    {"Health", {8, 8, 68, 14}},
    {"Magic", {78, 8, 69, 14}},
    {"Risk", {9, 22, 68, 14}},
    {"Body", {8, 184, 42, 40}},
    {"Buffs", {146, 7, 48, 19}},
    {"Battle mode", {235, 6, 76, 14}},
    {"Minimap", {215, 155, 99, 66}},
    {"Timer", {128, 200, 64, 12}},
}};

int Scaled(int value, int scale) {
  return static_cast<int>(
      std::lround(static_cast<double>(value) * scale / kBase));
}

Rect Rectangle(int x, int y, int width, int height) {
  return {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
          static_cast<std::int16_t>(width), static_cast<std::int16_t>(height)};
}

void Constrain(HudPlacement& item, const Rect& box, int width) {
  item.x = std::clamp(item.x, 0, width - Scaled(box.width, item.scale));
  item.y = std::clamp(item.y, 0, kHeight - Scaled(box.height, item.scale));
}

HudPlacement Fit(HudPlacement item, const Rect& box, int from, int to) {
  // Retain edge distances for side widgets, and the center offset for
  // centered groups. Never overwrite the stored position on a narrow scene.
  const int center = item.x + Scaled(box.width, item.scale) / 2;
  if (center > from / 2 + box.width / 2) {
    item.x += to - from;
  } else if (center >= from / 2 - box.width / 2) {
    item.x += (to - from) / 2;
  }
  Constrain(item, box, to);
  return item;
}

void FitLayout(HudLayout& layout, int width) {
  if (layout.width == width) return;
  for (std::size_t i = 0; i < layout.items.size(); ++i) {
    auto& item = layout.items.at(i);
    item = Fit(item, kWidgets.at(i).box, layout.width, width);
  }
  layout.width = width;
}

bool ReadNumber(const Json& obj, std::string_view key, int& out) {
  const auto it = obj.find(key);
  if (it == obj.end() || !it->is_number_unsigned() ||
      it->get<std::uint64_t>() > std::numeric_limits<int>::max()) {
    return false;
  }
  out = it->get<int>();
  return true;
}

bool Decode(const Json& json, HudLayout& layout) {
  int version = 0;
  constexpr std::size_t kRootKeys = 5, kItemKeys = 3;
  if (!json.is_object() || !ReadNumber(json, "version", version)) return false;
  if (version == kWideVersion) {
    using enum Render::FieldAspect;
    constexpr std::array kWide{k16x10, kFill16x9, k16x9, k21x9};
    if (json.size() != kRootKeys + 1 ||
        !ReadNumber(json, "width", layout.width) ||
        !std::ranges::any_of(kWide, [&](auto aspect) {
          return layout.width == kHudWidth + 2 * static_cast<int>(aspect);
        })) {
      return false;
    }
  } else if (version != kVersion || json.size() != kRootKeys) {
    return false;
  }
  if (!ReadNumber(json, "grid", layout.grid) ||
      !std::ranges::contains(kGrids, layout.grid) || !json.contains("snap") ||
      !json.at("snap").is_boolean() || !json.contains("labels") ||
      !json.at("labels").is_boolean() || !json.contains("items")) {
    return false;
  }
  layout.snap = json.at("snap").get<bool>();
  if (layout.snap && !layout.grid) return false;
  layout.labels = json.at("labels").get<bool>();
  const auto& items = json.at("items");
  if (!items.is_object() || items.size() != kWidgets.size()) return false;
  for (std::size_t i = 0; i < kWidgets.size(); ++i) {
    const auto found = items.find(kWidgets.at(i).name);
    auto& item = layout.items.at(i);
    if (found == items.end() || !found->is_object() ||
        found->size() != kItemKeys || !ReadNumber(*found, "x", item.x) ||
        !ReadNumber(*found, "y", item.y) ||
        !ReadNumber(*found, "scale", item.scale) || item.scale < kMin ||
        item.scale > kMax || item.scale % kStep != 0) {
      return false;
    }
    auto bounded = item;
    Constrain(bounded, kWidgets.at(i).box, layout.width);
    if (bounded != item) return false;
  }
  return true;
}

int Snap(int value, int grid) {
  if (grid == 0) return value;
  return static_cast<int>(std::lround(static_cast<double>(value) / grid)) *
         grid;
}
}  // namespace

HudLayout::HudLayout() {
  for (std::size_t i = 0; i < items.size(); ++i) {
    const auto& box = kWidgets.at(i).box;
    items.at(i) = {box.x, box.y, kBase};
  }
}

HudEditor& LiveHudEditor() {
  static HudEditor editor;
  return editor;
}

void HudEditor::Load(std::filesystem::path file) {
  *this = HudEditor{};
  file_ = std::move(file);
  if (file_.empty()) return;
  std::error_code ec;
  if (!std::filesystem::exists(file_, ec) && !ec) return;
  constexpr std::uintmax_t kLimit = 16384;
  if (std::filesystem::file_size(file_, ec) > kLimit || ec) {
    error_ = "Cannot read HUD layout";
  } else {
    std::ifstream stream(file_, std::ios::binary);
    HudLayout layout;
    if (stream && Decode(Json::parse(stream, nullptr, false), layout) &&
        !stream.bad()) {
      saved_ = layout;
      return;
    }
    error_ = "Invalid HUD layout";
  }
  Core::LogWarn("hud", "{}; preserving hud-layout.json", error_);
}

std::expected<void, std::string> HudEditor::Enable(bool enabled) {
  if (enabled && !error_.empty()) return std::unexpected(error_);
  enabled_ = enabled;
  return {};
}

bool HudEditor::Begin() {
  if (!error_.empty()) return false;
  draft_ = saved_;
  FitLayout(draft_, kHudWidth + 2 * side_);
  selected_ = HudItem::kHealth;
  sample_ = HudSample::kOff;
  editing_ = true;
  reset_pending_ = false;
  Release();
  return true;
}

void HudEditor::BeginFrame(int side, HudView view) {
  drawn_.fill(false);
  view_ = view;
  if (side == side_) return;
  side_ = side;
  Release();
  if (editing_) FitLayout(draft_, kHudWidth + 2 * side_);
}

void HudEditor::Cancel() {
  editing_ = false;
  sample_ = HudSample::kOff;
  reset_pending_ = false;
  Release();
}

std::expected<void, std::string> HudEditor::Save() {
  if (!editing_) return std::unexpected("No HUD layout to save");
  if (!file_.empty()) {
    Json items = Json::object();
    for (std::size_t i = 0; i < kWidgets.size(); ++i) {
      const auto& item = draft_.items.at(i);
      items[kWidgets.at(i).name] = {
          {"x", item.x}, {"y", item.y}, {"scale", item.scale}};
    }
    Json root{{"version", kVersion},
              {"grid", draft_.grid},
              {"snap", draft_.snap},
              {"labels", draft_.labels},
              {"items", std::move(items)}};
    if (draft_.width != kHudWidth) {
      root["version"] = kWideVersion;
      root["width"] = draft_.width;
    }
    std::error_code ec;
    if (file_.has_parent_path()) {
      std::filesystem::create_directories(file_.parent_path(), ec);
    }
    if (ec) return std::unexpected(ec.message());
    auto result = Platform::WriteFileAtomically(file_, root.dump(2) + "\n");
    if (!result) return result;
  }
  saved_ = draft_;
  Cancel();
  return {};
}

HudPlacement HudEditor::Placement(HudItem item) const {
  const auto index = std::to_underlying(item);
  const auto& box = kWidgets.at(index).box;
  if (editing_) return draft_.items.at(index);
  const auto placement =
      Active() ? saved_.items.at(index) : HudPlacement{box.x, box.y, kBase};
  return Fit(placement, box, Active() ? saved_.width : kHudWidth,
             kHudWidth + 2 * side_);
}

Rect HudEditor::Bounds(HudItem item) const {
  const auto i = std::to_underlying(item);
  const auto& box = kWidgets.at(i).box;
  const auto p = Placement(item);
  return Rectangle(p.x, p.y, Scaled(box.width, p.scale),
                   Scaled(box.height, p.scale));
}

void HudEditor::Move(int x, int y) {
  const auto i = std::to_underlying(selected_);
  auto& p = draft_.items.at(i);
  const int grid = draft_.snap ? draft_.grid : 0;
  p.x = Snap(x, grid);
  p.y = Snap(y, grid);
  Constrain(p, kWidgets.at(i).box, draft_.width);
}

void HudEditor::Resize(bool grow) {
  if (!editing_) return;
  reset_pending_ = false;
  auto& p = draft_.items.at(std::to_underlying(selected_));
  p.scale = std::clamp(p.scale + (grow ? kStep : -kStep), kMin, kMax);
  Move(p.x, p.y);
}

void HudEditor::Grab(int x, int y) {
  Release();
  if (!editing_) return;
  reset_pending_ = false;
  for (std::size_t i = 0; i < kWidgets.size(); ++i) {
    const auto item = static_cast<HudItem>(i);
    const auto box = Bounds(item);
    if (x >= box.x && x < box.x + box.width && y >= box.y &&
        y < box.y + box.height) {
      selected_ = item;
      grab_ = Render::ScreenVertex{static_cast<std::int16_t>(x - box.x),
                                   static_cast<std::int16_t>(y - box.y)};
      break;
    }
  }
}

void HudEditor::Drag(int x, int y) {
  if (editing_ && grab_) {
    Move(std::clamp(x, 0, draft_.width) - grab_->x,
         std::clamp(y, 0, kHeight) - grab_->y);
  }
}
void HudEditor::Release() { grab_.reset(); }

void HudEditor::Process(std::uint32_t pressed, std::uint32_t repeat) {
  if (!editing_) return;
  if (pressed & Input::Start) {
    sample_ = HudSample::kOff;
    if (reset_pending_) {
      draft_ = HudLayout{};
      FitLayout(draft_, kHudWidth + 2 * side_);
    }
    reset_pending_ = !reset_pending_;
    Release();
    return;
  }
  if (pressed != 0) reset_pending_ = false;
  if (pressed & Input::L3) {
    sample_ = sample_ == HudSample::kOff     ? HudSample::kShort
              : sample_ == HudSample::kShort ? HudSample::kLong
                                             : HudSample::kOff;
  }
  if (pressed & Input::Triangle) draft_.labels = !draft_.labels;
  if (pressed & Input::Select) {
    if (!draft_.grid) draft_.grid = kHudDefaultGrid;
    draft_.snap = !draft_.snap;
  }
  if (pressed & Input::Square) {
    const auto next = std::ranges::find(kGrids, draft_.grid) + 1;
    draft_.grid = next == kGrids.end() ? kGrids.front() : *next;
    if (!draft_.grid) draft_.snap = false;
  }
  if (pressed & (Input::L1 | Input::R1)) {
    Release();
    auto i = std::to_underlying(selected_);
    if (pressed & Input::L1) {
      i = i == 0 ? kWidgets.size() - 1 : i - 1;
    } else {
      i = i + 1 == kWidgets.size() ? 0 : i + 1;
    }
    selected_ = static_cast<HudItem>(i);
  }
  if (pressed & (Input::L2 | Input::R2)) Resize((pressed & Input::R2) != 0);
  const auto held = [repeat](auto key) {
    return static_cast<int>((repeat & key) != 0);
  };
  const int dx = held(Input::Right) - held(Input::Left);
  const int dy = held(Input::Down) - held(Input::Up);
  if (dx != 0 || dy != 0) {
    const auto box = Bounds(selected_);
    const int amount = draft_.snap ? std::max(1, draft_.grid) : 1;
    Move(box.x + dx * amount, box.y + dy * amount);
  }
}

std::string HudEditor::Heading() const {
  const auto i = std::to_underlying(selected_);
  const auto& item = draft_.items.at(i);
  return std::format("{}   {}%   X:{} Y:{}", kWidgets.at(i).name, item.scale,
                     item.x, item.y);
}

bool HudEditor::Active() const {
  return editing_ || (enabled_ && view_ != HudView::kMenu);
}

bool HudEditor::ShowLabels() const { return !Active() || Layout().labels; }

void HudEditor::Transform(HudItem item, Render::DrawPolygon& draw) const {
  const auto i = std::to_underlying(item);
  const auto p = Placement(item);
  const auto& origin = kWidgets.at(i).box;
  const auto x = [&](int old) {
    return p.x - side_ + Scaled(old - origin.x, p.scale);
  };
  const auto y = [&](int old) { return p.y + Scaled(old - origin.y, p.scale); };
  const bool precise_map = item == HudItem::kMap && p.scale != kBase &&
                           Render::LiveTextureStability();
  for (std::size_t corner = 0; corner < draw.corner_count; ++corner) {
    auto& v = draw.corners.at(corner);
    const auto old_x = v.x;
    const auto old_y = v.y;
    v.x = static_cast<std::int16_t>(x(old_x));
    v.y = static_cast<std::int16_t>(y(old_y));
    if (precise_map) {
      auto& detail = draw.projection.at(corner);
      const float scale = static_cast<float>(p.scale) / kBase;
      detail.dx = (static_cast<float>(old_x - origin.x) + detail.dx) * scale -
                  static_cast<float>(v.x - p.x + side_);
      detail.dy = (static_cast<float>(old_y - origin.y) + detail.dy) * scale -
                  static_cast<float>(v.y - p.y);
    }
  }
  if (draw.clip) {
    const auto area = *draw.clip;
    draw.clip =
        Rectangle(x(area.x), y(area.y), x(area.x + area.width) - x(area.x),
                  y(area.y + area.height) - y(area.y));
  }
  draw.fitted_sprite = p.scale != kBase && draw.material.textured;
}

void HudEditor::Place(HudItem item, std::size_t first) {
  if ((!Active() && !side_) || first == Render::FieldDrawCount()) return;
  drawn_.at(std::to_underlying(item)) = true;
  if (!Render::ModifyFieldDraws(
          first, Render::FieldDrawCount(),
          [this, item](Render::DrawPolygon& draw) { Transform(item, draw); })) {
    throw std::logic_error("HUD layout outside a field draw");
  }
}

void HudEditor::DrawGuides() const {
  if (!editing_) return;
  constexpr std::array<std::string_view, kHudItems> kNames{
      "$HP", "$MP", "$RISK", "$BODY", "$BUFFS", "$BATTLE", "$MAP", "$TIME"};
  const auto* font = Render::LiveCompactFont();
  const auto* field = Render::LiveFieldText();
  std::vector<Render::DrawPolygon> lines;
  constexpr std::uint32_t kSelected = 0x50D8FF, kOutline = 0xBC8F62,
                          kGrid = 0x907050;
  const auto line = [&](Rect rect, std::uint32_t color) {
    rect.x = static_cast<std::int16_t>(rect.x - side_);
    auto draw = Render::SolidRectangle(rect, color);
    if (color != kSelected) {
      draw.material.semi_transparent = true;
      draw.material.solid_blend = Render::BlendMode::kAddQuarter;
    }
    lines.push_back(std::move(draw));
  };
  for (std::size_t i = 0; i < kWidgets.size(); ++i) {
    const auto item = static_cast<HudItem>(i);
    const auto [x, y, w, h] = Bounds(item);
    const auto color = item == selected_ ? kSelected : kOutline;
    if (!drawn_.at(i) && font && field) {
      constexpr int kTextHeight = 8;
      const auto point =
          Render::PackScreenWord(x - side_ + w / 2, y + (h - kTextHeight) / 2);
      if (!Render::SubmitCompactText(field->Art(),
                                     Render::OverlayLayer::kFloatingLabel,
                                     *font, kNames.at(i), point, color)) {
        Core::LogWarn("hud", "Missing widget placeholder");
      }
    }
    line(Rectangle(x, y, w, 1), color);
    line(Rectangle(x, y + h - 1, w, 1), color);
    line(Rectangle(x, y, 1, h), color);
    line(Rectangle(x + w - 1, y, 1, h), color);
  }
  const int grid = draft_.grid;
  if (grid > 0) {
    for (int x = grid; x < draft_.width; x += grid) {
      line(Rectangle(x, 0, 1, kHeight), kGrid);
    }
    for (int y = grid; y < kHeight; y += grid) {
      line(Rectangle(0, y, draft_.width, 1), kGrid);
    }
  }
  if (!Render::SubmitFieldOverlay(Render::OverlayLayer::kFloatingLabel,
                                  lines)) {
    Core::LogWarn("hud", "Field refused HUD editor guides");
  }
}
}  // namespace VS::Battle
