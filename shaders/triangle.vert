#version 450

// Small per-draw values. Must match PushConstants in engine/src/render/TrianglePass.cpp.
layout(push_constant) uniform Push {
    vec4 tint;
    float rotation;
    float aspect;
} pc;

layout(location = 0) out vec3 vColor;

// Vulkan's clip space differs from OpenGL's: +Y points DOWN, and depth runs 0..1.
const vec2 kPositions[3] = vec2[](
    vec2( 0.0, -0.6),   // top
    vec2( 0.6,  0.5),   // bottom right
    vec2(-0.6,  0.5));  // bottom left

const vec3 kColors[3] = vec3[](
    vec3(1.0, 0.35, 0.25),
    vec3(0.25, 0.85, 0.45),
    vec3(0.30, 0.50, 1.0));

void main() {
    float c = cos(pc.rotation);
    float s = sin(pc.rotation);
    vec2 p = mat2(c, s, -s, c) * kPositions[gl_VertexIndex];
    p.x /= pc.aspect;  // keep the triangle's shape when the viewport isn't square

    gl_Position = vec4(p, 0.0, 1.0);
    vColor = kColors[gl_VertexIndex] * pc.tint.rgb;
}
