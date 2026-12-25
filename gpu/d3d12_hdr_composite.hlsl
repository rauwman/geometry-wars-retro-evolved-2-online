// Direct3D 12: the game's last glow pass (pixel shader FCF4C1A80AEC4B2C) for HDR, the same formulas as hdr_composite.frag,
// which explains them.
//   fxc /nologo /T ps_5_1 /E main /O3 /enable_unbounded_descriptor_tables /Vn kHdrComposite /Fh d3d12_hdr_composite.h d3d12_hdr_composite.hlsl
//
// The bindings are those of the translated shader with bindless resources; PipelineCache checks them before it uses this one.

cbuffer xe_system_cbuffer : register(b0) {
  float4 xe_color_exp_bias : packoffset(c15);
};
cbuffer xe_float_cbuffer : register(b1) {
  float4 c[5];
};
cbuffer xe_fetch_cbuffer : register(b3) {
  uint4 fetch[48];
};
cbuffer xe_descriptor_indices_cbuffer : register(b4) {
  uint4 index[4];
};
SamplerState samplers[] : register(s0);
Texture2DArray<float4> textures[] : register(t0, space1);

float bias(uint w) { return exp2(float(int(w << 13) >> 26)); }
float top(float3 v) { return max(v.r, max(v.g, v.b)); }

float3 background(float2 uv) { return textures[index[0].z].SampleLevel(samplers[index[0].y], float3(uv, 0), 0).rgb; }
float3 foreground(float2 uv) { return textures[index[1].y].SampleLevel(samplers[index[1].x], float3(uv, 0), 0).rgb; }
float3 foreground_glow(float2 uv) { return textures[index[2].x].SampleLevel(samplers[index[1].w], float3(uv, 0), 0).rgb; }
float3 background_glow(float2 uv) { return textures[index[2].w].SampleLevel(samplers[index[2].z], float3(uv, 0), 0).rgb; }

float3 game(float3 b, float3 f) {
  float m = min(top(f), 1.0);
  float k = saturate((1.0 - m) * (1.0 - m) * c[3].x + c[3].y);
  float a = saturate(c[3].z * dot(saturate(f), 1.0));
  return lerp(f + b, f + b * k * k * k, a);
}

// How much foreground glow there is around uv, within 5% of the picture's height.
float glow_around(float2 uv, float scale) {
  const float kReach = 0.05;
  float sum = 0.0, weight = 0.0;
  [unroll] for (int ring = 0; ring < 4; ++ring) {
    float d = (float(ring) + 0.5) / 4.0, w = exp(-2.0 * d * d) * d;
    [unroll] for (int i = 0; i < 8; ++i) {
      float a = 6.2831853 * (float(i) + 0.5 * float(ring & 1)) / 8.0;
      sum += w * min(top(foreground_glow(uv + kReach * d * float2(cos(a) * 9.0 / 16.0, sin(a)))) * scale, 1.0);
      weight += w;
    }
  }
  return sum / weight;
}

float3 blend(float2 uv, float3 b, float3 fs, float3 fg, float scale, float level, float glow_cover) {
  float bright = top(b);
  [branch] if (bright > level) b *= lerp(1.0, level / bright, 1.0 - exp(-4.0 * glow_around(uv, scale)));
  b *= (1.0 - glow_cover * min(top(fg), 1.0)) * (1.0 - min(top(fs), 1.0));
  return b + fs + fg * (1.0 - saturate(b));
}

[earlydepthstencil]
float4 main(float4 i0 : TEXCOORD0, float4 position : SV_Position) : SV_Target {
  float2 uv = i0.xy;
  float glow_scale = bias(fetch[5].y) * c[1].y;
  float3 b = background(uv) * bias(fetch[0].w) * c[0].x + background_glow(uv) * bias(fetch[2].y) * c[0].y;
  float3 fs = foreground(uv) * bias(fetch[3].w) * c[1].x;
  float3 fg = foreground_glow(uv) * glow_scale;
  float3 v;
  // c[3].z is what the game code sets (src/picture.cpp): from 0 up the game's darkening, below 0 Smooth, from -1 down Vivid.
  [branch] if (c[3].z >= 0.0) v = game(b, fs + fg);
  else if (c[3].z > -1.0) v = blend(uv, b, fs, fg, glow_scale, 1.0, 0.4);
  else v = blend(uv, b, fs, fg, glow_scale, 1.5, 0.0);
  return float4(pow(abs(v), c[2].x) * xe_color_exp_bias.x, 0.0);
}
