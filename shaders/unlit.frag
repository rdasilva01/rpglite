#version 330 core

in vec3 vColor;
in vec2 vUv;
in vec3 vWorldPos;
flat in float vLayer;

uniform sampler2DArray uTextures;
uniform float uOpacity;  // 1 = opaque; below 1 needs blending enabled
// Blended geometry in the world (blob shadows) fades out with distance from uCameraPos,
// between x and y, the way the fog hides what it's drawn on. y = 0: no fade.
uniform vec2 uFade;
uniform vec3 uCameraPos;

out vec4 oColor;

void main() {
    vec3 color = vLayer >= 0.0 ? texture(uTextures, vec3(vUv, vLayer)).rgb : vColor;
    float fade = uFade.y > 0.0 ? 1.0 - smoothstep(uFade.x, uFade.y, distance(vWorldPos, uCameraPos)) : 1.0;
    oColor = vec4(color, uOpacity * fade);
}
