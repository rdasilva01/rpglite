#version 330 core

// The sky behind everything: a gradient from the horizon (the fog color, so far terrain
// melts into it) to the zenith, the sun with a stepped halo, and the moon with its phase.
// The view direction is taken per block of uPixel screen pixels, so the discs and halo
// edges are crisp pixel art. Colors are sRGB palette blends, written as they are.

uniform vec3 uRight;    // camera right * tan(half fov) * aspect
uniform vec3 uUp;       // camera up * tan(half fov)
uniform vec3 uForward;  // camera forward
uniform vec2 uViewport;  // pixels
uniform float uPixel;    // screen pixels per sky pixel

uniform vec3 uZenith;
uniform vec3 uHorizon;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uGlow;
uniform float uGlowAmount;  // the halo: strong at sunrise and sunset
uniform vec3 uMoonDir;
uniform vec3 uMoonColor;
uniform vec3 uMoonShade;
uniform float uMoonPhase;   // 0..7: 0 new, 4 full
uniform float uMoonAmount;  // fades in at dusk

out vec4 oColor;

const float kSunRadius = 0.045;   // radians
const float kMoonRadius = 0.038;

void main() {
    vec2 cell = (floor(gl_FragCoord.xy / uPixel) + 0.5) * uPixel;
    vec2 ndc = cell / uViewport * 2.0 - 1.0;
    vec3 dir = normalize(uForward + ndc.x * uRight + ndc.y * uUp);

    float h = clamp(dir.y, 0.0, 1.0);
    vec3 color = mix(uHorizon, uZenith, smoothstep(0.0, 0.62, pow(h, 0.75)));

    // The sun: stepped rings of halo, then the disc.
    float toSun = acos(clamp(dot(dir, uSunDir), -1.0, 1.0));
    if (uSunDir.y > -0.1 && dir.y > -0.02) {
        if (toSun < kSunRadius * 5.5) color = mix(color, uGlow, 0.16 * uGlowAmount);
        if (toSun < kSunRadius * 3.4) color = mix(color, uGlow, 0.22 * uGlowAmount + 0.04);
        if (toSun < kSunRadius * 2.1) color = mix(color, uSunColor, 0.3 + 0.15 * uGlowAmount);
        if (toSun < kSunRadius) color = uSunColor;
    }

    // The moon: a disc, its dark part drawn by a second disc sliding across it with the phase.
    if (uMoonAmount > 0.0 && dir.y > -0.02) {
        vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), uMoonDir));
        vec3 up = cross(uMoonDir, right);
        vec2 q = vec2(dot(dir, right), dot(dir, up)) / kMoonRadius;
        float facing = dot(dir, uMoonDir);
        if (facing > 0.0 && dot(q, q) < 2.6 * 2.6) {
            vec3 moon = color;
            if (dot(q, q) < 1.9 * 1.9) moon = mix(moon, uMoonColor, 0.12);
            if (dot(q, q) < 1.0) {
                // Waxing: the shadow slides off to the left; full: gone; waning: in from the right.
                float offset = uMoonPhase < 3.5 ? -0.55 * uMoonPhase : (uMoonPhase < 4.5 ? 9.0 : 0.55 * (8.0 - uMoonPhase));
                bool dark = length(q - vec2(offset, 0.0)) < 1.0;
                moon = dark ? mix(color, uMoonShade, 0.55) : uMoonColor;
                // A few craters.
                if (!dark && (length(q - vec2(0.3, 0.35)) < 0.22 || length(q - vec2(-0.35, -0.2)) < 0.17 ||
                              length(q - vec2(0.2, -0.5)) < 0.12)) {
                    moon = mix(uMoonColor, uMoonShade, 0.35);
                }
            }
            color = mix(color, moon, uMoonAmount);
        }
    }
    oColor = vec4(color, 1.0);
}
