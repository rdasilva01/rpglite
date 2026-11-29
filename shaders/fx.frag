#version 330 core

in vec4 vColor;
in vec3 vWorldPos;

uniform vec3 uFogColor;
uniform float uFogStart;
uniform float uFogEnd;
uniform vec3 uCameraPos;

out vec4 oColor;

void main() {
    float fog = smoothstep(uFogStart, uFogEnd, distance(vWorldPos, uCameraPos));
    oColor = vec4(mix(vColor.rgb, uFogColor, fog), vColor.a);
}
