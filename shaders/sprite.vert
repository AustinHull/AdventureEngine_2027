#version 450

// One instance per sprite (SpriteInstance in engine/include/adventure/render/SpriteBatch.h).
layout(location = 0) in vec4 inPositionSize;  // xy = center, zw = size (world units)
layout(location = 1) in vec4 inUV;            // u0, v0, u1, v1
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inRotationRange; // x = rotation (radians), y = MSDF range (0 = image)
layout(location = 4) in uint inTexture;       // bindless index

layout(push_constant) uniform Push {
    mat4 viewProjection;  // this group's camera (Camera2D::viewProjection)
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;
layout(location = 2) flat out uint vTexture;
layout(location = 3) flat out float vMsdfRange;

// The quad's corners, as two triangles, from (0,0) top-left to (1,1) bottom-right.
// There's no vertex buffer: gl_VertexIndex (0..5) picks the corner.
const vec2 kCorners[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    vec2 corner = kCorners[gl_VertexIndex];
    vec2 local = (corner - 0.5) * inPositionSize.zw;  // centered on the sprite
    float c = cos(inRotationRange.x);
    float s = sin(inRotationRange.x);
    vec2 world = inPositionSize.xy + vec2(c * local.x - s * local.y, s * local.x + c * local.y);

    gl_Position = pc.viewProjection * vec4(world, 0.0, 1.0);
    vUV = mix(inUV.xy, inUV.zw, corner);
    vColor = inColor;
    vTexture = inTexture;
    vMsdfRange = inRotationRange.y;
}
