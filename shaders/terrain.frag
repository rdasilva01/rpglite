#version 330 core

#include "common/lighting.glsl"

in vec3 vWorldPos;
flat in float vLayer;

uniform sampler2DArray uTextures;
uniform float uTileSize;  // world units per texture repeat

out vec4 oColor;

void main() {
    // Flat face normal from screen-space derivatives: vertices are shared between
    // triangles, so no per-face normal is stored.
    vec3 normal = normalize(cross(dFdx(vWorldPos), dFdy(vWorldPos)));

    // Box mapping: project the texture along the face's dominant axis. Faces are flat,
    // so each one gets a single crisp projection; on sides, the image's top points up.
    vec3 a = abs(normal);
    vec2 uv;
    if (a.y >= a.x && a.y >= a.z) {
        uv = vWorldPos.xz;
    } else if (a.x >= a.z) {
        uv = vec2(vWorldPos.z, -vWorldPos.y);
    } else {
        uv = vec2(vWorldPos.x, -vWorldPos.y);
    }

    vec3 albedo = texture(uTextures, vec3(uv / uTileSize, vLayer)).rgb;
    oColor = shadeSurface(albedo, normal, vWorldPos);
}
