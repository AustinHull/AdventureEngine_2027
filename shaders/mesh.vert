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
    // mat3(model) is only a correct normal matrix for uniform scale; the
    // inverse-transpose comes with non-uniform scale support later.
    vNormal = mat3(pc.model) * inNormal;
    vUV = inUV;
    gl_Position = scene.viewProjection * world;
}
