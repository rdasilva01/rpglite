#version 330 core

// 2D UI quads in window pixels (y down), from engine::UiBatch.

layout(location = 0) in vec2 aPosition;
layout(location = 2) in vec4 aColor;  // sRGB palette color and opacity
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;  // texture array layer, or -1 for a flat color

uniform mat4 uProjection;

out vec4 vColor;
out vec2 vUv;
flat out float vLayer;

void main() {
    vColor = aColor;
    vUv = aUv;
    vLayer = aLayer;
    gl_Position = uProjection * vec4(aPosition, 0.0, 1.0);
}
