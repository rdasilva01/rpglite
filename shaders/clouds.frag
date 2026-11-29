#version 330 core

// Flat-shaded cloud facets: lit toward the key light, cooler underneath, fading into the
// horizon color with distance like everything else. sRGB palette blends, written as is.

in vec3 vNormal;
in vec3 vWorldPos;

uniform vec3 uLightDir;
uniform float uLight;     // key light strength, 0..1
uniform vec3 uLit;        // sRGB: the sunny side
uniform vec3 uShade;      // sRGB: the shaded side and the bottom
uniform vec3 uHorizon;    // sRGB: haze
uniform vec3 uCamera;
uniform vec2 uHaze;       // horizontal distance where haze starts, and where it's total

out vec4 oColor;

void main() {
    vec3 n = normalize(vNormal);
    float sun = max(dot(n, uLightDir), 0.0) * uLight;
    float top = n.y * 0.5 + 0.5;
    float k = clamp(0.15 + 0.55 * top + 0.6 * sun, 0.0, 1.0);
    vec3 color = mix(uShade, uLit, k);
    float haze = smoothstep(uHaze.x, uHaze.y, distance(vWorldPos.xz, uCamera.xz));
    // Clouds low over the horizon sink into its color too.
    vec3 to = vWorldPos - uCamera;
    haze = max(haze, 1.0 - smoothstep(0.05, 0.28, to.y / max(length(to), 1.0)));
    oColor = vec4(mix(color, uHorizon, haze), 1.0);
}
