#version 330 core

// Skinned characters: every vertex follows one bone of the rig (aBone.x), or a blend of
// two (aBone.z by the share aBone.w / 255: limbs bending at elbows and knees), through the
// uBones skinning matrices, then the character's uModel. Drawn with lit.frag.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;  // rgb: sRGB palette color (used when aLayer < 0)
layout(location = 3) in vec2 aUv;
layout(location = 4) in float aLayer;  // texture array layer, or -1
layout(location = 5) in vec4 aBone;    // x: bone, y: flags (1 = no outline), z: second bone, w: its share (0..255)

const int kMaxBones = 32;  // engine-side: kMaxCharacterBones

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform mat4 uBones[kMaxBones];

out vec3 vNormal;
out vec3 vColor;
out vec2 vUv;
out vec3 vWorldPos;
flat out float vLayer;

// The cofactor of the skinning matrix (det * inverse transpose): normals stay right when
// a bone is scaled (squash and stretch). lit.frag normalizes. engine::skinNormal matches.
vec3 skinNormal(mat4 skin, vec3 n) {
    mat3 m = mat3(skin);
    return mat3(cross(m[1], m[2]), cross(m[2], m[0]), cross(m[0], m[1])) * n;
}

// Linear blend skinning, as engine::vertexSkin.
mat4 boneSkin() {
    float w = aBone.w / 255.0;
    return uBones[int(aBone.x + 0.5)] * (1.0 - w) + uBones[int(aBone.z + 0.5)] * w;
}

void main() {
    mat4 skin = uModel * boneSkin();
    vec4 world = skin * vec4(aPosition, 1.0);
    vNormal = skinNormal(skin, aNormal);
    vColor = aColor.rgb;
    vUv = aUv;
    vWorldPos = world.xyz;
    vLayer = aLayer;
    gl_Position = uViewProj * world;
}
