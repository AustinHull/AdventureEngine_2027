#version 450
#extension GL_EXT_nonuniform_qualifier : require

// Every texture the engine has loaded (BindlessTextures).
layout(set = 0, binding = 0) uniform sampler2D textures[];

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;
layout(location = 2) flat in uint vTexture;
layout(location = 3) flat in float vMsdfRange;

layout(location = 0) out vec4 outColor;

float median(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

void main() {
    // Neighbouring sprites in one draw can use different textures, so the
    // index varies within the draw: nonuniformEXT tells the compiler so.
    // (mesh.frag doesn't need it: its index is the same for a whole draw.)
    vec4 texel = texture(textures[nonuniformEXT(vTexture)], vUV);

    if (vMsdfRange > 0.0) {
        // MSDF text. Each channel holds a distance to a glyph edge; their
        // median is the signed distance to the real outline (0.5 = on it).
        float distance = median(texel.r, texel.g, texel.b) - 0.5;
        // Convert to screen pixels: how many screen pixels the atlas's
        // distance range covers at this size. fwidth(vUV) is how much the
        // UV changes per screen pixel.
        vec2 unitRange = vec2(vMsdfRange) / vec2(textureSize(textures[nonuniformEXT(vTexture)], 0));
        vec2 screenTexSize = vec2(1.0) / fwidth(vUV);
        float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
        // About one pixel of anti-aliased edge.
        float coverage = clamp(distance * screenPxRange + 0.5, 0.0, 1.0);
        outColor = vec4(vColor.rgb, vColor.a * coverage);
    } else {
        // 2D art is loaded as UNORM (not sRGB) and written to the UNORM
        // target unchanged, so the pixels on screen are exactly the pixels
        // in the image: what pixel art wants. (mesh.frag lights in linear
        // space instead and encodes to sRGB itself.)
        outColor = texel * vColor;
    }
}
