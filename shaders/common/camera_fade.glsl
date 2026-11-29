// Fades world geometry that gets in the camera's way, by discarding fragments in an
// ordered (Bayer 4x4) dither on blocks of screen pixels: no blending, no sorting, no extra
// pass, and the pattern stays crisp like the pixel textures. Mirrors game/render/camera_fade.h.
//
//   - near: fragments closer to the eye than uCameraFade.y thin out, gone below .x;
//   - occluders: fragments within uCameraFade.z of the segment from the eye to uFocus (the
//     player's head), in front of the player, thin out to at most uCameraFade.w.
// uCameraFade = 0 turns it off (characters, other views).

uniform vec4 uCameraFade;   // x: near gone, y: near clear, z: occluder radius, w: occluder max fade
uniform vec4 uFocus;        // xyz: the point the camera looks at, w: 1 when there is one
uniform float uDitherPixel; // screen pixels per dither cell

float bayer4(vec2 fragCoord) {
    const float m[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    ivec2 c = ivec2(mod(floor(fragCoord / max(uDitherPixel, 1.0)), 4.0));
    return (m[c.y * 4 + c.x] + 0.5) / 16.0;
}

// 0: keep .. 1: gone.
float cameraFade(vec3 worldPos, vec3 eye) {
    if (uCameraFade.y <= 0.0) return 0.0;
    float fade = 1.0 - smoothstep(uCameraFade.x, uCameraFade.y, distance(worldPos, eye));
    if (uFocus.w > 0.0) {
        vec3 axis = uFocus.xyz - eye;
        float len = length(axis);
        if (len > 1e-3) {
            axis /= len;
            float along = dot(worldPos - eye, axis);
            // Only in front of the player (with a margin), not what stands beside or behind them.
            if (along > 0.0 && along < len - 0.45) {
                float r = length(worldPos - (eye + axis * along));
                float k = 1.0 - smoothstep(uCameraFade.z * 0.55, uCameraFade.z, r);
                k *= 1.0 - smoothstep(len - 1.1, len - 0.45, along);
                fade = max(fade, k * uCameraFade.w);
            }
        }
    }
    return fade;
}

// Call first in the fragment shader.
void ditherCameraFade(vec3 worldPos, vec3 eye) {
    float fade = cameraFade(worldPos, eye);
    if (fade > 0.0 && fade >= bayer4(gl_FragCoord.xy)) discard;
}
