#version 460
#extension GL_GOOGLE_include_directive : require
// The game's vertex shaders, one per macro. gpu/compile.py turns this file into shaders.h.
#include "block.glsl"

#define IN(n, type, name) layout(location = n) in type name;
layout(location = 0) out vec4 v0;
layout(location = 1) out vec4 v1;

// The curved arena: the plane is bent around x and y with a radius of 750 around the middle of the arena.
vec4 Bend(vec3 p) {
  const float kRadius = 750.0, kTurns = 0.000212206578, kPi = 3.14159274;
  const vec2 kMiddle = vec2(320.0, 180.0);
  vec2 angle = fract((p.xy - kMiddle) * kTurns + 0.5) * (2.0 * kPi) - kPi;
  return vec4(kRadius * sin(angle) + kMiddle, p.z + 320.0 - kRadius * cos(angle.x), 1.0);
}

#if defined(PASS)  // full screen pass; the recorder has put the corners into clip space
IN(0, vec2, position) IN(1, vec2, uv)
void main() {
  gl_Position = vec4(position, 0.0, 1.0);
  v0 = vec4(uv, 0.0, 1.0);
}
#elif defined(SPRITE) || defined(BENT_SPRITE)  // text, pictures, particles with a texture
IN(0, vec2, position) IN(1, vec2, uv) IN(2, vec3, color)
void main() {
#ifdef SPRITE
  gl_Position = vec4(position, 0.0, 1.0) * m;
#else
  gl_Position = Bend(vec3(position, 0.0)) * m;
#endif
  v0 = vec4(uv, 0.0, 1.0);
  v1 = vec4(color, 1.0);
}
#elif defined(LINE) || defined(BENT_LINE)  // lines as quads; across goes from -1 to 1 over the width
IN(0, vec4, position_across) IN(1, vec4, color)
void main() {
#ifdef LINE
  gl_Position = vec4(position_across.xyz, 1.0) * m;
#else
  gl_Position = Bend(position_across.xyz) * m;
#endif
  v0 = color;
  v1 = vec4(position_across.w, 0.0, 0.0, 0.0);
}
#elif defined(GRID)  // moves the last picture of the background by the waves of the grid
IN(0, vec2, push) IN(1, vec2, place)
void main() {
  gl_Position = vec4(2.0 * place.x - 1.0, 1.0 - 2.0 * place.y, 0.0, 1.0) * m;
  v0 = vec4(place + push * vec2(-0.00025, 0.00025), 0.0, 1.0);
}
#elif defined(GLOW)  // position and four free numbers
IN(0, vec3, position) IN(1, vec4, values)
void main() {
  gl_Position = vec4(position, 1.0) * m;
  v0 = values;
}
#elif defined(BACKDROP)  // shows the background where it is in the arena
IN(0, vec3, position) IN(1, vec4, values)
void main() {
  gl_Position = vec4(position, 1.0) * m;
  v0 = vec4(position.xy * vec2(1.0 / 600.0, -1.0 / 400.0) + 0.5, values.zw);
}
#elif defined(POINT)  // one point per instance, a square of four corners
IN(0, vec3, position) IN(1, vec3, color)
void main() {
  vec2 corner = vec2(gl_VertexIndex >> 1, gl_VertexIndex & 1);
  gl_Position = vec4(position, 1.0) * m;
  gl_Position.xy += (corner * 2.0 - 1.0) * step_ * gl_Position.w;
  v0 = vec4(color, 1.0);
  v1 = vec4(corner, 0.0, 0.0);
}
#endif
