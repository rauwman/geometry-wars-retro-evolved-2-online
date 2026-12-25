#include "frame_recorder.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

#define XXH_INLINE_ALL
#include <xxhash.h>

namespace gw2 {
namespace {

constexpr size_t kMaxQueue = 64;                 // frames that may wait for the presenting thread
constexpr uint64_t kMaxVertexBytes = 64u << 20;  // of one frame

// Where the library's device object keeps what we need. The registers are copies in the console's own format.
namespace device {
constexpr uint32_t kTextureSlots = 1152;     // 6 words each
constexpr uint32_t kVertexStream = kTextureSlots + 95 * 8;  // 2 words: address, size
constexpr uint32_t kVertexConstants = 1920;  // c0, 4 floats each
constexpr uint32_t kPixelConstants = 6016;
constexpr uint32_t kColorMask = 10460;       // RB_COLOR_MASK
constexpr uint32_t kViewport = 10504;        // PA_CL_VPORT: x scale, x offset, y scale, y offset
constexpr uint32_t kDepthControl = 10548;    // RB_DEPTHCONTROL
constexpr uint32_t kBlendControl = 10552;    // RB_BLENDCONTROL
constexpr uint32_t kColorControl = 10556;    // RB_COLORCONTROL
constexpr uint32_t kClipControl = 10564;     // PA_CL_CLIP_CNTL
constexpr uint32_t kCullMode = 10568;        // PA_SU_SC_MODE_CNTL
constexpr uint32_t kPositionFormat = 10572;  // PA_CL_VTE_CNTL
constexpr uint32_t kPointSize = 10596;       // PA_SU_POINT_SIZE
constexpr uint32_t kPixelCenter = 10688;     // PA_SU_VTX_CNTL
constexpr uint32_t kIndexBuffer = 12436, kTarget = 12440, kPixelShader = 12692, kVertexShader = 12696;
}  // namespace device

enum Primitive : uint32_t { kPoints = 1, kRectangles = 8, kQuads = 13 };

// The game's shaders by the hash of their microcode. It loads six more that it never draws with.
template <typename T>
struct KnownShader {
  uint64_t hash;
  T shader;
  uint8_t textures = 0;
};
constexpr KnownShader<VertexShader> kVertexShaders[] = {
    {0xEBBF3F851FAAECDC, VertexShader::kPass},     {0xAA794C98491704E3, VertexShader::kSprite},
    {0x7D9796B07863B4EB, VertexShader::kSprite},   {0x0EBD9D4A6860B61C, VertexShader::kBentSprite},
    {0x2DF4F0EE87CE1B93, VertexShader::kLine},     {0x805D1C6EAF91C26B, VertexShader::kBentLine},
    {0x9F384265490B45DC, VertexShader::kBentLine}, {0x4C419FD5A560C399, VertexShader::kGrid},
    {0x79CE87CA146B7E26, VertexShader::kGlow},     {0x9F15594F4555597B, VertexShader::kBackdrop},
    {0xA8E716EE339A3611, VertexShader::kPoint},
};
constexpr KnownShader<PixelShader> kPixelShaders[] = {
    {0x02758B8CCB028F46, PixelShader::kDarken, 0},     {0x138D82BC28F866CC, PixelShader::kCopy, 1},
    {0xEC9B52789DD888F2, PixelShader::kTint, 1},       {0x0635A0D64188B1C0, PixelShader::kTintSquared, 1},
    {0xB1ACD51C2A0241A7, PixelShader::kLine, 0},       {0x186FA9BCC142D970, PixelShader::kLineFading, 0},
    {0x431B86FAC3C7F40C, PixelShader::kLineBright, 0}, {0x8CAFA3CCC54F7621, PixelShader::kPoint, 1},
    {0x96B5467938D0E440, PixelShader::kGlow, 1},       {0xA2DC4446D15940FF, PixelShader::kBackdrop, 1},
    {0x36468F797F8B1B3E, PixelShader::kShrink, 1},     {0xDE5BF8EAC2BA4F76, PixelShader::kBlurX, 1},
    {0x6C3E18760D03E7E4, PixelShader::kBlurY, 1},      {0xC95B310CB697100D, PixelShader::kMix2, 2},
    {0x2CFFCFE5EAE45FC6, PixelShader::kMix5, 5},       {0xF02ECCCFEDB275C1, PixelShader::kMix6, 6},
    {0xFCF4C1A80AEC4B2C, PixelShader::kComposite, 4},
};

[[noreturn]] void Fail(const std::string& what) { throw std::runtime_error(what); }

uint32_t Swap(uint32_t v) { return std::byteswap(v); }

uint32_t Word(const uint8_t* memory, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, memory + address, 4);
  return Swap(v);
}

float Float(const uint8_t* memory, uint32_t address) { return std::bit_cast<float>(Word(memory, address)); }

// The game's pointers into physical memory, seen through the uncached mirror at 0xA0000000. The range from 0xE0000000 is
// one page off on the console.
uint32_t Physical(uint32_t address) { return (address & 0x1FFFFFFF) + (address >= 0xE0000000u ? 0x1000 : 0); }
const uint8_t* PhysicalPointer(const uint8_t* memory, uint32_t address) { return memory + 0xA0000000u + (address & 0x1FFFFFFF); }

// Shader objects hold a container that says where in physical memory the microcode is.
uint64_t ShaderHash(const uint8_t* memory, uint32_t object, bool pixel) {
  if (!object || (Word(memory, object) & 0xF) != (pixel ? 7u : 6u)) Fail("shader object");
  const uint32_t container = object + (pixel ? 0x28 : 0x368);
  if (Word(memory, container) >> 8 != 0x102A11) Fail("shader container");
  const uint32_t block = container + Word(memory, container + 24);
  const uint32_t skip = Word(memory, block), bytes = Word(memory, block + 4);
  if (bytes < 12 || bytes > 0x10000 || skip > 0x10000) Fail("shader size");
  return XXH3_64bits(PhysicalPointer(memory, Physical(Word(memory, object + (pixel ? 0x18 : 0x20)))) + skip, bytes);
}

template <typename T, size_t N>
const KnownShader<T>* Find(const KnownShader<T> (&list)[N], uint64_t hash) {
  const auto* const at = std::find_if(std::begin(list), std::end(list), [&](const auto& s) { return s.hash == hash; });
  return at == std::end(list) ? nullptr : at;
}

Surface ReadSurface(const uint8_t* memory, uint32_t device) {
  const uint32_t object = Word(memory, device + device::kTarget);
  if (!object || (Word(memory, object) & 0xF) != 4) Fail("render target");
  const uint32_t info = Word(memory, object + 0x18), color = Word(memory, object + 0x1C), size = Word(memory, object + 0x24);
  if (info >> 16 & 3) Fail("multisampled target");
  const uint32_t format = color >> 16 & 0xF;
  if (format != 2 && format != 3 && format != 10 && format != 12) Fail("target format " + std::to_string(format));
  Surface s;
  s.width = info & 0x3FFF;
  s.height = uint16_t(((size & 0xFFFF) >> 3) + 1);
  s.visible_width = uint16_t((size >> 18) + 1);
  s.is_float = format == 3 || format == 12;  // 10 and 12: the same formats, only blended with more bits on the console
  return s;
}

// The six words of a texture as the graphics chip reads them.
Texture DecodeTexture(const uint8_t* memory, uint32_t address) {
  uint32_t w[4];
  for (uint32_t i = 0; i < 4; ++i) w[i] = Word(memory, address + i * 4);
  if ((w[0] & 3) != 2) Fail("texture missing");
  if (w[0] >> 2 & 0xFF) Fail("signed or gamma texture");
  Texture t;
  t.address = w[1] & 0x1FFFF000u;
  t.width = uint16_t((w[2] & 0x1FFF) + 1);
  t.height = uint16_t((w[2] >> 13 & 0x1FFF) + 1);
  t.pitch = uint16_t((w[0] >> 22 & 0x1FF) * 32);
  t.tiled = w[0] >> 31;
  t.endian = w[1] >> 6 & 3;
  switch (w[1] & 63) {
    case 2: t.format = TextureFormat::k8; break;
    case 6: t.format = TextureFormat::k8888; break;
    case 7: case 54: t.format = TextureFormat::k2101010; break;
    case 26: t.format = TextureFormat::k16161616; break;
    default: Fail("texture format " + std::to_string(w[1] & 63));
  }
  const uint32_t wrap = w[0] >> 10 & 7;
  t.wrap = wrap == 0 ? Wrap::kRepeat : wrap == 6 ? Wrap::kBorder : Wrap::kEdge;
  t.linear = (w[3] >> 19 & 3) == 1;
  t.swizzle = w[3] >> 1 & 0xFFF;
  t.scale = std::ldexp(1.0f, int32_t(w[3] << 13) >> 26);
  return t;
}

// The console stores textures in tiles of 32x32 texels, and these in smaller ones, spread over its memory banks.
uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitch, uint32_t log2_bytes) {
  const uint32_t tile = (x / 32 + y / 32 * ((pitch + 31) / 32)) << (log2_bytes + 7);
  const uint32_t inside = (x % 8 + (y & 14) * 4) << log2_bytes;
  const uint32_t offset = tile + ((inside & ~15u) << 1) + (inside & 15) + ((y & 1) << 4);
  return ((offset & ~511u) << 3) + ((y & 16) << 7) + ((offset & 448) << 2) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 63);
}

}  // namespace

bool ReadTexture(const uint8_t* memory, const Texture& t, uint64_t& hash, std::vector<uint8_t>& texels) {
  const uint32_t bytes = t.format == TextureFormat::k8 ? 1 : t.format == TextureFormat::k16161616 ? 8 : 4;
  const uint32_t log2 = uint32_t(std::countr_zero(bytes));
  const uint32_t row = (t.pitch * bytes + 255) & ~255u;  // of a texture that is not tiled
  const size_t size = t.tiled ? size_t(t.pitch) * ((t.height + 31u) & ~31u) * bytes : size_t(row) * t.height;
  if (t.address + size > 0x20000000u) Fail("texture address");
  const uint8_t* const source = PhysicalPointer(memory, t.address);
  const uint64_t now = XXH3_64bits(source, size) | 1;
  if (now == hash) return false;
  hash = now;
  const uint32_t swap = bytes == 1 ? 0 : t.endian == 1 ? 1 : t.endian == 2 ? 3 : 0;  // two or four bytes the other way round
  texels.assign(size_t(t.width) * t.height * bytes, 0);
  uint8_t* out = texels.data();
  for (uint32_t y = 0; y < t.height; ++y) {
    for (uint32_t x = 0; x < t.width; ++x, out += bytes) {
      const size_t from = t.tiled ? TiledOffset(x, y, t.pitch, log2) : size_t(y) * row + x * bytes;
      if (from + bytes > size) continue;
      for (uint32_t i = 0; i < bytes; ++i) out[i] = source[from + (i ^ swap)];
    }
  }
  return true;
}

FrameRecorder::FrameRecorder(std::function<VertexMemory(uint64_t)> make, std::function<void(const std::string&)> log)
    : make_(std::move(make)), log_(std::move(log)) {}

void FrameRecorder::LogOnce(const std::string& text) {
  if (logged_.insert(text).second) log_(text);
}

std::unique_ptr<Frame> FrameRecorder::Next() {
  std::lock_guard lock(mutex_);
  if (queue_.empty()) return nullptr;
  std::unique_ptr<Frame> frame = std::move(queue_.front());
  queue_.erase(queue_.begin());
  return frame;
}

size_t FrameRecorder::waiting() {
  std::lock_guard lock(mutex_);
  return queue_.size();
}

void FrameRecorder::Recycle(std::unique_ptr<Frame> frame) {
  frame->Clear();
  std::lock_guard lock(mutex_);
  free_.push_back(std::move(frame));
}

void FrameRecorder::Release(const std::function<void(VertexMemory&)>& free) {
  for (auto* frames : {&queue_, &free_}) {
    for (auto& frame : *frames) {
      free(frame->vertices);
      for (VertexMemory& v : frame->full) free(v);
    }
    frames->clear();
  }
  free(frame_->vertices);
  for (VertexMemory& v : frame_->full) free(v);
}

// Several megabytes per frame go through here. The compiler only takes many words at once when it knows that the two do not
// overlap.
static void CopySwapped(const uint32_t* __restrict from, uint32_t* __restrict to, size_t words) {
  for (size_t i = 0; i < words; ++i) to[i] = Swap(from[i]);
}

// Copies vertices with the bytes the other way round. A pass is one rectangle given by three corners in pixels: it gets
// its fourth corner and clip space coordinates, so that it draws like everything else.
void FrameRecorder::AddVertices(const uint8_t* source, uint32_t bytes, Op& op) {
  VertexMemory& v = frame_->vertices;
  const bool pass = op.draw.vertex == VertexShader::kPass;
  const uint64_t room = pass ? op.draw.count * 64ull : bytes;
  uint64_t at = (v.used + 15) & ~uint64_t(15);
  if (at + room > kMaxVertexBytes) Fail("vertex data of one frame");
  if (at + room > v.size) {
    // What is there stays where it is: this may be memory of the graphics card, and reading that takes 20 ms per megabyte.
    const uint64_t larger = std::max(v.size * 2, room);
    if (v.data) frame_->full.push_back(v);
    v = {};
    v = make_(larger);
    at = 0;
  }
  op.draw.memory = uint32_t(frame_->full.size());
  op.draw.vertices = uint32_t(at);
  v.used = at + room;
  if (!pass) {
    CopySwapped(reinterpret_cast<const uint32_t*>(source), reinterpret_cast<uint32_t*>(v.data + at), bytes / 4);
    return;
  }
  struct Corner {
    float x, y, u, v;
    float Distance(const Corner& o) const { return (x - o.x) * (x - o.x) + (y - o.y) * (y - o.y); }
  };
  for (uint32_t i = 0; i < op.draw.count; ++i) {
    Corner c[3];
    for (uint32_t k = 0; k < 12; ++k) reinterpret_cast<float*>(c)[k] = Float(source, i * 48 + k * 4);
    // The corner across from the longest side is the one with the right angle; the missing one is on its other side.
    const float side[3] = {c[1].Distance(c[2]), c[2].Distance(c[0]), c[0].Distance(c[1])};
    const uint32_t right = uint32_t(std::max_element(side, side + 3) - side);
    const Corner &a = c[(right + 1) % 3], &b = c[(right + 2) % 3], &r = c[right];
    Corner out[4] = {r, a, {a.x + b.x - r.x, a.y + b.y - r.y, a.u + b.u - r.u, a.v + b.v - r.v}, b};
    for (Corner& o : out) {
      o.x = o.x * 2.0f / float(op.surface.visible_width) - 1.0f;
      o.y = o.y * 2.0f / float(op.surface.height) - 1.0f;
    }
    std::memcpy(v.data + at + i * 64, out, sizeof out);
  }
}

// The game writes the vertices after BeginVertices returned; they are there when it makes its next call.
void FrameRecorder::FinishInline(const uint8_t* memory) {
  if (!inline_.open) return;
  inline_.open = false;
  if (!inline_.draws) return;
  if (inline_.address) {
    AddVertices(PhysicalPointer(memory, inline_.address), inline_.bytes, frame_->ops.back());
  } else {  // the call failed, nothing to draw
    frame_->ops.pop_back();
  }
}

bool FrameRecorder::ReadShaders(const uint8_t* memory, uint32_t device, Draw& draw) {
  const uint64_t vertex = ShaderHash(memory, Word(memory, device + device::kVertexShader), false);
  const uint64_t pixel = ShaderHash(memory, Word(memory, device + device::kPixelShader), true);
  const auto* const vs = Find(kVertexShaders, vertex);
  const auto* const ps = Find(kPixelShaders, pixel);
  if (!vs || !ps) {
    LogOnce("renderer: unknown shaders " + std::to_string(vertex) + " and " + std::to_string(pixel) + ", not drawn");
    return false;
  }
  draw.vertex = vs->shader;
  draw.pixel = ps->shader;
  draw.textures = ps->textures;
  return true;
}

void FrameRecorder::ReadConstants(const uint8_t* memory, uint32_t device, const Surface& surface, Draw& draw) {
  const float half = Word(memory, device + device::kPixelCenter) & 1 ? 0.0f : 0.5f;  // the middle of a pixel is at 0 or at 0.5
  if (draw.vertex == VertexShader::kPass) {
    if (half != 0.0f) LogOnce("renderer: pass between the pixels");
    for (uint32_t i = 0; i < 16; ++i) draw.constants[i] = Float(memory, device + device::kPixelConstants + i * 4);
    return;
  }
  float row[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  if (draw.vertex != VertexShader::kGrid) {  // which gives clip space itself
    for (uint32_t i = 0; i < 16; ++i) row[i / 4][i % 4] = Float(memory, device + device::kVertexConstants + i * 4);
  }
  // From what the game's shader gives to pixels, and from pixels to clip space with y down.
  const bool pixels = !(Word(memory, device + device::kPositionFormat) & 1);
  const float size[2] = {float(surface.visible_width), float(surface.height)};
  for (uint32_t axis = 0; axis < 2; ++axis) {
    const float scale = pixels ? 1.0f : Float(memory, device + device::kViewport + axis * 8);
    const float offset = (pixels ? 0.0f : Float(memory, device + device::kViewport + axis * 8 + 4)) + half;
    for (uint32_t i = 0; i < 4; ++i) row[axis][i] = row[axis][i] * (scale * 2.0f / size[axis]) + row[3][i] * (offset * 2.0f / size[axis] - 1.0f);
  }
  if (pixels) std::fill(row[2], row[2] + 4, 0.0f);  // no depth and nothing cut off by it
  std::memcpy(draw.constants.data(), row, sizeof row);
}

void FrameRecorder::RecordDraw(Call call, const uint8_t* memory, const uint32_t* r) {
  const uint32_t device = r[0], primitive = r[1];
  Op op;
  op.type = Op::Type::kDraw;
  op.surface = ReadSurface(memory, device);
  Draw& draw = op.draw;
  if (!ReadShaders(memory, device, draw)) return;
  const bool pass = draw.vertex == VertexShader::kPass, points = draw.vertex == VertexShader::kPoint;
  if (primitive != (pass ? kRectangles : points ? kPoints : kQuads)) Fail("primitive " + std::to_string(primitive));

  // What the game never uses is told, so that a screen that needs it is noticed.
  const uint32_t clip = Word(memory, device + device::kClipControl);
  if (Word(memory, device + device::kDepthControl) & 3) LogOnce("renderer: depth or stencil test left out");
  if (Word(memory, device + device::kCullMode) & 3) LogOnce("renderer: culling left out");
  if (!(clip >> 16 & 1) && (clip & 63)) LogOnce("renderer: clip planes left out");
  if ((Word(memory, device + device::kColorControl) & 0x18) != 0) LogOnce("renderer: alpha test left out");
  if ((Word(memory, device + device::kColorMask) & 15) != 15) LogOnce("renderer: colour mask left out");
  switch (const uint32_t blend = Word(memory, device + device::kBlendControl) & 0x1FFF1FFF) {
    case 0x00010001: draw.blend = Blend::kReplace; break;
    case 0x01010101: draw.blend = Blend::kAdd; break;
    case 0x01000741: draw.blend = Blend::kDarken; break;
    default:
      LogOnce("renderer: unknown blending " + std::to_string(blend));
      draw.blend = Blend::kAdd;
  }

  ReadConstants(memory, device, op.surface, draw);
  if (points) draw.point_size = float(Word(memory, device + device::kPointSize) & 0xFFFF) / 8.0f;
  draw.first_texture = uint32_t(frame_->textures.size());
  for (uint32_t i = 0; i < draw.textures; ++i) frame_->textures.push_back(DecodeTexture(memory, device + device::kTextureSlots + i * 24));

  const uint32_t stride = kVertexLayouts[size_t(draw.vertex)].stride, corners = pass ? 3 : points ? 1 : 4;
  if (call == Call::kBegin) {  // (device, primitive, count, stride)
    draw.count = r[2] / corners;
    if (draw.count && r[3] != stride) Fail("vertex size " + std::to_string(r[3]));
    if (draw.count) frame_->ops.push_back(op);
    inline_ = {true, draw.count != 0, 0, draw.count * corners * stride};
    return;
  }
  const uint32_t stream = Word(memory, device + device::kVertexStream), size = Word(memory, device + device::kVertexStream + 4) & 0x3FFFFFC;
  const uint8_t* const vertices = PhysicalPointer(memory, stream & 0x1FFFFFFC);
  if (call == Call::kDrawIndexed) {  // (device, primitive, base vertex, first index, count)
    if (corners != 4) Fail("indices without quads");
    const uint32_t object = Word(memory, device + device::kIndexBuffer);
    if (!object || (Word(memory, object) & 0xF) != 2) Fail("index buffer");
    if (Word(memory, object) >> 31) Fail("32 bit indices");
    draw.base = r[2];
    draw.count = r[4] / 4;
    if (!draw.count) return;
    const uint8_t* const source = PhysicalPointer(memory, Physical(Word(memory, object + 0x18)) + r[3] * 2);
    draw.indices = XXH3_64bits(source, draw.count * 8) | 1;
    if (known_indices_.insert(draw.indices).second) {
      IndexList list{draw.indices, std::vector<uint16_t>(draw.count * 4)};
      for (size_t i = 0; i < list.corners.size(); ++i) list.corners[i] = uint16_t(source[i * 2] << 8 | source[i * 2 + 1]);
      frame_->indices.push_back(std::move(list));
    }
    AddVertices(vertices, size, op);
  } else {  // (device, primitive, first vertex, count)
    draw.count = r[3] / corners;
    const uint64_t first = uint64_t(r[2]) * stride, bytes = uint64_t(draw.count) * corners * stride;
    if (first + bytes > size) LogOnce("renderer: vertices outside the buffer, not drawn");
    if (!draw.count || first + bytes > size) return;
    AddVertices(vertices + first, uint32_t(bytes), op);
  }
  frame_->ops.push_back(op);
}

void FrameRecorder::Record(Call call, const uint8_t* memory, const uint32_t* r) {
  memory_.store(memory, std::memory_order_release);
  if (call == Call::kBeginReturn) {
    inline_.address = r[0];
    return;
  }
  FinishInline(memory);
  const uint32_t device = r[0];
  Op op;
  switch (call) {
    case Call::kClear:  // (device, rectangles, .., flags, colour)
      if (r[1]) Fail("clear of rectangles");
      if (!(r[3] & 1)) return;  // depth and stencil are never used
      op.type = Op::Type::kClear;
      op.surface = ReadSurface(memory, device);
      for (int i = 0; i < 4; ++i) op.clear_color[i] = float(r[4] >> (i == 3 ? 24 : 16 - i * 8) & 255) / 255.0f;
      frame_->ops.push_back(op);
      return;
    case Call::kResolve:  // (device, flags, source part, texture, place in it)
      if (r[2] || r[4]) Fail("resolve of a part");
      if (r[1] & 0x03FFFFFF) Fail("resolve flags " + std::to_string(r[1]));
      op.type = Op::Type::kResolve;
      op.surface = ReadSurface(memory, device);
      op.texture = DecodeTexture(memory, r[3] + 0x1C);
      op.texture.scale = std::ldexp(1.0f, int32_t(r[1]) >> 26);
      frame_->ops.push_back(op);
      return;
    case Call::kPresent: {  // the target goes to the display, the frame is complete
      op.type = Op::Type::kPresent;
      op.surface = ReadSurface(memory, device);
      frame_->ops.push_back(op);
      std::lock_guard lock(mutex_);
      if (queue_.size() >= kMaxQueue) Fail("nobody presents the frames");
      queue_.push_back(std::move(frame_));
      if (free_.empty()) {
        frame_ = std::make_unique<Frame>();
      } else {
        frame_ = std::move(free_.back());
        free_.pop_back();
      }
      return;
    }
    default: RecordDraw(call, memory, r);
  }
}

}  // namespace gw2
