#version 330 core

#include "common/lighting.glsl"

in vec3 vNormal;
in vec3 vColor;
in vec2 vUv;
in vec3 vWorldPos;
flat in float vLayer;

uniform sampler2DArray uTextures;

out vec4 oColor;

void main() {
    vec3 albedo = vLayer >= 0.0 ? texture(uTextures, vec3(vUv, vLayer)).rgb : vColor;
    oColor = shadeSurface(albedo, normalize(vNormal), vWorldPos);
}
