#version 450

layout(push_constant) uniform Push {
    mat4 modelViewProjection;
    uint id;
} pc;

// An integer image: the value is the object's ID, exactly (no blending or
// filtering ever touches integer formats).
layout(location = 0) out uint outId;

void main() {
    outId = pc.id;
}
