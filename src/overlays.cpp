#include "overlays.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>
#include <utility>

#include <imgui.h>

#include <rex/ui/ui_system.h>

#include "menu_ui.h"
#include "picture.h"
#include "pictures.h"

namespace gw2 {
namespace {
using Clock = std::chrono::steady_clock;

// A text on a small dark field in a corner. Sizes are those of a 1280x720 picture.
void DrawLabel(const ImGuiIO& io, ImFont* font, float size, const char* text, bool right, bool bottom) {
  const float unit = std::min(io.DisplaySize.x / 1280.0f, io.DisplaySize.y / 720.0f), edge = 24.0f * unit;
  size *= unit;
  const ImVec2 letters = font->CalcTextSizeA(size, 1e9f, 0.0f, text), pad(size * 0.75f, size * 0.5f);
  const ImVec2 field(letters.x + 2 * pad.x, letters.y + 2 * pad.y);
  const ImVec2 at(right ? io.DisplaySize.x - edge - field.x : edge, bottom ? io.DisplaySize.y - edge - field.y : edge);
  const ImVec2 end(at.x + field.x, at.y + field.y);
  ImDrawList& draw = *ImGui::GetForegroundDrawList();
  draw.AddRectFilled(at, end, menu::color::kCard, 9.0f * unit);
  draw.AddRect(at, end, menu::color::kLine, 9.0f * unit);
  draw.AddText(font, size, {at.x + pad.x, at.y + pad.y}, menu::color::kText, text);
}

class ScoreNotice final : public rex::ui::DialogBase {
 public:
  ScoreNotice(ImFont* font, const char* text) : font_(font), text_(text) {}
  bool Draw(ImGuiIO& io) override {
    const double now = ImGui::GetTime();
    if (since_ < 0) since_ = now;  // from the first picture on that shows it
    if (now - since_ > 8.0) return false;
    // The game writes at the top and in the middle, achievements come at the bottom right.
    DrawLabel(io, font_, 20.0f, text_, false, true);
    return true;
  }

 private:
  ImFont* font_;
  const char* text_;
  double since_ = -1.0;
};

struct Unlock {
  std::string name, text;
  std::filesystem::path picture;
};
std::deque<Unlock> g_unlocked;  // the first one is on the screen

// A card at the bottom right that slides in: the picture of the achievement, its name and what it was for.
class Unlocked final : public rex::ui::DialogBase {
 public:
  explicit Unlocked(ImFont* font) : font_(font) {}
  bool Draw(ImGuiIO& io) override {
    constexpr double kShown = 6.0, kSlide = 0.25;
    constexpr float kEdge = 24, kPicture = 60, kPad = 12, kGap = 14, kMostText = 300;
    const double now = ImGui::GetTime();
    if (since_ < 0) since_ = now;
    if (now - since_ > kShown) {
      g_unlocked.pop_front(), since_ = now;
      if (g_unlocked.empty()) return false;
    }
    const double age = now - since_;
    const float in = float(std::clamp(std::min(age, kShown - age) / kSlide, 0.0, 1.0)), eased = 1 - (1 - in) * (1 - in);
    const float unit = std::min(io.DisplaySize.x / 1280.0f, io.DisplaySize.y / 720.0f);
    const Unlock& unlock = g_unlocked.front();
    constexpr const char* kTitle = "Achievement unlocked";
    const float small = 14 * unit, large = 22 * unit, wrap = kMostText * unit;
    const auto size = [&](float letters, const char* text) { return font_->CalcTextSizeA(letters, 1e9f, wrap, text); };
    const ImVec2 title = size(small, kTitle), name = size(large, unlock.name.c_str()), text = size(small, unlock.text.c_str());
    const float words = title.y + name.y + (unlock.text.empty() ? 0 : text.y + 2 * unit);
    const float width = std::max({title.x, name.x, text.x}) + (kPad + kPicture + kGap + 18) * unit;
    const float height = std::max(kPicture * unit, words) + 2 * kPad * unit;
    const ImVec2 at(std::round(io.DisplaySize.x - (width + kEdge * unit) * eased), std::round(io.DisplaySize.y - kEdge * unit - height));
    const ImVec2 end(at.x + width, at.y + height);
    ImDrawList& draw = *ImGui::GetForegroundDrawList();
    draw.AddRectFilled(at, end, menu::color::kCard, 12 * unit);
    draw.AddRect(at, end, menu::color::kLine, 12 * unit);
    const ImVec2 image(at.x + kPad * unit, at.y + (height - kPicture * unit) / 2), image_end(image.x + kPicture * unit, image.y + kPicture * unit);
    if (ImTextureData* const picture = Picture(unlock.picture)) {
      draw.AddImageRounded(picture->GetTexRef(), image, image_end, {0, 0}, {1, 1}, IM_COL32_WHITE, 8 * unit);
    } else {
      draw.AddRectFilled(image, image_end, menu::color::kBar, 8 * unit);
      menu::DrawIcon(draw, menu::Icon::kAchievements, {image.x + 16 * unit, image.y + 16 * unit}, 28 * unit, menu::color::kAccent);
    }
    const float x = image_end.x + kGap * unit;
    float y = at.y + (height - words) / 2;
    draw.AddText(font_, small, {x, y}, menu::color::kAccent, kTitle);
    draw.AddText(font_, large, {x, y += title.y}, menu::color::kText, unlock.name.c_str());
    draw.AddText(font_, small, {x, y + name.y + 2 * unit}, menu::color::kDim, unlock.text.c_str(), nullptr, wrap);
    return true;
  }

 private:
  ImFont* font_;
  double since_ = -1.0;
};

std::atomic<uint32_t> g_pictures{0};
std::atomic<bool> g_show_rate{false};

class FrameRate final : public rex::ui::DialogBase {
 public:
  explicit FrameRate(ImFont* font) : font_(font) {}
  bool Draw(ImGuiIO& io) override {
    if (!g_show_rate) return false;
    const auto now = Clock::now();
    const double seconds = std::chrono::duration<double>(now - since_).count();
    if (seconds >= 0.5) {
      const uint32_t count = g_pictures, drawn = count - counted_;
      if (drawn) std::snprintf(text_, sizeof text_, "%.0f FPS", drawn / seconds), std::snprintf(time_, sizeof time_, "%.1f ms", 1000.0 * seconds / drawn);
      counted_ = count, since_ = now;
    }
    if (text_[0]) DrawRate(io);
    return true;
  }

 private:
  // One small line close to the corner, with whether the picture is shown in HDR.
  void DrawRate(const ImGuiIO& io) const {
    const float unit = std::min(io.DisplaySize.x / 1280.0f, io.DisplaySize.y / 720.0f), size = 12 * unit, pad = 7 * unit, gap = 8 * unit;
    const auto width = [&](const char* text) { return font_->CalcTextSizeA(size, 1e9f, 0.0f, text).x; };
    const bool hdr = picture::HdrState() == 2;
    const std::pair<const char*, ImU32> parts[] = {{text_, menu::color::kText}, {time_, menu::color::kDim}, {hdr ? "HDR" : "SDR", hdr ? menu::color::kAccent : menu::color::kDim}};
    float all = 2 * pad + 2 * gap;
    for (const auto& [text, shade] : parts) all += width(text);
    ImVec2 at(io.DisplaySize.x - 6 * unit - all, 4 * unit);
    ImDrawList& draw = *ImGui::GetForegroundDrawList();
    draw.AddRectFilled(at, {at.x + all, at.y + size + 4 * unit}, IM_COL32(8, 9, 12, 140), 5 * unit);
    at.x += pad, at.y += 2 * unit;
    for (const auto& [text, shade] : parts) draw.AddText(font_, size, at, shade, text), at.x += width(text) + gap;
  }

  ImFont* font_;
  Clock::time_point since_ = Clock::now();
  uint32_t counted_ = g_pictures;
  char text_[20] = {}, time_[20] = {};
};
}  // namespace

void ShowScoreNotice(rex::ui::IUISystem& ui, ImFont* font, online::ReplayRefusal reason) {
  ui.AddDialog(std::make_unique<ScoreNotice>(font, reason == online::ReplayRefusal::kOutdated
                                                       ? "Score not accepted: please update the game"
                                                       : "Score not accepted by the server"));
}

void ShowAchievement(rex::ui::IUISystem& ui, ImFont* font, std::string name, std::string text, std::filesystem::path picture) {
  g_unlocked.push_back({std::move(name), std::move(text), std::move(picture)});
  if (g_unlocked.size() == 1) ui.AddDialog(std::make_unique<Unlocked>(font));
}

void ShowFrameRate(rex::ui::IUISystem& ui, ImFont* font, bool on) {
  if (g_show_rate.exchange(on) != on && on) ui.AddDialog(std::make_unique<FrameRate>(font));
}

void CountPicture() { ++g_pictures; }

}  // namespace gw2
