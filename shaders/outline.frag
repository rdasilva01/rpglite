#version 330 core

uniform vec3 uColor;  // sRGB palette color, written as is

out vec4 oColor;

void main() {
    oColor = vec4(uColor, 1.0);
}
