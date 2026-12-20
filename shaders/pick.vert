#version 450

// Picking: draws each object with its ID instead of a color (PickingPass).
// Must match PickPush in engine/src/render/PickingPass.cpp.
layout(push_constant) uniform Push {
    mat4 modelViewProjection;
    uint id;
} pc;

layout(location = 0) in vec3 inPosition;

void main() {
    gl_Position = pc.modelViewProjection * vec4(inPosition, 1.0);
}
