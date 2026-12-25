#include "menu_ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <numbers>

#include <imgui_internal.h>

namespace gw2::menu {
namespace {
// CSS and design programs give the size of the letters, ImGui wants the height of a line.
constexpr float kLine = 1.33f;
constexpr float kRaise = 0.07f;  // the letters stand low in their line
constexpr float kRowHeight = 52.0f, kRowGap = 14.0f, kIconBox = 24.0f, kStroke = 1.7f;

// The icons as SVG paths in a box of 24x24.
constexpr const char* kIcons[] = {
    "M4 11l8-7 8 7v9h-5.5v-6h-5v6H4z",
    "M8.400 8a3.6 3.6 0 1 0 7.2 0a3.6 3.6 0 1 0-7.2 0M5 20c.6-4 3.4-6 7-6s6.4 2 7 6",
    "M5 20v-7M12 20V5M19 20v-11",
    "M4.5 4.5h15a1.5 1.5 0 0 1 1.5 1.5v12a1.5 1.5 0 0 1-1.5 1.5h-15a1.5 1.5 0 0 1-1.5-1.5v-12a1.5 1.5 0 0 1 1.5-1.5"
    "M6.5 10a2 2 0 1 0 4 0a2 2 0 1 0-4 0M5.5 16c.4-2 1.500-2.800 3-2.800s2.600.8 3 2.800M14.5 9.500h4M14.5 13.500h4",
    "M8 4h8v6a4 4 0 0 1-8 0zM8 6H4.5c0 3 1.5 5 4 5M16 6h3.5c0 3-1.5 5-4 5M12 14v4M8.5 20h7",
    "M4.5 5h15a1.5 1.5 0 0 1 1.5 1.5v9a1.5 1.5 0 0 1-1.5 1.5h-15a1.5 1.5 0 0 1-1.5-1.5v-9a1.5 1.5 0 0 1 1.5-1.5M9 20.5h6",
    "M4 9.500v5h3.5L12 18.5v-13L7.5 9.500zM15.5 9a4 4 0 0 1 0 6M18 6.500a8 8 0 0 1 0 11",
    "M7 7h10c3 0 4 4 4 8s-3 3.5-5 0H8c-2 3.500-5 4-5 0s1-8 4-8zM8 9.500v3M6.500 11h3M15.500 10h.01M17.500 12h.01",
    "M9 12a3 3 0 1 0 6 0a3 3 0 1 0-6 0M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.2 2.2M16.2 16.2l2.2 2.2M18.4 5.6"
    "l-2.2 2.2M7.8 16.2l-2.2 2.2",
    "M6 6l12 12M18 6L6 18",
};

// Draws the commands M L H V C S A Z of an SVG path, absolute and relative. An arc has one radius.
class IconPath {
 public:
  IconPath(ImDrawList& list, ImVec2 at, float scale, ImU32 color) : list_(list), at_(at), scale_(scale), color_(color) {}

  void Draw(const char* text) {
    char command = 0;
    for (const char* p = text; *p;) {
      if (std::isalpha(static_cast<unsigned char>(*p))) command = *p++;
      const bool relative = command >= 'a';
      const ImVec2 from = relative ? pen_ : ImVec2();
      const auto number = [&] {
        while (*p == ' ' || *p == ',') ++p;
        char* end = nullptr;
        const float value = std::strtof(p, &end);
        p = end == p ? p + (*p != 0) : end;
        return value;
      };
      const auto point = [&] { const float x = number(), y = number(); return ImVec2(from.x + x, from.y + y); };
      switch (command & ~0x20) {
        case 'M': Finish(false), start_ = pen_ = control_ = point(), Add(pen_), command = relative ? 'l' : 'L'; break;
        case 'L': Line(point()); break;
        case 'H': Line({from.x + number(), pen_.y}); break;
        case 'V': Line({pen_.x, from.y + number()}); break;
        case 'C': { const ImVec2 a = point(), b = point(); Curve(a, b, point()); break; }
        case 'S': {
          const ImVec2 a(2 * pen_.x - control_.x, 2 * pen_.y - control_.y), b = point();
          Curve(a, b, point());
          break;
        }
        case 'A': {
          const float radius = number();
          number(), number();
          const bool large = number() != 0, sweep = number() != 0;
          Arc(radius, large, sweep, point());
          break;
        }
        case 'Z': Finish(true), pen_ = start_; break;
        default: return;
      }
    }
    Finish(false);
  }

 private:
  void Add(ImVec2 p) { list_.PathLineTo({at_.x + p.x * scale_, at_.y + p.y * scale_}); }
  void Line(ImVec2 to) { Add(to), pen_ = control_ = to; }
  void Curve(ImVec2 a, ImVec2 b, ImVec2 to) {
    for (int i = 1; i <= 12; ++i) Add(ImBezierCubicCalc(pen_, a, b, to, float(i) / 12));
    pen_ = to, control_ = b;
  }
  void Arc(float radius, bool large, bool sweep, ImVec2 to) {
    const float dx = to.x - pen_.x, dy = to.y - pen_.y, half = std::hypot(dx, dy) / 2;
    if (half <= 0) return;
    radius = std::max(radius, half);
    const float away = std::sqrt(std::max(0.0f, radius * radius - half * half)) * (large == sweep ? -1.0f : 1.0f);
    const ImVec2 center((pen_.x + to.x) / 2 - dy / (2 * half) * away, (pen_.y + to.y) / 2 + dx / (2 * half) * away);
    const float begin = std::atan2(pen_.y - center.y, pen_.x - center.x);
    float turn = std::atan2(to.y - center.y, to.x - center.x) - begin;
    constexpr float kFull = 2 * std::numbers::pi_v<float>;
    if (sweep && turn <= 0) turn += kFull;
    if (!sweep && turn >= 0) turn -= kFull;
    for (int i = 1; i <= 16; ++i) {
      const float angle = begin + turn * float(i) / 16;
      Add({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
    }
    pen_ = control_ = to;
  }
  void Finish(bool closed) {
    if (list_._Path.Size > 1) {
      const float width = kStroke * scale_;
      const ImVec2 first = list_._Path.front(), last = list_._Path.back();
      list_.PathStroke(color_, closed ? ImDrawFlags_Closed : ImDrawFlags_None, width);
      if (!closed) {  // round ends
        list_.AddCircleFilled(first, width / 2, color_);
        list_.AddCircleFilled(last, width / 2, color_);
      }
    }
    list_.PathClear();
  }

  ImDrawList& list_;
  ImVec2 at_, pen_{}, start_{}, control_{};
  float scale_;
  ImU32 color_;
};

ImFont* AddFirst(ImFontAtlas& atlas, std::initializer_list<const char*> files) {
  for (const char* file : files) {
    std::error_code ec;
    if (std::filesystem::exists(file, ec)) {
      if (ImFont* font = atlas.AddFontFromFileTTF(file, 20.0f)) return font;
    }
  }
  return nullptr;
}

ImDrawList& Draws() { return *ImGui::GetWindowDrawList(); }
ImVec2 Plus(ImVec2 a, float x, float y) { return {a.x + x, a.y + y}; }
}  // namespace

void Ui::LoadFonts(ImFontAtlas& atlas) {
#ifdef _WIN32
  const char* windows = std::getenv("WINDIR");
  const std::string fonts = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
  regular_ = AddFirst(atlas, {(fonts + "segoeui.ttf").c_str(), (fonts + "arial.ttf").c_str()});
  bold_ = AddFirst(atlas, {(fonts + "seguisb.ttf").c_str(), (fonts + "arialbd.ttf").c_str()});
#else
  regular_ = AddFirst(atlas, {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                              "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"});
  bold_ = AddFirst(atlas, {"/usr/share/fonts/noto/NotoSans-SemiBold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"});
#endif
  if (!regular_) regular_ = atlas.AddFontDefault();
  if (!bold_) bold_ = regular_;
}

void Ui::Begin(ImVec2 display, ImVec2 from, ImVec2 size) {
  stepped_ = false;
  scale_ = std::max(0.2f, std::min(display.x / size.x, display.y / size.y));
  origin_ = {std::round((display.x - size.x * scale_) / 2 - from.x * scale_), std::round((display.y - size.y * scale_) / 2 - from.y * scale_)};
  ImGui::PushFont(regular_, 15.0f * kLine * scale_);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, S(6));
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, S(3));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(S(12), S(8)));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S(8));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  ImGui::PushStyleColor(ImGuiCol_Text, color::kText);
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, color::kDim);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, color::kField);
  ImGui::PushStyleColor(ImGuiCol_Border, color::kLine);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, color::kLine);
  ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));  // FocusFrame draws it
  ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, color::kLine);
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(display);
  ImGui::Begin("##vector-evolved-menu", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
}

void Ui::End() {
  ImGui::End();
  ImGui::PopStyleColor(9);
  ImGui::PopStyleVar(10);
  ImGui::PopFont();
}

ImVec2 Ui::Measure(float size, std::string_view text, bool bold, float wrap) const {
  return (bold ? bold_ : regular_)
      ->CalcTextSizeA(S(size) * kLine, FLT_MAX, wrap, text.data(), text.data() + text.size());
}

void Ui::Text(ImVec2 at, float size, ImU32 color, std::string_view text, bool bold, Align align) {
  if (align != Align::kLeft) at.x -= Measure(size, text, bold).x * (align == Align::kCenter ? 0.5f : 1.0f);
  Draws().AddText(bold ? bold_ : regular_, S(size) * kLine, {std::round(at.x), std::round(at.y - S(size) * kRaise)},
                  color, text.data(), text.data() + text.size());
}

void DrawIcon(ImDrawList& list, Icon icon, ImVec2 at, float size, ImU32 color) {
  IconPath(list, at, size / kIconBox, color).Draw(kIcons[size_t(icon)]);
}
void Ui::DrawIcon(Icon icon, ImVec2 at, float size, ImU32 color) { menu::DrawIcon(Draws(), icon, at, S(size), color); }

void Ui::FocusFrame(float round) const {
  if (!ImGui::IsItemFocused() || !ImGui::GetCurrentContext()->NavCursorVisible) return;
  const float gap = S(4);
  Draws().AddRect(Plus(ImGui::GetItemRectMin(), -gap, -gap), Plus(ImGui::GetItemRectMax(), gap, gap),
                  IM_COL32_WHITE, S(round) + gap, 0, S(2));
}

bool Ui::Press(const char* id, ImVec2 at, ImVec2 size, float round, bool* hovered) {
  ImGui::SetCursorScreenPos(at);
  const bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
  if (hovered) *hovered = ImGui::IsItemHovered();
  FocusFrame(round);
  return pressed;
}

bool Ui::Navigation(Icon icon, const char* label, ImVec2 at, float width, bool selected) {
  const ImVec2 size(S(width), S(41));
  bool hovered = false;
  const bool pressed = Press(label, at, size, 9, &hovered);
  const ImVec2 end = Plus(at, size.x, size.y);
  if (selected || hovered) Draws().AddRectFilled(at, end, selected ? color::kTile : color::kHover, S(9));
  if (selected) Draws().AddRectFilled(Plus(at, 0, S(9)), Plus(at, S(3), size.y - S(9)), color::kAccent, S(1.5f));
  DrawIcon(icon, Plus(at, S(12), S(10.5f)), 20, color::kText);
  Text(Plus(at, S(45), S(10.5f)), 15, color::kText, label);
  return pressed;
}

bool Ui::Button(const char* label, ImVec2 at, ImVec2 size, bool strong, float text_size, bool enabled) {
  const ImVec2 full(S(size.x), S(size.y));
  bool hovered = false;
  ImGui::BeginDisabled(!enabled);
  const bool pressed = Press(label, at, full, 9, &hovered);
  ImGui::EndDisabled();
  const ImVec2 end = Plus(at, full.x, full.y);
  const float seen = enabled ? 1.0f : 0.45f;
  const auto fade = [&](ImU32 c) { return ImGui::GetColorU32(c, seen); };
  Draws().AddRectFilled(at, end, fade(strong ? (hovered ? IM_COL32_WHITE : color::kLight) : hovered ? color::kTileHover : color::kTile), S(9));
  if (!strong) Draws().AddRect(at, end, fade(color::kLine), S(9));
  const char* shown_end = ImGui::FindRenderedTextEnd(label);
  Text(Plus(at, full.x / 2, (full.y - S(text_size) * kLine) / 2), text_size, fade(strong ? color::kOnLight : color::kText),
       {label, shown_end}, strong, Align::kCenter);
  return pressed;
}

bool Ui::CloseButton(ImVec2 at) {
  bool hovered = false;
  const bool pressed = Press("##close", at, {S(30), S(30)}, 7, &hovered);
  if (hovered) Draws().AddRectFilled(at, Plus(at, S(30), S(30)), color::kTile, S(7));
  DrawIcon(Icon::kClose, Plus(at, S(7), S(7)), 16, hovered ? color::kText : color::kDim);
  return pressed;
}

void Ui::BeginColumn(ImVec2 at, float width) { column_ = at, width_ = width, y_ = at.y; }

void Ui::Space(float height) {
  y_ += S(height);
  ImGui::SetCursorScreenPos({column_.x, y_});
  ImGui::Dummy({0, 0});  // lets the page know how long it is
}

void Ui::Divider(float around) {
  y_ += S(around);
  Draws().AddLine({column_.x, y_}, {column_.x + S(width_), y_}, color::kDivider);
  Space(around);
}

void Ui::Caption(const char* text) {
  Text({column_.x, y_}, 13, color::kDim, text);
  Space(13 * kLine + 10);
}

void Ui::Paragraph(std::string_view text, ImU32 color, float size) {
  const float wrap = S(width_);
  Draws().AddText(regular_, S(size) * kLine, {column_.x, y_}, color, text.data(), text.data() + text.size(), wrap);
  Space(Measure(size, text, false, wrap).y / scale_ + 10);
}

ImVec2 Ui::BeginRow(const char* label, const char* hint, ImVec2 control, ImU32 color) {
  const float wrap = S(width_ - control.x - kRowGap);
  const float title = S(15) * kLine, below = hint && *hint ? Measure(12.5f, hint, false, wrap).y : 0.0f;
  row_height_ = std::max({S(kRowHeight), title + below + S(12), S(control.y + 10)});
  row_top_ = {column_.x, y_};
  const float top = y_ + (row_height_ - title - below) / 2;
  const char* end = ImGui::FindRenderedTextEnd(label);
  Text({column_.x, top}, 15, color, {label, end});
  if (below > 0) {
    Draws().AddText(regular_, S(12.5f) * kLine, {column_.x, std::round(top + title)},
                    color == color::kText ? color::kDim : color, hint, nullptr, wrap);
  }
  return {std::round(column_.x + S(width_ - control.x)), std::round(y_ + (row_height_ - S(control.y)) / 2)};
}

void Ui::EndRow() { y_ = row_top_.y, Space(row_height_ / scale_); }

bool Ui::Switch(const char* label, const char* hint, bool& value, bool enabled) {
  const ImVec2 at = BeginRow(label, hint, {42, 22}, enabled ? color::kText : color::kDim);
  ImGui::BeginDisabled(!enabled);
  const bool pressed = Press(label, at, {S(42), S(22)}, 11);
  ImGui::EndDisabled();
  if (pressed) value = !value;
  const ImVec2 end = Plus(at, S(42), S(22));
  Draws().AddRectFilled(at, end, value ? color::kAccent : color::kField, S(11));
  if (!value) Draws().AddRect(at, end, IM_COL32(0x6a, 0x70, 0x7c, 255), S(11));
  Draws().AddCircleFilled(Plus(at, S(value ? 31 : 11), S(11)), S(7), ImGui::GetColorU32(value ? color::kOnAccent : color::kDim, enabled ? 1.0f : 0.45f));
  EndRow();
  return pressed;
}

// -1 or 1 when the focused control takes a step to the left or right, which then does not move the focus.
int Ui::Step() {
  if (!ImGui::IsItemFocused()) return 0;
  const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
  const bool right = ImGui::IsKeyPressed(ImGuiKey_RightArrow);
  if (left == right) return 0;
  ImGui::NavMoveRequestCancel();
  ImGui::SetNavCursorVisible(true);
  stepped_ = true;
  return left ? -1 : 1;
}

bool Ui::Slider(const char* label, int& value, int most) {
  constexpr float kTrack = 150, kNumber = 36;
  const ImVec2 at = BeginRow(label, nullptr, {kTrack + kRowGap + kNumber, 22});
  Press(label, at, {S(kTrack), S(22)}, 8);
  const int before = value;
  if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    value = int(std::round((ImGui::GetIO().MousePos.x - at.x) / S(kTrack) * float(most / 5))) * 5;
  }
  value = std::clamp(value + Step() * 5, 0, most);
  const float x = at.x + S(8) + S(kTrack - 16) * float(value) / float(most), y = at.y + S(11);
  Draws().AddRectFilled({at.x, y - S(2)}, {at.x + S(kTrack), y + S(2)}, IM_COL32(0x56, 0x5c, 0x68, 255), S(2));
  Draws().AddRectFilled({at.x, y - S(2)}, {x, y + S(2)}, color::kAccent, S(2));
  Draws().AddCircleFilled({x, y}, S(8), color::kLight);
  Text({at.x + S(kTrack + kRowGap + kNumber), y - S(10)}, 15, color::kDim, std::to_string(value), false, Align::kRight);
  EndRow();
  return value != before;
}

bool Ui::Picker(const char* label, const char* hint, const std::vector<std::string>& choices, int& value) {
  constexpr float kArrow = 26, kHeight = 34;
  float widest = 88;
  for (const std::string& choice : choices) widest = std::max(widest, Measure(15, choice).x / scale_);
  const float width = std::ceil(widest) + 2 * kArrow + 12;
  const ImVec2 at = BeginRow(label, hint, {width, kHeight});
  bool hovered = false;
  const bool pressed = Press(label, at, {S(width), S(kHeight)}, 8, &hovered);
  const int count = int(choices.size()), before = value;
  int step = Step();
  const bool on_left = ImGui::GetIO().MousePos.x < at.x + S(width / 2);
  if (pressed) step = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && on_left ? -1 : 1;
  if (count > 0 && step) value = value < 0 ? 0 : (value + step + count) % count;
  Draws().AddRectFilled(at, Plus(at, S(width), S(kHeight)), color::kField, S(8));
  Draws().AddRect(at, Plus(at, S(width), S(kHeight)), hovered ? color::kDim : color::kLine, S(8));
  for (const bool left : {true, false}) {
    const float x = at.x + S(left ? 15 : width - 15), y = at.y + S(kHeight / 2), side = S(left ? 2.0f : -2.0f);
    const ImVec2 points[] = {{x + side, y - S(4.5f)}, {x - side, y}, {x + side, y + S(4.5f)}};
    Draws().AddPolyline(points, 3, color::kDim, 0, S(1.5f));
  }
  if (value >= 0 && value < count) {
    Text(Plus(at, S(width / 2), S(kHeight / 2 - 10)), 15, color::kText, choices[size_t(value)], false, Align::kCenter);
  }
  EndRow();
  return value != before;
}

int Ui::ActionRow(const char* label, const char* hint, const std::vector<const char*>& buttons, bool enabled) {
  std::vector<float> widths;
  float total = 0;
  for (const char* button : buttons) {
    widths.push_back(std::ceil(Measure(15, {button, ImGui::FindRenderedTextEnd(button)}).x / scale_) + 30);
    total += widths.back() + (widths.size() > 1 ? kRowGap : 0);
  }
  ImVec2 at = BeginRow(label, hint, {total, 38});
  int pressed = -1;
  ImGui::PushID(label);
  for (size_t i = 0; i < buttons.size(); ++i) {
    if (Button(buttons[i], at, {widths[i], 38}, false, 15, enabled)) pressed = int(i);
    at.x += S(widths[i] + kRowGap);
  }
  ImGui::PopID();
  EndRow();
  return pressed;
}

bool Ui::ActionRow(const char* label, const char* hint, const char* button, bool enabled) {
  return ActionRow(label, hint, std::vector<const char*>{button}, enabled) == 0;
}

void Ui::ValueRow(const char* label, const char* hint, const char* value, bool faded) {
  const float width = std::ceil(Measure(15, value).x / scale_);
  const ImVec2 at = BeginRow(label, hint, {width, 20}, faded ? IM_COL32(0x99, 0x9c, 0xa1, 255) : color::kText);
  Text(at, 15, color::kDim, value);
  // Lets a controller walk down the list, so it scrolls.
  ImGui::SetCursorScreenPos(row_top_);
  ImGui::PushID(int(y_ - column_.y));
  ImGui::InvisibleButton(label, {S(width_), row_height_}, ImGuiButtonFlags_EnableNav);
  ImGui::PopID();
  if (ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible) {
    Draws().AddRect(Plus(row_top_, -S(4), 0), Plus(row_top_, S(width_ + 4), row_height_), color::kDim, S(8), 0, S(1.5f));
  }
  EndRow();
}

bool Ui::WideButton(const char* label, bool strong, bool enabled) {
  const bool pressed = Button(label, {column_.x, y_}, {width_, 40}, strong, 15, enabled);
  Space(50);
  return pressed;
}

bool Ui::Tabs(const char* id, const std::vector<std::string>& labels, int& selected) {
  std::vector<float> widths;
  float total = 4;
  for (const std::string& label : labels) widths.push_back(std::ceil(Measure(15, label).x / scale_) + 32), total += widths.back() + 4;
  ImVec2 at(column_.x, y_ + S(2));
  Draws().AddRectFilled(at, Plus(at, S(total), S(41)), color::kField, S(10));
  bool changed = false;
  ImGui::PushID(id);
  at = Plus(at, S(4), S(4));
  for (size_t i = 0; i < labels.size(); ++i) {
    bool hovered = false;
    const ImVec2 size(S(widths[i]), S(33));
    if (Press(labels[i].c_str(), at, size, 7, &hovered) && selected != int(i)) selected = int(i), changed = true;
    const bool on = selected == int(i);
    if (on) Draws().AddRectFilled(at, Plus(at, size.x, size.y), color::kTile, S(7));
    Text(Plus(at, size.x / 2, S(6.5f)), 15, on || hovered ? color::kText : color::kDim, labels[i], false, Align::kCenter);
    at.x += size.x + S(4);
  }
  ImGui::PopID();
  Space(57);
  return changed;
}

bool Ui::Field(const char* id, const char* hint, char* text, size_t size, bool secret, const char* button, bool* pressed,
               bool enabled) {
  const float side = button ? std::ceil(Measure(15, button).x / scale_) + 30 : 0.0f;
  ImGui::SetCursorScreenPos({column_.x, y_});
  ImGui::SetNextItemWidth(S(width_ - (button ? side + 8 : 0)));
  const bool enter = ImGui::InputTextWithHint(id, hint, text, size,
                                              ImGuiInputTextFlags_EnterReturnsTrue | (secret ? ImGuiInputTextFlags_Password : 0));
  // EnterReturnsTrue hides whether the text changed.
  const bool edited = ImGui::IsItemEdited();
  FocusFrame(8);
  bool clicked = false;
  if (button) clicked = Button(button, {column_.x + S(width_ - side), y_}, {side, 36}, false, 15, enabled);
  if (pressed) *pressed = (enter || clicked) && enabled;
  Space(46);
  return edited;
}

void Ui::Progress(const char* label, float part) {
  Text({column_.x, y_}, 15, color::kText, label);
  const ImVec2 at(column_.x, y_ + S(28)), end(column_.x + S(width_), at.y + S(4));
  Draws().AddRectFilled(at, end, color::kTile, S(2));
  if (part > 0) Draws().AddRectFilled(at, {at.x + (end.x - at.x) * std::min(part, 1.0f), end.y}, color::kAccent, S(2));
  Space(46);
}
void Ui::Card(int id, ImTextureData* picture, const char* title, const char* text, const char* corner, bool faded) {
  constexpr float kGap = 7, kHeight = 59, kPad = 10, kPicture = 44;  // six rows fill a page
  const float width = (width_ - kGap) / 2;
  const bool right = id % 2;
  if (right) y_ -= S(kHeight + kGap);
  const ImVec2 at(std::round(column_.x + (right ? S(width + kGap) : 0)), std::round(y_)), end = Plus(at, S(width), S(kHeight));
  ImGui::SetCursorScreenPos(at);
  ImGui::PushID(id);
  ImGui::InvisibleButton("##card", {S(width), S(kHeight)}, ImGuiButtonFlags_EnableNav);
  ImGui::PopID();
  Draws().AddRectFilled(at, end, faded ? color::kField : color::kHover, S(10));
  FocusFrame(10);
  const ImVec2 image = Plus(at, S(kPad), S((kHeight - kPicture) / 2)), image_end = Plus(image, S(kPicture), S(kPicture));
  if (picture) {
    Draws().AddImageRounded(picture->GetTexRef(), image, image_end, {0, 0}, {1, 1}, IM_COL32(255, 255, 255, faded ? 110 : 255), S(8));
  } else {
    Draws().AddRectFilled(image, image_end, color::kBar, S(8));
    DrawIcon(Icon::kAchievements, Plus(image, S(14), S(14)), kPicture - 28, color::kDim);
  }
  const float x = kPad + kPicture + 12, wrap = S(width - x - kPad), below = Measure(12, text, false, wrap).y;
  const float top = at.y + (S(kHeight) - S(15) * kLine - S(2) - below) / 2;
  Text({at.x + S(x), top}, 15, faded ? color::kDim : color::kText, title, !faded);
  if (*corner) Text({end.x - S(kPad), top + S(2)}, 12, color::kDim, corner, false, Align::kRight);
  Draws().AddText(regular_, S(12) * kLine, {std::round(at.x + S(x)), std::round(top + S(15) * kLine + S(2))},
                  faded ? IM_COL32(0x86, 0x8c, 0x97, 255) : color::kDim, text, nullptr, wrap);
  Space(kHeight + kGap);
}
void Ui::BoardRow(int id, std::string_view rank, std::string_view name, std::string_view score, bool own, bool reachable) {
  constexpr float kHeight = 28;
  const float y = y_ + S(4);
  if (reachable) {
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos({column_.x, y_});
    ImGui::InvisibleButton("##row", {S(width_), S(kHeight)}, ImGuiButtonFlags_EnableNav);
    ImGui::PopID();
    if (ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible) {
      Draws().AddRectFilled(Plus({column_.x, y_}, -S(6), 0), {column_.x + S(width_ + 6), y_ + S(kHeight)}, color::kTile, S(6));
    }
  }
  Text({column_.x, y}, 15, color::kDim, rank);
  Text({column_.x + S(std::max(36.0f, Measure(15, rank).x / scale_ + 10)), y}, 15, own ? IM_COL32_WHITE : color::kText, name, own);
  Text({column_.x + S(width_), y}, 15, own ? IM_COL32_WHITE : color::kText, score, own, Align::kRight);
  Space(kHeight);
}

}  // namespace gw2::menu
