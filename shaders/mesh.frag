#version 450
#extension GL_EXT_nonuniform_qualifier : require  // runtime-sized descriptor arrays

// Must match kMaxLights in engine/include/adventure/render/MeshPass.h.
#define MAX_LIGHTS 16

// Light types: must match ae::LightType.
#define LIGHT_DIRECTIONAL 0
#define LIGHT_POINT 1
#define LIGHT_SPOT 2

// Must match GpuLight in engine/src/render/MeshPass.cpp.
struct Light {
    vec4 position;   // xyz = world position, w = range
    vec4 direction;  // xyz = normalized travel direction, w = type
    vec4 color;      // rgb = color * intensity
    vec4 cone;       // x = cos(inner angle), y = cos(outer angle)
};

// Must match SceneUniforms in MeshPass.cpp.
layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProjection;
    vec4 cameraPosition;
    vec4 ambient;     // x = ambient strength
    uvec4 lightCount; // x = number of valid lights
    Light lights[MAX_LIGHTS];
} scene;

// set 1: every texture the engine has loaded (bindless). The draw picks one by index.
layout(set = 1, binding = 0) uniform sampler2D textures[];

layout(push_constant) uniform Push {
    mat4 model;
    vec4 tint;
    uint textureIndex;  // slot in the bindless texture array
    vec2 tiling;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;

layout(location = 0) out vec4 outColor;

// How much of a point or spot light reaches distance d. Real light falls off
// with 1/d^2 and never reaches zero; the window term bends it smoothly to
// exactly zero at `range`, so a light only affects what's inside its range.
// (The +1 keeps it finite right next to the light.) This is the falloff
// Unreal and Frostbite use.
float distanceFalloff(float d, float range) {
    float ratio = d / range;
    float window = clamp(1.0 - ratio * ratio * ratio * ratio, 0.0, 1.0);
    return window * window / (d * d + 1.0);
}

void main() {
    // The texture is sRGB, so this sample is already converted to linear.
    // The index is the same for the whole draw (it comes from push constants),
    // so no nonuniformEXT() is needed here.
    vec3 albedo = texture(textures[pc.textureIndex], vUV).rgb * pc.tint.rgb;

    vec3 N = normalize(vNormal);
    vec3 V = normalize(scene.cameraPosition.xyz - vWorldPos);

    vec3 color = albedo * scene.ambient.x;
    uint count = min(scene.lightCount.x, uint(MAX_LIGHTS));
    for (uint i = 0u; i < count; ++i) {
        Light light = scene.lights[i];
        int type = int(light.direction.w + 0.5);

        vec3 L;               // from the surface toward the light
        float strength = 1.0; // how much of the light arrives here
        if (type == LIGHT_DIRECTIONAL) {
            L = -light.direction.xyz;
        } else {
            vec3 toLight = light.position.xyz - vWorldPos;
            float d = length(toLight);
            L = toLight / max(d, 1e-4);
            strength = distanceFalloff(d, light.position.w);
            if (type == LIGHT_SPOT) {
                // Cosine of the angle between the spot's axis and this point:
                // full inside the inner cone, fading to zero at the outer one.
                float cosAngle = dot(-L, light.direction.xyz);
                strength *= smoothstep(light.cone.y, light.cone.x, cosAngle);
            }
        }
        if (strength <= 0.0) {
            continue;
        }

        vec3 H = normalize(L + V);
        float NdotL = max(dot(N, L), 0.0);
        float specular = pow(max(dot(N, H), 0.0), 48.0) * 0.25 * step(0.0, dot(N, L));
        color += (albedo * NdotL + specular) * light.color.rgb * strength;
    }

    // Lighting happens in linear space; the render target is UNORM, so encode
    // to sRGB by hand. An HDR target + tonemapping pass replaces this in milestone 9.
    outColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
