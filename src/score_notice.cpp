#include "score_notice.h"

#include <cfloat>

#include <imgui.h>

#include <rex/ui/imgui_dialog.h>

#include "launcher.h"
#include "options_menu_rules.h"

namespace gw2 {
namespace {

// The frame counter's colors.
constexpr ImU32 kPanelColor = IM_COL32(7, 10, 22, 190);
constexpr ImU32 kBorderColor = IM_COL32(148, 60, 255, 255);
constexpr ImU32 kTextColor = IM_COL32(255, 255, 255, 255);

ScoreNotice& Notice() {
  static auto* notice = new ScoreNotice;  // never freed: the upload thread lives until the process ends
  return *notice;
}

class ScoreNoticeOverlay final : public rex::ui::ImGuiDialog {
 public:
  explicit ScoreNoticeOverlay(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

 protected:
  void OnDraw(ImGuiIO& io) override {
    const char* text = Notice().Text(ScoreNotice::Clock::now());
    if (!text) return;
    // Bottom left: the game's own lines are at the top and in the middle, the achievement notice is bottom right.
    // The F1 menu's font and size, so it reads from the couch too.
    ImFont* font = LauncherMenuFont() ? LauncherMenuFont() : ImGui::GetFont();
    const float size = OptionsMenuFontSize(io.DisplaySize.y);
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0, text);
    const ImVec2 pad(size * 0.8f, size * 0.4f);
    const ImVec2 p0(size, io.DisplaySize.y - size - text_size.y - pad.y * 2);
    const ImVec2 p1(p0.x + text_size.x + pad.x * 2, io.DisplaySize.y - size);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(p0, p1, kPanelColor, size * 0.5f);
    draw->AddRect(p0, p1, kBorderColor, size * 0.5f, 0, 1.0f);
    draw->AddText(font, size, ImVec2(p0.x + pad.x, p0.y + pad.y), kTextColor, text);
  }
};

}  // namespace

void CreateScoreNotice(rex::ui::ImGuiDrawer* drawer) {
  new ScoreNoticeOverlay(drawer);  // retained by the drawer for the session
}

void ShowScoreNotice(online::ReplayRefusal reason) { Notice().Show(reason); }

}  // namespace gw2
