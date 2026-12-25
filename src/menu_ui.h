#pragma once
// The parts the launcher and the in-game menu are drawn with. All sizes are those of a 1280x720 picture; the Ui scales
// them to the window. Every control can be reached with a controller, the keyboard and the mouse.
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace gw2::menu {

namespace color {
inline constexpr ImU32 kBar = IM_COL32(0x17, 0x19, 0x1d, 255), kCard = IM_COL32(0x25, 0x28, 0x2e, 255),
                       kTile = IM_COL32(0x3a, 0x3f, 0x49, 255), kTileHover = IM_COL32(0x46, 0x4c, 0x58, 255),
                       kEdge = IM_COL32(0x2c, 0x30, 0x37, 255),
                       kLine = IM_COL32(0x4a, 0x50, 0x5c, 255), kDivider = IM_COL32(0x3c, 0x41, 0x4b, 255),
                       kHover = IM_COL32(0x30, 0x34, 0x3c, 255), kField = IM_COL32(0x1d, 0x20, 0x25, 255),
                       kText = IM_COL32(0xf3, 0xf4, 0xf6, 255), kDim = IM_COL32(0xa9, 0xaf, 0xba, 255),
                       kLight = IM_COL32(0xec, 0xee, 0xf2, 255), kOnLight = IM_COL32(0x17, 0x19, 0x1d, 255),
                       kAccent = IM_COL32(0x8d, 0xff, 0x3f, 255), kOnAccent = IM_COL32(0x10, 0x20, 0x0a, 255),
                       kOnline = IM_COL32(0x46, 0xd1, 0x7f, 255), kBad = IM_COL32(0xff, 0x7a, 0x6e, 255);
}

enum class Icon { kHome, kOnline, kBoards, kPlayer, kAchievements, kDisplay, kSound, kControls, kSystem, kClose };

// `size` in pixels, for a drawing list of its own.
void DrawIcon(ImDrawList& list, Icon icon, ImVec2 at, float size, ImU32 color);

class Ui {
 public:
  // Adds the fonts. Call it once, before the first frame that uses them.
  void LoadFonts(ImFontAtlas& atlas);

  ImFont* font() const { return regular_; }

  // Between Begin and End everything goes into one window that covers the display. It shows the part of the picture that
  // begins at `from` and is `size` large, as large as it fits.
  void Begin(ImVec2 display, ImVec2 from = {0, 0}, ImVec2 size = {1280, 720});
  void End();
  float S(float size) const { return size * scale_; }
  ImVec2 At(float x, float y) const { return {origin_.x + x * scale_, origin_.y + y * scale_}; }
  float scale() const { return scale_; }
  // A slider or picker used the press to the left or right of this frame.
  bool Stepped() const { return stepped_; }

  // -- Free drawing, at a point of the screen.
  enum class Align { kLeft, kCenter, kRight };
  void Text(ImVec2 at, float size, ImU32 color, std::string_view text, bool bold = false, Align align = Align::kLeft);
  ImVec2 Measure(float size, std::string_view text, bool bold = false, float wrap = 0.0f) const;
  void DrawIcon(Icon icon, ImVec2 at, float size, ImU32 color);

  // -- Controls at a point of the screen, sizes in units of the 1280x720 picture. True when activated.
  bool Navigation(Icon icon, const char* label, ImVec2 at, float width, bool selected);
  bool Button(const char* label, ImVec2 at, ImVec2 size, bool strong, float text_size = 15.0f, bool enabled = true);
  bool CloseButton(ImVec2 at);

  // -- A column of a page. The controls below stand in it, one under the other.
  void BeginColumn(ImVec2 at, float width);
  float width() const { return width_; }
  void Space(float height);
  void Divider(float around = 12.0f);
  void Caption(const char* text);
  void Paragraph(std::string_view text, ImU32 color = color::kDim, float size = 15.0f);
  bool Switch(const char* label, const char* hint, bool& value, bool enabled = true);
  // 0 to `most` in steps of 5.
  bool Slider(const char* label, int& value, int most = 100);
  bool Picker(const char* label, const char* hint, const std::vector<std::string>& choices, int& value);
  bool ActionRow(const char* label, const char* hint, const char* button, bool enabled = true);
  // The number of the pressed button, -1 for none.
  int ActionRow(const char* label, const char* hint, const std::vector<const char*>& buttons, bool enabled = true);
  void ValueRow(const char* label, const char* hint, const char* value, bool faded = false);
  void Progress(const char* label, float part);
  // A field with a picture, two beside each other: the even numbers stand on the left.
  void Card(int id, ImTextureData* picture, const char* title, const char* text, const char* corner, bool faded);
  bool WideButton(const char* label, bool strong, bool enabled = true);
  bool Tabs(const char* id, const std::vector<std::string>& labels, int& selected);
  // True when the text changed. `button` stands beside the field; `pressed` tells about it and about the Enter key.
  bool Field(const char* id, const char* hint, char* text, size_t size, bool secret = false,
             const char* button = nullptr, bool* pressed = nullptr, bool enabled = true);
  // One line of a leaderboard. With `reachable` a controller can walk over it, which scrolls long lists.
  void BoardRow(int id, std::string_view rank, std::string_view name, std::string_view score, bool own, bool reachable);

 private:
  int Step();
  bool Press(const char* id, ImVec2 at, ImVec2 size, float round, bool* hovered = nullptr);
  void FocusFrame(float round) const;
  struct Spot { ImVec2 control; };
  ImVec2 BeginRow(const char* label, const char* hint, ImVec2 control, ImU32 color = color::kText);
  void EndRow();

  ImFont *regular_ = nullptr, *bold_ = nullptr;
  float scale_ = 1.0f, width_ = 0.0f, row_height_ = 0.0f;
  bool stepped_ = false;
  ImVec2 origin_{}, column_{}, row_top_{};
  float y_ = 0.0f;  // where the next part of the column goes, a screen coordinate
};

}  // namespace gw2::menu
