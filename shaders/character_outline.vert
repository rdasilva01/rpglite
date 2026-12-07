#version 330 core

// The ink outline of skinned characters: outline.vert's inverted hull, skinned like
// character.vert. Vertices flagged "no outline" (eyes, cheeks, small details) collapse to
// one point, so their triangles vanish; the color's alpha thins the hull where limbs run
// into the body (0: full width, 1: none), so joints show no seam. uBack moves the line
// away from the eye (its place on screen stays): round the silhouette nothing is behind it
// and it shows as before, but inside a fold of the skin the skin across the fold is now in
// front of it, so folds draw no stray strokes however the body bends.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;  // a: outline thinning
layout(location = 5) in vec4 aBone;   // x: bone, y: flags (1 = no outline), z: second bone, w: its share (0..255)

const int kMaxBones = 32;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform mat4 uBones[kMaxBones];
uniform float uWidth;  // meters
uniform vec3 uEye;
uniform float uBack;   // meters; 0: where it is

// As in character.vert: the cofactor keeps normals right on scaled bones.
vec3 skinNormal(mat4 skin, vec3 n) {
    mat3 m = mat3(skin);
    return mat3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1])) * n;
}

void main() {
    if (mod(aBone.y, 2.0) >= 1.0) {
        gl_Position = vec4(0.0, 0.0, 2.0, 1.0);  // degenerate and outside the depth range
        return;
    }
    float w = aBone.w / 255.0;
    mat4 skin = uModel * (uBones[int(aBone.x + 0.5)] * (1.0 - w) + uBones[int(aBone.z + 0.5)] * w);
    vec3 normal = normalize(skinNormal(skin, aNormal));
    vec4 world = skin * vec4(aPosition, 1.0);
    world.xyz += normal * (uWidth * (1.0 - aColor.a));
    gl_Position = uViewProj * world;
    if (uBack > 0.0) {
        vec3 away = world.xyz - uEye;
        vec4 behind = uViewProj * vec4(world.xyz + away * (uBack / max(length(away), 1e-4)), 1.0);
        gl_Position.z = behind.z * gl_Position.w / behind.w;
    }
}
