#version 450

layout(set = 0, binding = 0) uniform Scene {
    mat4 viewProjection;
    vec4 cameraPosition;
    vec4 lightDirection;
    vec4 lightColor;
} scene;

// set 1: the material. Like a sampler2D uniform in OpenGL, but bound as part of a descriptor set.
layout(set = 1, binding = 0) uniform sampler2D albedoTexture;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 tint;
} pc;

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUV;

layout(location = 0) out vec4 outColor;

void main() {
    // The texture is sRGB, so this sample is already converted to linear.
    vec3 albedo = texture(albedoTexture, vUV).rgb * pc.tint.rgb;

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
