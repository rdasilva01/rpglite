#version 330 core

// The sky dome: one triangle covering the screen (positions are already clip space).
layout(location = 0) in vec3 aPosition;

void main() {
    gl_Position = vec4(aPosition.xy, 0.0, 1.0);
}
