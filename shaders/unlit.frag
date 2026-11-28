#version 330 core

in vec3 vColor;
in vec2 vUv;
flat in float vLayer;

uniform sampler2DArray uTextures;

out vec4 oColor;

void main() {
    vec3 color = vLayer >= 0.0 ? texture(uTextures, vec3(vUv, vLayer)).rgb : vColor;
    oColor = vec4(color, 1.0);
}
