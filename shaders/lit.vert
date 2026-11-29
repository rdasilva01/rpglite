#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;  // rgb: sRGB palette color (used when aLayer < 0); a: sway weight
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;  // texture array layer, or -1

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform float uTime;       // seconds; the game wraps it every 60 s (see kWindCycle)
uniform vec3 uCameraPos;   // shared with lighting.glsl
// Distance fade for small detail props: between x and y meters from the camera they sink
// up to z meters into the ground, so they vanish gradually instead of popping. z = 0: off.
uniform vec3 uSink;
// Things walking through the foliage (the player, villagers, creatures): swaying vertices
// near one bend away from it. xyz: its feet, w: its reach (0: unused).
const int kMaxPushers = 8;
uniform vec4 uPushers[kMaxPushers];

out vec3 vNormal;
out vec3 vColor;
out vec2 vUv;
out vec3 vWorldPos;
flat out float vLayer;

// Wind sway. A vertex with weight 1 moves up to kSwayAmplitude meters. Gusts travel along
// the wind as waves (the phase follows the world position), so neighbors move out of step.
// Every frequency is a whole number of cycles per kWindCycle seconds, so uTime can wrap
// without a jump.
const float kSwayAmplitude = 0.1;
const float kWindCycle = 60.0;
const vec2 kWindDir = vec2(0.8, 0.6);
// How far a weight-1 vertex is pushed aside, in meters.
const float kPushAmount = 0.38;

vec3 sway(vec3 world, float weight) {
    float w = 6.28318530718 / kWindCycle * uTime;
    float along = dot(world.xz, kWindDir);
    float across = dot(world.xz, vec2(-kWindDir.y, kWindDir.x));
    float gust = 0.65 * sin(w * 13.0 - along * 0.35) + 0.35 * sin(w * 31.0 - along * 0.9 + across * 0.5);
    float flutter = sin(w * 23.0 + across * 0.8 + along * 0.3);
    vec2 offset = kWindDir * (0.3 + gust) + vec2(-kWindDir.y, kWindDir.x) * (0.3 * flutter);
    world.xz += offset * (weight * kSwayAmplitude);
    return world;
}

// Bends foliage away from the pushers: grass and flowers part around the feet, then
// spring back. Only near the ground (below the pusher's knees to its head), so tree
// crowns stay put while the player walks under them.
vec3 push(vec3 world, float weight) {
    vec2 offset = vec2(0.0);
    for (int i = 0; i < kMaxPushers; ++i) {
        vec4 p = uPushers[i];
        if (p.w <= 0.0) continue;
        vec2 d = world.xz - p.xz;
        float dist = length(d);
        float above = world.y - p.y;
        if (dist >= p.w || dist < 1e-3 || above < -0.5 || above > 1.4) continue;
        float k = 1.0 - dist / p.w;
        offset += d / dist * (k * k);
    }
    float amount = length(offset);
    if (amount > 1.0) offset /= amount;
    amount = min(amount, 1.0);
    world.xz += offset * (weight * kPushAmount);
    world.y -= amount * weight * kPushAmount * 0.45;
    return world;
}

void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    if (aColor.a > 0.0) {
        world.xyz = sway(world.xyz, aColor.a);
        world.xyz = push(world.xyz, aColor.a);
    }
    if (uSink.z > 0.0) {
        world.y -= uSink.z * smoothstep(uSink.x, uSink.y, distance(world.xz, uCameraPos.xz));
    }
    // mat3(uModel) is a valid normal matrix only while models use rotation and uniform scale.
    vNormal = mat3(uModel) * aNormal;
    vColor = aColor.rgb;
    vUv = aUv;
    vWorldPos = world.xyz;
    vLayer = aLayer;
    gl_Position = uViewProj * world;
}
