// vulkan_renderer.h: draws the frames of the recorder (frame_recorder.h) with Vulkan and our own shaders (shaders/).
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "frame_recorder.h"
#include "gpu/xenos/host/vulkan/api.h"

namespace gw2 {

// What the host program hands over. The renderer loads its own functions, so it does not depend on the SDK's classes.
struct RendererDevice {
  VkDevice device = VK_NULL_HANDLE;
  PFN_vkGetDeviceProcAddr get_proc = nullptr;
  VkPhysicalDeviceMemoryProperties memory{};
  uint32_t queue_family = 0;
  float timestamp_period = 0;   // 0: no GPU times
  uint32_t scale_quarters = 4;  // size of the targets in quarters of the size the game asks for: 8 is twice 720p
  bool hdr = false;             // the picture goes past 1.0 where the game adds light
  bool stats = false;           // logs times every 600 frames
  std::function<VkResult(const VkSubmitInfo&, VkFence)> submit;
  std::function<void(bool error, const std::string&)> log;
};

class VulkanRenderer {
 public:
  explicit VulkanRenderer(RendererDevice device);
  ~VulkanRenderer();

  // Game thread: one call of the game to its D3D library. False once the renderer has given up.
  bool Record(Call call, const uint8_t* memory, const uint32_t* r);

  struct Output {
    VkImageView view = VK_NULL_HANDLE;  // layout SHADER_READ_ONLY_OPTIMAL, 2_10_10_10, with hdr RGBA16F
    uint32_t width = 0, height = 0;
    uint32_t guest_width = 0, guest_height = 0;  // before scaling
  };
  // Presenting thread: draws the next recorded frame and submits it. Without a new frame it returns the last picture.
  Output Render();

 private:
#define GW2_VK_FUNCTIONS(X)                                                                                              \
  X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory)           \
  X(vkDestroyBuffer) X(vkMapMemory) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)                   \
  X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler) X(vkDestroySampler)                 \
  X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)        \
  X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)              \
  X(vkAllocateDescriptorSets) X(vkResetDescriptorPool) X(vkUpdateDescriptorSets) X(vkCreateGraphicsPipelines)            \
  X(vkCreateComputePipelines) X(vkDestroyPipeline) X(vkCreateCommandPool) X(vkDestroyCommandPool)                        \
  X(vkAllocateCommandBuffers) X(vkResetCommandPool) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)                        \
  X(vkCmdPipelineBarrier) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdSetViewport) X(vkCmdSetScissor)         \
  X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdDraw) X(vkCmdDrawIndexed) X(vkCmdDispatch)                    \
  X(vkCmdPushConstants) X(vkCmdCopyBufferToImage) X(vkCmdClearColorImage) X(vkCreateFence) X(vkDestroyFence)             \
  X(vkWaitForFences) X(vkResetFences) X(vkDeviceWaitIdle) X(vkCreateQueryPool) X(vkDestroyQueryPool)                     \
  X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults)
  struct Functions {
#define GW2_VK_DECLARE(f) PFN_##f f = nullptr;
    GW2_VK_FUNCTIONS(GW2_VK_DECLARE)
#undef GW2_VK_DECLARE
    PFN_vkCmdBeginRendering vkCmdBeginRendering = nullptr;
    PFN_vkCmdEndRendering vkCmdEndRendering = nullptr;
  } vk;

  struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0, used = 0;
    uint8_t* map = nullptr;
  };
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format{};
    uint32_t width = 0, height = 0;
    uint32_t scale = 4;  // size in quarters of the size the game asks for
    enum class Use : uint32_t { kNew, kTarget, kRead, kWrite } use = Use::kNew;  // what the last barrier prepared it for
    // Targets:
    bool clear = false;  // the next pass starts with a clear
    std::array<float, 4> clear_color{};
    // Textures:
    std::map<uint32_t, VkImageView> swizzled;
    uint64_t hash = 0;      // of the guest memory it was loaded from
    uint32_t checked = 0;   // the frame that compared the hash last
  };
  struct Slot {  // what one frame needs until the graphics chip is done with it
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    VkQueryPool queries = VK_NULL_HANDLE;
    Buffer upload;
    std::vector<Buffer> retired;
    std::unique_ptr<Frame> frame;
    bool pending = false;
  };

  void BeginFrame(std::unique_ptr<Frame> frame);
  void DrawFrame(const Frame& frame);
  void EndFrame();
  void DrawOp(const Frame& frame, const Op& op);
  void Resolve(const Op& op);
  void BeginPass(Image& target);
  void EndPass();
  void AddIndices(const IndexList& list);
  void ReportTimes();

  uint32_t ScaleOf(uint32_t width, uint32_t height) const;
  Image& Target(const Surface& surface);
  Image& ReadableTexture(const Texture& texture);
  Image& ResolvedTexture(const Texture& texture);
  VkImageView View(Image& image, uint32_t swizzle);
  VkDescriptorSet TextureSet(const Texture* textures, uint32_t count);
  VkPipeline GetPipeline(const ShaderPair& pair, VkFormat format);
  VkFormat TargetFormat(bool is_float) const;

  uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback) const;
  Buffer MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage);
  void Destroy(Buffer& buffer);
  void Destroy(VertexMemory& memory);
  Image MakeImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage);
  void Destroy(Image& image);
  VkDescriptorSet AllocateSet(VkDescriptorSetLayout layout);
  VkShaderModule MakeModule(const uint32_t* code, size_t bytes);
  void Upload(Image& image, const std::vector<uint8_t>& texels);
  void Use(Image& image, Image::Use use, bool discard = false);
  void Prepare(Image& image);
  void MakeLayouts();
  void MakeResolvePipeline();
  void MakeSlots();

  RendererDevice device_;
  std::unique_ptr<FrameRecorder> recorder_;
  std::atomic<bool> failed_{false};

  // Everything below belongs to the presenting thread.
  std::vector<Slot> slots_;
  uint32_t frame_number_ = 0;
  Slot* slot_ = nullptr;
  Image* target_ = nullptr;  // of the open pass
  bool in_pass_ = false;
  Output output_;

  VkDescriptorSetLayout textures_layout_ = VK_NULL_HANDLE, resolve_set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout draw_layout_ = VK_NULL_HANDLE, resolve_layout_ = VK_NULL_HANDLE;
  VkPipeline resolve_pipeline_ = VK_NULL_HANDLE;
  std::map<uint32_t, VkPipeline> pipelines_;
  VkSampler samplers_[2][3] = {};  // [linear][Wrap]
  std::vector<uint64_t> last_textures_;  // what last_set_ holds
  VkDescriptorSet last_set_ = VK_NULL_HANDLE;

  std::map<std::tuple<uint32_t, uint32_t, bool>, Image> targets_;
  using TextureKey = std::tuple<uint32_t, uint32_t, uint32_t, TextureFormat>;  // address, size, format
  static TextureKey Key(const Texture& t) { return {t.address, t.width, t.height, t.format}; }
  std::map<TextureKey, Image> loaded_;    // from the game's memory
  std::map<TextureKey, Image> resolved_;  // copied from targets
  std::vector<uint8_t> texels_;
  Buffer quads_;  // indices for quads without own ones
  struct Indices {
    Buffer buffer;
    uint32_t count = 0;
  };
  std::map<uint64_t, Indices> indices_;

  struct {
    uint32_t frames = 0, repeats = 0, draws = 0, passes = 0;
    double gpu_ms = 0, record_ms = 0;
    uint64_t vertex_bytes = 0;
  } stats_;
};

}  // namespace gw2
