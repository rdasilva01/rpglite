#version 330 core

in vec3 vNormal;
in vec3 vColor;
in vec2 vUv;
flat in float vLayer;

// All color inputs are sRGB palette values: textures, vertex colors and light colors.
// Lighting can be computed in linear space (physically correct: softer, brighter shading)
// or directly on the sRGB values (darker, higher-contrast shading). The output is always
// sRGB, written to a plain framebuffer.
uniform sampler2DArray uTextures;
uniform int uLinearLighting;
uniform vec3 uSunDir;  // unit vector pointing toward the sun
uniform vec3 uSunColor;
uniform float uSunIntensity;
uniform vec3 uSkyColor;     // ambient light from above
uniform vec3 uGroundColor;  // ambient light bounced from below
uniform float uAmbientIntensity;

out vec4 oColor;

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

void main() {
    vec3 albedo = vLayer >= 0.0 ? texture(uTextures, vec3(vUv, vLayer)).rgb : vColor;
    vec3 n = normalize(vNormal);
    float sun = max(dot(n, uSunDir), 0.0);
    vec3 ambient = mix(toWorking(uGroundColor), toWorking(uSkyColor), n.y * 0.5 + 0.5) * uAmbientIntensity;
    vec3 light = ambient + toWorking(uSunColor) * (uSunIntensity * sun);
    vec3 color = toWorking(albedo) * light;
    oColor = vec4(uLinearLighting != 0 ? linearToSrgb(color) : clamp(color, 0.0, 1.0), 1.0);
}
