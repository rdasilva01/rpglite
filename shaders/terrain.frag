#version 330 core

#include "common/lighting.glsl"

in vec3 vWorldPos;
flat in float vLayer;

uniform sampler2DArray uTextures;
uniform float uTileSize;  // world units per texture repeat
// Living water (sea level is y = 0). Everything snaps to the 16 px/m texture grid, so the
// waves, the foam and the sparkles stay pixel art. Every frequency is a whole number of
// cycles per 60 s, so uTime can wrap.
uniform float uWaterLayer;  // the water material's layer (-1: no water animation)
uniform float uTime;        // seconds, wraps every 60 s
uniform vec3 uFoamColor;    // sRGB
uniform vec3 uWetColor;     // sRGB: the darker band of wet ground above the foam
uniform vec4 uSparkle;      // rgb: glint color (sRGB), a: strength (the sun or moon on the water)

out vec4 oColor;

const float kPixels = 16.0;  // texels per meter
const float kCycle = 6.28318530718 / 60.0;

vec2 snapToTexel(vec2 p) {
    return (floor(p * kPixels) + 0.5) / kPixels;
}

float hash12(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

// Gentle swell: three waves along different headings. Returns (height, d/dx, d/dz).
vec3 waves(vec2 p) {
    float w = kCycle * uTime;
    vec3 sum = vec3(0.0);
    const vec2 d0 = vec2(0.8, 0.6), d1 = vec2(-0.35, 0.94), d2 = vec2(0.96, -0.28);
    float a0 = dot(p, d0) * 0.55 - w * 7.0, a1 = dot(p, d1) * 0.9 - w * 11.0, a2 = dot(p, d2) * 1.6 - w * 17.0;
    sum.x = 0.5 * sin(a0) + 0.3 * sin(a1) + 0.2 * sin(a2);
    sum.yz = 0.5 * 0.55 * cos(a0) * d0 + 0.3 * 0.9 * cos(a1) * d1 + 0.2 * 1.6 * cos(a2) * d2;
    return sum;
}

vec4 shadeWater(vec2 uv) {
    vec2 p = snapToTexel(vWorldPos.xz);
    vec3 wave = waves(p);
    vec3 normal = normalize(vec3(-wave.y * 0.09, 1.0, -wave.z * 0.09));
    // The pattern drifts a whole number of tiles a minute, a texel at a time.
    vec2 drift = floor(vec2(2.0, 1.0) * (uTime / 60.0) * kPixels * uTileSize) / (kPixels * uTileSize);
    vec3 albedo = texture(uTextures, vec3(uv / uTileSize + drift, vLayer)).rgb;
    // Broken crest dashes ride the tops of the swell, a few texels long each.
    float dash = hash12(floor(p * vec2(2.0, 5.0)));
    if (wave.x > 0.72 && dash < 0.35) albedo = mix(albedo, uFoamColor, 0.5);
    vec3 color = lightSurface(albedo, normal, vWorldPos);
    // Glints: a few texels blink where the sun (or moon) reflects toward the eye.
    if (uSparkle.a > 0.0) {
        vec3 view = normalize(uCameraPos - vWorldPos);
        float facing = max(dot(reflect(-uSunDir, normal), view), 0.0);
        vec2 cell = floor(vWorldPos.xz * kPixels * 0.5);
        float h = hash12(cell);
        float blink = fract(uTime / 60.0 * 23.0 + h * 7.0);
        if (h < 0.01 + 0.25 * pow(facing, 16.0) && blink < 0.1) {
            color = mix(color, toWorking(uSparkle.rgb), uSparkle.a * (1.0 - blink / 0.1));
        }
    }
    return finishSurface(color, vWorldPos);
}

void main() {
    // Flat face normal from screen-space derivatives: vertices are shared between
    // triangles, so no per-face normal is stored.
    vec3 normal = normalize(cross(dFdx(vWorldPos), dFdy(vWorldPos)));

    // Box mapping: project the texture along the face's dominant axis. Faces are flat,
    // so each one gets a single crisp projection; on sides, the image's top points up.
    vec3 a = abs(normal);
    vec2 uv;
    if (a.y >= a.x && a.y >= a.z) {
        uv = vWorldPos.xz;
    } else if (a.x >= a.z) {
        uv = vec2(vWorldPos.z, -vWorldPos.y);
    } else {
        uv = vec2(vWorldPos.x, -vWorldPos.y);
    }

    if (uWaterLayer >= 0.0 && abs(vLayer - uWaterLayer) < 0.5) {
        oColor = shadeWater(uv);
        return;
    }

    vec3 albedo = texture(uTextures, vec3(uv / uTileSize, vLayer)).rgb;
    // Shore foam: a band of the ground just above the waterline, lapping up and down. The
    // height is taken at the texel's center (on this face's plane), so the edge is pixels.
    if (uWaterLayer >= 0.0 && vWorldPos.y < 0.35 && normal.y > 0.2) {
        vec2 p = snapToTexel(vWorldPos.xz);
        float y = vWorldPos.y - (normal.x * (p.x - vWorldPos.x) + normal.z * (p.y - vWorldPos.z)) / normal.y;
        float lap = 0.1 + 0.07 * sin(kCycle * uTime * 6.0 + p.x * 0.45 + p.y * 0.3);
        if (y < lap) {
            albedo = mix(albedo, uFoamColor, 0.9);
        } else if (y < lap + 0.05 && hash12(floor(p * kPixels)) < 0.5) {
            albedo = mix(albedo, uFoamColor, 0.6);
        } else if (y < lap + 0.22) {
            albedo = mix(albedo, uWetColor, 0.3);  // wet sand
        }
    }
    oColor = shadeSurface(albedo, normal, vWorldPos);
}
