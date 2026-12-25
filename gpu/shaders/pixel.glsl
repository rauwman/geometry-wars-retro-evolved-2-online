#version 460
#extension GL_GOOGLE_include_directive : require
// The game's pixel shaders, one per macro. gpu/compile.py turns this file into shaders.h. COMPOSITE is in composite.glsl.
#include "block.glsl"

layout(location = 0) in vec4 v0;
layout(location = 1) in vec4 v1;
layout(location = 0) out vec4 o;
layout(binding = 0) uniform sampler2D t0;
layout(binding = 1) uniform sampler2D t1;
layout(binding = 2) uniform sampler2D t2;
layout(binding = 3) uniform sampler2D t3;
layout(binding = 4) uniform sampler2D t4;
layout(binding = 5) uniform sampler2D t5;

vec4 Texel(vec2 uv) { return texture(t0, uv) * scale0.x; }
float Cube(float v) { return v * v * v; }
// Bright in the middle of a line and dark at its sides.
float LineShape() {
  float f = 1.0 - abs(v1.x);
  return f * f * f * f;
}

void main() {
#if defined(DARKEN)
  o = vec4(0.125, 0.125, 0.125, 0.5);
#elif defined(COPY)
  o = Texel(v0.xy);
#elif defined(TINT)
  o = Texel(v0.xy) * v1;
#elif defined(TINT_SQUARED)
  vec4 t = Texel(v0.xy);
  o = t * t * v1;
#elif defined(LINE)
  o = v0 * LineShape();
#elif defined(LINE_FADING)  // the alpha of the vertices fades it out quickly
  float a = Cube(v0.a);
  o = vec4(v0.rgb * (LineShape() * a * a), 1.0);
#elif defined(LINE_BRIGHT)
  o = v0 * (4.0 * (2.0 - v0.a * v0.a) * LineShape());
#elif defined(POINT)
  o = Texel(v1.xy) * v0;
#elif defined(GLOW)  // a wide cross of 13 texels
  vec4 sum = Texel(v0.xy);
  for (int i = -5; i <= 5; i += 2) {
    sum += Texel(v0.xy + vec2(0.05 * i, 0.0)) + Texel(v0.xy + vec2(0.0, 0.05 * i));
  }
  o = max(sum - 0.05, 0.0) * (0.5 * clamp(1.0 - 2.0 * abs(v0.w), 0.0, 1.0));
#elif defined(BACKDROP)
  vec4 t = Texel(v0.xy) * v0.z;
  o = min(t * t, 16.0) * Cube(clamp(1.0 - abs(v0.w), 0.0, 1.0));

  // Passes from here on.
#elif defined(SHRINK)  // to half the size: the texel and its four diagonal neighbours
  vec2 d = vec2(step_.x, -step_.y);
  o = (Texel(v0.xy) + Texel(v0.xy + step_) + Texel(v0.xy - step_) + Texel(v0.xy + d) + Texel(v0.xy - d)) * 0.2;
#elif defined(BLUR_X) || defined(BLUR_Y)  // 15 texels in a row, the weights from the middle outwards
#ifdef BLUR_X
  vec2 d = vec2(step_.x, 0.0);
#else
  vec2 d = vec2(0.0, step_.y);
#endif
  o = Texel(v0.xy) * m[0][0];
  for (int i = 1; i < 8; ++i) o += (Texel(v0.xy + d * i) + Texel(v0.xy - d * i)) * m[i >> 2][i & 3];
#elif defined(MIX_2)
  o = Texel(v0.xy) * m[0].x + texture(t1, v0.xy) * (scale0.y * m[0].y);
#elif defined(MIX_5) || defined(MIX_6)  // the glow from all its sizes
  o = Texel(v0.xy) * m[0].x + texture(t1, v0.xy) * (scale0.y * m[0].y) + texture(t2, v0.xy) * (scale0.z * m[0].z) +
      texture(t3, v0.xy) * (scale0.w * m[1].x) + texture(t4, v0.xy) * (scale1.x * m[1].y);
#ifdef MIX_6
  o += texture(t5, v0.xy) * (scale1.y * m[1].z);
#endif
#endif
}
