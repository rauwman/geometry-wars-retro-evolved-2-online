#pragma once
// Places the moving things between two simulation steps while a picture is drawn. The simulation never sees it.
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>
namespace gw2 {
class MotionSmoothing {
 public:
  void BeforeStep(const uint8_t* base);            // remembers where everything is
  void Place(uint8_t* base, float blend);          // 0: as remembered, 1: as it is now
  void Restore(uint8_t* base);                     // puts every changed value back, bit for bit
  size_t Changed() const { return saved_.size(); }  // values moved for this picture
 private:
  struct Pose {
    uint32_t type;
    float x, y, angle;
  };
  struct Saved {
    uint32_t at, value;
  };
  void Write(uint8_t* base, uint32_t at, float value);
  std::unordered_map<uint32_t, Pose> before_;
  std::array<float, 5> view_before_{};
  bool have_view_ = false;
  std::vector<Saved> saved_;
};
}  // namespace gw2
