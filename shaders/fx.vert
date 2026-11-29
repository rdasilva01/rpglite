#version 330 core

// Blended effects (engine::FxBatch): particles, weapon trails, rings. Already in world
// space and unlit: the vertex color is shown as is, with distance fog.

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec4 aColor;  // sRGB palette color, alpha = opacity

uniform mat4 uViewProj;

out vec4 vColor;
out vec3 vWorldPos;

void main() {
    vColor = aColor;
    vWorldPos = aPosition;
    gl_Position = uViewProj * vec4(aPosition, 1.0);
}
