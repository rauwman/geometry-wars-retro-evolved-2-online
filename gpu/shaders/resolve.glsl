#version 460
// Copies a target into the texture the game samples later. The console rounds here to 10 or 16 bits, which shows as
// steps in the glow; this keeps all of it.
#extension GL_EXT_samplerless_texture_functions : require
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 0) uniform texture2D source;
layout(binding = 1, rgba16f) uniform writeonly image2D dest;
layout(push_constant) uniform Block {
  uvec2 size;
  float factor;
  uint swap;  // the console keeps red and blue swapped in its 10 bit format
};
void main() {
  uvec2 p = gl_GlobalInvocationID.xy;
  if (any(greaterThanEqual(p, size))) return;
  vec4 c = texelFetch(source, ivec2(p), 0) * factor;
  imageStore(dest, ivec2(p), swap != 0u ? c.bgra : c);
}
