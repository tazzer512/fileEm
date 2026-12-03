#version 440
// Flat shading like the software picture (core/model3mf render): the face's normal from the screen-space
// derivatives of its view position (no normals to store), both sides lit (windings differ between files; the
// derivatives' sign also differs between graphics APIs).

layout(location = 0) in vec3 v_view;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 mvp;
    mat4 modelview;
    vec4 color;
    vec4 light;
};

void main() {
    vec3 n = normalize(cross(dFdx(v_view), dFdy(v_view)));
    float lit = abs(dot(n, light.xyz));
    fragColor = vec4(min(color.rgb * (0.42 + 0.58 * lit) * 1.15, vec3(1.0)), 1.0);
}
