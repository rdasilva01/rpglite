// Shared lighting and fog. Include from fragment shaders: #include "common/lighting.glsl"
//
// All color inputs are sRGB palette values: textures, vertex colors, light and fog
// colors. Lighting can be computed in linear space (physically correct: softer, brighter
// shading) or directly on the sRGB values (darker, higher-contrast shading). The output
// is always sRGB, written to a plain framebuffer.
//
// The values follow the time of day (game/env/time_of_day.h): the key light is the sun
// by day and the moon at night, and the fog is the sky's horizon color.

uniform int uLinearLighting;
uniform vec3 uSunDir;  // unit vector toward the key light (the sun, or the moon)
uniform vec3 uSunColor;
uniform float uSunIntensity;
uniform vec3 uSkyColor;     // ambient light from above
uniform vec3 uGroundColor;  // ambient light bounced from below
uniform float uAmbientIntensity;
uniform vec3 uFogColor;
uniform float uFogStart;  // distance where fog begins
uniform float uFogEnd;    // distance where everything is fog color
uniform vec3 uCameraPos;

// Settlement lamps after dark: warm point lights near the camera (LightingSettings::lamps).
const int kMaxLamps = 12;
uniform vec4 uLamps[kMaxLamps];  // xyz: the lantern, w: reach in meters
uniform int uLampCount;
uniform vec3 uLampColor;
uniform float uLampIntensity;    // 0 by day

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c));
}

vec3 linearToSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

vec3 toWorking(vec3 srgb) {
    return uLinearLighting != 0 ? srgbToLinear(srgb) : srgb;
}

// Light from the lamps at a point. The falloff is snapped to a few steps on the 16 px/m
// texture grid, so the pools of light read as pixel art rather than a smooth airbrush.
vec3 lampLight(vec3 normal, vec3 worldPos) {
    if (uLampIntensity <= 0.0) return vec3(0.0);
    vec3 p = (floor(worldPos * 16.0) + 0.5) / 16.0;
    float sum = 0.0;
    for (int i = 0; i < kMaxLamps; ++i) {
        if (i >= uLampCount) break;
        vec4 lamp = uLamps[i];
        vec3 d = lamp.xyz - p;
        float dist = length(d);
        if (dist >= lamp.w) continue;
        float k = 1.0 - dist / lamp.w;
        // Capped, so walls right by the lantern are no brighter than the ground below it.
        k = floor(min(k * k, 0.5) * 4.0 + 0.5) / 4.0;
        sum += k * (0.35 + 0.65 * max(dot(normal, d / max(dist, 1e-3)), 0.0));
    }
    return toWorking(uLampColor) * (min(sum, 1.5) * uLampIntensity);
}

// Lit color of a surface in working space (linear or sRGB), before fog: sun + hemisphere
// ambient + lamps.
vec3 lightSurface(vec3 albedoSrgb, vec3 normal, vec3 worldPos) {
    float sun = max(dot(normal, uSunDir), 0.0);
    vec3 ambient = mix(toWorking(uGroundColor), toWorking(uSkyColor), normal.y * 0.5 + 0.5) * uAmbientIntensity;
    vec3 light = ambient + toWorking(uSunColor) * (uSunIntensity * sun) + lampLight(normal, worldPos);
    return toWorking(albedoSrgb) * light;
}

// Distance fog, then back to sRGB.
vec4 finishSurface(vec3 color, vec3 worldPos) {
    float fog = smoothstep(uFogStart, uFogEnd, distance(worldPos, uCameraPos));
    color = mix(color, toWorking(uFogColor), fog);
    return vec4(uLinearLighting != 0 ? linearToSrgb(color) : clamp(color, 0.0, 1.0), 1.0);
}

// Final sRGB color of a surface: sun + hemisphere ambient, then distance fog.
vec4 shadeSurface(vec3 albedoSrgb, vec3 normal, vec3 worldPos) {
    return finishSurface(lightSurface(albedoSrgb, normal, worldPos), worldPos);
}
