#version 450
#extension GL_EXT_nonuniform_qualifier : require  // runtime-sized descriptor arrays

layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProjection;
    vec4 cameraPosition;
    vec4 lightDirection;
    vec4 lightColor;
} scene;

// set 1: every texture the engine has loaded (bindless). The draw picks one by index.
layout(set = 1, binding = 0) uniform sampler2D textures[];

layout(push_constant) uniform Push {
    mat4 model;
    vec4 tint;
    uint textureIndex;  // slot in the bindless texture array
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;

layout(location = 0) out vec4 outColor;

void main() {
    // The texture is sRGB, so this sample is already converted to linear.
    // The index is the same for the whole draw (it comes from push constants),
    // so no nonuniformEXT() is needed here.
    vec3 albedo = texture(textures[pc.textureIndex], vUV).rgb * pc.tint.rgb;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(-scene.lightDirection.xyz);  // toward the light
    vec3 V = normalize(scene.cameraPosition.xyz - vWorldPos);
    vec3 H = normalize(L + V);

    float diffuse = max(dot(N, L), 0.0);
    float specular = pow(max(dot(N, H), 0.0), 48.0) * 0.25 * step(0.0, dot(N, L));
    float ambient = scene.lightColor.a;

    vec3 color = albedo * (ambient + diffuse * scene.lightColor.rgb) + specular * scene.lightColor.rgb;

    // Lighting happens in linear space; the render target is UNORM, so encode
    // to sRGB by hand. An HDR target + tonemapping pass replaces this in milestone 9.
    outColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
