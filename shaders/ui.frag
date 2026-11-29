#version 330 core

// Flat colors, or a texture layer (icons, font glyphs) tinted by the vertex color. The
// colors are sRGB and blended as they are: the UI isn't lit.

in vec4 vColor;
in vec2 vUv;
flat in float vLayer;

uniform sampler2DArray uTexture;

out vec4 oColor;

void main() {
    vec4 color = vColor;
    if (vLayer >= 0.0) {
        color *= texture(uTexture, vec3(vUv, vLayer));
    }
    if (color.a <= 0.0) {
        discard;
    }
    oColor = color;
}
