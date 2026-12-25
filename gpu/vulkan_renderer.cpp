#include "vulkan_renderer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>

#include "shaders.h"

namespace gw2 {
namespace {
// Enough for the busiest rounds. Making a larger one in the middle of a round takes about 15 ms.
constexpr VkDeviceSize kVertexBytes = 16u << 20;

constexpr uint32_t kSlots = 3;        // frames in flight
constexpr uint32_t kQuads = 65536;    // that the shared index buffer covers
constexpr uint32_t kMaxTextures = 6;  // of one draw
constexpr size_t kMaxWaiting = 3;     // recorded frames; with more of them the oldest is not shown

// What the shaders get with every draw: shaders/block.glsl.
struct Block {
  std::array<float, 16> constants;
  float scale[6] = {1, 1, 1, 1, 1, 1};
  float step[2] = {};
};
static_assert(sizeof(Block) == 96);

struct ResolveBlock {  // shaders/resolve.glsl
  uint32_t width, height;
  float factor;
  uint32_t swap;
};

struct Code {
  const uint32_t* words;
  size_t bytes;
};
#define GW2_CODE(name) {shaders::name, sizeof shaders::name}
constexpr Code kVertexCode[size_t(VertexShader::kCount)] = {
    GW2_CODE(vertex_pass), GW2_CODE(vertex_sprite), GW2_CODE(vertex_bent_sprite), GW2_CODE(vertex_line), GW2_CODE(vertex_bent_line),
    GW2_CODE(vertex_grid), GW2_CODE(vertex_glow),   GW2_CODE(vertex_backdrop),    GW2_CODE(vertex_point)};
constexpr Code kPixelCode[size_t(PixelShader::kCount)] = {
    GW2_CODE(pixel_darken), GW2_CODE(pixel_copy),     GW2_CODE(pixel_tint),   GW2_CODE(pixel_tint_squared), GW2_CODE(pixel_line),   GW2_CODE(pixel_line_fading),
    GW2_CODE(pixel_line_bright), GW2_CODE(pixel_point), GW2_CODE(pixel_glow), GW2_CODE(pixel_backdrop),     GW2_CODE(pixel_shrink), GW2_CODE(pixel_blur_x),
    GW2_CODE(pixel_blur_y), GW2_CODE(pixel_mix_2),    GW2_CODE(pixel_mix_5),  GW2_CODE(pixel_mix_6),        GW2_CODE(composite)};
#undef GW2_CODE

[[noreturn]] void Fail(const std::string& what) { throw std::runtime_error(what); }

void Check(VkResult result, const char* what) {
  if (result < 0) Fail(std::string(what) + " = " + std::to_string(int(result)));
}

VkFormat HostFormat(TextureFormat format) {
  switch (format) {
    case TextureFormat::k8: return VK_FORMAT_R8_UNORM;
    case TextureFormat::k8888: return VK_FORMAT_R8G8B8A8_UNORM;
    case TextureFormat::k2101010: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case TextureFormat::k16161616: return VK_FORMAT_R16G16B16A16_UNORM;
  }
  return VK_FORMAT_UNDEFINED;
}

VkWriteDescriptorSet SetWrite(VkDescriptorSet set, uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* image) {
  VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  w.dstSet = set;
  w.dstBinding = binding;
  w.descriptorCount = 1;
  w.descriptorType = type;
  w.pImageInfo = image;
  return w;
}

}  // namespace

// ---- setup ----

VulkanRenderer::VulkanRenderer(RendererDevice device) : device_(std::move(device)) {
  const auto load = [this](const char* name, const char* older = nullptr) {
    PFN_vkVoidFunction f = device_.get_proc(device_.device, name);
    if (!f && older) f = device_.get_proc(device_.device, older);
    if (!f) Fail(std::string("missing ") + name);
    return f;
  };
#define GW2_VK_LOAD(f) vk.f = reinterpret_cast<PFN_##f>(load(#f));
  GW2_VK_FUNCTIONS(GW2_VK_LOAD)
#undef GW2_VK_LOAD
  vk.vkCmdBeginRendering = reinterpret_cast<PFN_vkCmdBeginRendering>(load("vkCmdBeginRendering", "vkCmdBeginRenderingKHR"));
  vk.vkCmdEndRendering = reinterpret_cast<PFN_vkCmdEndRendering>(load("vkCmdEndRendering", "vkCmdEndRenderingKHR"));

  MakeLayouts();
  MakeResolvePipeline();
  for (const ShaderPair& pair : kShaderPairs) GetPipeline(pair, TargetFormat(pair.pixel != PixelShader::kComposite));

  // Two triangles per quad along the diagonal from corner 1 to corner 3, like the console.
  quads_ = MakeBuffer(kQuads * 6 * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
  uint32_t* q = reinterpret_cast<uint32_t*>(quads_.map);
  for (uint32_t i = 0; i < kQuads; ++i) {
    for (uint32_t k : {0u, 1u, 3u, 3u, 1u, 2u}) *q++ = i * 4 + k;
  }
  MakeSlots();

  // The recording thread makes vertex buffers. This one removes them, when the graphics chip is done with their frame.
  recorder_ = std::make_unique<FrameRecorder>(
      [this](uint64_t bytes) {
        const Buffer b = MakeBuffer(std::max<VkDeviceSize>(kVertexBytes, bytes), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        return VertexMemory{b.map, b.size, 0, uint64_t(b.buffer), uint64_t(b.memory)};
      },
      [this](const std::string& text) { device_.log(false, text); });
}

void VulkanRenderer::MakeLayouts() {
  const auto set_layout = [this](const std::vector<VkDescriptorSetLayoutBinding>& bindings) {
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.bindingCount = uint32_t(bindings.size());
    info.pBindings = bindings.data();
    VkDescriptorSetLayout layout;
    Check(vk.vkCreateDescriptorSetLayout(device_.device, &info, nullptr, &layout), "vkCreateDescriptorSetLayout");
    return layout;
  };
  const auto layout = [this](VkDescriptorSetLayout set, VkShaderStageFlags stages, uint32_t bytes) {
    const VkPushConstantRange range{stages, 0, bytes};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = 1;
    info.pSetLayouts = &set;
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &range;
    VkPipelineLayout l;
    Check(vk.vkCreatePipelineLayout(device_.device, &info, nullptr, &l), "vkCreatePipelineLayout");
    return l;
  };
  std::vector<VkDescriptorSetLayoutBinding> textures;
  for (uint32_t i = 0; i < kMaxTextures; ++i) textures.push_back({i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
  textures_layout_ = set_layout(textures);
  resolve_set_layout_ = set_layout({{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}});
  draw_layout_ = layout(textures_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(Block));
  resolve_layout_ = layout(resolve_set_layout_, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(ResolveBlock));

  for (uint32_t linear = 0; linear < 2; ++linear) {
    for (uint32_t wrap = 0; wrap < 3; ++wrap) {
      static constexpr VkSamplerAddressMode kModes[3] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER};
      VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
      info.magFilter = info.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
      info.addressModeU = info.addressModeV = info.addressModeW = kModes[wrap];
      Check(vk.vkCreateSampler(device_.device, &info, nullptr, &samplers_[linear][wrap]), "vkCreateSampler");
    }
  }
}

void VulkanRenderer::MakeResolvePipeline() {
  VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  info.layout = resolve_layout_;
  info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  info.stage.module = MakeModule(shaders::resolve, sizeof shaders::resolve);
  info.stage.pName = "main";
  const VkResult result = vk.vkCreateComputePipelines(device_.device, VK_NULL_HANDLE, 1, &info, nullptr, &resolve_pipeline_);
  vk.vkDestroyShaderModule(device_.device, info.stage.module, nullptr);
  Check(result, "vkCreateComputePipelines");
}

void VulkanRenderer::MakeSlots() {
  slots_.resize(kSlots);
  for (Slot& slot : slots_) {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = device_.queue_family;
    Check(vk.vkCreateCommandPool(device_.device, &pool, nullptr, &slot.pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo cb{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cb.commandPool = slot.pool;
    cb.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb.commandBufferCount = 1;
    Check(vk.vkAllocateCommandBuffers(device_.device, &cb, &slot.cmd), "vkAllocateCommandBuffers");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    Check(vk.vkCreateFence(device_.device, &fence, nullptr, &slot.fence), "vkCreateFence");
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2048 * kMaxTextures}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 256}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 256}};
    VkDescriptorPoolCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    descriptors.maxSets = 2048 + 256;
    descriptors.poolSizeCount = 3;
    descriptors.pPoolSizes = sizes;
    Check(vk.vkCreateDescriptorPool(device_.device, &descriptors, nullptr, &slot.descriptors), "vkCreateDescriptorPool");
    if (device_.timestamp_period > 0) {
      VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
      queries.queryCount = 2;
      Check(vk.vkCreateQueryPool(device_.device, &queries, nullptr, &slot.queries), "vkCreateQueryPool");
    }
    slot.upload = MakeBuffer(1 << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  }
}

VulkanRenderer::~VulkanRenderer() {
  vk.vkDeviceWaitIdle(device_.device);
  const VkDevice d = device_.device;
  recorder_->Release([this](VertexMemory& v) { Destroy(v); });
  for (Slot& slot : slots_) {
    if (slot.frame) {
      Destroy(slot.frame->vertices);
      for (VertexMemory& v : slot.frame->full) Destroy(v);
    }
    for (Buffer& b : slot.retired) Destroy(b);
    Destroy(slot.upload);
    vk.vkDestroyQueryPool(d, slot.queries, nullptr);
    vk.vkDestroyDescriptorPool(d, slot.descriptors, nullptr);
    vk.vkDestroyFence(d, slot.fence, nullptr);
    vk.vkDestroyCommandPool(d, slot.pool, nullptr);
  }
  for (auto* images : {&loaded_, &resolved_}) {
    for (auto& [key, image] : *images) Destroy(image);
  }
  for (auto& [key, image] : targets_) Destroy(image);
  for (auto& [key, i] : indices_) Destroy(i.buffer);
  Destroy(quads_);
  for (auto& linear : samplers_) {
    for (VkSampler s : linear) vk.vkDestroySampler(d, s, nullptr);
  }
  for (auto& [key, pipeline] : pipelines_) vk.vkDestroyPipeline(d, pipeline, nullptr);
  vk.vkDestroyPipeline(d, resolve_pipeline_, nullptr);
  vk.vkDestroyPipelineLayout(d, draw_layout_, nullptr);
  vk.vkDestroyPipelineLayout(d, resolve_layout_, nullptr);
  vk.vkDestroyDescriptorSetLayout(d, textures_layout_, nullptr);
  vk.vkDestroyDescriptorSetLayout(d, resolve_set_layout_, nullptr);
}

// ---- Vulkan helpers ----

uint32_t VulkanRenderer::MemoryType(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback) const {
  for (VkMemoryPropertyFlags flags : {want, fallback}) {
    for (uint32_t i = 0; i < device_.memory.memoryTypeCount; ++i) {
      if ((bits >> i & 1) && (device_.memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
    }
  }
  Fail("no memory type");
}

VulkanRenderer::Buffer VulkanRenderer::MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage) {
  Buffer b;
  b.size = size;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = size;
  info.usage = usage;
  Check(vk.vkCreateBuffer(device_.device, &info, nullptr, &b.buffer), "vkCreateBuffer");
  VkMemoryRequirements need;
  vk.vkGetBufferMemoryRequirements(device_.device, b.buffer, &need);
  const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  alloc.allocationSize = need.size;
  alloc.memoryTypeIndex = MemoryType(need.memoryTypeBits, host | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, host);
  if (vk.vkAllocateMemory(device_.device, &alloc, nullptr, &b.memory) < 0) {
    alloc.memoryTypeIndex = MemoryType(need.memoryTypeBits, host, host);
    Check(vk.vkAllocateMemory(device_.device, &alloc, nullptr, &b.memory), "vkAllocateMemory");
  }
  Check(vk.vkBindBufferMemory(device_.device, b.buffer, b.memory, 0), "vkBindBufferMemory");
  Check(vk.vkMapMemory(device_.device, b.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&b.map)), "vkMapMemory");
  return b;
}

void VulkanRenderer::Destroy(Buffer& b) {
  vk.vkDestroyBuffer(device_.device, b.buffer, nullptr);
  vk.vkFreeMemory(device_.device, b.memory, nullptr);
  b = {};
}

void VulkanRenderer::Destroy(VertexMemory& v) {
  Buffer b{VkBuffer(v.handle), VkDeviceMemory(v.owner), v.size, 0, v.data};
  Destroy(b);
  v = {};
}

VulkanRenderer::Image VulkanRenderer::MakeImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage) {
  Image i;
  i.width = width;
  i.height = height;
  i.format = format;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {width, height, 1};
  info.mipLevels = info.arrayLayers = 1;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  info.usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  Check(vk.vkCreateImage(device_.device, &info, nullptr, &i.image), "vkCreateImage");
  VkMemoryRequirements need;
  vk.vkGetImageMemoryRequirements(device_.device, i.image, &need);
  VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  alloc.allocationSize = need.size;
  alloc.memoryTypeIndex = MemoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
  Check(vk.vkAllocateMemory(device_.device, &alloc, nullptr, &i.memory), "vkAllocateMemory");
  Check(vk.vkBindImageMemory(device_.device, i.image, i.memory, 0), "vkBindImageMemory");
  constexpr uint32_t kIdentity = 0x688;
  i.view = View(i, kIdentity);
  return i;
}

VkImageView VulkanRenderer::View(Image& image, uint32_t swizzle) {
  VkImageView& view = image.swizzled[swizzle];
  if (view) return view;
  static constexpr VkComponentSwizzle kMap[8] = {VK_COMPONENT_SWIZZLE_R,    VK_COMPONENT_SWIZZLE_G,   VK_COMPONENT_SWIZZLE_B,    VK_COMPONENT_SWIZZLE_A,
                                                 VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ZERO};
  VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  info.image = image.image;
  info.viewType = VK_IMAGE_VIEW_TYPE_2D;
  info.format = image.format;
  info.components = {kMap[swizzle & 7], kMap[swizzle >> 3 & 7], kMap[swizzle >> 6 & 7], kMap[swizzle >> 9 & 7]};
  info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  Check(vk.vkCreateImageView(device_.device, &info, nullptr, &view), "vkCreateImageView");
  return view;
}

void VulkanRenderer::Destroy(Image& i) {
  for (auto& [swizzle, view] : i.swizzled) vk.vkDestroyImageView(device_.device, view, nullptr);
  vk.vkDestroyImage(device_.device, i.image, nullptr);
  vk.vkFreeMemory(device_.device, i.memory, nullptr);
  i = {};
}

VkDescriptorSet VulkanRenderer::AllocateSet(VkDescriptorSetLayout layout) {
  VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  info.descriptorPool = slot_->descriptors;
  info.descriptorSetCount = 1;
  info.pSetLayouts = &layout;
  VkDescriptorSet set;
  Check(vk.vkAllocateDescriptorSets(device_.device, &info, &set), "vkAllocateDescriptorSets");
  return set;
}

VkShaderModule VulkanRenderer::MakeModule(const uint32_t* code, size_t bytes) {
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize = bytes;
  info.pCode = code;
  VkShaderModule m;
  Check(vk.vkCreateShaderModule(device_.device, &info, nullptr, &m), "vkCreateShaderModule");
  return m;
}

// Waits for what the image was used for before and brings it into the layout of the next use. Reads don't wait for reads.
void VulkanRenderer::Use(Image& image, Image::Use use, bool discard) {
  if (use == Image::Use::kRead && image.use == use) return;
  EndPass();
  static constexpr struct {
    VkImageLayout layout;
    VkPipelineStageFlags stages;
    VkAccessFlags writes, all;
  } kUses[4] = {
      {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, 0},
      {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
      {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, VK_ACCESS_SHADER_READ_BIT},
      {VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT},
  };
  const auto& from = kUses[uint32_t(image.use)];
  const auto& to = kUses[uint32_t(use)];
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.srcAccessMask = from.writes;
  b.dstAccessMask = to.all;
  b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : from.layout;
  b.newLayout = to.layout;
  b.image = image.image;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vk.vkCmdPipelineBarrier(slot_->cmd, from.stages, to.stages, 0, 0, nullptr, 0, nullptr, 1, &b);
  image.use = use;
}

// Fills a new image with zeros.
void VulkanRenderer::Prepare(Image& image) {
  if (image.use != Image::Use::kNew) return;
  Use(image, Image::Use::kWrite);
  const VkClearColorValue zero{};
  const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vk.vkCmdClearColorImage(slot_->cmd, image.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
}

void VulkanRenderer::Upload(Image& image, const std::vector<uint8_t>& texels) {
  Buffer& b = slot_->upload;
  VkDeviceSize at = (b.used + 63) & ~VkDeviceSize(63);
  if (at + texels.size() > b.size) {  // full: a larger one, and the old one goes when the frame is drawn
    Buffer larger = MakeBuffer(std::max<VkDeviceSize>(b.size * 2, texels.size() * 2), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    slot_->retired.push_back(b);
    b = larger;
    at = 0;
  }
  b.used = at + texels.size();
  std::memcpy(b.map + at, texels.data(), texels.size());
  Use(image, Image::Use::kWrite, true);
  VkBufferImageCopy c{};
  c.bufferOffset = at;
  c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  c.imageExtent = {image.width, image.height, 1};
  vk.vkCmdCopyBufferToImage(slot_->cmd, b.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
}

// ---- textures, targets, pipelines ----

VkFormat VulkanRenderer::TargetFormat(bool is_float) const { return is_float || device_.hdr ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_A2B10G10R10_UNORM_PACK32; }

// The scale for something of this size: the next whole one if the size would come out uneven. Targets and the textures they
// are copied to have the same one, so that the copy is exact. The background's waves come from copying it again and again.
uint32_t VulkanRenderer::ScaleOf(uint32_t width, uint32_t height) const {
  const uint32_t scale = device_.scale_quarters;
  return (width * scale | height * scale) & 3 ? (scale + 3) & ~3u : scale;
}

// One image per size and format. The game reuses its targets the same way.
VulkanRenderer::Image& VulkanRenderer::Target(const Surface& s) {
  Image& image = targets_[{s.visible_width, s.height, s.is_float}];
  if (!image.image) {
    const uint32_t scale = ScaleOf(s.visible_width, s.height);
    image = MakeImage(s.width * scale / 4, ((s.height + 7) & ~7u) * scale / 4, TargetFormat(s.is_float), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    image.scale = scale;
  }
  return image;
}

// The texture a target is copied to.
VulkanRenderer::Image& VulkanRenderer::ResolvedTexture(const Texture& t) {
  Image& image = resolved_[Key(t)];
  if (!image.image) {
    const uint32_t scale = ScaleOf(t.width, t.height);
    image = MakeImage(t.width * scale / 4, t.height * scale / 4, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT);
    image.scale = scale;
  }
  return image;
}

// A texture to draw with. Its content is a copied target, or comes from the game's memory as long as there was none.
VulkanRenderer::Image& VulkanRenderer::ReadableTexture(const Texture& t) {
  const auto resolved = resolved_.find(Key(t));
  Image& image = resolved != resolved_.end() ? resolved->second : loaded_[Key(t)];
  if (resolved == resolved_.end()) {
    if (!image.image) image = MakeImage(t.width, t.height, HostFormat(t.format), 0);
    if (image.checked != frame_number_) {
      image.checked = frame_number_;
      if (ReadTexture(recorder_->memory(), t, image.hash, texels_)) Upload(image, texels_);
    }
  }
  Prepare(image);
  Use(image, Image::Use::kRead);
  return image;
}

// Many draws in a row use the same textures and share one set.
VkDescriptorSet VulkanRenderer::TextureSet(const Texture* textures, uint32_t count) {
  VkDescriptorImageInfo images[kMaxTextures];
  std::vector<uint64_t> key;
  for (uint32_t i = 0; i < count; ++i) {
    const Texture& t = textures[i];
    images[i] = {samplers_[t.linear][uint32_t(t.wrap)], View(ReadableTexture(t), t.swizzle), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    key.push_back(uint64_t(images[i].sampler));
    key.push_back(uint64_t(images[i].imageView));
  }
  if (last_set_ && key == last_textures_) return last_set_;
  last_textures_ = std::move(key);
  last_set_ = AllocateSet(textures_layout_);
  VkWriteDescriptorSet writes[kMaxTextures];
  for (uint32_t i = 0; i < count; ++i) writes[i] = SetWrite(last_set_, i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &images[i]);
  vk.vkUpdateDescriptorSets(device_.device, count, writes, 0, nullptr);
  return last_set_;
}

VkPipeline VulkanRenderer::GetPipeline(const ShaderPair& pair, VkFormat format) {
  VkPipeline& pipeline = pipelines_[uint32_t(pair.vertex) | uint32_t(pair.pixel) << 8 | uint32_t(pair.blend) << 16 | uint32_t(format == VK_FORMAT_R16G16B16A16_SFLOAT) << 24];
  if (pipeline) return pipeline;
  const bool points = pair.vertex == VertexShader::kPoint;
  const Code &vertex = kVertexCode[size_t(pair.vertex)], &pixel = kPixelCode[size_t(pair.pixel)];

  const VkBool32 hdr = device_.hdr;  // the only specialization constant, of composite.glsl
  const VkSpecializationMapEntry entry{0, 0, sizeof hdr};
  const VkSpecializationInfo special{1, &entry, sizeof hdr, &hdr};
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = MakeModule(vertex.words, vertex.bytes);
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = MakeModule(pixel.words, pixel.bytes);
  stages[1].pSpecializationInfo = &special;
  stages[0].pName = stages[1].pName = "main";

  const VertexLayout& layout = kVertexLayouts[size_t(pair.vertex)];
  static constexpr VkFormat kFloats[5] = {VK_FORMAT_UNDEFINED, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT};
  const VkVertexInputBindingDescription binding{0, layout.stride, points ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attributes[3];
  for (uint32_t i = 0; i < layout.attributes; ++i) attributes[i] = {i, 0, kFloats[layout.attribute[i].floats], layout.attribute[i].offset};
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 1;
  vi.pVertexBindingDescriptions = &binding;
  vi.vertexAttributeDescriptionCount = layout.attributes;
  vi.pVertexAttributeDescriptions = attributes;
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = points ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = 15;
  blend.blendEnable = pair.blend != Blend::kReplace;
  blend.srcColorBlendFactor = blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blend.srcAlphaBlendFactor = pair.blend == Blend::kDarken ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE;
  blend.colorBlendOp = pair.blend == Blend::kDarken ? VK_BLEND_OP_MIN : VK_BLEND_OP_ADD;
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  const VkDynamicState dynamic[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dy.dynamicStateCount = 2;
  dy.pDynamicStates = dynamic;
  VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  ri.colorAttachmentCount = 1;
  ri.pColorAttachmentFormats = &format;
  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &ri;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vi;
  info.pInputAssemblyState = &ia;
  info.pViewportState = &vp;
  info.pRasterizationState = &rs;
  info.pMultisampleState = &ms;
  info.pColorBlendState = &cb;
  info.pDynamicState = &dy;
  info.layout = draw_layout_;
  const VkResult result = vk.vkCreateGraphicsPipelines(device_.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
  for (const auto& stage : stages) vk.vkDestroyShaderModule(device_.device, stage.module, nullptr);
  Check(result, "vkCreateGraphicsPipelines");
  return pipeline;
}

void VulkanRenderer::AddIndices(const IndexList& list) {
  Indices& i = indices_[list.key];
  i.count = uint32_t(list.corners.size() / 4 * 6);
  i.buffer = MakeBuffer(i.count * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
  uint16_t* out = reinterpret_cast<uint16_t*>(i.buffer.map);
  for (size_t q = 0; q + 3 < list.corners.size(); q += 4) {
    for (uint32_t k : {0u, 1u, 3u, 3u, 1u, 2u}) *out++ = list.corners[q + k];
  }
}

// ---- drawing ----

void VulkanRenderer::BeginPass(Image& target) {
  if (in_pass_ && target_ == &target && !target.clear) return;
  if (!target.clear) Prepare(target);
  Use(target, Image::Use::kTarget, target.clear);
  VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  a.imageView = target.view;
  a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  a.loadOp = target.clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  std::memcpy(a.clearValue.color.float32, target.clear_color.data(), sizeof target.clear_color);
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = {{0, 0}, {target.width, target.height}};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &a;
  vk.vkCmdBeginRendering(slot_->cmd, &info);
  target.clear = false;
  in_pass_ = true;
  target_ = &target;
  ++stats_.passes;
}

void VulkanRenderer::EndPass() {
  if (!in_pass_) return;
  vk.vkCmdEndRendering(slot_->cmd);
  in_pass_ = false;
}

void VulkanRenderer::DrawOp(const Frame& frame, const Op& op) {
  const Draw& draw = op.draw;
  const bool points = draw.vertex == VertexShader::kPoint;
  const float width = float(op.surface.visible_width), height = float(op.surface.height);
  Block block;
  block.constants = draw.constants;
  if (points) {
    block.step[0] = draw.point_size / width;
    block.step[1] = draw.point_size / height;
  }
  // Textures first: their barriers can't be inside a pass.
  const Texture* const textures = frame.textures.data() + draw.first_texture;
  const VkDescriptorSet set = draw.textures ? TextureSet(textures, draw.textures) : VK_NULL_HANDLE;
  for (uint32_t i = 0; i < draw.textures; ++i) block.scale[i] = textures[i].scale;
  if (draw.vertex == VertexShader::kPass) {
    // The glow is made of single texels of the scaled picture.
    const uint32_t whole = ReadableTexture(textures[0]).scale > 4 ? (device_.scale_quarters + 3) / 4 : 1;
    block.step[0] = 1.0f / float(textures[0].width * whole);
    block.step[1] = 1.0f / float(textures[0].height * whole);
  }

  Image& target = Target(op.surface);
  BeginPass(target);
  const VkCommandBuffer cmd = slot_->cmd;
  const VkRect2D scissor{{0, 0}, {op.surface.visible_width * target.scale / 4, op.surface.height * target.scale / 4}};
  const VkViewport viewport{0, 0, float(scissor.extent.width), float(scissor.extent.height), 0, 1};
  vk.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, GetPipeline({draw.vertex, draw.pixel, draw.blend}, target.format));
  if (set) vk.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout_, 0, 1, &set, 0, nullptr);
  vk.vkCmdPushConstants(cmd, draw_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof block, &block);
  vk.vkCmdSetViewport(cmd, 0, 1, &viewport);
  vk.vkCmdSetScissor(cmd, 0, 1, &scissor);
  const VkBuffer vertices = VkBuffer((draw.memory < frame.full.size() ? frame.full[draw.memory] : frame.vertices).handle);
  const VkDeviceSize at = draw.vertices;
  vk.vkCmdBindVertexBuffers(cmd, 0, 1, &vertices, &at);
  if (points) {
    vk.vkCmdDraw(cmd, 4, draw.count, 0, 0);
  } else if (draw.indices) {
    const Indices& i = indices_.at(draw.indices);
    vk.vkCmdBindIndexBuffer(cmd, i.buffer.buffer, 0, VK_INDEX_TYPE_UINT16);
    vk.vkCmdDrawIndexed(cmd, i.count, 1, 0, int32_t(draw.base), 0);
  } else {
    if (draw.count > kQuads) Fail("number of quads");
    vk.vkCmdBindIndexBuffer(cmd, quads_.buffer, 0, VK_INDEX_TYPE_UINT32);
    vk.vkCmdDrawIndexed(cmd, draw.count * 6, 1, 0, 0, 0);
  }
  ++stats_.draws;
}

void VulkanRenderer::Resolve(const Op& op) {
  const Texture& t = op.texture;
  Image& source = Target(op.surface);
  if (source.clear || source.use == Image::Use::kNew) BeginPass(source);  // cleared and not drawn to
  EndPass();
  Image& texture = ResolvedTexture(t);
  if (texture.scale != source.scale) Fail("copy of a target into a texture of another size");
  ResolveBlock block;
  block.width = std::min<uint32_t>(t.width, op.surface.width) * texture.scale / 4;
  block.height = std::min<uint32_t>(t.height, (op.surface.height + 7) & ~7u) * texture.scale / 4;
  block.factor = t.scale;
  block.swap = t.format == TextureFormat::k2101010;
  const bool whole = block.width == texture.width && block.height == texture.height;
  if (!whole) Prepare(texture);
  Use(source, Image::Use::kRead);
  Use(texture, Image::Use::kWrite, whole);
  const VkDescriptorSet set = AllocateSet(resolve_set_layout_);
  const VkDescriptorImageInfo images[2] = {{VK_NULL_HANDLE, source.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, texture.view, VK_IMAGE_LAYOUT_GENERAL}};
  const VkWriteDescriptorSet writes[2] = {SetWrite(set, 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &images[0]), SetWrite(set, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &images[1])};
  vk.vkUpdateDescriptorSets(device_.device, 2, writes, 0, nullptr);
  vk.vkCmdBindPipeline(slot_->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, resolve_pipeline_);
  vk.vkCmdBindDescriptorSets(slot_->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, resolve_layout_, 0, 1, &set, 0, nullptr);
  vk.vkCmdPushConstants(slot_->cmd, resolve_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof block, &block);
  vk.vkCmdDispatch(slot_->cmd, (block.width + 7) / 8, (block.height + 7) / 8, 1);
}

void VulkanRenderer::DrawFrame(const Frame& frame) {
  for (const IndexList& list : frame.indices) AddIndices(list);
  for (const Op& op : frame.ops) {
    switch (op.type) {
      case Op::Type::kDraw: DrawOp(frame, op); break;
      case Op::Type::kResolve: Resolve(op); break;
      case Op::Type::kClear: {
        Image& target = Target(op.surface);
        if (target_ == &target) EndPass();
        target.clear = true;
        target.clear_color = op.clear_color;
        break;
      }
      case Op::Type::kPresent: {
        Image& target = Target(op.surface);
        if (target.clear || target.use == Image::Use::kNew) BeginPass(target);
        Use(target, Image::Use::kRead);
        output_ = {target.view, target.width, op.surface.height * target.scale / 4, op.surface.width, op.surface.height};
        break;
      }
    }
  }
  EndPass();
}

void VulkanRenderer::BeginFrame(std::unique_ptr<Frame> frame) {
  slot_ = &slots_[frame_number_++ % kSlots];
  if (slot_->pending) {
    if (vk.vkWaitForFences(device_.device, 1, &slot_->fence, VK_TRUE, 5000000000ull) != VK_SUCCESS) Fail("the GPU does not answer");
    slot_->pending = false;
    uint64_t t[2];
    if (slot_->queries && vk.vkGetQueryPoolResults(device_.device, slot_->queries, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
      stats_.gpu_ms += double(t[1] - t[0]) * device_.timestamp_period * 1e-6;
    }
  }
  for (Buffer& b : slot_->retired) Destroy(b);
  slot_->retired.clear();
  slot_->upload.used = 0;
  if (slot_->frame) {  // it keeps the largest vertex buffer
    for (VertexMemory& v : slot_->frame->full) Destroy(v);
    slot_->frame->full.clear();
    recorder_->Recycle(std::move(slot_->frame));
  }
  slot_->frame = std::move(frame);
  last_set_ = VK_NULL_HANDLE;
  in_pass_ = false;
  target_ = nullptr;
  Check(vk.vkResetDescriptorPool(device_.device, slot_->descriptors, 0), "vkResetDescriptorPool");
  Check(vk.vkResetCommandPool(device_.device, slot_->pool, 0), "vkResetCommandPool");
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  Check(vk.vkBeginCommandBuffer(slot_->cmd, &begin), "vkBeginCommandBuffer");
  if (slot_->queries) {
    vk.vkCmdResetQueryPool(slot_->cmd, slot_->queries, 0, 2);
    vk.vkCmdWriteTimestamp(slot_->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot_->queries, 0);
  }
}

void VulkanRenderer::EndFrame() {
  if (slot_->queries) vk.vkCmdWriteTimestamp(slot_->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot_->queries, 1);
  Check(vk.vkEndCommandBuffer(slot_->cmd), "vkEndCommandBuffer");
  Check(vk.vkResetFences(device_.device, 1, &slot_->fence), "vkResetFences");
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &slot_->cmd;
  Check(device_.submit(submit, slot_->fence), "vkQueueSubmit");
  slot_->pending = true;
}

void VulkanRenderer::ReportTimes() {
  if (++stats_.frames < 600) return;
  if (device_.stats) {
    device_.log(false, "renderer, 600 frames: GPU " + std::to_string(stats_.gpu_ms / 600) + " ms, processor " + std::to_string(stats_.record_ms / 600) + " ms, " + std::to_string(stats_.vertex_bytes / 600 >> 10) + " KB of vertices, " +
                           std::to_string(stats_.draws / 600) + " draws, " + std::to_string(stats_.passes / 600) + " passes, repeated pictures " + std::to_string(stats_.repeats) + ", pipelines " + std::to_string(pipelines_.size()) +
                           ", textures " + std::to_string(loaded_.size() + resolved_.size()));
  }
  stats_ = {};
}

bool VulkanRenderer::Record(Call call, const uint8_t* memory, const uint32_t* r) {
  if (failed_.load(std::memory_order_relaxed)) return false;
  try {
    recorder_->Record(call, memory, r);
    return true;
  } catch (const std::exception& e) {
    failed_ = true;
    device_.log(true, std::string("renderer off, recording: ") + e.what());
    return false;
  }
}

VulkanRenderer::Output VulkanRenderer::Render() {
  if (failed_.load(std::memory_order_relaxed)) return {};
  do {
    std::unique_ptr<Frame> frame = recorder_->Next();
    if (!frame) {
      ++stats_.repeats;
      return output_;
    }
    const auto start = std::chrono::steady_clock::now();
    try {
      stats_.vertex_bytes += frame->vertices.used;
      for (const VertexMemory& v : frame->full) stats_.vertex_bytes += v.used;
      BeginFrame(std::move(frame));
      DrawFrame(*slot_->frame);
      EndFrame();
    } catch (const std::exception& e) {
      failed_ = true;
      device_.log(true, std::string("renderer off, drawing: ") + e.what());
      return {};
    }
    stats_.record_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ReportTimes();
  } while (recorder_->waiting() > kMaxWaiting);
  return output_;
}

}  // namespace gw2
