#version 450

// set 0: per-frame data (SceneUniforms in engine/src/render/MeshPass.cpp).
// The vertex shader only needs the start of it; the lights that follow are
// declared in mesh.frag. A stage may declare just a prefix of a block.
layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProjection;
    vec4 cameraPosition;
} scene;

// Per-draw data. Must match PushConstants in MeshPass.cpp.
layout(push_constant) uniform Push {
    mat4 model;
    vec4 tint;
    uint textureIndex;  // slot in the bindless texture array
    vec2 tiling;        // how many times the texture repeats
} pc;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUV;

void main() {
    vec4 world = pc.model * vec4(inPosition, 1.0);
    vWorldPos = world.xyz;
    // Normals need the inverse-transpose of the model matrix, or squashed
    // objects would be lit wrongly. The cofactor matrix is the same thing
    // times the determinant, and is just three cross products. The fragment
    // shader normalizes, so only the determinant's sign (mirroring) matters.
    mat3 m = mat3(pc.model);
    mat3 cofactor = mat3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1]));
    vNormal = cofactor * inNormal * sign(dot(m[0], cofactor[0]));
    vUV = inUV * pc.tiling;
    gl_Position = scene.viewProjection * world;
}
