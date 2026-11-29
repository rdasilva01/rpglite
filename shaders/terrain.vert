#version 330 core

layout(location = 0) in vec3 aPosition;  // already in world space
layout(location = 1) in float aLayer;

uniform mat4 uViewProj;

out vec3 vWorldPos;
flat out float vLayer;  // from the triangle's last vertex

void main() {
    vWorldPos = aPosition;
    vLayer = aLayer;
    gl_Position = uViewProj * vec4(aPosition, 1.0);
}
