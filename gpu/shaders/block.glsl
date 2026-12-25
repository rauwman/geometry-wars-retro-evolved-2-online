// What every draw hands to its shaders. Geometry uses the matrix, full screen passes use the same 64 bytes as numbers.
layout(push_constant) uniform Block {
  mat4 m;         // geometry: the rows of the game's matrix, ending in Vulkan's clip space. Passes: c0 to c3 of the game
  vec4 scale0;    // what the texels of textures 0 to 3 are multiplied with
  vec2 scale1;    // the same for 4 and 5
  vec2 step_;     // passes: from texel to texel of texture 0. Points: radius in clip space
};
