#version 330 core

// The ink outline of skinned characters: outline.vert's inverted hull, skinned like
// character.vert. Vertices flagged "no outline" (eyes, cheeks, small details) collapse to
// one point, so their triangles vanish.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 5) in vec2 aBone;  // x: bone index, y: flags (1 = no outline)

const int kMaxBones = 32;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform mat4 uBones[kMaxBones];
uniform float uWidth;  // meters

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
    mat4 skin = uModel * uBones[int(aBone.x + 0.5)];
    vec3 normal = normalize(skinNormal(skin, aNormal));
    vec4 world = skin * vec4(aPosition, 1.0);
    world.xyz += normal * uWidth;
    gl_Position = uViewProj * world;
}
