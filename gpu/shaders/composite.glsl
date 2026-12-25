#version 460
#extension GL_GOOGLE_include_directive : require
// The last pass: puts the background, the foreground and the glow of both together.
//
// The game takes the background away behind the glow around a line, not only behind the line. Without HDR most of that is
// cut off at white. With HDR it shows as a dark rim, and lines close together get one dark patch. game.hdr_blending
// chooses the formula through c3.z: from 0 up it is the game's darkening, below 0 it is the new blending.
#include "block.glsl"
layout(constant_id = 0) const bool kHdr = false;  // keep what is brighter than white
layout(binding = 0) uniform sampler2D background;
layout(binding = 1) uniform sampler2D background_glow;
layout(binding = 2) uniform sampler2D foreground;  // enemies, shots, text
layout(binding = 3) uniform sampler2D foreground_glow;
layout(location = 0) in vec4 v0;
layout(location = 0) out vec4 o;

float top(vec3 v) { return max(v.r, max(v.g, v.b)); }
vec3 limit(vec3 v) { return kHdr ? v : clamp(v, 0.0, 1.0); }

vec3 game(vec3 b, vec3 f) {
  float rest = 1.0 - clamp(top(f), 0.0, 1.0);
  float k = clamp(rest * rest * m[3].x + m[3].y, 0.0, 1.0);
  float a = clamp(m[3].z * dot(clamp(f, 0.0, 1.0), vec3(1.0)), 0.0, 1.0);
  return mix(limit(f + b), limit(f + b * k * k * k), a);
}

// How much foreground glow there is around uv, within 5% of the picture's height.
float glow_around(vec2 uv, float scale) {
  const float kReach = 0.05;
  float sum = 0.0, weight = 0.0;
  for (int ring = 0; ring < 4; ++ring) {
    float d = (float(ring) + 0.5) / 4.0, w = exp(-2.0 * d * d) * d;
    for (int i = 0; i < 8; ++i) {
      float a = 6.2831853 * (float(i) + 0.5 * float(ring & 1)) / 8.0;
      vec2 at = uv + kReach * d * vec2(cos(a) * 9.0 / 16.0, sin(a));
      sum += w * min(top(textureLod(foreground_glow, at, 0.0).rgb) * scale, 1.0);
      weight += w;
    }
  }
  return sum / weight;
}

// Around the foreground the background is dimmed softly down to `level`. A line covers it exactly as much as it is lit,
// so its smooth edge has no dark step. Glow tints a bright background without adding white; on a dark one the result is
// the game's sum.
vec3 blend(vec2 uv, vec3 b, vec3 fs, vec3 fg, float scale, float level, float glow_cover) {
  float bright = top(b);
  if (bright > level) b *= mix(1.0, level / bright, 1.0 - exp(-4.0 * glow_around(uv, scale)));
  b *= (1.0 - glow_cover * min(top(fg), 1.0)) * (1.0 - min(top(fs), 1.0));
  return b + fs + fg * (1.0 - clamp(b, 0.0, 1.0));
}

void main() {
  vec2 uv = v0.xy;
  float glow_scale = scale0.w * m[1].y;
  vec3 b = texture(background, uv).rgb * (scale0.x * m[0].x) + texture(background_glow, uv).rgb * (scale0.y * m[0].y);
  vec3 fs = texture(foreground, uv).rgb * (scale0.z * m[1].x);
  vec3 fg = texture(foreground_glow, uv).rgb * glow_scale;
  vec3 v;
  if (!kHdr || m[3].z >= 0.0) v = game(b, fs + fg);
  else if (m[3].z > -1.0) v = blend(uv, b, fs, fg, glow_scale, 1.0, 0.4);  // smooth
  else v = blend(uv, b, fs, fg, glow_scale, 1.5, 0.0);                     // vivid
  o = vec4(pow(abs(v), vec3(m[2].x)), 0.0);
}
