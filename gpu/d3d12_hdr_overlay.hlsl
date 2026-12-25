// Direct3D 12: draws the menu and other overlays into an HDR window, like hdr_overlay.frag.
//   fxc /nologo /T ps_5_1 /E main /O3 /Vn kHdrOverlay /Fh d3d12_hdr_overlay.h d3d12_hdr_overlay.hlsl

Texture2D<float4> source : register(t0);
SamplerState source_sampler : register(s0);
cbuffer Constants : register(b0) {
  float2 coordinate_space_size_inv;
  float white;  // scRGB value of white
};

float4 main(float2 texcoord : TEXCOORD0, float4 tint : COLOR0) : SV_Target {
  float4 color = source.SampleLevel(source_sampler, texcoord, 0.0) * tint;
  return float4(pow(saturate(color.rgb), 2.2) * white, color.a);
}
