#version 450
// Draws the menu and other overlays into an HDR window; hdr_overlay.h is this file as SPIR-V.
layout(set = 0, binding = 0) uniform sampler2D source;
layout(push_constant) uniform Constants { layout(offset = 8) float white; };  // scRGB value of white
layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 result;
void main() {
  vec4 color = textureLod(source, texcoord, 0.0) * tint;
  result = vec4(pow(clamp(color.rgb, 0.0, 1.0), vec3(2.2)) * white, color.a);
}
