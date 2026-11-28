#version 330 core

// For 2D views (galleries, later UI): no lighting, colors shown exactly as baked.

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;

uniform mat4 uViewProj;

out vec3 vColor;
out vec2 vUv;
flat out float vLayer;

void main() {
    vColor = aColor.rgb;
    vUv = aUv;
    vLayer = aLayer;
    gl_Position = uViewProj * vec4(aPosition, 1.0);
}
