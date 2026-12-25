// Direct3D 12, emulated graphics: writes what a resolve of a render target and the load of the resolved texture give,
// straight from the render target into the texture: the render target's guest format, the resolve's exponent bias and
// component order, then the rounding of the texture's format. DEST_RGB10A2 or DEST_RGBA16 selects the texture format.
// DEST_FLOAT, for HDR: no rounding, and values above 1 stay.
//   fxc /nologo /T cs_5_1 /E main /O3 /D DEST_RGB10A2 /Vn kResolveRGB10A2 /Fh d3d12_resolve_rgb10a2.h d3d12_resolve.hlsl
//   fxc /nologo /T cs_5_1 /E main /O3 /D DEST_RGBA16 /Vn kResolveRGBA16 /Fh d3d12_resolve_rgba16.h d3d12_resolve.hlsl
//   fxc /nologo /T cs_5_1 /E main /O3 /D DEST_FLOAT /Vn kResolveFloat /Fh d3d12_resolve_float.h d3d12_resolve.hlsl

Texture2D<float4> source : register(t0);
#ifdef DEST_FLOAT
RWTexture2D<float4> dest : register(u0);
#else
RWTexture2D<unorm float4> dest : register(u0);
#endif
#ifdef DEST_RGB10A2
static const float4 kDestScale = float4(1023.0, 1023.0, 1023.0, 3.0);
#else
static const float4 kDestScale = float4(65535.0, 65535.0, 65535.0, 65535.0);
#endif

cbuffer Constants : register(b0) {
  uint2 size;         // of the texture, in host pixels
  uint2 fill;         // the first columns and rows, replaced with the ones after them
  float exponent_factor;
  uint flags;         // 1: swap red and blue. 2: the render target is 7e3 floating point, not unorm10.
};

// 7e3 floating point with the rounding of the render target dump, as a float.
float Quantize7e3(float value) {
  uint f32 = asuint(value > 0.0 ? min(value, 31.875) : 0.0);
  uint biased = f32 < 0x3E800000u ? ((f32 & 0x7FFFFFu) | 0x800000u) >> min(125u - (f32 >> 23u), 24u) : f32 - (124u << 23u);
  uint f10 = ((biased + 0x7FFFu + ((biased >> 16u) & 1u)) >> 16u) & 0x3FFu;
  uint exponent = f10 >> 7u;
  float mantissa = float(f10 & 0x7Fu);
  return exponent == 0u ? mantissa * (1.0 / 512.0) : (128.0 + mantissa) * asfloat((exponent + 117u) << 23u);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  [branch] if (any(id.xy >= size)) return;
  float4 color = source[max(id.xy, fill)];
#ifdef DEST_FLOAT
  color = float4(max(color.rgb, 0.0), saturate(color.a));
  if (flags & 2u) color.rgb = min(color.rgb, 31.875);
  if (flags & 1u) color = color.bgra;
  dest[id.xy] = color * exponent_factor;
#else
  [branch] if (flags & 2u) {
    color.rgb = float3(Quantize7e3(color.r), Quantize7e3(color.g), Quantize7e3(color.b));
    color.a = floor((color.a > 0.0 ? min(color.a, 1.0) : 0.0) * 3.0 + 0.5) * (1.0 / 3.0);
  }
  if (flags & 1u) color = color.bgra;
  color = saturate(color * exponent_factor);
  dest[id.xy] = floor(color * kDestScale + 0.5) / kDestScale;
#endif
}
