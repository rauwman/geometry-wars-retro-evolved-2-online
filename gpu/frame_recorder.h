// frame_recorder.h: turns the calls the game makes to its D3D library into frames (frame.h). It reads the state from the
// library's objects in the game's memory. The game's thread records, the thread that presents takes the frames.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "frame.h"

namespace gw2 {

// The calls of the game that can draw, as src/draw_calls.cpp sees them.
enum class Call : uint32_t { kDraw, kDrawIndexed, kBegin, kBeginReturn, kClear, kResolve, kPresent };

class FrameRecorder {
 public:
  // make: vertex memory of at least so many bytes.
  FrameRecorder(std::function<VertexMemory(uint64_t bytes)> make, std::function<void(const std::string&)> log);

  // Game thread. memory: guest address 0; r: r3 to r10 of the call (kBeginReturn: r[0] is the returned address).
  // Throws std::runtime_error when the game does something it never did in our tests and that can't be left out.
  void Record(Call call, const uint8_t* memory, const uint32_t* r);

  // Presenting thread. Next: the oldest frame nobody has drawn yet, or null. Recycle: the renderer is done with it.
  std::unique_ptr<Frame> Next();
  size_t waiting();
  void Recycle(std::unique_ptr<Frame> frame);

  // Frees the vertex memory of all frames; nobody records or draws any more.
  void Release(const std::function<void(VertexMemory&)>& free);

  // Guest address 0, for ReadTexture; null before the first call.
  const uint8_t* memory() const { return memory_.load(std::memory_order_acquire); }

 private:
  void RecordDraw(Call call, const uint8_t* memory, const uint32_t* r);
  bool ReadShaders(const uint8_t* memory, uint32_t device, Draw& draw);
  void ReadConstants(const uint8_t* memory, uint32_t device, const Surface& surface, Draw& draw);
  void AddVertices(const uint8_t* source, uint32_t bytes, Op& op);
  void FinishInline(const uint8_t* memory);
  void LogOnce(const std::string& text);

  std::function<VertexMemory(uint64_t)> make_;
  std::function<void(const std::string&)> log_;
  std::unique_ptr<Frame> frame_ = std::make_unique<Frame>();
  std::set<uint64_t> known_indices_;
  std::set<std::string> logged_;
  struct {
    bool open = false, draws = false;
    uint32_t address = 0, bytes = 0;
  } inline_;
  std::atomic<const uint8_t*> memory_{nullptr};

  std::mutex mutex_;
  std::vector<std::unique_ptr<Frame>> queue_, free_;
};

// Loads a texture from the game's memory into rows without gaps, when it is not the one `hash` stands for.
bool ReadTexture(const uint8_t* memory, const Texture& texture, uint64_t& hash, std::vector<uint8_t>& texels);

}  // namespace gw2
