#version 330 core

#include "common/lighting.glsl"
#include "common/camera_fade.glsl"

in vec3 vNormal;
in vec3 vColor;
in vec2 vUv;
in vec3 vWorldPos;
flat in float vLayer;

uniform sampler2DArray uTextures;
// Hit flash (characters): 0 = off, 1 = the whole surface in uFlashColor (sRGB).
uniform float uFlash;
uniform vec3 uFlashColor;
// Night glow: surfaces in these texture layers (window glass, lanterns; -1: none) light up
// in uGlowColor (sRGB) as uNightGlow goes from 0 (day) to 1 (night).
uniform vec4 uGlowLayers;
uniform float uNightGlow;
uniform vec3 uGlowColor;
uniform float uTime;  // wraps every 60 s: candle flicker
// Ghosts (a station's placement preview): this share of the fragments is dithered away,
// so it reads as see-through. 0: solid.
uniform float uGhost;

out vec4 oColor;

// A slow, gentle variation between windows (a low-frequency wave over the world, so a pane
// is all one tone), and a soft candle flicker. Every frequency fits the 60 s wrap.
float glowBrightness(vec3 p) {
    float w = 6.28318530718 / 60.0 * uTime;
    float pane = 0.5 + 0.5 * sin(p.x * 0.55 + p.z * 0.83 + p.y * 0.4);
    float flicker = 0.5 + 0.5 * sin(w * 47.0 + p.x * 3.1 + p.z * 2.3) * sin(w * 29.0 + p.y * 2.7);
    return 0.78 + 0.16 * pane + 0.06 * flicker;
}

void main() {
    ditherCameraFade(vWorldPos, uCameraPos);
    if (uGhost > 0.0 && bayer4(gl_FragCoord.xy) < uGhost) discard;
    float layer = floor(vLayer + 0.5);
    vec3 albedo = vLayer >= 0.0 ? texture(uTextures, vec3(vUv, layer)).rgb : vColor;
    vec3 color = lightSurface(albedo, normalize(vNormal), vWorldPos);
    if (uNightGlow > 0.0 && layer >= 0.0 && any(equal(vec4(layer), uGlowLayers))) {
        // Keep the texture's pixel detail: its brightest texels glow hottest.
        float luma = dot(albedo, vec3(0.3, 0.55, 0.15));
        vec3 glow = toWorking(uGlowColor) * (glowBrightness(vWorldPos) * (0.82 + 0.3 * luma));
        color = mix(color, glow, uNightGlow);
    }
    oColor = finishSurface(color, vWorldPos);
    oColor.rgb = mix(oColor.rgb, uFlashColor, uFlash);
}
