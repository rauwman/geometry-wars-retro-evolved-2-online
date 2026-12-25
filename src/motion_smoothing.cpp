#include "motion_smoothing.h"

#include <cmath>
#include <numbers>

#include "guest_memory.h"

namespace gw2 {
namespace {
// Heads of the lists of drawn objects. A node is {object, next}, and an object of 0 ends the list.
constexpr uint32_t kLists[] = {0x82181390, 0x8218139C, 0x821813A8, 0x821813B4, 0x821813C0, 0x821813CC, 0x821813D8};
constexpr uint32_t kX = 4, kY = 8, kAngle = 20;                                       // in an object
constexpr uint32_t kView[] = {0x821A1D80, 0x821A1D84, 0x821A1D88, 0x821A1D8C, 0x821825EC};  // centre, shake, zoom
constexpr float kFarthest = 60.0f;       // a longer way in one step is a jump and not a movement
constexpr int kMostObjects = 20000;      // ends a walk through a broken list


template <class F>
void ForEachObject(const uint8_t* base, F&& f) {
  for (const uint32_t list : kLists) {
    uint32_t node = GetU32(base, list + 4);
    for (int i = 0; node && i < kMostObjects; ++i) {
      const uint32_t object = GetU32(base, node);
      if (!object) break;
      f(object);
      node = GetU32(base, node + 4);
    }
  }
}
}  // namespace

void MotionSmoothing::BeforeStep(const uint8_t* base) {
  before_.clear();
  ForEachObject(base, [&](uint32_t object) {
    before_[object] = {GetU32(base, object), GetFloat(base, object + kX), GetFloat(base, object + kY),
                       GetFloat(base, object + kAngle)};
  });
  for (size_t i = 0; i < std::size(kView); ++i) view_before_[i] = GetFloat(base, kView[i]);
  have_view_ = true;
}

void MotionSmoothing::Write(uint8_t* base, uint32_t at, float value) {
  saved_.push_back({at, GetU32(base, at)});
  PutU32(base, at, std::bit_cast<uint32_t>(value));
}

void MotionSmoothing::Place(uint8_t* base, float blend) {
  saved_.clear();
  if (blend >= 1.0f || !have_view_) return;
  const float back = 1.0f - blend;
  ForEachObject(base, [&](uint32_t object) {
    const auto it = before_.find(object);
    if (it == before_.end() || it->second.type != GetU32(base, object)) return;  // new in this step
    const Pose& was = it->second;
    const float x = GetFloat(base, object + kX), y = GetFloat(base, object + kY);
    const float dx = was.x - x, dy = was.y - y;
    if (!(dx * dx + dy * dy <= kFarthest * kFarthest)) return;
    const float angle = GetFloat(base, object + kAngle);
    const float turn = std::remainder(was.angle - angle, 2.0f * std::numbers::pi_v<float>);
    if (dx != 0.0f) Write(base, object + kX, x + dx * back);
    if (dy != 0.0f) Write(base, object + kY, y + dy * back);
    if (std::isfinite(turn) && turn != 0.0f) Write(base, object + kAngle, angle + turn * back);
  });
  const float cx = view_before_[0] - GetFloat(base, kView[0]), cy = view_before_[1] - GetFloat(base, kView[1]);
  if (!(cx * cx + cy * cy <= kFarthest * kFarthest)) return;
  for (size_t i = 0; i < std::size(kView); ++i) {
    const float is = GetFloat(base, kView[i]);
    if (view_before_[i] != is) Write(base, kView[i], is + (view_before_[i] - is) * back);
  }
}

void MotionSmoothing::Restore(uint8_t* base) {
  for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) PutU32(base, it->at, it->value);
  saved_.clear();
}
}  // namespace gw2
