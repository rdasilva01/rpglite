#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;  // sRGB palette color (used when aLayer < 0)
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;  // texture array layer, or -1

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec3 vNormal;
out vec3 vColor;
out vec2 vUv;
out vec3 vWorldPos;
flat out float vLayer;

void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    // mat3(uModel) is a valid normal matrix only while models use rotation and uniform scale.
    vNormal = mat3(uModel) * aNormal;
    vColor = aColor.rgb;
    vUv = aUv;
    vWorldPos = world.xyz;
    vLayer = aLayer;
    gl_Position = uViewProj * world;
}
