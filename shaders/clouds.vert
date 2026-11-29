#version 330 core

// Low-poly clouds (game/env/sky_field.h). The mesh holds one tile of clouds; each cloud is
// slid by the wind (uDrift) and wrapped to the copy nearest the camera, so the sky has no
// edge. Clouds whose rank is above the cover (uCover) shrink away.

layout(location = 0) in vec3 aOffset;  // from the cloud's center
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aCenter;  // x, z: in the tile; y: altitude
layout(location = 3) in float aRank;

uniform mat4 uViewProj;
uniform vec3 uCamera;
uniform vec2 uDrift;   // the wind's offset, folded into one tile
uniform float uTile;
uniform float uCover;  // 0..1

out vec3 vNormal;
out vec3 vWorldPos;

void main() {
    vec2 c = aCenter.xz + uDrift;
    vec2 rel = mod(c - uCamera.xz + 0.5 * uTile, uTile) - 0.5 * uTile;
    float show = clamp((uCover - aRank) / 0.1, 0.0, 1.0);
    vec3 world = vec3(uCamera.x + rel.x, aCenter.y, uCamera.z + rel.y) + aOffset * show;
    vNormal = aNormal;
    vWorldPos = world;
    gl_Position = uViewProj * vec4(world, 1.0);
}
