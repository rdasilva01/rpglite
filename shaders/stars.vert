#version 330 core

// Stars: one small square each, at infinity, snapped to the sky's pixel grid so every star
// is one crisp sky pixel (or two). They turn about the pole with the night (uSpin) and
// twinkle a whole number of times a minute, so uTime can wrap.

layout(location = 0) in vec3 aDirection;
layout(location = 1) in vec2 aCorner;   // -1..1
layout(location = 2) in vec4 aColor;    // sRGB palette color
layout(location = 3) in vec4 aParams;   // brightness, size (sky pixels), twinkles per minute, phase

uniform mat4 uViewProj;  // projection * view without the translation
uniform mat4 uSpin;
uniform vec2 uViewport;
uniform float uPixel;    // screen pixels per sky pixel
uniform float uTime;
uniform float uAmount;   // 0 by day .. 1 at night

out vec4 vColor;

void main() {
    vec3 dir = mat3(uSpin) * aDirection;
    vec4 clip = uViewProj * vec4(dir, 0.0);
    float twinkle = 0.62 + 0.38 * sin(6.28318530718 * (uTime / 60.0 * aParams.z + aParams.w));
    float horizon = smoothstep(0.02, 0.2, dir.y);
    vColor = vec4(aColor.rgb, aParams.x * twinkle * horizon * uAmount);
    if (clip.w <= 0.0 || vColor.a <= 0.003) {
        gl_Position = vec4(0.0, 0.0, 2.0, 1.0);  // behind the camera or invisible: culled
        return;
    }
    vec2 pixel = (clip.xy / clip.w * 0.5 + 0.5) * uViewport;
    // Odd sizes center on a sky pixel, even ones on a corner between four.
    vec2 base = mod(aParams.y, 2.0) > 0.5 ? (floor(pixel / uPixel) + 0.5) * uPixel : floor(pixel / uPixel + 0.5) * uPixel;
    pixel = base + aCorner * (0.5 * aParams.y * uPixel);
    gl_Position = vec4(pixel / uViewport * 2.0 - 1.0, 0.0, 1.0);
}
