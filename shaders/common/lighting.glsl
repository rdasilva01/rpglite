// Shared lighting and fog. Include from fragment shaders: #include "common/lighting.glsl"
//
// All color inputs are sRGB palette values: textures, vertex colors, light and fog
// colors. Lighting can be computed in linear space (physically correct: softer, brighter
// shading) or directly on the sRGB values (darker, higher-contrast shading). The output
// is always sRGB, written to a plain framebuffer.

uniform int uLinearLighting;
uniform vec3 uSunDir;  // unit vector pointing toward the sun
uniform vec3 uSunColor;
uniform float uSunIntensity;
uniform vec3 uSkyColor;     // ambient light from above
uniform vec3 uGroundColor;  // ambient light bounced from below
uniform float uAmbientIntensity;
uniform vec3 uFogColor;
uniform float uFogStart;  // distance where fog begins
uniform float uFogEnd;    // distance where everything is fog color
uniform vec3 uCameraPos;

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

// Final sRGB color of a surface: sun + hemisphere ambient, then distance fog.
vec4 shadeSurface(vec3 albedoSrgb, vec3 normal, vec3 worldPos) {
    float sun = max(dot(normal, uSunDir), 0.0);
    vec3 ambient = mix(toWorking(uGroundColor), toWorking(uSkyColor), normal.y * 0.5 + 0.5) * uAmbientIntensity;
    vec3 light = ambient + toWorking(uSunColor) * (uSunIntensity * sun);
    vec3 color = toWorking(albedoSrgb) * light;

    float fog = smoothstep(uFogStart, uFogEnd, distance(worldPos, uCameraPos));
    color = mix(color, toWorking(uFogColor), fog);

    return vec4(uLinearLighting != 0 ? linearToSrgb(color) : clamp(color, 0.0, 1.0), 1.0);
}
