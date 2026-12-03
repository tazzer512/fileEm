#version 440
// The 3D view's model (ui/model_view): positions only; the fragment shader finds each face's normal.

layout(location = 0) in vec3 position;
layout(location = 0) out vec3 v_view;  // the position in view space

layout(std140, binding = 0) uniform buf {
    mat4 mvp;
    mat4 modelview;
    vec4 color;
    vec4 light;  // towards the light, in view space
};

void main() {
    vec4 p = vec4(position, 1.0);
    v_view = (modelview * p).xyz;
    gl_Position = mvp * p;
}
