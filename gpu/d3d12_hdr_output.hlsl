// Direct3D 12: makes the scRGB guest output from the picture of the game, the same as kHdrShader in the Vulkan
// command_processor.cpp.
//   fxc /nologo /T cs_5_1 /E main /O3 /Vn kHdrOutput /Fh d3d12_hdr_output.h d3d12_hdr_output.hlsl

RWTexture2D<float4> dest : register(u0);
Texture2D<float4> source : register(t1);
cbuffer Constants : register(b0) {  // gw2::HdrConstants
  uint2 size;
  float paper_white;
  float peak;
  float strength;
  float saturation;
  uint gamma_space;
};

// White is where the picture stops being as it is without HDR. The light above it is bent more the closer it comes to
// the peak, which it never reaches.
float3 bend(float3 light) {
  float room = max(peak - paper_white, 1e-4);
  float3 above = max(light - paper_white, 0.0) / room;
  return min(light, paper_white) + room * above * pow(1.0 + pow(above, 1.6), -0.625);
}

float brightest(float3 light) { return max(max(light.r, light.g), max(light.b, 1e-6)); }

[numthreads(16, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= size.x || id.y >= size.y) return;
  float3 color = max(source[id.xy].rgb, 0.0);
  color += (strength - 1.0) * max(color - 1.0, 0.0);
  float3 light = paper_white * pow(color, 2.2);
  float3 bent = bend(light);  // each color for itself, so very bright light turns white
  float3 colorful = light * (brightest(bent) / brightest(light));
  float3 result = lerp(bent, colorful, saturation);
  dest[id.xy] = float4(gamma_space ? pow(result, 1.0 / 2.2) : result, 1.0);
}
