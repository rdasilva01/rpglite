#version 330 core

// No lighting: colors are shown exactly as baked. Used by the 2D galleries, blob
// shadows and, later, UI.

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;

uniform mat4 uViewProj;
uniform mat4 uModel;  // set to identity when vertices are already in place

out vec3 vColor;
out vec2 vUv;
out vec3 vWorldPos;
flat out float vLayer;

void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    vColor = aColor.rgb;
    vUv = aUv;
    vLayer = aLayer;
    vWorldPos = world.xyz;
    gl_Position = uViewProj * world;
}
