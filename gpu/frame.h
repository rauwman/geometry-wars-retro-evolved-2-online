// frame.h: one picture of the game as a plain list of what to draw. frame_recorder.h fills it from the calls of the game,
// a renderer (vulkan_renderer.h) draws it. Nothing in here knows a graphics library or the console's registers.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace gw2 {

// The game has few shaders, and each does one thing. gpu/shaders/ holds ours, under the same names.
enum class VertexShader : uint8_t { kPass, kSprite, kBentSprite, kLine, kBentLine, kGrid, kGlow, kBackdrop, kPoint, kCount };
enum class PixelShader : uint8_t {
  kDarken, kCopy, kTint, kTintSquared, kLine, kLineFading, kLineBright, kPoint, kGlow, kBackdrop,  // geometry
  kShrink, kBlurX, kBlurY, kMix2, kMix5, kMix6, kComposite,                                       // full screen passes
  kCount
};
enum class Blend : uint8_t { kReplace, kAdd, kDarken };  // kDarken: the smaller of both colours, alpha stays

// What a vertex looks like: floats from each offset on. Only points move on per point instead of per vertex.
struct VertexLayout {
  uint8_t stride, attributes;
  struct {
    uint8_t offset, floats;
  } attribute[3];
};
inline constexpr VertexLayout kVertexLayouts[size_t(VertexShader::kCount)] = {
    {16, 2, {{0, 2}, {8, 2}}},           // kPass: position, texture coordinate
    {28, 3, {{0, 2}, {8, 2}, {16, 3}}},  // kSprite: position, texture coordinate, colour
    {28, 3, {{0, 2}, {8, 2}, {16, 3}}},  // kBentSprite
    {32, 2, {{0, 4}, {16, 4}}},          // kLine: position and place across the line, colour
    {32, 2, {{0, 4}, {16, 4}}},          // kBentLine
    {28, 2, {{0, 2}, {12, 2}}},          // kGrid: push of the waves, place on the screen
    {28, 2, {{0, 3}, {12, 4}}},          // kGlow: position, numbers for the pixel shader
    {28, 2, {{0, 3}, {12, 4}}},          // kBackdrop
    {24, 2, {{0, 3}, {12, 3}}},          // kPoint: position, colour
};

// The combinations the game draws. A renderer prepares them at the start, so nothing stutters when one comes up first.
struct ShaderPair {
  VertexShader vertex;
  PixelShader pixel;
  Blend blend;
};
inline constexpr ShaderPair kShaderPairs[] = {
    {VertexShader::kSprite, PixelShader::kTint, Blend::kAdd},
    {VertexShader::kSprite, PixelShader::kTintSquared, Blend::kAdd},
    {VertexShader::kBentSprite, PixelShader::kTintSquared, Blend::kAdd},
    {VertexShader::kLine, PixelShader::kLine, Blend::kAdd},
    {VertexShader::kLine, PixelShader::kLineFading, Blend::kAdd},
    {VertexShader::kLine, PixelShader::kLineBright, Blend::kAdd},
    {VertexShader::kBentLine, PixelShader::kLine, Blend::kAdd},
    {VertexShader::kBentLine, PixelShader::kLineFading, Blend::kAdd},
    {VertexShader::kBentLine, PixelShader::kDarken, Blend::kDarken},
    {VertexShader::kGrid, PixelShader::kCopy, Blend::kReplace},
    {VertexShader::kGlow, PixelShader::kGlow, Blend::kAdd},
    {VertexShader::kBackdrop, PixelShader::kBackdrop, Blend::kAdd},
    {VertexShader::kPoint, PixelShader::kPoint, Blend::kAdd},
    {VertexShader::kPass, PixelShader::kShrink, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kBlurX, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kBlurY, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kMix2, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kMix5, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kMix6, Blend::kReplace},
    {VertexShader::kPass, PixelShader::kComposite, Blend::kReplace},
};

// A target. They have no address: the game reuses the same memory for all of them and copies the content out.
struct Surface {
  uint16_t width = 0, height = 0;  // width: rounded up to a multiple of 80
  uint16_t visible_width = 0;
  bool is_float = false;           // the last one, which goes to the display, is not
};

enum class TextureFormat : uint8_t { k8, k8888, k2101010, k16161616 };
enum class Wrap : uint8_t { kRepeat, kEdge, kBorder };  // kBorder: black outside

struct Texture {
  uint32_t address = 0;  // in the game's memory, tells textures apart
  uint16_t width = 0, height = 0, pitch = 0;
  TextureFormat format{};
  uint8_t endian = 0;
  bool tiled = false;
  bool linear = true;
  Wrap wrap{};
  uint16_t swizzle = 0;  // three bits per channel: 0 to 3 red to alpha, 4 zero, 5 one
  float scale = 1.0f;    // what the shader multiplies the texels with
};

struct Draw {
  VertexShader vertex{};
  PixelShader pixel{};
  Blend blend{};
  uint8_t textures = 0;
  uint32_t first_texture = 0;  // in Frame::textures
  uint32_t vertices = 0;       // offset in the memory below
  uint32_t memory = 0;         // which one of Frame::full, or its size: Frame::vertices
  uint32_t count = 0;          // quads of four corners, or points
  uint32_t base = 0;           // indexed: added to every index
  uint64_t indices = 0;        // key of the index list, 0: none
  float point_size = 0;        // in pixels of the game
  // Geometry: the matrix, by rows, from the game's space to clip space with y down. Passes: the constants c0 to c3.
  std::array<float, 16> constants{};
};

struct Op {
  enum class Type : uint8_t { kDraw, kClear, kResolve, kPresent } type{};
  Surface surface;
  Draw draw;
  std::array<float, 4> clear_color{};
  Texture texture;      // kResolve: where the target is copied to, times texture.scale
};

struct IndexList {
  uint64_t key;
  std::vector<uint16_t> corners;  // four per quad
};

// Memory for vertices that belongs to the renderer, so that the recorder writes where the graphics chip reads.
struct VertexMemory {
  uint8_t* data = nullptr;
  uint64_t size = 0, used = 0;
  uint64_t handle = 0, owner = 0;  // the renderer's own: buffer and memory
};

struct Frame {
  std::vector<Op> ops;
  std::vector<Texture> textures;
  std::vector<IndexList> indices;  // the ones no earlier frame had
  VertexMemory vertices;           // the one that is being filled
  std::vector<VertexMemory> full;  // smaller ones that were full before
  void Clear() {
    ops.clear();
    textures.clear();
    indices.clear();
    vertices.used = 0;
  }
};

}  // namespace gw2
